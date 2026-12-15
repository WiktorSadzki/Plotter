const $ = (id) => document.getElementById(id);
const log = (t) => ($("log").textContent = t);

const cssVar = (name) =>
	getComputedStyle(document.documentElement).getPropertyValue(name).trim();

const col = {
	paper: cssVar("--canvas-paper"),
	ink: cssVar("--canvas-ink"),
	hover: cssVar("--canvas-hover"),
	stroke: cssVar("--canvas-stroke"),
	cursor: cssVar("--canvas-cursor"),
	selection: cssVar("--canvas-selection"),
	outline: cssVar("--canvas-outline"),
	margin: cssVar("--canvas-margin"),
	outside: cssVar("--canvas-outside"),
};

const sliders = {
	levels: "lvV",
	smooth: "smV",
	hgap: "hgV",
	hdark: "hdV",
	thr: "thV",
	blur: "blurV",
	threshold: "thresholdV",
	minlen: "mlV",
	epsilon: "epsilonV",
	bx0: "b0V",
	by0: "b1V",
	bx1: "b2V",
	by1: "b3V",
};
const NUM = Object.keys(sliders);
const tools = { tMove: "move", tDel: "del", tErase: "erase", tDraw: "draw" };

const cv = $("cv");

let ready = false;
let py = null;
let pyProcess = null;
let pyBuild = null;
let cvLoaded = false;

let socket = null;
let pythonConnected = false;
let sending = false;
let hasPaths = false;
let gcode = [];

let layers = [];
let selId = null;
let lid = 0;
const blobs = new Map();
const thumbs = new Map();
let hist = [];
let redoStack = [];

let appMode = "img";

const stores = {
	img: { layers: [], selId: null, hist: [], redoStack: [] },
	draw: { layers: [], selId: null, hist: [], redoStack: [] },
};

function switchStore(m) {
	stores[appMode] = { layers, selId, hist, redoStack };
	({ layers, selId, hist, redoStack } = stores[m]);
	appMode = m;
}

function inImg(fn) {
	const back = appMode;
	if (back === "img") return fn();
	switchStore("img");
	try {
		fn();
	} finally {
		switchStore(back);
		commit();
	}
}

let tool = "move";
let ppm = 4;
let hover = null;
let cursor = null;
let stroke = null;
let erasing = false;
let lastPt = null;
let drag = null;
let wheelTimer = null;

let chain = Promise.resolve();
const enqueue = (fn) => {
	chain = chain.then(fn).catch((e) => log("Błąd: " + e));
	return chain;
};

const selLayer = () => layers.find((l) => l.id === selId) || null;
const eraseR = () => +$("er").value;

const WORK_W_MM = 285;
const WORK_H_MM = 225;
const WORK_MARGIN_MM = 5;

function area() {
    return {
        aw: WORK_W_MM,
        ah: WORK_H_MM,
        mg: WORK_MARGIN_MM
    };
}

function resizeCanvas() {
    const { aw, ah } = area();

    const resolution = 1200;

    ppm = resolution / aw;

    cv.width = resolution;
    cv.height = Math.round(ah * ppm);

    redraw();
}

function pos(e) {
	const r = cv.getBoundingClientRect();
	const { aw, ah } = area();
	return [((e.clientX - r.left) * aw) / r.width, ((e.clientY - r.top) * ah) / r.height];
}

const mmPerPx = () => area().aw / cv.getBoundingClientRect().width;

function readSettings() {
	const s = {
		mode: $("mode").value,
		removeBackground: $("removeBackground").checked,
	};
	for (const id of NUM) s[id] = +$(id).value;
	return s;
}

function writeSettings(s) {
	$("mode").value = s.mode;
	$("removeBackground").checked = s.removeBackground;
	$("bx0").max = "90";
	$("by0").max = "90";
	$("bx1").min = "10";
	$("by1").min = "10";
	for (const id of NUM) {
		$(id).value = s[id];
		$(sliders[id]).textContent = s[id];
	}
	syncBounds();
	syncProcessingControls();
	syncBackgroundControls();
}

