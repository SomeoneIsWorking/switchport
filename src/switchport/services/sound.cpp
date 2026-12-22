#include "switchport/services/sound.h"

#include "switchport/audio/output.h"
#include "switchport/audio/renderer.h"

#include <lucent/log.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

namespace switchport::services {

namespace {

inline constexpr Result kInvalidMessage{153, 41};
inline constexpr std::uint32_t kSampleRate = 48000;
inline constexpr std::uint32_t kStereo = 2;
/// More than the console's own renderer would ask for; nothing is kept there.
inline constexpr std::uint64_t kWorkBufferBytes = 0x100000;

struct DeviceName {
    std::array<char, 0x100> text{};
};
constexpr DeviceName kTelevision{{'A', 'u', 'd', 'i', 'o', 'T', 'v', 'O', 'u', 't', 'p', 'u', 't'}};
constexpr DeviceName kDefaultOutput{{'D', 'e', 'v', 'i', 'c', 'e', 'O', 'u', 't'}};

class AudioRenderer final : public ipc::Service {
public:
    AudioRenderer(const audio::RendererParameters& parameters, bool audible, kernel::Scheduler& scheduler)
        : Service("IAudioRenderer"),
          renderer_(parameters, audible, [&scheduler, frame_done = frame_done_] { scheduler.signal(*frame_done); }) {
        answer(0, "GetSampleRate", parameters.sample_rate);
        answer(1, "GetSampleCount", parameters.sample_count);
        answer(2, "GetMixBufferCount", parameters.mix_buffers);
        on(3, "GetState", [this](ipc::Request& request) {
            request.out(renderer_.running() ? 0U : 1U);
            return kSuccess;
        });
        const auto update = [this, &scheduler](ipc::Request& request) {
            const bool complete = renderer_.update(request.input(), request.output());
            scheduler.clear(*frame_done_);
            return complete ? kSuccess : kInvalidMessage;
        };
        on(4, "RequestUpdate", update);
        on(5, "Start", [this](ipc::Request&) {
            renderer_.set_running(true);
            return kSuccess;
        });
        on(6, "Stop", [this](ipc::Request&) {
            renderer_.set_running(false);
            return kSuccess;
        });
        on(7, "QuerySystemEvent", [this](ipc::Request& request) {
            request.copy_handle(frame_done_);
            return kSuccess;
        });
        accept(8, "SetRenderingTimeLimit");
        answer(9, "GetRenderingTimeLimit", 100U);
        on(10, "RequestUpdateAuto", update);
        accept(12, "SetVoiceDropParameter");
        answer(13, "GetVoiceDropParameter", 1.0F);
    }

private:
    std::shared_ptr<kernel::Event> frame_done_ = std::make_shared<kernel::Event>();
    audio::Renderer renderer_;
};

class AudioDevices final : public ipc::Service {
public:
    AudioDevices() : Service("IAudioDevice") {
        const auto list = [](ipc::Request& request) {
            request.write_output(0, kTelevision);
            request.out(1U);
            return kSuccess;
        };
        const auto active = [](ipc::Request& request) {
            request.write_output(0, kTelevision);
            return kSuccess;
        };
        const auto quiet_event = [event = std::make_shared<kernel::Event>()](ipc::Request& request) {
            request.copy_handle(event);
            return kSuccess;
        };
        on(0, "ListAudioDeviceName", list);
        accept(1, "SetAudioDeviceOutputVolume");
        answer(2, "GetAudioDeviceOutputVolume", 1.0F);
        on(3, "GetActiveAudioDeviceName", active);
        on(4, "QueryAudioDeviceSystemEvent", quiet_event);
        answer(5, "GetActiveChannelCount", kStereo);
        on(6, "ListAudioDeviceNameAuto", list);
        accept(7, "SetAudioDeviceOutputVolumeAuto");
        answer(8, "GetAudioDeviceOutputVolumeAuto", 1.0F);
        on(10, "GetActiveAudioDeviceNameAuto", active);
        on(11, "QueryAudioDeviceInputEvent", quiet_event);
        on(12, "QueryAudioDeviceOutputEvent", quiet_event);
        on(13, "GetActiveAudioOutputDeviceName", active);
        on(14, "ListAudioOutputDeviceName", list);
    }
};

class AudioRendererManager final : public ipc::Service {
public:
    explicit AudioRendererManager(bool audible) : Service("audren:u") {
        on(0, "OpenAudioRenderer", [audible](ipc::Request& request) {
            const auto parameters = request.in<audio::RendererParameters>();
            request.move_object(std::make_shared<AudioRenderer>(parameters, audible, request.process.scheduler()));
            return kSuccess;
        });
        answer(1, "GetWorkBufferSize", kWorkBufferBytes);
        const auto devices = [] { return std::make_shared<AudioDevices>(); };
        open(2, "GetAudioDeviceService", devices);
        open(4, "GetAudioDeviceServiceWithRevisionInfo", devices);
    }
};

/// Plays the buffers a program hands over, one after another, and gives them back.
class AudioOut final : public ipc::Service {
public:
    AudioOut(std::uint32_t channels, bool audible, kernel::Scheduler& scheduler)
        : Service("IAudioOut"), scheduler_(scheduler), output_(kSampleRate, channels, audible), channels_(channels), thread_([this] { run(); }) {
        on(0, "GetAudioOutState", [this](ipc::Request& request) {
            request.out(playing_ ? 0U : 1U);
            return kSuccess;
        });
        on(1, "Start", [this](ipc::Request&) {
            playing_ = true;
            return kSuccess;
        });
        on(2, "Stop", [this](ipc::Request&) {
            playing_ = false;
            release_all();
            return kSuccess;
        });
        const auto append = [this](ipc::Request& request) {
            struct UserBuffer {
                std::uint64_t next = 0;
                std::uint64_t samples = 0;
                std::uint64_t capacity = 0;
                std::uint64_t size = 0;
                std::uint64_t offset = 0;
            } buffer;
            const auto tag = request.in<std::uint64_t>();
            const auto source = request.input();
            std::memcpy(&buffer, source.data(), std::min(source.size(), sizeof(buffer)));
            const std::lock_guard lock(mutex_);
            queued_.push_back({.tag = tag, .samples = buffer.samples + buffer.offset, .size = buffer.size});
            return kSuccess;
        };
        on(3, "AppendAudioOutBuffer", append);
        on(4, "RegisterBufferEvent", [this](ipc::Request& request) {
            request.copy_handle(released_event_);
            return kSuccess;
        });
        const auto released = [this](ipc::Request& request) {
            const auto target = request.output();
            const std::lock_guard lock(mutex_);
            std::uint32_t count = 0;
            for (; !released_.empty() && (count + 1) * sizeof(std::uint64_t) <= target.size(); ++count) {
                std::memcpy(target.data() + count * sizeof(std::uint64_t), &released_.front(), sizeof(std::uint64_t));
                released_.pop_front();
            }
            if (count != 0) {
                lucent::debug("audio", "{} buffers played, {} waiting", count, queued_.size());
            }
            request.out(count);
            return kSuccess;
        };
        on(5, "GetReleasedAudioOutBuffers", released);
        on(6, "ContainsAudioOutBuffer", [this](ipc::Request& request) {
            const auto tag = request.in<std::uint64_t>();
            const std::lock_guard lock(mutex_);
            request.out(std::uint8_t{std::ranges::any_of(queued_, [tag](const Buffer& buffer) { return buffer.tag == tag; })});
            return kSuccess;
        });
        on(7, "AppendAudioOutBufferAuto", append);
        on(8, "GetReleasedAudioOutBuffersAuto", released);
        on(9, "GetAudioOutBufferCount", [this](ipc::Request& request) {
            const std::lock_guard lock(mutex_);
            request.out(static_cast<std::uint32_t>(queued_.size()));
            return kSuccess;
        });
        on(10, "GetAudioOutPlayedSampleCount", [this](ipc::Request& request) {
            request.out(played_.load());
            return kSuccess;
        });
        on(11, "FlushAudioOutBuffers", [this](ipc::Request& request) {
            release_all();
            request.out(std::uint8_t{1});
            return kSuccess;
        });
        accept(12, "SetAudioOutVolume");
        answer(13, "GetAudioOutVolume", 1.0F);
    }
    ~AudioOut() override {
        stopping_ = true;
        thread_.join();
    }

private:
    struct Buffer {
        std::uint64_t tag = 0;
        std::uint64_t samples = 0;
        std::uint64_t size = 0;
    };

