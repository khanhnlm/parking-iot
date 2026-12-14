#pragma once
#include <Arduino.h>
#include "gate_backend.h"
enum class CaptureStatus { Ok, NoPlate, OcrUnreadable, CameraError, WifiError, NetworkError, InvalidResponse };
bool initGateCamera();
bool testGateCamera(const char *stage);
void printCameraSignals();
CaptureStatus lastCaptureStatus();
String captureAndDetectPlate(String *imageUrl=nullptr, PlateBackendResult *bookingResult=nullptr, bool *decisionProvided=nullptr);
