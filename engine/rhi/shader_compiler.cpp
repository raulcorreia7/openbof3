#include <engine/core/hash.hpp>
#include <engine/core/utf8.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <shaderc/shaderc.hpp>
#include <vector>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <sys/wait.h>
  #include <unistd.h>
#endif

namespace rhi {

namespace {

namespace fs = std::filesystem;

constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u32 kShaderCacheFormatVersion = 4u;
constexpr usize kU64HexDigits = 16u;
constexpr u64 kNibbleMask = 0xFu;
constexpr u32 kBitsPerHexDigit = 4u;
constexpr usize kSpirvHeaderWordCount = 5u;
constexpr usize kIrBlobHeaderU32Count = 4;
constexpr u32 kSpvVersionShiftBits = 32u;
constexpr usize kMaxProcessErrorBytes = 16384u;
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
#if defined(_WIN32)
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
#if defined(_WIN32)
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

struct ProcessResult {
    int exit_code = -1;
    Str output;
};

#if defined(_WIN32)
[[nodiscard]] Str QuoteWinArg(StrView arg) {
    Str out = "\"";
    for (const char ch : arg) {
        if (ch == '"')
            out += "\\\"";
        else
            out += ch;
    }
    out += '"';
    return out;
}

[[nodiscard]] ProcessResult RunProcess(const std::vector<Str>& argv) {
    ProcessResult res{};
    if (argv.empty()) return res;
    Str cmdline;
    for (usize i = 0u; i < argv.size(); ++i) {
        if (i > 0u) cmdline += ' ';
        cmdline += QuoteWinArg(argv[i]);
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr;
    HANDLE wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        res.output = "CreatePipe failed";
        return res;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::vector<char> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back('\0');
    const BOOL ok = CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                   nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        res.output = "CreateProcessA failed";
        return res;
    }
    std::array<char, 512> buf{};
    DWORD nread = 0;
    while (ReadFile(rd, buf.data(), static_cast<DWORD>(buf.size()), &nread, nullptr) && nread > 0) {
        if (res.output.size() < kMaxProcessErrorBytes) {
            const usize take = std::min<usize>(nread, kMaxProcessErrorBytes - res.output.size());
            res.output.append(buf.data(), take);
        }
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    res.exit_code = static_cast<int>(code);
    return res;
}
#else
[[nodiscard]] ProcessResult RunProcess(const std::vector<Str>& argv) {
    ProcessResult res{};
    if (argv.empty()) return res;

    int pipefd[2]{-1, -1};
    if (::pipe(pipefd) != 0) {
        res.output = "pipe() failed";
        return res;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        res.output = "fork() failed";
        return res;
    }
    if (pid == 0) {
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::dup2(pipefd[1], STDERR_FILENO);
        ::close(pipefd[1]);
        std::vector<char*> c_args;
        c_args.reserve(argv.size() + 1u);
        for (const Str& s : argv) c_args.push_back(const_cast<char*>(s.c_str()));
        c_args.push_back(nullptr);
        ::execvp(c_args[0], c_args.data());
        ::_exit(127);
    }

    ::close(pipefd[1]);
    std::array<char, 512> buf{};
    for (;;) {
        const ssize_t n = ::read(pipefd[0], buf.data(), buf.size());
        if (n <= 0) break;
        if (res.output.size() < kMaxProcessErrorBytes) {
            const usize take = std::min<usize>(static_cast<usize>(n), kMaxProcessErrorBytes - res.output.size());
            res.output.append(buf.data(), take);
        }
    }
    ::close(pipefd[0]);

    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        res.exit_code = -1;
        return res;
    }
    res.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return res;
}
#endif

[[nodiscard]] Expected<std::vector<byte>, Str> ReadAndValidateSpirvFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Str("failed to open SPIR-V file: ") + core::PathToUtf8(path));
    const auto sz = ifs.tellg();
    if (sz < static_cast<std::streamoff>(kSpirvHeaderWordCount * sizeof(u32)) ||
        (sz % static_cast<std::streamoff>(sizeof(u32))) != 0) {
        return std::unexpected(Str("truncated or misaligned SPIR-V file: ") + core::PathToUtf8(path));
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<byte> blob(static_cast<usize>(sz));
    if (!ifs.read(reinterpret_cast<char*>(blob.data()), sz)) {
        return std::unexpected(Str("failed reading SPIR-V file: ") + core::PathToUtf8(path));
    }
    u32 magic = 0u;
    std::memcpy(&magic, blob.data(), sizeof(u32));
    if (magic != kSpirvMagic) {
        return std::unexpected(Str("SPIR-V file missing magic 0x07230203: ") + core::PathToUtf8(path));
    }
    return blob;
}

[[nodiscard]] u64 HashIncludeDirSlangFiles(StrView include_dir) noexcept {
    if (include_dir.empty()) return 0u;
    const fs::path dir = core::PathFromUtf8(include_dir);
    std::error_code ec;
    if (!fs::exists(dir, ec) || ec || !fs::is_directory(dir, ec) || ec) return 0u;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec) || ec) continue;
        const Str name = core::PathToUtf8(entry.path().filename());
        if (EndsWithNoCase(name, ".slang")) files.push_back(entry.path());
    }
    std::ranges::sort(files);
    u64 h = core::kFnv1a64OffsetBasis;
    for (const fs::path& p : files) {
        const Str name = core::PathToUtf8(p.filename());
        FnvMixU64(h, core::HashStr64(name));
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) continue;
        const Str body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        FnvMixU64(h, core::HashStr64(body));
    }
    return h;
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
    if (begin[0] != kSpirvMagic) {
        return std::unexpected(Str("shaderc output missing SPIR-V magic 0x07230203"));
    }

    std::vector<byte> blob(word_count * sizeof(u32));
    std::memcpy(blob.data(), begin, blob.size());
    return blob;
}

