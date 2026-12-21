#pragma once

#include <string>
#include <vector>

namespace loom::manual {

// One manual chapter loaded from a Markdown file.
struct Chapter {
  std::string id;        // stable filename stem, used in HTML links
  std::string title;     // first Markdown heading, or the filename stem
  std::string markdown;  // raw Markdown source
  std::string html;      // rendered chapter body
};

// A manual book: ordered chapters plus shared metadata.
struct Book {
  std::string title = "Loom DE 手册";
  std::vector<Chapter> chapters;
};

// Loads every *.md file in `manual_dir`, sorted by filename.
bool load_book(const std::string& manual_dir, Book& book, std::string& error);

// Converts a Markdown subset to HTML. Supports headings, paragraphs, lists,
// blockquotes, fenced code, links, images, bold/italic and inline code.
std::string markdown_to_html(const std::string& markdown);

// Plain-text rendering used by the desktop central HUD.
std::string chapter_plain_text(const Chapter& chapter);

// Builds a multi-page HTML book:
//   <out_dir>/index.html
//   <out_dir>/<chapter-id>.html
//   <out_dir>/manual.html   (single-page book)
//   <out_dir>/style.css
bool build_html(const std::string& manual_dir, const std::string& out_dir,
                std::string& error);

}  // namespace loom::manual
