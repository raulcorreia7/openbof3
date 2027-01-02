#include <engine/core/hash.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/dynlib.hpp>
#include <engine/platform/process.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <shaderc/shaderc.hpp>
#include <spirv/unified1/spirv.hpp11>
#include <vector>

#ifndef _WIN32
  #include <unistd.h>
#endif

namespace rhi {

namespace {

namespace fs = std::filesystem;

constexpr u32 kShaderCacheFormatVersion = 5u;
constexpr usize kU64HexDigits = 16u;
constexpr u64 kNibbleMask = 0xFu;
constexpr u32 kBitsPerHexDigit = 4u;
constexpr usize kSpirvHeaderWordCount = 5u;
constexpr usize kIrBlobHeaderU32Count = 4;
constexpr u32 kSpvVersionShiftBits = 32u;
std::atomic<u64> g_tmp_counter{1u};

constexpr void FnvMixU64(u64& h, u64 v) noexcept {
    h = core::Fnv1a64MixU64(h, v);
}

[[nodiscard]] Str HashToHex(u64 h) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::array<char, kU64HexDigits> buf{};
    for (usize i = 0; i < kU64HexDigits; ++i) {
        buf[(kU64HexDigits - 1u) - i] = kHex[h & kNibbleMask];
        h >>= kBitsPerHexDigit;
    }
    return {buf.data(), buf.size()};
}

[[nodiscard]] bool EndsWithNoCase(StrView text, StrView suffix) noexcept {
    if (text.size() < suffix.size()) return false;
    const usize start = text.size() - suffix.size();
    for (usize i = 0; i < suffix.size(); ++i) {
        char a = text[start + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

[[nodiscard]] ShaderLanguage ResolveShaderLanguage(const ShaderCompileRequest& req) noexcept {
    if (req.language != ShaderLanguage::Auto) return req.language;
    if (EndsWithNoCase(req.source_path, ".slang")) return ShaderLanguage::Slang;
    return ShaderLanguage::Glsl;
}

[[nodiscard]] shaderc_shader_kind ToShadercKind(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex:
        return shaderc_vertex_shader;
    case ShaderStage::Fragment:
        return shaderc_fragment_shader;
    case ShaderStage::Compute:
        return shaderc_compute_shader;
    }
    return shaderc_vertex_shader;
}

[[nodiscard]] cstr ToSlangStageName(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex:
        return "vertex";
    case ShaderStage::Fragment:
        return "fragment";
    case ShaderStage::Compute:
        return "compute";
    }
    return "fragment";
}

[[nodiscard]] bool IsExecutableFile(const fs::path& p) noexcept {
    std::error_code ec;
    if (p.empty() || !fs::exists(p, ec) || ec || !fs::is_regular_file(p, ec) || ec) return false;
#ifdef _WIN32
    return true;
#else
    return ::access(p.c_str(), X_OK) == 0;
#endif
}

[[nodiscard]] Str FindToolExecutable(StrView tool_name, StrView env_override = {}) {
    if (!env_override.empty()) {
        const Str env_key{env_override};
        if (const char* env_val = std::getenv(env_key.c_str()); env_val != nullptr && *env_val != '\0') {
            const fs::path p = core::PathFromUtf8(env_val);
            if (IsExecutableFile(p)) return core::PathToUtf8(p);
        }
    }

    std::vector<fs::path> search_dirs;
#ifdef _WIN32
    constexpr char kPathSep = ';';
    const Str exe_name = EndsWithNoCase(tool_name, ".exe") ? Str{tool_name} : (Str{tool_name} + ".exe");
    if (const char* up = std::getenv("USERPROFILE"); up != nullptr && *up != '\0') {
        search_dirs.push_back(core::PathFromUtf8(up) / ".local" / "bin");
    }
#else
    constexpr char kPathSep = ':';
    const Str exe_name{tool_name};
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        const fs::path h = core::PathFromUtf8(home);
        search_dirs.push_back(h / ".local" / "bin");
        search_dirs.push_back(h / ".local" / "share" / "mise" / "shims");
    }
#endif

    if (const char* path_env = std::getenv("PATH"); path_env != nullptr) {
        StrView remaining{path_env};
        while (!remaining.empty()) {
            const usize sep = remaining.find(kPathSep);
            const StrView part = sep == StrView::npos ? remaining : remaining.substr(0u, sep);
            if (!part.empty()) {
                search_dirs.push_back(core::PathFromUtf8(part));
            }
            if (sep == StrView::npos) break;
            remaining.remove_prefix(sep + 1u);
        }
    }

    for (const fs::path& dir : search_dirs) {
        const fs::path candidate = dir / core::PathFromUtf8(exe_name);
        if (IsExecutableFile(candidate)) return core::PathToUtf8(candidate);
    }
    return {};
}

[[nodiscard]] Opt<std::vector<byte>> ReadShaderFile(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > std::numeric_limits<std::streamsize>::max()) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::vector<byte> bytes(static_cast<usize>(size));
    if (size && !input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        return std::nullopt;
    }
    return bytes;
}

