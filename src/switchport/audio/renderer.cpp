#include "switchport/audio/renderer.h"

#include <lucent/log.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace switchport::audio {

namespace {

constexpr std::size_t kHeaderBytes = 0x40;
constexpr std::size_t kPoolBytes = 0x20;
constexpr std::size_t kResourceBytes = 0x70;
constexpr std::size_t kMixBytes = 0x930;
constexpr std::size_t kMixHeaderBytes = 0x20;
constexpr std::size_t kSinkBytes = 0x140;
constexpr std::size_t kStatusBytes = 0x10;
constexpr std::size_t kEffectStatusBytes = 0x90;
constexpr std::size_t kSinkStatusBytes = 0x20;
constexpr std::size_t kErrorsBytes = 0xB0;
/// A voice's description before the filters were widened, and by how much that moved what follows them.
constexpr std::size_t kVoiceBytes = 0x170;
constexpr std::size_t kWideFilterBytes = 0x18;
constexpr std::uint32_t kStereo = 2;

/// Program library revisions that added to the messages.
constexpr std::uint32_t kReportsFrames = 5;
constexpr std::uint32_t kMixesWithHeader = 7;
constexpr std::uint32_t kLongEffectStatus = 9;

enum PoolState : std::uint32_t { kRequestDetach = 2, kDetached = 3, kRequestAttach = 4, kAttached = 5 };
enum SinkType : std::uint8_t { kDeviceSink = 1 };

template <typename Value> Value at(std::span<const std::uint8_t> data, std::size_t offset) {
    Value value{};
    if (offset + sizeof(Value) <= data.size()) {
        std::memcpy(&value, data.data() + offset, sizeof(Value));
    }
    return value;
}

const std::uint8_t* memory(std::uint64_t address) {
    return reinterpret_cast<const std::uint8_t*>(address); // NOLINT(performance-no-int-to-ptr)
}

struct Sizes {
    std::uint32_t revision;
    std::uint32_t behaviour;
    std::uint32_t pools;
    std::uint32_t voices;
    std::uint32_t resources;
    std::uint32_t effects;
    std::uint32_t mixes;
    std::uint32_t sinks;
    std::uint32_t performance;
    std::uint32_t splitters;
    std::uint32_t render_info;
    std::array<std::uint32_t, 4> reserved;
    std::uint32_t total;
};
static_assert(sizeof(Sizes) == kHeaderBytes);

} // namespace

/// Hands out the sections of an update in order.
class Renderer::Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}
    std::span<const std::uint8_t> take(std::size_t size) {
        if (size > data_.size()) {
            complete_ = false;
            size = data_.size();
        }
        const auto section = data_.first(size);
        data_ = data_.subspan(size);
        return section;
    }
    [[nodiscard]] bool complete() const {
        return complete_;
    }

private:
    std::span<const std::uint8_t> data_;
    bool complete_ = true;
};

class Renderer::Writer {
public:
    explicit Writer(std::span<std::uint8_t> data) : data_(data), all_(data.size()) {}
    std::uint32_t skip(std::size_t size) {
        data_ = data_.subspan(std::min(size, data_.size()));
        return static_cast<std::uint32_t>(size);
    }
    template <typename Value> void put(std::size_t offset, const Value& value) {
        if (offset + sizeof(Value) <= data_.size()) {
            std::memcpy(data_.data() + offset, &value, sizeof(Value));
        }
    }
    [[nodiscard]] std::uint32_t written() const {
        return static_cast<std::uint32_t>(all_ - data_.size());
    }

private:
    std::span<std::uint8_t> data_;
    std::size_t all_;
};

Renderer::Renderer(const RendererParameters& parameters, bool audible, std::function<void()> frame_done)
    : parameters_(parameters), revision_((parameters.revision >> 24) - '0'), frame_done_(std::move(frame_done)),
      output_(parameters.sample_rate, kStereo, audible), resources_(parameters.voices), voices_(parameters.voices), mixes_(parameters.submixes + 1),
      sinks_(parameters.sinks), samples_(parameters.sample_count), finished_(std::size_t{parameters.sample_count} * kStereo),
      thread_([this] { run(); }) {
    lucent::info("audio", "renderer revision {}: {} Hz, {} voices, {} submixes, {} effects", revision_, parameters.sample_rate, parameters.voices,
                 parameters.submixes, parameters.effects);
}

Renderer::~Renderer() {
    stopping_ = true;
    thread_.join();
}

