#include <content/retail/resources.hpp>

#include "wire/wire.hpp"

namespace content::retail {

ResourceTable parse_resources(wire::Bytes bytes) {
    auto split = wire::u32(bytes, 4);
    if (wire::u32(bytes, 0) != 8 || split < 8 || split > bytes.size())
        throw std::runtime_error("invalid resource section offset");
    return {parse_messages(bytes.subspan(8, split - 8)), parse_messages(bytes.subspan(split))};
}

wire::Buffer encode_resources(const ResourceTable& table) {
    auto first = encode_messages(table.first);
    auto second = encode_messages(table.second);
    wire::Buffer out;
    out.reserve(8 + first.size() + second.size());
    wire::put32(out, 8);
    wire::put32(out, 8 + static_cast<std::uint32_t>(first.size()));
    wire::append(out, first);
    wire::append(out, second);
    return out;
}

} // namespace content::retail
