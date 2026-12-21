// Unit tests for the manual module: Markdown rendering, book loading and
// static HTML book generation.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "loom/manual/manual.h"

namespace {

bool test_markdown_to_html() {
  const std::string markdown =
      "# Title\n"
      "\n"
      "A **bold** and *italic* and `code` and [link](https://example.com).\n"
      "\n"
      "- item one\n"
      "- item two\n"
      "\n"
      "1. first\n"
      "2. second\n"
      "\n"
      "> quoted\n"
      "\n"
      "```\n"
      "code line\n"
      "```\n"
      "\n"
      "| A | B |\n"
      "| --- | --- |\n"
      "| 1 | 2 |\n";
  const std::string html = loom::manual::markdown_to_html(markdown);
  const char* expected[] = {
      "<h1", "<strong>bold</strong>", "<em>italic</em>", "<code>code</code>",
      "<a href=\"https://example.com\">link</a>", "<ul>", "<li>item one</li>",
      "<ol>", "<li>first</li>", "<blockquote>", "<pre><code>", "<table>",
      "<th>A</th>", "<td>1</td>"};
  for (const char* needle : expected) {
    if (html.find(needle) == std::string::npos) {
      std::fprintf(stderr, "markdown_to_html missing: %s\n", needle);
      return false;
    }
  }
  return true;
}

bool test_load_book() {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "loom-manual-test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    std::ofstream first(dir / "01-first.md");
    first << "# First Chapter\n\nHello.\n";
  }
  {
    std::ofstream second(dir / "02-second.md");
    second << "# Second Chapter\n\nWorld.\n";
  }
  loom::manual::Book book;
  std::string error;
  if (!loom::manual::load_book(dir.string(), book, error)) {
    std::fprintf(stderr, "load_book failed: %s\n", error.c_str());
    return false;
  }
  if (book.chapters.size() != 2) {
    std::fprintf(stderr, "load_book chapters=%zu\n", book.chapters.size());
    return false;
  }
  if (book.chapters[0].id != "01-first" ||
      book.chapters[0].title != "First Chapter") {
    std::fprintf(stderr, "first chapter wrong: %s / %s\n",
                 book.chapters[0].id.c_str(), book.chapters[0].title.c_str());
    return false;
  }
  if (book.chapters[1].id != "02-second" ||
      book.chapters[1].title != "Second Chapter") {
    std::fprintf(stderr, "second chapter wrong: %s / %s\n",
                 book.chapters[1].id.c_str(), book.chapters[1].title.c_str());
    return false;
  }
  std::filesystem::remove_all(dir);
  return true;
}

bool test_plain_text() {
  loom::manual::Chapter chapter;
  chapter.markdown =
      "# Heading\n\n- item **bold**\n\n```\ncode\n```\n\n> quote\n";
  const std::string text = loom::manual::chapter_plain_text(chapter);
  if (text.find("Heading") == std::string::npos ||
      text.find("• item bold") == std::string::npos ||
      text.find("code") == std::string::npos ||
      text.find("quote") == std::string::npos) {
    std::fprintf(stderr, "plain text wrong:\n%s\n", text.c_str());
    return false;
  }
  return true;
}

bool test_build_html() {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "loom-manual-build-test";
  const std::filesystem::path out =
      std::filesystem::temp_directory_path() / "loom-manual-build-out";
  std::filesystem::remove_all(dir);
  std::filesystem::remove_all(out);
  std::filesystem::create_directories(dir);
  {
    std::ofstream first(dir / "00-index.md");
    first << "# Index\n\nWelcome.\n";
  }
  {
    std::ofstream second(dir / "01-next.md");
    second << "# Next\n\nBody.\n";
  }
  std::string error;
  if (!loom::manual::build_html(dir.string(), out.string(), error)) {
    std::fprintf(stderr, "build_html failed: %s\n", error.c_str());
    return false;
  }
  const char* files[] = {"index.html", "00-index.html", "01-next.html",
                         "manual.html", "style.css"};
  for (const char* name : files) {
    if (!std::filesystem::exists(out / name)) {
      std::fprintf(stderr, "build_html missing: %s\n", name);
      return false;
    }
  }
  std::ifstream index(out / "index.html");
  std::string content((std::istreambuf_iterator<char>(index)),
                      std::istreambuf_iterator<char>());
  if (content.find("00-index.html") == std::string::npos ||
      content.find("01-next.html") == std::string::npos) {
    std::fprintf(stderr, "index.html missing chapter links\n");
    return false;
  }
  std::filesystem::remove_all(dir);
  std::filesystem::remove_all(out);
  return true;
}

}  // namespace

int main() {
  if (!test_markdown_to_html()) {
    return 1;
  }
  if (!test_load_book()) {
    return 1;
  }
  if (!test_plain_text()) {
    return 1;
  }
  if (!test_build_html()) {
    return 1;
  }
  std::printf("test_manual: all tests passed\n");
  return 0;
}