void Renderer::update_voice(Voice& voice, std::span<const std::uint8_t> data) {
    voice.in_use = at<std::uint8_t>(data, 9) != 0;
    if (!voice.in_use) {
        return;
    }
    const std::size_t shift = data.size() > kVoiceBytes ? kWideFilterBytes : 0;
    const auto channel_ids = at<std::array<std::uint32_t, kChannels>>(data, 320 + shift);
    const std::uint32_t channels = std::min<std::uint32_t>(at<std::uint32_t>(data, 24), kChannels);
    for (std::uint32_t i = 0; i < channels; ++i) {
        voice.channels.at(i) = std::min(channel_ids.at(i), static_cast<std::uint32_t>(resources_.size() - 1));
    }
    if (at<std::uint8_t>(data, 8) != 0) {
        voice.fresh = true;
        voice.waiting = {};
        for (std::uint32_t i = 0; i < channels; ++i) {
            resources_[voice.channels.at(i)].reader.reset();
        }
    }
    const auto resource = [&](std::uint32_t channel) -> ChannelReader& { return resources_[voice.channels.at(channel)].reader; };

    voice.source.format = static_cast<SampleFormat>(at<std::uint8_t>(data, 11));
    voice.source.channels = channels;
    voice.sample_rate = at<std::uint32_t>(data, 12);
    voice.priority = at<std::uint32_t>(data, 16);
    voice.pitch = at<float>(data, 28);
    voice.volume = at<float>(data, 32);
    if (voice.fresh) {
        voice.last_volume = voice.volume;
    }
    const auto coefficients = at<std::uint64_t>(data, 72 + shift);
    voice.source.adpcm_coefficients = {reinterpret_cast<const std::int16_t*>(memory(coefficients)),
                                       coefficients == 0 ? 0 : at<std::uint64_t>(data, 80 + shift) / sizeof(std::int16_t)};
    voice.mix = at<std::int32_t>(data, 88 + shift);
    const auto decoding = at<std::uint16_t>(data, 348 + shift);
    voice.source.restarts_count_on_loop = (decoding & 1) != 0;
    voice.source.rate = (decoding & 2) != 0 ? 1.0F : static_cast<float>(voice.sample_rate) / static_cast<float>(parameters_.sample_rate) * voice.pitch;

    for (std::size_t i = 0; i < kWaveBuffers; ++i) {
        const auto wave = data.subspan(96 + shift + i * 56, 56);
        if (at<std::uint8_t>(wave, 26) != 0) {
            continue;
        }
        const auto context = at<std::uint64_t>(wave, 32);
        voice.source.buffers.at(i) = {.data = memory(at<std::uint64_t>(wave, 0)),
                                      .size = at<std::uint64_t>(wave, 8),
                                      .start = at<std::uint32_t>(wave, 16),
                                      .end = at<std::uint32_t>(wave, 20),
                                      .loop_start = at<std::uint32_t>(wave, 48),
                                      .loop_end = at<std::uint32_t>(wave, 52),
                                      .loop_count = at<std::int32_t>(wave, 28),
                                      .loops = at<std::uint8_t>(wave, 24) != 0,
                                      .ends_stream = at<std::uint8_t>(wave, 25) != 0,
                                      .adpcm_context = context == 0 ? nullptr : memory(context)};
        voice.waiting.at(i) = true;
    }

    std::size_t flushed = at<std::uint32_t>(data, 64 + shift);
    for (std::uint8_t left = at<std::uint8_t>(data, 345 + shift); left > 0; --left, ++flushed) {
        const std::size_t buffer = flushed % kWaveBuffers;
        const bool waiting = std::exchange(voice.waiting.at(buffer), false);
        for (std::uint32_t i = 0; i < channels; ++i) {
            if (waiting || resource(i).queued(buffer)) {
                resource(i).skip(buffer);
            }
        }
    }

    const auto state = static_cast<PlayState>(at<std::uint8_t>(data, 10));
    if (state == PlayState::Stopped && voice.state != PlayState::Stopped) {
        voice.waiting = {};
        for (std::uint32_t i = 0; i < channels; ++i) {
            resource(i).stop();
        }
    }
    voice.state = state;
}

void Renderer::update_mix(std::span<const std::uint8_t> data) {
    const auto id = at<std::uint32_t>(data, 16);
    if (id >= mixes_.size()) {
        return;
    }
    Mix& mix = mixes_[id];
    mix.in_use = at<std::uint8_t>(data, 12) != 0;
    mix.volume = at<float>(data, 0);
    mix.buffer_count = std::min<std::uint32_t>(at<std::uint32_t>(data, 8), kMixBuffers);
    mix.volumes = at<decltype(mix.volumes)>(data, 36);
    mix.destination = at<std::int32_t>(data, 36 + sizeof(mix.volumes));
}

