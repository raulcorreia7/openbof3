#include <engine/sim/input_glyphs.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <format>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)
  #include <RmlUi/Core/ElementInstancer.h>
  #include <RmlUi/Core/EventListener.h>
  #include <RmlUi/Core/Factory.h>

namespace client::internal {
namespace {

std::atomic<core::u8> s_active_glyph_family{static_cast<core::u8>(sim::InputGlyphFamily::DualSymbols)};

[[nodiscard]] bool HasReducedMotion(const Rml::Element* el) noexcept {
    const Rml::Element* cur = el;
    while (cur != nullptr) {
        if (cur->IsClassSet("reduced-motion")) return true;
        cur = cur->GetParentNode();
    }
    return false;
}

[[nodiscard]] sim::InputActionGlyph ParseActionName(core::StrView name) noexcept {
    if (name == "cancel" || name == "back") return sim::InputActionGlyph::Cancel;
    if (name == "menu" || name == "aux_north" || name == "north" || name == "triangle")
        return sim::InputActionGlyph::Menu;
    if (name == "start") return sim::InputActionGlyph::Start;
    if (name == "select") return sim::InputActionGlyph::Select;
    if (name == "aux_west" || name == "west" || name == "square" || name == "auxiliary") {
        return sim::InputActionGlyph::Auxiliary;
    }
    if (name == "previous" || name == "l1") return sim::InputActionGlyph::ShoulderL;
    if (name == "next" || name == "r1") return sim::InputActionGlyph::ShoulderR;
    if (name == "l2") return sim::InputActionGlyph::TriggerL;
    if (name == "r2") return sim::InputActionGlyph::TriggerR;
    if (name == "l1_r1" || name == "shoulders") return sim::InputActionGlyph::ShoulderPair;
    if (name == "dpad" || name == "move") return sim::InputActionGlyph::DPad;
    return sim::InputActionGlyph::Confirm;
}

[[nodiscard]] core::Str FormatWithCommas(core::i64 value) {
    constexpr core::usize kThousandsGroup = 3u;
    const bool neg = value < 0;
    const core::u64 mag = neg ? static_cast<core::u64>(-(value + 1)) + 1u : static_cast<core::u64>(value);
    const core::Str digits = std::format("{}", mag);
    core::Str out;
    out.reserve(digits.size() + (digits.size() / kThousandsGroup) + (neg ? 1u : 0u));
    if (neg) out.push_back('-');
    const core::usize n = digits.size();
    for (core::usize i = 0u; i < n; ++i) {
        if (i > 0u && ((n - i) % kThousandsGroup) == 0u) out.push_back(',');
        out.push_back(digits[i]);
    }
    return out;
}

[[nodiscard]] core::Str FormatClockSeconds(core::i64 total_seconds) {
    const core::i64 clamped = std::max<core::i64>(0, total_seconds);
    const core::i64 hours = clamped / 3600;
    const core::i64 mins = (clamped % 3600) / 60;
    const core::i64 secs = clamped % 60;
    return std::format("{:02}:{:02}:{:02}", hours, mins, secs);
}

// Native <ui-progress> widget: smooth trailing damage/drain ghost bar + low/critical state classes.
class ProgressElement final : public Rml::Element {
public:
    explicit ProgressElement(const Rml::String& tag) : Rml::Element(tag) { EnsureChildren(); }

    void OnAttributeChange(const Rml::ElementAttributes& changed) override {
        Rml::Element::OnAttributeChange(changed);
        if (changed.contains("value") || changed.contains("max") || changed.contains("low-threshold") ||
            changed.contains("critical-threshold") || changed.contains("kind") || changed.contains("meter-id")) {
            m_dirty = true;
        }
    }

    void OnUpdate() override {
        Rml::Element::OnUpdate();
        // Data bindings may deliver value, capacity and owner in any order. Sample once per model update.
        if (std::exchange(m_dirty, false)) SyncVisualState();
        const double now = Rml::GetSystemInterface() != nullptr ? Rml::GetSystemInterface()->GetElapsedTime() : 0.0;
        const double dt = (m_has_last_time && now > m_last_time) ? std::min(0.1, now - m_last_time) : 0.0;
        m_last_time = now;

        if (m_trail_pct != m_target_pct && HasReducedMotion(this)) {
            m_trail_pct = m_target_pct;
            ApplyWidths();
        } else if (m_trail_pct > m_target_pct && dt > 0.0) {
            constexpr core::f32 kTrailDecayPerSec = 55.0f;
            m_trail_pct = std::max(m_target_pct, m_trail_pct - static_cast<core::f32>(dt) * kTrailDecayPerSec);
            ApplyWidths();
        }
        // Time spent on a cached, settled meter does not count toward the next drop.
        m_has_last_time = m_trail_pct > m_target_pct;
        if (m_has_last_time && IsVisible(true)) {
            if (auto* context = GetContext()) context->RequestNextUpdate(0);
        }
    }

private:
    void EnsureChildren() {
        if (m_trail != nullptr && m_fill != nullptr) return;
        Rml::ElementPtr trail = Rml::Factory::InstanceElement(this, "div", "div", Rml::XMLAttributes{});
        Rml::ElementPtr fill = Rml::Factory::InstanceElement(this, "div", "div", Rml::XMLAttributes{});
        if (trail) {
            trail->SetClass("ui-progress-trail", true);
            m_trail = AppendChild(std::move(trail));
        }
        if (fill) {
            fill->SetClass("ui-progress-fill", true);
            m_fill = AppendChild(std::move(fill));
        }
    }

