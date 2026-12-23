#pragma once

#include "switchport/kernel/process.h"
#include "switchport/nvn/frame.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace switchport::host {
class PictureSurface;
} // namespace switchport::host

namespace switchport::nvn {

/// NVN for one process: takes the place of the graphics driver inside the guest's SDK.
class Driver {
public:
  /// Finds an SDK function by its linker name.
  using FindExport = std::function<std::optional<std::uint64_t>(std::string_view name)>;

  /// Throws `std::runtime_error` when the graphics card cannot be used. Call before the process starts.
  /// Pictures go to `surface` when there is one. Shaders are written to `shader_folder` when it is not empty.
  Driver(kernel::Process &process,
         const FindExport &find_export,
         const host::PictureSurface *surface,
         const std::filesystem::path &shader_folder);
  ~Driver();
  Driver(const Driver &) = delete;
  Driver &operator=(const Driver &) = delete;

  /// The next picture the program presents.
  [[nodiscard]] std::optional<Frame> capture(std::chrono::milliseconds timeout);
  /// The texels at a place in the program's memory, as the graphics card has them after the next frame.
  [[nodiscard]] std::optional<RawPicture> capture_texture(std::uint64_t storage, std::chrono::milliseconds timeout);
  /// Everything drawn for the next frame, as text for a maintainer.
  [[nodiscard]] std::optional<std::string> trace_frame(std::chrono::milliseconds timeout);
  /// What the renderer has done so far, for a maintainer to read.
  [[nodiscard]] std::string describe() const;

private:
  class Parts;
  std::unique_ptr<Parts> parts_;
};

} // namespace switchport::nvn
