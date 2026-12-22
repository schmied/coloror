// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <stdexcept>

#include "s/sdl2.h"
#include "s/test.h"

namespace {

// tests construction, null title handling, single-instance guard, and re-creation
void test_lifecycle_and_singleton() {
  {
    s::sdl2 sdl("sdl2_test");
    CHECK(sdl.window() != nullptr);
    CHECK(sdl.renderer() != nullptr);
    CHECK_THROWS(std::logic_error, (void)s::sdl2("second"));
  }
  {
    s::sdl2 sdl(nullptr);
    CHECK(sdl.window() != nullptr);
    CHECK(sdl.renderer() != nullptr);
  }
}

// tests frame pairing guards, poll_event, and a normal begin/end frame cycle
void test_frame_loop() {
  s::sdl2 sdl("sdl2_frame");
  CHECK_THROWS(std::logic_error, sdl.end_frame());

  sdl.begin_frame();
  CHECK_THROWS(std::logic_error, sdl.begin_frame());
  SDL_Event ev{};
  while (sdl.poll_event(ev)) {
  }
  sdl.end_frame();
  CHECK_THROWS(std::logic_error, sdl.end_frame());

  sdl.begin_frame();
  sdl.end_frame();
}

} // namespace

int main() {
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  test_lifecycle_and_singleton();
  test_frame_loop();
  return s::test::finish();
}
