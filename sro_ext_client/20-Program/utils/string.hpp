#pragma once

#include <string>
#include <string_view>
#include <charconv>
#include <limits>
#include <type_traits>

namespace ext_client::utils::string {

  // Locale-independent grouping, including signed minimum values. Construct
  // once in order rather than repeatedly inserting into the middle of a string.
  template<class T>
  auto format_thousands(T value) -> std::string {
    static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>);
    char digits[std::numeric_limits<T>::digits10 + 4];
    const auto end = std::to_chars(digits, digits + sizeof(digits), value).ptr;
    const auto count = static_cast<std::size_t>(end - digits);
    const std::size_t sign = digits[0] == '-' ? 1 : 0;
    std::string result;
    result.reserve(count + (count - sign - 1) / 3);
    for (std::size_t i = 0; i < count; ++i) {
      if (i > sign && (count-i) % 3 == 0) result.push_back(',');
      result.push_back(digits[i]);
    }
    return result;
  }

  // Convert wide string to UTF-8 std::string using modern C++ types
  auto to_utf8(std::wstring_view src) -> std::string;

  // Convert UTF-8 string to wide string using modern C++ types
  auto to_wide(std::string_view src) -> std::wstring;

  // Extract basename from path using std::string_view
  auto basename(std::string_view path) -> std::string_view;

  // Trim whitespace from string using std::string_view
  auto trim(std::string_view src) -> std::string_view;

  // Normalize path char for comparison
  auto normalize_path_char(char c) -> char;

  // Compare two paths case-insensitively using std::string_view
  auto paths_match(std::string_view left, std::string_view right) -> bool;

  // Search substring case-insensitively
  auto contains_case_insensitive(std::string_view src, std::string_view target) -> bool;
  auto contains_case_insensitive(std::wstring_view src, std::wstring_view target) -> bool;
} // namespace ext_client::utils::string
