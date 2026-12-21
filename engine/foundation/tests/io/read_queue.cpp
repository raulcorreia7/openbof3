#include <foundation/io/read_queue.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>

namespace {
using namespace foundation::io;
using namespace foundation::scalars;

std::vector<std::byte> text(std::string_view value) {
    const auto bytes = std::as_bytes(std::span(value));
    return {bytes.begin(), bytes.end()};
}

std::string str(const read_queue::completion& done) {
    if (!done.bytes) return "<error>";
    return {reinterpret_cast<const char*>(done.bytes->data()), done.bytes->size()};
}

std::vector<read_queue::ticket> ids(const std::vector<read_queue::completion>& done) {
    std::vector<read_queue::ticket> out;
    out.reserve(done.size());
    for (const auto& d : done) out.push_back(d.id);
    return out;
}

// A mount whose one file fails every read, as a file that shrank or an I/O error would.
class failing_mount final : public mount {
    class failing_source final : public byte_source {
    public:
        u64 size() const noexcept override { return 8; }
        std::expected<usize, read_error> read_at(u64, std::span<std::byte>) const override {
            return std::unexpected(read_error::source_failed);
        }
    };

public:
    std::expected<entry_info, vfs_error> stat(std::string_view) const override { return entry_info{8, false}; }
    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view) const override {
        return std::make_unique<failing_source>();
    }
    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view) const override {
        return std::vector<dir_entry>{};
    }
};

void test_tick_order() {
    vfs files;
    const auto mount_id = files.add(*make_memory_mount({{"long", text("0123456789")}, {"short", text("abc")}}));
    read_queue queue(4);
    const auto a = queue.submit(files, "long", 0, 100); // clipped to 10 bytes: three ticks
    const auto b = queue.submit(files, "missing", 0, 1);
    const auto c = queue.submit(files, "short", 0, 3);
    const auto d = queue.submit(files, "short", 4, 1);
    const auto e = queue.submit(files, "short", 3, 5); // empty: at the end
    files.remove(mount_id);                            // requests already hold their sources

    CHECK(queue.tick().empty());
    CHECK(queue.tick().empty());
    const auto third = queue.tick(); // a's last 2 bytes, b's error, then 2 bytes of c
    CHECK((ids(third) == std::vector{a, b}));
    CHECK((str(third[0]) == "0123456789" && third[1].bytes == std::unexpected(vfs_error::not_found)));
    const auto fourth = queue.tick();
    CHECK((ids(fourth) == std::vector{c, d, e}));
    CHECK((str(fourth[0]) == "abc" && fourth[1].bytes == std::unexpected(vfs_error::out_of_range) &&
           str(fourth[2]).empty()));
    CHECK((queue.pending() == 0 && queue.tick().empty()));
}

void test_cancel_and_budget() {
    vfs files;
    files.add(*make_memory_mount({{"f", text("xyz")}}));
    read_queue queue(8);
    const auto first = queue.submit(files, "f", 0, 3);
    const auto second = queue.submit(files, "f", 1, 2);
    CHECK((queue.cancel(first) && !queue.cancel(first)));
    const auto done = queue.tick();
    CHECK((done.size() == 1 && done[0].id == second && str(done[0]) == "yz"));

    vfs broken;
    broken.add(std::make_shared<failing_mount>());
    read_queue failing(4);
    const auto lost = failing.submit(broken, "bad", 0, 8);
    const auto failed = failing.tick();
    CHECK((failed.size() == 1 && failed[0].id == lost && failed[0].bytes == std::unexpected(vfs_error::io)));

    bool threw = false;
    try {
        read_queue invalid(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}
} // namespace

TEST_CASE("foundation_io_read_queue") {

    test_tick_order();
    test_cancel_and_budget();
}
