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

  // Time-range query (P8.3): arbitrary windows, type filter and ordering.
  for (int i = 0; i < 20; ++i) {
    EventEnvelope range_event;
    range_event.event_id = "range-" + std::to_string(i);
    range_event.event_type = i % 2 == 0 ? "range.even" : "range.odd";
    range_event.source_id = "loom-test";
    range_event.payload = "i=" + std::to_string(i);
    range_event.occurred_at_ms = 10000 + i * 100;
    assert(store.add_event(range_event));
  }
  std::vector<EventEnvelope> range_events;
  const int total =
      store.load_events_range(10000, 10000 + 19 * 100, range_events);
  assert(total == 20);
  assert(range_events.front().occurred_at_ms == 10000);
  assert(range_events.back().occurred_at_ms == 10000 + 19 * 100);
  // Ascending order.
  for (std::size_t i = 1; i < range_events.size(); ++i) {
    assert(range_events[i].occurred_at_ms >=
           range_events[i - 1].occurred_at_ms);
  }
  std::vector<EventEnvelope> even_events;
  assert(store.load_events_range(0, 100000, even_events, "range.even") == 10);
  std::vector<EventEnvelope> empty_range;
  assert(store.load_events_range(50000, 60000, empty_range) == 0);

  // Bounded per-type load (newest first) must not scan the whole table.
  std::vector<EventEnvelope> newest;
  assert(store.load_events_by_type("range.even", 3, newest) == 3);
  assert(newest.front().occurred_at_ms == 10000 + 18 * 100);

  // Long history (P8.7 test F): more than 1000 events, old data still
  // readable through a time-range query (no fixed-count truncation).
  for (int i = 0; i < 1200; ++i) {
    EventEnvelope long_event;
    long_event.event_id = "long-" + std::to_string(i);
    long_event.event_type = "long.history";
    long_event.source_id = "loom-test";
    long_event.payload = "i=" + std::to_string(i);
    long_event.occurred_at_ms = 20000 + i;
    assert(store.add_event(long_event));
  }
  std::vector<EventEnvelope> old_events;
  assert(store.load_events_range(20000, 20100, old_events) == 101);
  assert(old_events.front().event_id == "long-0");
  assert(old_events.back().event_id == "long-100");
  std::vector<EventEnvelope> all_long;
  assert(store.load_events_range(0, 9223372036854775807LL, all_long,
                                 "long.history") == 1200);

  store.close();
  std::printf("event_store_test OK\n");
  return 0;
}
