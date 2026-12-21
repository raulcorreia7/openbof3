#pragma once

#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <string_view>
#include <vector>

namespace foundation::io {

// Reads spread over logical ticks. Each tick reads at most a fixed number of bytes, serving requests
// strictly in submission order, so which tick completes a request depends only on the request sizes
// and the budget, never on timing. vfs::read_range is the synchronous path.
class read_queue {
public:
    using ticket = std::uint64_t;

    struct completion {
        ticket id;
        std::expected<std::vector<std::byte>, vfs_error> bytes; // short only at the end of the file
    };

    // Throws std::invalid_argument when bytes_per_tick is zero.
    explicit read_queue(std::size_t bytes_per_tick);

    // Opens path now, so later changes to the vfs do not affect the request; an error is delivered
    // by the next tick in order like any result.
    ticket submit(const vfs& files, std::string_view path, std::uint64_t offset, std::uint64_t size);
    bool cancel(ticket id);
    // Advances one tick and returns the requests it finished, in submission order.
    [[nodiscard]] std::vector<completion> tick();
    [[nodiscard]] std::size_t pending() const noexcept { return requests_.size(); }

private:
    struct request {
        ticket id;
        std::expected<std::unique_ptr<byte_source>, vfs_error> source;
        std::uint64_t offset;
        std::uint64_t remaining;
        std::vector<std::byte> bytes;
    };

    std::size_t budget_;
    std::deque<request> requests_;
    ticket next_ = 1;
};

} // namespace foundation::io
