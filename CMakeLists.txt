# SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
# SPDX-License-Identifier: 0BSD

cmake_minimum_required(VERSION 3.27)

project(coloror CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "in-source builds are not supported, use ./build.sh or cmake -B build")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(COLOROR_BUILD_DEMO "Build interactive SDL2 demo" ON)

function(coloror_enable_warnings target)
  set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ON)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
  endif()
endfunction()

add_library(coloror_lib INTERFACE)
target_include_directories(coloror_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(coloror_lib INTERFACE cxx_std_23)

if(COLOROR_BUILD_DEMO)
  if(EMSCRIPTEN)
    add_library(SDL2::SDL2 INTERFACE IMPORTED)
    target_compile_options(SDL2::SDL2 INTERFACE -sUSE_SDL=2)
    target_link_options(SDL2::SDL2 INTERFACE -sUSE_SDL=2)
  else()
    find_package(SDL2 REQUIRED)
  endif()

  add_library(imgui STATIC
    s/imgui/imgui.cpp
    s/imgui/imgui_draw.cpp
    s/imgui/imgui_widgets.cpp
    s/imgui/imgui_tables.cpp
    s/imgui/imgui_impl_sdl2.cpp
    s/imgui/imgui_impl_sdlrenderer2.cpp
  )
  target_include_directories(imgui SYSTEM PUBLIC s/imgui)
  target_link_libraries(imgui PUBLIC SDL2::SDL2)

  add_library(s_lib INTERFACE)
  target_include_directories(s_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_features(s_lib INTERFACE cxx_std_23)
  target_link_libraries(s_lib INTERFACE imgui SDL2::SDL2)

  add_executable(coloror
    demo/main.cpp
    demo/demo.cpp
    demo/tab_color.cpp
    demo/tab_grid.cpp
    demo/tab_sectors.cpp
    demo/tab_mode_team.cpp
    demo/tab_mode_ffa.cpp
    demo/tab_game.cpp
  )
  target_link_libraries(coloror PRIVATE
    coloror_lib
    s_lib
  )
  coloror_enable_warnings(coloror)

  if(EMSCRIPTEN)
    target_compile_options(coloror PRIVATE -fexceptions)
    target_link_options(coloror PRIVATE
      -fexceptions
      -sALLOW_MEMORY_GROWTH=1
      --shell-file "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html"
    )
    set_target_properties(coloror PROPERTIES
      OUTPUT_NAME "index"
      SUFFIX ".html"
      LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html"
    )
  endif()
endif()

if(NOT EMSCRIPTEN)
  enable_testing()

  function(coloror_add_test name source)
    add_executable(${name} ${source})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    coloror_enable_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
  endfunction()

  foreach(name IN ITEMS color grid selection sectors mode_ffa mode_team)
    coloror_add_test(coloror_${name}_test tests/coloror/${name}_test.cpp)
    target_link_libraries(coloror_${name}_test PRIVATE coloror_lib)
  endforeach()

  coloror_add_test(coloror_test tests/coloror/coloror_test.cpp)
  target_link_libraries(coloror_test PRIVATE coloror_lib)

  coloror_add_test(s_log_test tests/s/log_test.cpp)
  target_include_directories(s_log_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

  if(COLOROR_BUILD_DEMO)
    coloror_add_test(s_sdl2_test tests/s/sdl2_test.cpp)
    target_include_directories(s_sdl2_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(s_sdl2_test PRIVATE SDL2::SDL2)

    coloror_add_test(s_ig_test tests/s/ig_test.cpp)
    target_link_libraries(s_ig_test PRIVATE s_lib)

    coloror_add_test(s_gui_test tests/s/gui_test.cpp)
    target_link_libraries(s_gui_test PRIVATE s_lib)

    coloror_add_test(s_gui_canvas_test tests/s/gui_canvas_test.cpp)
    target_link_libraries(s_gui_canvas_test PRIVATE s_lib)

    set_tests_properties(s_sdl2_test s_ig_test s_gui_test s_gui_canvas_test PROPERTIES
      ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    )
  endif()
endif()