[[nodiscard]] Expected<std::vector<byte>, Str> ReadAndValidateSpirvFile(const fs::path& path) {
    auto blob = ReadShaderFile(path);
    if (!blob) return std::unexpected(Str("failed reading SPIR-V file: ") + core::PathToUtf8(path));
    if (blob->size() < kSpirvHeaderWordCount * sizeof(u32) || blob->size() % sizeof(u32)) {
        return std::unexpected(Str("truncated or misaligned SPIR-V file: ") + core::PathToUtf8(path));
    }
    u32 magic = 0u;
    std::memcpy(&magic, blob->data(), sizeof(u32));
    if (magic != spv::MagicNumber) {
        return std::unexpected(Str("SPIR-V file missing magic 0x07230203: ") + core::PathToUtf8(path));
    }
    return std::move(*blob);
}

[[nodiscard]] Expected<std::vector<byte>, Str> CompileGlslToSpirv(shaderc::Compiler& compiler,
                                                                  const ShaderCompileRequest& req) {
    if (!compiler.IsValid()) {
        return std::unexpected(Str("shaderc::Compiler failed to initialize"));
    }

    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);

    const Str input_name = req.source_path.empty() ? Str("inline.glsl") : req.source_path;
    const Str entry = req.entry_point.empty() ? Str("main") : req.entry_point;

    const shaderc::SpvCompilationResult result =
        compiler.CompileGlslToSpv(req.source_code.data(), req.source_code.size(), ToShadercKind(req.stage),
                                  input_name.c_str(), entry.c_str(), options);

    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        return std::unexpected(Str("shaderc SPIR-V compile failed: ") + result.GetErrorMessage());
    }

    const auto* begin = result.cbegin();
    const auto* end = result.cend();
    const auto word_count = static_cast<usize>(end - begin);
    if (word_count < kSpirvHeaderWordCount) {
        return std::unexpected(Str("shaderc produced truncated SPIR-V module"));
    }
    if (begin[0] != spv::MagicNumber) {
        return std::unexpected(Str("shaderc output missing SPIR-V magic 0x07230203"));
    }

    std::vector<byte> blob(word_count * sizeof(u32));
    std::memcpy(blob.data(), begin, blob.size());
    return blob;
}

// Slang emits a Make depfile. The first two words are the output and the temporary
// source file. The request already hashes the actual source bytes.
[[nodiscard]] Str NextPrerequisite(StrView& text) {
    Str word;
    while (!text.empty()) {
        const auto ch = text.front();
        text.remove_prefix(1u);
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
            if (!word.empty()) break;
            continue;
        }
        if (ch == '\\' && !text.empty() && StrView{" \\#:"}.contains(text.front())) {
            word += text.front();
            text.remove_prefix(1u);
        } else {
            word += ch;
        }
    }
    return word;
}

