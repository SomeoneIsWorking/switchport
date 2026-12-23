#include "switchport/game/game.h"

#include <lucent/log.h>

#include <array>
#include <charconv>
#include <cstring>
#include <format>
#include <stdexcept>

namespace switchport {

namespace {

/// The memory a console with 4 GB gives an application.
inline constexpr std::uint64_t kApplicationMemory = 0xCD500000;
/// Load order: the first module's code is the program's entry.
constexpr std::array<std::string_view, 13> kModuleNames = {"rtld",
                                                           "main",
                                                           "subsdk0",
                                                           "subsdk1",
                                                           "subsdk2",
                                                           "subsdk3",
                                                           "subsdk4",
                                                           "subsdk5",
                                                           "subsdk6",
                                                           "subsdk7",
                                                           "subsdk8",
                                                           "subsdk9",
                                                           "sdk"};

constexpr std::uint64_t page_align(std::uint64_t value) {
  return (value + memory::kPageSize - 1) & ~(memory::kPageSize - 1);
}

/// The version shown to players, from the application's control data.
std::string read_version(const loader::GamePackages &packages) {
  constexpr std::size_t kVersionOffset = 0x3060;
  constexpr std::size_t kVersionBytes = 0x10;
  const auto control = packages.read_file("control:/control.nacp");
  if (!control || control->size() < kVersionOffset + kVersionBytes) {
    throw std::runtime_error("the packages have no control data");
  }
  const auto *text = reinterpret_cast<const char *>(control->data() + kVersionOffset);
  return {text, strnlen(text, kVersionBytes)};
}

} // namespace

Game::Game(const GameOptions &options, input::ControllerSource &controllers, const host::Window *window)
    : packages_(options.key_folder, options.packages) {
  const auto metadata_file = packages_.read_file("main.npdm");
  if (!metadata_file) {
    throw std::runtime_error("the packages have no program metadata");
  }
  const loader::ProgramMetadata metadata = loader::parse_metadata(*metadata_file);
  system_ = std::make_unique<services::System>(services::SystemOptions{.program_id = packages_.program_id(),
                                                                       .version = read_version(packages_),
                                                                       .language = options.language,
                                                                       .user_name = options.user_name,
                                                                       .save_folder = options.save_folder,
                                                                       .allowed_services = metadata.services,
                                                                       .audible = !options.hidden,
                                                                       .display_width = options.display_width,
                                                                       .display_height = options.display_height},
                                               packages_,
                                               controllers);
  process_ =
      std::make_unique<kernel::Process>(kernel::ProcessOptions{.program_id = packages_.program_id(),
                                                               .memory_limit = kApplicationMemory,
                                                               .system_resource_size = metadata.system_resource_size,
                                                               .main_priority = metadata.main_priority,
                                                               .main_core = metadata.main_core,
                                                               .main_stack_size = metadata.main_stack_size,
                                                               .core_mask = (std::uint64_t{1} << options.cores) - 1},
                                        [this](std::string_view port) {
                                          return system_->connect(port);
                                        });
  load_modules();
  graphics_ = std::make_unique<nvn::Driver>(
      *process_,
      [this](std::string_view name) {
        return find_export(name);
      },
      window == nullptr ? nullptr : &window->surface(),
      options.shader_folder);
  for (const std::string &place : options.watches) {
    watch(place);
  }
}

Game::~Game() {
  // Guest threads use the graphics driver and the services, whose threads use the guest's memory.
  process_->stop();
  process_->scheduler().shut_down();
  graphics_.reset();
  system_.reset();
}

void Game::load_modules() {
  using memory::Kind;
  auto &memory = process_->memory();
  std::uint64_t base = memory.code().base;
  entry_ = base;
  for (const std::string_view name : kModuleNames) {
    const auto file = packages_.read_file(std::string(name));
    if (!file) {
      continue;
    }
    const loader::ProgramImage image = loader::unpack_program(std::string(name), *file);
    const std::uint64_t size = page_align(image.memory_size());
    memory.commit(base, size, Kind::CodeStatic, memory::kRead | memory::kWrite);
    std::memcpy(
        reinterpret_cast<void *>(base), image.bytes.data(), image.bytes.size()); // NOLINT(performance-no-int-to-ptr)
    memory.set_kind(base, image.read_only.offset, Kind::CodeStatic, memory::kRead | memory::kExecute);
    memory.set_kind(
        base + image.read_only.offset, image.data.offset - image.read_only.offset, Kind::CodeStatic, memory::kRead);
    memory.set_kind(
        base + image.data.offset, size - image.data.offset, Kind::CodeMutable, memory::kRead | memory::kWrite);
    for (const auto &[symbol, offset] : image.exports()) {
      exports_.emplace(symbol, base + offset);
    }
    process_->add_module(
        {.name = image.name, .build_id = image.build_id, .base = base, .text_size = image.text.size, .size = size});
    lucent::info("game", "{} at {:#x}, build {}", image.name, base, image.build_id);
    base += size;
  }
  if (process_->modules().empty()) {
    throw std::runtime_error("the packages have no program modules");
  }
}

std::optional<std::uint64_t> Game::find_export(std::string_view name) const {
  const auto found = exports_.find(std::string(name));
  return found == exports_.end() ? std::nullopt : std::optional(found->second);
}

const kernel::Module &Game::module(std::string_view name) const {
  for (const kernel::Module &module : process_->modules()) {
    if (module.name == name) {
      return module;
    }
  }
  throw std::runtime_error(std::format("the program has no module {}", name));
}

void Game::watch(std::string_view place) {
  const std::size_t plus = place.find("+0x");
  std::uint64_t offset = 0;
  if (plus == std::string_view::npos ||
      std::from_chars(place.data() + plus + 3, place.data() + place.size(), offset, 16).ptr !=
          place.data() + place.size()) {
    throw std::runtime_error(std::format("{} is not a place like main+0x1234", place));
  }
  process_->watch(module(place.substr(0, plus)).base + offset);
}

void Game::start() {
  process_->start(entry_);
}

} // namespace switchport
