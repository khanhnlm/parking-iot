#include "../gate_polling.h"
#include <assert.h>
#include <stdio.h>

int main() {
  ServerReachability health;
  assert(!health.needsConfiguration(100000));
  health.completed(1000,false);
  health.completed(11000,false);
  assert(!health.needsConfiguration(61000)); // Two attempts are not enough.
  health.completed(60999,false);
  assert(!health.needsConfiguration(60999));
  health.completed(61000,false);
  assert(health.needsConfiguration(61000));
  assert(!health.needsConfiguration(91000)); // Ignore stale observations.
  health.completed(62000,true);
  assert(!health.needsConfiguration(62000));
  health.completed(70000,false); health.completed(130000,false); health.completed(140000,false);
  assert(health.needsConfiguration(140000));
  health.reset(); assert(!health.needsConfiguration(140000));
  health.completed(UINT32_MAX-30000,false);
  health.completed(UINT32_MAX-10000,false);
  health.completed(29999,false);
  assert(health.needsConfiguration(29999));
  PollSchedule poll;
  assert(poll.due(0));
  poll.completed(1000, false, 2000);
  assert(!poll.due(3999) && poll.due(4000));
  poll.completed(4000, false, 2000);
  assert(!poll.due(9999) && poll.due(10000));
  poll.completed(10000, false, 2000);
  assert(!poll.due(21999) && poll.due(22000));
  // A long outage stays bounded; it cannot flood the server or wrap an exponent.
  for (int i=0;i<300;++i) poll.completed(22000,false,2000);
  assert(!poll.due(33999) && poll.due(34000));
  poll.completed(34000,true,2000);
  assert(!poll.due(35999) && poll.due(36000));
  poll.completed(UINT32_MAX-1000,true,2000);
  assert(!poll.due(998) && poll.due(999));
  poll.completed(1000,true,10000);
  assert(!poll.due(10999) && poll.due(11000));
  puts("Polling: normal cadence, failure backoff, recovery, long outage and millis wrap passed.");
}
