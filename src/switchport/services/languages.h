#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::services {

/// The console's names of the languages in an application's control data, one for each bit set.
[[nodiscard]] std::vector<std::string> languages_of(std::uint32_t supported);

/// The console's name for the language of a computer, whose country may be unknown.
[[nodiscard]] std::string console_language(std::string_view language, std::string_view country);

struct LanguageChoice {
  std::span<const std::string> offered;
  /// First choice first.
  std::span<const std::string> wanted;
};
/// The offered language that serves the player best: a wanted one, else the same language of another country, else
/// American English.
[[nodiscard]] std::string closest_language(const LanguageChoice &choice);

} // namespace switchport::services
