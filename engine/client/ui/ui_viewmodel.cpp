#include <engine/client/ui/ui_viewmodel.hpp>

#include <charconv>
#include <cmath>

namespace client::ui {

bool ViewModelValue::operator==(const ViewModelValue& other) const noexcept {
    if (kind != other.kind) return false;
    switch (kind) {
    case ViewModelValueKind::Bool:
        return flag == other.flag;
    case ViewModelValueKind::Int:
        return integer == other.integer;
    case ViewModelValueKind::Float:
        return number == other.number;
    case ViewModelValueKind::Text:
        return text == other.text;
    }
    return false;
}

core::Str ViewModelValue::ToString() const {
    switch (kind) {
    case ViewModelValueKind::Bool:
        return flag ? core::Str{"1"} : core::Str{"0"};
    case ViewModelValueKind::Int:
        return core::IntToStr(integer);
    case ViewModelValueKind::Float: {
        core::Str out;
        core::AppendFloat(out, number);
        return out;
    }
    case ViewModelValueKind::Text:
        return text;
    }
    return {};
}

ViewModelNode& ViewModelNode::Field(core::StrView name, bool* created) {
    auto it = fields.find(name);
    if (it == fields.end()) {
        it = fields.emplace(core::Str{name}, std::make_unique<ViewModelNode>()).first;
        if (created != nullptr) *created = true;
    }
    return *it->second;
}

const ViewModelNode* ViewModelNode::FindField(core::StrView name) const noexcept {
    const auto it = fields.find(name);
    return it != fields.end() ? it->second.get() : nullptr;
}

bool ViewModelNode::Assign(core::StrView path, const ViewModelValue& val) {
    ViewModelNode* node = this;
    bool grew = false;
    while (!path.empty()) {
        if (path == ".size") {
            core::usize count = 0u;
            if (val.kind == ViewModelValueKind::Int) {
                if (val.integer < 0) return false;
                count = static_cast<core::usize>(val.integer);
            } else {
                const core::Str text = val.ToString();
                const char* end = text.data() + text.size();
                const auto parsed = std::from_chars(text.data(), end, count);
                if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
            }
            if (count == node->rows.size()) return grew;
            node->rows.resize(count);
            return true;
        }
        if (path.front() == '.') {
            path.remove_prefix(1u);
            const core::usize stop = path.find_first_of(".[");
            const core::StrView field = path.substr(0u, stop);
            if (field.empty()) return false;
            node = &node->Field(field, &grew);
            path.remove_prefix(field.size());
            continue;
        }
        if (path.front() != '[') return false;
        core::usize index = 0u;
        const char* end = path.data() + path.size();
        const auto parsed = std::from_chars(path.data() + 1u, end, index);
        if (parsed.ec != std::errc{} || parsed.ptr == end || *parsed.ptr != ']') return false;
        constexpr core::usize kMaxAutoGrowIndex = 4096u;
        if (index >= kMaxAutoGrowIndex) return false;
        if (index >= node->rows.size()) {
            node->rows.resize(index + 1u);
            grew = true;
        }
        node = &node->rows[index];
        path = core::StrView{parsed.ptr + 1u, static_cast<core::usize>(end - (parsed.ptr + 1u))};
    }
    if (val.kind == ViewModelValueKind::Float && !std::isfinite(val.number)) return grew;
    if (node->value == val) return grew;
    node->value = val;
    return true;
}

bool ViewModelStore::Set(core::StrView key, const ViewModelValue& value) {
    if (key.empty()) return false;
    const core::usize sep = key.find_first_of(".[");
    const core::StrView root = key.substr(0u, sep);
    if (root.empty()) return false;
    bool added = false;
    ViewModelNode& node = m_root.Field(root, &added);
    const bool changed = node.Assign(key.substr(root.size()), value) || added;
    if (!changed) return false;
    m_dirty_roots.insert(core::Str{root});
    ++m_generation;
    return true;
}

bool ViewModelStore::SetBool(core::StrView key, bool value) {
    return Set(key, ViewModelValue::Bool(value));
}

bool ViewModelStore::SetInt(core::StrView key, core::i64 value) {
    return Set(key, ViewModelValue::Int(value));
}

bool ViewModelStore::SetFloat(core::StrView key, core::f64 value) {
    return Set(key, ViewModelValue::Float(value));
}

bool ViewModelStore::SetText(core::StrView key, core::StrView value) {
    return Set(key, ViewModelValue::Text(value));
}

bool ViewModelStore::ResizeList(core::StrView list_path, core::usize size) {
    if (list_path.empty()) return false;
    return Set(core::Str{list_path} + ".size", ViewModelValue::Int(static_cast<core::i64>(size)));
}

const ViewModelNode* ViewModelStore::RootField(core::StrView root) const noexcept {
    return m_root.FindField(root);
}

ViewModelNode* ViewModelStore::RootFieldMutable(core::StrView root) noexcept {
    const auto it = m_root.fields.find(root);
    return it != m_root.fields.end() ? it->second.get() : nullptr;
}

std::vector<core::Str> ViewModelStore::ConsumeDirtyRoots() {
    std::vector<core::Str> out;
    out.reserve(m_dirty_roots.size());
    for (const core::Str& name : m_dirty_roots) out.push_back(name);
    m_dirty_roots.clear();
    return out;
}

void ViewModelStore::Clear() noexcept {
    m_root = {};
    m_dirty_roots.clear();
    ++m_generation;
}

} // namespace client::ui
