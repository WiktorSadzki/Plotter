import io
import json

import numpy as np
from PIL import Image
from skimage import filters, measure, morphology, restoration


PEN_DOWN = "M3"
PEN_UP = "M5"
FEED = 1500


def load_image(data, max_dim=500):
    if hasattr(data, "to_py"):
        data = data.to_py()

    image = Image.open(io.BytesIO(bytes(data))).convert("RGBA")
    background = Image.new("RGBA", image.size, (255, 255, 255, 255))
    background.alpha_composite(image)
    image = background.convert("RGB")

    scale = max_dim / max(image.size)
    if scale < 1:
        image = image.resize(
            (round(image.width * scale), round(image.height * scale)),
            Image.LANCZOS
        )

    rgb = np.asarray(image, dtype=np.uint8)
    gray = np.asarray(image.convert("L"), dtype=np.float32) / 255
    return rgb, gray


def subject_mask(rgb, rect):
    import cv2

    height, width = rgb.shape[:2]
    x0, y0, x1, y1 = rect
    if not (0 <= x0 < x1 <= 1 and 0 <= y0 < y1 <= 1):
        raise ValueError("Ramka obiektu musi być poprawnym prostokątem w obrazie.")

    left = int(x0 * width)
    top = int(y0 * height)
    box = (
        left,
        top,
        max(1, int(x1 * width) - left),
        max(1, int(y1 * height) - top)
    )

    labels = np.zeros((height, width), np.uint8)
    cv2.grabCut(
        np.ascontiguousarray(rgb[..., ::-1]),
        labels,
        box,
        np.zeros((1, 65), np.float64),
        np.zeros((1, 65), np.float64),
        5,
        cv2.GC_INIT_WITH_RECT
    )

    foreground = ((labels == 1) | (labels == 3)).astype(np.uint8)
    foreground = cv2.morphologyEx(
        foreground,
        cv2.MORPH_OPEN,
        np.ones((3, 3), np.uint8)
    )

    return foreground.astype(bool)


def image_to_paths(gray, blur, threshold, min_length, epsilon):
    import cv2

    image = np.round(gray * 255).astype(np.uint8)
    blurred = cv2.GaussianBlur(image, (0, 0), blur)
    edges = cv2.Canny(blurred, threshold * 0.4, threshold)
    contours, _ = cv2.findContours(
        edges,
        cv2.RETR_LIST,
        cv2.CHAIN_APPROX_NONE
    )

    paths = []
    for contour in contours:
        if cv2.arcLength(contour, False) < min_length:
            continue

        points = cv2.approxPolyDP(
            contour,
            epsilon,
            False
        ).reshape(-1, 2)

        if len(points) >= 2:
            paths.append(points.astype(float))

    return paths


