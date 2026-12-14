// Host test (khong can ESP32):
//   g++ -std=gnu++17 -Itests/stubs -Isrc tests/coordinates_test.cpp -o coord_test && ./coord_test
#include <cassert>
#include <cstdio>
#include "config_store.h"
static void upgradeTest(){
  LittleFS.files.clear(); // bat dau tu flash chi co park3.bin
  // simulate old park3.bin with extended pallet and arbitrary position
  park_config_t old; parkConfigSetDefaults(&old, 42); old.pallet_extended=1; old.lift_current_steps=5555;
  old.header.crc16 = crc16Ccitt(reinterpret_cast<uint8_t*>(&old)+4, sizeof(old)-4);
  LittleFS.begin(true,"/littlefs",10,"config"); LittleFS.mkdir("/config");
  File f=LittleFS.open(PARK_CONFIG_OLD_PATH,"w"); f.write(reinterpret_cast<const uint8_t*>(&old),sizeof(old)); f.close();
  park_config_t n; assert(parkConfigLoad(&n));
  assert(!parkOriginsReady(&n));
  assert(n.fault==0 && n.pallet_extended==1 && n.lift_current_steps==0 && n.header.device_id==42);
  park_config_t again; assert(parkConfigLoad(&again)); assert(again.fault==0); // now from park4 (khoa loi da bo)
  
}

int main(){
  park_config_t c; parkConfigSetDefaults(&c, 7);
  int32_t low[3]={0,32000,64000}, ang[4]={0,800,1600,-800};
  for(int f=0;f<3;f++)for(int a=0;a<4;a++){auto&s=c.slots[parkSlotIndex(f,a)];
    assert(s.low_steps==low[f]); assert(s.high_steps==low[f]+6000); assert(s.angle_steps==ang[a]);
    assert(s.extend_ms==18000&&s.retract_ms==19000); assert(parkSlotReady(&c,f,a));}
  assert(parkOriginsReady(&c));
  assert(c.travel_angle_steps==0 && c.travel_calibrated==1);
  assert(c.lift_current_steps==0 && c.rotate_current_steps==0 && c.fault==0);
  assert(parkRotateInRange(-800)&&parkRotateInRange(1600)&&!parkRotateInRange(2400)&&!parkRotateInRange(-801));
  // save -> load roundtrip
  c.lift_current_steps=12345; c.slots[0].low_steps=999; assert(parkConfigSave(&c));
  park_config_t d; assert(parkConfigLoad(&d)); assert(d.lift_current_steps==12345); assert(d.slots[0].low_steps==0); assert(d.fault==0);
  // out-of-range rotate -> fault
  d.rotate_current_steps=2400; assert(parkConfigSave(&d)); park_config_t e; assert(parkConfigLoad(&e)); assert(e.fault==0); // khoa loi da bo, chi canh bao
  upgradeTest();
  puts("ALL OK");
}
