#include <engine/core/vfs/read_queue.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>

namespace {
using namespace io;
using namespace core;

std::vector<std::byte> Text(std::string_view value) {
    const auto bytes = std::as_bytes(std::span(value));
    return {bytes.begin(), bytes.end()};
}

std::string Str(const ReadQueue::Completion& done) {
    if (!done.bytes) return "<error>";
    return {reinterpret_cast<const char*>(done.bytes->data()), done.bytes->size()};
}

std::vector<ReadQueue::ticket> Ids(const std::vector<ReadQueue::Completion>& done) {
    std::vector<ReadQueue::ticket> out;
    out.reserve(done.size());
    for (const auto& d : done) out.push_back(d.id);
    return out;
}

// A mount whose one file fails every read, as a file that shrank or an I/O error would.
class FailingMount final : public Mount {
    class FailingSource final : public ByteSource {
    public:
        u64 size() const noexcept override { return 8; }
        std::expected<usize, ReadError> ReadAt(u64, std::span<std::byte>) const override {
            return std::unexpected(ReadError::SourceFailed);
        }
    };

public:
    std::expected<EntryInfo, VfsError> Stat(std::string_view) const override { return EntryInfo{8, false}; }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
        return std::make_unique<FailingSource>();
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::vector<DirEntry>{};
    }
};

void TestTickOrder() {
    Vfs files;
    const auto mount_id = files.Add(*MakeMemoryMount({{"long", Text("0123456789")}, {"short", Text("abc")}}));
    ReadQueue queue(4);
    const auto a = queue.Submit(files, "long", 0, 100); // clipped to 10 bytes: three ticks
    const auto b = queue.Submit(files, "missing", 0, 1);
    const auto c = queue.Submit(files, "short", 0, 3);
    const auto d = queue.Submit(files, "short", 4, 1);
    const auto e = queue.Submit(files, "short", 3, 5); // empty: at the end
    files.Remove(mount_id);                            // requests already hold their sources

    CHECK(queue.Tick().empty());
    CHECK(queue.Tick().empty());
    const auto third = queue.Tick(); // a's last 2 bytes, b's error, then 2 bytes of c
    CHECK((Ids(third) == std::vector{a, b}));
    CHECK((Str(third[0]) == "0123456789" && third[1].bytes == std::unexpected(VfsError::NotFound)));
    const auto fourth = queue.Tick();
    CHECK((Ids(fourth) == std::vector{c, d, e}));
    CHECK((Str(fourth[0]) == "abc" && fourth[1].bytes == std::unexpected(VfsError::OutOfRange) &&
           Str(fourth[2]).empty()));
    CHECK((queue.Pending() == 0 && queue.Tick().empty()));
}

void TestCancelAndBudget() {
    Vfs files;
    files.Add(*MakeMemoryMount({{"f", Text("xyz")}}));
    ReadQueue queue(8);
    const auto first = queue.Submit(files, "f", 0, 3);
    const auto second = queue.Submit(files, "f", 1, 2);
    CHECK((queue.Cancel(first) && !queue.Cancel(first)));
    const auto done = queue.Tick();
    CHECK((done.size() == 1 && done[0].id == second && Str(done[0]) == "yz"));

    Vfs broken;
    broken.Add(std::make_shared<FailingMount>());
    ReadQueue failing(4);
    const auto lost = failing.Submit(broken, "bad", 0, 8);
    const auto failed = failing.Tick();
    CHECK((failed.size() == 1 && failed[0].id == lost && failed[0].bytes == std::unexpected(VfsError::Io)));

    bool threw = false;
    try {
        ReadQueue invalid(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}
} // namespace

TEST_CASE("foundation_io_read_queue") {

    TestTickOrder();
    TestCancelAndBudget();
}
