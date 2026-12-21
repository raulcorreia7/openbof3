#include <content/retail/module.hpp>

#include "../wire/wire.hpp"

namespace content::retail {

ModuleImage parse_module(wire::Bytes bytes) {
    auto id = wire::read32(bytes, 0);
    return {id, {bytes.begin() + 4, bytes.end()}};
}

wire::Buffer encode_module(const ModuleImage& image) {
    wire::Buffer out;
    out.reserve(4 + image.body.size());
    wire::put32(out, image.id);
    wire::append(out, image.body);
    return out;
}

} // namespace content::retail