struct TempFileGuard {
    std::vector<fs::path> paths;
    ~TempFileGuard() {
        std::error_code ec;
        for (const fs::path& p : paths) {
            if (!p.empty()) fs::remove(p, ec);
        }
    }
};

[[nodiscard]] fs::path ResolveScratchDir(StrView cache_dir, StrView include_dir) {
    std::error_code ec;
    if (!cache_dir.empty()) {
        const fs::path d = core::PathFromUtf8(cache_dir);
        fs::create_directories(d, ec);
        if (!ec && fs::is_directory(d, ec)) return d;
    }
    if (!include_dir.empty()) {
        const fs::path d = core::PathFromUtf8(include_dir);
        if (fs::is_directory(d, ec)) return d;
    }
    return fs::temp_directory_path(ec);
}

[[nodiscard]] Expected<std::vector<byte>, Str> TryLoadSpvFallback(const ShaderCompileRequest& req, StrView spirv_val) {
    std::vector<fs::path> candidates;
    if (!req.spv_fallback_path.empty()) {
        candidates.push_back(core::PathFromUtf8(req.spv_fallback_path));
    }
    if (!req.source_path.empty() && EndsWithNoCase(req.source_path, ".slang")) {
        Str spv = req.source_path;
        spv.replace(spv.size() - 6u, 6u, ".spv");
        candidates.push_back(core::PathFromUtf8(spv));
    }
    std::error_code ec;
    for (const fs::path& cand : candidates) {
        if (!fs::exists(cand, ec) || ec || !fs::is_regular_file(cand, ec) || ec) continue;
        if (!spirv_val.empty()) {
            const ProcessResult vres =
                RunProcess({Str{spirv_val}, "--target-env", "vulkan1.1", core::PathToUtf8(cand)});
            if (vres.exit_code != 0) {
                return std::unexpected(Str("cached .spv fallback failed spirv-val: ") + vres.output);
            }
        }
        return ReadAndValidateSpirvFile(cand);
    }
    return std::unexpected(Str("slangc executable not found and no cached .spv fallback available for ") +
                           (req.source_path.empty() ? Str("inline.slang") : req.source_path));
}

