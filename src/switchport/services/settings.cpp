#include "switchport/services/settings.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace switchport::services {

namespace {

enum Region : std::uint32_t { kJapan = 0, kAmericas = 1, kEurope = 2 };

/// In the order of the console's language numbers.
constexpr std::array<std::string_view, 18> kLanguages = {"ja",
                                                         "en-US",
                                                         "fr",
                                                         "de",
                                                         "it",
                                                         "es",
                                                         "zh-CN",
                                                         "ko",
                                                         "nl",
                                                         "pt",
                                                         "ru",
                                                         "zh-TW",
                                                         "en-GB",
                                                         "fr-CA",
                                                         "es-419",
                                                         "zh-Hans",
                                                         "zh-Hant",
                                                         "pt-BR"};

constexpr std::array<std::string_view, 4> kAmerican = {"en-US", "fr-CA", "es-419", "pt-BR"};

class Settings final : public ipc::Service {
public:
  explicit Settings(std::string_view language) : Service("set") {
    const Region region = language == "ja"                                            ? kJapan
                          : std::ranges::find(kAmerican, language) != kAmerican.end() ? kAmericas
                                                                                      : kEurope;
    const auto list = [](ipc::Request &request) {
      const auto target = request.output();
      const std::size_t count = std::min(target.size() / sizeof(std::uint64_t), kLanguages.size());
      for (std::size_t index = 0; index < count; ++index) {
        const std::uint64_t code = language_code(kLanguages[index]);
        std::memcpy(target.data() + index * sizeof(code), &code, sizeof(code));
      }
      request.out(static_cast<std::uint32_t>(count));
      return kSuccess;
    };
    answer(0, "GetLanguageCode", language_code(language));
    on(1, "GetAvailableLanguageCodes", list);
    on(2, "MakeLanguageCode", [](ipc::Request &request) {
      const auto index = request.in<std::uint32_t>();
      request.out(language_code(index < kLanguages.size() ? kLanguages[index] : kLanguages[1]));
      return kSuccess;
    });
    answer(3, "GetAvailableLanguageCodeCount", static_cast<std::uint32_t>(kLanguages.size()));
    answer(4, "GetRegionCode", region);
    on(5, "GetAvailableLanguageCodes2", list);
    answer(6, "GetAvailableLanguageCodeCount2", static_cast<std::uint32_t>(kLanguages.size()));
    answer(8, "GetQuestFlag", std::uint8_t{0});
  }
};

} // namespace

std::uint64_t language_code(std::string_view language) {
  std::uint64_t code = 0;
  std::memcpy(&code, language.data(), std::min(language.size(), sizeof(code)));
  return code;
}

std::shared_ptr<ipc::Service> create_settings(std::string_view language) {
  return std::make_shared<Settings>(language);
}

} // namespace switchport::services
