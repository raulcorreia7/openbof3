#include <bof3/assets/formats/messages.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>
#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr usize kMaxOffset = 0xffff;

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid message table offset or extent");
}

} // namespace

MessageTable ParseMessages(Bytes bytes) {
    auto length = Read16(bytes, 0);
    Check(length >= 2 && length % 2 == 0 && length <= bytes.size() && bytes.size() <= kMaxOffset);
    std::vector<usize> offsets;
    for (u32 i = 0; i < length; i += 2) offsets.push_back(Read16(bytes, i));
    auto starts = offsets;
    starts.push_back(bytes.size());
    std::ranges::sort(starts);
    starts.erase(std::ranges::unique(starts).begin(), starts.end());
    Check(starts.front() == length && starts.back() == bytes.size());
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

Buffer EncodeMessages(const MessageTable& table) {
    Check(!table.slots.empty() && table.slots.size() <= kMaxOffset / 2);
    Check(table.messages.size() <= table.slots.size());
    usize size = table.slots.size() * 2;
    std::vector<u16> starts;
    for (const auto& message : table.messages) {
        Check(!message.empty() && message.size() <= kMaxOffset - size);
        starts.push_back(static_cast<u16>(size));
        size += message.size();
    }
    Buffer out;
    out.reserve(size);
    std::vector<bool> used(starts.size());
    for (auto slot : table.slots) {
        if (slot) {
            Check(*slot < starts.size());
            used[*slot] = true;
            Put16(out, starts[*slot]);
        } else
            Put16(out, static_cast<u16>(size));
    }
    Check(Read16(out, 0) == table.slots.size() * 2 && std::ranges::find(used, false) == used.end());
    for (const auto& message : table.messages) Append(out, message);
    return out;
}

} // namespace bof3::assets::formats
