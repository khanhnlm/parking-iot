"""Exercise the actual motor workflow with fake motion/actuator (GPIO32) and a pallet model.

python tests/generate_host_motor_test.py <temporary-output.cpp>
No hardware is accessed. The model rejects stacking pallets, picking empty
slots, or reversing the low/high pickup/drop sequence.
"""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1]
source = (root / "src/motor_task.h").read_text(encoding="utf-8")
queues = (root / "src/queues.h").read_text(encoding="utf-8")


def function(name):
    match = re.search(r"^inline bool " + name + r"\([^)]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(name)
    cursor, depth = match.end(), 1
    while depth:
        depth += (source[cursor] == "{") - (source[cursor] == "}")
        cursor += 1
    return source[match.start():cursor]


prelude = r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>
#include <cstring>
using QueueHandle_t = void *;
constexpr int PARK_FLOOR_COUNT=3, PARK_ANGLE_COUNT=4;
constexpr int pdTRUE=1;
size_t strlcpy(char *d,const char *s,size_t n){ std::snprintf(d,n,"%s",s); return std::strlen(s); }
uint32_t nowMs=0;
uint32_t millis(){ return nowMs; }
bool stopFlag=false;
bool parkStopFlag(){ return stopFlag; }
const char *reason="MOTION_OR_PALLET_FAILED";
const char *&motorFailureReason(){ return reason; }
struct SerialFake {
    void println(const char *) {}
    template<class... T> void printf(const char *, T...) {}
} Serial;
struct park_slot_t { int index; uint16_t extend_ms, retract_ms; };
struct Config { int pallet_extended = 0; } cfg;
Config &parkConfig() { return cfg; }
bool saveWorks=true;
bool parkConfigSave(Config *) { return saveWorks; }
park_slot_t slots[12];
park_slot_t &parkSlot(int floor, int angle) { return slots[floor * 4 + angle]; }
int position = 0, carriage = 0, extendedAt = -1;
bool high = false, extendedHigh = false, waited = false;
int inventory[12]; // 0: no pallet; 1: empty pallet; 2: vehicle on pallet
int moveCalls = 0, failMoveAt = 0;
std::vector<std::string> events;
bool motorGoToSlot(const park_slot_t &slot, bool targetHigh) {
    ++moveCalls;
    if (moveCalls == failMoveAt) { events.push_back("MOVE_FAIL"); return false; }
    // An extended shuttle may only lift/lower within its current slot.
    if (cfg.pallet_extended) assert(position == slot.index);
    position = slot.index; high = targetHigh;
    events.push_back("MOVE:" + std::to_string(position) + (high ? ":HIGH" : ":LOW"));
    return true;
}
bool motorGoTo(int floor, int angle, bool targetHigh = false) {
    return motorGoToSlot(parkSlot(floor, angle), targetHigh);
}
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(uint32_t ms) { nowMs += ms; }
int actCalls = 0;
bool actExtended = false;
void actuatorSet(bool extend) {
    ++actCalls;
    if (extend) {
        extendedAt = position; extendedHigh = high;
        if (position == 0 && high == false) assert(waited);
        events.push_back("EXTEND");
    } else {
        assert(extendedAt == position && extendedHigh != high);
        if (high) {
            assert(carriage == 0 && inventory[position] != 0);
            carriage = inventory[position]; inventory[position] = 0;
        } else {
            assert(carriage != 0 && inventory[position] == 0);
            inventory[position] = carriage; carriage = 0;
        }
        extendedAt = -1;
        events.push_back("RETRACT");
    }
    actExtended = extend;
}
void actuatorWait(uint32_t ms) { assert(ms == 5000); nowMs += ms; }
void reset() {
    nowMs=0; stopFlag=false; saveWorks=true;
    cfg = {}; position = carriage = 0; extendedAt = -1;
    high = extendedHigh = waited = false;
    actCalls = moveCalls = failMoveAt = 0;
    events.clear(); std::fill(inventory, inventory + 12, 0);
    for (int i = 0; i < 12; ++i) slots[i] = {i, PARK_EXTEND_MS, PARK_RETRACT_MS};
}
'''

exchange = r'''
int vehicleMode=0, exchangeAction=PARK_CMD_STORE;
QueueHandle_t motorToNetQueue(){ return nullptr; }
int xQueueSend(QueueHandle_t,const MotorStatusMsg *msg,uint32_t) {
    assert(msg->kind==1 && position==0 && !high && !cfg.pallet_extended);
    assert(carriage==0 && inventory[0]!=0);
    events.push_back("EXCHANGE"); return pdTRUE;
}
int xQueueReceive(QueueHandle_t,VehicleExchangeStatus *gate,uint32_t timeout) {
    if (!timeout) return 0;
    nowMs+=timeout;
    if (vehicleMode==2) return 0;
    if (vehicleMode==3) { stopFlag=true; return 0; }
    *gate={nowMs>=500, nowMs>=2000, vehicleMode==1};
    if (gate->cleared && !gate->rejected) {
        inventory[0]=exchangeAction==PARK_CMD_STORE ? 2 : 1;
        waited=true;
    }
    return pdTRUE;
}
'''
tests = r'''
int main() {
    ParkMoveCmd cmd{}; cmd.workflowVersion=2;
    // Every slot: check-in then checkout; xi lanh 5s moi lan, 8 lan moi lenh.
    for (int f=1; f<3; ++f) for(int a=0;a<4;++a) {
        reset(); cmd.targetFloor=f; cmd.targetDirection=a; cmd.commandType=PARK_CMD_STORE;
        int slot=f*4+a; inventory[slot]=1;
        vehicleMode=0; exchangeAction=PARK_CMD_STORE;
        assert(motorRunCommand(cmd));
        assert(inventory[slot]==2 && inventory[0]==0 && position==slot && !high && !cfg.pallet_extended && carriage==0);
        assert(events[0]=="MOVE:"+std::to_string(slot)+":LOW");
        assert(nowMs>=10500 && actCalls==8 && !actExtended);
        events.clear(); nowMs=0; waited=false; actCalls=0;
        cmd.commandType=PARK_CMD_RETRIEVE; exchangeAction=PARK_CMD_RETRIEVE;
        assert(motorRunCommand(cmd));
        assert(inventory[slot]==1 && inventory[0]==0 && position==slot && !high && carriage==0 && actCalls==8);
    }
    // Consecutive check-ins must not move the previously parked vehicle.
    reset(); inventory[4]=inventory[9]=1; cmd.commandType=PARK_CMD_STORE; exchangeAction=PARK_CMD_STORE;
    cmd.targetFloor=1;cmd.targetDirection=0;
    assert(motorRunCommand(cmd));
    waited=false;nowMs=0;cmd.targetFloor=2;cmd.targetDirection=1;
    assert(motorRunCommand(cmd));
    assert(inventory[4]==2 && inventory[9]==2 && inventory[0]==0 && position==9);
    // Dung khan cap trong luc cho xe: dung lai, khong nhat pallet lan nua.
    reset(); inventory[4]=1; vehicleMode=3; cmd.targetFloor=1; cmd.targetDirection=0;
    assert(!motorRunCommand(cmd));
    assert(actCalls==4 && position==0 && carriage==0);
    reset(); cmd.workflowVersion=1;
    assert(!motorRunCommand(cmd) && events.empty());
    cmd.workflowVersion=2;cmd.commandType=PARK_CMD_PREFETCH;
    assert(!motorRunCommand(cmd) && events.empty());
    puts("Per-slot workflow passed: 8 targets, pick/drop low/high, same-pallet return, consecutive jobs, >=10s gate wait, actuator 5s, e-stop.");
}
'''

definitions = "\n".join(re.findall(
    r"^#define PARK_(?:VEHICLE_WAIT_MS|EXCHANGE_TIMEOUT_MS|ENTRANCE_FLOOR|ENTRANCE_ANGLE)\s+\d+", source, re.M))
types = queues[queues.index("#define PARK_CMD_ID_LEN"):queues.index("// Dung ham tra ve")]
functions = "\n\n".join(function(name) for name in [
    "motorPalletExtend", "motorPalletRetract",
    "motorPickSlot", "motorDropSlot", "motorPick", "motorDrop", "motorWaitForVehicle", "motorRunCommand"])
geometry = (root / "src/park_coordinates.h").as_posix()
Path(sys.argv[1]).write_text(
    f'#include "{geometry}"\n' + definitions + "\n" + prelude + types + exchange + functions + tests,
    encoding="utf-8")
