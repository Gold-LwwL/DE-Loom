#include "loom/manual/manual.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace loom::manual {

namespace {

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  while (begin < text.size() &&
         std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  std::size_t end = text.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

bool starts_with(const std::string& text, const std::string& prefix) {
  return text.rfind(prefix, 0) == 0;
}

std::string escape_html(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (char ch : text) {
    switch (ch) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += ch; break;
    }
  }
  return out;
}

std::string emphasis(const std::string& text, const std::string& marker,
                     const std::string& open, const std::string& close) {
  std::string out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t start = text.find(marker, pos);
    if (start == std::string::npos) {
      out += text.substr(pos);
      break;
    }
    const std::size_t end = text.find(marker, start + marker.size());
    if (end == std::string::npos) {
      out += text.substr(pos);
      break;
    }
    out += text.substr(pos, start - pos);
    out += open;
    out += text.substr(start + marker.size(), end - start - marker.size());
    out += close;
    pos = end + marker.size();
  }
  return out;
}

std::string format_links(const std::string& text) {
  std::string out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    if (text[pos] == '!' && pos + 1 < text.size() && text[pos + 1] == '[') {
      const std::size_t close = text.find("](", pos + 2);
      if (close != std::string::npos) {
        const std::size_t end = text.find(')', close + 2);
        if (end != std::string::npos) {
          const std::string alt = text.substr(pos + 2, close - pos - 2);
          const std::string src = text.substr(close + 2, end - close - 2);
          out += "<img src=\"" + escape_html(src) + "\" alt=\"" +
                 escape_html(alt) + "\">";
          pos = end + 1;
          continue;
        }
      }
    }
    if (text[pos] == '[') {
      const std::size_t close = text.find("](", pos + 1);
      if (close != std::string::npos) {
        const std::size_t end = text.find(')', close + 2);
        if (end != std::string::npos) {
          const std::string label = text.substr(pos + 1, close - pos - 1);
          const std::string href = text.substr(close + 2, end - close - 2);
          out += "<a href=\"" + escape_html(href) + "\">" + label + "</a>";
          pos = end + 1;
          continue;
        }
      }
    }
    out += text[pos++];
  }
  return out;
}

std::string inline_html(const std::string& text) {
  const std::string escaped = escape_html(text);
  std::string out;
  std::size_t pos = 0;
  while (pos < escaped.size()) {
    const std::size_t tick = escaped.find('`', pos);
    if (tick == std::string::npos) {
      out += format_links(emphasis(emphasis(emphasis(
          escaped.substr(pos), "**", "<strong>", "</strong>"),
          "*", "<em>", "</em>"), "~~", "<del>", "</del>"));
      break;
    }
    out += format_links(emphasis(emphasis(emphasis(
        escaped.substr(pos, tick - pos), "**", "<strong>", "</strong>"),
        "*", "<em>", "</em>"), "~~", "<del>", "</del>"));
    const std::size_t end = escaped.find('`', tick + 1);
    if (end == std::string::npos) {
      out += escaped.substr(tick);
      break;
    }
    out += "<code>" + escaped.substr(tick + 1, end - tick - 1) + "</code>";
    pos = end + 1;
  }
  return out;
}

std::vector<std::string> split_lines(const std::string& text) {
  std::vector<std::string> lines;
  std::string line;
  std::istringstream stream(text);
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(line);
  }
  return lines;
}

std::string extract_title(const std::string& markdown,
                          const std::string& fallback) {
  for (const std::string& line : split_lines(markdown)) {
    const std::string text = trim(line);
    if (starts_with(text, "# ")) {
      return trim(text.substr(2));
    }
    if (starts_with(text, "## ")) {
      return trim(text.substr(3));
    }
  }
  return fallback;
}

