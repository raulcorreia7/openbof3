#pragma once

// Binary frame codecs for Field, Battle, and built-in scene rewind/hot-reload frames.

#include "scene_states.hpp"

#include <vector>

namespace bof3::scene {

class SceneHost;

inline constexpr u8 kSimpleFrameVersion = 1u;

[[nodiscard]] bool SerializeFieldStatePayload(const FieldScene& field, std::vector<byte>& out);
[[nodiscard]] bool DeserializeFieldStatePayload(SceneHost& host, FieldScene& field, ByteSpan payload);
[[nodiscard]] bool SerializeBattleStatePayload(const BattleScene& battle, std::vector<byte>& out);
[[nodiscard]] bool DeserializeBattleStatePayload(SceneHost& host, BattleScene& battle, ByteSpan payload);
[[nodiscard]] bool ValidateExactVersionPayload(ByteSpan payload, usize extra_bytes) noexcept;

namespace internal {
[[nodiscard]] Opt<bool> ValidateBuiltinSceneFramePayload(StrView scene_id, ByteSpan payload);
} // namespace internal

} // namespace bof3::scene