    void SyncVisualState() {
        const auto value = GetAttribute<core::f32>("value", 0.0f);
        const auto capacity = GetAttribute<core::f32>("max", 100.0f);
        const auto owner = GetAttribute<Rml::String>("meter-id", "");
        const core::f32 clamped = capacity > 0.0f ? std::clamp(value / capacity, 0.0f, 1.0f) * 100.0f : 0.0f;
        const core::f32 low = std::clamp(GetAttribute<core::f32>("low-threshold", 25.0f), 0.0f, 100.0f);
        const core::f32 crit = std::clamp(GetAttribute<core::f32>("critical-threshold", 10.0f), 0.0f, 100.0f);
        const auto kind = GetAttribute<Rml::String>("kind", "hp");

        // A new pool has no previous damage, even when it occupies the same roster slot.
        if (capacity != m_capacity || owner != m_owner || kind != m_kind || !IsVisible(true)) {
            m_capacity = capacity;
            m_owner = owner;
            m_kind = kind;
            m_trail_pct = clamped;
            m_has_last_time = false;
        }
        m_target_pct = clamped;
        m_trail_pct = std::max(m_trail_pct, clamped);

        SetClass("is-low", clamped > 0.0f && clamped <= low);
        SetClass("is-critical", clamped > 0.0f && clamped <= crit);
        SetClass("kind-hp", kind == "hp");
        SetClass("kind-ap", kind == "ap");
        SetClass("kind-boss", kind == "boss");
        ApplyWidths();
    }

    void ApplyWidths() {
        if (m_trail != nullptr) {
            m_trail->SetProperty("width", std::format("{:.1f}%", m_trail_pct));
        }
        if (m_fill != nullptr) {
            m_fill->SetProperty("width", std::format("{:.1f}%", m_target_pct));
        }
    }

    Rml::Element* m_trail = nullptr;
    Rml::Element* m_fill = nullptr;
    core::f32 m_target_pct = 0.0f;
    core::f32 m_trail_pct = 0.0f;
    double m_last_time = 0.0;
    bool m_has_last_time = false;
    core::f32 m_capacity = 0.0f;
    Rml::String m_owner;
    Rml::String m_kind;
    bool m_dirty = true;
};

// Native <ui-glyph> widget: reactive controller/keyboard prompt badge synced to InputGlyphFamily.
class GlyphElement final : public Rml::Element {
public:
    explicit GlyphElement(const Rml::String& tag) : Rml::Element(tag) { RefreshGlyph(); }

    void OnAttributeChange(const Rml::ElementAttributes& changed) override {
        Rml::Element::OnAttributeChange(changed);
        if (changed.contains("action")) RefreshGlyph();
    }

    void RefreshGlyph() {
        const auto action_str = GetAttribute<Rml::String>("action", "confirm");
        const auto family = static_cast<sim::InputGlyphFamily>(ActiveInputGlyphFamily());
        const sim::ButtonGlyphSpec spec = sim::ResolveButtonGlyph(family, ParseActionName(action_str));
        SetClass("ui-keycap", spec.shape == sim::GlyphBadgeShape::Keycap);
        SetClass("ui-glyph-badge", spec.shape != sim::GlyphBadgeShape::Keycap);
        SetInnerRML(Rml::String{spec.text});
    }
};

// Layout and hit tests share the same transform. Only children of this element
// use the authored pixel grid. The context and its other documents stay physical.
class PixelStageElement final : public Rml::Element {
public:
    explicit PixelStageElement(const Rml::String& tag) : Rml::Element(tag) {
        SetProperty("display", "block");
        SetProperty("position", "absolute");
        SetProperty("left", "0px");
        SetProperty("top", "0px");
        SetProperty("transform-origin", "0px 0px");
    }

    void OnAttributeChange(const Rml::ElementAttributes& changed) override {
        Rml::Element::OnAttributeChange(changed);
        if (!changed.contains("width") && !changed.contains("height")) return;
        m_size = {GetAttribute("width", 0), GetAttribute("height", 0)};
        SetProperty(Rml::PropertyId::Width, Rml::Property(static_cast<float>(m_size.x), Rml::Unit::PX));
        SetProperty(Rml::PropertyId::Height, Rml::Property(static_cast<float>(m_size.y), Rml::Unit::PX));
        m_viewport = {};
    }

