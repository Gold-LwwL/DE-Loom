// Unit test: EventStore persistence (docs/12: events versioned, replayable).
#include "loom/platform/event_store.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

int main() {
  using loom::platform::EventEnvelope;
  using loom::platform::EventStore;
  using loom::platform::Severity;

  const char* db_path = "/tmp/loom-p0-test/events.db";
  ::mkdir("/tmp/loom-p0-test", 0755);
  ::unlink(db_path);

  EventStore store;
  assert(store.open(db_path));

  EventEnvelope e;
  e.event_id = "evt-1";
  e.event_type = "test.persist";
  e.schema_version = 1;
  e.source_id = "loom-brain";
  e.payload = "hello";
  e.severity = Severity::Warning;
  e.occurred_at_ms = 1000;
  assert(store.add_event(e));

  // New enrichment columns (observed_at_ms, correlation_id, causation_id)
  // must persist and round-trip (docs/12 event history).
  e.observed_at_ms = 555;
  e.correlation_id = "corr-1";
  e.causation_id = "caus-1";
  assert(store.add_event(e));

  // Idempotent: same event id does not create a second row.
  assert(store.add_event(e));

  std::vector<EventEnvelope> loaded;
  int count = store.load_events(10, loaded);
  assert(count == 1);
  assert(loaded.size() == 1);
  assert(loaded[0].event_id == "evt-1");
  assert(loaded[0].payload == "hello");
  assert(loaded[0].severity == Severity::Warning);
  assert(loaded[0].schema_version == 1);
  assert(loaded[0].occurred_at_ms == 1000);
  assert(loaded[0].source_id == "loom-brain");
  assert(loaded[0].observed_at_ms == 555);
  assert(loaded[0].correlation_id == "corr-1");
  assert(loaded[0].causation_id == "caus-1");

  e.event_id = "evt-2";
  e.payload = "object:abc";
  assert(store.add_event(e));
  std::vector<EventEnvelope> matched;
  assert(store.load_events_matching("abc", matched) == 1);
  assert(matched[0].event_id == "evt-2");

  store.close();
  std::printf("event_store_test OK\n");
  return 0;
}
