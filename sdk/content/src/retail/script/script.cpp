#include <content/retail/script.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/animation.hpp"

#include <algorithm>
#include <limits>

namespace content::retail {
namespace {

using namespace wire;

ScriptSection read_section(Bytes bytes) {
    auto length = read16(bytes, 0);
    if (!length || length % 2 || length > bytes.size()) throw std::runtime_error("invalid script slot table");
    ScriptSection result;
    std::vector<usize> starts;
    for (u32 i = 0; i < length; i += 2) {
        auto offset = read16(bytes, i);
        if (offset > bytes.size()) throw std::runtime_error("script record outside section");
        auto pos = std::ranges::lower_bound(starts, offset);
        auto index = pos - starts.begin();
        if (pos == starts.end())
            starts.push_back(offset);
        else if (*pos != offset)
            throw std::runtime_error("unordered script record");
        result.slots.push_back(static_cast<u16>(index));
    }
    starts.push_back(bytes.size());
    for (usize i = 1; i < starts.size(); ++i) {
        auto begin = starts[i - 1];
        auto record = bytes.subspan(begin, starts[i] - begin);
        if (record.empty())
            result.records.emplace_back();
        else
            result.records.emplace_back(read_clip(record, ClipSource::script));
    }
    return result;
}

Buffer write_section(const ScriptSection& section) {
    Buffer data;
    std::vector<u16> offsets;
    for (const auto& clip : section.records) {
        offsets.push_back(static_cast<u16>(2 * section.slots.size() + data.size()));
        if (clip) append(data, write_clip(*clip, ClipSource::script));
    }
    Buffer bytes;
    for (auto slot : section.slots) put16(bytes, offsets[slot]);
    append(bytes, data);
    return bytes;
}

} // namespace

ScriptTable parse_script(wire::Bytes bytes) {
    auto length = wire::read32(bytes, 0);
    if (!length || length % 4 || length >= bytes.size() || bytes.size() > std::numeric_limits<u32>::max())
        throw std::runtime_error("invalid script directory");
    ScriptTable result;
    for (usize i = 0; i < length; i += 4) {
        auto begin = wire::read32(bytes, i);
        auto end = i + 4 < length ? wire::read32(bytes, i + 4) : bytes.size();
        if (end <= begin || end > bytes.size()) throw std::runtime_error("invalid script section span");
        result.sections_.push_back(read_section(bytes.subspan(begin, end - begin)));
    }
    return result;
}

wire::Buffer encode_script(const ScriptTable& scripts) {
    wire::Buffer out;
    wire::Buffer data;
    auto directory = scripts.sections().size() * 4;
    for (const auto& section : scripts.sections()) {
        wire::put32(out, static_cast<u32>(directory + data.size()));
        wire::append(data, write_section(section));
    }
    wire::append(out, data);
    return out;
}

} // namespace content::retail
