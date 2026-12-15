#pragma once

#include <bof3/game_state.hpp>

namespace bof3 {
struct Session;
class ModMenu;

bool all_skills(const Session& game);
void set_all_skills(Session& game, bool enabled);
std::vector<u64> available_abilities(const Session& game, entt::entity actor);

bool start_whelp(Session& game);
bool start_child(Session& game);
bool join_woods_party(Session& game);
bool remove_woods_rei(Session& game);
bool rejoin_woods_rei(Session& game);
bool join_story_member(Session& game, StrView id);
bool remove_story_member(Session& game, StrView name, bool keep_reserve = true);
bool set_story_party(Session& game, std::initializer_list<StrView> ids);
void heal_party(Session& game);
void unlock_party(Session& game);
void sync_gene_flags(Session& game);
Opt<Str> discover_gene(Session& game, u32 index);
bool is_whelp(const Session& game);
void start_party(Session& game, ModMenu& mods, bool training);
} // namespace bof3
