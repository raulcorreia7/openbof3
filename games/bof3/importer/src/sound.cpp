#include "sound_internal.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace bof3::importer {
namespace {

using audio::AudioClip;
using bof3::retail::parse_cues;
using sound::Bank;
using sound::index_archive;
using sound::render_cue;
using sound::render_effect;
using sound::render_music;

constexpr u16 kEmiTypeCues = 8u;

std::vector<AudioClip> sound_bank(const DiscSource& disc) {
    std::vector<AudioClip> clips;
    clips.push_back(render_music(disc, "bin/etc/demo.emi", 0u));
    // BATTLE includes both the common menu bank (1) and battle effects (2).
    const auto archive = read_archive(disc, "bin/battle/battle.emi");
    for (const u32 id : {1u, 2u}) {
        const Bank bank(archive, id);
        const auto cues = parse_cues(entry(archive, id, kEmiTypeCues));
        for (const auto& cue : cues.records) clips.push_back(render_cue(bank, cue));
    }
    return clips;
}

Str track_name(const Track& track) {
    const auto file = std::filesystem::path(track.path).stem().string();
    const auto number = std::to_string(track.index);
    switch (track.kind) {
    case TrackKind::Music:
        return score_name(file, track.index);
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

    std::vector<Str> index() {
        for (const auto& file : disc.list_files(".emi")) index_archive(disc, file.path, tracks);
        index_streams(disc, tracks);
        std::ranges::sort(tracks, [](const Track& a, const Track& b) {
            return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
        });
        std::vector<Str> names;
        names.reserve(tracks.size());
        for (const auto& track : tracks) names.push_back(track_name(track));
        return names;
    }

    AudioClip decode(const Track& track, std::vector<sim::RenderImage>& frames, f32& fps) const {
        if (track.kind == TrackKind::Music) return render_music(disc, track.path, track.index);
        if (track.kind == TrackKind::Sample) {
            const Bank bank(read_archive(disc, track.path), track.bank);
            return render_effect(bank.samples.at(track.index));
        }
        return decode_stream(disc, track, frames, fps);
    }
};

} // namespace

extern "C" bool engine_load_audio(const char* source, std::vector<AudioClip>* clips, Str* error) {
    return load_catalog(source, clips, error, sound_bank);
}

extern "C" void* engine_open_media(const char* source, std::vector<Str>* names, Str* error, u32* movie_id) {
    if (!source || !names || !error) return nullptr;
    error->clear();
    try {
        auto catalog = std::make_unique<MediaCatalog>();
        const auto opened = catalog->disc.open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *names = catalog->index();
        if (movie_id) {
            const auto& tracks = catalog->tracks;
            const auto path = opening_movie(catalog->disc);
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
    delete static_cast<MediaCatalog*>(catalog);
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
        *clip = library.decode(track, decoded, rate);
        *frames = std::move(decoded);
        *fps = rate;
        *loop = track.kind == TrackKind::Music;
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

} // namespace bof3::importer
