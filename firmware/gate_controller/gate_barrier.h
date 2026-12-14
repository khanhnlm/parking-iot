#pragma once
#include <Arduino.h>
bool initBarrier();
bool setBarrierAngle(int angle);
bool moveExitBarrier(int angle);
bool openBarrierBlocking();