function syncProcessingControls() {
	const mode = $("mode").value;
	for (const group of document.querySelectorAll("[data-processing-modes]")) {
		group.hidden = !group.dataset.processingModes.split(" ").includes(mode);
	}
}

function syncBackgroundControls() {
	$("bgBounds").hidden = !$("removeBackground").checked;
}

function syncBounds(changedId) {
	for (const [leftId, rightId, leftMax, rightMin] of [
		["bx0", "bx1", 90, 10],
		["by0", "by1", 90, 10],
	]) {
		const left = $(leftId);
		const right = $(rightId);
		let leftValue = +left.value;
		let rightValue = +right.value;

		if (leftValue >= rightValue) {
			if (changedId === leftId && leftValue < 100) {
				rightValue = leftValue + 1;
			} else {
				leftValue = rightValue - 1;
			}
		}

		left.max = Math.min(leftMax, rightValue - 1);
		right.min = Math.max(rightMin, leftValue + 1);
		left.value = leftValue;
		right.value = rightValue;
		$(sliders[leftId]).textContent = left.value;
		$(sliders[rightId]).textContent = right.value;
	}
}

function distSeg(p, a, b) {
	const dx = b[0] - a[0],
		dy = b[1] - a[1],
		l = dx * dx + dy * dy;
	let t = l ? ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l : 0;
	t = Math.max(0, Math.min(1, t));
	return Math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy);
}

function densify(q, step) {
	const out = [q[0]];
	for (let j = 1; j < q.length; j++) {
		const a = q[j - 1],
			b = q[j],
			n = Math.max(1, Math.ceil(Math.hypot(b[0] - a[0], b[1] - a[1]) / step));
		for (let k = 1; k <= n; k++)
			out.push([
				a[0] + ((b[0] - a[0]) * k) / n,
				a[1] + ((b[1] - a[1]) * k) / n,
			]);
	}
	return out;
}

function rdp(pts, tol) {
	if (pts.length < 3) return pts;
	const keep = new Uint8Array(pts.length);
	keep[0] = keep[pts.length - 1] = 1;
	const st = [[0, pts.length - 1]];
	while (st.length) {
		const [a, b] = st.pop();
		let md = 0,
			mi = -1;
		for (let i = a + 1; i < b; i++) {
			const d = distSeg(pts[i], pts[a], pts[b]);
			if (d > md) {
				md = d;
				mi = i;
			}
		}
		if (md > tol) {
			keep[mi] = 1;
			st.push([a, mi], [mi, b]);
		}
	}
	return pts.filter((_, i) => keep[i]);
}

function clipPath(p, x0, y0, x1, y1) {
	const out = [];
	let cur = [];
	for (let i = 0; i < p.length - 1; i++) {
		const a = p[i],
			b = p[i + 1],
			dx = b[0] - a[0],
			dy = b[1] - a[1];
		let t0 = 0,
			t1 = 1;
		const chk = (pp, q) => {
			if (pp === 0) return q >= 0;
			const r = q / pp;
			if (pp < 0) {
				if (r > t1) return false;
				if (r > t0) t0 = r;
			} else {
				if (r < t0) return false;
				if (r < t1) t1 = r;
			}
			return true;
		};
		const ok =
			chk(-dx, a[0] - x0) &&
			chk(dx, x1 - a[0]) &&
			chk(-dy, a[1] - y0) &&
			chk(dy, y1 - a[1]);
		if (!ok) {
			if (cur.length > 1) out.push(cur);
			cur = [];
			continue;
		}
		const s = [a[0] + t0 * dx, a[1] + t0 * dy],
			e = [a[0] + t1 * dx, a[1] + t1 * dy];
		if (!cur.length) cur.push(s);
		else if (t0 > 0) {
			if (cur.length > 1) out.push(cur);
			cur = [s];
		}
		cur.push(e);
		if (t1 < 1) {
			out.push(cur);
			cur = [];
		}
	}
	if (cur.length > 1) out.push(cur);
	return out;
}

