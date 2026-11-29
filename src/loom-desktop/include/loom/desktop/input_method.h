#pragma once

#include <string>

namespace loom::desktop {

// Input method integration layer (docs/06 §4): prepares the desktop session
// environment for Fcitx5 (XMODIFIERS/GTK_IM_MODULE/QT_IM_MODULE) so external
// apps launched by Loom bind to the input method, and reports availability.
//
// Candidate-window verification on this machine is limited by the absence of
// real synthetic key injection (XTest exposes fake events only); see the P0.6
// validation log. This layer only prepares the environment and focus model.
struct InputMethodStatus {
  bool fcitx5_binary = false;
  bool xmodifiers_set = false;
  std::string summary;
};

class InputMethod {
 public:
  // Detects fcitx5 availability and prepares child-process environment.
  // Existing user environment values are preserved.
  static InputMethodStatus prepare_environment();

 private:
  static bool has_fcitx5_binary();
};

}  // namespace loom::desktop