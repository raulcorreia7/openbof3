#include <engine/core/jobs.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/host/zip_mount.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using foundation::base::fnv1a64_update;
using foundation::io::mount;
using foundation::types::u32;
using foundation::types::u64;
using foundation::types::usize;
using Buffer = std::array<std::byte, 65536>;

struct File {
    std::string path;
    u64 size{};
};

u32 positive(std::string_view input) {
    u32 value{};
    const auto* first = input.data();
    const auto* end = first + input.size();
    const auto parsed = std::from_chars(first, end, value);
    if (!value || parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::invalid_argument("expected a positive integer");
    return value;
}

double elapsed_ms(Clock::time_point begin) {
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

double median(std::vector<double>& times) {
    std::ranges::sort(times);
    return (times[(times.size() - 1) / 2] + times[times.size() / 2]) * 0.5;
}

void collect(const mount& source, const std::string& directory, std::vector<File>& files) {
    const auto entries = source.list(directory);
    if (!entries) throw std::runtime_error("cannot list " + directory);
    for (const auto& entry : *entries) {
        const auto path = directory.empty() ? entry.name : directory + "/" + entry.name;
        if (entry.directory) {
            collect(source, path, files);
            continue;
        }
        const auto stat = source.stat(path);
        if (!stat || stat->directory) throw std::runtime_error("cannot stat " + path);
        files.push_back({path, stat->size});
    }
}

// open checks the entire CRC. Sample the decoded bytes without timing another full hash.
std::optional<u64> read_entry(const mount& source, const File& file, Buffer& buffer) {
    const auto opened = source.open(file.path);
    if (!opened || (*opened)->size() != file.size) return {};
    auto hash = foundation::base::fnv1a64(std::span(file.path));
    for (u64 offset = 0; offset < file.size; offset += buffer.size()) {
        const auto count = static_cast<usize>(std::min<u64>(buffer.size(), file.size - offset));
        auto block = std::span(buffer).first(count);
        if (!foundation::io::read_exact(**opened, offset, block)) return {};
        hash = fnv1a64_update(hash, block.first(std::min<usize>(block.size(), 64)));
    }
    return hash;
}

void measure(const std::filesystem::path& path, u32 runs, u32 readers) {
    auto probe = foundation::host::make_zip_mount(path);
    if (!probe) throw std::runtime_error("cannot mount " + path.string());
    std::vector<File> files;
    collect(**probe, {}, files);
    if (files.empty()) throw std::runtime_error("empty archive");
    std::ranges::sort(files, {}, &File::path);
    const auto count = static_cast<u32>(files.size());
    const auto threads = std::min({count, readers, std::max(1u, std::thread::hardware_concurrency())});
    std::optional<engine::core::JobSystem> jobs;
    if (threads > 1) jobs.emplace(threads - 1);
    std::vector<Buffer> buffers(threads);
    std::vector<std::optional<u64>> digests(count);
    std::vector<double> mounts;
    std::vector<double> reads;
    u64 checksum{};
    for (u64 round = 0; round <= runs; ++round) {
        const auto start = Clock::now();
        auto archive = foundation::host::make_zip_mount(path);
        const auto mount_ms = elapsed_ms(start);
        if (!archive) throw std::runtime_error("mount failed on repeat");
        auto consume = [&](u32 first, u32 last, u32 worker) {
            for (auto i = first; i < last; ++i) digests[i] = read_entry(**archive, files[i], buffers[worker]);
        };
        const auto begin = Clock::now();
        if (jobs)
            jobs->parallel_for(count, 1, consume);
        else
            consume(0, count, 0);
        const auto read_ms = elapsed_ms(begin);
        auto total = foundation::base::fnv1a64_offset_basis;
        for (u32 i = 0; i < count; ++i) {
            if (!digests[i]) throw std::runtime_error("read failed for " + files[i].path);
            total = (total ^ *digests[i]) * foundation::base::fnv1a64_prime;
        }
        if (round == 0) {
            checksum = total;
            continue;
        }
        if (checksum != total) throw std::runtime_error("repeat checksum mismatch");
        mounts.push_back(mount_ms);
        reads.push_back(read_ms);
    }
    const auto bytes = std::ranges::fold_left(files, u64{}, [](auto sum, const auto& file) { return sum + file.size; });
    std::cout << "{\"mount_median_ms\":" << median(mounts) << ",\"read_median_ms\":" << median(reads)
              << ",\"file_count\":" << count << ",\"uncompressed_bytes\":" << bytes << ",\"workers\":" << threads
              << ",\"runs\":" << runs << R"(,"checksum":")" << std::hex << checksum << "\"}\n";
}

} // namespace

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 4) throw std::invalid_argument("usage: archive_bench FILE [RUNS] [READERS]");
    measure(argv[1], argc >= 3 ? positive(argv[2]) : 9u, argc >= 4 ? positive(argv[3]) : 1u);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