const toLocal = (l, p) => [(p[0] - l.x) / l.s, (p[1] - l.y) / l.s];
const worldPath = (l, p) => p.map(([x, y]) => [l.x + x * l.s, l.y + y * l.s]);

function bounds(l) {
	if (l.kind === "img") return [l.x, l.y, l.x + l.w * l.s, l.y + l.h * l.s];
	let x0 = 1e9,
		y0 = 1e9,
		x1 = -1e9,
		y1 = -1e9;
	for (const p of l.paths)
		for (const [x, y] of p) {
			const wx = l.x + x * l.s,
				wy = l.y + y * l.s;
			if (wx < x0) x0 = wx;
			if (wy < y0) y0 = wy;
			if (wx > x1) x1 = wx;
			if (wy > y1) y1 = wy;
		}
	if (x0 > x1) return null;
	return [x0 - 2, y0 - 2, x1 + 2, y1 + 2];
}

function layerAt(p) {
	for (let i = layers.length - 1; i >= 0; i--) {
		const b = bounds(layers[i]);
		if (b && p[0] >= b[0] && p[0] <= b[2] && p[1] >= b[1] && p[1] <= b[3])
			return layers[i];
	}
	return null;
}

function nearestPath(p, maxd) {
	let best = null;
	let bd = maxd;
	for (const l of layers) {
		const q = toLocal(l, p);
		l.paths.forEach((path, i) => {
			for (let j = 0; j < path.length - 1; j++) {
				const d = distSeg(q, path[j], path[j + 1]) * l.s;
				if (d < bd) {
					bd = d;
					best = { l, i };
				}
			}
		});
	}
	return best;
}

function erasePaths(list, p, r) {
	const out = [];
	const step = Math.max(r / 8, 1e-3);
	for (const q of list) {
		let near = false;
		for (let j = 0; j < q.length - 1 && !near; j++)
			near = distSeg(p, q[j], q[j + 1]) <= r;
		if (!near) {
			out.push(q);
			continue;
		}
		let cur = [];
		for (const pt of densify(q, step)) {
			if (Math.hypot(pt[0] - p[0], pt[1] - p[1]) <= r) {
				if (cur.length > 1) out.push(cur);
				cur = [];
			} else cur.push(pt);
		}
		if (cur.length > 1) out.push(cur);
	}
	return out;
}

function eraseAt(p, r) {
	for (const l of layers) l.paths = erasePaths(l.paths, toLocal(l, p), r / l.s);
}

function eraseLine(a, b, r) {
	const n = Math.max(
		1,
		Math.ceil(Math.hypot(b[0] - a[0], b[1] - a[1]) / (r / 2)),
	);
	for (let k = 1; k <= n; k++)
		eraseAt(
			[a[0] + ((b[0] - a[0]) * k) / n, a[1] + ((b[1] - a[1]) * k) / n],
			r,
		);
}

function tidy() {
	for (const l of layers) {
		const tol = 0.15 / l.s;
		l.paths = l.paths.map((p) => rdp(p, tol)).filter((p) => p.length > 1);
	}
}

const serialize = () => JSON.stringify(layers);

function pushHist(s) {
	hist.push(s);
	if (hist.length > 40) hist.shift();
	redoStack = [];
}

const snapshot = () => pushHist(serialize());

function restore(json) {
	layers = JSON.parse(json);
	if (!layers.some((l) => l.id === selId)) selId = null;
	const l = selLayer();
	if (l && l.kind === "img") writeSettings(l.set);
	commit();
}

function drawLayer() {
	let l = layers.find((x) => x.kind === "draw");
	if (!l) {
		l = {
			id: ++lid,
			kind: "draw",
			name: "Rysunek",
			paths: [],
			w: 0,
			h: 0,
			x: 0,
			y: 0,
			s: 1,
			set: null,
		};
		layers.push(l);
	}
	return l;
}

function fitLayer(l, k) {
	const { aw, ah, mg } = area();
	l.s = Math.min((aw - 2 * mg) / l.w, (ah - 2 * mg) / l.h) * k;
	l.x = (aw - l.w * l.s) / 2;
	l.y = (ah - l.h * l.s) / 2;
}