void Renderer::update_sink(Sink& sink, std::span<const std::uint8_t> data) {
    sink.in_use = at<std::uint8_t>(data, 1) != 0 && at<std::uint8_t>(data, 0) == kDeviceSink;
    sink.channels = std::min<std::uint32_t>(at<std::uint32_t>(data, 0x120), kChannels);
    sink.buffers = at<decltype(sink.buffers)>(data, 0x124);
    constexpr std::array<float, 4> kDefaultDownMix = {1.0F, 0.707F, 0.251F, 0.707F};
    sink.down_mix = at<std::uint8_t>(data, 0x12B) != 0 ? at<decltype(sink.down_mix)>(data, 0x12C) : kDefaultDownMix;
}

bool Renderer::update(std::span<const std::uint8_t> input, std::span<std::uint8_t> output) {
    const std::lock_guard lock(mutex_);
    std::ranges::fill(output, std::uint8_t{0});
    Reader reader(input);
    Writer writer(output);
    const auto sizes = at<Sizes>(reader.take(kHeaderBytes), 0);
    Sizes reply{};
    reply.revision = sizes.revision;
    Writer header = writer;
    writer.skip(kHeaderBytes);

    reader.take(sizes.behaviour);
    for (std::size_t i = 0; i < sizes.pools / kPoolBytes; ++i) {
        const auto wanted = at<std::uint32_t>(reader.take(kPoolBytes), 16);
        if (wanted == kRequestAttach || wanted == kRequestDetach) {
            writer.put(0, wanted == kRequestAttach ? std::uint32_t{kAttached} : std::uint32_t{kDetached});
        }
        reply.pools += writer.skip(kStatusBytes);
    }
    for (ChannelResource& resource : resources_) {
        resource.volumes = at<decltype(resource.volumes)>(reader.take(kResourceBytes), 4);
    }
    const std::size_t voice_bytes = voices_.empty() ? 0 : sizes.voices / voices_.size();
    for (Voice& voice : voices_) {
        const auto data = reader.take(voice_bytes);
        update_voice(voice, data);
        if (voice.in_use && !voice.fresh && voice.source.channels != 0) {
            const ChannelReader& channel = resources_[voice.channels[0]].reader;
            writer.put(0, channel.samples_played());
            writer.put(8, channel.buffers_played());
        }
        reply.voices += writer.skip(kStatusBytes);
    }
    const auto effects = reader.take(sizes.effects);
    if (std::ranges::any_of(effects, [](std::uint8_t byte) { return byte != 0; })) {
        lucent::debug("audio", "the program uses effects, which are left out");
    }
    for (std::uint32_t i = 0; i < parameters_.effects; ++i) {
        reply.effects += writer.skip(revision_ >= kLongEffectStatus ? kEffectStatusBytes : kStatusBytes);
    }
    reader.take(sizes.splitters);
    auto mixes = reader.take(sizes.mixes);
    if (revision_ >= kMixesWithHeader) {
        mixes = mixes.subspan(std::min(kMixHeaderBytes, mixes.size()));
    }
    for (; mixes.size() >= kMixBytes; mixes = mixes.subspan(kMixBytes)) {
        update_mix(mixes.first(kMixBytes));
    }
    for (Sink& sink : sinks_) {
        update_sink(sink, reader.take(kSinkBytes));
        reply.sinks += writer.skip(kSinkStatusBytes);
    }
    reader.take(sizes.performance);
    reply.performance = writer.skip(kStatusBytes);
    reply.behaviour = writer.skip(kErrorsBytes);
    if (revision_ >= kReportsFrames) {
        writer.put(0, frames_);
        reply.render_info = writer.skip(kStatusBytes);
    }
    reply.total = writer.written();
    header.put(0, reply);
    return reader.complete();
}

