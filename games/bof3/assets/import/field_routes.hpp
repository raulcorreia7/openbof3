#pragma once

#include <bof3/assets/schema/content.hpp>
#include <engine/core/bytes.hpp>

namespace bof3::assets::import {

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Lowers self-contained patrol, pacing, and one-shot routes; scripts with branches or scene calls stay deferred.
void DecodeRoute(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable);

} // namespace bof3::assets::import
