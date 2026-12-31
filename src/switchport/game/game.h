#pragma once

#include "switchport/host/window.h"
#include "switchport/kernel/process.h"
#include "switchport/loader/game_packages.h"
#include "switchport/loader/program_image.h"
#include "switchport/nvn/driver.h"
#include "switchport/services/system.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace switchport {

struct GameOptions {
  /// The console's prod.keys.
  std::filesystem::path key_file;
  std::vector<std::filesystem::path> packages;
  std::filesystem::path save_folder;
  /// The console's language codes such as "en-US", the player's first choice first. The game speaks the closest it has.
  std::vector<std::string> languages;
  std::string user_name = "Player";
  /// A hidden run shows no window and makes no sound.
  bool hidden = false;
  /// For maintainers: guest places such as "main+0x1234" whose arguments are logged each time they are reached.
  std::vector<std::string> watches;
  /// For maintainers: the words of the program's command line, which has none on the console.
  std::vector<std::string> arguments;
  /// For maintainers: where every shader is written as SPIR-V; empty for nowhere.
  std::filesystem::path shader_folder;
  /// For maintainers: how shaders are drawn with; without it the graphics driver decides.
  std::optional<nvn::ShaderUse> shader_use;
  /// See `nvn::ShaderOptions::foresees`.
  bool foresees_shaders = true;
  /// For maintainers: where the game's sound is recorded, hidden runs included; empty for nowhere.
  std::filesystem::path sound_folder;
  /// Where what this run needed is written down to prepare the next one; empty for nowhere.
  std::filesystem::path history_folder;
  /// The same from other players' runs, as it comes with the port; empty for none.
  std::filesystem::path shipped_history_folder;
  /// The emulated cores the program may use: the console's 3, or 4.
  std::uint32_t cores = 3;
  /// Threads run on any idle core, not only on those the program names for them, as on the console.
  bool free_cores = false;
  std::uint32_t display_width = 1920;
  std::uint32_t display_height = 1080;
};

/// One game: its packages opened, its program loaded and the system it runs on.
class Game {
public:
  /// Throws `std::runtime_error` with the reason when the packages cannot be used.
  /// Pictures appear in `window` when there is one; it outlives the game.
  Game(const GameOptions &options, input::ControllerSource &controllers, const host::Window *window);
  ~Game();
  Game(const Game &) = delete;
  Game &operator=(const Game &) = delete;

  [[nodiscard]] kernel::Process &process() {
    return *process_;
  }
  [[nodiscard]] nvn::Driver &graphics() {
    return *graphics_;
  }
  [[nodiscard]] services::System &system() {
    return *system_;
  }
  [[nodiscard]] const std::string &version() const {
    return system_->options().version;
  }
  /// The languages the game has, by its control data.
  [[nodiscard]] const std::vector<std::string> &languages() const {
    return languages_;
  }

  /// The guest address of a function a module exports, by its linker name.
  [[nodiscard]] std::optional<std::uint64_t> find_export(std::string_view name) const;
  [[nodiscard]] const kernel::Module &module(std::string_view name) const;

  /// Starts the program, which runs as long as the result exists.
  [[nodiscard]] kernel::RunningProgram run();

private:
  void load_modules();
  void watch(std::string_view place);
  void give_arguments(const std::vector<std::string> &arguments);

  loader::GamePackages packages_;
  std::vector<std::string> languages_;
  std::unique_ptr<services::System> system_;
  std::unique_ptr<kernel::Process> process_;
  std::unordered_map<std::string, std::uint64_t> exports_;
  std::unique_ptr<nvn::Driver> graphics_;
  std::uint64_t entry_ = 0;
  history::Files code_files_;
  std::string code_identity_;
};

/// What loses the graphics card, in a line for the log and the player. Call after the game that lost it is gone; takes
/// up to two minutes. `history_folder` is that game's.
[[nodiscard]] std::string explain_lost_card(const std::filesystem::path &history_folder);

} // namespace switchport
