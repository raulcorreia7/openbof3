#include "audio.hpp"

#include "adventure.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>

namespace bof3 {
namespace {
using namespace engine::sim;

// Common cue IDs 0x100..0x10a precede battle cues 0x200..0x206 in the effect bank.
enum class Effect : u8 { Cursor = 0, Change = 1, Open = 2, Confirm = 3, Accept = 4, Cancel = 6, Impact = 11 + 5 };

void play(RenderFrameOutput& frame, Effect effect) {
    frame.audio_triggers.push_back({std::to_underlying(effect)});
}

void input(RenderFrameOutput& frame, Page from, Page to, u32 keys) {
    if (from == Page::Field && to == Page::Menu)
        play(frame, Effect::Open);
    else if (keys & HostInputCancel)
        play(frame, Effect::Cancel);
    else if (keys & HostInputConfirm)
        play(frame, from == Page::Battle ? Effect::Accept : Effect::Confirm);
    else if (from != Page::Field && (keys & (HostInputUp | HostInputDown)))
        play(frame, Effect::Cursor);
    else if (from != Page::Field && (keys & (HostInputLeft | HostInputRight | HostInputNext | HostInputPrevious)))
        play(frame, Effect::Change);
}

} // namespace

void GameAudio::bind(const HostBridge& host) {
    const auto& content = game_content(host);
    ankerl::unordered_dense::map<StrView, u32> media_index;
    media_index.reserve(host.media_names.size());
    for (usize i = 0; i < host.media_names.size(); ++i) {
        media_index.try_emplace(StrView{host.media_names[i]}, static_cast<u32>(i) + 1u);
    }
    const auto position = [&](StrView name) {
        const auto it = media_index.find(name);
        return it == media_index.end() ? 0u : it->second;
    };
    // Resolve catalog positions once. Empty rooms and control-only sequences remain silent.
    scores_.reserve(content.scores.size() + 1u);
    scores_.push_back(0);
    for (const auto& score : content.scores) scores_.push_back(position(score));
    const auto battle = [&](const Str& package) {
        if (package.empty()) return BattleMusic{};
        return BattleMusic{position(score_name(package, 0)), position(score_name(package, 1)),
                           position(score_name(package, 2))};
    };
    battles_.reserve(content.battle_packages.size());
    for (const auto& package : content.battle_packages) battles_.push_back(battle(package));
    late_battle_ = battle("battle2");
    gene_track_ = position("XA  s_xa00 / 2");
}

void GameAudio::gene_found(HostBridge& host) {
    if (scores_.empty() && !host.media_names.empty()) bind(host);
    if (gene_track_) host.frame.media_selection = gene_track_;
}

void GameAudio::tick(HostBridge& host, const Session& game, const Combat& combat, Page page, u32 keys) {
    auto& frame = host.frame;
    frame.stop_media = previous_ == Page::Media && page != Page::Media;
    if (!frame.media_selection || frame.media_selection != gene_track_) input(frame, previous_, page, keys);
    previous_ = page;
    if (page == Page::Title) title_ = true;
    if (page == Page::Field || page == Page::Battle) title_ = false;
    frame.background_music.reset();
    if (title_ || !game.grid || host.media_names.empty()) return;
    if (scores_.empty()) bind(host);

    const auto& p = game.area.player_pos;
    const auto* zone = game.grid->zone({p.x, p.z});
    const auto id = zone ? zone->track(game.story, game.grid->initial_chapter) : 0;
    frame.background_music = id < scores_.size() ? scores_[id] : 0;
    if (page != Page::Battle) {
        impacts_ = 0;
        return;
    }
    if (combat.impacts() != impacts_) {
        impacts_ = combat.impacts();
        play(frame, Effect::Impact);
    }
    const u32 encounter = combat.boss_music();
    if (encounter >= battles_.size()) return;
    const auto& scores =
        !encounter && game.story.chapter.value_or(game.grid->initial_chapter) >= 8 ? late_battle_ : battles_[encounter];
    // Encounters flagged to keep the field music have no battle package.
    if (!scores.theme) return;
    frame.background_music = scores.theme;
    if (combat.victory()) frame.background_music = scores.victory;
    if (combat.defeated()) frame.background_music = scores.defeat;
}

} // namespace bof3
