#pragma once
#include <Arduino.h>

enum PlateBackendResult { PLATE_BACKEND_ERROR, PLATE_BACKEND_UNMATCHED, PLATE_BACKEND_MATCHED, PLATE_BACKEND_WAIT_LIFT };
struct ExitCommand {
  char id[20]={}; char type[8]={}; char plate[32]={};
  bool entry=false;
  double totalFee=-1; // -1: backend cu/khong co phi, khong hien 0 dong gia.
};
PlateBackendResult checkPlateWithBackend(const String &plate, const String &imageUrl="");
bool postRfidScan(const String &uid,const String &plate,const String &imageUrl,
                  String &action,String &event,String &message,bool checkinOnly=false);
bool startBackendPolling();
// Cam bien vua thay xe: bao backend de thang mang pallet xuong cua vao som
// (chay nen tren task rieng, khong chan luong chup anh / cong).
void requestParkPrefetch();
void setBackendPollingEnabled(bool enabled);
void requestBackendRefresh();
// Bit 1: BE unreachable; bit 2: AI unreachable for at least one minute.
int serverConfigPortalNeeded();
int cachedAvailableSlots();
bool readCachedExit(ExitCommand &command);
bool completeBackendExit(const String &id);

void requestBackendOpened(const String &id);
