// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef S_SDL2_
#define S_SDL2_

#include <atomic>
#include <format>
#include <stdexcept>

// prevent SDL2 from redefining main on platforms with SDL_main
#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif

#include "log.h"

namespace s {

// scoped wrapper for a fullscreen SDL2 window and vsynced renderer
class sdl2 {

  //////////////////////////////////////////////////////////// state and helpers

private:
  SDL_Window *_window{nullptr};
  SDL_Renderer *_renderer{nullptr};
  bool _sdl_init{false};
  bool _in_frame{false};
  bool _owns_instance{false};

  // returns process-wide flag enforcing a single active sdl2 instance
  [[nodiscard]] static std::atomic<bool> &active() noexcept {
    static std::atomic<bool> flag{false};
    return flag;
  }

#ifdef __EMSCRIPTEN__
  // queries current browser canvas CSS dimensions with a safe fallback
  static void viewport_size(int &w, int &h) noexcept {
    double cw = 0.0;
    double ch = 0.0;
    emscripten_get_element_css_size("#canvas", &cw, &ch);
    w = cw >= 1.0 ? static_cast<int>(cw) : 1280;
    h = ch >= 1.0 ? static_cast<int>(ch) : 720;
  }
#endif

  // destroys renderer and window, then shuts down SDL2 in reverse init order
  void cleanup() noexcept {
    _in_frame = false;
    if (_renderer) {
      SDL_DestroyRenderer(_renderer);
      _renderer = nullptr;
    }
    if (_window) {
      SDL_DestroyWindow(_window);
      _window = nullptr;
    }
    if (_sdl_init) {
      SDL_Quit();
      _sdl_init = false;
    }
    if (_owns_instance) {
      active().store(false, std::memory_order_release);
      _owns_instance = false;
    }
  }

  //////////////////////////////////////////////////////////// lifecycle

public:
  // creates the SDL2 video subsystem, desktop-fullscreen window, and renderer
  explicit sdl2(const char *title = "title") {
    if (active().exchange(true, std::memory_order_acq_rel))
      throw std::logic_error("s::sdl2 already active");
    _owns_instance = true;
    try {
      // pair with SDL_MAIN_HANDLED so standard main() runs directly
      SDL_SetMainReady();
      if (SDL_Init(SDL_INIT_VIDEO) != 0)
        throw std::runtime_error(std::format("SDL_Init: {}", SDL_GetError()));
      _sdl_init = true;

      const char *win_title = title ? title : "";
#ifdef __EMSCRIPTEN__
      int init_w = 1280;
      int init_h = 720;
      viewport_size(init_w, init_h);
      _window = SDL_CreateWindow(win_title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, init_w, init_h,
                                 SDL_WINDOW_RESIZABLE);
#else
      _window = SDL_CreateWindow(win_title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 0, 0,
                                 SDL_WINDOW_FULLSCREEN_DESKTOP);
#endif
      if (!_window)
        throw std::runtime_error(std::format("SDL_CreateWindow: {}", SDL_GetError()));

      _renderer = SDL_CreateRenderer(_window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
      if (!_renderer)
        _renderer = SDL_CreateRenderer(_window, -1, SDL_RENDERER_ACCELERATED);
      if (!_renderer)
        _renderer = SDL_CreateRenderer(_window, -1, SDL_RENDERER_SOFTWARE);
      if (!_renderer)
        throw std::runtime_error(std::format("SDL_CreateRenderer: {}", SDL_GetError()));

      SDL_RendererInfo info{};
      if (SDL_GetRendererInfo(_renderer, &info) != 0)
        throw std::runtime_error(std::format("SDL_GetRendererInfo: {}", SDL_GetError()));

      log::info("sdl2() renderer: {}", info.name ? info.name : "unknown");
    } catch (...) {
      // release partially initialized SDL2 resources if setup fails
      cleanup();
      throw;
    }
  }

  ~sdl2() {
    cleanup();
    // swallow logging exceptions so destruction never terminates
    try {
      log::info("~sdl2()");
    } catch (...) {
    }
  }

  sdl2(const sdl2 &) = delete;
  sdl2 &operator=(const sdl2 &) = delete;
  sdl2(sdl2 &&) = delete;
  sdl2 &operator=(sdl2 &&) = delete;

  //////////////////////////////////////////////////////////// accessors

  // returns the underlying SDL window handle
  [[nodiscard]] SDL_Window *window() const noexcept { return _window; }

  // returns the underlying SDL renderer handle
  [[nodiscard]] SDL_Renderer *renderer() const noexcept { return _renderer; }

  //////////////////////////////////////////////////////////// frame loop

  // polls the next pending SDL event and returns true if one was dequeued
  [[nodiscard]] bool poll_event(SDL_Event &event) const noexcept { return SDL_PollEvent(&event) != 0; }

  // clears the render target to opaque black for a new frame
  void begin_frame() {
    if (_in_frame)
      throw std::logic_error("s::sdl2::begin_frame called while already in frame");
    _in_frame = true;
#ifdef __EMSCRIPTEN__
    int w = 0;
    int h = 0;
    int cur_w = 0;
    int cur_h = 0;
    viewport_size(w, h);
    SDL_GetWindowSize(_window, &cur_w, &cur_h);
    if (w != cur_w || h != cur_h)
      SDL_SetWindowSize(_window, w, h);
#endif
    if (SDL_SetRenderDrawColor(_renderer, 0, 0, 0, SDL_ALPHA_OPAQUE) != 0)
      log::warn("SDL_SetRenderDrawColor: {}", SDL_GetError());
    if (SDL_RenderClear(_renderer) != 0)
      log::warn("SDL_RenderClear: {}", SDL_GetError());
  }

  // presents the completed frame to the display
  void end_frame() {
    if (!_in_frame)
      throw std::logic_error("s::sdl2::end_frame called without begin_frame");
    _in_frame = false;
    SDL_RenderPresent(_renderer);
  }
};

} // namespace s

#endif // S_SDL2_