[[nodiscard]] Opt<u64> HashPrerequisites(u64 hash, const std::vector<byte>& manifest) {
    if (manifest.empty()) return std::nullopt;
    StrView text{reinterpret_cast<const char*>(manifest.data()), manifest.size()};
    if (!NextPrerequisite(text).ends_with(':') || NextPrerequisite(text).empty()) return std::nullopt;
    while (!text.empty()) {
        const auto name = NextPrerequisite(text);
        if (name.empty()) break;
        const auto contents = ReadShaderFile(core::PathFromUtf8(name));
        if (!contents) return std::nullopt;
        FnvMixU64(hash, core::HashStr64(name));
        if (!contents->empty()) {
            const StrView body{reinterpret_cast<const char*>(contents->data()), contents->size()};
            FnvMixU64(hash, core::HashStr64(body));
        }
    }
    return hash;
}

[[nodiscard]] Expected<std::vector<byte>, Str> TryLoadSpvFallback(const ShaderCompileRequest& req, StrView spirv_val) {
    std::vector<fs::path> candidates;
    if (!req.spv_fallback_path.empty()) {
        candidates.push_back(core::PathFromUtf8(req.spv_fallback_path));
    }
    if (!req.source_path.empty() && EndsWithNoCase(req.source_path, ".slang")) {
        auto spv = core::PathFromUtf8(req.source_path);
        candidates.push_back(spv.replace_extension(".spv"));
    }
    std::error_code ec;
    for (const fs::path& cand : candidates) {
        if (!fs::exists(cand, ec) || ec || !fs::is_regular_file(cand, ec) || ec) continue;
        if (!spirv_val.empty()) {
            const auto vres = platform::RunTool({Str{spirv_val}, "--target-env", "vulkan1.1", core::PathToUtf8(cand)});
            if (!vres) {
                return std::unexpected(Str("cached .spv fallback failed spirv-val: ") + vres.error());
            }
        }
        return ReadAndValidateSpirvFile(cand);
    }
    return std::unexpected(Str("slangc executable not found and no cached .spv fallback available for ") +
                           (req.source_path.empty() ? Str("inline.slang") : req.source_path));
}

struct SlangInputs {
    std::vector<byte> manifest;
    bool from_fallback = false;
};

