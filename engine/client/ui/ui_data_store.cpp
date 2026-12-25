#include <engine/client/ui_document.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <utility>

namespace client {

namespace {

[[nodiscard]] StrView TrimWs(StrView s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1u);
    }
    return s;
}

[[nodiscard]] bool ParseI64(StrView s, i64& out) noexcept {
    s = TrimWs(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] bool ParseF64(StrView s, f64& out) noexcept {
    s = TrimWs(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end && std::isfinite(out);
}

[[nodiscard]] bool ValueIsTruthy(const UIDataValue& v) noexcept {
    if (std::holds_alternative<std::monostate>(v)) return false;
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* i = std::get_if<i64>(&v)) return *i != 0;
    if (const auto* f = std::get_if<f64>(&v)) return *f != 0.0;
    if (const auto* s = std::get_if<Str>(&v)) return !s->empty();
    return false;
}

[[nodiscard]] UIDataValue ParseLiteralOrLookup(const UIDataStore& store, StrView token) {
    token = TrimWs(token);
    if (token.empty() || token == "null") return std::monostate{};
    if (token == "true") return true;
    if (token == "false") return false;
    if (token.size() >= 2u &&
        ((token.front() == '"' && token.back() == '"') || (token.front() == '\'' && token.back() == '\''))) {
        return Str{token.substr(1u, token.size() - 2u)};
    }
    i64 iv = 0;
    if (ParseI64(token, iv)) return iv;
    f64 fv = 0.0;
    if (ParseF64(token, fv)) return fv;
    if (const UIDataValue* found = store.get(token)) return *found;
    return std::monostate{};
}

[[nodiscard]] Opt<f64> AsNumber(const UIDataValue& v) noexcept {
    if (const auto* i = std::get_if<i64>(&v)) return static_cast<f64>(*i);
    if (const auto* f = std::get_if<f64>(&v)) return *f;
    return std::nullopt;
}

[[nodiscard]] bool CompareEqual(const UIDataValue& a, const UIDataValue& b) noexcept {
    if (a.index() == b.index()) {
        if (std::holds_alternative<std::monostate>(a)) return true;
        if (const auto* ba = std::get_if<bool>(&a)) return *ba == *std::get_if<bool>(&b);
        if (const auto* ia = std::get_if<i64>(&a)) return *ia == *std::get_if<i64>(&b);
        if (const auto* fa = std::get_if<f64>(&a)) return *fa == *std::get_if<f64>(&b);
        if (const auto* sa = std::get_if<Str>(&a)) return *sa == *std::get_if<Str>(&b);
    }
    const auto na = AsNumber(a);
    const auto nb = AsNumber(b);
    return na.has_value() && nb.has_value() && *na == *nb;
}

[[nodiscard]] bool ApplyCmpOp(StrView op, const UIDataValue& lhs, const UIDataValue& rhs) noexcept {
    if (op == "==") return CompareEqual(lhs, rhs);
    if (op == "!=") return !CompareEqual(lhs, rhs);
    const auto nl = AsNumber(lhs);
    const auto nr = AsNumber(rhs);
    if (!nl.has_value() || !nr.has_value()) return false;
    if (op == "<") return *nl < *nr;
    if (op == "<=") return *nl <= *nr;
    if (op == ">") return *nl > *nr;
    if (op == ">=") return *nl >= *nr;
    return false;
}

[[nodiscard]] bool EvalAtom(const UIDataStore& store, StrView atom) {
    atom = TrimWs(atom);
    if (atom.empty()) return false;
    bool negate = false;
    while (!atom.empty() && atom.front() == '!') {
        negate = !negate;
        atom.remove_prefix(1u);
        atom = TrimWs(atom);
    }
    constexpr std::array<StrView, 6> kOps{"==", "!=", "<=", ">=", "<", ">"};
    for (const StrView op : kOps) {
        const usize pos = atom.find(op);
        if (pos == StrView::npos) continue;
        const UIDataValue lhs = ParseLiteralOrLookup(store, atom.substr(0u, pos));
        const UIDataValue rhs = ParseLiteralOrLookup(store, atom.substr(pos + op.size()));
        const bool res = ApplyCmpOp(op, lhs, rhs);
        return negate ? !res : res;
    }
    const bool truthy = ValueIsTruthy(ParseLiteralOrLookup(store, atom));
    return negate ? !truthy : truthy;
}

[[nodiscard]] bool EvalAndClause(const UIDataStore& store, StrView clause) {
    usize pos = 0u;
    while (pos <= clause.size()) {
        const usize next = clause.find("&&", pos);
        const StrView part = next == StrView::npos ? clause.substr(pos) : clause.substr(pos, next - pos);
        if (!EvalAtom(store, part)) return false;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return true;
}

template <class T> [[nodiscard]] Opt<T> GetTyped(const UIDataStore& store, StrView key) noexcept {
    const UIDataValue* v = store.get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* typed = std::get_if<T>(v)) return *typed;
    return std::nullopt;
}

} // namespace

struct UIDataStore::Impl {
    struct TransparentStrHash {
        using is_transparent = void;
        [[nodiscard]] usize operator()(StrView s) const noexcept { return ankerl::unordered_dense::hash<StrView>{}(s); }
        [[nodiscard]] usize operator()(const Str& s) const noexcept {
            return ankerl::unordered_dense::hash<StrView>{}(s);
        }
    };

    struct TransparentStrEqual {
        using is_transparent = void;
        [[nodiscard]] bool operator()(StrView a, StrView b) const noexcept { return a == b; }
    };

    struct ObserverEntry {
        u64 id = 0u;
        Str key;
        UIDataObserver fn;
    };

