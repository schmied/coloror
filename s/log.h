// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef S_LOG_
#define S_LOG_

#include <array>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <ctime>
#include <format>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace s::log {

//////////////////////////////////////////////////////////// state

inline constexpr std::size_t ENTRY_CAPACITY = 100; // ring buffer capacity for stored log entries

// log severity level
enum class level { debug, info, warn, error };

namespace detail {

// portable thread-safe conversion to local calendar time
[[nodiscard]] inline std::tm local_time(std::time_t t) noexcept {
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  return tm;
}

// fixed-capacity ring buffer with lock-free atomic flags for hot-path filtering
struct buffer {
  std::mutex mutex;                                // guards entries, head, and count
  std::atomic<bool> paused{false};                 // true while ring buffer recording is paused
  std::atomic<bool> debug{false};                  // true if debug-level messages are emitted
  std::array<std::string, ENTRY_CAPACITY> entries; // ring buffer storage of formatted lines
  std::size_t head{0};                             // index of the oldest stored entry
  std::size_t count{0};                            // number of stored entries
};

// returns the process-wide log ring buffer
[[nodiscard]] inline buffer &state() noexcept {
  static buffer buf;
  return buf;
}

} // namespace detail

//////////////////////////////////////////////////////////// configuration

// returns true if ring buffer recording is paused
[[nodiscard]] inline bool paused() noexcept { return detail::state().paused.load(std::memory_order_relaxed); }

// pauses or resumes ring buffer recording
inline void set_paused(bool value) noexcept { detail::state().paused.store(value, std::memory_order_relaxed); }

// returns true if debug log messages are enabled
[[nodiscard]] inline bool debug_mode() noexcept { return detail::state().debug.load(std::memory_order_relaxed); }

// enables or disables debug log messages
inline void set_debug_mode(bool value) noexcept { detail::state().debug.store(value, std::memory_order_relaxed); }

//////////////////////////////////////////////////////////// entries

namespace detail {

// copies stored log entries in chronological order while holding the mutex
[[nodiscard]] inline std::vector<std::string> snapshot_entries() {
  std::vector<std::string> lines;
  auto &st = state();
  std::scoped_lock lock(st.mutex);
  lines.reserve(st.count);
  for (std::size_t i = 0; i < st.count; ++i)
    lines.push_back(st.entries[(st.head + i) % ENTRY_CAPACITY]);
  return lines;
}

// strips characters outside ASCII [A-Za-z0-9_-] and falls back to "log"
[[nodiscard]] inline std::string sanitize_prefix(std::string_view prefix) {
  std::string out;
  out.reserve(prefix.size());
  for (char c : prefix) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (ok)
      out.push_back(c);
  }
  return out.empty() ? std::string{"log"} : out;
}

} // namespace detail

// clears all stored entries from the ring buffer
inline void clear() {
  auto &st = detail::state();
  std::scoped_lock lock(st.mutex);
  st.head = 0;
  st.count = 0;
}

// invokes fn on a snapshot of stored log entries in chronological order
template <std::invocable<std::string_view> Fn> inline void for_each(Fn &&fn) {
  const auto lines = detail::snapshot_entries();
  for (const auto &line : lines)
    fn(std::string_view{line});
}

// writes stored log entries to a timestamped file and returns its filename on success
[[nodiscard]] inline std::optional<std::string> save(std::string_view prefix = "log") {
  const std::string safe_prefix = detail::sanitize_prefix(prefix);
  const std::tm tm = detail::local_time(std::time(nullptr));
  std::string filename = std::format("{}_{:04d}{:02d}{:02d}_{:02d}{:02d}{:02d}.log", safe_prefix, tm.tm_year + 1900,
                                     tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);

  const auto lines = detail::snapshot_entries();
  std::ofstream out(filename, std::ios::out | std::ios::trunc);
  if (!out)
    return std::nullopt;
  for (const auto &line : lines)
    out << line << '\n';
  out.flush();
  if (!out)
    return std::nullopt;
  return filename;
}

//////////////////////////////////////////////////////////// logging

namespace detail {

// returns the lowercase display name of lvl
[[nodiscard]] inline constexpr std::string_view level_name(level lvl) noexcept {
  switch (lvl) {
  case level::debug:
    return "debug";
  case level::info:
    return "info";
  case level::warn:
    return "warn";
  case level::error:
    return "error";
  }
  return "info";
}

// timestamps msg, mirrors errors to stderr, and appends it to the ring buffer unless paused
inline void emit(level lvl, std::string_view msg, bool rec_paused) {
  const std::tm tm = local_time(std::time(nullptr));
  std::string line =
      std::format("{:02d}:{:02d}:{:02d} [{}] {}", tm.tm_hour, tm.tm_min, tm.tm_sec, level_name(lvl), msg);

  auto &st = state();
  std::scoped_lock lock(st.mutex);
  // mirror errors to stderr even while ring buffer recording is paused
  if (lvl == level::error)
    std::cerr << line << '\n';
  if (rec_paused)
    return;

  const std::size_t idx = (st.head + st.count) % ENTRY_CAPACITY;
  st.entries[idx] = std::move(line);
  if (st.count < ENTRY_CAPACITY) {
    ++st.count;
  } else {
    st.head = (st.head + 1) % ENTRY_CAPACITY;
  }
}

} // namespace detail

// formats and emits a log message if enabled at the current level and pause state
template <typename... Args> inline void write(level lvl, std::format_string<Args...> fmt, Args &&...args) {
  auto &st = detail::state();
  // skip std::format on the hot path when filtered out by level or pause state
  if (lvl == level::debug && !st.debug.load(std::memory_order_relaxed))
    return;
  const bool rec_paused = st.paused.load(std::memory_order_relaxed);
  if (rec_paused && lvl != level::error)
    return;
  detail::emit(lvl, std::format(fmt, std::forward<Args>(args)...), rec_paused);
}

// emits a debug-level log message
template <typename... Args> inline void debug(std::format_string<Args...> fmt, Args &&...args) {
  write(level::debug, fmt, std::forward<Args>(args)...);
}

// emits an info-level log message
template <typename... Args> inline void info(std::format_string<Args...> fmt, Args &&...args) {
  write(level::info, fmt, std::forward<Args>(args)...);
}

// emits a warning-level log message
template <typename... Args> inline void warn(std::format_string<Args...> fmt, Args &&...args) {
  write(level::warn, fmt, std::forward<Args>(args)...);
}

// emits an error-level log message
template <typename... Args> inline void error(std::format_string<Args...> fmt, Args &&...args) {
  write(level::error, fmt, std::forward<Args>(args)...);
}

} // namespace s::log

#endif // S_LOG_
