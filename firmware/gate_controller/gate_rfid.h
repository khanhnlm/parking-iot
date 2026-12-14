#pragma once
#include <Arduino.h>
#include "gate_flow.h"
bool initGateRfid();
void updateRfidPolicy(GatePhase phase, uint32_t cycle, uint32_t startedAt);
bool readRfidScan(RfidScanMessage &scan);
void clearRfidScans();
