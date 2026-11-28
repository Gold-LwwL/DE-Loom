// Unit test: EventBus publish/subscribe/dedup (docs/02).
#include "loom/platform/event_bus.h"

#include <cassert>
#include <cstdio>

int main() {
  using loom::platform::EventBus;
  using loom::platform::EventEnvelope;
  using loom::platform::Severity;

  EventBus bus;
  int delivered = 0;
  std::string last_payload;
  bus.subscribe("t1", [&](const EventEnvelope& e) {
    ++delivered;
    last_payload = e.payload;
  });

  EventEnvelope a;
  a.event_id = "e-1";
  a.event_type = "test.a";
  a.payload = "first";
  bus.publish(a);
  assert(delivered == 1);

  EventEnvelope b;
  b.event_id = "e-2";
  b.event_type = "test.b";
  b.payload = "second";
  bus.publish(b);
  assert(delivered == 2);
  assert(last_payload == "second");

  // Duplicate event id is ignored (idempotent delivery).
  bus.publish(a);
  assert(delivered == 2);
  assert(bus.published_count() == 2);

  std::printf("event_bus_test OK\n");
  return 0;
}
