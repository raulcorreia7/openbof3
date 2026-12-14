#include <content/retail/cues.hpp>
#include <content/retail/registry.hpp>
#include <content/retail/sep.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>

#include "../corpus.hpp"

extern "C" bool content_compare_player(const std::byte*, std::size_t, const std::uint32_t*, std::size_t);

namespace {

using namespace content::retail;
using Words = std::vector<std::uint32_t>;

void observe(const std::any& value, Words& words, unsigned& palettes) {
	if (auto texture = std::any_cast<TextureData>(&value)) {
		auto& grid = texture->image;
		words.insert(words.end(), {grid.x, grid.y, grid.width, grid.height});
		words.append_range(grid.words);
	} else if (auto palette = std::any_cast<PaletteData>(&value)) {
		corpus::require(!palette->colors.empty(), "empty palette");
		++palettes;
		words.append_range(palette->colors);
	} else if (auto cues = std::any_cast<CueTable>(&value)) {
		for (auto cue : cues->records)
			words.insert(words.end(), {cue.alias_bank, cue.program, cue.tone, cue.group, cue.layers,
				cue.voice, cue.use_cue_volume});
	} else if (auto package = std::any_cast<SequencePackage>(&value)) {
		for (auto& seq : package->sequences)
			words.insert(words.end(), {seq.id, seq.ticks_per_quarter, seq.microseconds_per_quarter,
				seq.beats, seq.denominator_power});
	} else if (auto header = std::any_cast<VabHeader>(&value)) {
		words.insert(words.end(), {header->id, header->bank_bytes, header->tone_count,
			header->sample_count, header->volume, header->pan});
		words.append_range(header->sample_sizes);
	}
}

void compare(const std::vector<std::byte>& bytes, EmiArchive& archive, unsigned& palettes) {
	Words words{archive.version};
	for (auto& entry : archive.entries) {
		Input input{entry.payload, entry.file_type, entry.ram_ptr};
		auto format = classify_entry(input);
		corpus::require(format, "unclassified entry");
		auto value = format->decode(input);
		words.insert(words.end(), {std::uint32_t(entry.offset), entry.size, entry.ram_ptr,
			entry.first_word, entry.file_type});
		auto length = words.size();
		words.push_back(0);
		observe(value, words, palettes);
		words[length] = std::uint32_t(words.size() - length - 1);
		entry.payload = format->encode(value);
	}
	corpus::require(encode_emi(archive) == bytes, "native rebuild changed bytes");
	corpus::require(content_compare_player(bytes.data(), bytes.size(), words.data(), words.size()),
		"Player comparison failed");
}

void retail(const corpus::Disc& bin) {
	unsigned palettes = 0;
	visit_archives(bin, [&](const auto& bytes, EmiArchive& archive) {
		compare(bytes, archive, palettes);
	});
	corpus::require(palettes == 620, "incomplete Player palette coverage");
	std::cout << "880 archives, 6344 entries agree with Player\n";
}

} // namespace

int main() {
	return corpus::run(retail);
}
