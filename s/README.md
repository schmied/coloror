# s

standalone header-only C++23 toolkit for small desktop and WebAssembly applications

## headers

- `log.h` - thread-safe formatted ring-buffer logger
- `test.h` - minimal assertion helpers for unit tests
- `sdl2.h` - single-instance RAII wrapper for SDL2
- `ig.h` - single-instance RAII wrapper for Dear ImGui
- `gui.h` - simple UI toolkit
- `gui_canvas.h` - interactive drawing canvas
- `imgui/` - vendored third-party Dear ImGui with SDL2 and SDLRenderer2 backends

## minimal example

```cpp
#include "s/gui.h"

int main() {
  s::gui::run("app", 0.5f, [](float &value, bool &running) {
    s::gui::frame(running, [&] {
      s::gui::tab(
          "main",
          [&] {
            s::gui::tile("config", [&] {
              s::gui::slider("value", value, 0.0f, 1.0f, "%.2f");
            });
          },
          [&] {
            s::gui::tile("view", [&] {
              s::gui::overlay(s::gui::fmt_float(value, 1, 2));
            });
          });
    });
  });
}
```
