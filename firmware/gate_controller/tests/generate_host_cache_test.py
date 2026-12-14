"""Test actual snapshot accessors without threads, sockets, or a real board."""
from pathlib import Path
import re
import sys

source = (Path(__file__).resolve().parents[1] / "gate_backend.cpp").read_text(encoding="utf-8")


def extract(name):
    match = re.search(r"^(?:void|bool|int) " + name + r"\([^)]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(name)
    end, depth = match.end(), 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


prelude = r'''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
struct ExitCommand { char id[20]={}; char type[8]={}; char plate[32]={}; };
bool pollingEnabled=true,refreshRequested=false;
uint32_t generation=0,slotsAt=1000,exitAt=1000,now=1000;
uint32_t millis() { return now; }
int cachedSlots=12;
ExitCommand cachedCommand;
ServerReachability backendReachability, aiReachability;
'''
checks = r'''
int main() {
  backendReachability.completed(1000,false);
  backendReachability.completed(31000,false);
  backendReachability.completed(61000,false);
  now=61000; assert(serverConfigPortalNeeded()==1);
  aiReachability.completed(1000,false); aiReachability.completed(31000,false);
  aiReachability.completed(61000,false); assert(serverConfigPortalNeeded()==3);
  backendReachability.completed(61000,true); assert(serverConfigPortalNeeded()==2);
  setBackendPollingEnabled(false); assert(serverConfigPortalNeeded()==0);
  setBackendPollingEnabled(true); assert(serverConfigPortalNeeded()==0);
  generation=0; refreshRequested=false; now=1000;
  ExitCommand result;
  assert(cachedAvailableSlots()==12);
  assert(!readCachedExit(result));
  strcpy(cachedCommand.id,"42");
  strcpy(cachedCommand.plate,"92A123456");
  assert(readCachedExit(result) && strcmp(result.id,"42")==0);
  // A phase transition invalidates an in-flight poll's generation and payload.
  setBackendPollingEnabled(false);
  assert(generation==1 && !readCachedExit(result));
  setBackendPollingEnabled(false);
  assert(generation==1);
  setBackendPollingEnabled(true);
  assert(generation==2 && refreshRequested && !readCachedExit(result));
  strcpy(cachedCommand.id,"43");
  now=10999; assert(readCachedExit(result));
  now=11000; assert(!readCachedExit(result));
  now=30999; assert(cachedAvailableSlots()==12);
  now=31000; assert(cachedAvailableSlots()==-1);
  slotsAt=UINT32_MAX-1000; now=1000;
  assert(cachedAvailableSlots()==12);
  cachedSlots=-1; assert(cachedAvailableSlots()==-1);
  refreshRequested=false; requestBackendRefresh(); assert(refreshRequested);
  puts("Actual backend cache: phase invalidation, stale command/slot expiry and millis wrap passed.");
}
'''
functions = ("setBackendPollingEnabled", "requestBackendRefresh", "serverConfigPortalNeeded", "cachedAvailableSlots", "readCachedExit")
header=(Path(__file__).resolve().parents[1] / "gate_polling.h").as_posix()
Path(sys.argv[1]).write_text(f'#include "{header}"\n' + prelude + "\n\n".join(extract(n) for n in functions) + checks, encoding="utf-8")
