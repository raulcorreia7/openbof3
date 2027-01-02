#include <engine/sim/luau_host.hpp>

#include <Luau/Allocator.h>
#include <Luau/Parser.h>

namespace sim {

namespace {

constexpr cstr kLuauCoreApiTypes = R"luau(export type ScalarValue = number | string | boolean
export type PrototypeValue = ScalarValue | PrototypeTable | PrototypeArray
export type PrototypeArray = { PrototypeValue }
export type PrototypeTable = { [string]: PrototypeValue }
export type PrototypePatch = { [string]: PrototypeValue }
export type PrototypeCategoryMap = { [string]: PrototypeTable? }
export type PrototypeRawMap = { read [string]: PrototypeCategoryMap }
export type EventFieldValue = number | string | boolean
export type EventPayloadTable = { [string]: EventFieldValue }
export type EventPayload = number | EventPayloadTable
export type RuleParamMap = { [string]: number }
export type StringList = { string }

export type Prototype = {
    read type: string,
    read id: string,
}

export type PrototypeList = {
    read [number]: Prototype,
}

export type SettingScope = "startup" | "runtime-global" | "runtime-per-user"
export type SettingValue = boolean | number | string
export type SettingEntry = {
    read value: SettingValue,
}
export type SettingReadMap = {
    read [string]: SettingEntry,
}

export type SettingsApi = {
    read startup: SettingReadMap,
    read global: SettingReadMap,
}

export type UtilApi = {
    deepcopy: <T>(value: T) -> T,
}

export type StorageValue = ScalarValue | StorageArray | StorageTable
export type StorageArray = { StorageValue }
export type StorageTable = { [string]: StorageValue }

export type ModVersionChange = {
    read old_version: string?,
    read new_version: string?,
}
export type ModChangesMap = { [string]: ModVersionChange }
export type ConfigurationChangeEvent = {
    read mod_changes: ModChangesMap,
    read mod_startup_settings_changed: boolean,
}
export type NthTickEvent = {
    read tick: number,
    read nth_tick: number,
}

export type LifecycleCallback = () -> ()
export type ConfigurationChangedCallback = (event: ConfigurationChangeEvent) -> ()
export type NthTickCallback = (event: NthTickEvent) -> ()

export type ScriptApi = {
    on_init: (fn: LifecycleCallback?) -> (),
    on_load: (fn: LifecycleCallback?) -> (),
    on_configuration_changed: (fn: ConfigurationChangedCallback?) -> (),
    on_nth_tick: (interval: number, fn: NthTickCallback?) -> (),
}

export type RemoteValue = ScalarValue | RemoteTable | RemoteArray
export type RemoteArray = { RemoteValue }
export type RemoteTable = { [string]: RemoteValue }
export type RemoteFn = (...RemoteValue) -> ...RemoteValue
export type RemoteInterfaceMap = { [string]: RemoteFn }
export type RemoteMethodAllowlist = { [string]: boolean }
export type RemoteInterfacesTable = { [string]: RemoteMethodAllowlist }

export type RemoteApi = {
    add_interface: (name: string, methods: RemoteInterfaceMap) -> (),
    remove_interface: (name: string) -> boolean,
    call: (name: string, fnName: string, ...RemoteValue) -> ...RemoteValue,
    interfaces: () -> RemoteInterfacesTable,
}

export type CommandInvocation = {
    read name: string,
    read parameter: string,
}
export type CommandCallback = (command: CommandInvocation) -> string?

export type CommandsApi = {
    add_command: (name: string, help: string, fn: CommandCallback) -> (),
    remove_command: (name: string) -> boolean,
}

export type GuiAnchor = "top" | "left" | "center" | "right" | "screen"
export type GuiNodeType = "frame" | "flow" | "label" | "button" | "slider" | "progress_bar" | "table" | "scroll_pane"
export type GuiClearTarget = number | string

export type GuiNodeProps = {
    name: string?,
    caption: string?,
    tooltip: string?,
    style: string?,
    value: number?,
    min_value: number?,
    max_value: number?,
    column_count: number?,
    visible: boolean?,
    enabled: boolean?,
    horizontal: boolean?,
}

export type GuiNodeSpec = GuiNodeProps & {
    type: GuiNodeType,
}

export type GuiEvent = {
    read node_id: number,
    read owner_mod: string,
    read reload_generation: number,
    read value: number,
    read text: string,
}

export type GuiEventHandler = (event: GuiEvent) -> ()

export type GuiApi = {
    root: (anchor: GuiAnchor) -> number,
    add: (parent: number, spec: GuiNodeSpec) -> number,
    set: (id: number, props: GuiNodeProps) -> boolean,
    destroy: (id: number) -> boolean,
    clear: (target: GuiClearTarget?) -> (),
    on_click: (fn: GuiEventHandler?) -> (),
    on_value_changed: (fn: GuiEventHandler?) -> (),
}

export type EventHandler = (payload: EventPayload) -> ()
export type RuleCallback = (value: number, cancelled: boolean) -> (number, boolean)
export type SystemCallback = (dt: number) -> ()
export type SystemNextCallback = (dt: number?) -> ()
export type SystemWrapCallback = (dt: number, nextFn: SystemNextCallback) -> ()
export type BoolChangeHandler = (value: boolean) -> ()
export type NumberChangeHandler = (value: number) -> ()
export type ActionPressHandler = () -> string?
export type VisibilityValue = number | boolean

export type DataMutateCallback = () -> ()
export type DataChangeCallback = (generation: number) -> ()

export type DataApi = {
    read raw: PrototypeRawMap,
    extend: (prototypes: PrototypeList) -> (),
    patch: (category: string, id: string, delta: PrototypePatch) -> boolean,
    remove: (category: string, id: string) -> boolean,
    restore: (category: string?, id: string?) -> boolean,
    unfreeze: () -> boolean,
    refreeze: () -> boolean,
    mutate: (fn: DataMutateCallback) -> boolean,
    on_change: (fn: DataChangeCallback) -> number,
    off_change: (handle: number) -> boolean,
    is_frozen: () -> boolean,
    generation: () -> number,
    count: (category: string?) -> number,
    get: (category: string, id: string) -> PrototypeTable?,
    ids: (category: string) -> StringList,
    categories: () -> StringList,
    numeric_id: (category: string, id: string) -> number?,
}

export type EventsApi = {
    subscribe: (name: string, fn: EventHandler) -> (),
    emit: (name: string, payload: EventPayload?) -> (),
    trigger: (name: string, payload: EventPayload?) -> (),
}

export type RulesApi = {
    param: (name: string) -> number?,
    tag: () -> string?,
    add: (pipeline: string, ruleId: string, stage: RuleStage, priority: number, fn: RuleCallback) -> (),
    remove: (pipeline: string, ruleId: string) -> boolean,
    execute: (pipeline: string, value: number, tag: string?, params: RuleParamMap?) -> (number, boolean),
}

export type SystemsApi = {
    disable: (name: string) -> boolean,
    enable: (name: string) -> boolean,
    replace: (name: string, fn: SystemCallback) -> boolean,
    wrap: (name: string, fn: SystemWrapCallback) -> boolean,
    set_priority: (name: string, priority: number) -> boolean,
    has: (name: string) -> boolean,
    register: (phase: SimPhase, name: string, fn: SystemCallback, priority: number?) -> boolean,
}

export type SavesApi = {
    set: (key: string, value: string) -> (),
    get: (key: string) -> string?,
}

export type LogApi = {
    trace: (message: string) -> (),
    debug: (message: string) -> (),
    info: (message: string) -> (),
    warn: (message: string) -> (),
    error: (message: string) -> (),
}

export type MenuRow = {
    id: string,
    label: string,
    parent: string?,
    visible_when: string?,
    equals: VisibilityValue?,
}

export type ToggleRow = MenuRow & {
    default: boolean?,
    on_change: BoolChangeHandler?,
}

export type NumericRow = MenuRow & {
    min: number?,
    max: number?,
    step: number?,
    default: number?,
    on_change: NumberChangeHandler?,
}

export type ChoiceRow = MenuRow & {
    choices: StringList,
    default: number?,
    on_change: NumberChangeHandler?,
}

export type ActionRow = MenuRow & {
    on_press: ActionPressHandler,
}

export type UiApi = {
    toggle: (row: ToggleRow) -> (),
    int: (row: NumericRow) -> (),
    slider: (row: NumericRow) -> (),
    choice: (row: ChoiceRow) -> (),
    action: (row: ActionRow) -> (),
    section: (row: MenuRow) -> (),
    submenu: (row: MenuRow) -> (),
}

export type RenderApi = {
    set_feature: (name: string, enabled: boolean) -> boolean,
    is_feature_enabled: (name: string) -> boolean,
    set_param: (name: string, value: number) -> boolean,
    get_param: (name: string) -> number?,
    set_post_effect: (name: string, intensity: number) -> boolean,
    viewport_size: () -> (number, number),
    set_exposure: (ev: number) -> boolean,
    set_camera_fov: (fovDeg: number) -> boolean,
}

export type VfxApi = {
    spawn: (effectId: string, x: number, y: number, z: number, scale: number?) -> number,
    stop: (handle: number) -> boolean,
    set_param: (handle: number, name: string, value: number) -> boolean,
    burst: (effectId: string, x: number, y: number, z: number, count: number?) -> boolean,
    clear_all: () -> (),
}

export type WeatherApi = {
    set_preset: (presetId: string, transitionSec: number?) -> boolean,
    current_preset: () -> string,
    set_intensity: (intensity: number) -> boolean,
    set_wind: (x: number, y: number, z: number, speed: number?) -> boolean,
    set_time_of_day: (hours: number) -> boolean,
}

export type AudioApi = {
    play_sfx: (clipId: string, volume: number?, pitch: number?) -> number,
    stop_sfx: (handle: number) -> boolean,
    play_music: (trackId: string, fadeSec: number?, loop: boolean?) -> boolean,
    stop_music: (fadeSec: number?) -> boolean,
    set_bus_volume: (busName: string, volume: number) -> boolean,
    get_bus_volume: (busName: string) -> number,
    set_reverb: (presetId: string, wetMix: number?) -> boolean,
}

export type InputApi = {
    is_action_down: (action: string) -> boolean,
    is_action_pressed: (action: string) -> boolean,
    get_axis: (axisName: string) -> number,
    get_pointer: () -> (number, number),
    set_context: (contextName: string) -> boolean,
    action_glyph: (action: string) -> string,
}

export type HapticsApi = {
    rumble: (lowFreq: number, highFreq: number, durationSec: number) -> boolean,
    trigger_preset: (presetId: string, scale: number?) -> boolean,
    stop: () -> (),
    is_supported: () -> boolean,
}

export type VfsApi = {
    exists: (path: string) -> boolean,
    read_text: (path: string) -> string?,
    file_size: (path: string) -> number?,
    is_directory: (path: string) -> boolean,
    resolve_path: (path: string) -> string?,
}

export type SpriteExtApi = {
    set_tint: (spriteId: string, r: number, g: number, b: number, a: number?) -> boolean,
    set_scale: (spriteId: string, sx: number, sy: number) -> boolean,
    set_shader_param: (spriteId: string, param: string, value: number) -> boolean,
    play_anim: (spriteId: string, animName: string, speed: number?) -> boolean,
    clear_override: (spriteId: string) -> boolean,
}

export type RmlUiApi = {
    load_document: (path: string, docId: string?) -> boolean,
    close_document: (docId: string) -> boolean,
    set_visible: (docId: string, visible: boolean) -> boolean,
    set_text: (docId: string, elementId: string, text: string) -> boolean,
    set_class: (docId: string, elementId: string, className: string, active: boolean) -> boolean,
    set_attr: (docId: string, elementId: string, attrName: string, value: string) -> boolean,
    dispatch_event: (docId: string, elementId: string, eventName: string, payload: string?) -> boolean,
}

export type TimerCallback = (timerId: number, elapsed: number) -> ()

export type TimersApi = {
    after: (delaySec: number, fn: TimerCallback) -> number,
    every: (intervalSec: number, fn: TimerCallback) -> number,
    cancel: (timerId: number) -> boolean,
    clear: () -> number,
    active_count: () -> number,
}

export type GameHookCallback = (value: number, tag: string, cancelled: boolean) -> (number?, boolean?)

export type GameHooksApi = {
    on: (hookName: string, fn: GameHookCallback, priority: number?) -> number,
    off: (handle: number) -> boolean,
    invoke: (hookName: string, value: number?, tag: string?) -> (number, boolean),
    has: (hookName: string) -> boolean,
    count: (hookName: string?) -> number,
}

)luau";

} // namespace

