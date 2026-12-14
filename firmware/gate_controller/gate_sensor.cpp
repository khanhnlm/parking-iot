#include "gate_sensor.h"
#include "gate_config.h"
float getDistanceCM() {
  // A high ECHO before TRIG is a stale pulse/stuck input, not a measurement.
  if (digitalRead(ECHO_PIN) == HIGH) return 999.0;
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration < 116 || duration > 23324) return 999.0; // usable 2..400 cm
  return (duration * 0.0343) / 2.0;
}
void initGateSensor() {
  pinMode(TRIG_PIN,OUTPUT); digitalWrite(TRIG_PIN,LOW);
  pinMode(ECHO_PIN,INPUT_PULLDOWN);
}
