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
        CHECK(center.Push(req) != 0u);
    }
    CHECK(center.ActiveCount() == 6u);

    const StrID group = "save.status"_id;
    const u64 first = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .group_key = group,
        .title = "Saving",
        .body = "Slot 1",
        .ttl_sec = 2.0f,
        .priority = 2u,
    });
    CHECK(center.Update(1.5f) == 0u);

    const u64 updated = center.Push(NotificationRequest{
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
    CHECK(entry->Title() == "Saved");
    CHECK(center.ActiveCount() == 7u);
}

TEST_CASE("notification_center: bounded ring priority preemption and lower-priority drop") {
    NotificationCenter center;
    for (usize i = 0u; i < kMaxNotifications; ++i) {
        NotificationRequest req{};
        req.priority = 2u;
        req.title = "Base";
        req.ttl_sec = 10.0f;
        CHECK(center.Push(req) != 0u);
    }
    CHECK(center.ActiveCount() == kMaxNotifications);

    const u64 dropped = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .title = "Too Low",
        .priority = 1u,
    });
    CHECK(dropped == 0u);
    CHECK(center.DroppedCount() == 1u);

    const u64 preempted = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Error,
        .title = "Critical",
        .priority = 9u,
    });
    CHECK(preempted != 0u);
    CHECK(center.ActiveCount() == kMaxNotifications);
    CHECK(center.ActiveEntries()[0].id == preempted);
    CHECK(center.ActiveEntries()[0].severity == NotificationSeverity::Error);
}

TEST_CASE("notification_center: ttl expiry, sticky entries, and gamepad dismiss") {
    NotificationCenter center;
    const u64 sticky = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Warning,
        .title = "Sticky",
        .ttl_sec = 0.0f,
        .priority = 10u,
        .dismissible = false,
    });
    const u64 top_dismissible = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Achievement,
        .title = "Badge",
        .ttl_sec = 5.0f,
        .priority = 5u,
        .dismissible = true,
    });
    const u64 expiring = center.Push(NotificationRequest{
        .severity = NotificationSeverity::Fallback,
        .title = "Short",
        .ttl_sec = 0.5f,
        .priority = 1u,
    });

    CHECK(center.DismissTopGamepad());
    CHECK(center.find(top_dismissible) == nullptr);
    CHECK(center.find(sticky) != nullptr);

    CHECK(center.Update(0.6f) == 1u);
    CHECK(center.find(expiring) == nullptr);
    CHECK(center.find(sticky) != nullptr);
    CHECK(!center.DismissTopGamepad());
    CHECK(center.Dismiss(sticky));
    CHECK(center.empty());
}

TEST_CASE("notification_center: utf8 safe truncation and zero steady-state allocations") {
    FixedUTF8<8u> buf;
    buf.Assign("abc\xC3\xA9\xC3\xA9z");
    CHECK(buf.View() == "abc\xC3\xA9\xC3\xA9");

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
        (void)center.Push(req);
        (void)center.Update(1.0f / 60.0f);
        if (frame % 5u == 0u) {
            (void)center.DismissTopGamepad();
        }
    }
    const u64 allocs = counter.Finish();
    CHECK_MESSAGE(allocs == 0u, "NotificationCenter performed heap allocations in steady state");
}

} // namespace