[[nodiscard]] Expected<std::vector<byte>, Str> CompileSlangToSpirv(const ShaderCompileRequest& req, StrView slangc,
                                                                   StrView spirv_opt, StrView spirv_val,
                                                                   SlangInputs& inputs) {
    if (slangc.empty()) {
        inputs.from_fallback = true;
        return TryLoadSpvFallback(req, spirv_val);
    }

    auto temp = platform::os::CreatePrivateTempDir("shader_");
    if (!temp) return std::unexpected(std::move(temp.error()));
    const auto cleanup = core::raii::MakeScopeExit([&] { platform::os::RemovePrivateTempDir(*temp); });
    const auto scratch = core::PathFromUtf8(*temp);
    const auto tmp_src = scratch / "source.slang";
    const auto tmp_spv = scratch / "shader.spv";
    const auto depfile = scratch / "shader.d";

    {
        std::ofstream ofs(tmp_src, std::ios::binary | std::ios::trunc);
        if (!ofs) return std::unexpected(Str("failed to write temporary slang source: ") + core::PathToUtf8(tmp_src));
        ofs.write(req.source_code.data(), static_cast<std::streamsize>(req.source_code.size()));
        if (!ofs) return std::unexpected(Str("failed writing slang source payload"));
    }

    const Str entry = req.entry_point.empty() ? Str("main") : req.entry_point;
    std::vector<Str> slang_cmd{
        Str{slangc},
        "-std",
        "2026",
        "-profile",
        "spirv_1_3",
        "-target",
        "spirv",
        "-emit-spirv-directly",
        "-fvk-use-entrypoint-name",
        "-depfile",
        core::PathToUtf8(depfile),
        "-entry",
        entry,
        "-stage",
        ToSlangStageName(req.stage),
    };
    if (!req.include_dir.empty()) {
        slang_cmd.emplace_back("-I");
        slang_cmd.push_back(req.include_dir);
    }
    if (!req.source_path.empty()) {
        const fs::path src_dir = core::PathFromUtf8(req.source_path).parent_path();
        if (!src_dir.empty() && core::PathToUtf8(src_dir) != req.include_dir) {
            slang_cmd.emplace_back("-I");
            slang_cmd.push_back(core::PathToUtf8(src_dir));
        }
    }
    slang_cmd.push_back(core::PathToUtf8(tmp_src));
    slang_cmd.emplace_back("-o");
    slang_cmd.push_back(core::PathToUtf8(tmp_spv));

    auto compile_res = platform::RunTool(slang_cmd);
    if (!compile_res) {
        const Str temp_path = core::PathToUtf8(tmp_src);
        const auto pos = compile_res.error().find(temp_path);
        if (pos != Str::npos) compile_res.error().replace(pos, temp_path.size(), req.source_path);
        return std::unexpected(Str("slangc compile failed: ") + compile_res.error());
    }
    auto dependencies = ReadShaderFile(depfile);
    if (!dependencies) return std::unexpected(Str{"Slang did not report shader dependencies"});
    inputs.manifest = std::move(*dependencies);

    if (!spirv_opt.empty()) {
        const auto opt_res = platform::RunTool({
            Str{spirv_opt},
            "-O",
            "--strip-debug",
            "--strip-nonsemantic",
            "--target-env=vulkan1.1",
            core::PathToUtf8(tmp_spv),
            "-o",
            core::PathToUtf8(tmp_spv),
        });
        if (!opt_res) {
            return std::unexpected(Str("spirv-opt failed: ") + opt_res.error());
        }
    }

    if (!spirv_val.empty()) {
        const auto val_res =
            platform::RunTool({Str{spirv_val}, "--target-env", "vulkan1.1", core::PathToUtf8(tmp_spv)});
        if (!val_res) {
            return std::unexpected(Str("spirv-val failed: ") + val_res.error());
        }
    }

    return ReadAndValidateSpirvFile(tmp_spv);
}

[[nodiscard]] std::vector<byte> BuildDeterministicIrBlob(const ShaderCompileRequest& req, u64 hash) {
    // Deterministic shader bundle envelope (magic + target + content_hash + entry_point + source payload).
    static constexpr u32 kMagic = 0x534C4952u; // "SLIR"
    const u32 target_u32 = static_cast<u32>(req.target);
    const u32 entry_len = static_cast<u32>(req.entry_point.size());
    const u32 src_len = static_cast<u32>(req.source_code.size());

    std::vector<byte> blob(sizeof(u32) * kIrBlobHeaderU32Count + sizeof(u64) + entry_len + src_len);
    usize pos = 0;
    auto write_pod = [&](const auto& v) {
        std::memcpy(blob.data() + pos, &v, sizeof(v));
        pos += sizeof(v);
    };

    write_pod(kMagic);
    write_pod(target_u32);
    write_pod(hash);
    write_pod(entry_len);
    write_pod(src_len);
    if (entry_len > 0) {
        std::memcpy(blob.data() + pos, req.entry_point.data(), entry_len);
        pos += entry_len;
    }
    if (src_len > 0) {
        std::memcpy(blob.data() + pos, req.source_code.data(), src_len);
    }
    return blob;
}

// Each entry has one immutable compiled artifact and, for Slang, a source-keyed dependency description.
struct ShaderArtifact {
    ShaderArtifact(StrView dir, u64 key, const char* extension) {
        if (!dir.empty()) path = core::PathFromUtf8(dir) / (HashToHex(key) + extension);
    }

    [[nodiscard]] Opt<std::vector<byte>> Read() const {
        if (path.empty()) return std::nullopt;
        auto bytes = ReadShaderFile(path);
        if (!bytes || bytes->empty()) return std::nullopt;
        return bytes;
    }