function renderLayers() {
	const box = $("layers");
	box.replaceChildren();
	for (const l of layers) {
		const row = document.createElement("div");
		row.className = "layer" + (l.id === selId ? " selected" : "");
		const name = document.createElement("button");
		name.className = "layer-name";
		name.textContent = l.name;
		name.onclick = () => select(l.id);
		const del = document.createElement("button");
		del.className = "layer-del";
		del.textContent = "×";
		del.title = "Usuń warstwę";
		del.onclick = () => removeLayer(l.id);
		row.append(name, del);
		box.append(row);
	}
}

function syncLayerBox() {
	const l = selLayer();
	if (!l || l.kind !== "img") return;
	const f = (v) => Math.round(v * 10) / 10;
	$("lw").value = f(l.w * l.s);
	$("lh").value = f(l.h * l.s);
	$("lx").value = f(l.x);
	$("ly").value = f(l.y);
}

function syncPanels() {
	const l = selLayer();
	const img = !!l && l.kind === "img";
	$("layerBox").hidden = !img;
	$("imgSettings").hidden = !(img && appMode === "img");
	syncLayerBox();
}

function syncView() {
    if (!ready) return;

    const has = layers.length > 0;

    $("upload").hidden = appMode === "draw";
    $("upload").classList.toggle("compact", has);
    $("editor").hidden = appMode === "img" && !has;

    $("layers").hidden = false;
    $("showOrig").parentElement.hidden = appMode === "draw";

    syncPanels();
}

function select(id) {
	selId = id;
	const l = selLayer();
	if (l && l.kind === "img") writeSettings(l.set);
	renderLayers();
	syncPanels();
	redraw();
}

function removeLayer(id) {
	snapshot();
	layers = layers.filter((l) => l.id !== id);
	if (selId === id) selId = null;
	commit();
}

function syncSend() {
	$("bSend").disabled = !(pythonConnected && hasPaths && !sending);
}

function buildGcode() {
	if (!pyBuild) return;
	const { aw, ah, mg } = area();
	const out = [];
	for (const l of layers)
		for (const p of l.paths)
			for (const q of clipPath(worldPath(l, p), mg, mg, aw - mg, ah - mg))
				out.push(
					q.map(([x, y]) => [Math.round(x * 100) / 100, Math.round(y * 100) / 100]),
				);
	hasPaths = out.length > 0;
	try {
		gcode = JSON.parse(pyBuild(JSON.stringify(out), ah));
	} catch (e) {
		log("Błąd: " + e);
		return;
	}
	$("bSave").disabled = !hasPaths;
	syncSend();
	log(`${out.length} ścieżek, ${gcode.length} linii G-code`);
}

function commit() {
	hover = null;
	renderLayers();
	syncView();
	redraw();
	buildGcode();
}

function line(c, p) {
	c.beginPath();
	p.forEach(([x, y], i) => (i ? c.lineTo(x, y) : c.moveTo(x, y)));
	c.stroke();
}

function strokeLocal(c, l, p) {
	c.beginPath();
	p.forEach(([x, y], i) => {
		const wx = l.x + x * l.s,
			wy = l.y + y * l.s;
		if (i) c.lineTo(wx, wy);
		else c.moveTo(wx, wy);
	});
	c.stroke();
}

