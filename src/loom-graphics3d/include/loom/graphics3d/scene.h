#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::graphics3d {

// Object identity + visual spec for a 3D spatial node.
struct ObjectSpec {
  std::string id;
  std::string name;
  int type = 0;  // 0=node, 1=axis, 2=grid, 3=connection
  double position[3] = {0, 0, 0};
  double rotation[3] = {0, 0, 0};
  double scale[3] = {1, 1, 1};
  int color = 0;  // 0=blue,1=green,2=red
  bool visible = true;
  bool selected = false;
};

// A spatial scene: world axes, ground grid, nodes and node-to-node
// connections. Data is shared with the 2D/3D view foundation (P1.5); the
// renderer only consumes this data (no conflicting data copy).
class Scene {
 public:
  struct Node {
    ObjectSpec spec;
  };

  Scene() = default;

  void add_node(const ObjectSpec& spec);

  // Removes all nodes and connections (data-driven views rebuild the scene).
  void clear();

  int node_count() const { return nodes_.size(); }
  bool has_node(int id) const;

  const ObjectSpec* find_node(int id) const;

  // World-space changes (nodes rotate/change position per requirement).
  void set_node_position(int id, double x, double y, double z);
  void set_node_position_by_id(const std::string& id, double x, double y,
                               double z);
  void set_node_rotation(int id, double r_x, double r_y, double r_z);
  void set_node_color(int id, int color);
  void set_node_scale(int id, double x, double y, double z);
  bool select_node(int id, bool selected);
  bool select_node_by_approximate_id(int id) { return select_node(id, true); }

  int selected_node_id() const { return selected_id_; }
  void set_selected(int id) { selected_id_ = id; }

  struct Connection {
    std::string from;
    std::string to;
  };
  void set_connection(int from, int to);
  void set_connection(const std::string& from, const std::string& to);
  bool has_connection(int from, int to) const;
  bool has_connection(const std::string& from, const std::string& to) const;

  void set_bounds(double min_x, double max_x, double min_y, double max_y);

  // Public accessors for the GLX renderer (layout bounds and connections).
  double bounds_min_x() const;
  double bounds_max_x() const;
  double bounds_min_y() const;
  double bounds_max_y() const;
  const std::vector<Connection>& connections() const;
  bool select_node_by_id(const std::string& id, bool selected);

  const std::vector<Node>& nodes() const { return nodes_; }

 private:
  std::vector<Node> nodes_;
  std::vector<Connection> connections_;
  int selected_id_ = -1;
  double bounds_min_x_ = -1e6;
  double bounds_max_x_ = 1e6;
  double bounds_min_y_ = -1e6;
  double bounds_max_y_ = 1e6;
};

}  // namespace loom::graphics3d
