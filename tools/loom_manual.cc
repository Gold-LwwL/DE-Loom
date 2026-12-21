// Loom manual CLI: builds the Markdown manual into a static HTML book.
//
// Usage:
//   loom-manual-cli build <manual_dir> <out_dir>
//
// Output: <out_dir>/index.html, <out_dir>/<chapter>.html,
//         <out_dir>/manual.html, <out_dir>/style.css

#include "loom/manual/manual.h"

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
  if (argc < 4 || std::string(argv[1]) != "build") {
    std::fprintf(stderr,
                 "usage: loom-manual-cli build <manual_dir> <out_dir>\n");
    return 2;
  }
  std::string error;
  if (!loom::manual::build_html(argv[2], argv[3], error)) {
    std::fprintf(stderr, "loom-manual-cli: %s\n", error.c_str());
    return 1;
  }
  std::printf("manual built: %s -> %s\n", argv[2], argv[3]);
  return 0;
}
