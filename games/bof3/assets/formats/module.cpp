#include <bof3/assets/formats/module.hpp>

#include "wire.hpp"

namespace bof3::assets::formats {
namespace {

constexpr usize kModuleHeaderBytes = 4;

} // namespace

ModuleImage ParseModule(wire::Bytes bytes) {
    auto id = wire::Read32(bytes, 0);
    return {id, {bytes.begin() + kModuleHeaderBytes, bytes.end()}};
}

wire::Buffer EncodeModule(const ModuleImage& image) {
    wire::Buffer out;
    out.reserve(kModuleHeaderBytes + image.body.size());
    wire::Put32(out, image.id);
    wire::Append(out, image.body);
    return out;
}

} // namespace bof3::assets::formats
