#include <engine/client/visual_registry.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace client;
using namespace core::literals;

class FakeVisualBackend final : public IVisualBackend {
public:
    FakeVisualBackend(VisualKind kind, StrView id, bool succeed, u32 frames = 4u, Vec3 socket_pos = {0.0f, 0.0f, 0.0f})
        : m_kind(kind), m_id(id), m_succeed(succeed), m_frames(frames), m_socket_pos(socket_pos) {}

    VisualKind Kind() const noexcept override { return m_kind; }
    StrView BackendId() const noexcept override { return m_id; }

    Expected<void, VisualError> LoadAsset(StrID) override {
        ++m_load_attempts;
        if (!m_succeed) return std::unexpected(VisualError::AssetLoadFailed);
        return {};
    }

    Expected<VisualClipSample, VisualError> SampleClip(StrID, StrID clip_id, f32 normalized_phase) const override {
        VisualClipSample sample;
        sample.clip_id = clip_id;
        sample.normalized_phase = normalized_phase;
        sample.resolved_frame = SampleFrameIndex(normalized_phase, m_frames);
        sample.frame_count = m_frames;
        return sample;
    }

    Expected<SocketTransform, VisualError> SampleSocket(StrID, StrID socket_id, f32 normalized_phase) const override {
        if (socket_id != "hand"_id) return std::unexpected(VisualError::SocketNotFound);
        SocketTransform out;
        out.position = m_socket_pos + Vec3{normalized_phase, 0.0f, 0.0f};
        out.matrix[3] = core::Vec4{out.position, 1.0f};
        return out;
    }

    u32 LoadAttempts() const noexcept { return m_load_attempts; }

private:
    VisualKind m_kind;
    Str m_id;
    bool m_succeed;
    u32 m_frames;
    Vec3 m_socket_pos;
    u32 m_load_attempts = 0u;
};

} // namespace

TEST_CASE("visual_registry normalizes phase into [0, 1)") {
    CHECK(NormalizePhase(0.0f) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(0.25f) == doctest::Approx(0.25f));
    CHECK(NormalizePhase(1.0f) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(1.25f) == doctest::Approx(0.25f));
    CHECK(NormalizePhase(-0.25f) == doctest::Approx(0.75f));
    CHECK(NormalizePhase(-1.0f) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(-1e-9f) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(std::numeric_limits<f32>::quiet_NaN()) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(std::numeric_limits<f32>::infinity()) == doctest::Approx(0.0f));
    CHECK(NormalizePhase(-std::numeric_limits<f32>::infinity()) == doctest::Approx(0.0f));
}

TEST_CASE("visual_registry maps normalized phase identically across 4/16/60-frame clips") {
    CHECK(SampleFrameIndex(0.5f, 0u) == 0u);

    constexpr f32 kQuarter = 0.25f;
    CHECK(SampleFrameIndex(kQuarter, 4u) == 1u);
    CHECK(SampleFrameIndex(kQuarter, 16u) == 4u);
    CHECK(SampleFrameIndex(kQuarter, 60u) == 15u);

    constexpr f32 kHalf = 0.5f;
    CHECK(SampleFrameIndex(kHalf, 4u) == 2u);
    CHECK(SampleFrameIndex(kHalf, 16u) == 8u);
    CHECK(SampleFrameIndex(kHalf, 60u) == 30u);

    CHECK(SampleFrameIndex(-0.25f, 4u) == 3u);
    CHECK(SampleFrameIndex(-0.25f, 16u) == 12u);
    CHECK(SampleFrameIndex(-0.25f, 60u) == 45u);

    CHECK(SampleFrameIndex(1.0f, 60u) == 0u);
}

TEST_CASE("visual_registry falls back across backends with warning callbacks") {
    VisualRegistry reg;
    const StrID hero = "actor.hero"_id;
    CHECK(reg.ResolveAsset(hero) == std::unexpected(VisualError::NoBackends));

    std::vector<Str> warnings;
    reg.SetWarningCallback([&warnings](StrView msg) { warnings.emplace_back(msg); });

    auto mesh = std::make_shared<FakeVisualBackend>(VisualKind::Mesh3D, "mesh3d_fail", false, 60u);
    auto rig = std::make_shared<FakeVisualBackend>(VisualKind::Rig2D, "rig2d_fail", false, 16u);
    auto sprite =
        std::make_shared<FakeVisualBackend>(VisualKind::Sprite, "sprite_ok", true, 4u, Vec3{2.0f, 3.0f, 4.0f});

    CHECK(reg.RegisterBackend(mesh, 30));
    CHECK(reg.RegisterBackend(rig, 20));
    CHECK(reg.RegisterBackend(sprite, 10));
    CHECK_FALSE(reg.RegisterBackend(sprite, 10));

    const auto resolved = reg.ResolveAsset(hero);
    REQUIRE(resolved.has_value());
    CHECK((*resolved)->BackendId() == "sprite_ok");
    CHECK(reg.ResolvedBackend(hero) == sprite.get());
    CHECK(mesh->LoadAttempts() == 1u);
    CHECK(rig->LoadAttempts() == 1u);
    CHECK(sprite->LoadAttempts() == 1u);
    CHECK(warnings.size() == 2u);

    const auto clip = reg.SampleClip(hero, "idle"_id, 1.5f);
    REQUIRE(clip.has_value());
    CHECK(clip->normalized_phase == doctest::Approx(0.5f));
    CHECK(clip->resolved_frame == 2u);
    CHECK(clip->frame_count == 4u);

    const auto socket = reg.SampleSocket(hero, "hand"_id, -0.25f);
    REQUIRE(socket.has_value());
    CHECK(socket->position.x == doctest::Approx(2.75f));
    CHECK(socket->position.y == doctest::Approx(3.0f));
    CHECK(socket->position.z == doctest::Approx(4.0f));
    CHECK(reg.SampleSocket(hero, "missing"_id, 0.0f) == std::unexpected(VisualError::SocketNotFound));
}

TEST_CASE("visual_registry respects preferred order and handles total failure") {
    VisualRegistry reg;
    auto sprite = std::make_shared<FakeVisualBackend>(VisualKind::Sprite, "sprite", true, 4u);
    auto mesh = std::make_shared<FakeVisualBackend>(VisualKind::Mesh3D, "mesh", true, 60u);
    CHECK(reg.RegisterBackend(sprite, 100));
    CHECK(reg.RegisterBackend(mesh, 10));

    const VisualKind order[] = {VisualKind::Mesh3D, VisualKind::Sprite};
    const auto resolved = reg.ResolveAsset("prop.lamp"_id, order);
    REQUIRE(resolved.has_value());
    CHECK((*resolved)->BackendId() == "mesh");

    CHECK(reg.UnregisterBackend("mesh"));
    CHECK(reg.ResolvedBackend("prop.lamp"_id) == nullptr);
    CHECK(reg.SampleClip("prop.lamp"_id, "glow"_id, 0.0f) == std::unexpected(VisualError::AssetNotFound));

    VisualRegistry failing;
    auto bad = std::make_shared<FakeVisualBackend>(VisualKind::Particles, "bad", false);
    CHECK(failing.RegisterBackend(bad, 1));
    CHECK(failing.ResolveAsset("fx.burst"_id) == std::unexpected(VisualError::AssetLoadFailed));
}