function redraw() {
	if (!ready) return;
	const { aw, ah, mg } = area();
	const c = cv.getContext("2d");
	const px = 1 / ppm;
	c.setTransform(1, 0, 0, 1, 0, 0);
	c.setLineDash([]);
	c.fillStyle = col.paper;
	c.fillRect(0, 0, cv.width, cv.height);
	c.setTransform(ppm, 0, 0, ppm, 0, 0);
	c.lineJoin = "round";
	c.lineCap = "round";

	if ($("showOrig").checked) {
		for (const l of layers) {
			const im = thumbs.get(l.id);
			if (l.kind === "img" && im && im.complete && im.naturalWidth) {
				c.globalAlpha = 0.22;
				c.drawImage(im, l.x, l.y, l.w * l.s, l.h * l.s);
				c.globalAlpha = 1;
			}
		}
	}

	c.strokeStyle = col.ink;
	c.lineWidth = px * 1.2;
	for (const l of layers) for (const p of l.paths) strokeLocal(c, l, p);

	if (hover && hover.l.paths[hover.i]) {
		c.strokeStyle = col.hover;
		c.lineWidth = px * 2.5;
		strokeLocal(c, hover.l, hover.l.paths[hover.i]);
	}
	if (stroke) {
		c.strokeStyle = col.stroke;
		c.lineWidth = px * 1.5;
		line(c, stroke);
	}

	c.fillStyle = col.outside;
	c.beginPath();
	c.rect(0, 0, aw, ah);
	c.rect(mg, mg, aw - 2 * mg, ah - 2 * mg);
	c.fill("evenodd");
	c.strokeStyle = col.margin;
	c.lineWidth = px;
	c.setLineDash([6 * px, 4 * px]);
	c.strokeRect(mg, mg, aw - 2 * mg, ah - 2 * mg);
	c.setLineDash([]);

	c.strokeStyle = col.outline;
	c.lineWidth = px;
	for (const l of layers)
		if (l.kind === "img") c.strokeRect(l.x, l.y, l.w * l.s, l.h * l.s);

	const sl = selLayer();
	if (sl) {
		const b = bounds(sl);
		if (b) {
			c.strokeStyle = col.selection;
			c.lineWidth = px * 2;
			c.setLineDash([8 * px, 5 * px]);
			c.strokeRect(b[0], b[1], b[2] - b[0], b[3] - b[1]);
			c.setLineDash([]);
		}
	}

	const bgLayer = selLayer();
	if ($("removeBackground").checked && bgLayer && bgLayer.kind === "img") {
		const s = readSettings();
		const x = bgLayer.x + bgLayer.w * bgLayer.s * (s.bx0 / 100);
		const y = bgLayer.y + bgLayer.h * bgLayer.s * (s.by0 / 100);
		const right = bgLayer.x + bgLayer.w * bgLayer.s * (s.bx1 / 100);
		const bottom = bgLayer.y + bgLayer.h * bgLayer.s * (s.by1 / 100);
		c.strokeStyle = col.cursor;
		c.lineWidth = px * 2;
		c.setLineDash([6 * px, 4 * px]);
		c.strokeRect(x, y, right - x, bottom - y);
		c.setLineDash([]);
	}

	if (cursor && tool === "erase") {
		c.strokeStyle = col.cursor;
		c.lineWidth = px;
		c.beginPath();
		c.arc(cursor[0], cursor[1], eraseR(), 0, 6.283);
		c.stroke();
	}
}

function setTool(t) {
	tool = t;
	hover = null;
	cv.dataset.tool = t;
	for (const [id, name] of Object.entries(tools))
		$(id).classList.toggle("active", name === t);
	$("eraserBox").hidden = t !== "erase";
	redraw();
}

function setMode(m) {
    if (wheelTimer) {
        clearTimeout(wheelTimer);
        wheelTimer = null;
    }

    stroke = drag = cursor = null;
    erasing = false;

    switchStore(m);

    const l = selLayer();
    if (l && l.kind === "img") writeSettings(l.set);

    $("bImg").classList.toggle("active", m === "img");
    $("bDraw").classList.toggle("active", m === "draw");
	
	if(m === "draw") {
    	setTool("draw");
	}
	else if(m === "img") {
		setTool("move");
	}

    commit();
}

for (const [id, t] of Object.entries(tools)) $(id).onclick = () => setTool(t);
$("bImg").onclick = () => setMode("img");
$("bDraw").onclick = () => setMode("draw");

