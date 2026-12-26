#pragma once

#include <functional>
#include <string_view>

namespace switchport::nvn {

/// Tries the graphics card in both ways of `ShaderUse` and tells `line` by line what the driver has and which work the
/// card finished. A line comes before the work it names, so the last one tells where a driver ended the program.
/// Needs no surface and no game.
void report_card(const std::function<void(std::string_view)> &line);

} // namespace switchport::nvn
