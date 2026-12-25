#include "switchport/services/languages.h"

#include <algorithm>
#include <array>
#include <format>

namespace switchport::services {

namespace {

constexpr std::string_view kEnglish = "en-US";

/// In the order of the bits in control data.
constexpr std::array<std::string_view, 16> kSupported = {"en-US",
                                                         "en-GB",
                                                         "ja",
                                                         "fr",
                                                         "de",
                                                         "es-419",
                                                         "es",
                                                         "it",
                                                         "nl",
                                                         "fr-CA",
                                                         "pt",
                                                         "ru",
                                                         "ko",
                                                         "zh-Hant",
                                                         "zh-Hans",
                                                         "pt-BR"};

std::string_view without_country(std::string_view language) {
  return language.substr(0, language.find('-'));
}

bool is_among(const auto &languages, std::string_view language) {
  return std::ranges::find(languages, language) != std::ranges::end(languages);
}

} // namespace

std::vector<std::string> languages_of(std::uint32_t supported) {
  std::vector<std::string> languages;
  for (std::size_t bit = 0; bit < kSupported.size(); ++bit) {
    if ((supported >> bit & 1U) != 0) {
      languages.emplace_back(kSupported[bit]);
    }
  }
  return languages;
}

std::string console_language(std::string_view language, std::string_view country) {
  if (language == "es" && !country.empty() && country != "ES") {
    return "es-419";
  }
  if (language == "zh") {
    return country == "TW" || country == "HK" || country == "MO" ? "zh-Hant" : "zh-Hans";
  }
  std::string with_country = std::format("{}-{}", language, country);
  return is_among(kSupported, with_country) ? with_country : std::string(language);
}

std::string closest_language(const LanguageChoice &choice) {
  const auto &[offered, wanted] = choice;
  for (const std::string &language : wanted) {
    if (is_among(offered, language)) {
      return language;
    }
    const auto related = std::ranges::find(offered, without_country(language), without_country);
    if (related != offered.end()) {
      return *related;
    }
  }
  return offered.empty() || is_among(offered, kEnglish) ? std::string(kEnglish) : offered.front();
}

} // namespace switchport::services
