#pragma once

#include <cstdint>
#include <string>

namespace loom::platform {

// Severity levels per docs/02 unified event envelope.
enum class Severity : int { Info = 0, Warning = 1, Error = 2, Critical = 3 };

// Unified event envelope per docs/02 "统一事件信封".
struct EventEnvelope {
  std::string event_id;
  std::string event_type;
  uint32_t schema_version = 1;
  int64_t occurred_at_ms = 0;
  int64_t observed_at_ms = 0;
  std::string source_id;
  std::string correlation_id;
  std::string causation_id;
  std::string payload;
  Severity severity = Severity::Info;
};

}  // namespace loom::platform
