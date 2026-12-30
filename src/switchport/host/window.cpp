#include "switchport/host/window.h"

#include "switchport/host/picture_surface.h"
#include "switchport/services/languages.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <lucent/log.h>

#include <atomic>
#include <cmath>
#include <memory>
#include <span>
#include <stdexcept>

namespace switchport::host {

namespace {

bool start_video() {
#ifdef __linux__
  // Without a desktop session SDL would take the whole display.
  SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland,x11", SDL_HINT_DEFAULT);
#endif
  return SDL_InitSubSystem(SDL_INIT_VIDEO);
}

} // namespace

class Window::Surface final : public PictureSurface {
public:
  explicit Surface(const WindowOptions &options) : hidden_(options.hidden), fullscreen_(options.fullscreen) {
    if (!start_video()) {
      throw std::runtime_error(std::string("no display: ") + SDL_GetError());
    }
    const SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                  (options.hidden ? SDL_WINDOW_HIDDEN : 0U) |
                                  (options.fullscreen ? SDL_WINDOW_FULLSCREEN : 0U);
    window_ = SDL_CreateWindow(options.title.c_str(), options.width, options.height, flags);
    if (window_ == nullptr) {
      const std::string reason = SDL_GetError();
      SDL_QuitSubSystem(SDL_INIT_VIDEO);
      throw std::runtime_error("the window cannot be opened: " + reason);
    }
    measure();
    SDL_AddEventWatch(&Surface::notice, this);
  }
  ~Surface() override {
    SDL_RemoveEventWatch(&Surface::notice, this);
    SDL_DestroyWindow(window_);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
  }
  Surface(const Surface &) = delete;
  Surface &operator=(const Surface &) = delete;

  [[nodiscard]] std::span<const char *const> instance_extensions() const override {
    Uint32 count = 0;
    const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
    return {names, names == nullptr ? 0 : count};
  }
  [[nodiscard]] VkSurfaceKHR create(VkInstance instance) const override {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface)) {
      throw std::runtime_error(std::string("Vulkan cannot use the window: ") + SDL_GetError());
    }
    return surface;
  }
  [[nodiscard]] Size size() const override {
    return size_;
  }
  [[nodiscard]] bool follows_display() const override {
    return !hidden_;
  }

  void handle(const SDL_Event &event) {
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
        (event.key.scancode == SDL_SCANCODE_F11 ||
         (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT) != 0))) {
      set_fullscreen(!fullscreen_);
    }
  }
  [[nodiscard]] bool open() const {
    return open_;
  }

  [[nodiscard]] bool fullscreen() const {
    return fullscreen_;
  }
  void set_fullscreen(bool fullscreen) {
    if (fullscreen != fullscreen_) {
      fullscreen_ = fullscreen;
      SDL_SetWindowFullscreen(window_, fullscreen);
    }
  }
  void resize(int width, int height) {
    wanted_ = Size{.width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height)};
  }
  void take_wanted_size() {
    const Size wanted = wanted_.exchange(Size{});
    if (wanted.width != 0) {
      const float pixels = SDL_GetWindowPixelDensity(window_);
      SDL_SetWindowSize(window_,
                        static_cast<int>(std::lround(static_cast<float>(wanted.width) / pixels)),
                        static_cast<int>(std::lround(static_cast<float>(wanted.height) / pixels)));
    }
  }

private:
  /// What happens to the window, also while another window of the program takes the events.
  static bool SDLCALL notice(void *self, SDL_Event *event) {
    auto &surface = *static_cast<Surface *>(self);
    if (event->type == SDL_EVENT_QUIT) {
      surface.open_ = false;
    }
    if (SDL_GetWindowFromEvent(event) != surface.window_) {
      return true;
    }
    switch (event->type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      surface.open_ = false;
      break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESTORED:
      surface.measure();
      break;
    case SDL_EVENT_WINDOW_MINIMIZED:
      surface.size_ = Size{};
      break;
    default:
      break;
    }
    return true;
  }

  void measure() {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    size_ = Size{.width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height)};
  }

  bool hidden_;
  bool fullscreen_;
  std::atomic<bool> open_ = true;
  SDL_Window *window_ = nullptr;
  std::atomic<Size> size_{};
  /// Nothing when no size is asked for.
  std::atomic<Size> wanted_{};
};

bool Window::available() {
  if (!start_video()) {
    return false;
  }
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  return true;
}

Window::Window(const WindowOptions &options) : surface_(std::make_unique<Surface>(options)) {}
Window::~Window() = default;

const PictureSurface &Window::surface() const {
  return *surface_;
}

PixelSize Window::size() const {
  return surface_->size();
}

bool Window::fullscreen() const {
  return surface_->fullscreen();
}

void Window::set_fullscreen(bool fullscreen) {
  surface_->set_fullscreen(fullscreen);
}

void Window::resize(int width, int height) {
  surface_->resize(width, height);
}

bool Window::update() {
  surface_->take_wanted_size();
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    surface_->handle(event);
  }
  return surface_->open();
}

bool Window::open() const {
  return surface_->open();
}

std::vector<std::string> preferred_languages() {
  int count = 0;
  const std::unique_ptr<SDL_Locale *, decltype(&SDL_free)> locales(SDL_GetPreferredLocales(&count), &SDL_free);
  std::vector<std::string> languages;
  if (locales != nullptr) {
    for (const SDL_Locale *locale : std::span(locales.get(), static_cast<std::size_t>(count))) {
      languages.push_back(
          services::console_language(locale->language, locale->country == nullptr ? "" : locale->country));
    }
  }
  return languages;
}

void show_error(std::string_view title, std::string_view message) {
  const std::string heading(title);
  const std::string text(message);
  if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, heading.c_str(), text.c_str(), nullptr)) {
    lucent::error("window", "the message cannot be shown: {}", SDL_GetError());
  }
}

} // namespace switchport::host
