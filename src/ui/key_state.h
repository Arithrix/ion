#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace ion::ui {

// Which keys are physically held down. A terminal only reports presses, so
// letting go of a piano key can't be seen there; on X11 the server can be asked
// (whatever the terminal), which gives notes their real length (D-05 is the
// fallback). libxcb is loaded if it's there and never needed.
class KeyState {
 public:
  // Null without an X11 display, or over ssh, where the keyboard is another machine's.
  static std::unique_ptr<KeyState> open();
  ~KeyState();
  // Whether the key that types `c` (no Shift) is down.
  bool down(char c);
  bool working() const;

 private:
  struct Xcb;
  KeyState();
  std::unique_ptr<Xcb> xcb_;
  std::array<uint8_t, 128> codes_{};  // keycode for each ASCII character, 0 = none
};

}  // namespace ion::ui
