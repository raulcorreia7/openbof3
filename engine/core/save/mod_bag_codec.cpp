#include <engine/core/json/json.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/save/mod_bag_codec.hpp>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace io {
namespace {

using core::Expected;
using core::i64;
using core::Str;
using core::StrView;
using core::memory::ModBag;
using core::memory::ModValue;

void EncodeModValue(core::json::Writer& writer, const ModValue& val) {
    writer.BeginObject();
    if (const auto* b = std::get_if<bool>(&val)) {
        writer.Key("t").value("b").Key("v").value(*b);
    } else if (const auto* i = std::get_if<i64>(&val)) {
        writer.Key("t").value("i").Key("v").value(*i);
    } else if (const auto* f = std::get_if<core::f64>(&val)) {
        writer.Key("t").value("f").Key("v").value(*f);
    } else if (const auto* s = std::get_if<Str>(&val)) {
        writer.Key("t").value("s").Key("v").value(StrView{*s});
    }
    writer.EndObject();
}

[[nodiscard]] Expected<ModValue, Str> DecodeModValue(const core::json::Value& entry) {
    const core::json::Value* tag_val = entry.find("t");
    const core::json::Value* raw_val = entry.find("v");
    if (tag_val == nullptr || raw_val == nullptr) {
        return std::unexpected(Str{"mod data entry missing 't' or 'v'"});
    }
    const auto tag = tag_val->AsString();
    if (!tag.has_value()) {
        return std::unexpected(Str{"mod data entry tag must be a string"});
    }
    if (*tag == "b") {
        const auto b = raw_val->AsBool();
        if (!b.has_value()) return std::unexpected(Str{"mod data bool entry has wrong type"});
        return ModValue{*b};
    }
    if (*tag == "i") {
        if (const auto i = raw_val->AsI64()) return ModValue{*i};
        if (const auto u = raw_val->AsU64()) return ModValue{static_cast<i64>(*u)};
        return std::unexpected(Str{"mod data int entry has wrong type"});
    }
    if (*tag == "f") {
        const auto f = raw_val->AsF64();
        if (!f.has_value()) return std::unexpected(Str{"mod data float entry has wrong type"});
        return ModValue{*f};
    }
    if (*tag == "s") {
        const auto s = raw_val->AsString();
        if (!s.has_value()) return std::unexpected(Str{"mod data string entry has wrong type"});
        return ModValue{Str{*s}};
    }
    return std::unexpected(Str{"unknown mod data value tag"});
}

[[nodiscard]] std::vector<byte> ToBytes(StrView text) {
    std::vector<byte> out(text.size());
    if (!text.empty()) {
        std::memcpy(out.data(), text.data(), text.size());
    }
    return out;
}

} // namespace

void WriteModBagToSlot(SaveSlotRecord& slot, const ModBag& bag) {
    std::erase_if(slot.sections, [](const SaveSection& sec) noexcept { return sec.kind == SectionKind::ModData; });

    const auto entries = bag.SortedEntries();
    core::usize i = 0u;
    while (i < entries.size()) {
        const StrView mod_id = entries[i].mod_id;
        core::json::Writer writer;
        writer.BeginObject();
        while (i < entries.size() && entries[i].mod_id == mod_id) {
            writer.Key(entries[i].key);
            EncodeModValue(writer, *entries[i].value);
            ++i;
        }
        writer.EndObject();
        slot.UpsertSection(SaveSection{
            .kind = SectionKind::ModData,
            .schema_version = kSaveArchiveSchemaVersion,
            .namespace_id = Str{mod_id},
            .data = ToBytes(writer.View()),
        });
    }
}

Expected<ModBag, Str> ReadModBagFromSlot(const SaveSlotRecord& slot) {
    ModBag bag;
    for (const SaveSection& sec : slot.sections) {
        if (sec.kind != SectionKind::ModData) continue;
        const StrView text{reinterpret_cast<const char*>(sec.data.data()), sec.data.size()};
        const auto parsed = core::json::ParseText(text);
        if (!parsed.has_value()) {
            return std::unexpected(Str{"invalid mod data JSON in namespace "} + sec.namespace_id);
        }
        const auto* obj = parsed->AsObject();
        if (obj == nullptr) {
            return std::unexpected(Str{"mod data JSON root must be an object"});
        }
        for (const auto& [key, val] : *obj) {
            auto decoded = DecodeModValue(val);
            if (!decoded.has_value()) return std::unexpected(decoded.error());
            bag.Set(sec.namespace_id, key, std::move(*decoded));
        }
    }
    return bag;
}

} // namespace io
