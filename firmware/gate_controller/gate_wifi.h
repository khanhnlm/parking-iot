#pragma once
#include <Arduino.h>
void setupGateWifi(bool bootRequested);
bool configButtonAtStartup();
bool markConfigPortalForNextBoot();
const String &gateServerHost();
