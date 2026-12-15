#pragma once

#include <bof3/rpg_systems.hpp>
#include <openbof3/sdk/host_bridge.hpp>
#include <openbof3/sdk/menu_edit.hpp>

#include <filesystem>

namespace bof3 {

class ModMenu {
public:
    explicit ModMenu(engine::sim::SimWorld& world) : world_(world), host_(world) {}

    bool load(StrView mod_path, StrView profile_dir);
    bool reload();
    bool input(u32 pressed_mask);
    void draw(engine::sim::RenderFrameOutput& frame, f32 scale = 1.0f) const;
    void apply_party(PartyRoster& party, MasterCatalog& masters, DragonGeneBank& genes);
    [[nodiscard]] engine::sim::LuauHost& host() noexcept { return host_; }
    [[nodiscard]] const Str& status() const noexcept { return status_; }
    [[nodiscard]] bool editing() const noexcept { return editor_.is_editing(); }

private:
    struct Pack {
        Str id;
        std::filesystem::path scripts;
        Str control;
        std::vector<engine::sim::LuauOption> options;
        ankerl::unordered_dense::map<StrId, i32> values;
    };

    bool discover(const std::filesystem::path& path);
    bool populate(Pack& pack);
    void persist(const Pack& pack);
    void show_page(StrView cursor_id = {});
    void activate(usize index);

    engine::sim::SimWorld& world_;
    engine::sim::LuauHost host_;
    std::filesystem::path profile_;
    std::vector<Pack> packs_;
    Str status_;
    Opt<usize> selected_;
    std::vector<usize> pages_;
    std::vector<usize> visible_;
    openbof3::sdk::SelectToEditController editor_;
};

} // namespace bof3
