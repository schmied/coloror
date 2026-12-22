// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <stdexcept>

#include "s/ig.h"
#include "s/test.h"

namespace {

// tests context setup, keyboard nav flag, single-instance guard, and re-creation
void test_lifecycle_and_singleton() {
  s::sdl2 sdl("ig_test");
  {
    s::ig gui_ctx(sdl);
    CHECK(ImGui::GetCurrentContext() != nullptr);
    CHECK((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0);
    CHECK(ImGui::GetIO().IniFilename == nullptr);
    CHECK_THROWS(std::logic_error, (void)s::ig(sdl));
  }
  CHECK(ImGui::GetCurrentContext() == nullptr);
  {
    s::ig gui_ctx(sdl);
    CHECK(ImGui::GetCurrentContext() != nullptr);
  }
}

// tests frame pairing guards, process_event, and a full headless SDL2 + ImGui frame
void test_frame_loop() {
  s::sdl2 sdl("ig_frame");
  s::ig gui_ctx(sdl);
  CHECK_THROWS(std::logic_error, gui_ctx.end_frame());

  SDL_Event ev{};
  ev.type = SDL_MOUSEMOTION;
  ev.motion.x = 12;
  ev.motion.y = 24;
  gui_ctx.process_event(ev);

  sdl.begin_frame();
  gui_ctx.begin_frame();
  CHECK_THROWS(std::logic_error, gui_ctx.begin_frame());
  ImGui::Begin("ig_window");
  ImGui::TextUnformatted("ok");
  ImGui::End();
  gui_ctx.end_frame();
  sdl.end_frame();

  CHECK_THROWS(std::logic_error, gui_ctx.end_frame());
}

} // namespace

int main() {
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  test_lifecycle_and_singleton();
  test_frame_loop();
  return s::test::finish();
}
