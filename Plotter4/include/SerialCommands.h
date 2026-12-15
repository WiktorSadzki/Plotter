#pragma once

#include <Arduino.h>

class Plotter;
class PlotterController;

class SerialCommands {
public:
    SerialCommands(Plotter &plotter, PlotterController &controller);

    void printHelp();
    void service();

private:
    void handleCommand(char *line);
    void jog(bool xAxis, long n);
    void runLine(const char *line);
    void testMotor(int stepPin, int dirPin, const char *name);

    Plotter &plotter;
    PlotterController &controller;
};
