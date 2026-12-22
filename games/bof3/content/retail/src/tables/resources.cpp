#include <bof3/content/retail/resources.hpp>

#include "../wire/wire.hpp"

namespace bof3::retail {

ResourceTable ParseResources(wire::Bytes bytes) {
    auto split = wire::Read32(bytes, 4);
    if (wire::Read32(bytes, 0) != 8 || split < 8 || split > bytes.size())
        throw std::runtime_error("invalid resource section offset");
    return {ParseMessages(bytes.subspan(8, split - 8)), ParseMessages(bytes.subspan(split))};
}

wire::Buffer EncodeResources(const ResourceTable& table) {
    auto first = EncodeMessages(table.first);
    auto second = EncodeMessages(table.second);
    wire::Buffer out;
    out.reserve(8 + first.size() + second.size());
    wire::Put32(out, 8);
    wire::Put32(out, 8 + static_cast<u32>(first.size()));
    wire::Append(out, first);
    wire::Append(out, second);
    return out;
}

} // namespace bof3::retail
