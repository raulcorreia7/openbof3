#include "sound_internal.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::ParseCues;
using core::AudioClip;
using sound::Bank;
using sound::IndexArchive;
using sound::RenderCue;
using sound::RenderEffect;
using sound::RenderMusic;

constexpr u16 kEmiTypeCues = 8u;
constexpr u16 kEmiTypeSep = 10u;

std::vector<AudioClip> SoundBank(const DiscSource& disc) {
    std::vector<AudioClip> clips;
    clips.push_back(RenderMusic(disc, "bin/etc/demo.emi", 0u));
    // BATTLE includes both the common menu bank (1) and battle effects (2).
    const auto archive = ReadArchive(disc, "bin/battle/battle.emi");
    for (const u32 id : {1u, 2u}) {
        const Bank bank(archive, id);
        const auto cues = ParseCues(Entry(archive, id, kEmiTypeCues));
        for (const auto& cue : cues.records) clips.push_back(RenderCue(bank, cue));
    }
    return clips;
}

Str TrackName(const Track& track) {
    const auto file = std::filesystem::path(track.path).stem().string();
    const auto number = std::to_string(track.index);
    switch (track.kind) {
    case TrackKind::Music:
        return ScoreName(file, track.index);
    case TrackKind::Xa:
        return "XA  " + file + " / " + number;
    case TrackKind::Movie:
        return "Movie  " + file;
    case TrackKind::Sample:
        return "Sample  " + file + " / " + std::to_string(track.bank) + " / " + number;
    }
    throw std::runtime_error("unknown track type");
}

struct MediaCatalog {
    DiscSource disc;
    std::vector<Track> tracks;

    std::vector<Str> Index() {
        for (const auto& file : disc.ListFiles(".emi")) IndexArchive(disc, file.path, tracks);
        IndexStreams(disc, tracks);
        std::ranges::sort(tracks, [](const Track& a, const Track& b) {
            return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
        });
        std::vector<Str> names;
        names.reserve(tracks.size());
        for (const auto& track : tracks) names.push_back(TrackName(track));
        return names;
    }

    AudioClip Decode(const Track& track, std::vector<sim::RenderImage>& frames, f32& fps) const {
        if (track.kind == TrackKind::Music) return RenderMusic(disc, track.path, track.index);
        if (track.kind == TrackKind::Sample) {
            const Bank bank(ReadArchive(disc, track.path), track.bank);
            return RenderEffect(bank.samples.at(track.index));
        }
        return DecodeStream(disc, track, frames, fps);
    }
};

} // namespace

extern "C" bool engine_load_audio(const char* source, std::vector<AudioClip>* clips, Str* error) {
    return LoadCatalog(source, clips, error, SoundBank);
}

extern "C" void* engine_open_media(const char* source, std::vector<Str>* names, Str* error, u32* movie_id) {
    if (!source || !names || !error) return nullptr;
    error->clear();
    try {
        auto catalog = std::make_unique<MediaCatalog>();
        const auto opened = catalog->disc.Open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *names = catalog->Index();
        if (movie_id) {
            const auto& tracks = catalog->tracks;
            const auto path = OpeningMovie(catalog->disc);
            const auto movie = std::ranges::find_if(
                tracks, [&](const Track& track) { return track.kind == TrackKind::Movie && track.path == path; });
            *movie_id = movie == tracks.end() ? 0u : static_cast<u32>(movie - tracks.begin()) + 1u;
        }
        return catalog.release();
    } catch (const std::exception& e) {
        *error = e.what();
        return nullptr;
    }
}

extern "C" void engine_close_media(void* catalog) {
    std::unique_ptr<MediaCatalog> owned{static_cast<MediaCatalog*>(catalog)};
    owned.reset();
}

