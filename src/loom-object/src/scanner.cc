#include "loom/object/scanner.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

#include "loom/object/object.h"

namespace loom::object {

namespace {

ObjectIdentity identity_of(const struct ::stat& info) {
  ObjectIdentity id;
  id.dev = static_cast<uint64_t>(info.st_dev);
  id.ino = static_cast<uint64_t>(info.st_ino);
  return id;
}

std::string readlink_target(const std::string& path) {
  char buf[4096] = {0};
  const ssize_t len = ::readlink(path.c_str(), buf, sizeof(buf) - 1);
  if (len <= 0) {
    return {};
  }
  return std::string(buf, static_cast<size_t>(len));
}

std::string parent_path_of(const std::string& path) {
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == 0) {
    return std::string("/");
  }
  return path.substr(0, slash);
}

}  // namespace

Scanner::Scanner(ScanOptions options) : options_(std::move(options)) {}

ScanReport Scanner::scan(const std::string& root, const std::string& source) {
  ScanReport report;
  walk(root, source, report, 0);
  return report;
}

void Scanner::walk(const std::string& path, const std::string& source,
                   ScanReport& report, int depth) {
  struct ::stat info;
  if (::lstat(path.c_str(), &info) != 0) {
    report.errors.push_back(
        ScanError{path, std::string("stat failed: ") + std::strerror(errno),
                  errno});
    return;
  }

  if (depth > 0) {
    struct ::stat parent;
    if (::stat(parent_path_of(path).c_str(), &parent) == 0 &&
        parent.st_dev != info.st_dev) {
      report.notes.push_back("mount boundary at " + path);
      if (!options_.cross_filesystems) {
        return;
      }
    }
  }

  const bool is_link = S_ISLNK(info.st_mode) != 0;
  consider(path, info, source, report, depth, is_link);
  if (is_link && !options_.follow_symlinks) {
    return;
  }

  if (S_ISDIR(info.st_mode)) {
    DIR* dir = ::opendir(path.c_str());
    if (dir == nullptr) {
      report.errors.push_back(
          ScanError{path, std::string("open failed: ") + std::strerror(errno),
                    errno});
      return;
    }
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr) {
      const std::string name = entry->d_name;
      if (name == "." || name == "..") {
        continue;
      }
      if (name[0] == '.' && !options_.include_hidden) {
        continue;
      }
      const std::string child = path + "/" + name;
      walk(child, source, report, depth + 1);
      if (report.objects.size() >= static_cast<size_t>(options_.max_entries)) {
        report.notes.push_back("entry limit reached");
        break;
      }
    }
    ::closedir(dir);
  }
}

void Scanner::consider(const std::string& path, const struct ::stat& info,
                       const std::string& source, ScanReport& report, int depth,
                       bool is_link) {
  (void)depth;
  (void)is_link;
  Object obj;
  obj.identity = identity_of(info);
  obj.object_id = make_object_id(obj.identity);
  obj.source = source;
  obj.path = path;
  obj.mode = static_cast<uint32_t>(info.st_mode);
  obj.size = static_cast<int64_t>(info.st_size);
  obj.mtime_ms = static_cast<int64_t>(info.st_mtim.tv_sec) * 1000 +
                 info.st_mtim.tv_nsec / 1000000;

  if (S_ISDIR(info.st_mode)) {
    obj.type = ObjectType::Directory;
    report.scanned_dirs++;
  } else if (S_ISLNK(info.st_mode)) {
    obj.type = ObjectType::Symlink;
    obj.symlink_target = readlink_target(path);
  } else if (S_ISREG(info.st_mode)) {
    obj.type = ObjectType::File;
  } else if (S_ISCHR(info.st_mode) || S_ISBLK(info.st_mode)) {
    obj.type = ObjectType::Device;
  } else {
    obj.type = ObjectType::Unknown;
  }

  obj.state = ObjectState::Ok;
  report.objects.push_back(std::move(obj));
}

}  // namespace loom::object