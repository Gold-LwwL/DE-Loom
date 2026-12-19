#include "loom/graphics3d/scene.h"

#include <algorithm>
#include <string>

namespace loom::graphics3d {

void Scene::add_node(const ObjectSpec& spec) {
  nodes_.push_back(Node{spec});
}

void Scene::clear() {
  nodes_.clear();
  connections_.clear();
  selected_id_ = -1;
}

bool Scene::has_node(int id) const {
  return id >= 0 && std::find_if(nodes_.begin(), nodes_.end(),
                                  [id](const Node& n) { return n.spec.id == std::to_string(id); }) !=
         nodes_.end();
}

const ObjectSpec* Scene::find_node(int id) const {
  for (const auto& n : nodes_) {
    if (n.spec.id == std::to_string(id)) {
      return &n.spec;
    }
  }
  return nullptr;
}

void Scene::set_node_position(int id, double x, double y, double z) {
  auto it = std::find_if(nodes_.begin(), nodes_.end(),
                         [id](const Node& n) { return n.spec.id == std::to_string(id); });
  if (it == nodes_.end()) {
    return;
  }
  it->spec.position[0] = x;
  it->spec.position[1] = y;
  it->spec.position[2] = z;
}

void Scene::set_node_position_by_id(const std::string& id, double x, double y,
                                    double z) {
  for (auto& node : nodes_) {
    if (node.spec.id == id) {
      node.spec.position[0] = x;
      node.spec.position[1] = y;
      node.spec.position[2] = z;
      return;
    }
  }
}

void Scene::set_node_rotation(int id, double r_x, double r_y, double r_z) {
  auto it = std::find_if(nodes_.begin(), nodes_.end(),
                         [id](const Node& n) { return n.spec.id == std::to_string(id); });
  if (it == nodes_.end()) {
    return;
  }
  it->spec.rotation[0] = r_x;
  it->spec.rotation[1] = r_y;
  it->spec.rotation[2] = r_z;
}

void Scene::set_node_color(int id, int color) {
  auto it = std::find_if(nodes_.begin(), nodes_.end(),
                         [id](const Node& n) { return n.spec.id == std::to_string(id); });
  if (it == nodes_.end()) {
    return;
  }
  it->spec.color = color;
}

void Scene::set_node_scale(int id, double x, double y, double z) {
  auto it = std::find_if(nodes_.begin(), nodes_.end(),
                         [id](const Node& n) { return n.spec.id == std::to_string(id); });
  if (it == nodes_.end()) {
    return;
  }
  it->spec.scale[0] = x;
  it->spec.scale[1] = y;
  it->spec.scale[2] = z;
}

bool Scene::select_node(int id, bool selected) {
  selected_id_ = (selected && id >= 0) ? id : -1;
  for (auto& n : nodes_) {
    n.spec.selected = selected && n.spec.id == std::to_string(id);
  }
  return selected;
}

void Scene::set_connection(int from, int to) {
  set_connection(std::to_string(from), std::to_string(to));
}

void Scene::set_connection(const std::string& from, const std::string& to) {
  auto it = std::find_if(connections_.begin(), connections_.end(),
                         [&from, &to](const Connection& c) {
                           return (c.from == from && c.to == to) ||
                                  (c.from == to && c.to == from);
                         });
  if (it == connections_.end()) {
    connections_.push_back(Connection{from, to});
  }
}

bool Scene::has_connection(int from, int to) const {
  return has_connection(std::to_string(from), std::to_string(to));
}

bool Scene::has_connection(const std::string& from, const std::string& to) const {
  for (const auto& c : connections_) {
    if ((c.from == from && c.to == to) ||
        (c.from == to && c.to == from)) {
      return true;
    }
  }
  return false;
}

void Scene::set_bounds(double min_x, double max_x, double min_y, double max_y) {
  bounds_min_x_ = min_x;
  bounds_max_x_ = max_x;
  bounds_min_y_ = min_y;
  bounds_max_y_ = max_y;
}

double Scene::bounds_min_x() const { return bounds_min_x_; }
double Scene::bounds_max_x() const { return bounds_max_x_; }
double Scene::bounds_min_y() const { return bounds_min_y_; }
double Scene::bounds_max_y() const { return bounds_max_y_; }

const std::vector<Scene::Connection>& Scene::connections() const {
  return connections_;
}

bool Scene::select_node_by_id(const std::string& id, bool selected) {
  if (!selected || id.empty()) {
    selected_id_ = -1;
  } else {
    try {
      selected_id_ = std::stoi(id);
    } catch (const std::exception&) {
      // Non-numeric ids (e.g. named markers) have no integer selection id.
      selected_id_ = -1;
    }
  }
  for (auto& n : nodes_) {
    n.spec.selected = selected && n.spec.id == id;
  }
  return selected;
}

}  // namespace loom::graphics3d
