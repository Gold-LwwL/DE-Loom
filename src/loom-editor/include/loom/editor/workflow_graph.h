#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::editor {

// Node / Port / Connection type system (docs/06 §5).
enum class PortDirection : uint8_t { Input, Output };

struct Port {
  std::string port_id;
  std::string name;
  PortDirection direction = PortDirection::Input;
  std::string type;      // e.g. "string", "number", "boolean"
};

struct Node {
  std::string node_id;
  std::string label;
  std::vector<Port> ports;
};

struct Connection {
  std::string connection_id;
  std::string source_node;
  std::string source_port;
  std::string target_node;
  std::string target_port;
};

struct WorkflowGraph {
  std::vector<Node> nodes;
  std::vector<Connection> connections;
};

// Validates the graph: ports exist, no self-loops, no duplicate connections.
bool validate_graph(const WorkflowGraph& graph, std::string* error = nullptr);

}  // namespace loom::editor