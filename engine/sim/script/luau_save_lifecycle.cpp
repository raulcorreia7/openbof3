#include <engine/core/bytes.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <span>

namespace sim {

LuauHost::Impl::ModRuntime& LuauHost::Impl::EnsureModRuntime(StrView mod_id) {
    if (const auto it = mods.find(mod_id); it != mods.end()) return it->second;
    return mods.try_emplace(Str(mod_id), ModRuntime{}).first->second;
}

lua_State* LuauHost::Impl::EnsureModVm(StrView mod_id) {
    auto& rt = EnsureModRuntime(mod_id);
    if (rt.vm && rt.vm->thread_l != nullptr) return rt.vm->thread_l;

    auto vm = std::make_unique<ModVm>();
    vm->quota.quotas = quotas;
    vm->mod_id = Str(mod_id);
    vm->root_l = luau_sandbox::CreateSandboxedState(vm->quota, &internal::LuauSafeRequire, this);
    if (vm->root_l == nullptr) return nullptr;

    RegisterLuauModBridge(vm->root_l, this);
    RegisterLuauCallbacks(vm->root_l, this);
    if (has_rng_seed) {
        luau_sandbox::SeedStateRng(vm->root_l, DerivedRngSeed(mod_id));
    }
    vm->thread_l = luau_sandbox::CreateSandboxedThread(vm->root_l, vm->quota, vm->thread_ref);
    if (vm->thread_l == nullptr) return nullptr;

    lua_State* th = vm->thread_l;
    lua_newtable(th);
    rt.storage_ref = lua_ref(th, -1);
    lua_setglobal(th, "storage");

    rt.vm = std::move(vm);
    LoadModSaveFromWorld(mod_id, rt);
    AttachHostTables(th);
    return th;
}

void LuauHost::Impl::SetStorageReadOnly(lua_State* th, int storage_ref, bool readonly) const {
    if (!th || storage_ref == LUA_NOREF) return;
    lua_getref(th, storage_ref);
    if (lua_istable(th, -1)) {
        ankerl::unordered_dense::set<const void*> seen;
        internal::SetTableReadOnlyRecursive(th, lua_gettop(th), readonly, seen);
    }
    lua_pop(th, 1);
}

void LuauHost::Impl::LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt) {
    rt.save_dirty = false;
    rt.has_structured_storage = false;
    rt.save_kv.clear();
    lua_State* th = rt.vm ? rt.vm->thread_l : nullptr;
    if (th && rt.storage_ref != LUA_NOREF) {
        lua_getref(th, rt.storage_ref);
        if (lua_istable(th, -1)) internal::ClearLuaTable(th, lua_gettop(th));
        lua_pop(th, 1);
    }
    Opt<ByteSpan> blob;
    if (pending) {
        if (pending->restored) blob = pending->restored->get(mod_id);
        if (!blob) blob = pending->staged_saves.get(mod_id);
    }
    if (!blob) blob = world.ModSaves().get(mod_id);
    if (!blob || blob->empty()) {
        rt.save_valid = true;
        return;
    }
    if (blob->size() >= sizeof(u32) && core::ReadLe<u32>(*blob, 0u) == internal::kStorageMagic) {
        rt.save_valid = th != nullptr && internal::DecodeVersionedStorage(th, *blob, rt.save_kv, rt.storage_ref);
        rt.has_structured_storage = rt.save_valid;
        return;
    }
    rt.save_valid = internal::DecodeLegacyKv(*blob, rt.save_kv);
    if (rt.save_valid && th && rt.storage_ref != LUA_NOREF) {
        lua_getref(th, rt.storage_ref);
        const int tbl_idx = lua_gettop(th);
        for (const auto& [k, v] : rt.save_kv) {
            PushStrView(th, k);
            PushStrView(th, v);
            lua_rawset(th, tbl_idx);
        }
        lua_pop(th, 1);
    }
}

Expected<std::vector<core::byte>, LuauError> LuauHost::Impl::EncodeModSave(StrView /*mod_id*/,
                                                                           const ModRuntime& rt) const {
    if (!rt.save_valid) return std::unexpected(LuauError{"Cannot overwrite a malformed mod save"});
    lua_State* th = rt.vm ? rt.vm->thread_l : nullptr;
    const int storage_idx = th ? internal::PushActiveStorageTable(th, rt) : 0;
    const bool use_versioned =
        storage_idx != 0 && (rt.has_structured_storage || internal::StorageDiffersFromKv(th, storage_idx, rt.save_kv));
    if (!use_versioned) {
        if (storage_idx != 0) lua_pop(th, 1);
        if (rt.save_kv.empty()) return std::vector<core::byte>{};
        const Str encoded = internal::EncodeLegacyKv(rt.save_kv);
        const auto bytes = std::as_bytes(std::span(encoded));
        return std::vector<core::byte>(bytes.begin(), bytes.end());
    }
    std::vector<core::byte> out;
    Str err;
    const bool ok = internal::EncodeVersionedStorage(th, storage_idx, rt.save_kv, out, err);
    lua_pop(th, 1);
    if (!ok) return std::unexpected(LuauError{std::move(err)});
    return out;
}

Expected<void, LuauError> LuauHost::Impl::PersistSingleModSaveChecked(StrView mod_id, ModRuntime& rt) {
    if (!rt.save_valid) return {};
    auto encoded = EncodeModSave(mod_id, rt);
    if (!encoded) return std::unexpected(std::move(encoded.error()));
    if (encoded->empty() && !rt.has_structured_storage) return {};
    auto& saves = world.ModSaves();
    const auto existing = saves.get(mod_id);
    if (encoded->size() >= sizeof(u32) && core::ReadLe<u32>(ByteSpan{*encoded}, 0u) == internal::kStorageMagic) {
        rt.has_structured_storage = true;
    }
    rt.save_dirty = false;
    if (existing && std::ranges::equal(*existing, *encoded)) return {};
    saves.Set(mod_id, ByteSpan{*encoded});
    ++save_revision;
    return {};
}

bool LuauHost::Impl::PersistSingleModSave(StrView mod_id, ModRuntime& rt) {
    const u64 before = save_revision;
    if (!PersistSingleModSaveChecked(mod_id, rt)) return false;
    return save_revision != before;
}

void LuauHost::PersistModSaves() {
    if (m_impl->pending) return;
    for (auto& [mod_id, rt] : m_impl->mods) {
        if (!m_impl->PersistSingleModSaveChecked(mod_id, rt)) continue;
    }
}

Expected<void, LuauError> LuauHost::TryPersistModSaves() {
    if (m_impl->pending) return std::unexpected(LuauError{"Cannot persist saves during staged activation"});
    for (auto& [mod_id, rt] : m_impl->mods) {
        if (auto res = m_impl->PersistSingleModSaveChecked(mod_id, rt); !res) return res;
    }
    return {};
}

Expected<std::vector<core::byte>, LuauError> LuauHost::SerializeModStorage(StrView mod_id) const {
    const auto it = m_impl->mods.find(mod_id);
    if (it == m_impl->mods.end()) return std::vector<core::byte>{};
    return m_impl->EncodeModSave(mod_id, it->second);
}

void LuauHost::RestoreModSaves() {
    if (m_impl->pending) return;
    for (auto& [mod_id, rt] : m_impl->mods) m_impl->LoadModSaveFromWorld(mod_id, rt);
    ++m_impl->save_revision;
}

u64 LuauHost::SaveRevision() const noexcept {
    return m_impl->save_revision;
}

} // namespace sim