Str LuauHost::EmitDts(const SimRuntime& runtime, StrView module_title) {
    (void)runtime;
    Str out;
    out += "--!strict\n-- Generated Luau 0.751 type definitions for ";
    out += module_title;
    out += "\n\nexport type StrID = number\nexport type StrId = StrID\n";
    out += "export type SimPhase = \"PreSim\" | \"Input\" | \"Sim\" | \"Rules\" | \"Physics\" | \"PostSim\" | "
           "\"RenderPrep\"\n";
    out += "export type RuleStage = \"before\" | \"resolve\" | \"after\"\n\n";
    out += kLuauCoreApiTypes;
    out += "return {}\n";
    return out;
}

Str LuauHost::EmitScriptDocsMarkdown(const SimRuntime& runtime, StrView module_title) {
    (void)runtime;
    Str out;
    out += "# ";
    out += module_title;
    out += " scripting reference\n\nGenerated from the live Luau 0.751 sandbox API.\n\n";
    out += "## Simulation phases\n\n`PreSim`, `Input`, `Sim`, `Rules`, `Physics`, `PostSim`, `RenderPrep`.\n\n";
    out += "## Rule stages\n\n`before`, `resolve`, `after`.\n\n";
    out += "## Sandbox globals\n\n| Global | Purpose |\n| --- | --- |\n";
    out +=
        "| `data` | Stage-0/1 and live runtime prototype CRUD (`extend`, `patch`, `remove`, `restore`, `unfreeze`, "
        "`refreeze`, `mutate`, `on_change`, `off_change`, `data.raw[cat][id] = nil`), and numeric registry lookup |\n";
    out += "| `settings` | Read-only frozen `settings.startup` and `settings.global` values (isolated from per-user "
           "settings) |\n";
    out += "| `util` | Deterministic utility helpers (`deepcopy`) |\n";
    out += "| `script` | Stage-2 lifecycle hooks (`on_init`, read-only `on_load`, `on_configuration_changed`, "
           "`on_nth_tick`) |\n";
    out += "| `remote` | Bounded cross-mod RPC interfaces (`add_interface`, `remove_interface`, `call`, `interfaces`) "
           "|\n";
    out += "| `commands` | Mod console commands (`add_command`, `remove_command`) |\n";
    out += "| `storage` | Per-mod bounded versioned structured save table |\n";
    out += "| `gui` | Pure-data `ModGuiTree` nodes and generation-checked event hooks |\n";
    out += "| `events` | Deferred (`emit`) and immediate (`trigger`) event dispatch |\n";
    out += "| `rules` | Ordered rule pipeline registration and execution |\n";
    out += "| `systems` | Phase scheduler enable, disable, replace, wrap, and priority control |\n";
    out += "| `saves` | Legacy per-mod flat key-value persistence |\n";
    out += "| `log` | Structured logging (`trace`, `debug`, `info`, `warn`, `error`) |\n";
    out += "| `ui` | Declarative mod menu rows (`toggle`, `int`, `slider`, `choice`, `action`, `section`, `submenu`) "
           "|\n";
    out += "| `render` | Host-callback renderer features, parameters, post-processing, exposure, FOV, and viewport "
           "queries |\n";
    out += "| `vfx` | Host-callback visual effect spawning, parameter control, bursts, and cleanup |\n";
    out += "| `weather` | Host-callback weather presets, intensity, wind vector, and time-of-day hooks |\n";
    out += "| `audio` | Host-callback SFX, music, bus volume, and reverb preset hooks |\n";
    out += "| `input` | Host-callback action queries, axes, pointer position, context, and glyph lookups |\n";
    out += "| `haptics` | Host-callback rumble, preset triggers, stop, and capability queries |\n";
    out += "| `vfs` | Read-only file and directory queries and bounded text reads in the current mod's pack |\n";
    out += "| `sprite_ext` | Host-callback sprite tint, scale, shader parameter, animation, and override hooks |\n";
    out += "| `rmlui` | Host-callback retained UI document lifecycle, attributes, classes, text, and events |\n";
    out += "| `timers` | Deterministic tick-driven one-shot and repeating timers (`after`, `every`, `cancel`, "
           "`clear`, `active_count`) |\n";
    out += "| `game_hooks` | Deterministic named hook dispatch (`on`, `off`, `invoke`, `has`, `count`) |\n";
    return out;
}

Expected<void, LuauError> LuauHost::ValidateLuauSyntax(StrView source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions options{};
    const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, options);
    if (!result.errors.empty()) {
        return std::unexpected(LuauError{result.errors.front().getMessage()});
    }
    return {};
}

} // namespace sim