[[nodiscard]] Expected<std::vector<byte>, Str> CompileSlangToSpirv(const ShaderCompileRequest& req, StrView cache_dir,
                                                                   StrView slangc, StrView spirv_opt, StrView spirv_val,
                                                                   bool& out_from_fallback) {
    out_from_fallback = false;
    if (slangc.empty()) {
        out_from_fallback = true;
        return TryLoadSpvFallback(req, spirv_val);
    }

    const fs::path scratch = ResolveScratchDir(cache_dir, req.include_dir);
    if (scratch.empty()) {
        return std::unexpected(Str("unable to determine scratch directory for slangc compilation"));
    }

    const u64 seq = g_tmp_counter.fetch_add(1u, std::memory_order_relaxed);
    const Str tag = "slang_hot_" + std::to_string(seq);
    const fs::path tmp_src = scratch / (tag + ".slang");
    const fs::path tmp_spv = scratch / (tag + ".spv");
    TempFileGuard cleanup{{tmp_src, tmp_spv}};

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
        "-entry",
        entry,
        "-stage",
        ToSlangStageName(req.stage),
    };
    if (!req.include_dir.empty()) {
        slang_cmd.push_back("-I");
        slang_cmd.push_back(req.include_dir);
    }
    if (!req.source_path.empty()) {
        const fs::path src_dir = core::PathFromUtf8(req.source_path).parent_path();
        if (!src_dir.empty() && core::PathToUtf8(src_dir) != req.include_dir) {
            slang_cmd.push_back("-I");
            slang_cmd.push_back(core::PathToUtf8(src_dir));
        }
    }
    slang_cmd.push_back(core::PathToUtf8(tmp_src));
    slang_cmd.push_back("-o");
    slang_cmd.push_back(core::PathToUtf8(tmp_spv));

    const ProcessResult compile_res = RunProcess(slang_cmd);
    if (compile_res.exit_code != 0) {
        return std::unexpected(Str("slangc compile failed: ") + compile_res.output);
    }

    if (!spirv_opt.empty()) {
        const ProcessResult opt_res =
            RunProcess({Str{spirv_opt}, "-O", "--strip-debug", "--strip-nonsemantic", "--target-env=vulkan1.1",
                        core::PathToUtf8(tmp_spv), "-o", core::PathToUtf8(tmp_spv)});
        if (opt_res.exit_code != 0) {
            return std::unexpected(Str("spirv-opt failed: ") + opt_res.output);
        }
    }

    if (!spirv_val.empty()) {
        const ProcessResult val_res =
            RunProcess({Str{spirv_val}, "--target-env", "vulkan1.1", core::PathToUtf8(tmp_spv)});
        if (val_res.exit_code != 0) {
            return std::unexpected(Str("spirv-val failed: ") + val_res.output);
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

[[nodiscard]] Opt<std::vector<byte>> ReadDiskCache(StrView cache_dir, u64 hash) {
    if (cache_dir.empty()) return std::nullopt;
    const fs::path dir = core::PathFromUtf8(cache_dir);
    if (dir.empty()) return std::nullopt;
    const fs::path pso_path = dir / (HashToHex(hash) + ".pso");
    std::error_code ec;
    if (!fs::exists(pso_path, ec)) return std::nullopt;

    std::ifstream ifs(pso_path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::nullopt;
    const auto file_size = ifs.tellg();
    if (file_size <= 0) return std::nullopt;

    ifs.seekg(0, std::ios::beg);
    std::vector<byte> blob(static_cast<usize>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(blob.data()), file_size)) return std::nullopt;
    return blob;
}

void WriteDiskCacheAtomic(StrView cache_dir, u64 hash, const std::vector<byte>& blob) {
    if (cache_dir.empty()) return;
    const fs::path dir = core::PathFromUtf8(cache_dir);
    if (dir.empty()) return;
    const Str hex = HashToHex(hash);
    const fs::path pso_path = dir / (hex + ".pso");
    const u64 seq = g_tmp_counter.fetch_add(1u, std::memory_order_relaxed);
    const fs::path tmp_path = dir / (hex + ".pso.tmp." + std::to_string(seq));
    bool wrote = false;
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
            ofs.flush();
            wrote = static_cast<bool>(ofs);
        }
    }
    std::error_code ec;
    if (wrote) {
        fs::rename(tmp_path, pso_path, ec);
        if (ec) {
            fs::remove(tmp_path, ec);
        }
    } else {
        fs::remove(tmp_path, ec);
    }
}

} // namespace

