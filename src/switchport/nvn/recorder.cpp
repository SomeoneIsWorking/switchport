#include "switchport/nvn/recorder.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

void RecordingStore::drop_overlapping(const CommandRange& range) {
    auto claim = claims_.upper_bound(range.begin);
    if (claim != claims_.begin() && std::prev(claim)->second.end > range.begin) {
        --claim;
    }
    while (claim != claims_.end() && claim->first < range.end) {
        const auto entry = entries_.find(claim->second.handle);
        for (const std::uint64_t begin : entry->second.ranges) {
            claims_.erase(begin);
        }
        entries_.erase(entry);
        claim = claims_.lower_bound(range.begin);
    }
}

NVNcommandHandle RecordingStore::publish(std::shared_ptr<const Recording> recording, const std::vector<CommandRange>& ranges) {
    const std::lock_guard lock(mutex_);
    const NVNcommandHandle handle = next_handle_++;
    Entry& entry = entries_[handle];
    entry.recording = std::move(recording);
    for (const CommandRange& range : ranges) {
        drop_overlapping(range);
        claims_[range.begin] = {.end = range.end, .handle = handle};
        entry.ranges.push_back(range.begin);
    }
    return handle;
}

std::shared_ptr<const Recording> RecordingStore::find(NVNcommandHandle handle) const {
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(handle);
    if (found == entries_.end()) {
        lucent::error("nvn", "command handle {:#x} names no recording: its command memory was recorded over", handle);
        return nullptr;
    }
    return found->second.recording;
}

/// Bytes the console's driver writes for a command, close enough to size memory by.
std::uint64_t CommandRecorder::cost(Op op, std::size_t count) {
    switch (op) {
    case Op::SetRenderTargets:
        return 480;
    case Op::BindProgram:
        return 160;
    case Op::BindBuffers:
        return 24 * count;
    case Op::BindHandles:
        return 12 * count;
    case Op::BindVertexAttributes:
    case Op::BindVertexStreams:
        return 8 + 4 * count;
    case Op::SetViewports:
        return 40 * count;
    case Op::SetScissors:
    case Op::SetDepthRanges:
        return 16 * count;
    case Op::UpdateBuffer:
        return 24 + 4 * count;
    case Op::CopyBufferTexture:
    case Op::CopyTexture:
    case Op::ClearTexture:
        return 240;
    case Op::DrawTexture:
        return 120;
    case Op::Dispatch:
        return 80;
    case Op::Draw:
    case Op::DrawIndirect:
    case Op::CopyBuffer:
    case Op::ClearBuffer:
        return 48;
    default:
        return 16;
    }
}

Recording& CommandRecorder::target() {
    if (recording_ == nullptr) {
        lucent::error("nvn", "a command was recorded outside of BeginRecording");
        begin();
    }
    return *recording_;
}

void CommandRecorder::begin() {
    recording_ = std::make_shared<Recording>();
    ranges_.clear();
    range_begin_ = command_.base + command_.used;
}

void CommandRecorder::close_range() {
    const std::uint64_t end = command_.base + std::min(command_.used, command_.size);
    if (end > range_begin_) {
        ranges_.push_back({.begin = range_begin_, .end = end});
    }
}

NVNcommandHandle CommandRecorder::end() {
    target();
    close_range();
    control_.used += kControlEntryBytes;
    return store_.publish(std::exchange(recording_, nullptr), ranges_);
}

void CommandRecorder::spend(std::uint64_t bytes) {
    command_.used += bytes;
}

void CommandRecorder::call(NVNcommandHandle handle) {
    Recording& recording = target();
    if (auto called = store_.find(handle)) {
        recording.append(Call{.index = recording.calls.size()});
        recording.calls.push_back(std::move(called));
        control_.used += kControlEntryBytes;
    }
}

void CommandRecorder::fence(SyncRecord* sync) {
    Recording& recording = target();
    recording.append(FenceSync{.index = recording.fences.size()});
    recording.fences.push_back(sync);
    spend(cost(Op::FenceSync, 1));
}

void CommandRecorder::add_command_memory(std::uint64_t address, std::uint64_t size) {
    if (recording_ != nullptr) {
        close_range();
    }
    // What did not fit in the old memory goes to the front of the new.
    const std::uint64_t carried = command_.used > command_.size ? command_.used - command_.size : 0;
    command_ = {.base = address, .size = size, .used = recording_ != nullptr ? std::min(carried, size) : 0};
    range_begin_ = address;
}

void CommandRecorder::add_control_memory(std::uint64_t size) {
    control_ = {.base = 0, .size = size, .used = 0};
}

void CommandRecorder::settle(cpu::Core& core) {
    if (memory_callback == 0) {
        return;
    }
    const auto ask = [&](NVNcommandBufferMemoryEvent event, std::uint64_t needed) {
        kernel::Process::continue_in(core, memory_callback, {reinterpret_cast<std::uint64_t>(guest_), event, needed, memory_callback_data});
    };
    if (command_.used > command_.size) {
        ask(NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY, std::max<std::uint64_t>(command_.used - command_.size, 512));
    } else if (control_.used > control_.size) {
        ask(NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY, 256);
    }
}

} // namespace switchport::nvn
