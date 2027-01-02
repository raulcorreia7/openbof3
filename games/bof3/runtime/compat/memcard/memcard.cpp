#include "compat/memcard/memcard.h"

#include "compat/bus/console.h"
#include "compat/bus/event_sink.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/kernel.h"
#include "compat/memcard/memcard_internal.h"
#include "compat/psyq/_abi.h"
#include "compat/psyq/_backend.h"
#include "compat/psyq/kernel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
  #include <direct.h>
  #include <fcntl.h>
  #include <io.h>
  #include <sys/stat.h>
#else
  #include <fcntl.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif
#include <cstdlib>

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void PsxBackend_KernelRaise(unsigned int desc, unsigned int spec);
}

// NOLINTEND(readability-identifier-naming)

namespace psx {
namespace {
constexpr int kCardFdBase = 0x1000;

using namespace psx::detail;
constexpr usize kBuPrefixLength = 5;

constexpr int kFlagCreat = 0x0200;
constexpr int kFlagTrunc = 0x0400;
constexpr int kFlagAsync = 0x8000;
constexpr unsigned kBlockCountShift = 16U;
constexpr unsigned kBlockCountMask = 0xFFFFU;

constexpr i32 kChanCardMask = 0x0F;
constexpr unsigned kChanPortShift = 4U;
constexpr u32 kMaxCardsPerPort = 4U;

struct ParsedPath {
    int port = 0;
    std::string_view name;
};

constexpr bool ValidPort(int port) noexcept {
    return port >= 0 && port < kMemCardPortCount;
}

template <typename Byte> Byte* FramePtr(std::span<Byte> data, usize frame) noexcept {
    return data.data() + (frame * kMemCardFrameSize);
}

bool VerifyHeader(std::span<const u8> data) {
    const u8* header = FramePtr(data, 0);
    return header[0] == 'M' && header[1] == 'C' &&
           header[kMemCardFrameSize - 1] ==
               MemCardFrameChecksum(std::span<const u8, kMemCardFrameSize>(header, kMemCardFrameSize));
}

std::optional<ParsedPath> ParseBuPath(std::string_view path, bool allow_no_colon) {
    if (allow_no_colon && (path == "bu00" || path == "bu10")) {
        return ParsedPath{path[2] == '1' ? 1 : 0, {}};
    }
    if (!path.starts_with("bu00:") && !path.starts_with("bu10:")) {
        return std::nullopt;
    }
    std::string_view name = path.substr(kBuPrefixLength);
    while (!name.empty() && (name.front() == '/' || name.front() == '\\')) {
        name.remove_prefix(1);
    }
    return ParsedPath{path[2] == '1' ? 1 : 0, name};
}

bool WildcardMatch(std::string_view pattern, std::string_view text) {
    if (pattern.empty()) {
        return true;
    }
    usize p = 0;
    usize t = 0;
    usize star = std::string_view::npos;
    usize match = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            match = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++match;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

std::string_view SlotName(const u8* entry) {
    const auto* raw = reinterpret_cast<const char*>(entry + kDirNameOffset);
    const void* nul = std::memchr(raw, '\0', kDirNameCapacity);
    const usize len = nul != nullptr ? static_cast<usize>(static_cast<const char*>(nul) - raw) : kDirNameCapacity;
    return {raw, len};
}

int FindFileSlot(std::span<const u8> data, std::string_view name) {
    for (usize slot = 0; slot < kMemCardSlotCount; ++slot) {
        const u8* entry = FramePtr(data, slot + 1);
        if (psx::compat::ReadLe32(entry) == kBlockStateInUseFirst && SlotName(entry) == name) {
            return static_cast<int>(slot);
        }
    }
    return -1;
}

// Walks `length` bytes of a file from `start` across its block chain: visit(card offset, done,
// size).
template <typename Visit> void ForEachChainChunk(std::span<const int> chain, usize start, usize length, Visit visit) {
    for (usize done = 0; done < length;) {
        const usize offset = start + done;
        const usize in_block = offset % kMemCardBlockSize;
        const usize chunk = std::min(length - done, kMemCardBlockSize - in_block);
        visit(((static_cast<usize>(chain[offset / kMemCardBlockSize]) + 1U) * kMemCardBlockSize) + in_block, done,
              chunk);
        done += chunk;
    }
}

void ReadChain(std::span<const u8> card, std::span<const int> chain, usize start, std::span<u8> out) {
    ForEachChainChunk(chain, start, out.size(), [&](usize at, usize done, usize chunk) {
        psx::compat::MemoryCopy(out.data() + done, card.data() + at, chunk);
    });
}

void WriteChain(std::span<u8> card, std::span<const int> chain, usize start, std::span<const u8> bytes) {
    ForEachChainChunk(chain, start, bytes.size(), [&](usize at, usize done, usize chunk) {
        psx::compat::MemoryCopy(card.data() + at, bytes.data() + done, chunk);
    });
}

usize CollectBlockChain(std::span<const u8> data, int first_slot, std::array<int, kMemCardSlotCount>& out) {
    usize count = 0;
    u32 visited = 0;
    for (int slot = first_slot; slot >= 0 && std::cmp_less(slot, kMemCardSlotCount);) {
        const u8* entry = FramePtr(data, static_cast<usize>(slot) + 1);
        const u32 state = psx::compat::ReadLe32(entry);
        const bool valid_state = count == 0 ? (state == kBlockStateInUseFirst)
                                            : (state == kBlockStateInUseMid || state == kBlockStateInUseLast);
        const u32 bit = 1U << static_cast<unsigned>(slot);
        if (!valid_state || (visited & bit) != 0 || count >= kMemCardSlotCount) {
            break;
        }
        visited |= bit;
        out[count++] = slot;
        const u16 next = psx::compat::ReadLe16(entry + kDirNextOffset);
        if (next == kNextBlockEnd || state == kBlockStateInUseLast) {
            break;
        }
        slot = static_cast<int>(next);
    }
    return count;
}

void InitAllocatedSlot(std::span<u8> data, usize slot, usize idx, usize blocks, int next_slot, std::string_view name) {
    psx::compat::MemorySet(data.data() + ((slot + 1) * kMemCardBlockSize), 0, kMemCardBlockSize);
    u32 state = kBlockStateInUseMid;
    if (idx == 0) {
        state = kBlockStateInUseFirst;
    } else if (idx + 1 == blocks) {
        state = kBlockStateInUseLast;
    }
    const u16 next = idx + 1 == blocks ? kNextBlockEnd : static_cast<u16>(next_slot);
    const u32 size = idx == 0 ? static_cast<u32>(blocks * kMemCardBlockSize) : 0U;
    const std::string_view slot_name =
        idx == 0 ? name.substr(0, std::min(name.size(), kDirNameCapacity)) : std::string_view{};
    WriteDirFrame(FramePtr(data, slot + 1), state, size, next, slot_name);
}

int AllocateFile(std::span<u8> data, bool& dirty, std::string_view name, usize blocks) {
    if (name.empty() || blocks == 0 || blocks > kMemCardSlotCount) {
        return -1;
    }
    std::array<int, kMemCardSlotCount> free_slots{};
    usize found = 0;
    for (usize slot = 0; slot < kMemCardSlotCount && found < blocks; ++slot) {
        if ((psx::compat::ReadLe32(FramePtr(data, slot + 1)) & kBlockStateMask) == kBlockStateFree) {
            free_slots[found++] = static_cast<int>(slot);
        }
    }
    if (found < blocks) {
        return -1;
    }
    for (usize i = 0; i < blocks; ++i) {
        const int next_slot = i + 1 < blocks ? free_slots[i + 1] : -1;
        InitAllocatedSlot(data, static_cast<usize>(free_slots[i]), i, blocks, next_slot, name);
    }
    dirty = true;
    return free_slots[0];
}

usize EraseFile(std::span<u8> data, bool& dirty, int first_slot) {
    std::array<int, kMemCardSlotCount> chain{};
    const usize count = CollectBlockChain(data, first_slot, chain);
    for (usize i = 0; i < count; ++i) {
        WriteDirFrame(FramePtr(data, static_cast<usize>(chain[i]) + 1), kBlockStateFree, 0U, kNextBlockEnd);
    }
    dirty = true;
    return count;
}

bool ValidateChan(i32 chan) {
    const auto card_no = static_cast<u32>(chan & kChanCardMask);
    const auto port_no = static_cast<u32>(chan >> kChanPortShift);
    return card_no < kMaxCardsPerPort && port_no < static_cast<u32>(MemoryCards::kPortCount);
}

struct DIRENTRY* FillDirEntry(bool found, const MemCardDirEntry& src, struct DIRENTRY* dst) {
    if (!found || dst == nullptr) {
        return nullptr;
    }
    psx::compat::MemorySet(dst, 0, sizeof(*dst));
    psx::compat::MemoryCopy(dst->name, src.name.data(), std::min(sizeof(dst->name), src.name.size()));
    dst->attr = src.attr;
    dst->size = src.size;
    return dst;
}

} // namespace

std::string DiskCardStore::NormalizeCardName(int port, std::string_view name) {
    const char* fallback = port == 0 ? "card1.mcr" : "card2.mcr";
    if (name.empty() || name == "." || name == "..") {
        return fallback;
    }
    constexpr unsigned char kMinPrintableAscii = 0x20U;
    constexpr unsigned char kAsciiDel = 0x7FU;
    for (const char ch : name) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '/' || ch == '\\' || ch == ':' || byte < kMinPrintableAscii || byte == kAsciiDel) {
            return fallback;
        }
    }
    return Str(name);
}

