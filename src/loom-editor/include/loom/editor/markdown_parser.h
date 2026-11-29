#pragma once

#include "loom/editor/parser_adapter.h"

namespace loom::editor {

// Markdown parser (subset): headings, paragraphs, lists, code fences.
// Produces source-mapped Element list.
class MarkdownParser : public ParserAdapter {
 public:
  std::string format() const override { return "markdown"; }

  bool parse(const std::string& text, ParseResult& result) override;
};

}  // namespace loom::editor
