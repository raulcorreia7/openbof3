#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace psx {

class IEventSink;

inline constexpr usize kMemCardSize = 128u * 1024u;
inline constexpr usize kMemCardFrameSize = 128u;
inline constexpr usize kMemCardBlockSize = 8192u;
inline constexpr usize kMemCardBlockCount = 16u;
inline constexpr usize kMemCardSlotCount = 15u;
inline constexpr usize kMemCardFrameCount = kMemCardSize / kMemCardFrameSize;
inline constexpr i32 kMemCardPortCount = 2;
inline constexpr i32 kMemCardReadFrameVBlanks = 1;
inline constexpr i32 kMemCardWriteFrameVBlanks = 2;
inline constexpr i32 kMemCardInfoVBlanks = 2;
inline constexpr i32 kMemCardLoadFrames = 16;
inline constexpr i32 kMemCardFormatFrames = 37;

enum class CardReadStatus : u8 {
    Ok,
    Missing,
    Error,
};

class ICardStore {
public:
    virtual ~ICardStore() = default;

    virtual void EnsureReady() {}
    [[nodiscard]] virtual CardReadStatus Read(i32 port, std::vector<u8>& out) = 0;
    virtual bool Write(i32 port, std::span<const u8> data) = 0;
};

class InMemoryCardStore final : public ICardStore {
public:
    void SetImage(i32 port, std::span<const u8> bytes);
    [[nodiscard]] std::span<const u8> Image(i32 port) const noexcept;
    [[nodiscard]] bool HasImage(i32 port) const noexcept;

    [[nodiscard]] CardReadStatus Read(i32 port, std::vector<u8>& out) override;
    bool Write(i32 port, std::span<const u8> data) override;

private:
    std::array<std::vector<u8>, kMemCardPortCount> m_images{};
};

struct CardStorageCallbacks {
    void* user_data = nullptr;
    CardReadStatus (*read)(void* user_data, i32 port, std::vector<u8>& out) = nullptr;
    bool (*write)(void* user_data, i32 port, std::span<const u8> data) = nullptr;
    void (*ensure_ready)(void* user_data) = nullptr;
};

class CallbackCardStore final : public ICardStore {
public:
    explicit CallbackCardStore(CardStorageCallbacks callbacks) noexcept : m_cb(callbacks) {}

    void EnsureReady() override {
        if (m_cb.ensure_ready != nullptr) m_cb.ensure_ready(m_cb.user_data);
    }

    [[nodiscard]] CardReadStatus Read(i32 port, std::vector<u8>& out) override {
        return m_cb.read != nullptr ? m_cb.read(m_cb.user_data, port, out) : CardReadStatus::Missing;
    }

    bool Write(i32 port, std::span<const u8> data) override {
        return m_cb.write == nullptr || m_cb.write(m_cb.user_data, port, data);
    }

private:
    CardStorageCallbacks m_cb{};
};

class DiskCardStore final : public ICardStore {
public:
    DiskCardStore() = default;
    explicit DiskCardStore(Str save_dir) : m_save_dir(std::move(save_dir)) {}

    void SetSaveDir(StrView save_dir) { m_save_dir.assign(save_dir); }
    void SetCardName(i32 port, StrView name);
    void SetCardPath(i32 port, StrView path);
    [[nodiscard]] static Str NormalizeCardName(i32 port, StrView name);
    [[nodiscard]] const Str& CardName(i32 port) const noexcept;

    [[nodiscard]] bool HasExplicitPath(i32 port) const noexcept {
        return !m_card_paths[static_cast<usize>(port == 0 ? 0 : 1)].empty();
    }

    [[nodiscard]] bool Active() const noexcept {
        return !m_save_dir.empty() || !m_card_paths[0].empty() || !m_card_paths[1].empty();
    }

    [[nodiscard]] Str CardPath(i32 port) const;

    void EnsureReady() override;
    [[nodiscard]] CardReadStatus Read(i32 port, std::vector<u8>& out) override;
    bool Write(i32 port, std::span<const u8> data) override;

private:
    Str m_save_dir;
    std::array<Str, kMemCardPortCount> m_card_names{"card1.mcr", "card2.mcr"};
    std::array<Str, kMemCardPortCount> m_card_paths{};
};

struct MemCardDirEntry {
    std::array<char, 20> name{};
    i32 attr = 0;
    i32 size = 0;
};

class MemoryCards {
public:
    static constexpr i32 kPortCount = kMemCardPortCount;
    static constexpr i32 kMaxOpenFiles = 16;

    void Configure(StrView save_dir);
    void SetStore(ICardStore* store);
    void SetCardName(i32 port, StrView name);
    void SetCardPath(i32 port, StrView path);
    void ReloadCard(i32 port);

    void SetEventSink(IEventSink* sink) noexcept { m_event_sink = sink; }

    [[nodiscard]] u64 PacedVBlanks() const noexcept { return m_paced_vblanks; }
    void ResetPacedVBlanks() noexcept { m_paced_vblanks = 0u; }

    void Reset();
    void FlushDirty();
    void BuInit();
    void NewCard() noexcept;

    [[nodiscard]] std::span<const u8> Data(i32 port);

    i32 CardInfo(i32 chan);
    i32 CardLoad(i32 chan);

