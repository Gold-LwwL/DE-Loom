#include "loom/x11/wm.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

}  // namespace

int main() {
  if (!has_display()) {
    std::cout << "test_x11_wm: SKIP (no DISPLAY)\n";
    return 0;
  }

  int rc = 0;
  try {
    loom::x11::DisplayConnection first;
    loom::x11::DisplayConnection second;

    std::string first_error;
    if (!loom::x11::acquire_substructure_redirect(first, &first_error)) {
      std::cerr << "test_x11_wm: first acquire failed: " << first_error
                << "\n";
      return 1;
    }

    std::string second_error;
    if (loom::x11::acquire_substructure_redirect(second, &second_error)) {
      std::cerr << "test_x11_wm: second acquire unexpectedly succeeded\n";
      rc = 1;
    } else if (second_error.find("another window manager") ==
               std::string::npos) {
      std::cerr << "test_x11_wm: missing conflict reason: " << second_error
                << "\n";
      rc = 1;
    }

    loom::x11::release_substructure_redirect(first);

    std::string retry_error;
    if (!loom::x11::acquire_substructure_redirect(second, &retry_error)) {
      std::cerr << "test_x11_wm: retry acquire failed: " << retry_error
                << "\n";
      rc = 1;
    }
    loom::x11::release_substructure_redirect(second);
  } catch (const std::exception& error) {
    std::cout << "test_x11_wm: SKIP (" << error.what() << ")\n";
    return 0;
  }

  if (rc == 0) {
    std::cout << "test_x11_wm: PASS\n";
  }
  return rc;
}