    void release_all() {
        {
            const std::lock_guard lock(mutex_);
            for (const Buffer& buffer : queued_) {
                released_.push_back(buffer.tag);
            }
            queued_.clear();
        }
        scheduler_.signal(*released_event_);
    }

    void run() {
        constexpr std::chrono::milliseconds kRest{1};
        while (!stopping_) {
            Buffer next;
            if (playing_ && output_.wants_more()) {
                const std::lock_guard lock(mutex_);
                if (!queued_.empty()) {
                    next = queued_.front();
                    queued_.pop_front();
                    output_.push({reinterpret_cast<const std::int16_t*>(next.samples), next.size / sizeof(std::int16_t)}); // NOLINT(performance-no-int-to-ptr)
                    played_ += next.size / sizeof(std::int16_t) / channels_;
                    released_.push_back(next.tag);
                }
            }
            if (next.samples == 0) {
                std::this_thread::sleep_for(kRest);
            } else {
                scheduler_.signal(*released_event_);
            }
        }
    }

    kernel::Scheduler& scheduler_;
    audio::Output output_;
    std::uint32_t channels_;
    std::shared_ptr<kernel::Event> released_event_ = std::make_shared<kernel::Event>();
    std::mutex mutex_;
    std::deque<Buffer> queued_;
    std::deque<std::uint64_t> released_;
    std::atomic<std::uint64_t> played_{0};
    std::atomic<bool> playing_{false};
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

class AudioOutManager final : public ipc::Service {
public:
    explicit AudioOutManager(bool audible) : Service("audout:u") {
        const auto list = [](ipc::Request& request) {
            request.write_output(0, kDefaultOutput);
            request.out(1U);
            return kSuccess;
        };
        const auto open_output = [audible](ipc::Request& request) {
            enum Format : std::uint32_t { kPcm16 = 2 };
            enum State : std::uint32_t { kStopped = 1 };
            (void)request.in<std::uint32_t>();
            const auto wanted = request.in<std::uint16_t>();
            const std::uint32_t channels = wanted == 0 ? kStereo : wanted;
            request.write_output(0, kDefaultOutput);
            request.out(kSampleRate);
            request.out(channels);
            request.out(kPcm16);
            request.out(kStopped);
            request.move_object(std::make_shared<AudioOut>(channels, audible, request.process.scheduler()));
            return kSuccess;
        };
        on(0, "ListAudioOuts", list);
        on(1, "OpenAudioOut", open_output);
        on(2, "ListAudioOutsAuto", list);
        on(3, "OpenAudioOutAuto", open_output);
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_audio_renderers(bool audible) {
    return std::make_shared<AudioRendererManager>(audible);
}
std::shared_ptr<ipc::Service> create_audio_outputs(bool audible) {
    return std::make_shared<AudioOutManager>(audible);
}

} // namespace switchport::services
