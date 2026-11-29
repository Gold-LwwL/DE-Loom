#include "loom/object/object.h"

namespace loom::object {

const char* to_string(ObjectType type) {
  switch (type) {
    case ObjectType::File: return "file";
    case ObjectType::Directory: return "directory";
    case ObjectType::Symlink: return "symlink";
    case ObjectType::Application: return "app";
    case ObjectType::Device: return "device";
    case ObjectType::Task: return "task";
    case ObjectType::Document: return "document";
    case ObjectType::Model: return "model";
    case ObjectType::Dataset: return "dataset";
    case ObjectType::Unknown: return "unknown";
  }
  return "unknown";
}

bool from_string(const std::string& text, ObjectType& out) {
  if (text == "file") out = ObjectType::File;
  else if (text == "directory") out = ObjectType::Directory;
  else if (text == "symlink") out = ObjectType::Symlink;
  else if (text == "app") out = ObjectType::Application;
  else if (text == "device") out = ObjectType::Device;
  else if (text == "task") out = ObjectType::Task;
  else if (text == "document") out = ObjectType::Document;
  else if (text == "model") out = ObjectType::Model;
  else if (text == "dataset") out = ObjectType::Dataset;
  else if (text == "unknown") out = ObjectType::Unknown;
  else return false;
  return true;
}

int type_id(ObjectType type) { return static_cast<int>(type); }

bool type_from_id(int id, ObjectType& out) {
  if (id < 0 || id > static_cast<int>(ObjectType::Unknown)) {
    return false;
  }
  out = static_cast<ObjectType>(id);
  return true;
}

std::string make_object_id(const ObjectIdentity& identity) {
  return "obj-" + std::to_string(identity.dev) + "-" +
         std::to_string(identity.ino);
}

}  // namespace loom::object