void Renderer::render_voice(Voice& voice) {
    voice.fresh = false;
    if (voice.state != PlayState::Started) {
        return;
    }
    const std::uint32_t channels = voice.source.channels;
    for (std::size_t buffer = 0; buffer < kWaveBuffers; ++buffer) {
        if (std::exchange(voice.waiting.at(buffer), false)) {
            for (std::uint32_t i = 0; i < channels; ++i) {
                resources_[voice.channels.at(i)].reader.queue(buffer);
            }
        }
    }
    const float ramp = 1.0F / static_cast<float>(samples_.size());
    const float volume_step = (voice.volume - voice.last_volume) * ramp;
    Mix* mix = voice.mix >= 0 && static_cast<std::size_t>(voice.mix) < mixes_.size() ? &mixes_[static_cast<std::size_t>(voice.mix)] : nullptr;
    for (std::uint32_t i = 0; i < channels; ++i) {
        ChannelResource& resource = resources_[voice.channels.at(i)];
        resource.reader.read(voice.source, i, samples_);
        for (std::size_t s = 0; s < samples_.size(); ++s) {
            samples_[s] *= voice.last_volume + volume_step * static_cast<float>(s);
        }
        for (std::size_t target = 0; mix != nullptr && mix->in_use && target < mix->buffer_count; ++target) {
            const float from = resource.last_volumes.at(target);
            const float step = (resource.volumes.at(target) - from) * ramp;
            if (from == 0 && step == 0) {
                continue;
            }
            float* out = mix->samples.data() + target * samples_.size();
            for (std::size_t s = 0; s < samples_.size(); ++s) {
                out[s] += samples_[s] * (from + step * static_cast<float>(s));
            }
        }
        resource.last_volumes = resource.volumes;
    }
    voice.last_volume = voice.volume;
}

void Renderer::render_mixes() {
    // Farthest from the final mix first, so each is complete before it is mixed on.
    std::vector<std::pair<std::size_t, std::size_t>> order;
    for (std::size_t id = 1; id < mixes_.size(); ++id) {
        std::size_t distance = 0;
        for (std::size_t next = id; mixes_[next].in_use && next != 0 && distance <= mixes_.size(); ++distance) {
            const std::int32_t to = mixes_[next].destination;
            next = to >= 0 && static_cast<std::size_t>(to) < mixes_.size() ? static_cast<std::size_t>(to) : 0;
        }
        if (distance != 0) {
            order.emplace_back(distance, id);
        }
    }
    std::ranges::sort(order, std::greater{});
    for (const auto& [distance, id] : order) {
        const Mix& from = mixes_[id];
        if (from.destination < 0 || static_cast<std::size_t>(from.destination) >= mixes_.size()) {
            continue;
        }
        Mix& to = mixes_[static_cast<std::size_t>(from.destination)];
        for (std::size_t source = 0; source < from.buffer_count; ++source) {
            for (std::size_t target = 0; target < to.buffer_count; ++target) {
                const float volume = from.volume * from.volumes.at(source).at(target);
                for (std::size_t s = 0; volume != 0 && s < samples_.size(); ++s) {
                    to.samples[target * samples_.size() + s] += from.samples[source * samples_.size() + s] * volume;
                }
            }
        }
    }
}

void Renderer::play_sinks() {
    const Mix& final = mixes_[0];
    std::ranges::fill(finished_, std::int16_t{0});
    for (const Sink& sink : sinks_) {
        if (!sink.in_use || !final.in_use) {
            continue;
        }
        for (std::size_t s = 0; s < samples_.size(); ++s) {
            std::array<float, kChannels> in{};
            for (std::size_t channel = 0; channel < sink.channels; ++channel) {
                const std::size_t buffer = sink.buffers.at(channel);
                in.at(channel) = buffer < final.buffer_count ? final.samples[buffer * samples_.size() + s] * final.volume : 0;
            }
            if (sink.channels == 1) {
                in[1] = in[0];
            } else if (sink.channels == kChannels) {
                const float shared = in[2] * sink.down_mix[1] + in[3] * sink.down_mix[2];
                in[0] = in[0] * sink.down_mix[0] + shared + in[4] * sink.down_mix[3];
                in[1] = in[1] * sink.down_mix[0] + shared + in[5] * sink.down_mix[3];
            }
            for (std::size_t side = 0; side < kStereo; ++side) {
                std::int16_t& out = finished_[s * kStereo + side];
                out = static_cast<std::int16_t>(std::clamp(static_cast<float>(out) + in.at(side), -32768.0F, 32767.0F));
            }
        }
    }
    output_.push(finished_);
}

void Renderer::render() {
    const std::lock_guard lock(mutex_);
    for (Mix& mix : mixes_) {
        mix.samples.assign(mix.in_use ? kMixBuffers * samples_.size() : 0, 0.0F);
    }
    for (Voice& voice : voices_) {
        if (voice.in_use) {
            render_voice(voice);
        }
    }
    render_mixes();
    play_sinks();
    ++frames_;
}

void Renderer::run() {
    constexpr std::chrono::milliseconds kRest{1};
    while (!stopping_) {
        if (!running_ || !output_.wants_more()) {
            std::this_thread::sleep_for(kRest);
            continue;
        }
        render();
        frame_done_();
    }
}

} // namespace switchport::audio