extern "C" bool engine_select_media(void* catalog, u32 id, AudioClip* clip, std::vector<sim::RenderImage>* frames,
                                    f32* fps, bool* loop, Str* error) {
    if (!catalog || !clip || !frames || !fps || !loop || !error) return false;
    error->clear();
    try {
        const auto& library = *static_cast<const MediaCatalog*>(catalog);
        if (id == 0 || id > library.tracks.size()) throw std::runtime_error("invalid media selection");
        const auto& track = library.tracks[id - 1];
        std::vector<sim::RenderImage> decoded;
        f32 rate = 0;
        *clip = library.Decode(track, decoded, rate);
        *frames = std::move(decoded);
        *fps = rate;
        *loop = track.kind == TrackKind::Music;
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

namespace {

void ReadEntryRange(io::ByteSource& source, const bof3::assets::formats::EmiEntry& entry, std::vector<byte>& buf) {
    buf.resize(entry.size);
    if (entry.size > 0u && !io::ReadExact(source, entry.offset, buf)) {
        throw std::runtime_error("short EMI entry read");
    }
}

void IndexMusicTracksOnly(const DiscSource& disc, StrView path, std::vector<byte>& sep_buf,
                          std::vector<Track>& tracks) {
    using bof3::assets::formats::kEmiSectorSize;
    using bof3::assets::formats::ParseEmiToc;
    auto file = disc.OpenFile(path);
    if (!file) throw std::runtime_error(file.error());
    const u64 file_size = (*file)->size();
    if (file_size < kEmiSectorSize) throw std::runtime_error("invalid EMI archive: file is shorter than the header");
    std::array<byte, kEmiSectorSize> toc_sector{};
    if (!io::ReadExact(**file, 0u, toc_sector)) throw std::runtime_error("short disc file read: " + Str(path));
    const auto toc = ParseEmiToc(toc_sector, file_size);
    for (const auto& entry : toc.entries) {
        if (entry.file_type != kEmiTypeSep) continue;
        ReadEntryRange(**file, entry, sep_buf);
        const auto package = bof3::assets::formats::ParseSep(sep_buf);
        for (u32 i = 0u; i < package.sequences.size(); ++i) {
            if (sound::HasNotes(package.sequences[i]))
                tracks.push_back({Str(path), entry.ram_ptr, i, TrackKind::Music});
        }
    }
}

u32 FindMediaTrackId(Span<const Str> names, StrView target) noexcept {
    const auto it = std::ranges::find(names, target);
    return it == names.end() ? 0u : static_cast<u32>(it - names.begin()) + 1u;
}

} // namespace

// Resolves 1-based MediaCatalog track IDs matching scores, battle packages (slot 0), and scenario XA cues.
// Music and XA sort strictly ahead of Movie and Sample in MediaCatalog, so skipping VAB sample bodies preserves IDs.
ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages) {
    std::vector<Track> tracks;
    std::vector<byte> sep_buf;
    for (const auto& file : disc.ListFiles(".emi")) IndexMusicTracksOnly(disc, file.path, sep_buf, tracks);
    IndexStreams(disc, tracks);
    std::ranges::sort(tracks, [](const Track& a, const Track& b) {
        return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
    });
    std::vector<Str> names;
    names.reserve(tracks.size());
    ResolvedMediaIds out{};
    for (usize i = 0u; i < tracks.size(); ++i) {
        names.push_back(TrackName(tracks[i]));
        if (tracks[i].kind == TrackKind::Xa) out.xa_media_ids.push_back(static_cast<u32>(i) + 1u);
    }
    out.score_media_ids.reserve(scores.size());
    for (const Str& score : scores) out.score_media_ids.push_back(FindMediaTrackId(names, score));
    out.battle_media_ids.reserve(battle_packages.size());
    for (const Str& pkg : battle_packages) {
        out.battle_media_ids.push_back(pkg.empty() ? 0u : FindMediaTrackId(names, ScoreName(pkg, 0u)));
    }
    return out;
}

} // namespace bof3::assets::import
