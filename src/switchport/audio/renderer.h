#pragma once

#include "switchport/audio/output.h"
#include "switchport/audio/voice_reader.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace switchport::audio {

/// What a program asks for when it opens a renderer; the layout is the console's.
struct RendererParameters {
    std::uint32_t sample_rate = 0;
    std::uint32_t sample_count = 0;
    std::uint32_t mix_buffers = 0;
    std::uint32_t submixes = 0;
    std::uint32_t voices = 0;
    std::uint32_t sinks = 0;
    std::uint32_t effects = 0;
    std::uint32_t performance_frames = 0;
    std::uint8_t drops_voices = 0;
    std::uint8_t reserved = 0;
    std::uint8_t rendering_device = 0;
    std::uint8_t execution_mode = 0;
    std::uint32_t splitters = 0;
    std::uint32_t splitter_outputs = 0;
    std::uint32_t external_context_size = 0;
    std::uint32_t revision = 0;
};
static_assert(sizeof(RendererParameters) == 0x34);

/// The console's audio renderer: voices mixed by a graph the program describes anew with each update.
class Renderer {
public:
    /// `frame_done` is called from the renderer's thread after each frame while it runs.
    Renderer(const RendererParameters& parameters, bool audible, std::function<void()> frame_done);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /// Takes the program's new state and answers with the renderer's; false when the message is malformed.
    bool update(std::span<const std::uint8_t> input, std::span<std::uint8_t> output);
    void set_running(bool running) {
        running_ = running;
    }
    [[nodiscard]] bool running() const {
        return running_;
    }

    static constexpr std::size_t kMixBuffers = 24;
    static constexpr std::size_t kChannels = 6;

private:
    enum class PlayState : std::uint8_t { Started = 0, Stopped = 1, Paused = 2 };

    struct ChannelResource {
        std::array<float, kMixBuffers> volumes{};
        std::array<float, kMixBuffers> last_volumes{};
        ChannelReader reader;
    };
    struct Voice {
        bool in_use = false;
        bool fresh = false;
        PlayState state = PlayState::Stopped;
        std::uint32_t priority = 0;
        std::uint32_t sample_rate = 0;
        float pitch = 1;
        float volume = 0;
        float last_volume = 0;
        std::int32_t mix = 0;
        VoiceSource source;
        std::array<bool, kWaveBuffers> waiting{};
        std::array<std::uint32_t, kChannels> channels{};
    };
    struct Mix {
        bool in_use = false;
        float volume = 0;
        std::uint32_t buffer_count = 0;
        std::int32_t destination = 0;
        std::array<std::array<float, kMixBuffers>, kMixBuffers> volumes{};
        std::vector<float> samples;
    };
    struct Sink {
        bool in_use = false;
        std::uint32_t channels = 0;
        std::array<std::uint8_t, kChannels> buffers{};
        std::array<float, 4> down_mix{};
    };

    class Reader;
    class Writer;

    void update_voice(Voice& voice, std::span<const std::uint8_t> data);
    void update_mix(std::span<const std::uint8_t> data);
    void update_sink(Sink& sink, std::span<const std::uint8_t> data);
    void run();
    void render();
    void render_voice(Voice& voice);
    void render_mixes();
    void play_sinks();

    RendererParameters parameters_;
    std::uint32_t revision_;
    std::function<void()> frame_done_;
    Output output_;

    std::mutex mutex_;
    std::vector<ChannelResource> resources_;
    std::vector<Voice> voices_;
    std::vector<Mix> mixes_;
    std::vector<Sink> sinks_;
    std::uint64_t frames_ = 0;
    std::vector<float> samples_;
    std::vector<std::int16_t> finished_;

    std::atomic<bool> running_{false};
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

} // namespace switchport::audio