    void OnUpdate() override {
        Rml::Element::OnUpdate();
        const auto* context = GetContext();
        if (!context || m_size.x <= 0 || m_size.y <= 0) return;
        const auto viewport = context->GetDimensions();
        if (viewport == m_viewport || viewport.x <= 0 || viewport.y <= 0) return;
        m_viewport = viewport;
        const Rml::Vector2f physical(viewport);
        const Rml::Vector2f logical(m_size);
        const auto scale = std::min(physical.x / logical.x, physical.y / logical.y);
        const auto offset = (physical - logical * scale) * 0.5f;
        SetProperty(Rml::PropertyId::Transform,
                    Rml::Transform::MakeProperty(
                        {Rml::Transforms::Translate2D(offset.x, offset.y), Rml::Transforms::Scale2D(scale)}));
    }

private:
    Rml::Vector2i m_viewport{};
    Rml::Vector2i m_size{};
};

class FocusScopeElement final : public Rml::Element, public Rml::EventListener {
public:
    explicit FocusScopeElement(const Rml::String& tag) : Rml::Element(tag) {
        AddEventListener(Rml::EventId::Focus, this, true);
    }

    ~FocusScopeElement() override { RemoveEventListener(Rml::EventId::Focus, this, true); }

    void ProcessEvent(Rml::Event& event) override {
        if (event.GetId() != Rml::EventId::Focus) return;
        const Rml::Element* target = event.GetTargetElement();
        if (target == nullptr || target == this) return;
        if (!target->GetId().empty()) {
            m_last_focused_id = target->GetId();
            SetAttribute("data-last-focus", m_last_focused_id);
        }
    }

    [[nodiscard]] const Rml::String& LastFocusedId() const noexcept { return m_last_focused_id; }

private:
    Rml::String m_last_focused_id{};
};

void RefreshGlyphElementsRecursive(Rml::Element* el) {
    if (el == nullptr) return;
    if (el->GetTagName() == "ui-glyph") {
        if (auto* glyph = dynamic_cast<GlyphElement*>(el)) glyph->RefreshGlyph();
    }
    const core::i32 count = el->GetNumChildren();
    for (core::i32 i = 0; i < count; ++i) {
        RefreshGlyphElementsRecursive(el->GetChild(i));
    }
}

} // namespace

struct RmlCustomWidgets::Impl {
    Rml::ElementInstancerGeneric<ProgressElement> progress{};
    Rml::ElementInstancerGeneric<GlyphElement> glyph{};
    Rml::ElementInstancerGeneric<PixelStageElement> pixel_stage{};
    Rml::ElementInstancerGeneric<FocusScopeElement> focus_scope{};
};

RmlCustomWidgets::RmlCustomWidgets() : m_impl(std::make_unique<Impl>()) {}
RmlCustomWidgets::~RmlCustomWidgets() = default;

void RmlCustomWidgets::RegisterAll() {
    if (!m_impl) return;
    Rml::Factory::RegisterElementInstancer("ui-progress", &m_impl->progress);
    Rml::Factory::RegisterElementInstancer("ui-glyph", &m_impl->glyph);
    Rml::Factory::RegisterElementInstancer("ui-pixel-stage", &m_impl->pixel_stage);
    Rml::Factory::RegisterElementInstancer("ui-focus-scope", &m_impl->focus_scope);
}

void SetActiveInputGlyphFamily(core::u8 family) noexcept {
    s_active_glyph_family.store(family, std::memory_order_relaxed);
}

core::u8 ActiveInputGlyphFamily() noexcept {
    return s_active_glyph_family.load(std::memory_order_relaxed);
}

void RefreshGlyphElements(Rml::Context& context) {
    const core::i32 count = context.GetNumDocuments();
    for (core::i32 i = 0; i < count; ++i) {
        RefreshGlyphElementsRecursive(context.GetDocument(i));
    }
}

void RegisterRmlDataTransforms(Rml::DataModelConstructor& model) {
    model.RegisterTransformFunc("percent", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant{"0%"};
        const core::i64 val = std::clamp<core::i64>(args[0].Get<core::i64>(), 0, 100);
        return Rml::Variant{std::format("{}%", val)};
    });
    model.RegisterTransformFunc("comma", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant{"0"};
        return Rml::Variant{FormatWithCommas(args[0].Get<core::i64>())};
    });
    model.RegisterTransformFunc("clock", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant{"00:00:00"};
        return Rml::Variant{FormatClockSeconds(args[0].Get<core::i64>())};
    });
    model.RegisterTransformFunc("upper", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant{""};
        auto s = args[0].Get<Rml::String>();
        for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return Rml::Variant{std::move(s)};
    });
    model.RegisterTransformFunc("lower", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant{""};
        auto s = args[0].Get<Rml::String>();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return Rml::Variant{std::move(s)};
    });
    model.RegisterTransformFunc("glyph", [](const Rml::VariantList& args) -> Rml::Variant {
        const Rml::String token = args.empty() ? Rml::String{"confirm"} : args[0].Get<Rml::String>();
        const auto family = static_cast<sim::InputGlyphFamily>(ActiveInputGlyphFamily());
        const sim::ButtonGlyphSpec spec = sim::ResolveButtonGlyph(family, ParseActionName(token));
        return Rml::Variant{Rml::String{spec.text}};
    });
}

} // namespace client::internal

#endif
