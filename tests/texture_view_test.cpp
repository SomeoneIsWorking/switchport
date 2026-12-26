// What part of a texture a view has, by what the program sets.

#include "switchport/nvn/objects.h"

#include <cstdint>
#include <cstdio>

namespace switchport::nvn {

namespace {

class Checks {
public:
  void equal(const char *what, std::uint32_t is, std::uint32_t wanted) {
    if (is != wanted) {
      std::printf("%s: %u, not %u\n", what, is, wanted);
      failed_ = true;
    }
  }
  [[nodiscard]] bool failed() const {
    return failed_;
  }

private:
  bool failed_ = false;
};

TextureViewRecord layers(std::uint16_t first, std::uint16_t count) {
  TextureViewRecord view;
  view.set = TextureViewRecord::kLayers;
  view.first_layer = first;
  view.layer_count = count;
  return view;
}

TextureViewRecord levels(std::uint8_t first, std::uint8_t count) {
  TextureViewRecord view;
  view.set = TextureViewRecord::kLevels;
  view.first_level = first;
  view.level_count = count;
  return view;
}

} // namespace

} // namespace switchport::nvn

int main() {
  using namespace switchport::nvn;
  Checks checks;
  checks.equal("layers never set", TextureViewRecord{}.layers_of(4), 4);
  checks.equal("a count of 0 layers", layers(0, 0).layers_of(4), 4);
  checks.equal("a count of 0 layers from the second", layers(1, 0).layers_of(4), 3);
  checks.equal("one layer", layers(3, 1).layers_of(4), 1);
  checks.equal("more layers than there are", layers(2, 9).layers_of(4), 2);
  checks.equal("levels never set", TextureViewRecord{}.levels_of(10), 10);
  checks.equal("a count of 0 levels", levels(0, 0).levels_of(10), 10);
  checks.equal("a count of 0 levels from the third", levels(2, 0).levels_of(10), 8);
  checks.equal("one level", levels(5, 1).levels_of(10), 1);
  return checks.failed() ? 1 : 0;
}
