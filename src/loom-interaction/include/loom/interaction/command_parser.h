#pragma once

#include "loom/interaction/operation.h"

#include <string>
#include <vector>

namespace loom::interaction {

// Parses natural command text into a unified Operation (docs/06).
//
// Grammar:
//   <verb> <object> [<object>...] [to <value>] [to box <name>] ...
//   <attr>[<extension>]     e.g. archive[7z]
//
// Reserved keywords in the object position (to, box, target, object) are skipped
// and moved into params ("to box Network" -> params {"to":"box Network"}).
//
// The parser produces a syntactically valid Operation; business meaning is
// checked by the Operation Engine handlers.
struct CommandParseResult {
  bool ok = false;
  Operation operation;
  std::string line;  // original command text
  std::string error;
};

class CommandParser {
 public:
  CommandParseResult parse(const std::string& line);

 private:
  struct Token {
    bool is_quoted;
    std::string text;
  };
  std::vector<Token> tokenize(const std::string& line);
  std::string hash_str(const std::string& value);
  std::vector<std::string> object_tokens(const std::vector<Token>& tokens);
};

}  // namespace loom::interaction
