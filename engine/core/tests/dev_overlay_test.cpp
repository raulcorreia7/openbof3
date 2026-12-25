#include <engine/core/vfs/dev_overlay.hpp>

#include <doctest/doctest.h>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace io;

std::vector<std::byte> ToBytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (core::usize i = 0u; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

std::shared_ptr<const Mount> MakeMem(std::vector<NamedBytes> files) {
    auto mounted = MakeMemoryMount(std::move(files));
    if (!mounted) throw std::logic_error("test mount rejected");
    return *mounted;
}

std::string ReadTextFile(const Vfs& table, std::string_view path) {
    auto src = table.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<core::usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span(out)));
    return read && *read == out.size() ? out : "<short>";
}

} // namespace

TEST_CASE("dev_overlay normalizes paths and rejects invalid inputs") {
    const auto ok = DevPathFor("Textures\\UI//Panel.PNG;1");
    REQUIRE(ok.has_value());
    CHECK(*ok == "dev/textures/ui/panel.png");

    CHECK(DevPathFor("") == std::unexpected(PathError::Empty));
    CHECK(DevPathFor("/etc/passwd") == std::unexpected(PathError::Absolute));
    CHECK(DevPathFor("../secret.bin") == std::unexpected(PathError::Traversal));
    CHECK(DevPathFor("a/../b.bin") == std::unexpected(PathError::Traversal));
}

TEST_CASE("dev_overlay strips dev/ prefix and exposes only dev subtree") {
    const auto root = MakeMem({
        {"dev/textures/a.png", ToBytes("override")},
        {"dev/config/ui.toml", ToBytes("ui_dev")},
        {"textures/a.png", ToBytes("ignored_outside_dev")},
        {"other.txt", ToBytes("ignored")},
    });

    const auto wrapped = MakeDevOverlayMount(root);
    REQUIRE(wrapped != nullptr);

    const auto listed = wrapped->ListFiles();
    REQUIRE(listed.has_value());
    const std::vector<std::string> expected{"config/ui.toml", "textures/a.png"};
    CHECK(*listed == expected);

    CHECK(wrapped->Stat("other.txt") == std::unexpected(VfsError::NotFound));
    const auto info = wrapped->Stat("textures/a.png");
    REQUIRE(info.has_value());
    CHECK_FALSE(info->directory);
    CHECK(info->size == 8u);

    CHECK(MakeDevOverlayMount(nullptr) == nullptr);
}

TEST_CASE("dev_overlay live-overrides base mounts, tracks overrides, replaces, and detaches cleanly") {
    Vfs table;
    table.Add(MakeMem({
                  {"textures/a.png", ToBytes("base_a")},
                  {"textures/b.png", ToBytes("base_b")},
              }),
              0);
    table.Add(MakeMem({
                  {"textures/a.png", ToBytes("mod_a")},
              }),
              500);

    CHECK(ReadTextFile(table, "textures/a.png") == "mod_a");

    DevOverlay overlay;
    CHECK_FALSE(overlay.Active());
    CHECK_FALSE(overlay.IsOverridden(table, "textures/a.png"));

    const auto first_root = MakeMem({
        {"dev/textures/a.png", ToBytes("dev_v1")},
    });
    REQUIRE(overlay.AttachFromRoot(table, first_root));
    CHECK(overlay.Active());
    CHECK(overlay.MountId() != 0u);
    CHECK(overlay.IsOverridden(table, "textures/a.png"));
    CHECK_FALSE(overlay.IsOverridden(table, "textures/b.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "dev_v1");
    CHECK(ReadTextFile(table, "textures/b.png") == "base_b");

    // Remount replaces the previous overlay cleanly.
    const auto second_root = MakeMem({
        {"dev/textures/a.png", ToBytes("dev_v2")},
        {"dev/textures/b.png", ToBytes("dev_b")},
    });
    const auto old_id = overlay.MountId();
    REQUIRE(overlay.AttachFromRoot(table, second_root));
    CHECK(overlay.MountId() != old_id);
    CHECK(overlay.IsOverridden(table, "textures/b.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "dev_v2");
    CHECK(ReadTextFile(table, "textures/b.png") == "dev_b");

    // Detach restores lower layers cleanly.
    CHECK(overlay.Detach(table));
    CHECK_FALSE(overlay.Active());
    CHECK_FALSE(overlay.IsOverridden(table, "textures/a.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "mod_a");
    CHECK(ReadTextFile(table, "textures/b.png") == "base_b");
    CHECK_FALSE(overlay.Detach(table));
}
