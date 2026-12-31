#include "switchport/game/game.h"

#include "switchport/loader/module_placement.h"
#include "switchport/nvn/shader_trial.h"
#include "switchport/services/languages.h"

#include <lucent/log.h>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <stdexcept>
#include <utility>

namespace switchport {

namespace {

/// The memory a console with 4 GB gives an application.
inline constexpr std::uint64_t kApplicationMemory = 0xCD500000;
/// In a history folder.
inline constexpr std::string_view kShaderHistory = "shaders";
inline constexpr std::string_view kPipelineHistory = "pipelines";

/// What the application's control data says.
struct ControlData {
  std::vector<std::string> languages;
  /// As shown to players.
  std::string version;
};

ControlData read_control_data(const loader::GamePackages &packages) {
  constexpr std::size_t kLanguagesOffset = 0x302C;
  constexpr std::size_t kVersionOffset = 0x3060;
  constexpr std::size_t kVersionBytes = 0x10;
  const auto control = packages.read_file("control:/control.nacp");
  if (!control || control->size() < kVersionOffset + kVersionBytes) {
    throw std::runtime_error("the packages have no control data");
  }
  std::uint32_t languages = 0;
  std::memcpy(&languages, control->data() + kLanguagesOffset, sizeof(languages));
  const auto *text = reinterpret_cast<const char *>(control->data() + kVersionOffset);
  return {.languages = services::languages_of(languages), .version = {text, strnlen(text, kVersionBytes)}};
}

} // namespace

Game::Game(const GameOptions &options, input::ControllerSource &controllers, const host::Window *window)
    : packages_(options.key_file, options.packages) {
  const auto metadata_file = packages_.read_file("main.npdm");
  if (!metadata_file) {
    throw std::runtime_error("the packages have no program metadata");
  }
  const loader::ProgramMetadata metadata = loader::parse_metadata(*metadata_file);
  ControlData control = read_control_data(packages_);
  languages_ = std::move(control.languages);
  const std::string language = services::closest_language({.offered = languages_, .wanted = options.languages});
  lucent::info("game", "speaks {}", language);
  system_ = std::make_unique<services::System>(
      services::SystemOptions{.program_id = packages_.program_id(),
                              .version = std::move(control.version),
                              .language = language,
                              .user_name = options.user_name,
                              .save_folder = options.save_folder,
                              .allowed_services = metadata.services,
                              .sound = {.audible = !options.hidden, .record_folder = options.sound_folder},
                              .display_width = options.display_width,
                              .display_height = options.display_height},
      packages_,
      controllers);
  const auto history = [&](std::string_view name) {
    return options.history_folder.empty()
               ? history::Files{}
               : history::Files{.own = options.history_folder / name, .shipped = options.shipped_history_folder / name};
  };
  process_ =
      std::make_unique<kernel::Process>(kernel::ProcessOptions{.program_id = packages_.program_id(),
                                                               .memory_limit = kApplicationMemory,
                                                               .system_resource_size = metadata.system_resource_size,
                                                               .main_priority = metadata.main_priority,
                                                               .main_core = metadata.main_core,
                                                               .main_stack_size = metadata.main_stack_size,
                                                               .core_mask = (std::uint64_t{1} << options.cores) - 1,
                                                               .free_cores = options.free_cores},
                                        [this](std::string_view port) {
                                          return system_->connect(port);
                                        });
  code_files_ = history("code");
  load_modules();
  graphics_ = std::make_unique<nvn::Driver>(
      *process_,
      [this](std::string_view name) {
        return find_export(name);
      },
      window == nullptr ? nullptr : &window->surface(),
      nvn::ShaderOptions{.dump_folder = options.shader_folder,
                         .history = history(kShaderHistory),
                         .pipeline_history = history(kPipelineHistory),
                         .foresees = options.foresees_shaders,
                         .use = options.shader_use});
  for (const std::string &place : options.watches) {
    watch(place);
  }
  if (!options.arguments.empty()) {
    give_arguments(options.arguments);
  }
}

Game::~Game() {
  // Their threads use the guest's memory.
  graphics_.reset();
  system_.reset();
}

void Game::load_modules() {
  std::vector<loader::PlacedModule> modules = loader::place_modules(packages_, process_->memory());
  code_identity_ = loader::code_identity(modules);
  for (loader::PlacedModule &placed : modules) {
    if (entry_ == 0) {
      entry_ = placed.base;
    }
    exports_.merge(placed.exports);
    lucent::info("game", "{} at {:#x}, build {}", placed.name, placed.base, placed.build_id);
    process_->add_module({.name = std::move(placed.name),
                          .build_id = std::move(placed.build_id),
                          .base = placed.base,
                          .text_size = placed.text_size,
                          .size = placed.size});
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

void Game::give_arguments(const std::vector<std::string> &arguments) {
  const auto count_function = find_export("_ZN2nn2os11GetHostArgcEv");
  const auto words_function = find_export("_ZN2nn2os11GetHostArgvEv");
  if (!count_function || !words_function) {
    throw std::runtime_error("the program has no functions for a command line");
  }
  // One page: the pointers with a null after them, then the text.
  std::vector<std::uint64_t> pointers;
  std::string text;
  const std::uint64_t page = process_->add_page();
  const std::uint64_t text_offset = (arguments.size() + 2) * sizeof(std::uint64_t);
  const auto add = [&](std::string_view word) {
    pointers.push_back(page + text_offset + text.size());
    text.append(word).push_back('\0');
  };
  add("main");
  for (const std::string &argument : arguments) {
    add(argument);
  }
  if (text_offset + text.size() > memory::kPageSize) {
    throw std::runtime_error("the program's command line is too long");
  }
  // NOLINTNEXTLINE(performance-no-int-to-ptr): guest memory is at the same addresses here
  auto *bytes = reinterpret_cast<std::uint8_t *>(page);
  std::memcpy(bytes, pointers.data(), pointers.size() * sizeof(std::uint64_t));
  std::ranges::copy(text, bytes + text_offset);
  process_->replace(*count_function, "GetHostArgc", [count = pointers.size()](cpu::Core &core) {
    core.set_x(0, count);
  });
  process_->replace(*words_function, "GetHostArgv", [page](cpu::Core &core) {
    core.set_x(0, page);
  });
}

kernel::RunningProgram Game::run() {
  if (!code_files_.own.empty()) {
    process_->remember_code(code_files_, code_identity_);
  }
  return kernel::RunningProgram(*process_, entry_);
}

std::string explain_lost_card(const std::filesystem::path &history_folder) {
  return nvn::find_cause_of_loss(history_folder / kShaderHistory);
}

} // namespace switchport