const std::string& DiskCardStore::CardName(int port) const noexcept {
    return m_card_names[static_cast<usize>(port == 0 ? 0 : 1)];
}

void DiskCardStore::SetCardName(int port, std::string_view name) {
    if (!ValidPort(port)) {
        return;
    }
    const auto idx = static_cast<usize>(port);
    m_card_names[idx] = NormalizeCardName(port, name);
    m_card_paths[idx].clear();
}

namespace {

bool IsAbsPath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path.front() == '/' || path.front() == '\\') return true;
    return path.size() >= 2u && path[1] == ':';
}

Str JoinPath(StrView dir, StrView leaf) {
    if (dir.empty()) return Str(leaf);
    if (leaf.empty()) return Str(dir);
    Str out(dir);
    if (out.back() != '/' && out.back() != '\\') out.push_back('/');
    out.append(leaf);
    return out;
}

Str ParentPath(StrView path) {
    while (path.size() > 1u && (path.back() == '/' || path.back() == '\\')) path.remove_suffix(1u);
    const usize slash = path.find_last_of("/\\");
    if (slash == StrView::npos) return {};
    return slash == 0u ? Str("/") : Str(path.substr(0u, slash));
}

bool MakeDirsRecursive(StrView dir) {
#if !defined(_WIN32)
    constexpr mode_t kSaveDirMode = S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;
#endif
    if (dir.empty()) return true;
    Str cur;
    cur.reserve(dir.size());
    for (usize i = 0u; i < dir.size(); ++i) {
        const char ch = dir[i];
        cur.push_back(ch);
        if ((ch == '/' || ch == '\\') && i > 0u) {
#if defined(_WIN32)
            (void)::_mkdir(cur.c_str());
#else
            (void)::mkdir(cur.c_str(), kSaveDirMode);
#endif
        }
    }
#if defined(_WIN32)
    (void)::_mkdir(cur.c_str());
    struct _stat64 st{};
    return ::_stat64(cur.c_str(), &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
    (void)::mkdir(cur.c_str(), kSaveDirMode);
    struct stat st{};
    return ::stat(cur.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool FileExists(const Str& path) noexcept {
    if (path.empty()) return false;
#if defined(_WIN32)
    struct _stat64 st{};
    return ::_stat64(path.c_str(), &st) == 0;
#else
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0;
#endif
}

bool ReadCardFile(const Str& path, std::vector<u8>& out) {
#if defined(_WIN32)
    const int fd = ::_open(path.c_str(), _O_RDONLY | _O_BINARY);
#else
    const int fd = ::open(path.c_str(), O_RDONLY);
#endif
    if (fd < 0) return false;
    out.resize(kMemCardSize);
    usize total = 0u;
    while (total < kMemCardSize) {
#if defined(_WIN32)
        const int n = ::_read(fd, out.data() + total, static_cast<unsigned>(kMemCardSize - total));
#else
        const isize n = ::read(fd, out.data() + total, kMemCardSize - total);
#endif
        if (n <= 0) break;
        total += static_cast<usize>(n);
    }
#if defined(_WIN32)
    ::_close(fd);
#else
    ::close(fd);
#endif
    out.resize(total);
    return total > 0u;
}

bool WriteCardFileAtomic(const Str& path, std::span<const u8> data) {
    const Str parent = ParentPath(path);
    if (!parent.empty()) (void)MakeDirsRecursive(parent);
    const Str tmp = path + ".tmp";
#if defined(_WIN32)
    const int fd = ::_open(tmp.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
#endif
    if (fd < 0) return false;
    usize written = 0u;
    bool ok = true;
    while (written < data.size()) {
#if defined(_WIN32)
        const int n = ::_write(fd, data.data() + written, static_cast<unsigned>(data.size() - written));
#else
        const isize n = ::write(fd, data.data() + written, data.size() - written);
#endif
        if (n <= 0) {
            ok = false;
            break;
        }
        written += static_cast<usize>(n);
    }
#if defined(_WIN32)
    ::_close(fd);
#else
    ::close(fd);
#endif
    if (!ok) {
        (void)std::remove(tmp.c_str());
        return false;
    }
#if defined(_WIN32)
    (void)std::remove(path.c_str());
#endif
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        (void)std::remove(tmp.c_str());
        return false;
    }
    return true;
}

} // namespace

void InMemoryCardStore::SetImage(i32 port, std::span<const u8> bytes) {
    if (!ValidPort(port)) return;
    auto& dst = m_images[static_cast<usize>(port)];
    dst.assign(bytes.begin(), bytes.end());
}

std::span<const u8> InMemoryCardStore::Image(i32 port) const noexcept {
    if (!ValidPort(port)) return {};
    return m_images[static_cast<usize>(port)];
}

bool InMemoryCardStore::HasImage(i32 port) const noexcept {
    return ValidPort(port) && !m_images[static_cast<usize>(port)].empty();
}

CardReadStatus InMemoryCardStore::Read(i32 port, std::vector<u8>& out) {
    if (!ValidPort(port)) return CardReadStatus::Missing;
    const auto& img = m_images[static_cast<usize>(port)];
    if (img.empty()) return CardReadStatus::Missing;
    out = img;
    return CardReadStatus::Ok;
}

bool InMemoryCardStore::Write(i32 port, std::span<const u8> data) {
    if (!ValidPort(port)) return false;
    m_images[static_cast<usize>(port)].assign(data.begin(), data.end());
    return true;
}

void DiskCardStore::SetCardPath(i32 port, StrView path) {
    if (ValidPort(port)) m_card_paths[static_cast<usize>(port)].assign(path);
}

Str DiskCardStore::CardPath(i32 port) const {
    const auto idx = static_cast<usize>(port == 0 ? 0 : 1);
    if (!m_card_paths[idx].empty()) {
        return IsAbsPath(m_card_paths[idx]) || m_save_dir.empty() ? m_card_paths[idx]
                                                                  : JoinPath(m_save_dir, m_card_paths[idx]);
    }
    return m_save_dir.empty() ? Str{} : JoinPath(m_save_dir, m_card_names[idx]);
}

void DiskCardStore::EnsureReady() {
    if (!m_save_dir.empty() && !MakeDirsRecursive(m_save_dir)) {
        psx::compat::LogWarn("memcard", R"(cannot create save directory "{}")", m_save_dir);
    }
    for (i32 port = 0; port < kMemCardPortCount; ++port) {
        if (!m_card_paths[static_cast<usize>(port)].empty()) {
            const Str parent = ParentPath(CardPath(port));
            if (!parent.empty() && !MakeDirsRecursive(parent)) {
                psx::compat::LogWarn("memcard", R"(cannot create save directory "{}")", parent);
            }
        }
    }
}

CardReadStatus DiskCardStore::Read(i32 port, std::vector<u8>& out) {
    const Str target = CardPath(port);
    if (target.empty() || !FileExists(target)) return CardReadStatus::Missing;
    if (!ReadCardFile(target, out)) {
        psx::compat::LogWarn("memcard", R"(cannot read "{}"; using a blank card)", target);
        return CardReadStatus::Error;
    }
    return CardReadStatus::Ok;
}

bool DiskCardStore::Write(i32 port, std::span<const u8> data) {
    const Str target = CardPath(port);
    if (target.empty()) return true;
    if (!WriteCardFileAtomic(target, data)) {
        psx::compat::LogWarn("memcard", R"(cannot write "{}")", target);
        return false;
    }
    return true;
}

void MemoryCards::CloseFiles(int port_filter) noexcept {
    for (OpenFile& file : m_files) {
        if (port_filter < 0 || (file.in_use && file.port == port_filter)) {
            file = OpenFile{};
        }
    }
}

bool MemoryCards::PersistCard(int port) {
    CardImage& card = m_cards[static_cast<usize>(port)];
    if (m_store != nullptr && !m_store->Write(port, card.data)) {
        return false;
    }
    card.dirty = false;
    return true;
}

bool MemoryCards::TryLoadCardFromStore(int port, CardImage& card, bool& card_exists) const {
    card_exists = false;
    std::vector<u8> bytes;
    const CardReadStatus status = m_store != nullptr ? m_store->Read(port, bytes) : CardReadStatus::Missing;
    if (status == CardReadStatus::Missing) {
        return false;
    }
    card_exists = true;
    if (status != CardReadStatus::Ok) {
        return false;
    }
    if (bytes.size() != card.data.size()) {
        psx::compat::LogWarn("memcard", "card {} has unexpected size {} (expected {}); using a blank card", port + 1,
                             bytes.size(), card.data.size());
        return false;
    }
    psx::compat::MemoryCopy(card.data.data(), bytes.data(), card.data.size());
    if (!VerifyHeader(card.data)) {
        psx::compat::LogWarn("memcard", "card {} has an invalid header; using a blank card", port + 1);
        return false;
    }
    card.loaded = true;
    card.dirty = false;
    return true;
}

void MemoryCards::EnsureCardLoaded(int port) {
    CardImage& card = m_cards[static_cast<usize>(port)];
    if (card.loaded) {
        return;
    }
    bool card_exists = false;
    if (TryLoadCardFromStore(port, card, card_exists)) {
        return;
    }
    FormatBlankMemCard(card.data);
    card.loaded = true;
    card.dirty = false;
    if (m_store != nullptr && !card_exists) {
        (void)PersistCard(port);
    }
}

MemoryCards::OpenFile* MemoryCards::LookupFd(int fd) {
    const int index = fd - kCardFdBase;
    if (index < 0 || index >= kMaxOpenFiles) {
        return nullptr;
    }
    OpenFile& file = m_files[static_cast<usize>(index)];
    return file.in_use ? &file : nullptr;
}

int MemoryCards::AllocFdSlot(int port, int first_slot, u32 size, int flags) {
    for (int i = 0; i < kMaxOpenFiles; ++i) {
        OpenFile& slot = m_files[static_cast<usize>(i)];
        if (!slot.in_use) {
            slot = OpenFile{true, port, first_slot, size, 0, flags};
            return kCardFdBase + i;
        }
    }
    return -1;
}

void MemoryCards::RaiseEvent(u32 desc, u32 spec) const {
    if (m_event_sink != nullptr) {
        m_event_sink->Raise(desc, spec);
        return;
    }
    PsxBackend_KernelRaise(desc, spec);
}

void MemoryCards::PaceVBlanks(int vblanks) {
    if (vblanks <= 0) {
        return;
    }
    m_paced_vblanks += static_cast<u64>(vblanks);
    if (!IsInGameFiber()) {
        return;
    }
    for (int i = 0; i < vblanks; ++i) {
        YieldOneVBlank();
    }
}

i32 MemoryCards::RaiseCardOp(u32 sw_desc, i32 chan, int vblanks) {
    if (!ValidateChan(chan)) {
        return 0;
    }
    m_last_chan = chan;
    PaceVBlanks(vblanks);
    u32 spec = (chan & kChanCardMask) != 0 ? EvSpTIMOUT : EvSpIOE;
    if ((chan & kChanCardMask) == 0) {
        const int port = static_cast<int>(chan >> kChanPortShift);
        CardImage& card = m_cards[static_cast<usize>(port)];
        if (m_suppress_new) {
            m_suppress_new = false;
            card.unconfirmed = false;
        } else if (card.unconfirmed) {
            spec = EvSpNEW;
            if (sw_desc == 0U) {
                card.unconfirmed = false;
            }
        }
    }
    if (sw_desc != 0) {
        RaiseEvent(sw_desc, spec);
    }
    RaiseEvent(HwCARD, spec);
    return 1;
}

i32 MemoryCards::TransferCardSector(i32 chan, i32 block, u8* buf, bool is_write) {
    if (!ValidateChan(chan) || block < 0 || std::cmp_greater_equal(block, kMemCardFrameCount)) {
        return 0;
    }
    if ((chan & kChanCardMask) == 0 && buf != nullptr) {
        const int port = static_cast<int>(chan >> kChanPortShift);
        EnsureCardLoaded(port);
        CardImage& card = m_cards[static_cast<usize>(port)];
        u8* frame = FramePtr(std::span<u8>(card.data), static_cast<usize>(block));
        if (is_write) {
            psx::compat::MemoryCopy(frame, buf, kMemCardFrameSize);
            card.dirty = true;
            PersistCard(port);
        } else {
            psx::compat::MemoryCopy(buf, frame, kMemCardFrameSize);
        }
    }
    return RaiseCardOp(0, chan, is_write ? kMemCardWriteFrameVBlanks : kMemCardReadFrameVBlanks);
}

bool MemoryCards::AdvanceSearch(MemCardDirEntry& out_entry) {
    if (!m_search.active) {
        return false;
    }
    EnsureCardLoaded(m_search.port);
    const auto data = std::span<const u8>(m_cards[static_cast<usize>(m_search.port)].data);
    while (std::cmp_less(m_search.next_slot, kMemCardSlotCount)) {
        const int slot = m_search.next_slot++;
        const u8* entry = FramePtr(data, static_cast<usize>(slot) + 1);
        if (psx::compat::ReadLe32(entry) != kBlockStateInUseFirst) {
            continue;
        }
        const std::string_view name = SlotName(entry);
        if (!WildcardMatch(m_search.pattern, name)) {
            continue;
        }
        out_entry = MemCardDirEntry{};
        psx::compat::MemoryCopy(out_entry.name.data(), name.data(), std::min(name.size(), kDirNameCapacity));
        out_entry.attr = static_cast<i32>(kBlockStateInUseFirst);
        out_entry.size = static_cast<i32>(psx::compat::ReadLe32(entry + kDirSizeOffset));
        return true;
    }
    m_search.active = false;
    return false;
}

int MemoryCards::CreateCardFile(CardImage& card, int port, int existing_slot, std::string_view name, int flag) {
    const auto requested = static_cast<usize>((static_cast<unsigned>(flag) >> kBlockCountShift) & kBlockCountMask);
    const usize blocks = requested == 0 ? 1U : requested;
    if (blocks > kMemCardSlotCount) {
        return -1;
    }
    usize available = 0U;
    for (usize s = 0; s < kMemCardSlotCount; ++s) {
        if ((psx::compat::ReadLe32(FramePtr(std::span<const u8>(card.data), s + 1)) & kBlockStateMask) ==
            kBlockStateFree) {
            ++available;
        }
    }
    usize dir_writes = 0;
    if (existing_slot >= 0) {
        if ((flag & kFlagTrunc) == 0) {
            return -1;
        }
        std::array<int, kMemCardSlotCount> chain{};
        const usize existing_blocks = CollectBlockChain(card.data, existing_slot, chain);
        if (available + existing_blocks < blocks) {
            return -1;
        }
        dir_writes += EraseFile(card.data, card.dirty, existing_slot);
    } else if (available < blocks) {
        return -1;
    }
    const int slot = AllocateFile(card.data, card.dirty, name, blocks);
    if (slot >= 0) {
        dir_writes += blocks;
        PersistCard(port);
    }
    PaceVBlanks(static_cast<int>(dir_writes) * kMemCardWriteFrameVBlanks);
    return slot;
}

bool MemoryCards::StoreWrite(int port, std::span<const int> chain, usize start, std::span<const u8> bytes) {
    CardImage& card = m_cards[static_cast<usize>(port)];
    std::vector<u8> previous(bytes.size());
    const bool was_dirty = card.dirty;
    ReadChain(card.data, chain, start, previous);
    WriteChain(card.data, chain, start, bytes);
    card.dirty = true;
    if (PersistCard(port)) {
        return true;
    }
    WriteChain(card.data, chain, start, previous);
    card.dirty = was_dirty;
    return false;
}

i32 MemoryCards::FinishTransfer(bool is_async, i32 result) const {
    if (is_async) {
        RaiseEvent(SwCARD, result < 0 ? EvSpERROR : EvSpIOE);
    }
    return result;
}

i32 MemoryCards::TransferCardFd(int fd, void* buf, usize count, bool is_write) {
    OpenFile* file = LookupFd(fd);
    if (file == nullptr || buf == nullptr) {
        return -1;
    }
    EnsureCardLoaded(file->port);
    CardImage& card = m_cards[static_cast<usize>(file->port)];
    std::array<int, kMemCardSlotCount> chain{};
    const usize chain_len = CollectBlockChain(card.data, file->first_slot, chain);
    const usize max_bytes = std::min<usize>(file->size, chain_len * kMemCardBlockSize);
    const u32 start = file->offset;
    const usize length = std::min(count, max_bytes - std::min<usize>(start, max_bytes));
    const bool is_async = (file->flags & kFlagAsync) != 0;
    // A write is all or nothing: the game treats any count but -1 as a complete save.
    if (is_write && length < count) {
        return FinishTransfer(is_async, -1);
    }
    auto* bytes_buf = static_cast<u8*>(buf);
    bool persisted = true;
    if (is_write && length > 0) {
        persisted = StoreWrite(file->port, chain, start, {bytes_buf, length});
    } else if (!is_write) {
        ReadChain(card.data, chain, start, {bytes_buf, length});
    }
    if (persisted) {
        file->offset = start + static_cast<u32>(length);
    }
    const usize frames = (length + kMemCardFrameSize - 1U) / kMemCardFrameSize;
    PaceVBlanks(static_cast<int>(frames) * (is_write ? kMemCardWriteFrameVBlanks : kMemCardReadFrameVBlanks));
    return FinishTransfer(is_async, persisted ? static_cast<i32>(length) : -1);
}

void MemoryCards::Configure(StrView save_dir) {
    FlushDirty();
    m_disk_store.SetSaveDir(save_dir);
    LoadStore(m_disk_store.Active() ? static_cast<ICardStore*>(&m_disk_store) : nullptr);
}

void MemoryCards::SetStore(ICardStore* store) {
    FlushDirty();
    LoadStore(store);
}

void MemoryCards::SetCardName(int port, std::string_view name) {
    if (!ValidPort(port)) {
        return;
    }
    if (m_store == &m_disk_store && !m_disk_store.HasExplicitPath(port) &&
        m_disk_store.CardName(port) == DiskCardStore::NormalizeCardName(port, name)) {
        return;
    }
    m_disk_store.SetCardName(port, name);
    ReloadCard(port);
}

void MemoryCards::SetCardPath(i32 port, StrView path) {
    m_disk_store.SetCardPath(port, path);
    if (m_store == nullptr && m_disk_store.Active()) {
        m_store = &m_disk_store;
    }
    if (m_store == &m_disk_store) {
        m_disk_store.EnsureReady();
    }
    ReloadCard(port);
}

void MemoryCards::ReloadCard(int port) {
    if (!ValidPort(port)) {
        return;
    }
    CardImage& card = m_cards[static_cast<usize>(port)];
    if (card.loaded && card.dirty) {
        (void)PersistCard(port);
    }
    CloseFiles(port);
    if (m_search.active && m_search.port == port) {
        m_search = SearchState{};
    }
    card.loaded = false;
    card.dirty = false;
    card.unconfirmed = true;
    EnsureCardLoaded(port);
}

void MemoryCards::FlushDirty() {
    for (int port = 0; port < kPortCount; ++port) {
        CardImage& card = m_cards[static_cast<usize>(port)];
        if (card.loaded && card.dirty) {
            (void)PersistCard(port);
        }
    }
}

void MemoryCards::Reset() {
    SetStore(m_store);
}

void MemoryCards::LoadStore(ICardStore* store) {
    m_store = store;
    if (m_store != nullptr) m_store->EnsureReady();
    CloseFiles();
    m_search = SearchState{};
    m_suppress_new = false;
    for (int port = 0; port < kPortCount; ++port) {
        CardImage& card = m_cards[static_cast<usize>(port)];
        card.loaded = false;
        card.dirty = false;
        card.unconfirmed = false;
        EnsureCardLoaded(port);
    }
}

void MemoryCards::NewCard() noexcept {
    m_suppress_new = true;
}

void MemoryCards::BuInit() {
    for (int port = 0; port < kPortCount; ++port) {
        EnsureCardLoaded(port);
    }
}

std::span<const u8> MemoryCards::Data(int port) {
    if (!ValidPort(port)) {
        return {};
    }
    EnsureCardLoaded(port);
    return m_cards[static_cast<usize>(port)].data;
}

i32 MemoryCards::CardInfo(i32 chan) {
    return RaiseCardOp(SwCARD, chan, kMemCardInfoVBlanks);
}

i32 MemoryCards::CardLoad(i32 chan) {
    const int vblanks =
        (chan & kChanCardMask) == 0 ? (kMemCardLoadFrames * kMemCardReadFrameVBlanks) : kMemCardInfoVBlanks;
    return RaiseCardOp(SwCARD, chan, vblanks);
}

i32 MemoryCards::ReadSector(i32 chan, i32 block, u8* buf) {
    return TransferCardSector(chan, block, buf, false);
}

i32 MemoryCards::WriteSector(i32 chan, i32 block, const u8* buf) {
    return TransferCardSector(chan, block, const_cast<u8*>(buf), true);
}

i32 MemoryCards::WriteSectorVerified(i32 chan, i32 block, u8* buf) {
    if (!ValidateChan(chan) || (chan & kChanCardMask) != 0 || buf == nullptr) {
        return 0;
    }
    UpdateFrameChecksum(buf);
    std::array<u8, kMemCardFrameSize> verify{};
    if (WriteSector(chan, block, buf) != 1 || ReadSector(chan, block, verify.data()) != 1) {
        return 0;
    }
    return std::memcmp(buf, verify.data(), kMemCardFrameSize) == 0 ? 1 : 0;
}

bool MemoryCards::FirstFile(const char* dir_path, MemCardDirEntry& out_entry) {
    const auto parsed = dir_path != nullptr ? ParseBuPath(dir_path, true) : std::optional<ParsedPath>{};
    if (!parsed) {
        return false;
    }
    m_search = SearchState{true, parsed->port, 0, std::string(parsed->name)};
    return AdvanceSearch(out_entry);
}

bool MemoryCards::NextFile(MemCardDirEntry& out_entry) {
    return AdvanceSearch(out_entry);
}

i32 MemoryCards::Erase(const char* path) {
    const auto parsed = path != nullptr ? ParseBuPath(path, false) : std::optional<ParsedPath>{};
    if (!parsed || parsed->name.empty()) {
        return 0;
    }
    EnsureCardLoaded(parsed->port);
    CardImage& card = m_cards[static_cast<usize>(parsed->port)];
    const std::string_view name = parsed->name.substr(0, std::min(parsed->name.size(), kDirNameCapacity));
    const int slot = FindFileSlot(card.data, name);
    if (slot < 0) {
        return 0;
    }
    for (OpenFile& file : m_files) {
        if (file.in_use && file.port == parsed->port && file.first_slot == slot) {
            file = OpenFile{};
        }
    }
    const usize freed = EraseFile(card.data, card.dirty, slot);
    PersistCard(parsed->port);
    PaceVBlanks(static_cast<int>(freed) * kMemCardWriteFrameVBlanks);
    return 1;
}

i32 MemoryCards::Format(const char* fs) {
    const auto parsed = fs != nullptr ? ParseBuPath(fs, true) : std::optional<ParsedPath>{};
    if (!parsed || !parsed->name.empty()) {
        return 0;
    }
    CloseFiles(parsed->port);
    if (m_search.active && m_search.port == parsed->port) {
        m_search = SearchState{};
    }
    CardImage& card = m_cards[static_cast<usize>(parsed->port)];
    FormatBlankMemCard(card.data);
    card.loaded = true;
    card.dirty = true;
    card.unconfirmed = false;
    PersistCard(parsed->port);
    PaceVBlanks(kMemCardFormatFrames * kMemCardWriteFrameVBlanks);
    return 1;
}

int MemoryCards::Open(const char* devname, int flag) {
    const auto parsed = devname != nullptr ? ParseBuPath(devname, false) : std::optional<ParsedPath>{};
    if (!parsed || parsed->name.empty()) {
        return -1;
    }
    EnsureCardLoaded(parsed->port);
    CardImage& card = m_cards[static_cast<usize>(parsed->port)];
    const std::string_view name = parsed->name.substr(0, std::min(parsed->name.size(), kDirNameCapacity));
    int slot = FindFileSlot(card.data, name);
    if ((flag & kFlagCreat) != 0) {
        slot = CreateCardFile(card, parsed->port, slot, name, flag);
    }
    if (slot < 0) {
        return -1;
    }
    const u32 size =
        psx::compat::ReadLe32(FramePtr(std::span<const u8>(card.data), static_cast<usize>(slot) + 1) + kDirSizeOffset);
    return AllocFdSlot(parsed->port, slot, size, flag);
}

i32 MemoryCards::Read(int fd, void* buf, usize count) {
    return TransferCardFd(fd, buf, count, false);
}

i32 MemoryCards::Write(int fd, const void* buf, usize count) {
    return TransferCardFd(fd, const_cast<void*>(buf), count, true);
}

int MemoryCards::Close(int fd) {
    OpenFile* file = LookupFd(fd);
    if (file == nullptr) {
        return -1;
    }
    if (m_cards[static_cast<usize>(file->port)].dirty) {
        PersistCard(file->port);
    }
    *file = OpenFile{};
    return 0;
}

u32 MemoryCards::Lseek(int fd, u32 offset, int flag) {
    constexpr u32 kSeekError = ~u32{0U};
    OpenFile* file = LookupFd(fd);
    if (file == nullptr) {
        return kSeekError;
    }
    EnsureCardLoaded(file->port);
    std::array<int, kMemCardSlotCount> chain{};
    const usize chain_len = CollectBlockChain(m_cards[static_cast<usize>(file->port)].data, file->first_slot, chain);
    const usize max_bytes = std::min<usize>(file->size, chain_len * kMemCardBlockSize);
    const auto signed_offset = static_cast<i32>(offset);
    i64 target = -1;
    if (flag == SEEK_SET) {
        target = static_cast<i64>(offset);
    } else if (flag == SEEK_CUR) {
        target = static_cast<i64>(file->offset) + signed_offset;
    } else if (flag == SEEK_END) {
        target = static_cast<i64>(max_bytes) + signed_offset;
    }
    if (target < 0 || std::cmp_greater(target, max_bytes)) {
        return kSeekError;
    }
    file->offset = static_cast<u32>(target);
    return file->offset;
}

bool MemoryCards::CaptureSnapshot(std::vector<u8>& out) {
    out.resize(SnapshotSize());
    for (int port = 0; port < kPortCount; ++port) {
        EnsureCardLoaded(port);
        psx::compat::MemoryCopy(out.data() + (static_cast<usize>(port) * kMemCardSize),
                                m_cards[static_cast<usize>(port)].data.data(), kMemCardSize);
    }
    return ValidateSnapshot(out);
}

bool MemoryCards::ValidateSnapshot(std::span<const u8> data) noexcept {
    if (data.size() != SnapshotSize()) {
        return false;
    }
    for (int port = 0; port < kPortCount; ++port) {
        const auto card_slice = data.subspan(static_cast<usize>(port) * kMemCardSize, kMemCardSize);
        if (!VerifyHeader(card_slice)) {
            return false;
        }
    }
    return true;
}

bool MemoryCards::RestoreSnapshot(std::span<const u8> data) {
    if (!ValidateSnapshot(data)) {
        return false;
    }
    FlushDirty();
    CloseFiles();
    m_search = SearchState{};
    m_suppress_new = false;
    for (int port = 0; port < kPortCount; ++port) {
        auto& card = m_cards[static_cast<usize>(port)];
        psx::compat::MemoryCopy(card.data.data(), data.data() + (static_cast<usize>(port) * kMemCardSize),
                                kMemCardSize);
        card.loaded = true;
        card.dirty = false;
        card.unconfirmed = false;
    }
    return true;
}

Str ResolveSaveDir(StrView settings_dir, bool headless, StrView cli_override) {
    if (!cli_override.empty()) return Str(cli_override);
    if (const char* env_dir = std::getenv("BOF3_SAVE_DIR"); env_dir != nullptr && env_dir[0] != '\0') {
        return {env_dir};
    }
    return (headless || settings_dir.empty()) ? Str{} : JoinPath(settings_dir, "saves");
}

void ConfigureMemCards(StrView save_dir) {
    ActiveConsole()->memcards.Configure(save_dir);
}

void SetMemCardStore(ICardStore* store) {
    if (store != nullptr || HasActiveConsole()) {
        ActiveConsole()->memcards.SetStore(store);
    }
}

void SetMemCardName(int port, std::string_view name) {
    if (HasActiveConsole()) {
        ActiveConsole()->memcards.SetCardName(port, name);
    }
}

void SetMemCardPath(i32 port, StrView path) {
    ActiveConsole()->memcards.SetCardPath(port, path);
}

} // namespace psx

// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void _bu_init(void) {
    psx::ActiveConsole()->memcards.BuInit();
}