cv.onpointerdown = (e) => {
	cv.setPointerCapture(e.pointerId);
	const p = pos(e);
	if (tool === "move") {
		const l = layerAt(p);
		select(l && l.kind === "img" ? l.id : selId);
		drag = l
			? { id: l.id, p, x: l.x, y: l.y, pre: serialize(), moved: false }
			: null;
	} else if (tool === "del") {
		const h = nearestPath(p, 10 * mmPerPx());
		if (h) {
			snapshot();
			h.l.paths.splice(h.i, 1);
			commit();
		}
	} else if (tool === "erase") {
		snapshot();
		erasing = true;
		lastPt = p;
		eraseAt(p, eraseR());
		redraw();
	} else {
		stroke = [p];
	}
};

cv.onpointermove = (e) => {
	const p = pos(e);
	cursor = p;
	if (drag) {
		const l = layers.find((x) => x.id === drag.id);
		if (l) {
			l.x = drag.x + p[0] - drag.p[0];
			l.y = drag.y + p[1] - drag.p[1];
			drag.moved = true;
			syncLayerBox();
		}
	} else if (erasing) {
		eraseLine(lastPt, p, eraseR());
		lastPt = p;
	} else if (stroke) {
		const l = stroke[stroke.length - 1];
		if (Math.hypot(p[0] - l[0], p[1] - l[1]) >= 0.3) stroke.push(p);
	} else if (tool === "del") {
		hover = nearestPath(p, 10 * mmPerPx());
	}
	redraw();
};

cv.onpointerup = cv.onpointercancel = () => {
	if (drag) {
		if (drag.moved) {
			pushHist(drag.pre);
			commit();
		}
		drag = null;
	} else if (erasing) {
		erasing = false;
		tidy();
		commit();
	} else if (stroke) {
		if (stroke.length > 1) {
			snapshot();
			const l = drawLayer();
			selId = l.id;
			l.paths.push(stroke.map((q) => toLocal(l, q)));
			tidy();
		}
		stroke = null;
		commit();
	}
};

cv.onpointerleave = () => {
	cursor = null;
	hover = null;
	redraw();
};

cv.addEventListener(
	"wheel",
	(e) => {
		if (tool !== "move") return;
		const p = pos(e);
		const l = layerAt(p);
		if (!l || l.kind !== "img") return;
		e.preventDefault();
		if (!wheelTimer) snapshot();
		if (selId !== l.id) select(l.id);
		const ns = Math.min(Math.max(l.s * (e.deltaY < 0 ? 1.05 : 1 / 1.05), 0.01), 50);
		const k = ns / l.s;
		l.x = p[0] - (p[0] - l.x) * k;
		l.y = p[1] - (p[1] - l.y) * k;
		l.s = ns;
		clearTimeout(wheelTimer);
		wheelTimer = setTimeout(() => {
			wheelTimer = null;
			commit();
		}, 250);
		syncLayerBox();
		redraw();
	},
	{ passive: false },
);

$("er").oninput = () => {
	$("erV").textContent = $("er").value;
	redraw();
};

$("bUndo").onclick = () => {
	if (!hist.length) return;
	redoStack.push(serialize());
	restore(hist.pop());
};

$("bRedo").onclick = () => {
	if (!redoStack.length) return;
	hist.push(serialize());
	restore(redoStack.pop());
};

$("showOrig").onchange = redraw;

const setSize = (dim) => () => {
	const l = selLayer();
	if (!l || l.kind !== "img") return;
	const v = +$(dim === "w" ? "lw" : "lh").value;
	if (!(v > 0)) return syncLayerBox();
	snapshot();
	const cx = l.x + (l.w * l.s) / 2,
		cy = l.y + (l.h * l.s) / 2;
	l.s = v / (dim === "w" ? l.w : l.h);
	l.x = cx - (l.w * l.s) / 2;
	l.y = cy - (l.h * l.s) / 2;
	commit();
};
$("lw").onchange = setSize("w");
$("lh").onchange = setSize("h");

const setPos = () => {
	const l = selLayer();
	if (!l || l.kind !== "img") return;
	snapshot();
	l.x = +$("lx").value || 0;
	l.y = +$("ly").value || 0;
	commit();
};
$("lx").onchange = setPos;
$("ly").onchange = setPos;

