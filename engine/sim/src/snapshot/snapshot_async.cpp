#include <engine/sim/snapshot.hpp>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

namespace engine::sim {

struct AsyncSnapshotSaver::Impl {
    engine::core::JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    u64 in_flight = 0u;
    AsyncSaveStats stats{};

    explicit Impl(engine::core::JobSystem& js) : jobs(js) {}
};

AsyncSnapshotSaver::AsyncSnapshotSaver(engine::core::JobSystem& jobs) : impl_(std::make_unique<Impl>(jobs)) {}

AsyncSnapshotSaver::~AsyncSnapshotSaver() {
    wait_all();
}

void AsyncSnapshotSaver::submit(WorldSnapshotBinary raw_snapshot, CompletionCallback on_done, bool async_enabled,
                                i32 zstd_level) {
    auto run_work = [impl = impl_.get(), raw = std::move(raw_snapshot), cb = std::move(on_done), zstd_level]() mutable {
        const auto t0 = std::chrono::steady_clock::now();
        const usize raw_sz = raw.bytes.size();
        WorldSnapshotBinary compressed =
            compress_snapshot_bytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, zstd_level);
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
        std::scoped_lock lock(impl_->mtx);
        ++impl_->in_flight;
    }

    auto task_ptr = std::make_shared<decltype(run_work)>(std::move(run_work));
    Impl* impl = impl_.get();
    impl->jobs.submit_async([impl, task_ptr = std::move(task_ptr)](u32) {
        (*task_ptr)();
        std::scoped_lock lock(impl->mtx);
        --impl->in_flight;
        impl->cv.notify_all();
    });
}

void AsyncSnapshotSaver::wait_all() {
    if (!impl_) return;
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this] { return impl_->in_flight == 0u; });
}

u64 AsyncSnapshotSaver::pending_count() const {
    std::scoped_lock lock(impl_->mtx);
    return impl_->in_flight;
}

AsyncSaveStats AsyncSnapshotSaver::stats() const {
    std::scoped_lock lock(impl_->mtx);
    return impl_->stats;
}

} // namespace engine::sim