i32 _card_auto(i32 val) {
    return val;
}

i32 _card_info(i32 chan) {
    return psx::ActiveConsole()->memcards.CardInfo(chan);
}

i32 _card_load(i32 chan) {
    return psx::ActiveConsole()->memcards.CardLoad(chan);
}

void _new_card(void) {
    psx::ActiveConsole()->memcards.NewCard();
}

i32 _card_status([[maybe_unused]] i32 drv) {
    return 1;
}

i32 _card_wait([[maybe_unused]] i32 drv) {
    return 1;
}

u32 _card_chan(void) {
    return psx::ActiveConsole()->memcards.LastChan();
}

void InitCARD2([[maybe_unused]] psx_long_t val) {}

void StartCARD2(void) {}

void StopCARD2(void) {}

void _ExitCard(void) {}

i32 _card_write(i32 chan, i32 block, unsigned char* buf) {
    return psx::ActiveConsole()->memcards.WriteSector(chan, block, buf);
}

i32 _card_read(i32 chan, i32 block, unsigned char* buf) {
    return psx::ActiveConsole()->memcards.ReadSector(chan, block, buf);
}

i32 _card_sector_write(i32 chan, i32 block, unsigned char* buf) {
    return psx::ActiveConsole()->memcards.WriteSectorVerified(chan, block, buf);
}

