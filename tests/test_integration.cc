// Unit tests for P7 Integration and Expansion: application adapter, remote
// security, public services, FreeBSD probe, timeline comparison.

#include <cstdio>
#include <string>
#include <vector>

#include "loom/integration/application_adapter.h"
#include "loom/integration/freebsd_probe.h"
#include "loom/integration/public_services.h"
#include "loom/integration/remote_security.h"
#include "loom/integration/timeline_compare.h"

namespace {

bool test_remote_security() {
  loom::integration::RemoteSecurity sec;
  sec.set_authenticated(true);
  sec.add_rule({"file.read", "/home/user", loom::integration::AuthDecision::Allow, true});
  bool ok = sec.authorize("file.read", "/home/user/docs") ==
            loom::integration::AuthDecision::Allow;
  ok = ok && sec.authorize("file.read", "/etc/passwd") ==
             loom::integration::AuthDecision::Deny;
  sec.cancel("/home/user");
  ok = ok && sec.authorize("file.read", "/home/user/docs") ==
             loom::integration::AuthDecision::Deny;
  std::printf("test_remote_security: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_public_services() {
  const auto reports = loom::integration::probe_public_services();
  bool found_math = false;
  for (const auto& r : reports) {
    if (r.name == "math") found_math = true;
  }
  const bool ok = found_math && !reports.empty();
  std::printf("test_public_services: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_freebsd_probe() {
  loom::integration::FreebsdProbe probe;
  const bool ok = !loom::integration::probe_freebsd(probe) || probe.available;
  std::printf("test_freebsd_probe: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_timeline_compare() {
  loom::platform::EventEnvelope e1;
  e1.event_type = "task.created";
  e1.occurred_at_ms = 1;
  std::vector<loom::platform::EventEnvelope> a = {e1};
  std::vector<loom::platform::EventEnvelope> b = {e1, e1};
  const auto diff = loom::integration::compare_timeline(a, b);
  bool ok = diff.removed == 0 && diff.added == 1;
  std::printf("test_timeline_compare: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_application_adapter() {
  class SimpleAdapter : public loom::integration::ApplicationAdapter {
   public:
    std::string name() const override { return "simple"; }
    loom::integration::ApplicationCapability capability() const override {
      return {"simple", "1.0", {"start", "stop"}};
    }
    bool start() override { return true; }
    bool perform(const std::string&) override { return true; }
    bool stop() override { return true; }
  };
  SimpleAdapter adapter;
  bool ok = adapter.start() && adapter.perform("ping") && adapter.stop();
  std::printf("test_application_adapter: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

}  // namespace

int main() {
  int rc = 0;
  if (!test_remote_security()) rc = 1;
  if (!test_public_services()) rc = 1;
  if (!test_freebsd_probe()) rc = 1;
  if (!test_timeline_compare()) rc = 1;
  if (!test_application_adapter()) rc = 1;
  return rc;
}