    void Publish(core::ByteSpan bytes) const {
        if (path.empty()) return;
        auto temp = path;
        temp += ".tmp." + std::to_string(g_tmp_counter.fetch_add(1u, std::memory_order_relaxed));
        std::ofstream out(temp, std::ios::binary | std::ios::noreplace);
        if (!out) return;
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        std::error_code ec;
        if (out) fs::rename(temp, path, ec);
        if (!out || ec) fs::remove(temp, ec);
    }

    fs::path path;
};

[[nodiscard]] Opt<Str> ValidateCompileRequest(const ShaderCompileRequest& req, ShaderLanguage lang) {
    if (req.target == ShaderTarget::Dxil) return Str("Dxil compilation requires a DXC backend (not enabled)");
    // Slang may compile from its source path or fall back to a prebuilt SPIR-V; every other language needs source.
    const bool has_input =
        !req.source_code.empty() || (lang == ShaderLanguage::Slang && !req.spv_fallback_path.empty());
    if (!has_input) return Str("shader source_code is empty");
    return std::nullopt;
}

using Words = std::span<const u32>;
using spv::Op;
using spv::StorageClass;

struct ShaderSlot {
    StorageClass storage{};
    u32 set{};
    u32 index{};
    u64 type{};

    bool operator==(const ShaderSlot&) const = default;
};

// Compare the actual compiled interfaces. GLSL and Slang can number the same types and bindings differently.
struct SpirvLayout {
    // All word offsets include the op and word count at index zero.
    static constexpr usize kOperand3 = 3;
    static constexpr usize kOperand4 = 4;
    static constexpr usize kUnaryStructWords = 3;
    static constexpr usize kScalarConstantWords = 4;
    static constexpr usize kMemberOffsetWords = 5;
    struct Decoration {
        u32 set{};
        Opt<u32> index;
        u64 layout{};
    };

    ankerl::unordered_dense::map<u32, Decoration> decorations;
    ankerl::unordered_dense::map<u32, u64> types;
    std::vector<ShaderSlot> slots;

    void Decorate(Words words) {
        auto& dst = decorations[words[1]];
        switch (static_cast<spv::Decoration>(words[2])) {
        case spv::Decoration::Binding:
        case spv::Decoration::Location:
            dst.index = words[kOperand3];
            break;
        case spv::Decoration::DescriptorSet:
            dst.set = words[kOperand3];
            break;
        case spv::Decoration::ArrayStride:
            FnvMixU64(dst.layout, words[kOperand3]);
            break;
        default:
            break;
        }
    }

    // SPIR-V types and array lengths precede their uses. Fold type references, never module-local IDs.
    void DefineType(Op op, Words words) {
        const auto id = words[1];
        u64 hash = decorations[id].layout;
        // A single field at byte zero, including Slang's array wrapper, has the layout of its payload.
        if (op == Op::OpTypeStruct && words.size() == kUnaryStructWords && hash == 0) {
            types[id] = types[words[2]];
            return;
        }
        FnvMixU64(hash, words[0]);
        for (usize i = 2; i < words.size(); ++i) {
            // The Vulkan descriptor layout ignores the Depth operand. Slang emits unknown, GLSL emits zero.
            constexpr usize kImageDepthOperand = 4;
            if (op == Op::OpTypeImage && i == kImageDepthOperand) continue;
            const bool type_ref = op == Op::OpTypeStruct || op == Op::OpTypeArray ||
                                  (op == Op::OpTypePointer && i == kOperand3) ||
                                  (i == 2 && op >= Op::OpTypeVector && op <= Op::OpTypeRuntimeArray);
            FnvMixU64(hash, type_ref ? types[words[i]] : words[i]);
        }
        types[id] = hash;
    }

    bool Variable(Words words) {
        const auto storage = static_cast<StorageClass>(words[kOperand3]);
        if (storage == StorageClass::PushConstant) return false;
        const auto it = decorations.find(words[2]);
        if (it == decorations.end() || !it->second.index) return true;
        const auto& slot = it->second;
        slots.push_back({storage, slot.set, *slot.index, types[words[1]]});
        return true;
    }

