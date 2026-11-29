#pragma once

#include <string>
#include <vector>

namespace loom::editor {

// Source location: 1-based line/column in the original text.
struct SourcePosition {
  int line = 1;
  int column = 1;
};

// A range in the original text (inclusive line range).
struct SourceRange {
  int start_line = 1;
  int end_line = 1;
};

// A structured element parsed from a native file, with source mapping.
struct Element {
  std::string kind;          // "heading", "paragraph", "list", "code", ...
  std::string text;
  SourceRange range;
};

// A parse result: elements + raw text + format identifier.
struct ParseResult {
  std::vector<Element> elements;
  std::string raw_text;
  std::string format;        // "markdown", ...
};

// Parser Adapter: converts a native text format into a structured model
// with source mapping (docs/05 §4). Implementations must be deterministic
// and must not modify the input.
class ParserAdapter {
 public:
  virtual ~ParserAdapter() = default;

  virtual std::string format() const = 0;

  // Parses text. Returns false on error; the input is never modified.
  virtual bool parse(const std::string& text, ParseResult& result) = 0;
};

}  // namespace loom::editor
