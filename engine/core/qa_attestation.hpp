#pragma once

// Self-attesting in-toto Statement v1 QA attestation emitter and verifier.
// Produces canonical JSON with SHA-256 predicate digest for tamper detection.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core::qa {

inline constexpr StrView kInTotoStatementType = "https://in-toto.io/Statement/v1";
inline constexpr StrView kDefaultPredicateType = "https://engine.dev/attestation/v1";

struct AttestationSubject {
    Str name;
    Str sha256;
};

struct GateMeasurement {
    Str gate_id;
    Str tier;
    bool passed = false;
    f64 duration_ms = 0.0;
    Str metric_summary;
};

struct AttestationReport {
    Str commit_sha;
    Str builder_id;
    Str timestamp_utc;
    u32 vulkan_vuid_count = 0u;
    bool audio_vanilla_zero_lsb = true;
    std::vector<AttestationSubject> subjects;
    std::vector<GateMeasurement> gates;
    Str predicate_type{kDefaultPredicateType};
};

[[nodiscard]] Str BuildAttestationStatementJson(const AttestationReport& report);
[[nodiscard]] bool VerifyAttestationStatementJson(StrView json_text);

} // namespace core::qa