$("bFit").onclick = () => {
	const l = selLayer();
	if (!l || l.kind !== "img") return;
	snapshot();
	fitLayer(l, 1);
	commit();
};

$("bCenter").onclick = () => {
	const l = selLayer();
	if (!l || l.kind !== "img") return;
	snapshot();
	const { aw, ah } = area();
	l.x = (aw - l.w * l.s) / 2;
	l.y = (ah - l.h * l.s) / 2;
	commit();
};

async function compute(id, s) {
	log("Przetwarzanie...");
	await new Promise((r) => setTimeout(r, 30));
	if ((s.mode === "canny" || s.removeBackground) && !cvLoaded) {
		log("Ładowanie OpenCV...");
		await py.loadPackage("opencv-python");
		cvLoaded = true;
		log("Przetwarzanie...");
	}
	return JSON.parse(
		pyProcess(blobs.get(id), JSON.stringify(s)),
	);
}

async function addFile(f) {
	const id = ++lid;
	blobs.set(id, new Uint8Array(await f.arrayBuffer()));
	const s = readSettings();
	const res = await compute(id, s);
	const l = {
		id,
		kind: "img",
		name: f.name,
		paths: res.paths,
		w: res.w,
		h: res.h,
		x: 0,
		y: 0,
		s: 1,
		set: s,
	};
	const im = new Image();
	im.onload = redraw;
	im.src = URL.createObjectURL(f);
	thumbs.set(id, im);
	inImg(() => {
		fitLayer(l, layers.some((x) => x.kind === "img") ? 0.5 : 1);
		snapshot();
		layers.push(l);
		selId = id;
		writeSettings(s);
		commit();
	});
}

async function reprocess(id, s) {
	const res = await compute(id, s);
	inImg(() => {
		const l = layers.find((x) => x.id === id);
		if (!l) return;
		snapshot();
		Object.assign(l, { set: s, paths: res.paths, w: res.w, h: res.h });
		commit();
	});
}

function applySettings() {
	const l = selLayer();
	if (l && l.kind === "img") {
		const id = l.id;
		const s = readSettings();
		enqueue(() => reprocess(id, s));
	}
}

for (const [id, out] of Object.entries(sliders)) {
	$(id).oninput = () => {
		if (["bx0", "by0", "bx1", "by1"].includes(id)) {
			syncBounds(id);
		}
		$(out).textContent = $(id).value;
		redraw();
	};
	$(id).onchange = applySettings;
}

$("mode").onchange = () => {
	syncProcessingControls();
	applySettings();
};
$("removeBackground").onchange = () => {
	syncBackgroundControls();
	redraw();
	applySettings();
};

$("bSave").onclick = () => {
	const a = document.createElement("a");
	a.href = URL.createObjectURL(
		new Blob([gcode.join("\n") + "\n"], { type: "text/plain" }),
	);
	a.download = "rysunek.gcode";
	a.click();
};

function connectPython() {
	if (socket && socket.readyState === WebSocket.OPEN) {
		return;
	}

	setConnectionStatus("Connecting to Python...");

	socket = new WebSocket("ws://127.0.0.1:8765");

	socket.onopen = () => {
		setConnectionStatus("Python connected. Searching for ESP32...");
	};

	socket.onmessage = (event) => {
		const data = JSON.parse(event.data);

		switch (data.status) {
			case "searching":
				pythonConnected = false;
				setConnectionStatus("Szukanie plotera...");
				syncSend();
				break;

			case "connecting":
				setConnectionStatus("Łącznie...");
				break;

			case "connected":
				pythonConnected = true;
				setConnectionStatus("Połączony!", true);
				syncSend();
				break;

			case "disconnected":
				pythonConnected = false;
				sending = false;
				setConnectionStatus("Niepołączono");
				syncSend();
				break;

			case "sending":
				log(`Sending ${data.progress}/${data.total}: ${data.command}`);
				break;

			case "complete":
				log("G-code transmission completed!");
				sending = false;
				syncSend();
				break;

			case "error":
				log("Error: " + data.message);
				sending = false;
				syncSend();
				break;
		}
	};

	socket.onerror = () => {
		setConnectionStatus("Nie można połączyć się z Pythonem");
	};

	socket.onclose = () => {
		pythonConnected = false;
		sending = false;
		syncSend();
		setConnectionStatus("Połączenie z Pythonem zostało zamknięte");
	};
}

