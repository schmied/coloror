// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "s/log.h"
#include "s/test.h"

namespace {

// captures std::cerr into a string buffer and restores it on scope exit
class cerr_capture {
  std::ostringstream _buf;
  std::streambuf *_prev{};

public:
  cerr_capture() : _prev(std::cerr.rdbuf(_buf.rdbuf())) {}
  ~cerr_capture() { std::cerr.rdbuf(_prev); }
  cerr_capture(const cerr_capture &) = delete;
  cerr_capture &operator=(const cerr_capture &) = delete;

  // returns captured stderr output
  [[nodiscard]] std::string str() const { return _buf.str(); }
};

// creates a temporary working directory, switches into it, and removes it on scope exit
class scoped_temp_dir {
  std::filesystem::path _prev{};
  std::filesystem::path _dir{};

public:
  explicit scoped_temp_dir(const char *name)
      : _prev(std::filesystem::current_path()), _dir(std::filesystem::temp_directory_path() / name) {
    std::error_code ec;
    std::filesystem::remove_all(_dir, ec);
    std::filesystem::create_directories(_dir);
    std::filesystem::current_path(_dir);
  }
  ~scoped_temp_dir() {
    std::error_code ec;
    std::filesystem::current_path(_prev, ec);
    std::filesystem::remove_all(_dir, ec);
  }
  scoped_temp_dir(const scoped_temp_dir &) = delete;
  scoped_temp_dir &operator=(const scoped_temp_dir &) = delete;
};

// collects all currently stored log entries in chronological order
[[nodiscard]] std::vector<std::string> collect_entries() {
  std::vector<std::string> out;
  s::log::for_each([&](std::string_view line) { out.emplace_back(line); });
  return out;
}

// tests config flags, clear, level filtering, and line formatting
void test_levels_and_config() {
  s::log::set_paused(false);
  s::log::set_debug_mode(false);
  s::log::clear();
  CHECK(!s::log::paused());
  CHECK(!s::log::debug_mode());
  CHECK(collect_entries().empty());

  s::log::debug("hidden {}", 1);
  s::log::info("hello {}", 42);
  s::log::warn("careful");
  {
    cerr_capture cap;
    s::log::error("boom {}", 7);
    CHECK(cap.str().find("[error] boom 7") != std::string::npos);
  }

  auto lines = collect_entries();
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    // verify HH:MM:SS [level] msg format prefix
    CHECK(lines[0].size() > 16);
    CHECK(lines[0][2] == ':' && lines[0][5] == ':' && lines[0][8] == ' ');
    CHECK(lines[0].find("[info] hello 42") != std::string::npos);
    CHECK(lines[1].find("[warn] careful") != std::string::npos);
    CHECK(lines[2].find("[error] boom 7") != std::string::npos);
  }

  s::log::set_debug_mode(true);
  CHECK(s::log::debug_mode());
  s::log::debug("visible {}", 2);
  lines = collect_entries();
  CHECK(lines.size() == 4);
  if (lines.size() == 4)
    CHECK(lines[3].find("[debug] visible 2") != std::string::npos);

  s::log::clear();
  CHECK(collect_entries().empty());
}

// tests paused recording skipping storage while still mirroring errors to stderr
void test_paused() {
  s::log::clear();
  s::log::set_debug_mode(true);
  s::log::set_paused(true);
  CHECK(s::log::paused());

  s::log::debug("skip d");
  s::log::info("skip i");
  s::log::warn("skip w");
  {
    cerr_capture cap;
    s::log::error("still stderr");
    CHECK(cap.str().find("[error] still stderr") != std::string::npos);
  }
  CHECK(collect_entries().empty());
  s::log::set_paused(false);
  s::log::set_debug_mode(false);
}

// tests ring-buffer wrap preserves the latest ENTRY_CAPACITY entries in order
void test_ring_wrap() {
  s::log::clear();
  s::log::set_paused(false);
  const std::size_t total = s::log::ENTRY_CAPACITY + 25;
  for (std::size_t i = 0; i < total; ++i)
    s::log::info("msg {}", i);

  const auto lines = collect_entries();
  CHECK(lines.size() == s::log::ENTRY_CAPACITY);
  if (lines.size() == s::log::ENTRY_CAPACITY) {
    CHECK(lines.front().find("[info] msg 25") != std::string::npos);
    CHECK(lines.back().find("[info] msg 124") != std::string::npos);
  }
}

// tests for_each visits a snapshot so re-entrant logging and clearing cannot deadlock
void test_snapshot_reentrancy() {
  s::log::clear();
  s::log::info("one");
  s::log::info("two");

  std::size_t seen = 0;
  s::log::for_each([&](std::string_view) {
    ++seen;
    if (seen == 1) {
      s::log::info("during");
      s::log::clear();
    }
  });
  CHECK(seen == 2);
  CHECK(collect_entries().empty());
}

// tests prefix sanitization and save output file creation and contents
void test_sanitize_and_save() {
  CHECK(s::log::detail::sanitize_prefix("app_01-ok") == "app_01-ok");
  CHECK(s::log::detail::sanitize_prefix("../bad/prefix!@#") == "badprefix");
  CHECK(s::log::detail::sanitize_prefix("///") == "log");
  CHECK(s::log::detail::sanitize_prefix("") == "log");

  scoped_temp_dir tmp("s_log_test");
  s::log::clear();
  s::log::info("alpha");
  s::log::warn("beta");

  const auto custom = s::log::save("../my_app!");
  CHECK(custom.has_value());
  if (custom) {
    CHECK(custom->starts_with("my_app_"));
    CHECK(custom->ends_with(".log"));
    CHECK(std::filesystem::exists(*custom));
    std::ifstream in(*custom);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(content.find("[info] alpha\n") != std::string::npos);
    CHECK(content.find("[warn] beta\n") != std::string::npos);
  }

  const auto fallback = s::log::save("///");
  CHECK(fallback.has_value());
  if (fallback) {
    CHECK(fallback->starts_with("log_"));
    CHECK(fallback->ends_with(".log"));
    CHECK(std::filesystem::exists(*fallback));
  }
}

} // namespace

int main() {
  test_levels_and_config();
  test_paused();
  test_ring_wrap();
  test_snapshot_reentrancy();
  test_sanitize_and_save();
  return s::test::finish();
}
