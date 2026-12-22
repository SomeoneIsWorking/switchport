#pragma once

#include "switchport/nvn/commands.h"
#include "switchport/nvn/functions.h"

#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace switchport::nvn {

/// A part of the guest's command memory a recording stands in for.
struct CommandRange {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
};

/// Finished recordings by handle. One lives as long as nothing else is recorded over its command memory, which is
/// how long the program may submit it.
class RecordingStore {
public:
    NVNcommandHandle publish(std::shared_ptr<const Recording> recording, const std::vector<CommandRange>& ranges);
    [[nodiscard]] std::shared_ptr<const Recording> find(NVNcommandHandle handle) const;

private:
    struct Entry {
        std::shared_ptr<const Recording> recording;
        std::vector<std::uint64_t> ranges;
    };
    struct Claim {
        std::uint64_t end = 0;
        NVNcommandHandle handle = 0;
    };
    void drop_overlapping(const CommandRange& range);

    mutable std::mutex mutex_;
    std::unordered_map<NVNcommandHandle, Entry> entries_;
    std::map<std::uint64_t, Claim> claims_;
    NVNcommandHandle next_handle_ = 1;
};

/// A command buffer being filled. The commands themselves are kept on the host; the guest's command memory is only
/// counted, as large as the console's driver would need, because programs lay out and recycle memory by that count.
class CommandRecorder {
public:
    CommandRecorder(NVNcommandBuffer* guest, RecordingStore& store) : guest_(guest), store_(store) {}

    void begin();
    NVNcommandHandle end();
    [[nodiscard]] bool recording() const {
        return recording_ != nullptr;
    }

    template <typename Command> void add(const Command& command) {
        target().append(command);
        spend(cost(Command::kOp, 1));
    }
    template <typename Command> void add(const Command& command, const typename Command::Trailing* values, std::size_t count) {
        target().append(command, values, count);
        spend(cost(Command::kOp, count));
    }
    void call(NVNcommandHandle handle);
    void fence(SyncRecord* sync);

    void add_command_memory(std::uint64_t address, std::uint64_t size);
    void add_control_memory(std::uint64_t size);
    /// Asks the program for more command memory when the last command did not fit.
    void settle(cpu::Core& core);

    struct Memory {
        std::uint64_t base = 0;
        std::uint64_t size = 0;
        std::uint64_t used = 0;

        [[nodiscard]] std::uint64_t left() const {
            return used < size ? size - used : 0;
        }
    };
    [[nodiscard]] const Memory& command_memory() const {
        return command_;
    }
    [[nodiscard]] const Memory& control_memory() const {
        return control_;
    }

    std::uint64_t memory_callback = 0;
    std::uint64_t memory_callback_data = 0;
    std::int64_t copy_row_stride = 0;
    std::int64_t copy_image_stride = 0;

private:
    static constexpr std::uint64_t kControlEntryBytes = 8;

    static std::uint64_t cost(Op op, std::size_t count);
    Recording& target();
    void spend(std::uint64_t bytes);
    void close_range();

    NVNcommandBuffer* guest_;
    RecordingStore& store_;
    std::shared_ptr<Recording> recording_;
    std::vector<CommandRange> ranges_;
    Memory command_;
    Memory control_;
    std::uint64_t range_begin_ = 0;
};

/// The functions that fill command buffers.
void add_command_functions(Functions& functions, RecordingStore& store);

} // namespace switchport::nvn
