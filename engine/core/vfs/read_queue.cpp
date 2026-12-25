#include <engine/core/vfs/read_queue.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

using namespace core;

namespace io {

ReadQueue::ReadQueue(usize bytes_per_tick) : m_budget(bytes_per_tick) {
    if (bytes_per_tick == 0) throw std::invalid_argument("read_queue needs a nonzero byte budget");
}

ReadQueue::ticket ReadQueue::Submit(const Vfs& files, std::string_view path, u64 offset, u64 size) {
    Request next{m_next++, files.Open(path), offset, 0, {}};
    if (next.source) {
        const auto length = (*next.source)->size();
        if (offset > length)
            next.source = std::unexpected(VfsError::OutOfRange);
        else
            next.remaining = std::min(size, length - offset);
    }
    m_requests.push_back(std::move(next));
    return m_requests.back().id;
}

bool ReadQueue::Cancel(ticket id) {
    return std::erase_if(m_requests, [id](const Request& r) { return r.id == id; }) != 0;
}

std::vector<ReadQueue::Completion> ReadQueue::Tick() {
    std::vector<Completion> done;
    usize budget = m_budget;
    while (!m_requests.empty()) {
        auto& head = m_requests.front();
        if (head.source && head.remaining > 0) {
            if (budget == 0) break;
            const auto chunk = static_cast<usize>(std::min<u64>(budget, head.remaining));
            const auto start = head.bytes.size();
            head.bytes.resize(start + chunk);
            if (!ReadExact(**head.source, head.offset, std::span(head.bytes).subspan(start)))
                head.source = std::unexpected(VfsError::Io);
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
        m_requests.pop_front();
    }
    return done;
}

} // namespace io
