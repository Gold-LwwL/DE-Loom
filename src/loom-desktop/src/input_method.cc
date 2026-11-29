#include "loom/desktop/input_method.h"

#include <cstdio>
#include <unistd.h>

namespace loom::desktop {

bool InputMethod::has_fcitx5_binary() {
  return ::access("/usr/bin/fcitx5", X_OK) == 0;
}

InputMethodStatus InputMethod::prepare_environment() {
  InputMethodStatus status;
  status.fcitx5_binary = has_fcitx5_binary();

  const bool has_xmodifiers = ::getenv("XMODIFIERS") != nullptr;
  const bool has_gtk_im = ::getenv("GTK_IM_MODULE") != nullptr;
  const bool has_qt_im = ::getenv("QT_IM_MODULE") != nullptr;

  // If fcitx5 is present and no binding exists, add it so apps launched by
  // Loom bind to Fcitx5. Existing user values are preserved.
  if (status.fcitx5_binary && !has_xmodifiers) {
    setenv("XMODIFIERS", "@im=fcitx", 1);
  }
  if (status.fcitx5_binary && !has_gtk_im) {
    setenv("GTK_IM_MODULE", "fcitx", 1);
  }
  if (status.fcitx5_binary && !has_qt_im) {
    setenv("QT_IM_MODULE", "fcitx", 1);
  }
  status.xmodifiers_set = ::getenv("XMODIFIERS") != nullptr;

  if (status.fcitx5_binary) {
    status.summary = "fcitx5 present; XMODIFIERS/GTK_IM_MODULE/QT_IM_MODULE prepared";
  } else {
    status.summary = "fcitx5 not installed; text input integration deferred";
  }
  return status;
}

}  // namespace loom::desktop