    [[nodiscard]] u32 LastChan() const noexcept { return static_cast<u32>(m_last_chan); }

    i32 ReadSector(i32 chan, i32 block, u8* buf);
    i32 WriteSector(i32 chan, i32 block, const u8* buf);
    i32 WriteSectorVerified(i32 chan, i32 block, u8* buf);

    bool FirstFile(const char* dir_path, MemCardDirEntry& out_entry);
    bool NextFile(MemCardDirEntry& out_entry);
    i32 Erase(const char* path);
    i32 Format(const char* fs);

    i32 Open(const char* devname, i32 flag);
    i32 Read(i32 fd, void* buf, usize count);
    i32 Write(i32 fd, const void* buf, usize count);
    i32 Close(i32 fd);
    u32 Lseek(i32 fd, u32 offset, i32 flag);

    [[nodiscard]] static constexpr usize SnapshotSize() noexcept {
        return static_cast<usize>(kPortCount) * kMemCardSize;
    }

    [[nodiscard]] bool CaptureSnapshot(std::vector<u8>& out);
    [[nodiscard]] static bool ValidateSnapshot(std::span<const u8> data) noexcept;
    [[nodiscard]] bool RestoreSnapshot(std::span<const u8> data);

private:
    struct CardImage {
        std::array<u8, kMemCardSize> data{};
        bool loaded = false;
        bool dirty = false;
        bool unconfirmed = false;
    };

    struct OpenFile {
        bool in_use = false;
        i32 port = 0;
        i32 first_slot = 0;
        u32 size = 0u;
        u32 offset = 0u;
        i32 flags = 0;
    };

    struct SearchState {
        bool active = false;
        i32 port = 0;
        i32 next_slot = 0;
        Str pattern;
    };

    void LoadStore(ICardStore* store);
    void CloseFiles(i32 port_filter = -1) noexcept;
    bool PersistCard(i32 port);
    bool TryLoadCardFromStore(i32 port, CardImage& card, bool& card_exists) const;
    void EnsureCardLoaded(i32 port);
    OpenFile* LookupFd(i32 fd);
    i32 AllocFdSlot(i32 port, i32 first_slot, u32 size, i32 flags);
    void RaiseEvent(u32 desc, u32 spec) const;
    void PaceVBlanks(i32 vblanks);
    i32 RaiseCardOp(u32 sw_desc, i32 chan, i32 vblanks);
    i32 TransferCardSector(i32 chan, i32 block, u8* buf, bool is_write);
    bool AdvanceSearch(MemCardDirEntry& out_entry);
    i32 CreateCardFile(CardImage& card, i32 port, i32 existing_slot, StrView name, i32 flag);
    i32 TransferCardFd(i32 fd, void* buf, usize count, bool is_write);
    i32 FinishTransfer(bool is_async, i32 result) const;
    bool StoreWrite(i32 port, std::span<const i32> chain, usize start, std::span<const u8> bytes);

    DiskCardStore m_disk_store;
    ICardStore* m_store = nullptr;
    std::array<CardImage, kPortCount> m_cards{};
    std::array<OpenFile, kMaxOpenFiles> m_files{};
    SearchState m_search{};
    i32 m_last_chan = 0;
    u64 m_paced_vblanks = 0u;
    bool m_suppress_new = false;
    IEventSink* m_event_sink = nullptr;
};

[[nodiscard]] Str ResolveSaveDir(StrView settings_dir, bool headless, StrView cli_override = {});

void ConfigureMemCards(StrView save_dir);
void SetMemCardStore(ICardStore* store);
void SetMemCardName(i32 port, StrView name);
void SetMemCardPath(i32 port, StrView path);

struct MemCardSlotInfo {
    i32 first_slot = 0;
    u32 block_count = 0u;
    u32 byte_size = 0u;
    Str filename;
};

[[nodiscard]] bool IsMemCardExtension(StrView ext) noexcept;
[[nodiscard]] bool IsMemCardPath(StrView path) noexcept;

u8 MemCardFrameChecksum(std::span<const u8, kMemCardFrameSize> frame);

[[nodiscard]] bool IsMemCardImage(std::span<const u8> card) noexcept;
[[nodiscard]] bool ValidateMemCardImage(std::span<const u8> card) noexcept;
void FormatBlankMemCard(std::span<u8> card) noexcept;
void FormatBlankMemCard(std::vector<u8>& card);
[[nodiscard]] bool IsMemCardSlotOccupied(std::span<const u8> card, i32 slot) noexcept;
[[nodiscard]] bool CanWriteSingleBlockSlot(std::span<const u8> card, i32 slot) noexcept;
[[nodiscard]] Str ReadMemCardSlotFilename(std::span<const u8> card, i32 slot);
void WriteMemCardSlotEntry(std::span<u8> card, i32 slot, StrView filename);
[[nodiscard]] std::vector<MemCardSlotInfo> ListMemCardSlots(std::span<const u8> card);
[[nodiscard]] std::optional<std::vector<u8>> ReadMemCardSlotPayload(std::span<const u8> card, i32 first_slot);
[[nodiscard]] bool WriteMemCardSlotPayload(std::span<u8> card, i32 first_slot, StrView filename,
                                           std::span<const u8> payload);
[[nodiscard]] bool EraseMemCardSlot(std::span<u8> card, i32 first_slot) noexcept;

} // namespace psx
