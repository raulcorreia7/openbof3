#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <string_view>
#include <vector>

namespace io {

// Reads spread over logical ticks. Each tick reads at most a fixed number of bytes, serving requests
// strictly in submission order, so which tick completes a request depends only on the request sizes
// and the budget, never on timing. vfs::read_range is the synchronous path.
class ReadQueue {
public:
    using ticket = core::u64;

    struct Completion {
        ticket id;
        std::expected<std::vector<std::byte>, VfsError> bytes; // short only at the end of the file
    };

    // Throws std::invalid_argument when bytes_per_tick is zero.
    explicit ReadQueue(core::usize bytes_per_tick);

    // Opens path now, so later changes to the vfs do not affect the request; an error is delivered
    // by the next tick in order like any result.
    ticket Submit(const Vfs& files, std::string_view path, core::u64 offset, core::u64 size);
    bool Cancel(ticket id);
    // Advances one tick and returns the requests it finished, in submission order.
    [[nodiscard]] std::vector<Completion> Tick();
    [[nodiscard]] core::usize Pending() const noexcept { return m_requests.size(); }

private:
    struct Request {
        ticket id;
        std::expected<std::unique_ptr<ByteSource>, VfsError> source;
        core::u64 offset;
        core::u64 remaining;
        std::vector<std::byte> bytes;
    };

    core::usize m_budget;
    std::deque<Request> m_requests;
    ticket m_next = 1;
};

} // namespace io