    void DecorateMember(Words words) {
        const auto kind = static_cast<spv::Decoration>(words[kOperand3]);
        if (kind == spv::Decoration::Offset && words.size() == kMemberOffsetWords && words[2] == 0 &&
            words[kOperand4] == 0)
            return;
        auto& layout = decorations[words[1]].layout;
        for (const u32 word : words.subspan(2)) FnvMixU64(layout, word);
    }

    bool Instruction(Op op, Words words) {
        if (op == Op::OpDecorate && words.size() > kOperand3) {
            Decorate(words);
        } else if (op == Op::OpMemberDecorate && words.size() > kOperand3) {
            DecorateMember(words);
        } else if (op >= Op::OpTypeBool && op <= Op::OpTypePointer && words.size() >= 2) {
            DefineType(op, words);
        } else if (op == Op::OpConstant && words.size() == kScalarConstantWords) {
            types[words[2]] = words[kOperand3];
        } else if (op == Op::OpVariable) {
            return words.size() > kOperand3 && Variable(words);
        }
        return true;
    }

    bool Read(const CompiledShader& shader) {
        const auto bytes = shader.ir_blob.size();
        if (bytes < kSpirvHeaderWordCount * sizeof(u32) || bytes % sizeof(u32)) return false;
        std::vector<u32> buffer(bytes / sizeof(u32));
        std::memcpy(buffer.data(), shader.ir_blob.data(), bytes);
        if (buffer.front() != spv::MagicNumber) return false;
        auto words = Words{buffer}.subspan(kSpirvHeaderWordCount);
        while (!words.empty()) {
            const auto op = static_cast<Op>(words.front() & spv::OpCodeMask);
            if (op == Op::OpFunction) return true;
            const usize count = words.front() >> spv::WordCountShift;
            if (count == 0 || count > words.size() || !Instruction(op, words.first(count))) return false;
            words = words.subspan(count);
        }
        return false;
    }
};

} // namespace

Expected<void, Str> ValidateShaderOverride(const CompiledShader& original, const CompiledShader& candidate) {
    SpirvLayout before;
    SpirvLayout after;
    if (!before.Read(original) || !after.Read(candidate)) return std::unexpected(Str{"Unsupported SPIR-V interface"});
    for (const auto& slot : after.slots) {
        if (std::ranges::find(before.slots, slot) != before.slots.end()) continue;
        if (slot.storage == StorageClass::Input || slot.storage == StorageClass::Output)
            return std::unexpected(std::format("Incompatible shader location {}", slot.index));
        return std::unexpected(std::format("Incompatible descriptor set {} binding {}", slot.set, slot.index));
    }
    for (const auto& slot : before.slots) {
        if (slot.storage == StorageClass::Output && std::ranges::find(after.slots, slot) == after.slots.end())
            return std::unexpected(std::format("Missing shader output location {}", slot.index));
    }
    return {};
}

namespace {
struct ShaderTools {
    Opt<Str> slangc_override;
    Str discovered_slangc;
    Str discovered_spirv_opt;
    Str discovered_spirv_val;
    bool tools_probed = false;

    void EnsureToolsProbed() {
        if (tools_probed) return;
        tools_probed = true;
        discovered_slangc = FindToolExecutable("slangc", "SLANGC_EXECUTABLE");
        discovered_spirv_opt = FindToolExecutable("spirv-opt", "SPIRV_OPT_EXECUTABLE");
        discovered_spirv_val = FindToolExecutable("spirv-val", "SPIRV_VAL_EXECUTABLE");
    }

    [[nodiscard]] StrView ActiveSlangc() {
        EnsureToolsProbed();
        if (slangc_override.has_value()) return *slangc_override;
        return discovered_slangc;
    }
};
} // namespace

struct ShaderCache::Impl {
    Str cache_dir;
    io::IFileWatcher* watcher = nullptr;
    std::unique_ptr<shaderc::Compiler> compiler;
    ShaderTools tools;
    ankerl::unordered_dense::map<u64, CompiledShader> memory_cache;
    ankerl::unordered_dense::map<Str, std::vector<u64>> hashes_by_path;
    ankerl::unordered_dense::map<u64, std::vector<byte>> dependency_files;
    u64 compile_count = 0;
    u64 cache_hit_count = 0;

