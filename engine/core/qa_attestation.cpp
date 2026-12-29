#include <engine/core/json/json.hpp>
#include <engine/core/qa_attestation.hpp>
#include <engine/core/sha256.hpp>

#include <algorithm>
#include <cmath>
#include <span>

namespace core::qa {

namespace {

constexpr usize kSha256HexLength = kSha256DigestSize * 2u;
constexpr usize kStatementReserveBytes = 1024u;
constexpr usize kPredicateReserveBytes = 512u;

[[nodiscard]] bool IsLowerHexDigit(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

[[nodiscard]] bool IsValidSha256Hex(StrView text) noexcept {
    return text.size() == kSha256HexLength && std::ranges::all_of(text, IsLowerHexDigit);
}

[[nodiscard]] f64 SanitizeDurationMs(f64 value) noexcept {
    return std::isfinite(value) && value >= 0.0 ? value : 0.0;
}

[[nodiscard]] Str SerializePredicateJson(const AttestationReport& report) {
    json::Writer w{kPredicateReserveBytes};
    w.BeginObject();
    w.Key("provenance").BeginObject();
    w.Key("commitSha").value(report.commit_sha);
    w.Key("builderId").value(report.builder_id);
    w.Key("timestampUtc").value(report.timestamp_utc);
    w.EndObject();

    w.Key("invariants").BeginObject();
    w.Key("vulkanVuidCount").value(report.vulkan_vuid_count);
    w.Key("audioVanillaZeroLsb").value(report.audio_vanilla_zero_lsb);
    w.EndObject();

    w.Key("gates").BeginArray();
    for (const GateMeasurement& g : report.gates) {
        w.BeginObject();
        w.Key("gateId").value(g.gate_id);
        w.Key("tier").value(g.tier);
        w.Key("passed").value(g.passed);
        w.Key("durationMs").value(SanitizeDurationMs(g.duration_ms));
        w.Key("metricSummary").value(g.metric_summary);
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

[[nodiscard]] bool VerifySubjects(const json::Value* subjects_val) noexcept {
    if (!subjects_val) return false;
    const json::Value::Array* arr = subjects_val->AsArray();
    if (!arr) return false;
    return std::ranges::all_of(*arr, [](const json::Value& item) noexcept {
        const json::Value* name = item.find("name");
        const json::Value* digest = item.find("digest");
        if (!name || !digest) return false;
        const Opt<StrView> name_str = name->AsString();
        const json::Value* sha = digest->find("sha256");
        if (!name_str || name_str->empty() || !sha) return false;
        const Opt<StrView> sha_str = sha->AsString();
        return sha_str && IsValidSha256Hex(*sha_str);
    });
}

[[nodiscard]] bool ParseGate(const json::Value& item, GateMeasurement& out) {
    const json::Value* id = item.find("gateId");
    const json::Value* tier = item.find("tier");
    const json::Value* passed = item.find("passed");
    const json::Value* duration = item.find("durationMs");
    const json::Value* summary = item.find("metricSummary");
    if (!id || !tier || !passed || !duration || !summary) return false;

    const Opt<StrView> id_s = id->AsString();
    const Opt<StrView> tier_s = tier->AsString();
    const Opt<bool> passed_b = passed->AsBool();
    const Opt<f64> dur_f = duration->AsF64();
    const Opt<StrView> sum_s = summary->AsString();
    if (!id_s || !tier_s || !passed_b || !dur_f || !sum_s || !std::isfinite(*dur_f) || *dur_f < 0.0) {
        return false;
    }

    out.gate_id = Str{*id_s};
    out.tier = Str{*tier_s};
    out.passed = *passed_b;
    out.duration_ms = *dur_f;
    out.metric_summary = Str{*sum_s};
    return true;
}

[[nodiscard]] bool ParsePredicate(const json::Value& pred, AttestationReport& out) {
    const json::Value* prov = pred.find("provenance");
    const json::Value* inv = pred.find("invariants");
    const json::Value* gates = pred.find("gates");
    if (!prov || !inv || !gates) return false;

    const json::Value* commit = prov->find("commitSha");
    const json::Value* builder = prov->find("builderId");
    const json::Value* ts = prov->find("timestampUtc");
    const json::Value* vuid = inv->find("vulkanVuidCount");
    const json::Value* audio = inv->find("audioVanillaZeroLsb");
    if (!commit || !builder || !ts || !vuid || !audio) return false;

    const Opt<StrView> commit_s = commit->AsString();
    const Opt<StrView> builder_s = builder->AsString();
    const Opt<StrView> ts_s = ts->AsString();
    const Opt<u64> vuid_u = vuid->AsU64();
    const Opt<bool> audio_b = audio->AsBool();
    const json::Value::Array* gate_arr = gates->AsArray();
    if (!commit_s || !builder_s || !ts_s || !vuid_u || !audio_b || !gate_arr) return false;

    out.commit_sha = Str{*commit_s};
    out.builder_id = Str{*builder_s};
    out.timestamp_utc = Str{*ts_s};
    out.vulkan_vuid_count = static_cast<u32>(*vuid_u);
    out.audio_vanilla_zero_lsb = *audio_b;
    out.gates.reserve(gate_arr->size());
    for (const json::Value& gval : *gate_arr) {
        GateMeasurement gm{};
        if (!ParseGate(gval, gm)) return false;
        out.gates.push_back(std::move(gm));
    }
    return true;
}

} // namespace

Str BuildAttestationStatementJson(const AttestationReport& report) {
    const Str predicate_json = SerializePredicateJson(report);
    const Str predicate_sha256 = Sha256Hex(StrView{predicate_json});
    const StrView pred_type = report.predicate_type.empty() ? kDefaultPredicateType : StrView{report.predicate_type};

    json::Writer w{kStatementReserveBytes};
    w.BeginObject();
    w.Key("_type").value(kInTotoStatementType);
    w.Key("subject").BeginArray();
    for (const AttestationSubject& s : report.subjects) {
        w.BeginObject();
        w.Key("name").value(s.name);
        w.Key("digest").BeginObject();
        w.Key("sha256").value(s.sha256);
        w.EndObject();
        w.EndObject();
    }
    w.EndArray();
    w.Key("predicateType").value(pred_type);
    w.Key("predicate").RawJson(predicate_json);
    w.Key("predicateDigest").BeginObject();
    w.Key("sha256").value(predicate_sha256);
    w.EndObject();
    w.EndObject();
    return w.Take();
}

bool VerifyAttestationStatementJson(StrView json_text) {
    const auto parsed = json::ParseText(json_text);
    if (!parsed.has_value() || !parsed->IsObject()) return false;

    const json::Value& root = *parsed;
    const json::Value* type_val = root.find("_type");
    const json::Value* pred_type_val = root.find("predicateType");
    const json::Value* pred_val = root.find("predicate");
    const json::Value* digest_val = root.find("predicateDigest");
    if (!type_val || !pred_type_val || !pred_val || !digest_val) return false;

    const Opt<StrView> type_s = type_val->AsString();
    const Opt<StrView> pred_type_s = pred_type_val->AsString();
    if (!type_s || *type_s != kInTotoStatementType || !pred_type_s || pred_type_s->empty()) return false;
    if (!VerifySubjects(root.find("subject"))) return false;

    const json::Value* sha_val = digest_val->find("sha256");
    if (!sha_val) return false;
    const Opt<StrView> expected_sha = sha_val->AsString();
    if (!expected_sha || !IsValidSha256Hex(*expected_sha)) return false;

    AttestationReport reconstructed{};
    if (!ParsePredicate(*pred_val, reconstructed)) return false;
    const Str canonical_pred = SerializePredicateJson(reconstructed);
    const Str actual_sha = Sha256Hex(StrView{canonical_pred});

    const ByteSpan expected_bytes = std::as_bytes(std::span{expected_sha->data(), expected_sha->size()});
    const ByteSpan actual_bytes = std::as_bytes(std::span{actual_sha.data(), actual_sha.size()});
    return ConstantTimeEqual(expected_bytes, actual_bytes);
}

} // namespace core::qa
