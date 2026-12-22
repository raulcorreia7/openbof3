#include <bof3/content/retail/module.hpp>

#include "../wire/wire.hpp"

namespace bof3::retail {

ModuleImage ParseModule(wire::Bytes bytes) {
    auto id = wire::Read32(bytes, 0);
    return {id, {bytes.begin() + 4, bytes.end()}};
}

wire::Buffer EncodeModule(const ModuleImage& image) {
    wire::Buffer out;
    out.reserve(4 + image.body.size());
    wire::Put32(out, image.id);
    wire::Append(out, image.body);
    return out;
}

} // namespace bof3::retail
