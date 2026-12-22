#include <engine/client/error_assets.hpp>

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

} // namespace

TEST_CASE("error_assets produces magenta/black checkerboard RGBA8 texture and sentinel metadata") {
    const ErrorTextureData& tex = DefaultErrorTexture();
    CHECK(tex.width_px == kErrorTextureSizePx);
    CHECK(tex.height_px == kErrorTextureSizePx);
    CHECK(tex.rgba8.size() == kErrorTextureByteCount);

    // Top-left cell (0,0) is magenta (255, 0, 255, 255).
    CHECK(tex.rgba8[0] == kErrorMagentaR);
    CHECK(tex.rgba8[1] == kErrorMagentaG);
    CHECK(tex.rgba8[2] == kErrorMagentaB);
    CHECK(tex.rgba8[3] == kErrorOpaqueA);

    // Adjacent cell (cell_x=1, cell_y=0) is black (0, 0, 0, 255).
    const usize black_offset = static_cast<usize>(kErrorCheckerCellPx) * kErrorTextureChannels;
    CHECK(tex.rgba8[black_offset + 0u] == kErrorBlackR);
    CHECK(tex.rgba8[black_offset + 1u] == kErrorBlackG);
    CHECK(tex.rgba8[black_offset + 2u] == kErrorBlackB);
    CHECK(tex.rgba8[black_offset + 3u] == kErrorOpaqueA);

    const ErrorSpriteMeta& sprite = DefaultErrorSpriteMeta();
    CHECK(sprite.is_sentinel);
    CHECK(sprite.width_px == kErrorTextureSizePx);
    CHECK(sprite.height_px == kErrorTextureSizePx);
    CHECK(sprite.u0 == doctest::Approx(0.0f));
    CHECK(sprite.u1 == doctest::Approx(1.0f));

    const ErrorMeshMeta& mesh = DefaultErrorMeshMeta();
    CHECK(mesh.is_sentinel);
    CHECK(mesh.vertex_count == kErrorMeshVertexCount);
    CHECK(mesh.index_count == kErrorMeshIndexCount);
    for (const u16 idx : mesh.indices) {
        CHECK(idx < mesh.vertex_count);
    }
}

TEST_CASE("error_assets throttles missing/corrupt warnings and evicts cleanly without overflow") {
    ErrorAssets assets{60u};
    std::vector<MissingAssetWarning> received;
    assets.SetWarningCallback([&received](const MissingAssetWarning& w) { received.push_back(w); });

    CHECK(assets.ReportMissingOrCorrupt("models/hero.glb", MissingAssetReason::Missing, 10u));
    CHECK_FALSE(assets.ReportMissingOrCorrupt("models/hero.glb", MissingAssetReason::Missing, 11u));
    CHECK_FALSE(assets.ReportMissingOrCorrupt("models/hero.glb", MissingAssetReason::Missing, 69u));
    CHECK(assets.ReportMissingOrCorrupt("models/hero.glb", MissingAssetReason::Corrupt, 70u));

    REQUIRE(received.size() == 2u);
    CHECK(received[0].reason == MissingAssetReason::Missing);
    CHECK(received[0].total_occurrences == 1u);
    CHECK(received[1].reason == MissingAssetReason::Corrupt);
    CHECK(received[1].total_occurrences == 4u);
    CHECK(assets.EmittedCount() == 2u);
    CHECK(assets.SuppressedCount() == 2u);
    CHECK(MissingAssetReasonName(MissingAssetReason::DecodeFailed) == "decode_failed");

    // Exceed kMaxTrackedWarningPaths to confirm bounded eviction works safely.
    for (usize i = 0u; i < kMaxTrackedWarningPaths + 16u; ++i) {
        const core::Str path = "missing/asset_" + std::to_string(i) + ".png";
        CHECK(assets.ReportMissingOrCorrupt(path, MissingAssetReason::Missing, 100u + i));
    }
    CHECK(assets.EmittedCount() == 2u + kMaxTrackedWarningPaths + 16u);
}
