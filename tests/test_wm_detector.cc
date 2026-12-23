#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

std::string read_file(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return {};
  }
  std::ostringstream out;
  out << input.rdbuf();
  return out.str();
}

}  // namespace

int main() {
  const std::filesystem::path source =
      std::filesystem::path(__FILE__).parent_path().parent_path() /
      "src/loom-x11/src/wm.cc";
  const std::string text = read_file(source);
  if (text.empty()) {
    std::cerr << "test_wm_detector: cannot read " << source << "\n";
    return 1;
  }

  const char* forbidden[] = {
      "XCHI_BASE_REDIRECT",
      "WM_ACTION",
      "WM_EXIT",
      "_NET_SUPPORTING_WM_CM",
  };
  for (const char* name : forbidden) {
    if (text.find(name) != std::string::npos) {
      std::cerr << "test_wm_detector: forbidden atom still present: " << name
                << "\n";
      return 1;
    }
  }

  const char* required[] = {
      "_NET_SUPPORTING_WM_CHECK",
      "_NET_WM_CM_S",
  };
  for (const char* name : required) {
    if (text.find(name) == std::string::npos) {
      std::cerr << "test_wm_detector: real EWMH atom missing: " << name
                << "\n";
      return 1;
    }
  }

  std::cout << "test_wm_detector: PASS\n";
  return 0;
}
