#include <bof3/assets/formats/resources.hpp>

#include "wire.hpp"

namespace bof3::assets::formats {
namespace {

constexpr usize kResourceHeaderBytes = 8;
constexpr usize kSecondOffsetField = 4;

} // namespace

ResourceTable ParseResources(wire::Bytes bytes) {
    auto split = wire::Read32(bytes, kSecondOffsetField);
    if (wire::Read32(bytes, 0) != kResourceHeaderBytes || split < kResourceHeaderBytes || split > bytes.size())
        throw std::runtime_error("invalid resource section offset");
    return {ParseMessages(bytes.subspan(kResourceHeaderBytes, split - kResourceHeaderBytes)),
            ParseMessages(bytes.subspan(split))};
}

wire::Buffer EncodeResources(const ResourceTable& table) {
    auto first = EncodeMessages(table.first);
    auto second = EncodeMessages(table.second);
    wire::Buffer out;
    out.reserve(kResourceHeaderBytes + first.size() + second.size());
    wire::Put32(out, kResourceHeaderBytes);
    wire::Put32(out, kResourceHeaderBytes + static_cast<u32>(first.size()));
    wire::Append(out, first);
    wire::Append(out, second);
    return out;
}

} // namespace bof3::assets::formats