function setConnectionStatus(text, connected = false) {
	$("ble_status").textContent = text;
	$("ble_status").classList.toggle("connected", connected);
	$("circle").classList.toggle("connected", connected);
}

$("bConn").onclick = connectPython;

$("bSend").onclick = () => {
	if (!pythonConnected || !hasPaths || !gcode.length) {
		return;
	}

	if (!socket || socket.readyState !== WebSocket.OPEN) {
		return;
	}

	sending = true;
	syncSend();

	socket.send(
		JSON.stringify({
			action: "send",
			commands: gcode,
		}),
	);
};

const dropZone = document.querySelector(".file-upload-wrapper");
const fileInput = $("file");
let previewUrl = null;

function showPreview(f) {
	if (previewUrl) URL.revokeObjectURL(previewUrl);
	previewUrl = URL.createObjectURL(f);
	const img = $("file_preview");
	img.src = previewUrl;
	img.hidden = false;
	$("file_label_title").textContent = f.name;
	$("file_label_hint").textContent = "kliknij lub upuść inny plik, aby zmienić";
	dropZone.classList.add("has-file");
}

let pending = [];

function addFiles(list) {
	const fs = [...list].filter((f) => f.type.startsWith("image/"));
	if (!fs.length || !ready) return;
	pending = fs;
	showPreview(fs[fs.length - 1]);
	$("bAccept").hidden = false;
}

$("bAccept").onclick = async () => {
	const btn = $("bAccept");
	const fs = pending;
	pending = [];
	btn.disabled = true;
	btn.textContent = "Przetwarzanie...";
	let error = null;
	fs.forEach((f) =>
		enqueue(() =>
			addFile(f).catch((e) => {
				error = e;
				throw e;
			}),
		),
	);
	await chain;
	btn.disabled = false;
	btn.textContent = "Dodaj zdjęcie";
	btn.hidden = !pending.length;
	if (error) $("file_label_hint").textContent = "Błąd: " + error.message;
};

fileInput.onchange = () => {
	const fs = [...fileInput.files];
	fileInput.value = "";
	addFiles(fs);
};

["dragenter", "dragover"].forEach((t) =>
	dropZone.addEventListener(t, (e) => {
		e.preventDefault();
		dropZone.classList.add("dragover");
	}),
);

["dragleave", "drop"].forEach((t) =>
	dropZone.addEventListener(t, (e) => {
		e.preventDefault();
		dropZone.classList.remove("dragover");
	}),
);

dropZone.addEventListener("drop", (e) => addFiles(e.dataTransfer.files));

["dragover", "drop"].forEach((t) =>
	window.addEventListener(t, (e) => e.preventDefault()),
);

(async () => {
	const loadingText = $("loading_text");

	try {
		loadingText.textContent = "Ładowanie Python...";

		py = await loadPyodide();

		loadingText.textContent = "Ładowanie pakietów Python...";

		await py.loadPackage(["numpy", "pillow", "scipy", "scikit-image"]);

		loadingText.textContent = "Ładowanie przetwarzania obrazów...";

		const response = await fetch("script.py", { cache: "no-store" });

		if (!response.ok) {
			throw new Error("Cannot load script.py");
		}

		await py.runPythonAsync(await response.text());

		pyProcess = py.globals.get("process");
		pyBuild = py.globals.get("build");

		syncProcessingControls();
		syncBounds();
		syncBackgroundControls();
		ready = true;
		$("loading").hidden = true;
		$("topper").hidden = false;
		$("selector").hidden = false;
		resizeCanvas();
		setMode("img");

		console.log("Python initialized!");
	} catch (e) {
		console.error(e);

		loadingText.textContent = "Python error: " + e.message;
	}
})();