std::string strip_inline(const std::string& text) {
  std::string out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    if (text[pos] == '!' && pos + 1 < text.size() && text[pos + 1] == '[') {
      const std::size_t close = text.find("](", pos + 2);
      if (close != std::string::npos) {
        const std::size_t end = text.find(')', close + 2);
        if (end != std::string::npos) {
          out += text.substr(pos + 2, close - pos - 2);
          pos = end + 1;
          continue;
        }
      }
    }
    if (text[pos] == '[') {
      const std::size_t close = text.find("](", pos + 1);
      if (close != std::string::npos) {
        const std::size_t end = text.find(')', close + 2);
        if (end != std::string::npos) {
          out += text.substr(pos + 1, close - pos - 1);
          pos = end + 1;
          continue;
        }
      }
    }
    if (text[pos] == '`' || text[pos] == '*' || text[pos] == '~') {
      ++pos;
      continue;
    }
    out += text[pos++];
  }
  return out;
}

std::string page_html(const Book& book, const std::string& title,
                      const std::string& content, const std::string& active_id,
                      const Chapter* prev, const Chapter* next) {
  std::string nav;
  for (const Chapter& chapter : book.chapters) {
    nav += "<li><a href=\"" + chapter.id + ".html\"";
    if (chapter.id == active_id) {
      nav += " class=\"active\"";
    }
    nav += ">" + escape_html(chapter.title) + "</a></li>\n";
  }
  std::string pager;
  if (prev != nullptr) {
    pager += "<a class=\"prev\" href=\"" + prev->id + ".html\">← " +
             escape_html(prev->title) + "</a>";
  }
  if (next != nullptr) {
    pager += "<a class=\"next\" href=\"" + next->id + ".html\">" +
             escape_html(next->title) + " →</a>";
  }
  std::string html;
  html += "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n";
  html += "<meta charset=\"utf-8\">\n";
  html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
  html += "<title>" + escape_html(title) + " · " + escape_html(book.title) +
          "</title>\n";
  html += "<link rel=\"stylesheet\" href=\"style.css\">\n";
  html += "</head>\n<body>\n<div class=\"layout\">\n";
  html += "<nav class=\"sidebar\">\n<h1>" + escape_html(book.title) +
          "</h1>\n<ul>\n" + nav + "</ul>\n</nav>\n";
  html += "<main>\n" + content + "\n";
  if (!pager.empty()) {
    html += "<div class=\"nav\">" + pager + "</div>\n";
  }
  html += "</main>\n</div>\n</body>\n</html>\n";
  return html;
}

std::string index_html(const Book& book) {
  std::string content = "<h1>" + escape_html(book.title) + "</h1>\n";
  content += "<p class=\"lead\">Loom DE 使用手册。左侧选择章节，或使用 "
             "<code>manual</code> 命令在桌面中央区域阅读。</p>\n";
  for (const Chapter& chapter : book.chapters) {
    content += "<h2><a href=\"" + chapter.id + ".html\">" +
               escape_html(chapter.title) + "</a></h2>\n";
  }
  return page_html(book, "目录", content, std::string(), nullptr, nullptr);
}

std::string chapter_html(const Book& book, const Chapter& chapter,
                         const Chapter* prev, const Chapter* next) {
  return page_html(book, chapter.title, chapter.html, chapter.id, prev, next);
}

std::string single_page_html(const Book& book) {
  std::string content = "<h1>" + escape_html(book.title) + "</h1>\n";
  for (const Chapter& chapter : book.chapters) {
    content += "<section id=\"" + chapter.id + "\">\n" + chapter.html +
               "\n</section>\n";
  }
  return page_html(book, "单页手册", content, std::string(), nullptr, nullptr);
}

