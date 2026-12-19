// Unit tests for the P4 object/resource model: discovery, stable identity
// across renames, Box membership without copying/moving, permission errors
// visibility, symlink handling, tags and search.

#include "loom/object/object_store.h"
#include "loom/object/scanner.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <filesystem>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>

namespace {

int fail(const char* what) {
  std::printf("test_object: FAIL (%s)\n", what);
  return 1;
}

int run() {
  const std::string root = "/tmp/loom-p4-test";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  if (ec) {
    // A leftover unreadable directory may block recursive removal.
    ::chmod((root + "/perm").c_str(), 0755);
    ec.clear();
    std::filesystem::remove_all(root, ec);
  }
  if (ec) {
    return fail("cannot remove test root");
  }
  ::mkdir(root.c_str(), 0755);
  // Build a small tree.
  {
    const std::string a = root + "/a.txt";
    FILE* f = std::fopen(a.c_str(), "w");
    std::fputs("hello", f);
    std::fclose(f);
    const std::string b = root + "/b.sh";
    f = std::fopen(b.c_str(), "w");
    std::fputs("#!/bin/sh\necho hi\n", f);
    std::fclose(f);
    ::mkdir((root + "/sub").c_str(), 0755);
    const std::string c = root + "/sub/c.txt";
    f = std::fopen(c.c_str(), "w");
    std::fputs("nested", f);
    std::fclose(f);
    ::symlink("a.txt", (root + "/link").c_str());
    ::mkdir((root + "/perm").c_str(), 0755);
    ::chmod((root + "/perm").c_str(), 0);
  }

  loom::object::Scanner scanner;
  loom::object::ScanReport report = scanner.scan(root, "fs:test");
  if (report.objects.empty()) {
    return fail("no objects discovered");
  }

  bool has_file = false, has_link = false, has_nested = false;
  for (const auto& obj : report.objects) {
    if (obj.type == loom::object::ObjectType::File &&
        obj.path.find("/a.txt") != std::string::npos) {
      has_file = true;
    }
    if (obj.type == loom::object::ObjectType::Symlink &&
        obj.symlink_target == "a.txt") {
      has_link = true;
    }
    if (obj.path.find("/sub/c.txt") != std::string::npos) {
      has_nested = true;
    }
  }
  if (!has_file || !has_link || !has_nested) {
    return fail("discovery types/tree incomplete");
  }
  if (report.errors.empty()) {
    return fail("permission error not visible");
  }
  std::printf("test_object: discovery+errors PASS\n");

  loom::object::ObjectStore store;
  if (!store.open(root + "/objects.db")) {
    return fail("store open");
  }
  store.apply_objects(report.objects, report.errors, report.notes);

  // Find a.txt object id.
  std::string a_id;
  for (const auto& obj : store.load_all()) {
    if (obj.path.find("/a.txt") != std::string::npos) {
      a_id = obj.object_id;
    }
  }
  if (a_id.empty()) {
    return fail("a.txt not in store");
  }

  // Boxes: same object in two Boxes; file not copied/moved.
  store.create_box("box-a", "A", "");
  store.create_box("box-b", "B", "");
  store.add_to_box("box-a", a_id, "manual");
  store.add_to_box("box-b", a_id, "manual");
  const auto members_a = store.members("box-a");
  const auto members_b = store.members("box-b");
  if (members_a.size() != 1 || members_b.size() != 1) {
    return fail("box membership");
  }
  struct stat st;
  if (::stat((root + "/a.txt").c_str(), &st) != 0) {
    return fail("source file moved by Box membership");
  }
  std::printf("test_object: multi-box without move PASS\n");

  // Rename: identity preserved, path updated.
  ::rename((root + "/a.txt").c_str(), (root + "/a2.txt").c_str());
  loom::object::ScanReport after = scanner.scan(root, "fs:test");
  std::vector<std::string> notes;
  std::vector<loom::object::ScanError> errs;
  store.apply_objects(after.objects, errs, notes);
  bool rename_note = false;
  for (const auto& note : notes) {
    if (note.find("rename:") != std::string::npos) {
      rename_note = true;
    }
  }
  std::string a2_id;
  std::string a2_path;
  for (const auto& obj : store.load_all()) {
    if (obj.path.find("/a2.txt") != std::string::npos) {
      a2_id = obj.object_id;
      a2_path = obj.path;
    }
  }
  if (!rename_note || a2_id != a_id || a2_path.find("a2.txt") == std::string::npos) {
    return fail("rename identity preservation");
  }
  std::printf("test_object: rename identity PASS\n");

  // Tags + search.
  for (auto& obj : after.objects) {
    if (obj.object_id == a_id) {
      obj.tags.push_back("important");
    }
  }
  store.apply_objects(after.objects, errs, notes);
  const auto tags = store.tags_of(a_id);
  if (tags.size() != 1 || tags[0] != "important") {
    return fail("tags");
  }
  if (store.search("important").empty()) {
    return fail("search by tag");
  }
  if (store.search("a2.txt").empty()) {
    return fail("search by path");
  }
  std::printf("test_object: tags+search PASS\n");

  // Source file content unchanged by scans.
  FILE* f = std::fopen((root + "/b.sh").c_str(), "r");
  char buf[64] = {0};
  std::fread(buf, 1, sizeof(buf) - 1, f);
  std::fclose(f);
  if (std::string(buf).find("echo hi") == std::string::npos) {
    return fail("source file rewritten");
  }
  std::printf("test_object: no source rewrite PASS\n");

  // Rule-based Box.
  store.create_box("box-sh", "Shell scripts", "path=*.sh");
  const auto sh_members = store.members("box-sh");
  if (sh_members.empty()) {
    return fail("rule-based box membership");
  }
  std::printf("test_object: rule-based box PASS\n");

  // Persisted spatial transform and relations.
  assert(store.set_spatial_transform(a_id, 1.5, 2.5, 3.5, 0.1, 0.2, 0.3,
                                     1.1, 1.2, 1.3));
  double x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0, sx = 0, sy = 0, sz = 0;
  assert(store.get_spatial_transform(a_id, x, y, z, rx, ry, rz, sx, sy, sz));
  assert(x == 1.5 && y == 2.5 && z == 3.5 && sx == 1.1);
  std::string b_id;
  for (const auto& obj : store.load_all()) {
    if (obj.path.find("/b.sh") != std::string::npos) b_id = obj.object_id;
  }
  assert(!b_id.empty());
  assert(store.add_relation(a_id, b_id, "spatial", "test"));
  const auto relations = store.relations_of(a_id);
  assert(relations.size() == 1 && relations[0].to_object_id == b_id);
  std::printf("test_object: spatial+relations PASS\n");

  std::printf("test_object: overall PASS\n");
  return 0;
}

}  // namespace

int main() { return run(); }