def dedupe(paths, dist=3.0, cell=4):
    kept, grid = [], {}

    for path in sorted(paths, key=len, reverse=True):
        hits = 0

        for x, y in path:
            cx, cy = int(x // cell), int(y // cell)
            near = False

            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    for qx, qy in grid.get((cx + dx, cy + dy), ()):
                        if (qx - x) ** 2 + (qy - y) ** 2 < dist ** 2:
                            near = True
                            break
                    if near:
                        break
                if near:
                    break

            hits += near

        if hits / len(path) > 0.6:
            continue

        kept.append(path)
        for x, y in path:
            grid.setdefault((int(x // cell), int(y // cell)), []).append((x, y))

    return kept


def hatch(gray, gap, dark_percent):
    height, width = gray.shape
    dark_threshold = np.percentile(gray, dark_percent)
    mask = morphology.binary_opening(
        gray < dark_threshold,
        np.ones((3, 3), bool)
    )
    paths = []

    for diagonal in range(0, height + width, gap):
        xs = np.arange(max(0, diagonal - height + 1), min(width, diagonal + 1))
        ys = diagonal - xs
        pixels = mask[ys, xs].astype(np.int8)
        transitions = np.diff(np.concatenate(([0], pixels, [0])))

        for start, end in zip(
            np.flatnonzero(transitions == 1),
            np.flatnonzero(transitions == -1)
        ):
            if end - start >= 6:
                paths.append(np.array([
                    [xs[start], ys[start]],
                    [xs[end - 1], ys[end - 1]]
                ], float))

    return paths


def paths_photo(gray, levels, smooth, min_length, epsilon, hatch_gap, hatch_dark):
    softened = restoration.denoise_tv_chambolle(gray, weight=smooth)
    contours = []

    for percentile in np.linspace(8, 70, levels):
        threshold = np.percentile(softened, percentile)
        for contour in measure.find_contours(softened, threshold):
            closed = np.allclose(contour[0], contour[-1])
            if len(contour) >= min_length or (
                closed and len(contour) >= 8 and percentile < 20
            ):
                contours.append(
                    measure.approximate_polygon(contour[:, ::-1], epsilon)
                )

    paths = dedupe(contours)
    if hatch_gap > 0:
        paths.extend(hatch(softened, hatch_gap, hatch_dark))

    return paths


def mask_dark_lines(gray, threshold):
    softened = filters.gaussian(gray, 1.0)
    return softened < filters.threshold_local(
        softened,
        51,
        offset=threshold / 100
    )


def mask_object_contours(gray):
    height, width = gray.shape
    lum = filters.gaussian(1.0 - gray, 1)
    sigma = 0.2 * min(height, width)
    weights = np.ones((height, width))
    raw = np.zeros((height, width), bool)

    for _ in range(3):
        background = filters.gaussian(lum * weights, sigma) / (
            filters.gaussian(weights, sigma) + 1e-6
        )
        difference = np.clip(lum - background, 0, None)
        positive = difference[difference > 0]

        if positive.size == 0:
            return np.zeros((height, width), bool)

        high = (
            filters.threshold_otsu(positive)
            if positive.min() < positive.max()
            else positive.max()
        )
        if high <= 0:
            return np.zeros((height, width), bool)

        raw = filters.apply_hysteresis_threshold(
            difference,
            0.9 * high,
            high
        )

        if raw.mean() > 0.3:
            while raw.mean() > 0.03 and high < difference.max():
                high *= 1.05
                raw = filters.apply_hysteresis_threshold(
                    difference,
                    0.97 * high,
                    high
                )

        weights = (
            filters.gaussian(raw.astype(float), 4) < 0.02
        ).astype(float)

    footprint = np.ones((3, 3), bool)
    grown = morphology.binary_closing(raw, footprint)
    grown = morphology.binary_opening(grown, footprint)
    labels = measure.label(grown)
    mask = np.zeros((height, width), bool)

    for region in measure.regionprops(labels):
        min_row, min_col, max_row, max_col = region.bbox
        if region.area < 0.0003 * height * width:
            continue
        if region.area > 0.2 * height * width:
            continue
        if (
            min_row == 0 or min_col == 0
            or max_row == height or max_col == width
        ):
            continue

        mask[min_row:max_row, min_col:max_col] |= region.image_filled

    return mask


def trace_skeleton(skeleton):
    pixels = set(zip(*np.nonzero(skeleton)))
    offsets = [
        (-1, 0), (0, 1), (1, 0), (0, -1),
        (-1, -1), (-1, 1), (1, 1), (1, -1)
    ]

    def neighbors(point):
        return [
            (point[0] + dy, point[1] + dx)
            for dy, dx in offsets
            if (point[0] + dy, point[1] + dx) in pixels
        ]

    seen = set()
    paths = []

    def walk(point):
        path = [point]
        seen.add(point)

        while True:
            candidates = [p for p in neighbors(path[-1]) if p not in seen]
            if not candidates:
                return path
            path.append(candidates[0])
            seen.add(candidates[0])

    endpoints = [p for p in pixels if len(neighbors(p)) == 1]
    for point in endpoints + sorted(pixels):
        if point not in seen:
            paths.append(walk(point))

    return [
        np.array([(col, row) for row, col in path], float)
        for path in paths
    ]


def simplify(paths, min_length, epsilon):
    simplified = []

    for path in paths:
        if len(path) < min_length:
            continue
        points = measure.approximate_polygon(path, epsilon)
        if len(points) >= 2:
            simplified.append(points)

    return simplified


def order_paths(paths):
    remaining = list(paths)
    current = np.zeros(2)
    ordered = []

    while remaining:
        best_distance = float("inf")
        best_index = 0
        reverse = False

        for index, path in enumerate(remaining):
            start_distance = np.sum((path[0] - current) ** 2)
            end_distance = np.sum((path[-1] - current) ** 2)

            if start_distance < best_distance:
                best_distance, best_index, reverse = start_distance, index, False

            if end_distance < best_distance:
                best_distance, best_index, reverse = end_distance, index, True

        path = remaining.pop(best_index)
        if reverse:
            path = path[::-1]

        ordered.append(path)
        current = path[-1]

    return ordered


def to_gcode(paths, ah):
    lines = ["G21", "G90", f"G1 F{FEED}", PEN_UP]

    for path in paths:
        points = [(x, ah - y) for x, y in path]
        lines.append(f"G0 X{points[0][0]:.1f} Y{points[0][1]:.1f}")
        lines.append(PEN_DOWN)

        for x, y in points[1:]:
            lines.append(f"G1 X{x:.1f} Y{y:.1f}")

        lines.append(PEN_UP)

    return lines + ["G0 X0 Y0", "M30"]


def build(paths_json, ah):
    paths = [
        np.array(path, float)
        for path in json.loads(paths_json)
        if len(path) > 1
    ]

    return json.dumps(to_gcode(order_paths(paths), ah))


def process(data, settings_json):
    rgb, gray = load_image(data)
    settings = json.loads(settings_json)
    if settings.get("removeBackground", False):
        bounds = (
            float(settings.get("bx0", 8)) / 100,
            float(settings.get("by0", 4)) / 100,
            float(settings.get("bx1", 100)) / 100,
            float(settings.get("by1", 98)) / 100
        )
        foreground = subject_mask(rgb, bounds)
        gray = np.where(foreground, gray, 1.0)

    mode = settings["mode"]
    min_length = int(settings["minlen"])
    epsilon = float(settings["epsilon"])

    if mode == "photo":
        paths = paths_photo(
            gray,
            int(settings["levels"]),
            float(settings["smooth"]),
            min_length,
            epsilon,
            int(settings["hgap"]),
            float(settings["hdark"])
        )
    elif mode == "lines":
        mask = mask_dark_lines(gray, float(settings["thr"]))
        paths = simplify(
            trace_skeleton(morphology.skeletonize(mask)),
            min_length,
            epsilon
        )
    elif mode == "contours":
        mask = mask_object_contours(gray)
        contours = [
            contour[:, ::-1]
            for contour in measure.find_contours(mask.astype(float), 0.5)
        ]
        paths = simplify(contours, min_length, epsilon)
    elif mode == "canny":
        paths = image_to_paths(
            gray,
            float(settings["blur"]),
            float(settings["threshold"]),
            min_length,
            epsilon
        )
    else:
        raise ValueError(f"Nieznany tryb przetwarzania: {mode}")

    return json.dumps({
        "w": gray.shape[1],
        "h": gray.shape[0],
        "paths": [np.round(path, 1).tolist() for path in paths]
    })
