#include <engine/client/notification_center.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace core;
using namespace core::literals;

TEST_CASE("notification_center: severities, group deduplication, and repeat count") {
    NotificationCenter center;
    const NotificationSeverity severities[] = {
        NotificationSeverity::Info,  NotificationSeverity::Success,     NotificationSeverity::Warning,
        NotificationSeverity::Error, NotificationSeverity::Achievement, NotificationSeverity::Fallback,
    };
    for (const NotificationSeverity severity : severities) {
        NotificationRequest req{};
        req.severity = severity;
        req.title = "Event";
        req.body = "Body";
        req.ttl_sec = 5.0f;
        CHECK(center.push(req) != 0u);
    }
    CHECK(center.active_count() == 6u);

    const StrID group = "save.status"_id;
    const u64 first = center.push(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .group_key = group,
        .title = "Saving",
        .body = "Slot 1",
        .ttl_sec = 2.0f,
        .priority = 2u,
    });
    CHECK(center.update(1.5f) == 0u);

    const u64 updated = center.push(NotificationRequest{
        .severity = NotificationSeverity::Success,
        .group_key = group,
        .title = "Saved",
        .body = "Slot 1 complete",
        .ttl_sec = 4.0f,
        .priority = 3u,
    });
    CHECK(updated == first);
    const NotificationEntry* entry = center.find(first);
    REQUIRE(entry != nullptr);
    CHECK(entry->severity == NotificationSeverity::Success);
    CHECK(entry->repeat_count == 2u);
    CHECK(entry->remaining_sec == doctest::Approx(4.0f));
    CHECK(entry->title() == "Saved");
    CHECK(center.active_count() == 7u);
}

TEST_CASE("notification_center: bounded ring priority preemption and lower-priority drop") {
    NotificationCenter center;
    for (usize i = 0u; i < kMaxNotifications; ++i) {
        NotificationRequest req{};
        req.priority = 2u;
        req.title = "Base";
        req.ttl_sec = 10.0f;
        CHECK(center.push(req) != 0u);
    }
    CHECK(center.active_count() == kMaxNotifications);

    const u64 dropped = center.push(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .title = "Too Low",
        .priority = 1u,
    });
    CHECK(dropped == 0u);
    CHECK(center.dropped_count() == 1u);

    const u64 preempted = center.push(NotificationRequest{
        .severity = NotificationSeverity::Error,
        .title = "Critical",
        .priority = 9u,
    });
    CHECK(preempted != 0u);
    CHECK(center.active_count() == kMaxNotifications);
    CHECK(center.active_entries()[0].id == preempted);
    CHECK(center.active_entries()[0].severity == NotificationSeverity::Error);
}

TEST_CASE("notification_center: ttl expiry, sticky entries, and gamepad dismiss") {
    NotificationCenter center;
    const u64 sticky = center.push(NotificationRequest{
        .severity = NotificationSeverity::Warning,
        .title = "Sticky",
        .ttl_sec = 0.0f,
        .priority = 10u,
        .dismissible = false,
    });
    const u64 top_dismissible = center.push(NotificationRequest{
        .severity = NotificationSeverity::Achievement,
        .title = "Badge",
        .ttl_sec = 5.0f,
        .priority = 5u,
        .dismissible = true,
    });
    const u64 expiring = center.push(NotificationRequest{
        .severity = NotificationSeverity::Fallback,
        .title = "Short",
        .ttl_sec = 0.5f,
        .priority = 1u,
    });

    CHECK(center.dismiss_top_gamepad());
    CHECK(center.find(top_dismissible) == nullptr);
    CHECK(center.find(sticky) != nullptr);

    CHECK(center.update(0.6f) == 1u);
    CHECK(center.find(expiring) == nullptr);
    CHECK(center.find(sticky) != nullptr);
    CHECK(!center.dismiss_top_gamepad());
    CHECK(center.dismiss(sticky));
    CHECK(center.empty());
}

TEST_CASE("notification_center: utf8 safe truncation and zero steady-state allocations") {
    FixedUTF8<8u> buf;
    buf.assign("abc\xC3\xA9\xC3\xA9z");
    CHECK(buf.view() == "abc\xC3\xA9\xC3\xA9");

    NotificationCenter center;
    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 120u; ++frame) {
        NotificationRequest req{};
        req.severity = NotificationSeverity::Info;
        req.group_key = (frame % 2u == 0u) ? "hud.toast"_id : StrID{};
        req.title = "Status";
        req.body = "Steady update";
        req.ttl_sec = 0.1f;
        req.priority = static_cast<u8>(frame % 4u);
        (void)center.push(req);
        (void)center.update(1.0f / 60.0f);
        if (frame % 5u == 0u) {
            (void)center.dismiss_top_gamepad();
        }
    }
    const u64 allocs = counter.finish();
    CHECK_MESSAGE(allocs == 0u, "NotificationCenter performed heap allocations in steady state");
}

} // namespace
