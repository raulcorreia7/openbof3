#pragma once

#include <engine/core/utf8.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/fs/writable_directory.hpp>
#include <engine/sim/game_host.hpp>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace hosts {

// Native hosts expose numbered images only. The profile directory never joins the content mount stack.
class ProfileCards final : public sim::ProfileSaves {
public:
    [[nodiscard]] static core::StrView SnapshotSave(core::StrView source) {
        const auto ext = core::ToLowerAscii(core::PathToUtf8(core::PathFromUtf8(source).extension()));
        return ext == ".mcr" || ext == ".mcd" || ext == ".srm" ? core::StrView{} : source;
    }

    static std::shared_ptr<ProfileCards> Bind(sim::GameHost& host, core::StrView profile, core::StrView mcr,
                                              core::StrView load_save) {
        const bool raw = !load_save.empty() && SnapshotSave(load_save).empty();
        if (raw && !mcr.empty()) throw std::invalid_argument("specify only one card image");
        const auto source = raw ? load_save : mcr;
        if (profile.empty() && source.empty()) return {};

        auto cards = std::make_shared<ProfileCards>();
        if (!source.empty()) {
            auto input = platform::OpenFileSource(core::PathFromUtf8(source));
            auto& image = cards->m_images.front();
            image.resize(kImageSize);
            if (!input || (*input)->size() != image.size() || !io::ReadExact(**input, 0u, image))
                throw std::runtime_error("cannot read a complete 128 KiB card image");
        }
        if (!profile.empty()) {
            auto dir =
                platform::WritableDirectory::OpenRoot(core::PathFromUtf8(profile), {.max_file_size = kImageSize});
            if (!dir) throw std::runtime_error("cannot open profile save directory");
            cards->m_directory = std::move(*dir);
        }
        if (!host.SetProfileSaves(cards)) throw std::logic_error("bind profile saves before loading the game");
        return cards;
    }

    // The game validates the imported image during activation. A failed launch leaves the old slot untouched.
    void CommitImport() {
        auto& image = m_images.front();
        if (image.empty()) return;
        if (!m_import_read) throw std::runtime_error("game did not accept the requested card image");
        if (m_directory) {
            const auto imported = std::exchange(image, {});
            if (!Write(0u, imported)) throw std::runtime_error("cannot import the memory card");
        }
    }

    bool Read(core::u32 slot, core::MutByteSpan out, bool& present) override {
        present = false;
        if (slot >= kNames.size() || out.size() != kImageSize) return false;
        if (!m_images[slot].empty()) {
            std::ranges::copy(m_images[slot], out.begin());
            if (slot == 0u) m_import_read = true;
        } else {
            if (!m_directory) return true;
            auto file = m_directory->Open(kNames[slot]);
            if (!file) return file.error() == io::VfsError::NotFound;
            if ((*file)->size() != out.size() || !io::ReadExact(**file, 0u, out)) return false;
        }
        present = true;
        return true;
    }

    bool Write(core::u32 slot, core::ByteSpan image) override {
        if (slot >= kNames.size() || image.size() != kImageSize) return false;
        if (m_directory) return m_images.front().empty() && m_directory->Replace(kNames[slot], image).has_value();
        m_images[slot].assign(image.begin(), image.end());
        return true;
    }

private:
    static constexpr core::usize kImageSize = 128u * 1024u;
    static constexpr std::array<core::StrView, 2> kNames{"saves/card1.mcr", "saves/card2.mcr"};
    std::shared_ptr<platform::WritableDirectory> m_directory{};
    std::array<std::vector<core::byte>, kNames.size()> m_images{};
    bool m_import_read = false;
};

} // namespace hosts
