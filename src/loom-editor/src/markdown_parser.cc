#include "loom/editor/markdown_parser.h"

#include <cctype>
#include <string>
#include <vector>

namespace loom::editor {

namespace {

bool is_list_marker(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
    ++i;
  }
  if (i + 1 < line.size() && line[i] == '-' && std::isspace(static_cast<unsigned char>(line[i + 1]))) {
    return true;
  }
  if (i + 2 < line.size() && std::isdigit(static_cast<unsigned char>(line[i])) &&
      line[i + 1] == '.' && std::isspace(static_cast<unsigned char>(line[i + 2]))) {
    return true;
  }
  return false;
}

bool is_code_fence(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
    ++i;
  }
  return i + 3 <= line.size() && line[i] == '`' && line[i + 1] == '`' && line[i + 2] == '`';
}

bool is_empty(const std::string& line) {
  for (char c : line) {
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      return false;
    }
  }
  return true;
}

bool starts_with_hashes(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && line[i] == '#') {
    ++i;
  }
  return i > 0 && i < line.size() && line[i] == ' ';
}

}  // namespace

bool MarkdownParser::parse(const std::string& text, ParseResult& result) {
  result.format = format();
  result.raw_text = text;
  result.elements.clear();

  std::vector<std::string> lines;
  size_t start = 0;
  while (start < text.size()) {
    const size_t end = text.find('\n', start);
    std::string line;
    if (end == std::string::npos) {
      line = text.substr(start);
      start = text.size();
    } else {
      line = text.substr(start, end - start);
      start = end + 1;
    }
    lines.push_back(line);
  }

  int current = 1;
  while (current <= static_cast<int>(lines.size())) {
    const std::string& line = lines[current - 1];
    if (is_code_fence(line)) {
      // collect code block
      std::string code;
      int start_line = current;
      ++current;
      while (current <= static_cast<int>(lines.size()) &&
             !is_code_fence(lines[current - 1])) {
        if (!code.empty()) code += "\n";
        code += lines[current - 1];
        ++current;
      }
      Element el;
      el.kind = "code";
      el.text = code;
      el.range.start_line = start_line;
      el.range.end_line = current;
      result.elements.push_back(el);
      ++current;
      continue;
    }
    if (starts_with_hashes(line)) {
      Element el;
      el.kind = "heading";
      el.text = line;
      el.range.start_line = current;
      el.range.end_line = current;
      result.elements.push_back(el);
      ++current;
      continue;
    }
    if (is_list_marker(line)) {
      Element el;
      el.kind = "list";
      el.text = line;
      el.range.start_line = current;
      el.range.end_line = current;
      result.elements.push_back(el);
      ++current;
      continue;
    }
    if (!is_empty(line)) {
      std::string paragraph;
      int start_line = current;
      while (current <= static_cast<int>(lines.size()) &&
             !is_empty(lines[current - 1]) &&
             !starts_with_hashes(lines[current - 1]) &&
             !is_list_marker(lines[current - 1]) &&
             !is_code_fence(lines[current - 1])) {
        if (!paragraph.empty()) paragraph += "\n";
        paragraph += lines[current - 1];
        ++current;
      }
      Element el;
      el.kind = "paragraph";
      el.text = paragraph;
      el.range.start_line = start_line;
      el.range.end_line = current;
      result.elements.push_back(el);
      continue;
    }
    ++current;
  }
  return true;
}

}  // namespace loom::editor