struct ShaderCache::Impl {
    Str cache_dir;
    io::IFileWatcher* watcher = nullptr;
    std::unique_ptr<shaderc::Compiler> compiler;
    Opt<Str> slangc_override;
    Str discovered_slangc;
    Str discovered_spirv_opt;
    Str discovered_spirv_val;
    bool tools_probed = false;
    ankerl::unordered_dense::map<u64, CompiledShader> memory_cache;
    ankerl::unordered_dense::map<Str, std::vector<u64>> hashes_by_path;
    u64 compile_count = 0;
    u64 cache_hit_count = 0;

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
    if (!m_impl) return;
    m_impl->slangc_override = std::move(path);
}

bool ShaderCache::HasSlangCompiler() const {
    if (!m_impl) return false;
    return !m_impl->ActiveSlangc().empty();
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
    if (req.target == ShaderTarget::Dxil) {
        return std::unexpected(Str("Dxil compilation requires a DXC backend (not enabled)"));
    }
    const ShaderLanguage lang = ResolveShaderLanguage(req);
    if (req.source_code.empty() && lang != ShaderLanguage::Slang) {
        return std::unexpected(Str("shader source_code is empty"));
    }
    if (req.source_code.empty() && req.spv_fallback_path.empty()) {
        return std::unexpected(Str("shader source_code is empty"));
    }

    u64 hash = ComputeContentHash(req);
    if (lang == ShaderLanguage::Slang && !req.include_dir.empty()) {
        FnvMixU64(hash, HashIncludeDirSlangFiles(req.include_dir));
    }

    // 1. In-memory cache hit
    if (const auto it = m_impl->memory_cache.find(hash); it != m_impl->memory_cache.end()) {
        ++m_impl->cache_hit_count;
        CompiledShader out = it->second;
        out.from_cache = true;
        return out;
    }

    // 2. Disk cache hit (zero compile hitch across cold process restarts!)
    if (auto disk_blob = ReadDiskCache(m_impl->cache_dir, hash)) {
        ++m_impl->cache_hit_count;
        CompiledShader out{req.shader_id, hash, req.target, std::move(*disk_blob), true};
        m_impl->memory_cache.emplace(hash, out);
        if (!req.source_path.empty()) {
            m_impl->hashes_by_path[req.source_path].push_back(hash);
        }
        return out;
    }

    // 3. Cache miss -> compile requested target and persist atomically to disk cache
    std::vector<byte> blob;
    bool from_fallback = false;
    if (req.target == ShaderTarget::SpirV) {
        if (lang == ShaderLanguage::Slang) {
            const StrView slangc = m_impl->ActiveSlangc();
            auto compiled = CompileSlangToSpirv(req, m_impl->cache_dir, slangc, m_impl->discovered_spirv_opt,
                                                m_impl->discovered_spirv_val, from_fallback);
            if (!compiled.has_value()) {
                return std::unexpected(compiled.error());
            }
            blob = std::move(*compiled);
        } else {
            if (!m_impl->compiler) {
                m_impl->compiler = std::make_unique<shaderc::Compiler>();
            }
            auto compiled = CompileGlslToSpirv(*m_impl->compiler, req);
            if (!compiled.has_value()) {
                return std::unexpected(compiled.error());
            }
            blob = std::move(*compiled);
        }
    } else {
        blob = BuildDeterministicIrBlob(req, hash);
    }
    if (from_fallback) {
        ++m_impl->cache_hit_count;
    } else {
        ++m_impl->compile_count;
    }

    WriteDiskCacheAtomic(m_impl->cache_dir, hash, blob);

    CompiledShader out{req.shader_id, hash, req.target, std::move(blob), from_fallback};
    m_impl->memory_cache.emplace(hash, out);
    if (!req.source_path.empty()) {
        m_impl->hashes_by_path[req.source_path].push_back(hash);
    }
    return out;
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