struct DIRENTRY* my_firstfile(const char* dir_path, struct DIRENTRY* first_entry) {
    psx::MemCardDirEntry entry{};
    return psx::FillDirEntry(first_entry != nullptr && psx::ActiveConsole()->memcards.FirstFile(dir_path, entry), entry,
                             first_entry);
}

struct DIRENTRY* my_nextfile(struct DIRENTRY* out_entry) {
    psx::MemCardDirEntry entry{};
    return psx::FillDirEntry(out_entry != nullptr && psx::ActiveConsole()->memcards.NextFile(entry), entry, out_entry);
}

psx_long_t my_erase(char* path) {
    return psx::ActiveConsole()->memcards.Erase(path);
}

psx_long_t my_format(char* fs) {
    return psx::ActiveConsole()->memcards.Format(fs);
}

int PsxBackend_Open(const char* devname, int flag PSYQ_OPEN_EXTRA_ARGS) {
    return psx::ActiveConsole()->memcards.Open(devname, flag);
}

psx_io_read_ret_t PsxBackend_Read(psx_io_read_fd_t fd, void* buf, psx_io_read_count_t n) {
    if constexpr (std::is_signed_v<psx_io_read_count_t>) {
        // cmp_less keeps MinGW GCC from warning that an unsigned n is never below zero.
        if (std::cmp_less(n, 0)) {
            return -1;
        }
    }
    return static_cast<psx_io_read_ret_t>(
        psx::ActiveConsole()->memcards.Read(static_cast<int>(fd), buf, static_cast<usize>(n)));
}

int PsxBackend_Write(int fd, psx_io_write_buf_t buf, psx_io_write_count_t n) {
    if constexpr (std::is_signed_v<psx_io_write_count_t>) {
        if (std::cmp_less(n, 0)) {
            return -1;
        }
    }
    return static_cast<int>(psx::ActiveConsole()->memcards.Write(fd, buf, static_cast<usize>(n)));
}

int PsxBackend_Close(int fd) {
    return psx::ActiveConsole()->memcards.Close(fd);
}

unsigned long PsxBackend_Lseek(int fd, unsigned int offset, int flag) {
    return psx::ActiveConsole()->memcards.Lseek(fd, offset, flag);
}

long PsxBackend_Ioctl([[maybe_unused]] int fd, [[maybe_unused]] int com, [[maybe_unused]] int arg) {
    return -1;
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
