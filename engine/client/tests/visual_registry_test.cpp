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
        : kind_(kind), id_(id), succeed_(succeed), frames_(frames), socket_pos_(socket_pos) {}

    VisualKind kind() const noexcept override { return kind_; }
    StrView backend_id() const noexcept override { return id_; }

    Expected<void, VisualError> load_asset(StrID) override {
        ++load_attempts_;
        if (!succeed_) return std::unexpected(VisualError::AssetLoadFailed);
        return {};
    }

    Expected<VisualClipSample, VisualError> sample_clip(StrID, StrID clip_id, f32 normalized_phase) const override {
        VisualClipSample sample;
        sample.clip_id = clip_id;
        sample.normalized_phase = normalized_phase;
        sample.resolved_frame = sample_frame_index(normalized_phase, frames_);
        sample.frame_count = frames_;
        return sample;
    }

    Expected<SocketTransform, VisualError> socket_transform(StrID, StrID socket_id,
                                                            f32 normalized_phase) const override {
        if (socket_id != "hand"_id) return std::unexpected(VisualError::SocketNotFound);
        SocketTransform out;
        out.position = socket_pos_ + Vec3{normalized_phase, 0.0f, 0.0f};
        out.matrix[3] = core::Vec4{out.position, 1.0f};
        return out;
    }

    u32 load_attempts() const noexcept { return load_attempts_; }

private:
    VisualKind kind_;
    Str id_;
    bool succeed_;
    u32 frames_;
    Vec3 socket_pos_;
    u32 load_attempts_ = 0u;
};

} // namespace

TEST_CASE("visual_registry normalizes phase into [0, 1)") {
    CHECK(normalize_phase(0.0f) == doctest::Approx(0.0f));
    CHECK(normalize_phase(0.25f) == doctest::Approx(0.25f));
    CHECK(normalize_phase(1.0f) == doctest::Approx(0.0f));
    CHECK(normalize_phase(1.25f) == doctest::Approx(0.25f));
    CHECK(normalize_phase(-0.25f) == doctest::Approx(0.75f));
    CHECK(normalize_phase(-1.0f) == doctest::Approx(0.0f));
    CHECK(normalize_phase(-1e-9f) == doctest::Approx(0.0f));
    CHECK(normalize_phase(std::numeric_limits<f32>::quiet_NaN()) == doctest::Approx(0.0f));
    CHECK(normalize_phase(std::numeric_limits<f32>::infinity()) == doctest::Approx(0.0f));
    CHECK(normalize_phase(-std::numeric_limits<f32>::infinity()) == doctest::Approx(0.0f));
}

TEST_CASE("visual_registry maps normalized phase identically across 4/16/60-frame clips") {
    CHECK(sample_frame_index(0.5f, 0u) == 0u);

    constexpr f32 kQuarter = 0.25f;
    CHECK(sample_frame_index(kQuarter, 4u) == 1u);
    CHECK(sample_frame_index(kQuarter, 16u) == 4u);
    CHECK(sample_frame_index(kQuarter, 60u) == 15u);

    constexpr f32 kHalf = 0.5f;
    CHECK(sample_frame_index(kHalf, 4u) == 2u);
    CHECK(sample_frame_index(kHalf, 16u) == 8u);
    CHECK(sample_frame_index(kHalf, 60u) == 30u);

    CHECK(sample_frame_index(-0.25f, 4u) == 3u);
    CHECK(sample_frame_index(-0.25f, 16u) == 12u);
    CHECK(sample_frame_index(-0.25f, 60u) == 45u);

    CHECK(sample_frame_index(1.0f, 60u) == 0u);
}

TEST_CASE("visual_registry falls back across backends with warning callbacks") {
    VisualRegistry reg;
    const StrID hero = "actor.hero"_id;
    CHECK(reg.resolve_asset(hero) == std::unexpected(VisualError::NoBackends));

    std::vector<Str> warnings;
    reg.set_warning_callback([&warnings](StrView msg) { warnings.emplace_back(msg); });

    auto mesh = std::make_shared<FakeVisualBackend>(VisualKind::Mesh3D, "mesh3d_fail", false, 60u);
    auto rig = std::make_shared<FakeVisualBackend>(VisualKind::Rig2D, "rig2d_fail", false, 16u);
    auto sprite =
        std::make_shared<FakeVisualBackend>(VisualKind::Sprite, "sprite_ok", true, 4u, Vec3{2.0f, 3.0f, 4.0f});

    CHECK(reg.register_backend(mesh, 30));
    CHECK(reg.register_backend(rig, 20));
    CHECK(reg.register_backend(sprite, 10));
    CHECK_FALSE(reg.register_backend(sprite, 10));

    const auto resolved = reg.resolve_asset(hero);
    REQUIRE(resolved.has_value());
    CHECK((*resolved)->backend_id() == "sprite_ok");
    CHECK(reg.resolved_backend(hero) == sprite.get());
    CHECK(mesh->load_attempts() == 1u);
    CHECK(rig->load_attempts() == 1u);
    CHECK(sprite->load_attempts() == 1u);
    CHECK(warnings.size() == 2u);

    const auto clip = reg.sample_clip(hero, "idle"_id, 1.5f);
    REQUIRE(clip.has_value());
    CHECK(clip->normalized_phase == doctest::Approx(0.5f));
    CHECK(clip->resolved_frame == 2u);
    CHECK(clip->frame_count == 4u);

    const auto socket = reg.socket_transform(hero, "hand"_id, -0.25f);
    REQUIRE(socket.has_value());
    CHECK(socket->position.x == doctest::Approx(2.75f));
    CHECK(socket->position.y == doctest::Approx(3.0f));
    CHECK(socket->position.z == doctest::Approx(4.0f));
    CHECK(reg.socket_transform(hero, "missing"_id, 0.0f) == std::unexpected(VisualError::SocketNotFound));
}

TEST_CASE("visual_registry respects preferred order and handles total failure") {
    VisualRegistry reg;
    auto sprite = std::make_shared<FakeVisualBackend>(VisualKind::Sprite, "sprite", true, 4u);
    auto mesh = std::make_shared<FakeVisualBackend>(VisualKind::Mesh3D, "mesh", true, 60u);
    CHECK(reg.register_backend(sprite, 100));
    CHECK(reg.register_backend(mesh, 10));

    const VisualKind order[] = {VisualKind::Mesh3D, VisualKind::Sprite};
    const auto resolved = reg.resolve_asset("prop.lamp"_id, order);
    REQUIRE(resolved.has_value());
    CHECK((*resolved)->backend_id() == "mesh");

    CHECK(reg.unregister_backend("mesh"));
    CHECK(reg.resolved_backend("prop.lamp"_id) == nullptr);
    CHECK(reg.sample_clip("prop.lamp"_id, "glow"_id, 0.0f) == std::unexpected(VisualError::AssetNotFound));

    VisualRegistry failing;
    auto bad = std::make_shared<FakeVisualBackend>(VisualKind::Particles, "bad", false);
    CHECK(failing.register_backend(bad, 1));
    CHECK(failing.resolve_asset("fx.burst"_id) == std::unexpected(VisualError::AssetLoadFailed));
}
