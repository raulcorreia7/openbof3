#pragma once

// [bof3:boss.internal] Internal boss primitive emitter declarations shared by
// boss_emitters.cpp and boss_handlers.cpp.

#include <bof3/story/encounters/bosses.hpp>

namespace bof3::story::boss::detail {

void EmitPartQuad(const BossEncounter& program, const BossState& ctx, usize part_idx, PsxPrimEmitter& emitter);
void EmitOverlayAccent(PsxPrimEmitter& emitter);
void EmitSpinningSprite(const BossState& ctx, PsxPrimEmitter& emitter);

} // namespace bof3::story::boss::detail
