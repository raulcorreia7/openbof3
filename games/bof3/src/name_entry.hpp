#pragma once

#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct Session;

[[nodiscard]] StrView hero_name(const Session& game);

enum class NameResult : u8 { Active, Confirmed, Cancelled };

class NameEntry {
public:
    void open(const Session& game);
    void open_new_game(const Session& game);
    [[nodiscard]] NameResult step(Session& game, u32 keys);
    [[nodiscard]] bool update(Session& game, u32 keys);
    void draw(const Session& game, engine::sim::HostBridge& host, f32 scale) const;
    [[nodiscard]] bool editing() const { return editing_; }

private:
    usize member_ = 0;
    usize row_ = 0;
    usize column_ = 0;
    Str draft_;
    bool editing_ = false;
    bool replace_ = false;
    bool new_game_ = false;
};
} // namespace bof3
