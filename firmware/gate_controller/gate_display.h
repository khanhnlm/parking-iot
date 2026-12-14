#pragma once
#include <Arduino.h>
void initLcd();
void maintainLcd();
void retryLcd();
bool isLcdReady();
void lcdShow(const String &line1, const String &line2="");
void serviceLcd();
void printLcdStatus();
void showVehicleIdentity(const String &type, const String &plate);
