// P4 object/resource CLI: scan, list, Boxes (manual/rule), tags, search,
// scan notes.
//
// Commands:
//   scan <dir>            -> scan and apply objects (read-only), print summary
//   list [query]          -> list objects (optionally filtered by query substring)
//   boxes <box-id>        -> show members
//   create-box <id> [name] [rule]
//   add-member <box-id> <object-id>
//   remove-member <box-id> <object-id>
//   tags <object-id>      -> list tags
//   search <query>        -> objects matching path/tag substring
//   notes                  -> print scan error notes (permission denied etc.)

#include "loom/object/object_store.h"
#include "loom/object/scanner.h"

#include <filesystem>
#include <cstdio>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

}  // namespace

int main(int argc, char** argv) {
  loom::object::Scanner scanner;
  loom::object::ObjectStore store;

  const char* home = ::getenv("HOME");
  const std::string store_dir =
      std::string(home != nullptr ? home : ".") + "/.loom/state";
  std::error_code ec;
  std::filesystem::create_directories(store_dir, ec);
  if (!store.open(store_dir + "/loom-objects.db")) {
    std::fprintf(stderr, "loom-objects: cannot open object store\n");
    return 2;
  }

  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) {
    args.push_back(argv[i]);
  }
  const std::string cmd = args[0];

  if (cmd == "scan") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: scan <dir>\n");
      return 2;
    }
    loom::object::ScanReport report =
        scanner.scan(args[1], "fs:");
    std::printf("scan %s: objects=%zu dirs=%d errors=%zu notes=%zu\n",
                args[1].c_str(), report.objects.size(), report.scanned_dirs,
                report.errors.size(), report.notes.size());
    for (const auto& note : report.notes) {
      std::printf("  note: %s\n", note.c_str());
    }
    for (const auto& err : report.errors) {
      std::printf("  error: %s (%s)\n", err.path.c_str(), err.reason.c_str());
    }
    store.apply_objects(report.objects, report.errors, report.notes);
    return 0;
  }

  if (cmd == "list" || cmd == "list ") {
    const std::string query = (args.size() > 1) ? args[1] : "";
    std::vector<loom::object::Object> objects = store.load_all();
    for (const auto& obj : objects) {
      if (!query.empty() &&
          (obj.path.find(query) != std::string::npos ||
           obj.identity.dev == 0 && obj.identity.ino == 0)) {
        continue;
      }
      std::printf("%s type=%s id=%s path=%s size=%lld\n",
                  obj.object_id.c_str(), loom::object::to_string(obj.type),
                  obj.object_id.c_str(), obj.path.c_str(),
                  static_cast<long long>(obj.size));
    }
    return 0;
  }

  if (cmd == "boxes") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: boxes <box-id>\n");
      return 2;
    }
    std::vector<std::string> members = store.members(args[1]);
    std::printf("box %s members: %zu\n", args[1].c_str(), members.size());
    for (const auto& m : members) {
      std::printf("  %s\n", m.c_str());
    }
    return 0;
  }

  if (cmd == "create-box") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: create-box <id> [name] [rule]\n");
      return 2;
    }
    std::string id = args[1];
    std::string name = (args.size() > 2) ? args[2] : "";
    std::string rule = (args.size() > 3) ? args[3] : "";
    if (!store.create_box(id, name, rule)) {
      std::fprintf(stderr, "failed to create box %s\n", id.c_str());
      return 1;
    }
    std::printf("created box %s\n", id.c_str());
    return 0;
  }

  if (cmd == "add-member") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: add-member <box-id> <object-id>\n");
      return 2;
    }
    if (!store.add_to_box(args[1], args[2], "manual")) {
      std::fprintf(stderr, "add-member failed\n");
      return 1;
    }
    std::printf("added %s to box %s\n", args[2].c_str(), args[1].c_str());
    return 0;
  }

  if (cmd == "remove-member") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: remove-member <box-id> <object-id>\n");
      return 2;
    }
    store.remove_from_box(args[1], args[2]);
    std::printf("removed %s from box %s\n", args[2].c_str(), args[1].c_str());
    return 0;
  }

  if (cmd == "tags") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: tags <object-id>\n");
      return 2;
    }
    std::vector<std::string> tags = store.tags_of(args[1]);
    for (const auto& t : tags) {
      std::printf("%s\n", t.c_str());
    }
    return 0;
  }

  if (cmd == "search") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: search <query>\n");
      return 2;
    }
    std::vector<std::string> ids = store.search(args[1]);
    for (const auto& id : ids) {
      std::printf("%s\n", id.c_str());
    }
    return 0;
  }

  if (cmd == "notes") {
    std::vector<loom::object::ScanError> notes = store.load_notes();
    if (notes.empty()) {
      std::printf("no scan notes\n");
      return 0;
    }
    for (const auto& n : notes) {
      std::printf("%s: %s\n", n.path.c_str(), n.reason.c_str());
    }
    return 0;
  }

  std::fprintf(stderr, "unknown command %s\n", cmd.c_str());
  return 2;
}
