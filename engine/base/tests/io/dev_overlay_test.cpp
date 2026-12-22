#include <engine/base/io/dev_overlay.hpp>

#include <doctest/doctest.h>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace io;

std::vector<std::byte> to_bytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (core::usize i = 0u; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

std::shared_ptr<const mount> make_mem(std::vector<named_bytes> files) {
    auto mounted = make_memory_mount(std::move(files));
    if (!mounted) throw std::logic_error("test mount rejected");
    return *mounted;
}

std::string read_text_file(const vfs& table, std::string_view path) {
    auto src = table.open(path);
    if (!src) return "<error>";
    std::string out(static_cast<core::usize>((*src)->size()), '\0');
    const auto read = (*src)->read_at(0u, std::as_writable_bytes(std::span(out)));
    return read && *read == out.size() ? out : "<short>";
}

} // namespace

TEST_CASE("dev_overlay normalizes paths and rejects invalid inputs") {
    const auto ok = dev_path_for("Textures\\UI//Panel.PNG;1");
    REQUIRE(ok.has_value());
    CHECK(*ok == "dev/textures/ui/panel.png");

    CHECK(dev_path_for("") == std::unexpected(path_error::empty));
    CHECK(dev_path_for("/etc/passwd") == std::unexpected(path_error::absolute));
    CHECK(dev_path_for("../secret.bin") == std::unexpected(path_error::traversal));
    CHECK(dev_path_for("a/../b.bin") == std::unexpected(path_error::traversal));
}

TEST_CASE("dev_overlay strips dev/ prefix and exposes only dev subtree") {
    const auto root = make_mem({
        {"dev/textures/a.png", to_bytes("override")},
        {"dev/config/ui.toml", to_bytes("ui_dev")},
        {"textures/a.png", to_bytes("ignored_outside_dev")},
        {"other.txt", to_bytes("ignored")},
    });

    const auto wrapped = make_dev_overlay_mount(root);
    REQUIRE(wrapped != nullptr);

    const auto listed = wrapped->list_files();
    REQUIRE(listed.has_value());
    const std::vector<std::string> expected{"config/ui.toml", "textures/a.png"};
    CHECK(*listed == expected);

    CHECK(wrapped->stat("other.txt") == std::unexpected(vfs_error::not_found));
    const auto info = wrapped->stat("textures/a.png");
    REQUIRE(info.has_value());
    CHECK_FALSE(info->directory);
    CHECK(info->size == 8u);

    CHECK(make_dev_overlay_mount(nullptr) == nullptr);
}

TEST_CASE("dev_overlay live-overrides base mounts, tracks overrides, replaces, and detaches cleanly") {
    vfs table;
    table.add(make_mem({
                  {"textures/a.png", to_bytes("base_a")},
                  {"textures/b.png", to_bytes("base_b")},
              }),
              0);
    table.add(make_mem({
                  {"textures/a.png", to_bytes("mod_a")},
              }),
              500);

    CHECK(read_text_file(table, "textures/a.png") == "mod_a");

    DevOverlay overlay;
    CHECK_FALSE(overlay.active());
    CHECK_FALSE(overlay.is_overridden(table, "textures/a.png"));

    const auto first_root = make_mem({
        {"dev/textures/a.png", to_bytes("dev_v1")},
    });
    REQUIRE(overlay.attach_from_root(table, first_root));
    CHECK(overlay.active());
    CHECK(overlay.mount_id() != 0u);
    CHECK(overlay.is_overridden(table, "textures/a.png"));
    CHECK_FALSE(overlay.is_overridden(table, "textures/b.png"));
    CHECK(read_text_file(table, "textures/a.png") == "dev_v1");
    CHECK(read_text_file(table, "textures/b.png") == "base_b");

    // Remount replaces the previous overlay cleanly.
    const auto second_root = make_mem({
        {"dev/textures/a.png", to_bytes("dev_v2")},
        {"dev/textures/b.png", to_bytes("dev_b")},
    });
    const auto old_id = overlay.mount_id();
    REQUIRE(overlay.attach_from_root(table, second_root));
    CHECK(overlay.mount_id() != old_id);
    CHECK(overlay.is_overridden(table, "textures/b.png"));
    CHECK(read_text_file(table, "textures/a.png") == "dev_v2");
    CHECK(read_text_file(table, "textures/b.png") == "dev_b");

    // Detach restores lower layers cleanly.
    CHECK(overlay.detach(table));
    CHECK_FALSE(overlay.active());
    CHECK_FALSE(overlay.is_overridden(table, "textures/a.png"));
    CHECK(read_text_file(table, "textures/a.png") == "mod_a");
    CHECK(read_text_file(table, "textures/b.png") == "base_b");
    CHECK_FALSE(overlay.detach(table));
}
