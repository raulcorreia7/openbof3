#include <engine/client/shader_library.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/vfs_mount.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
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

void WriteTextFile(const fs::path& target, StrView content) {
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

} // namespace

TEST_CASE("shader_library embeds all built-in shader modules") {
    CHECK(EmbeddedShaderCount() >= 14u);
    CHECK(FindEmbeddedShader("common/scene_header.glsl").has_value());
    CHECK(FindEmbeddedShader("scene/scene.vert").has_value());
    CHECK(FindEmbeddedShader("scene/scene_world.vert").has_value());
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

    const fixtures::TemporaryDirectory tmp;
    WriteTextFile(tmp.Path() / key, "// dev override\n");
    const Str dev_dir = core::PathToUtf8(tmp.Path());

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, dev_dir, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.source == "// dev override\n");

    CHECK(ResolveShaderSource(ShaderResolveRequest{"post/present_linear.frag", dev_dir, &vfs, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);
}
