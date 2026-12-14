#include "gate_rfid.h"
#include "gate_config.h"
#include <SPI.h>
#include <MFRC522.h>
namespace {
MFRC522 mfrc522(RFID_SS_PIN,RFID_RST_PIN);
QueueHandle_t rfidScanQueue=nullptr;
portMUX_TYPE rfidPolicyMux=portMUX_INITIALIZER_UNLOCKED;
RfidPolicy rfidPolicy={GATE_IDLE,0,0};
}
void rfidTask(void *pvParameters) {
  for (;;) {
    if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial()) {
      RfidScanMessage scan = {};
      scan.scannedAt = millis();
      portENTER_CRITICAL(&rfidPolicyMux);
      RfidPolicy policy = rfidPolicy;
      portEXIT_CRITICAL(&rfidPolicyMux);
      scan.phase = policy.phase;
      scan.cycle = policy.cycle;
      for (byte i = 0; i < mfrc522.uid.size && i < 10; ++i) {
        snprintf(scan.uid + i * 2, 3, "%02X", mfrc522.uid.uidByte[i]);
      }
      mfrc522.PICC_HaltA();
      mfrc522.PCD_StopCrypto1();
      Serial.printf("[RFID] UID=%s\n", scan.uid);
      if (policy.phase == GATE_IDLE || policy.phase == GATE_WAIT_LEAVE ||
          acceptsGuestScan(policy, scan)) {
        if (xQueueSend(rfidScanQueue, &scan, 0) != pdTRUE) {
          Serial.println("[RFID] Hang doi day, hay quet lai the.");
        }
      } else {
        Serial.println("[RFID] Bo qua the ngoai cua so check-in 15 giay.");
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
void updateRfidPolicy(GatePhase phase,uint32_t cycle,uint32_t startedAt) {
  portENTER_CRITICAL(&rfidPolicyMux);
  rfidPolicy={phase,cycle,startedAt};
  portEXIT_CRITICAL(&rfidPolicyMux);
}
void clearRfidScans() { if (rfidScanQueue) xQueueReset(rfidScanQueue); }
bool readRfidScan(RfidScanMessage &scan) {
  return rfidScanQueue && xQueueReceive(rfidScanQueue,&scan,0)==pdTRUE;
}
bool initGateRfid() {
  SPI.begin(RFID_SCK_PIN,RFID_MISO_PIN,RFID_MOSI_PIN,RFID_SS_PIN);
  mfrc522.PCD_Init(); delay(10);
  byte version=mfrc522.PCD_ReadRegister(MFRC522::VersionReg);
  // Some working clones report 0x82. Only absent/stuck SPI is rejected here.
  if (version==0 || version==0xFF) {
    Serial.printf("[RFID] LOI ket noi RC522, version=0x%02X.\n",version);
    return false;
  }
  rfidScanQueue=xQueueCreate(4,sizeof(RfidScanMessage));
  bool ok=rfidScanQueue && xTaskCreatePinnedToCore(rfidTask,"gateRfid",4096,
                                                nullptr,1,nullptr,0)==pdPASS;
  Serial.printf("[RFID] %s, version=0x%02X.\n",ok ? "OK" : "LOI task",version);
  return ok;
}
