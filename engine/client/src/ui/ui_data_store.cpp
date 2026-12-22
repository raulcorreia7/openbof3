#include <engine/client/ui_document.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <utility>

namespace client {

namespace {

[[nodiscard]] StrView trim_ws(StrView s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1u);
    }
    return s;
}

[[nodiscard]] bool parse_i64(StrView s, i64& out) noexcept {
    s = trim_ws(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] bool parse_f64(StrView s, f64& out) noexcept {
    s = trim_ws(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end && std::isfinite(out);
}

[[nodiscard]] bool value_is_truthy(const UIDataValue& v) noexcept {
    if (std::holds_alternative<std::monostate>(v)) return false;
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* i = std::get_if<i64>(&v)) return *i != 0;
    if (const auto* f = std::get_if<f64>(&v)) return *f != 0.0;
    if (const auto* s = std::get_if<Str>(&v)) return !s->empty();
    return false;
}

[[nodiscard]] UIDataValue parse_literal_or_lookup(const UIDataStore& store, StrView token) {
    token = trim_ws(token);
    if (token.empty() || token == "null") return std::monostate{};
    if (token == "true") return true;
    if (token == "false") return false;
    if (token.size() >= 2u &&
        ((token.front() == '"' && token.back() == '"') || (token.front() == '\'' && token.back() == '\''))) {
        return Str{token.substr(1u, token.size() - 2u)};
    }
    i64 iv = 0;
    if (parse_i64(token, iv)) return iv;
    f64 fv = 0.0;
    if (parse_f64(token, fv)) return fv;
    if (const UIDataValue* found = store.get(token)) return *found;
    return std::monostate{};
}

[[nodiscard]] Opt<f64> as_number(const UIDataValue& v) noexcept {
    if (const auto* i = std::get_if<i64>(&v)) return static_cast<f64>(*i);
    if (const auto* f = std::get_if<f64>(&v)) return *f;
    return std::nullopt;
}

[[nodiscard]] bool compare_equal(const UIDataValue& a, const UIDataValue& b) noexcept {
    if (a.index() == b.index()) {
        if (std::holds_alternative<std::monostate>(a)) return true;
        if (const auto* ba = std::get_if<bool>(&a)) return *ba == *std::get_if<bool>(&b);
        if (const auto* ia = std::get_if<i64>(&a)) return *ia == *std::get_if<i64>(&b);
        if (const auto* fa = std::get_if<f64>(&a)) return *fa == *std::get_if<f64>(&b);
        if (const auto* sa = std::get_if<Str>(&a)) return *sa == *std::get_if<Str>(&b);
    }
    const auto na = as_number(a);
    const auto nb = as_number(b);
    return na.has_value() && nb.has_value() && *na == *nb;
}

[[nodiscard]] bool apply_cmp_op(StrView op, const UIDataValue& lhs, const UIDataValue& rhs) noexcept {
    if (op == "==") return compare_equal(lhs, rhs);
    if (op == "!=") return !compare_equal(lhs, rhs);
    const auto nl = as_number(lhs);
    const auto nr = as_number(rhs);
    if (!nl.has_value() || !nr.has_value()) return false;
    if (op == "<") return *nl < *nr;
    if (op == "<=") return *nl <= *nr;
    if (op == ">") return *nl > *nr;
    if (op == ">=") return *nl >= *nr;
    return false;
}

[[nodiscard]] bool eval_atom(const UIDataStore& store, StrView atom) {
    atom = trim_ws(atom);
    if (atom.empty()) return false;
    bool negate = false;
    while (!atom.empty() && atom.front() == '!') {
        negate = !negate;
        atom.remove_prefix(1u);
        atom = trim_ws(atom);
    }
    constexpr std::array<StrView, 6> kOps{"==", "!=", "<=", ">=", "<", ">"};
    for (const StrView op : kOps) {
        const usize pos = atom.find(op);
        if (pos == StrView::npos) continue;
        const UIDataValue lhs = parse_literal_or_lookup(store, atom.substr(0u, pos));
        const UIDataValue rhs = parse_literal_or_lookup(store, atom.substr(pos + op.size()));
        const bool res = apply_cmp_op(op, lhs, rhs);
        return negate ? !res : res;
    }
    const bool truthy = value_is_truthy(parse_literal_or_lookup(store, atom));
    return negate ? !truthy : truthy;
}

[[nodiscard]] bool eval_and_clause(const UIDataStore& store, StrView clause) {
    usize pos = 0u;
    while (pos <= clause.size()) {
        const usize next = clause.find("&&", pos);
        const StrView part = next == StrView::npos ? clause.substr(pos) : clause.substr(pos, next - pos);
        if (!eval_atom(store, part)) return false;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return true;
}

template <class T> [[nodiscard]] Opt<T> get_typed(const UIDataStore& store, StrView key) noexcept {
    const UIDataValue* v = store.get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* typed = std::get_if<T>(v)) return *typed;
    return std::nullopt;
}

} // namespace

