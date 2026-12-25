#pragma once

#include <openbof/modding/prototype_registry.hpp>
#include <openbof/sdk/types.hpp>

#include <functional>
#include <vector>

namespace openbof::modding {

enum class HookPhase : u8 {
    Before = 0,
    Main = 1,
    After = 2,
};

enum class HookControl : u8 {
    Continue = 0,
    Cancel = 1,   // Skips remaining Before/Main handlers; still notifies After observers.
    AbortAll = 2, // Stops dispatch immediately, including After observers.
};

struct HookDescriptor {
    Str id;
    Str mod_id = "native";
    HookPhase phase = HookPhase::Main;
    i32 priority = 0;
};

struct HookFailure {
    Str hook_name;
    Str handler_id;
    Str mod_id;
    Str message;
};

struct DispatchReport {
    usize executed_count = 0;
    bool cancelled = false;
    bool aborted = false;
    std::vector<HookFailure> failures;

    [[nodiscard]] bool Ok() const noexcept { return failures.empty(); }
};

// Script-friendly dynamic hook payload shared across native C++ systems and Luau mods.
struct HookPayload {
    f64 value = 0.0;
    Str tag;
    PrototypeFieldMap fields;
    bool cancelled = false;
};

using DynamicHookHandler = std::function<Expected<HookControl, Str>(HookPayload&)>;
using HookErrorSink = std::function<void(const HookFailure&)>;

} // namespace openbof::modding
