// Merges what runs of one game needed into the list a port brings with it. See docs/translation.md.

#include "switchport/cpu/block_list.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/shader_record.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace switchport::tools {

namespace {

/// Blocks of about one second of a first start stay together, so that the first needed are translated first.
inline constexpr std::size_t kBlocksTogether = 65536;

inline constexpr std::string_view kHelp =
    R"(usage: switchport_merge_history OUT IN...

Writes the files `code`, `shaders` and `pipelines` to the folder OUT, from those in the folders IN, which are the history
folders of players' runs or earlier results. Folders without pipelines are fine: only some ways to draw have them. The result has addresses, hashes and drawing state, and nothing of the game itself.

Prints how many blocks and shaders each folder added. Refuses folders of different versions of the game.
)";

/// Reads one file of each folder; `add` returns how many of its records' entries were new.
template <typename Add>
std::uint64_t read_all(std::span<char *> folders, std::string_view name, const char *what, Add add) {
  std::optional<std::uint64_t> key;
  for (const std::filesystem::path folder : folders) {
    const auto file = history::read_records(folder / name);
    if (!file) {
      throw std::runtime_error(std::format("{} has no file {}", folder.string(), name));
    }
    if (key.value_or(file->key) != file->key) {
      throw std::runtime_error(std::format("{} is of another version of the game", folder.string()));
    }
    key = file->key;
    std::size_t added = 0;
    for (const history::Record &record : file->records) {
      added += add(record);
    }
    std::cout << std::format("{}: {} new {}\n", folder.string(), added, what);
  }
  return key.value_or(0);
}

void merge(const std::filesystem::path &out, std::span<char *> folders) {
  std::filesystem::create_directories(out);

  std::vector<std::uint64_t> blocks;
  std::unordered_set<std::uint64_t> known;
  history::Records code;
  code.key = read_all(folders, "code", "blocks", [&](const history::Record &record) {
    std::vector<std::uint64_t> locations;
    cpu::unpack_blocks(record, locations);
    const std::size_t before = blocks.size();
    std::ranges::copy_if(locations, std::back_inserter(blocks), [&](std::uint64_t location) {
      return known.insert(location).second;
    });
    return blocks.size() - before;
  });
  for (std::size_t begin = 0; begin < blocks.size(); begin += kBlocksTogether) {
    const auto together = std::span(blocks).subspan(begin, std::min(kBlocksTogether, blocks.size() - begin));
    code.records.push_back(cpu::pack_blocks({together.begin(), together.end()}));
  }
  history::write_records(out / "code", code);

  history::Records shaders;
  std::unordered_set<std::uint64_t> identities;
  shaders.key = read_all(folders, "shaders", "shaders", [&](const history::Record &record) -> std::size_t {
    const auto identity = nvn::identity_of(record);
    if (!identity || !identities.insert(*identity).second) {
      return 0;
    }
    shaders.records.push_back(nvn::without_code(record).value());
    return 1;
  });
  history::write_records(out / "shaders", shaders);

  std::vector<char *> with_pipelines;
  std::ranges::copy_if(folders, std::back_inserter(with_pipelines), [](const std::filesystem::path folder) {
    return std::filesystem::exists(folder / "pipelines");
  });
  history::Records pipelines;
  std::set<history::Record> known_pipelines;
  pipelines.key = read_all(with_pipelines, "pipelines", "pipelines", [&](const history::Record &record) -> std::size_t {
    if (!known_pipelines.insert(record).second) {
      return 0;
    }
    pipelines.records.push_back(record);
    return 1;
  });
  if (!pipelines.records.empty()) {
    history::write_records(out / "pipelines", pipelines);
  }
  std::cout << std::format(
      "{} blocks, {} shaders, {} pipelines\n", blocks.size(), shaders.records.size(), pipelines.records.size());
}

} // namespace

} // namespace switchport::tools

int main(int count, char **arguments) {
  const std::span<char *> given(arguments + 1, static_cast<std::size_t>(count - 1));
  const bool asks_help = !given.empty() && std::string_view(given[0]) == "--help";
  if (asks_help || given.size() < 2) {
    std::cout << switchport::tools::kHelp;
    return asks_help ? 0 : 2;
  }
  try {
    switchport::tools::merge(given[0], given.subspan(1));
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
