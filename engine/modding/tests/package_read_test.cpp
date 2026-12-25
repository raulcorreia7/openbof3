#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <openbof/modding/package.hpp>

#include <algorithm>
#include <cstddef>
#include <doctest/doctest.h>
#include <expected>
#include <memory>
#include <utility>
#include <vector>

namespace {

using namespace openbof;
using namespace openbof::modding;

constexpr StrView kManifest =
    "[pack]\nid = \"probe.pack\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";

std::shared_ptr<const io::Mount> MakeMount(std::initializer_list<std::pair<StrView, StrView>> files) {
    std::vector<io::NamedBytes> entries;
    for (const auto& [path, text] : files) {
        std::vector<std::byte> bytes(text.size());
        std::ranges::transform(text, bytes.begin(), [](char c) { return static_cast<std::byte>(c); });
        entries.push_back({Str(path), std::move(bytes)});
    }
    auto made = io::MakeMemoryMount(std::move(entries));
    REQUIRE(made);
    return *made;
}

class ProbeMount final : public io::Mount {
public:
    explicit ProbeMount(std::shared_ptr<const io::Mount> inner) : m_inner(std::move(inner)) {}

    auto Stat(StrView path) const -> std::expected<io::EntryInfo, io::VfsError> override {
        return path == corrupt_stat ? std::unexpected(io::VfsError::Corrupt) : m_inner->Stat(path);
    }
    auto Open(StrView path) const -> std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> override {
        opened.emplace_back(path);
        return path == corrupt_open ? std::unexpected(io::VfsError::Corrupt) : m_inner->Open(path);
    }
    auto List(StrView directory) const -> std::expected<std::vector<io::DirEntry>, io::VfsError> override {
        if (!missing_directory.empty() && directory == missing_directory)
            return std::unexpected(io::VfsError::NotFound);
        return m_inner->List(directory);
    }
    Str missing_directory;
    Str corrupt_stat;
    Str corrupt_open;
    mutable std::vector<Str> opened;

private:
    std::shared_ptr<const io::Mount> m_inner;
};

TEST_CASE("package_read: limits reject oversize entries before open and accept exact sizes") {
    CHECK(PackageReadLimits{}.max_script_bytes == (4u << 20));
    CHECK(PackageReadLimits{}.max_document_bytes == (16u << 20));
    CHECK(PackageReadLimits{}.max_total_bytes == (128u << 20));

    const Str script(8, 's');
    ProbeMount script_probe{MakeMount({{"pack.toml", kManifest}, {"scripts/control.luau", script}})};
    REQUIRE(LoadPackageFromMount(script_probe, {.max_script_bytes = script.size()}));
    script_probe.opened.clear();
    CHECK_FALSE(LoadPackageFromMount(script_probe, {.max_script_bytes = script.size() - 1}));
    CHECK(std::ranges::find(script_probe.opened, "scripts/control.luau") == script_probe.opened.end());

    const Str doc(kManifest.size() + 8, 'd');
    ProbeMount doc_probe{MakeMount({{"pack.toml", kManifest}, {"data/edge.toml", doc}})};
    REQUIRE(LoadPackageFromMount(doc_probe, {.max_document_bytes = doc.size()}));
    doc_probe.opened.clear();
    CHECK_FALSE(LoadPackageFromMount(doc_probe, {.max_document_bytes = doc.size() - 1}));
    CHECK(std::ranges::find(doc_probe.opened, "data/edge.toml") == doc_probe.opened.end());
    doc_probe.opened.clear();
    CHECK_FALSE(LoadPackageFromMount(doc_probe, {.max_document_bytes = kManifest.size() - 1}));
    CHECK(doc_probe.opened.empty());
}

TEST_CASE("package_read: total budget sums manifest, cook manifest, scripts, data and locales") {
    const Str cook = R"json({"format_version":1})json";
    auto source = MakeMount({{"pack.toml", kManifest},
                             {"cook_manifest.json", cook},
                             {"scripts/control.luau", "s"},
                             {"data/a.toml", "d"},
                             {"locales/en.toml", "l"}});
    const usize total = kManifest.size() + cook.size() + 3u;
    PackageReadLimits limits{.max_script_bytes = 64, .max_document_bytes = 128, .max_total_bytes = total};
    auto exact = LoadPackageFromMount(*source, limits);
    REQUIRE(exact);
    CHECK(exact->cook_manifest_json.has_value());
    CHECK(exact->control_luau.size() == 1u);
    CHECK(exact->data_toml_files.size() + exact->locale_toml_files.size() == 2u);
    limits.max_total_bytes = total - 1;
    CHECK_FALSE(LoadPackageFromMount(*source, limits));
}

TEST_CASE("package_read: conflicting per-file and total budgets reject before reads and candidate mount") {
    const Str script(8, 's');
    auto probe = std::make_shared<ProbeMount>(MakeMount({{"pack.toml", kManifest}, {"scripts/control.luau", script}}));
    const usize total = kManifest.size() + script.size();
    const PackageReadLimits exact{.max_script_bytes = 1024, .max_document_bytes = 1024, .max_total_bytes = total};

    auto exact_pkg = LoadPackageFromMount(*probe, exact);
    REQUIRE(exact_pkg);
    auto exact_mount = MountPackage(probe, exact);
    REQUIRE(exact_mount);
    probe->opened.clear();

    const PackageReadLimits conflict{
        .max_script_bytes = 1024, .max_document_bytes = 1024, .max_total_bytes = total - 1};
    CHECK_FALSE(LoadPackageFromMount(*probe, conflict));
    CHECK(std::ranges::find(probe->opened, "scripts/control.luau") == probe->opened.end());
    probe->opened.clear();
    CHECK_FALSE(MountPackage(probe, conflict));
    CHECK(std::ranges::find(probe->opened, "scripts/control.luau") == probe->opened.end());
}

TEST_CASE("package_read: corrupt optional files fail and a directory is not an optional script") {
    ProbeMount probe{MakeMount({{"pack.toml", kManifest}, {"scripts/data.luau", "ok"}})};
    probe.corrupt_stat = "scripts/data.luau";
    CHECK_FALSE(LoadPackageFromMount(probe));
    probe.corrupt_stat.clear();
    probe.corrupt_open = "scripts/data.luau";
    CHECK_FALSE(LoadPackageFromMount(probe));
    auto dir_script = MakeMount({{"pack.toml", kManifest}, {"scripts/control.luau/nested.luau", "x"}});
    auto result = LoadPackageFromMount(*dir_script);
    REQUIRE_FALSE(result);
    CHECK(result.error().mod_id == "probe.pack");
}

TEST_CASE("package_read: missing subdirectories fail a partially observed package") {
    ProbeMount source(MakeMount({{"pack.toml", kManifest}, {"data/nested/test.toml", "a"}}));
    source.missing_directory = "data/nested";
    auto failed = LoadPackageFromMount(source);
    REQUIRE_FALSE(failed);
    CHECK(failed.error().mod_id == "probe.pack");
    CHECK(failed.error().message.contains("data"));
    CHECK_FALSE(LoadPackageFromMount(*MakeMount({{"pack.toml", ""}, {"mod.toml", kManifest}})));
    CHECK_FALSE(MountPackage({}));
}

TEST_CASE("package_read: nested data and locale files are read in sorted order") {
    auto pkg = LoadPackageFromMount(*MakeMount({{"pack.toml", kManifest},
                                                {"data/zeta.toml", "z"},
                                                {"data/nested/alpha.toml", "a"},
                                                {"locales/fr/zeta.toml", "fz"},
                                                {"locales/en/alpha.toml", "ea"}}));
    REQUIRE(pkg);
    REQUIRE(pkg->data_toml_files.size() == 2u);
    CHECK(pkg->data_toml_files[0].first == "data/nested/alpha.toml");
    CHECK(pkg->data_toml_files[1].first == "data/zeta.toml");
    REQUIRE(pkg->locale_toml_files.size() == 2u);
    CHECK(pkg->locale_toml_files[0].second == "ea");
    CHECK(pkg->locale_toml_files[1].second == "fz");
}

TEST_CASE("package_read: manifest fallback, optional scripts, and aliases with exact precedence") {
    auto fallback = LoadPackageFromMount(*MakeMount({{"mod.toml", kManifest}}));
    REQUIRE(fallback);
    CHECK(fallback->manifest.id == "probe.pack");
    CHECK(fallback->control_luau.empty());
    const Str cook = R"json({"format_version":1,"aliases":{"scripts/control.luau":"a/c",)json"
                     R"json("scripts/data.luau":"a/u"}})json";
    auto mounted = MountPackage(MakeMount({{"pack.toml", kManifest},
                                           {"cook_manifest.json", cook},
                                           {"a/c", "alias-control"},
                                           {"a/u", "alias-updates"},
                                           {"scripts/control.luau", "exact-control"}}));
    REQUIRE(mounted);
    CHECK(mounted->package.control_luau == "exact-control");
    CHECK(mounted->package.data_luau == "alias-updates");
    REQUIRE(mounted->assets);
    auto asset = io::ReadText(*mounted->assets, "scripts/data.luau", 1024);
    REQUIRE(asset);
    CHECK(*asset == "alias-updates");
}

} // namespace
