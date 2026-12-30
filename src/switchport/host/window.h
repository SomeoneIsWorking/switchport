#pragma once

#include "switchport/host/pixel_size.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::host {

class PictureSurface;

struct WindowOptions {
  std::string title;
  int width = 1280;
  int height = 720;
  bool fullscreen = false;
  /// Never shown, for tools.
  bool hidden = false;
};

/// The game's window. Everything but `size` and `resize` belongs to the main thread.
class Window {
public:
  /// False when the host has no display to open a window on.
  [[nodiscard]] static bool available();

  /// Throws `std::runtime_error` when the window cannot be opened.
  explicit Window(const WindowOptions &options);
  ~Window();
  Window(const Window &) = delete;
  Window &operator=(const Window &) = delete;

  /// Handles what happened since the last call; false once the player closed the window.
  [[nodiscard]] bool update();
  /// The same without handling anything, for while another window of the program is in front.
  [[nodiscard]] bool open() const;
  [[nodiscard]] const PictureSurface &surface() const;
  /// Any thread.
  [[nodiscard]] PixelSize size() const;
  /// Full screen or a window, as last asked for here or with F11 or Alt+Enter.
  [[nodiscard]] bool fullscreen() const;
  void set_fullscreen(bool fullscreen);
  /// Gives the window another size, in pixels, at one of the next updates. Any thread.
  void resize(int width, int height);

private:
  class Surface;
  std::unique_ptr<Surface> surface_;
};

/// The console's names of the languages this computer is set to, first choice first.
[[nodiscard]] std::vector<std::string> preferred_languages();

/// Tells the player why the program cannot go on; returns once they close the message.
void show_error(std::string_view title, std::string_view message);

} // namespace switchport::host
