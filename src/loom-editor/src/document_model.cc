#include "loom/editor/document_model.h"

#include "loom/editor/markdown_parser.h"

#include <cstddef>

namespace loom::editor {

namespace {

size_t line_start(const std::string& text, int line) {
  size_t pos = 0;
  for (int i = 1; i < line && pos < text.size(); ++i) {
    const size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) {
      return text.size();
    }
    pos = nl + 1;
  }
  return pos;
}

size_t line_end(const std::string& text, int line) {
  size_t pos = 0;
  for (int i = 1; i < line && pos < text.size(); ++i) {
    const size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) {
      return text.size();
    }
    pos = nl + 1;
  }
  const size_t nl = text.find('\n', pos);
  return nl == std::string::npos ? text.size() : nl;
}

}  // namespace

bool DocumentModel::load(const std::string& format, const std::string& text) {
  // Select parser by format; currently only markdown is supported.
  if (format != "markdown") {
    return false;
  }
  MarkdownParser parser;
  ParseResult result;
  if (!parser.parse(text, result)) {
    return false;
  }
  result_ = std::move(result);
  return true;
}

bool DocumentModel::update_text(const std::string& text) {
  // Re-parse; on failure keep the old model.
  ParseResult result;
  result.raw_text = text;
  if (result_.format == "markdown") {
    MarkdownParser parser;
    if (!parser.parse(text, result)) {
      return false;
    }
  } else {
    return false;
  }
  result_ = std::move(result);
  return true;
}

bool DocumentModel::set_element_text(size_t index, const std::string& text) {
  if (index >= result_.elements.size()) {
    return false;
  }
  Element& element = result_.elements[index];
  element.text = text;

  // Replace the element's source lines in the raw text.
  std::string& raw = result_.raw_text;
  const size_t start = line_start(raw, element.range.start_line);
  const size_t end = line_end(raw, element.range.end_line);
  if (start >= raw.size() || end > raw.size() || end <= start) {
    return false;
  }
  raw.replace(start, end - start, text);
  return true;
}

}  // namespace loom::editor
