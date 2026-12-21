#include <content/retail/messages.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <utility>

namespace content::retail {
namespace {

using namespace wire;
constexpr usize max_offset = 0xffff;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid message table offset or extent");
}

} // namespace

MessageTable parse_messages(Bytes bytes) {
    auto length = read16(bytes, 0);
    check(length >= 2 && length % 2 == 0 && length <= bytes.size() && bytes.size() <= max_offset);
    std::vector<usize> offsets;
    for (u32 i = 0; i < length; i += 2) offsets.push_back(read16(bytes, i));
    auto starts = offsets;
    starts.push_back(bytes.size());
    std::ranges::sort(starts);
    starts.erase(std::ranges::unique(starts).begin(), starts.end());
    check(starts.front() == length && starts.back() == bytes.size());
    std::vector<Buffer> messages;
    for (usize i = 1; i < starts.size(); ++i)
        messages.emplace_back(bytes.begin() + starts[i - 1], bytes.begin() + starts[i]);
    std::vector<std::optional<usize>> slots;
    for (auto offset : offsets) {
        if (offset == bytes.size())
            slots.emplace_back(std::nullopt);
        else
            slots.emplace_back(std::ranges::lower_bound(starts, offset) - starts.begin());
    }
    return {std::move(slots), std::move(messages)};
}

Buffer encode_messages(const MessageTable& table) {
    check(!table.slots.empty() && table.slots.size() <= max_offset / 2);
    check(table.messages.size() <= table.slots.size());
    usize size = table.slots.size() * 2;
    std::vector<u16> starts;
    for (const auto& message : table.messages) {
        check(!message.empty() && message.size() <= max_offset - size);
        starts.push_back(static_cast<u16>(size));
        size += message.size();
    }
    Buffer out;
    out.reserve(size);
    std::vector<bool> used(starts.size());
    for (auto slot : table.slots) {
        if (slot) {
            check(*slot < starts.size());
            used[*slot] = true;
            put16(out, starts[*slot]);
        } else
            put16(out, static_cast<u16>(size));
    }
    check(read16(out, 0) == table.slots.size() * 2 && std::ranges::find(used, false) == used.end());
    for (const auto& message : table.messages) append(out, message);
    return out;
}

} // namespace content::retail