    void NotifyObservers(StrView key, const UIDataValue& value) const {
        if (observers.empty()) return;
        const auto snapshot = observers;
        for (const ObserverEntry& entry : snapshot) {
            if (entry.fn && (entry.key.empty() || entry.key == key)) {
                entry.fn(key, value);
            }
        }
    }

    ankerl::unordered_dense::map<Str, UIDataValue, TransparentStrHash, TransparentStrEqual> values;
    std::vector<ObserverEntry> observers;
    u64 next_observer_id = 1u;
    u64 revision = 0u;
};

UIDataStore::UIDataStore() : m_impl(core::MakeHeapBox<Impl>()) {}
UIDataStore::~UIDataStore() = default;
UIDataStore::UIDataStore(UIDataStore&&) noexcept = default;
UIDataStore& UIDataStore::operator=(UIDataStore&&) noexcept = default;

u64 UIDataStore::Revision() const noexcept {
    return m_impl ? m_impl->revision : 0u;
}

bool UIDataStore::Set(StrView key, UIDataValue value) {
    if (key.empty()) return false;
    auto it = m_impl->values.find(key);
    if (it != m_impl->values.end() && it->second == value) return false;
    if (it != m_impl->values.end()) {
        it->second = std::move(value);
        ++m_impl->revision;
        m_impl->NotifyObservers(key, it->second);
        return true;
    }
    auto [inserted, ok] = m_impl->values.emplace(Str{key}, std::move(value));
    (void)ok;
    ++m_impl->revision;
    m_impl->NotifyObservers(key, inserted->second);
    return true;
}

bool UIDataStore::erase(StrView key) {
    if (key.empty()) return false;
    const auto it = m_impl->values.find(key);
    if (it == m_impl->values.end()) return false;
    m_impl->values.erase(it);
    ++m_impl->revision;
    const UIDataValue empty{};
    m_impl->NotifyObservers(key, empty);
    return true;
}

const UIDataValue* UIDataStore::get(StrView key) const noexcept {
    const auto it = m_impl->values.find(key);
    return it == m_impl->values.end() ? nullptr : &it->second;
}

Opt<bool> UIDataStore::GetBool(StrView key) const noexcept {
    return GetTyped<bool>(*this, key);
}

Opt<i64> UIDataStore::GetInt(StrView key) const noexcept {
    return GetTyped<i64>(*this, key);
}

Opt<f64> UIDataStore::GetFloat(StrView key) const noexcept {
    return GetTyped<f64>(*this, key);
}

Opt<StrView> UIDataStore::GetString(StrView key) const noexcept {
    const UIDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* s = std::get_if<Str>(v)) return StrView{*s};
    return std::nullopt;
}

UIObserverHandle UIDataStore::Subscribe(StrView key, UIDataObserver observer) {
    if (!observer) return {};
    const u64 id = m_impl->next_observer_id++;
    m_impl->observers.push_back(Impl::ObserverEntry{.id = id, .key = Str{key}, .fn = std::move(observer)});
    return UIObserverHandle{.id = id};
}

bool UIDataStore::Unsubscribe(UIObserverHandle handle) {
    if (!handle.IsValid()) return false;
    const auto it =
        std::ranges::find_if(m_impl->observers, [handle](const Impl::ObserverEntry& e) { return e.id == handle.id; });
    if (it == m_impl->observers.end()) return false;
    m_impl->observers.erase(it);
    return true;
}

Str UIDataStore::FormatValue(const UIDataValue& value) {
    if (std::holds_alternative<std::monostate>(value)) return {};
    if (const auto* b = std::get_if<bool>(&value)) return *b ? Str{"true"} : Str{"false"};
    if (const auto* i = std::get_if<i64>(&value)) return std::to_string(*i);
    if (const auto* f = std::get_if<f64>(&value)) return std::to_string(*f);
    if (const auto* s = std::get_if<Str>(&value)) return *s;
    return {};
}

Str UIDataStore::Interpolate(StrView text) const {
    Str out;
    out.reserve(text.size());
    usize pos = 0u;
    while (pos < text.size()) {
        if (pos + 2u < text.size() && text[pos] == '$' && text[pos + 1u] == '$' && text[pos + 2u] == '{') {
            constexpr usize kEscapedPlaceholderLen = 3u;
            out.append("${");
            pos += kEscapedPlaceholderLen;
            continue;
        }
        if (pos + 1u < text.size() && text[pos] == '$' && text[pos + 1u] == '{') {
            const usize close = text.find('}', pos + 2u);
            if (close == StrView::npos) {
                out.append(text.substr(pos));
                break;
            }
            const StrView inner = text.substr(pos + 2u, close - (pos + 2u));
            const usize bar = inner.find('|');
            const StrView key = bar == StrView::npos ? inner : inner.substr(0u, bar);
            const StrView fallback = bar == StrView::npos ? StrView{} : inner.substr(bar + 1u);
            if (const UIDataValue* found = get(key);
                found != nullptr && !std::holds_alternative<std::monostate>(*found)) {
                out.append(FormatValue(*found));
            } else {
                out.append(fallback);
            }
            pos = close + 1u;
            continue;
        }
        out.push_back(text[pos++]);
    }
    return out;
}

bool UIDataStore::EvaluateCondition(StrView expr) const {
    expr = TrimWs(expr);
    if (expr.empty()) return false;
    usize pos = 0u;
    while (pos <= expr.size()) {
        const usize next = expr.find("||", pos);
        const StrView part = next == StrView::npos ? expr.substr(pos) : expr.substr(pos, next - pos);
        if (EvalAndClause(*this, part)) return true;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return false;
}

} // namespace client
