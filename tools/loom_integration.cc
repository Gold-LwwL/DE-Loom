// P7 integration CLI: application adapter, remote security, public services,
// FreeBSD probe, timeline comparison.
//
// Commands:
//   adapter <name>          -> create a simple adapter and start/stop
//   security allow|deny|cancel <operation> <subject>
//   services                -> probe public services
//   freebsd                 -> probe FreeBSD
//   timeline-compare <before> <after>

#include <cstdio>
#include <string>
#include <vector>

#include "loom/integration/application_adapter.h"
#include "loom/integration/freebsd_probe.h"
#include "loom/integration/public_services.h"
#include "loom/integration/remote_security.h"
#include "loom/integration/timeline_compare.h"

namespace {

class CliAdapter : public loom::integration::ApplicationAdapter {
 public:
  std::string name() const override { return "cli"; }
  loom::integration::ApplicationCapability capability() const override {
    return {"cli", "1.0", {"start", "stop"}};
  }
  bool start() override { return true; }
  bool perform(const std::string&) override { return true; }
  bool stop() override { return true; }
};

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
  if (args.empty()) {
    std::fprintf(stderr,
                  "usage: loom-integration <adapter|security|services|freebsd|timeline-compare>\n");
    return 2;
  }

  if (args[0] == "adapter") {
    CliAdapter adapter;
    std::printf("start=%d perform=%d stop=%d\n", (int)adapter.start(),
                (int)adapter.perform("ping"), (int)adapter.stop());
    return 0;
  }

  if (args[0] == "security") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: security <allow|deny|cancel> <operation> <subject>\n");
      return 2;
    }
    loom::integration::RemoteSecurity sec;
    sec.set_authenticated(true);
    if (args[1] == "allow") {
      sec.add_rule({args[2], args[3], loom::integration::AuthDecision::Allow, true});
    } else if (args[1] == "deny") {
      sec.add_rule({args[2], args[3], loom::integration::AuthDecision::Deny, true});
    } else if (args[1] == "cancel") {
      sec.cancel(args[3]);
    }
    const auto decision = sec.authorize(args[2], args[3]);
    std::printf("decision=%d\n", (int)decision);
    return 0;
  }

  if (args[0] == "services") {
    const auto reports = loom::integration::probe_public_services();
    for (const auto& r : reports) {
      std::printf("%s available=%d version=%s note=%s\n", r.name.c_str(),
                  (int)r.available, r.version.c_str(), r.note.c_str());
    }
    return 0;
  }

  if (args[0] == "freebsd") {
    loom::integration::FreebsdProbe probe;
    loom::integration::probe_freebsd(probe);
    std::printf("available=%d kernel=%s note=%s\n", (int)probe.available,
                probe.kernel_version.c_str(), probe.note.c_str());
    return 0;
  }

  if (args[0] == "timeline-compare") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: timeline-compare <before> <after>\n");
      return 2;
    }
    loom::platform::EventEnvelope e;
    e.event_type = args[1];
    e.occurred_at_ms = 1;
    std::vector<loom::platform::EventEnvelope> a = {e};
    std::vector<loom::platform::EventEnvelope> b = {e};
    const auto diff = loom::integration::compare_timeline(a, b);
    std::printf("equal=%d added=%d removed=%d changed=%d\n", (int)diff.equal,
                diff.added, diff.removed, diff.changed);
    return 0;
  }

  std::fprintf(stderr, "unknown command %s\n", args[0].c_str());
  return 2;
}
