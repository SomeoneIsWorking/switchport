// Tries this computer's graphics card as the phone trial does, and prints the same report.

#include "switchport/nvn/card_report.h"

#include <cstdio>
#include <string_view>

int main(int count, char ** /*arguments*/) {
  if (count > 1) {
    std::puts(
        "usage: switchport_try_card\n\nTries the graphics card with small shaders in every way the renderer uses\n"
        "them, and prints what the driver has and which work the card finished. Needs no game.");
    return 0;
  }
  switchport::nvn::report_card([](std::string_view line) {
    std::printf("%.*s\n", static_cast<int>(line.size()), line.data());
    std::fflush(stdout);
  });
  return 0;
}
