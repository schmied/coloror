// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef S_IG_
#define S_IG_

#include <atomic>
#include <stdexcept>

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include "log.h"
#include "sdl2.h"

namespace s {

// scoped wrapper for Dear ImGui context and SDL2 renderer backends
class ig {

  //////////////////////////////////////////////////////////// state and helpers

private:
  sdl2 &_sdl2;
  ImGuiContext *_imgui_ctx{nullptr};
  bool _sdl2_init{false};
  bool _renderer_init{false};
  bool _in_frame{false};
  bool _owns_instance{false};

  // returns process-wide flag enforcing a single active ig instance
  static std::atomic<bool> &active() noexcept {
    static std::atomic<bool> flag{false};
    return flag;
  }

  // shuts down backends in reverse init order before destroying context
  void cleanup() noexcept {
    _in_frame = false;
    if (_imgui_ctx)
      ImGui::SetCurrentContext(_imgui_ctx);
    if (_renderer_init) {
      ImGui_ImplSDLRenderer2_Shutdown();
      _renderer_init = false;
    }
    if (_sdl2_init) {
      ImGui_ImplSDL2_Shutdown();
      _sdl2_init = false;
    }
    if (_imgui_ctx) {
      ImGui::DestroyContext(_imgui_ctx);
      _imgui_ctx = nullptr;
    }
    if (_owns_instance) {
      active().store(false, std::memory_order_release);
      _owns_instance = false;
    }
  }

  //////////////////////////////////////////////////////////// lifecycle

public:
  // initializes Dear ImGui context and SDL2 + SDLRenderer2 backends
  explicit ig(sdl2 &sdl) : _sdl2(sdl) {
    if (active().exchange(true, std::memory_order_acq_rel))
      throw std::logic_error("s::ig already active");
    _owns_instance = true;
    try {
      if (!_sdl2.window() || !_sdl2.renderer())
        throw std::runtime_error("s::ig requires initialized sdl2");

      IMGUI_CHECKVERSION();
      _imgui_ctx = ImGui::CreateContext();
      if (!_imgui_ctx)
        throw std::runtime_error("ImGui::CreateContext");

      ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
#ifdef __EMSCRIPTEN__
      ImGui::GetIO().IniFilename = nullptr;
#endif

      if (!ImGui_ImplSDL2_InitForSDLRenderer(_sdl2.window(), _sdl2.renderer()))
        throw std::runtime_error("ImGui_ImplSDL2_InitForSDLRenderer");
      _sdl2_init = true;

      if (!ImGui_ImplSDLRenderer2_Init(_sdl2.renderer()))
        throw std::runtime_error("ImGui_ImplSDLRenderer2_Init");
      _renderer_init = true;

      log::info("ig()");
    } catch (...) {
      // roll back partial backend init on failure
      cleanup();
      throw;
    }
  }

  ~ig() {
    cleanup();
    // swallow logging exceptions so destruction never terminates
    try {
      log::info("~ig()");
    } catch (...) {
    }
  }

  ig(const ig &) = delete;
  ig &operator=(const ig &) = delete;
  ig(ig &&) = delete;
  ig &operator=(ig &&) = delete;

  //////////////////////////////////////////////////////////// frame loop

  // forwards an SDL event into the Dear ImGui SDL2 backend
  void process_event(const SDL_Event &event) { ImGui_ImplSDL2_ProcessEvent(&event); }

  // starts a new Dear ImGui frame (renderer backend must precede platform backend)
  void begin_frame() {
    if (_in_frame)
      throw std::logic_error("s::ig::begin_frame called while already in frame");
    _in_frame = true;
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
  }

  // finalizes Dear ImGui draw lists and submits them to the SDL renderer
  void end_frame() {
    if (!_in_frame)
      throw std::logic_error("s::ig::end_frame called without begin_frame");
    _in_frame = false;
    ImGui::Render();
    ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), _sdl2.renderer());
  }
};

} // namespace s

#endif // S_IG_