    [[nodiscard]] Opt<u64> ResolveInputHash(u64 base) {
        if (const auto it = dependency_files.find(base); it != dependency_files.end())
            return HashPrerequisites(base, it->second);
        auto manifest = ShaderArtifact(cache_dir, base, ".d").Read();
        if (!manifest) return std::nullopt;
        return HashPrerequisites(base, *manifest);
    }

    [[nodiscard]] CompiledShader Remember(const ShaderCompileRequest& req, CompiledShader shader) {
        memory_cache.emplace(shader.content_hash, shader);
        if (!req.source_path.empty()) hashes_by_path[req.source_path].push_back(shader.content_hash);
        return shader;
    }

    [[nodiscard]] Opt<CompiledShader> LoadCached(const ShaderCompileRequest& req, u64 hash) {
        if (const auto it = memory_cache.find(hash); it != memory_cache.end()) {
            ++cache_hit_count;
            CompiledShader out = it->second;
            out.from_cache = true;
            return out;
        }
        // Disk cache hit: zero compile hitch across cold process restarts.
        auto disk_blob = ShaderArtifact(cache_dir, hash, ".pso").Read();
        if (!disk_blob) return std::nullopt;
        ++cache_hit_count;
        return Remember(req, CompiledShader{req.shader_id, hash, req.target, std::move(*disk_blob), true});
    }

    [[nodiscard]] Expected<CompiledShader, Str> BuildSlang(const ShaderCompileRequest& req, u64 base) {
        SlangInputs inputs;
        const auto slangc = tools.ActiveSlangc();
        auto compiled =
            CompileSlangToSpirv(req, slangc, tools.discovered_spirv_opt, tools.discovered_spirv_val, inputs);
        if (!compiled) return std::unexpected(std::move(compiled.error()));
        if (inputs.from_fallback) {
            ++cache_hit_count;
            return CompiledShader{req.shader_id, base, req.target, std::move(*compiled), true};
        }
        const auto hash = HashPrerequisites(base, inputs.manifest);
        if (!hash) return std::unexpected(Str{"Slang dependency unavailable during compilation"});
        ShaderArtifact(cache_dir, base, ".d").Publish(inputs.manifest);
        dependency_files.insert_or_assign(base, std::move(inputs.manifest));
        return CompiledShader{req.shader_id, *hash, req.target, std::move(*compiled), false};
    }

    [[nodiscard]] Expected<CompiledShader, Str> BuildShader(const ShaderCompileRequest& req, u64 base, bool slang) {
        if (slang) return BuildSlang(req, base);
        if (req.target == ShaderTarget::NullIR)
            return CompiledShader{req.shader_id, base, req.target, BuildDeterministicIrBlob(req, base), false};
        if (!compiler) compiler = std::make_unique<shaderc::Compiler>();
        auto compiled = CompileGlslToSpirv(*compiler, req);
        if (!compiled) return std::unexpected(std::move(compiled.error()));
        return CompiledShader{req.shader_id, base, req.target, std::move(*compiled), false};
    }
};

ShaderCache::ShaderCache(Str cache_dir) : m_impl(core::MakeHeapBox<Impl>()) {
    m_impl->cache_dir = std::move(cache_dir);
    if (!m_impl->cache_dir.empty()) {
        const fs::path dir = core::PathFromUtf8(m_impl->cache_dir);
        if (!dir.empty()) {
            std::error_code ec;
            fs::create_directories(dir, ec);
        }
    }
}

ShaderCache::~ShaderCache() = default;
ShaderCache::ShaderCache(ShaderCache&&) noexcept = default;
ShaderCache& ShaderCache::operator=(ShaderCache&&) noexcept = default;

void ShaderCache::SetSlangCompilerPath(Opt<Str> path) {
    if (m_impl) m_impl->tools.slangc_override = std::move(path);
}