const char* kStyleCss = R"CSS(
:root {
  --bg: #f7f5ef;
  --panel: #ffffff;
  --fg: #1f2328;
  --muted: #57606a;
  --accent: #0969da;
  --code: #f6f8fa;
  --border: #d0d7de;
}
* { box-sizing: border-box; }
html { scroll-behavior: smooth; }
body {
  margin: 0;
  background: var(--bg);
  color: var(--fg);
  font-family: "Noto Sans CJK SC", "Source Han Sans SC", "PingFang SC",
    "Microsoft YaHei", system-ui, sans-serif;
  line-height: 1.75;
}
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
.layout { display: flex; min-height: 100vh; }
.sidebar {
  width: 290px;
  flex: 0 0 290px;
  height: 100vh;
  position: sticky;
  top: 0;
  overflow: auto;
  padding: 24px 20px;
  background: var(--panel);
  border-right: 1px solid var(--border);
}
.sidebar h1 { margin: 0 0 18px; font-size: 1.25rem; }
.sidebar ul { list-style: none; margin: 0; padding: 0; }
.sidebar li { margin: 7px 0; }
.sidebar a { color: var(--fg); }
.sidebar a.active, .sidebar a:hover { color: var(--accent); }
main { flex: 1; max-width: 980px; padding: 34px 52px 72px; }
h1, h2, h3, h4 { line-height: 1.3; margin: 1.6em 0 0.6em; }
h1 { margin-top: 0; }
.lead { color: var(--muted); font-size: 1.05rem; }
code {
  background: var(--code);
  border-radius: 4px;
  padding: 0.12em 0.35em;
  font-family: "JetBrains Mono", "Fira Code", Consolas, monospace;
  font-size: 0.92em;
}
pre {
  background: var(--code);
  border: 1px solid var(--border);
  border-radius: 6px;
  padding: 16px;
  overflow: auto;
}
pre code { background: none; padding: 0; }
blockquote {
  margin: 16px 0;
  padding: 8px 16px;
  border-left: 4px solid var(--accent);
  background: #f6f8fa;
  color: var(--muted);
}
table { border-collapse: collapse; width: 100%; margin: 16px 0; }
th, td { border: 1px solid var(--border); padding: 8px 10px; text-align: left; }
th { background: var(--code); }
hr { border: 0; border-top: 1px solid var(--border); margin: 28px 0; }
.nav {
  display: flex;
  justify-content: space-between;
  gap: 16px;
  margin-top: 48px;
  padding-top: 16px;
  border-top: 1px solid var(--border);
}
.nav a { font-weight: 600; }
@media (max-width: 820px) {
  .layout { display: block; }
  .sidebar {
    width: auto;
    height: auto;
    position: static;
    border-right: 0;
    border-bottom: 1px solid var(--border);
  }
  main { padding: 24px; }
}
)CSS";

}  // namespace

