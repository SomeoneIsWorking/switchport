#pragma once

#include "switchport/history/files.h"
#include "switchport/kernel/process.h"
#include "switchport/nvn/frame.h"
#include "switchport/nvn/redrawn_pictures.h"
#include "switchport/nvn/shader_use.h"
#include "switchport/nvn/upscaling.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::host {
class PictureSurface;
} // namespace switchport::host

namespace switchport::nvn {

/// Empty paths for nowhere.
struct ShaderOptions {
  /// For maintainers: every translation as SPIR-V.
  std::filesystem::path dump_folder;
  /// What this run translates, to prepare the next one.
  history::Files history;
  /// The same for pipelines, where the graphics driver draws with them.
  history::Files pipeline_history;
  /// Prepares what the program loads though no run drew with it yet.
  bool foresees = true;
  /// For maintainers; without it the graphics driver decides.
  std::optional<ShaderUse> use;
};

/// NVN for one process: takes the place of the graphics driver inside the guest's SDK.
class Driver {
public:
  /// Finds an SDK function by its linker name.
  using FindExport = std::function<std::optional<std::uint64_t>(std::string_view name)>;

  /// Throws `std::runtime_error` when the graphics card cannot be used. Call before the process starts.
  /// Pictures go to `surface` when there is one.
  Driver(kernel::Process &process,
         const FindExport &find_export,
         const host::PictureSurface *surface,
         const ShaderOptions &shader_options);
  ~Driver();
  Driver(const Driver &) = delete;
  Driver &operator=(const Driver &) = delete;

  /// Pictures of the program the port draws on.
  [[nodiscard]] RedrawnPictures &redrawn();
  /// Whether and where the scene is enlarged with FSR 1.
  [[nodiscard]] Upscaling &upscaling();
  /// The graphics card was lost or the renderer failed, so nothing is drawn any more.
  [[nodiscard]] bool stopped() const;
  /// Loses the graphics card, for a maintainer to see what the port makes of it.
  void lose_card();
  /// How many pictures the program presented.
  [[nodiscard]] std::uint64_t presented() const;
  /// The next picture the program presents.
  [[nodiscard]] std::optional<Frame> capture(std::chrono::milliseconds timeout);
  /// Texels at a place in the program's memory, as the graphics card has them at a place in the frame.
  [[nodiscard]] std::optional<RawPicture> capture_texture(const TextureRequest &request,
                                                          std::chrono::milliseconds timeout);
  /// Memory as the graphics card sees it; empty when no pool holds all of it.
  [[nodiscard]] std::vector<std::uint8_t> read_memory(std::uint64_t address, std::size_t bytes);
  /// Everything drawn for the next frame, as text for a maintainer.
  [[nodiscard]] std::optional<std::string> trace_frame(std::chrono::milliseconds timeout);
  /// Has the log get a few values of everything drawn for the next frame.
  void sample_frame();
  /// What the renderer has done so far, for a maintainer to read.
  [[nodiscard]] std::string describe() const;

private:
  class Parts;
  std::unique_ptr<Parts> parts_;
};

} // namespace switchport::nvn