bool ShaderCache::HasSlangCompiler() const {
    if (!m_impl) return false;
    return !m_impl->tools.ActiveSlangc().empty();
}

StrView ShaderCache::CacheDir() const noexcept {
    return m_impl ? StrView{m_impl->cache_dir} : StrView{};
}

u64 ShaderCache::CompileCount() const noexcept {
    return m_impl ? m_impl->compile_count : 0u;
}

u64 ShaderCache::CacheHitCount() const noexcept {
    return m_impl ? m_impl->cache_hit_count : 0u;
}

u64 ShaderCache::ComputeContentHash(const ShaderCompileRequest& req) noexcept {
    unsigned int spv_version = 0;
    unsigned int spv_revision = 0;
    shaderc_get_spv_version(&spv_version, &spv_revision);

    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixU64(h, kShaderCacheFormatVersion);
    FnvMixU64(h, req.shader_id.hash);
    FnvMixU64(h, core::HashStr64(req.entry_point));
    FnvMixU64(h, core::HashStr64(req.source_code));
    FnvMixU64(h, static_cast<u64>(req.target));
    FnvMixU64(h, static_cast<u64>(req.stage));
    FnvMixU64(h, static_cast<u64>(ResolveShaderLanguage(req)));
    FnvMixU64(h, static_cast<u64>(shaderc_target_env_vulkan));
    FnvMixU64(h, static_cast<u64>(shaderc_env_version_vulkan_1_1));
    FnvMixU64(h, static_cast<u64>(shaderc_optimization_level_performance));
    FnvMixU64(h, (static_cast<u64>(spv_version) << kSpvVersionShiftBits) | static_cast<u64>(spv_revision));
    return h;
}

Expected<CompiledShader, Str> ShaderCache::CompileOrLoad(const ShaderCompileRequest& req) {
    const ShaderLanguage lang = ResolveShaderLanguage(req);
    if (auto rejected = ValidateCompileRequest(req, lang)) return std::unexpected(std::move(*rejected));

    u64 base = ComputeContentHash(req);
    const bool imports = lang == ShaderLanguage::Slang && req.target == ShaderTarget::SpirV;
    if (imports) {
        FnvMixU64(base, core::HashStr64(req.source_path));
        FnvMixU64(base, core::HashStr64(req.include_dir));
    }
    const auto hash = imports ? m_impl->ResolveInputHash(base) : Opt<u64>{base};
    if (hash) {
        if (auto cached = m_impl->LoadCached(req, *hash)) return std::move(*cached);
    }
    auto result = m_impl->BuildShader(req, base, imports);
    if (!result || result->from_cache) return result;
    ++m_impl->compile_count;
    ShaderArtifact(m_impl->cache_dir, result->content_hash, ".pso").Publish(result->ir_blob);
    return m_impl->Remember(req, std::move(*result));
}

void ShaderCache::AttachWatcher(io::IFileWatcher* watcher) noexcept {
    m_impl->watcher = watcher;
}

u32 ShaderCache::PollHotReloads() {
    if (m_impl->watcher == nullptr) return 0;
    const auto events = m_impl->watcher->PollChanges();
    u32 invalidated = 0;
    for (const auto& ev : events) {
        InvalidatePath(ev.path);
        ++invalidated;
    }
    return invalidated;
}

void ShaderCache::InvalidatePath(StrView source_path) {
    const auto it = m_impl->hashes_by_path.find(Str(source_path));
    if (it == m_impl->hashes_by_path.end()) return;
    for (const u64 h : it->second) {
        m_impl->memory_cache.erase(h);
        if (!m_impl->cache_dir.empty()) {
            std::error_code ec;
            fs::remove(fs::path(m_impl->cache_dir) / (HashToHex(h) + ".pso"), ec);
        }
    }
    m_impl->hashes_by_path.erase(it);
}

void ShaderCache::ClearMemoryCache() {
    m_impl->memory_cache.clear();
}

} // namespace rhi
