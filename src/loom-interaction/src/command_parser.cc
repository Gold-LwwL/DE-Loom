#include "loom/interaction/command_parser.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace loom::interaction {

namespace {

std::string to_lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

bool is_reserved(const std::string& token) {
  return token == "to" || token == "from" || token == "box" ||
         token == "target" || token == "object" || token == "into";
}

PermissionScope permission_for_verb(const std::string& verb) {
  if (verb == "app" || verb == "box" || verb == "scan" || verb == "reload" ||
      verb == "style" || verb == "theme" || verb == "speed" ||
      verb == "layout" || verb == "central" || verb == "dock" ||
      verb == "font" || verb == "color" || verb == "close" ||
      verb == "quit" || verb == "request" || verb == "answer" ||
      verb == "approve" || verb == "cancel" || verb == "run" ||
      verb == "move_object" || verb == "link_objects" || verb == "move" ||
      verb == "link" || verb == "timeline") {
    return PermissionScope::LocalReversible;
  }
  return PermissionScope::ReadOnly;
}

}  // namespace

std::vector<CommandParser::Token> CommandParser::tokenize(
    const std::string& line) {
  std::vector<Token> tokens;
  std::string current;
  bool quoted = false;
  bool in_quotes = false;

  auto flush = [&]() {
    if (!current.empty() || quoted) {
      tokens.push_back(Token{quoted, current});
      current.clear();
      quoted = false;
    }
  };

  for (size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (in_quotes) {
      if (c == '\\' && i + 1 < line.size()) {
        current += line[++i];
      } else if (c == '"') {
        in_quotes = false;
        quoted = true;
      } else {
        current += c;
      }
    } else if (c == '"') {
      if (!current.empty()) {
        flush();
      }
      in_quotes = true;
      quoted = true;
    } else if (std::isspace(static_cast<unsigned char>(c))) {
      flush();
    } else {
      current += c;
    }
  }
  flush();
  return tokens;
}

std::string CommandParser::hash_str(const std::string& value) {
  // Simple deterministic FNV-1a hash for operation ids (not security).
  unsigned long long h = 1469598103934665603ULL;
  for (unsigned char c : value) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  std::ostringstream oss;
  oss << std::hex << h;
  return oss.str();
}

std::vector<std::string> CommandParser::object_tokens(
    const std::vector<Token>& tokens) {
  std::vector<std::string> objects;
  for (size_t i = 1; i < tokens.size(); ++i) {
    if (is_reserved(tokens[i].text)) {
      continue;
    }
    objects.push_back(tokens[i].text);
  }
  return objects;
}

CommandParseResult CommandParser::parse(const std::string& line) {
  CommandParseResult result;
  const std::vector<Token> tokens = tokenize(line);
  if (tokens.empty()) {
    result.error = "empty command";
    return result;
  }

  const std::string verb = to_lower(tokens[0].text);
  Operation op;
  op.origin = OperationOrigin::Command;
  op.requested_by = "user";
  op.context_id = "default";
  op.permission_scope = permission_for_verb(verb);

  // Attribute form: name[ext] e.g. archive[7z].
  const size_t bracket = verb.find('[');
  if (bracket != std::string::npos && verb.back() == ']') {
    op.type = verb.substr(0, bracket);
    op.params["ext"] = verb.substr(bracket + 1, verb.size() - bracket - 2);
  } else {
    op.type = verb;
  }

  // Collect targets, and lift "to ..." clauses into params.
  std::vector<std::string> targets;
  for (size_t i = 1; i < tokens.size(); ++i) {
    const std::string& text = tokens[i].text;
    if (text == "to") {
      if (i + 1 < tokens.size() && tokens[i + 1].text == "box" &&
          i + 2 < tokens.size()) {
        op.params["to"] = "box " + tokens[i + 2].text;
        i += 2;
      } else if (i + 1 < tokens.size()) {
        op.params["to"] = tokens[i + 1].text;
        ++i;
      }
      continue;
    }
    if (is_reserved(text)) {
      continue;
    }
    targets.push_back(text);
  }
  op.targets = targets;
  op.operation_id = "op-" + hash_str(op.type + "|" + line);
  op.idempotency_key = op.operation_id;

  result.ok = true;
  result.line = line;
  result.operation = std::move(op);
  return result;
}

}  // namespace loom::interaction