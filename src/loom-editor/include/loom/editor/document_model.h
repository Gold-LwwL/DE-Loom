#pragma once

#include <string>
#include <vector>

#include "loom/editor/parser_adapter.h"

namespace loom::editor {

// Shared document model for Text/Structured dual views (docs/05 §4).
// Text view edits raw text; Structured view edits Elements. Both share this
// model so structural changes map back to text and vice versa.
class DocumentModel {
 public:
  DocumentModel() = default;

  // Loads from raw text with the given format.
  bool load(const std::string& format, const std::string& text);

  const ParseResult& parse_result() const { return result_; }

  // Updates the raw text and re-parses. Returns false on parse failure;
  // the model is left unchanged.
  bool update_text(const std::string& text);

  // Structural edit: replaces an element's text, then reserializes to
  // raw text. Returns false if the element index is out of range.
  bool set_element_text(size_t index, const std::string& text);

  const std::string& text() const { return result_.raw_text; }

 private:
  ParseResult result_;
};

}  // namespace loom::editor
