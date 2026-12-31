#pragma once

// Backend-agnostic typed hierarchical ViewModel store with dirty-root coalescing
// and zero-churn no-op updates for unchanged bindings.

#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <memory>
#include <vector>

namespace client::ui {

enum class ViewModelValueKind : core::u8 {
    Bool = 0u,
    Int = 1u,
    Float = 2u,
    Text = 3u,
};

struct ViewModelValue {
    ViewModelValueKind kind = ViewModelValueKind::Text;
    bool flag = false;
    core::i64 integer = 0;
    core::f64 number = 0.0;
    core::Str text{};

    [[nodiscard]] static ViewModelValue Bool(bool v) noexcept {
        return ViewModelValue{.kind = ViewModelValueKind::Bool, .flag = v};
    }

    [[nodiscard]] static ViewModelValue Int(core::i64 v) noexcept {
        return ViewModelValue{.kind = ViewModelValueKind::Int, .integer = v};
    }

    [[nodiscard]] static ViewModelValue Float(core::f64 v) noexcept {
        return ViewModelValue{.kind = ViewModelValueKind::Float, .number = v};
    }

    [[nodiscard]] static ViewModelValue Text(core::StrView v) {
        return ViewModelValue{.kind = ViewModelValueKind::Text, .text = core::Str{v}};
    }

    [[nodiscard]] bool operator==(const ViewModelValue& other) const noexcept;
    [[nodiscard]] core::Str ToString() const;
};

struct ViewModelNode {
    ViewModelValue value{};
    core::StringMap<std::unique_ptr<ViewModelNode>> fields{};
    std::vector<ViewModelNode> rows{};

    ViewModelNode& Field(core::StrView name, bool* created = nullptr);
    [[nodiscard]] const ViewModelNode* FindField(core::StrView name) const noexcept;
    bool Assign(core::StrView path, const ViewModelValue& val);
};

class ViewModelStore {
public:
    bool Set(core::StrView key, const ViewModelValue& value);
    bool SetBool(core::StrView key, bool value);
    bool SetInt(core::StrView key, core::i64 value);
    bool SetFloat(core::StrView key, core::f64 value);
    bool SetText(core::StrView key, core::StrView value);
    bool ResizeList(core::StrView list_path, core::usize size);

    [[nodiscard]] const ViewModelNode* RootField(core::StrView root) const noexcept;
    [[nodiscard]] ViewModelNode* RootFieldMutable(core::StrView root) noexcept;
    [[nodiscard]] const core::StringMap<std::unique_ptr<ViewModelNode>>& Roots() const noexcept {
        return m_root.fields;
    }

    [[nodiscard]] std::vector<core::Str> ConsumeDirtyRoots();
    [[nodiscard]] bool HasDirtyRoots() const noexcept { return !m_dirty_roots.empty(); }
    [[nodiscard]] core::u64 Generation() const noexcept { return m_generation; }

    void Clear() noexcept;

private:
    ViewModelNode m_root{};
    core::StringSet m_dirty_roots{};
    core::u64 m_generation = 0u;
};

} // namespace client::ui