std::string markdown_to_html(const std::string& markdown) {
  const std::vector<std::string> lines = split_lines(markdown);
  std::string out;
  std::string paragraph;
  std::string list_type;
  std::string blockquote;
  std::string code;
  std::string code_lang;
  std::vector<std::vector<std::string>> table_rows;
  bool in_code = false;
  int section = 0;

  auto flush_paragraph = [&]() {
    if (!paragraph.empty()) {
      out += "<p>" + inline_html(paragraph) + "</p>\n";
      paragraph.clear();
    }
  };
  auto flush_list = [&]() {
    if (!list_type.empty()) {
      out += "</" + list_type + ">\n";
      list_type.clear();
    }
  };
  auto flush_blockquote = [&]() {
    if (!blockquote.empty()) {
      out += "<blockquote>\n" + markdown_to_html(blockquote) +
             "</blockquote>\n";
      blockquote.clear();
    }
  };
  auto flush_table = [&]() {
    if (table_rows.empty()) {
      return;
    }
    out += "<table>\n<thead>\n<tr>";
    for (const std::string& cell : table_rows.front()) {
      out += "<th>" + inline_html(cell) + "</th>";
    }
    out += "</tr>\n</thead>\n<tbody>\n";
    for (std::size_t row = 1; row < table_rows.size(); ++row) {
      out += "<tr>";
      for (const std::string& cell : table_rows[row]) {
        out += "<td>" + inline_html(cell) + "</td>";
      }
      out += "</tr>\n";
    }
    out += "</tbody>\n</table>\n";
    table_rows.clear();
  };
  auto flush_all = [&]() {
    flush_paragraph();
    flush_list();
    flush_blockquote();
    flush_table();
  };

  for (std::size_t line_index = 0; line_index < lines.size(); ++line_index) {
    const std::string& line = lines[line_index];
    if (in_code) {
      if (starts_with(trim(line), "```")) {
        out += "<pre><code";
        if (!code_lang.empty()) {
          out += " class=\"language-" + escape_html(code_lang) + "\"";
        }
        out += ">" + escape_html(code) + "</code></pre>\n";
        in_code = false;
        code.clear();
        code_lang.clear();
      } else {
        if (!code.empty()) {
          code += "\n";
        }
        code += line;
      }
      continue;
    }

    const std::string text = trim(line);
    if (starts_with(text, "```")) {
      flush_all();
      in_code = true;
      code_lang = trim(text.substr(3));
      continue;
    }
    if (text.empty()) {
      flush_all();
      continue;
    }
    if (text[0] == '#') {
      std::size_t level = 0;
      while (level < text.size() && text[level] == '#') {
        ++level;
      }
      if (level >= 1 && level <= 6 && level < text.size() &&
          text[level] == ' ') {
        flush_all();
        const std::string heading = trim(text.substr(level + 1));
        const std::string id = "section-" + std::to_string(++section);
        out += "<h" + std::to_string(level) + " id=\"" + id + "\">" +
               inline_html(heading) + "</h" + std::to_string(level) + ">\n";
        continue;
      }
    }
    if (text == "---" || text == "***" || text == "___") {
      flush_all();
      out += "<hr>\n";
      continue;
    }
    if (text[0] == '>') {
      flush_paragraph();
      flush_list();
      const std::string quote = trim(text.substr(1));
      if (!blockquote.empty()) {
        blockquote += "\n";
      }
      blockquote += quote;
      continue;
    }

    if (text[0] == '|') {
      flush_paragraph();
      flush_list();
      flush_blockquote();
      std::vector<std::string> block;
      while (line_index < lines.size()) {
        const std::string candidate = trim(lines[line_index]);
        if (candidate.empty() || candidate[0] != '|') {
          break;
        }
        block.push_back(candidate);
        ++line_index;
      }
      --line_index;
      auto cells_of = [](const std::string& row) {
        std::vector<std::string> cells;
        std::string cell;
        for (std::size_t pos = 0; pos < row.size(); ++pos) {
          if (row[pos] == '|') {
            cells.push_back(trim(cell));
            cell.clear();
          } else {
            cell += row[pos];
          }
        }
        cells.push_back(trim(cell));
        if (!cells.empty() && cells.front().empty()) {
          cells.erase(cells.begin());
        }
        if (!cells.empty() && cells.back().empty()) {
          cells.pop_back();
        }
        return cells;
      };
      auto is_separator = [](const std::vector<std::string>& cells) {
        if (cells.empty()) {
          return false;
        }
        for (const std::string& cell : cells) {
          std::string stripped;
          for (char ch : cell) {
            if (ch != '-' && ch != ':' && ch != ' ') {
              stripped += ch;
            }
          }
          if (!stripped.empty()) {
            return false;
          }
        }
        return true;
      };
      for (std::size_t row = 0; row < block.size(); ++row) {
        const std::vector<std::string> cells = cells_of(block[row]);
        if (row == 1 && is_separator(cells)) {
          continue;
        }
        table_rows.push_back(cells);
      }
      continue;
    }

    bool unordered = false;
    bool ordered = false;
    if (text.size() >= 2 &&
        (text[0] == '-' || text[0] == '*') &&
        std::isspace(static_cast<unsigned char>(text[1]))) {
      unordered = true;
    } else {
      std::size_t digits = 0;
      while (digits < text.size() &&
             std::isdigit(static_cast<unsigned char>(text[digits]))) {
        ++digits;
      }
      if (digits > 0 && digits + 1 < text.size() && text[digits] == '.' &&
          std::isspace(static_cast<unsigned char>(text[digits + 1]))) {
        ordered = true;
      }
    }
    if (unordered || ordered) {
      flush_paragraph();
      flush_blockquote();
      const std::string type = unordered ? "ul" : "ol";
      if (list_type != type) {
        flush_list();
        out += "<" + type + ">\n";
        list_type = type;
      }
      const std::string item =
          unordered ? trim(text.substr(2)) : trim(text.substr(text.find('.') + 2));
      out += "<li>" + inline_html(item) + "</li>\n";
      continue;
    }

    flush_list();
    flush_blockquote();
    if (!paragraph.empty()) {
      paragraph += "\n";
    }
    paragraph += text;
  }

  if (in_code) {
    out += "<pre><code>" + escape_html(code) + "</code></pre>\n";
  }
  flush_all();
  return out;
}

