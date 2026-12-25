#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/field_requests.hpp>

#include <doctest/doctest.h>
#include <initializer_list>

namespace {

using namespace bof3;

bool ReferenceCanAccept(bof3::u32 flags, bof3::u32 walk_flags, bof3::u32 party_size, bof3::u32 second_mode,
                        bof3::u32 third_mode) {
    if (((flags | walk_flags) & 0x7u) != 0u) return false;
    if (party_size <= 1u || (second_mode != 1u && second_mode != 6u) || party_size != 3u || third_mode == 1u ||
        third_mode == 6u)
        return true;
    return false;
}

struct SwitchProbe {
    bof3::i32 calls;
    bool result;
};

bool ProbeSwitch(void* context) noexcept {
    auto* probe = static_cast<SwitchProbe*>(context);
    ++probe->calls;
    return probe->result;
}

TEST_CASE("FieldRequests exposes pinned masks and defaults") {
    FieldRequests rules{};
    REQUIRE(rules.Valid());
    CHECK(FieldRequests::kMenuLock == 0x40u);
    CHECK(FieldRequests::kCameraLock == 0x2000u);
    CHECK(FieldRequests::kWalkBusyAll == 0x7u);
    CHECK(FieldRequests::kWalkAcceptLock == 0x10u);
    CHECK(FieldRequests::kSceneLoadBlocks == 0x69u);

    FieldRequests missing{};
    missing.can_accept = nullptr;
    CHECK_FALSE(missing.Valid());
    missing.can_accept = FieldRequests{}.can_accept;
    missing.leader_switch = nullptr;
    CHECK_FALSE(missing.Valid());
    missing.leader_switch = FieldRequests{}.leader_switch;
    missing.menu_request = nullptr;
    CHECK_FALSE(missing.Valid());
    missing.menu_request = FieldRequests{}.menu_request;
    missing.camera_look = nullptr;
    CHECK_FALSE(missing.Valid());
    missing.camera_look = FieldRequests{}.camera_look;
    missing.scene_camera = nullptr;
    CHECK_FALSE(missing.Valid());
}

TEST_CASE("FieldRequests eligibility matches the pinned accept rule across boundary inputs") {
    FieldRequests rules{};
    bof3::u32 mismatches = 0;
    for (bof3::u32 flags = 0; flags < 256u; ++flags) {
        for (bof3::u32 walk_flags = 0; walk_flags < 256u; ++walk_flags) {
            for (bof3::u32 party_size = 0; party_size < 5u; ++party_size) {
                for (bof3::u32 second_mode : {0u, 1u, 2u, 5u, 6u, 7u, 255u}) {
                    for (bof3::u32 third_mode : {0u, 1u, 2u, 5u, 6u, 7u, 255u}) {
                        const bool expected =
                            ReferenceCanAccept(flags, walk_flags, party_size, second_mode, third_mode);
                        const bool actual = rules.can_accept({flags, walk_flags, party_size, second_mode, third_mode});
                        if (actual != expected) ++mismatches;
                    }
                }
            }
        }
    }
    CHECK(mismatches == 0u);
}

TEST_CASE("FieldRequests leader switch gates preserve order and lazy eligibility") {
    FieldRequests rules{};
    for (bof3::u32 party_size = 0; party_size < 5u; ++party_size) {
        for (bof3::u32 flags : {0u, 0x10u, 0x7u, 0xFFFFu}) {
            for (bof3::u32 walk_flags : {0u, 0x10u, 0x7u, 0xFFFFu}) {
                for (bool pressed : {false, true}) {
                    for (bool eligible : {false, true}) {
                        SwitchProbe probe{0, eligible};
                        const bool expected =
                            party_size >= 2u && ((flags | walk_flags) & 0x10u) == 0u && pressed && eligible;
                        const bool actual =
                            rules.leader_switch({party_size, flags, walk_flags, pressed, &probe, &ProbeSwitch});
                        CHECK(actual == expected);
                        const bof3::i32 gate_passed =
                            party_size >= 2u && ((flags | walk_flags) & 0x10u) == 0u && pressed;
                        CHECK(probe.calls == gate_passed);
                    }
                }
            }
        }
        SwitchProbe unused{0, true};
        CHECK_FALSE(rules.leader_switch({party_size, 0u, 0u, false, &unused, &ProbeSwitch}));
        CHECK(unused.calls == 0);
        CHECK_FALSE(rules.leader_switch({party_size, 0u, 0u, true, nullptr, nullptr}));
    }
}

TEST_CASE("FieldRequests menu, look and scene gates match pinned boundaries") {
    FieldRequests rules{};
    bof3::u32 mismatches = 0;
    for (bof3::u32 flags = 0; flags < 0x3000u; ++flags) {
        for (bool pressed : {false, true}) {
            if (rules.menu_request({pressed, flags}) != (pressed && (flags & 0x40u) == 0u)) ++mismatches;
            if (rules.camera_look({pressed, flags}) != ((flags & 0x2000u) == 0u && pressed)) ++mismatches;
        }
    }
    for (bof3::u32 request_flags = 0; request_flags < 256u; ++request_flags) {
        for (bool start : {false, true}) {
            const bool expected = (request_flags & 0x69u) == 0u && start;
            if (rules.scene_camera({start, 0u, request_flags}) != expected) ++mismatches;
            CHECK_FALSE(rules.scene_camera({start, 0x2000u, request_flags}));
        }
    }
    CHECK(mismatches == 0u);
}

TEST_CASE("FieldRequests rules remain independently replaceable") {
    FieldRequests rules{};
    rules.can_accept = [](FieldRequests::AcceptInput in) noexcept { return in.party_size == 2u; };
    rules.leader_switch = [](FieldRequests::SwitchInput in) noexcept { return in.party_size == 3u; };
    rules.menu_request = [](FieldRequests::MenuInput in) noexcept { return in.flags == 9u; };
    rules.camera_look = [](FieldRequests::LookInput in) noexcept { return in.view_held && !in.flags; };
    rules.scene_camera = [](FieldRequests::SceneInput in) noexcept { return in.request_flags == 4u; };
    CHECK(rules.Valid());
    CHECK(rules.can_accept({0, 0, 2, 0, 0}));
    CHECK_FALSE(rules.can_accept({0, 0, 1, 0, 0}));
    CHECK(rules.leader_switch({3, 0, 0, false, nullptr, nullptr}));
    CHECK_FALSE(rules.leader_switch({2, 0, 0, true, nullptr, nullptr}));
    CHECK(rules.menu_request({false, 9}));
    CHECK_FALSE(rules.menu_request({true, 8}));
    CHECK(rules.camera_look({true, 0}));
    CHECK_FALSE(rules.camera_look({true, 1}));
    CHECK(rules.scene_camera({false, 0, 4}));
    CHECK_FALSE(rules.scene_camera({true, 0, 0}));
}

} // namespace
