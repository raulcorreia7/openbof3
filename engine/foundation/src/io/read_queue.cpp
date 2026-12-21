#include <foundation/io/read_queue.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace foundation::io {

read_queue::read_queue(std::size_t bytes_per_tick) : budget_(bytes_per_tick) {
    if (bytes_per_tick == 0) throw std::invalid_argument("read_queue needs a nonzero byte budget");
}

read_queue::ticket read_queue::submit(const vfs& files, std::string_view path, std::uint64_t offset,
                                      std::uint64_t size) {
    request next{next_++, files.open(path), offset, 0, {}};
    if (next.source) {
        const auto length = (*next.source)->size();
        if (offset > length)
            next.source = std::unexpected(vfs_error::out_of_range);
        else
            next.remaining = std::min(size, length - offset);
    }
    requests_.push_back(std::move(next));
    return requests_.back().id;
}

bool read_queue::cancel(ticket id) {
    return std::erase_if(requests_, [id](const request& r) { return r.id == id; }) != 0;
}

std::vector<read_queue::completion> read_queue::tick() {
    std::vector<completion> done;
    std::size_t budget = budget_;
    while (!requests_.empty()) {
        auto& head = requests_.front();
        if (head.source && head.remaining > 0) {
            if (budget == 0) break;
            const auto chunk = static_cast<std::size_t>(std::min<std::uint64_t>(budget, head.remaining));
            const auto start = head.bytes.size();
            head.bytes.resize(start + chunk);
            if (!read_exact(**head.source, head.offset, std::span(head.bytes).subspan(start)))
                head.source = std::unexpected(vfs_error::io);
            head.offset += chunk;
            head.remaining -= chunk;
            budget -= chunk;
            continue; // a request left unfinished has used up the budget, so the next pass stops
        }
        // Finished reads, failed opens and empty reads complete here, in submission order.
        if (head.source)
            done.push_back({head.id, std::move(head.bytes)});
        else
            done.push_back({head.id, std::unexpected(head.source.error())});
        requests_.pop_front();
    }
    return done;
}

} // namespace foundation::io
