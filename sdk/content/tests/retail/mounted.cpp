#include <content/retail/mounted.hpp>
#include <content/retail/texture.hpp>

#include "../corpus.hpp"

using namespace content::retail;
using namespace foundation::io;
using namespace corpus;

int main() try {
	vfs files;
	auto base = encode_tim({TimMode::direct15, {}, {0, 0, 1, 1, {12}}});
	auto edit = encode_tim({TimMode::direct15, {}, {0, 0, 1, 1, {34}}});
	files.add(make_memory_mount({{"image.TIM", base}}).value());
	auto snapshot = files;
	auto overlay = files.add(make_memory_mount({{"IMAGE.TIM;1", edit}}).value());
	const auto& format = find_format("tim");
	auto image = decode_asset(files, "image.tim", edit.size(), format);
	require(image && format.encode(*image) == edit, "overlay priority");
	require(read_asset(snapshot, "image.tim", base.size()).value() == base, "snapshot");
	auto short_budget = read_asset(files, "image.tim", edit.size() - 1);
	require(!short_budget && short_budget.error() == vfs_error::too_large, "limit ignored");
	auto missing = decode_asset(files, "absent", 32, format);
	require(!missing && missing.error() == vfs_error::not_found, "lost mount error");
	require(files.remove(overlay), "remove");
	require(format.encode(*image) == edit, "borrowed a removed overlay");
	require(format.encode(decode_asset(files, "image.tim", 100, format).value()) == base, "restore");
	files.add(make_memory_mount({{"image.tim", {std::byte{1}}}}).value());
	reject([&] { (void)decode_asset(files, "image.tim", 100, format); });
}
catch (const std::exception& e) {
	std::cerr << e.what() << '\n';
	return 1;
}
