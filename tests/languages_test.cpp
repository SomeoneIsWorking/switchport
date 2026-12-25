#include "switchport/services/languages.h"

#include <cstdio>
#include <initializer_list>

namespace switchport::services {

namespace {

/// The control data of two games.
constexpr std::uint32_t kTen = 0x8BF9;
constexpr std::uint32_t kSeven = 0x9D9;

class Check {
public:
  void same(std::string_view what, std::string_view got, std::string_view wanted) {
    if (got != wanted) {
      std::fprintf(stderr,
                   "%.*s: %.*s, not %.*s\n",
                   static_cast<int>(what.size()),
                   what.data(),
                   static_cast<int>(got.size()),
                   got.data(),
                   static_cast<int>(wanted.size()),
                   wanted.data());
      failed_ = true;
    }
  }
  void speaks(std::uint32_t supported, std::initializer_list<std::string> wanted, std::string_view expected) {
    const std::vector<std::string> offered = languages_of(supported);
    same(wanted.size() == 0 ? "nothing wanted" : *wanted.begin(),
         closest_language({.offered = offered, .wanted = std::vector<std::string>(wanted)}),
         expected);
  }
  [[nodiscard]] bool failed() const {
    return failed_;
  }

private:
  bool failed_ = false;
};

int run() {
  Check check;
  check.same("a British computer", console_language("en", "GB"), "en-GB");
  check.same("a Mexican computer", console_language("es", "MX"), "es-419");
  check.same("a Spanish computer", console_language("es", "ES"), "es");
  check.same("an Austrian computer", console_language("de", "AT"), "de");
  check.same("a computer in Quebec", console_language("fr", "CA"), "fr-CA");
  check.same("a computer without a country", console_language("nl", ""), "nl");
  check.speaks(kTen, {"es-419"}, "es-419");
  check.speaks(kTen, {"pt"}, "pt-BR");
  check.speaks(kTen, {"en-GB"}, "en-US");
  check.speaks(kTen, {"pl", "de"}, "de");
  check.speaks(kTen, {"pl"}, "en-US");
  check.speaks(kTen, {}, "en-US");
  check.speaks(kSeven, {"es-419"}, "es");
  check.speaks(kSeven, {"fr-CA"}, "fr");
  check.speaks(kSeven, {"pt-BR"}, "en-US");
  check.speaks(0, {"de"}, "en-US");
  return check.failed() ? 1 : 0;
}

} // namespace

} // namespace switchport::services

int main() {
  return switchport::services::run();
}
