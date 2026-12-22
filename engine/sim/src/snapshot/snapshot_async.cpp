#include <engine/sim/snapshot.hpp>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

namespace sim {

struct AsyncSnapshotSaver::Impl {
    core::JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    u64 in_flight = 0u;
    AsyncSaveStats stats{};

    explicit Impl(core::JobSystem& js) : jobs(js) {}
};

AsyncSnapshotSaver::AsyncSnapshotSaver(core::JobSystem& jobs) : m_impl(std::make_unique<Impl>(jobs)) {}

AsyncSnapshotSaver::~AsyncSnapshotSaver() {
    WaitAll();
}

void AsyncSnapshotSaver::Submit(WorldSnapshotBinary raw_snapshot, CompletionCallback on_done, bool async_enabled,
                                i32 zstd_level) {
    auto run_work = [impl = m_impl.get(), raw = std::move(raw_snapshot), cb = std::move(on_done),
                     zstd_level]() mutable {
        const auto t0 = std::chrono::steady_clock::now();
        const usize raw_sz = raw.bytes.size();
        WorldSnapshotBinary compressed =
            CompressSnapshotBytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, zstd_level);
        const usize comp_sz = compressed.bytes.size();
        const auto t1 = std::chrono::steady_clock::now();
        const u64 us = static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

        if (cb) cb(std::move(compressed));

        std::scoped_lock lock(impl->mtx);
        ++impl->stats.completed_saves;
        impl->stats.last_raw_bytes = raw_sz;
        impl->stats.last_compressed_bytes = comp_sz;
        impl->stats.last_compress_us = us;
    };

    if (!async_enabled) {
        run_work();
        return;
    }

    {
        std::scoped_lock lock(m_impl->mtx);
        ++m_impl->in_flight;
    }

    Impl* impl = m_impl.get();
    impl->jobs.SubmitAsync([impl, work = std::move(run_work)](u32) mutable {
        work();
        std::scoped_lock lock(impl->mtx);
        --impl->in_flight;
        impl->cv.notify_all();
    });
}

void AsyncSnapshotSaver::WaitAll() {
    if (!m_impl) return;
    std::unique_lock lock(m_impl->mtx);
    m_impl->cv.wait(lock, [this] { return m_impl->in_flight == 0u; });
}

u64 AsyncSnapshotSaver::PendingCount() const {
    std::scoped_lock lock(m_impl->mtx);
    return m_impl->in_flight;
}

AsyncSaveStats AsyncSnapshotSaver::Stats() const {
    std::scoped_lock lock(m_impl->mtx);
    return m_impl->stats;
}

} // namespace sim
