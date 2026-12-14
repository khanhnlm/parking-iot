// Test doc lap cam bien sieu am HC-SR04 voi ESP32-S3.
//
// Dau noi:
//   HC-SR04 VCC  -> 5V
//   HC-SR04 GND  -> GND ESP32
//   HC-SR04 TRIG -> GPIO1
//   HC-SR04 ECHO -> cau phan ap 5V -> 3.3V -> GPIO14
//
// Cau phan ap goi y:
//   ECHO -- 1 kOhm --+-- GPIO14
//                    |
//                  2 kOhm
//                    |
//                   GND

constexpr uint8_t TRIG_PIN = 1;
constexpr uint8_t ECHO_PIN = 38;
constexpr unsigned long ECHO_TIMEOUT_US = 30000;

float readDistanceCm(unsigned long &echoDurationUs) {
  // Tao xung TRIG 10 us.
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Cho xung ECHO, toi da 30 ms (xap xi 5 m).
  echoDurationUs = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  if (echoDurationUs == 0) {
    return -1.0f;
  }

  // Van toc am thanh xap xi 0.0343 cm/us; chia 2 cho hanh trinh di-va-ve.
  return echoDurationUs * 0.0343f / 2.0f;
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  Serial.println();
  Serial.println("=== HC-SR04 TEST ===");
  Serial.println("TRIG = GPIO1, ECHO = GPIO14");
  Serial.println("Dat mot vat phang cach cam bien khoang 10-30 cm.");
}

void loop() {
  unsigned long echoDurationUs = 0;
  const float distanceCm = readDistanceCm(echoDurationUs);

  if (distanceCm < 0.0f) {
    Serial.println("KHONG CO ECHO (timeout) - kiem tra nguon, GND, TRIG, ECHO va cau phan ap.");
  } else if (distanceCm < 2.0f || distanceCm > 400.0f) {
    Serial.printf("Echo: %lu us | Khoang cach: %.1f cm | NGOAI TAM DO\n", echoDurationUs, distanceCm);
  } else {
    Serial.printf("Echo: %lu us | Khoang cach: %.1f cm | OK\n", echoDurationUs, distanceCm);
  }

  delay(500);
}