std::string chapter_plain_text(const Chapter& chapter) {
  std::string out;
  bool in_code = false;
  for (const std::string& line : split_lines(chapter.markdown)) {
    const std::string text = trim(line);
    if (starts_with(text, "```")) {
      in_code = !in_code;
      continue;
    }
    if (in_code) {
      out += line + "\n";
      continue;
    }
    if (text.empty()) {
      out += "\n";
      continue;
    }
    if (text[0] == '#') {
      std::size_t level = 0;
      while (level < text.size() && text[level] == '#') {
        ++level;
      }
      if (level < text.size() && text[level] == ' ') {
        out += trim(text.substr(level + 1)) + "\n";
        continue;
      }
    }
    if (text.size() >= 2 && (text[0] == '-' || text[0] == '*') &&
        std::isspace(static_cast<unsigned char>(text[1]))) {
      out += "• " + strip_inline(trim(text.substr(2))) + "\n";
      continue;
    }
    if (text[0] == '>') {
      out += strip_inline(trim(text.substr(1))) + "\n";
      continue;
    }
    out += strip_inline(text) + "\n";
  }
  return out;
}

bool load_book(const std::string& manual_dir, Book& book, std::string& error) {
  book.chapters.clear();
  std::error_code ec;
  if (!std::filesystem::is_directory(manual_dir, ec)) {
    error = "manual directory not found: " + manual_dir;
    return false;
  }
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(manual_dir, ec)) {
    if (ec) {
      break;
    }
    if (entry.is_regular_file() && entry.path().extension() == ".md") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  for (const auto& path : files) {
    std::ifstream input(path);
    if (!input) {
      error = "cannot read " + path.string();
      return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    Chapter chapter;
    chapter.id = path.stem().string();
    chapter.markdown = buffer.str();
    chapter.title = extract_title(chapter.markdown, chapter.id);
    chapter.html = markdown_to_html(chapter.markdown);
    book.chapters.push_back(std::move(chapter));
  }
  if (book.chapters.empty()) {
    error = "no markdown chapters in " + manual_dir;
    return false;
  }
  return true;
}

bool build_html(const std::string& manual_dir, const std::string& out_dir,
                std::string& error) {
  Book book;
  if (!load_book(manual_dir, book, error)) {
    return false;
  }
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  if (ec) {
    error = "cannot create output directory: " + out_dir;
    return false;
  }

  std::ofstream css(out_dir + "/style.css");
  if (!css) {
    error = "cannot write " + out_dir + "/style.css";
    return false;
  }
  css << kStyleCss;
  css.close();

  std::ofstream index(out_dir + "/index.html");
  if (!index) {
    error = "cannot write " + out_dir + "/index.html";
    return false;
  }
  index << index_html(book);
  index.close();

  for (std::size_t i = 0; i < book.chapters.size(); ++i) {
    const Chapter* prev = i > 0 ? &book.chapters[i - 1] : nullptr;
    const Chapter* next =
        i + 1 < book.chapters.size() ? &book.chapters[i + 1] : nullptr;
    std::ofstream chapter(out_dir + "/" + book.chapters[i].id + ".html");
    if (!chapter) {
      error = "cannot write chapter " + book.chapters[i].id;
      return false;
    }
    chapter << chapter_html(book, book.chapters[i], prev, next);
  }

  std::ofstream single(out_dir + "/manual.html");
  if (!single) {
    error = "cannot write " + out_dir + "/manual.html";
    return false;
  }
  single << single_page_html(book);
  return true;
}

}  // namespace loom::manual
