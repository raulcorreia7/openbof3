#include <bof3/assets/formats/script.hpp>
#include <engine/core/scalars.hpp>

#include "wire_animation.hpp"

#include <algorithm>
#include <limits>

namespace bof3::assets::formats {
namespace {

using namespace wire;

constexpr usize kScriptDirEntryBytes = 4;

ScriptSection ReadSection(Bytes bytes) {
    auto length = Read16(bytes, 0);
    if (!length || length % 2 || length > bytes.size()) throw std::runtime_error("invalid script slot table");
    ScriptSection result;
    std::vector<usize> starts;
    for (u32 i = 0; i < length; i += 2) {
        auto offset = Read16(bytes, i);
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
            result.records.emplace_back(ReadClip(record, ClipSource::Script));
    }
    return result;
}

Buffer WriteSection(const ScriptSection& section) {
    Buffer data;
    std::vector<u16> offsets;
    for (const auto& clip : section.records) {
        offsets.push_back(static_cast<u16>(2 * section.slots.size() + data.size()));
        if (clip) Append(data, WriteClip(*clip, ClipSource::Script));
    }
    Buffer bytes;
    for (auto slot : section.slots) Put16(bytes, offsets[slot]);
    Append(bytes, data);
    return bytes;
}

} // namespace

ScriptTable ParseScript(wire::Bytes bytes) {
    auto length = wire::Read32(bytes, 0);
    if (!length || length % kScriptDirEntryBytes || length >= bytes.size() ||
        bytes.size() > std::numeric_limits<u32>::max())
        throw std::runtime_error("invalid script directory");
    ScriptTable result;
    for (usize i = 0; i < length; i += kScriptDirEntryBytes) {
        auto begin = wire::Read32(bytes, i);
        auto end = i + kScriptDirEntryBytes < length ? wire::Read32(bytes, i + kScriptDirEntryBytes) : bytes.size();
        if (end <= begin || end > bytes.size()) throw std::runtime_error("invalid script section span");
        result.m_sections.push_back(ReadSection(bytes.subspan(begin, end - begin)));
    }
    return result;
}

wire::Buffer EncodeScript(const ScriptTable& scripts) {
    wire::Buffer out;
    wire::Buffer data;
    auto directory = scripts.Sections().size() * kScriptDirEntryBytes;
    for (const auto& section : scripts.Sections()) {
        wire::Put32(out, static_cast<u32>(directory + data.size()));
        wire::Append(data, WriteSection(section));
    }
    wire::Append(out, data);
    return out;
}

} // namespace bof3::assets::formats
