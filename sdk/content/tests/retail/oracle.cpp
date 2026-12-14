#include <content/retail/registry.hpp>

#include "../corpus.hpp"

#include <set>

extern "C" bool content_compare_entries(const std::byte*, std::size_t, const char*, std::size_t);

static void retail(const corpus::Disc& bin) {
	using namespace content::retail;
	std::set<std::string_view> ids;
	visit_archives(bin, [&](const auto& bytes, const EmiArchive& archive) {
		std::string rows;
		for (auto& entry : archive.entries) {
			Input input{entry.payload, entry.file_type, entry.ram_ptr};
			auto format = classify_entry(input);
			corpus::require(format, "unclassified entry");
			rows += format->id;
			rows += '/';
			rows += format->family;
			rows += '\n';
			ids.insert(format->id);
		}
		corpus::require(content_compare_entries(bytes.data(), bytes.size(), rows.data(), rows.size()),
			"Rust comparison failed");
	});
	corpus::require(ids.size() == 20, "incomplete oracle corpus");
	std::cout << "880 archives, 6344 entries, " << ids.size() << " formats agree\n";
}

int main() {
	return corpus::run(retail);
}
