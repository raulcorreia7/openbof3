#include <engine/base/io/vfs/mount.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/client/shader_library.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using namespace client;
using namespace core;

namespace fs = std::filesystem;

[[nodiscard]] std::vector<byte> ToBytes(StrView text) {
    return std::vector<byte>{reinterpret_cast<const byte*>(text.data()),
                             reinterpret_cast<const byte*>(text.data() + text.size())};
}

struct ScopedTempDir {
    fs::path path;

    explicit ScopedTempDir(StrView name) : path(fs::temp_directory_path() / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    void Write(StrView rel, StrView content) const {
        const fs::path target = path / rel;
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        std::ofstream out(target, std::ios::binary);
        REQUIRE(out.good());
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
};

} // namespace

TEST_CASE("shader_library embeds all built-in shader modules") {
    CHECK(EmbeddedShaderCount() >= 14u);
    CHECK(FindEmbeddedShader("common/scene_header.glsl").has_value());
    CHECK(FindEmbeddedShader("scene/scene.vert").has_value());
    CHECK(FindEmbeddedShader("post/present_crt.frag").has_value());
    CHECK(FindEmbeddedShader("ui/ui_overlay.frag").has_value());
    CHECK_FALSE(FindEmbeddedShader("missing/nope.frag").has_value());
}

TEST_CASE("shader_library honors dev > vfs > embedded override precedence") {
    const StrView key = "scene/scene.frag";
    const StrView embedded = FindEmbeddedShader(key).value_or(StrView{});
    REQUIRE(!embedded.empty());

    const auto mount = io::MakeMemoryMount({io::NamedBytes{"shaders/scene/scene.frag", ToBytes("// vfs override\n")}});
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    ShaderResolveResult resolved{};
    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, nullptr, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.path == "shaders/scene/scene.frag");
    CHECK(resolved.source == "// vfs override\n");

    const ScopedTempDir tmp("openbof_shader_override_test");
    tmp.Write(key, "// dev override\n");
    const Str dev_dir = core::PathToUtf8(tmp.path);

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, dev_dir, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.source == "// dev override\n");

    CHECK(ResolveShaderSource(ShaderResolveRequest{"post/present_linear.frag", dev_dir, &vfs, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);
}