bool UIDataStore::set(StrView key, UIDataValue value) {
    if (key.empty()) return false;
    auto it = values_.find(key);
    if (it != values_.end() && it->second == value) return false;
    if (it != values_.end()) {
        it->second = std::move(value);
        ++revision_;
        notify_observers(key, it->second);
        return true;
    }
    auto [inserted, ok] = values_.emplace(Str{key}, std::move(value));
    (void)ok;
    ++revision_;
    notify_observers(key, inserted->second);
    return true;
}

bool UIDataStore::erase(StrView key) {
    if (key.empty()) return false;
    const auto it = values_.find(key);
    if (it == values_.end()) return false;
    values_.erase(it);
    ++revision_;
    const UIDataValue empty{};
    notify_observers(key, empty);
    return true;
}

const UIDataValue* UIDataStore::get(StrView key) const noexcept {
    const auto it = values_.find(key);
    return it == values_.end() ? nullptr : &it->second;
}

Opt<bool> UIDataStore::get_bool(StrView key) const noexcept {
    return get_typed<bool>(*this, key);
}

Opt<i64> UIDataStore::get_int(StrView key) const noexcept {
    return get_typed<i64>(*this, key);
}

Opt<f64> UIDataStore::get_float(StrView key) const noexcept {
    return get_typed<f64>(*this, key);
}

Opt<StrView> UIDataStore::get_string(StrView key) const noexcept {
    const UIDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* s = std::get_if<Str>(v)) return StrView{*s};
    return std::nullopt;
}

UIObserverHandle UIDataStore::subscribe(StrView key, UIDataObserver observer) {
    if (!observer) return {};
    const u64 id = next_observer_id_++;
    observers_.push_back(ObserverEntry{.id = id, .key = Str{key}, .fn = std::move(observer)});
    return UIObserverHandle{.id = id};
}

bool UIDataStore::unsubscribe(UIObserverHandle handle) {
    if (!handle.is_valid()) return false;
    const auto it = std::ranges::find_if(observers_, [handle](const ObserverEntry& e) { return e.id == handle.id; });
    if (it == observers_.end()) return false;
    observers_.erase(it);
    return true;
}

void UIDataStore::notify_observers(StrView key, const UIDataValue& value) {
    if (observers_.empty()) return;
    const auto snapshot = observers_;
    for (const ObserverEntry& entry : snapshot) {
        if (entry.fn && (entry.key.empty() || entry.key == key)) {
            entry.fn(key, value);
        }
    }
}

Str UIDataStore::format_value(const UIDataValue& value) {
    if (std::holds_alternative<std::monostate>(value)) return {};
    if (const auto* b = std::get_if<bool>(&value)) return *b ? Str{"true"} : Str{"false"};
    if (const auto* i = std::get_if<i64>(&value)) return std::to_string(*i);
    if (const auto* f = std::get_if<f64>(&value)) return std::to_string(*f);
    if (const auto* s = std::get_if<Str>(&value)) return *s;
    return {};
}

Str UIDataStore::interpolate(StrView text) const {
    Str out;
    out.reserve(text.size());
    usize pos = 0u;
    while (pos < text.size()) {
        if (pos + 2u < text.size() && text[pos] == '$' && text[pos + 1u] == '$' && text[pos + 2u] == '{') {
            out.append("${");
            pos += 3u;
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
                out.append(format_value(*found));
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

bool UIDataStore::evaluate_condition(StrView expr) const {
    expr = trim_ws(expr);
    if (expr.empty()) return false;
    usize pos = 0u;
    while (pos <= expr.size()) {
        const usize next = expr.find("||", pos);
        const StrView part = next == StrView::npos ? expr.substr(pos) : expr.substr(pos, next - pos);
        if (eval_and_clause(*this, part)) return true;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return false;
}

} // namespace client
