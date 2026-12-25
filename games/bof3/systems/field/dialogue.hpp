#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace bof3 {

// Dialogue stories are immutable graphs with stable UTF-8 node, choice and
// localization keys. World variables, flags, chapter and localized bytes stay
// behind explicit world callbacks.
enum class DialogueCompare : u8 { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };
enum class DialogueVariableOp : u8 { Set, Add, Subtract };
enum class DialogueFlagOp : u8 { Set, Clear, Toggle };

struct DialogueFlagCondition {
    std::string key;
    bool value{true};
};

struct DialogueVariableCondition {
    std::string key;
    DialogueCompare compare{DialogueCompare::Equal};
    i64 value{};
};

struct DialogueChapterCondition {
    DialogueCompare compare{DialogueCompare::Equal};
    i64 value{};
};

using DialogueCondition = std::variant<DialogueFlagCondition, DialogueVariableCondition, DialogueChapterCondition>;

struct DialogueFlagEffect {
    std::string key;
    DialogueFlagOp op{DialogueFlagOp::Set};
};

struct DialogueVariableEffect {
    std::string key;
    DialogueVariableOp op{DialogueVariableOp::Set};
    i64 value{};
};

struct DialogueChapterEffect {
    i64 value{};
};

using DialogueEffect = std::variant<DialogueFlagEffect, DialogueVariableEffect, DialogueChapterEffect>;

struct DialogueChoice {
    std::string id;
    std::string text_key;
    std::vector<DialogueCondition> conditions;
    std::vector<DialogueEffect> effects;
    std::string target;
};

struct DialogueLine {
    std::string speaker_key;
    std::string text_key;
    std::string target;
};

struct DialogueChoiceNode {
    std::string prompt_key;
    std::vector<DialogueChoice> choices;
};

struct DialogueBranchEdge {
    std::vector<DialogueCondition> conditions;
    std::vector<DialogueEffect> effects;
    std::string target;
};

struct DialogueBranch {
    std::vector<DialogueBranchEdge> edges;
};

struct DialogueEnd {
    std::string ending_key;
};

enum class DialogueNodeKind : u8 { None, Line, Choice, Branch, End };

struct DialogueNode {
    std::string id;
    std::variant<DialogueLine, DialogueChoiceNode, DialogueBranch, DialogueEnd> body;
};

struct DialogueStory {
    std::string id;
    std::string initial;
    std::vector<DialogueNode> nodes;
};

enum class DialogueIssue : u8 {
    EmptyStoryID,
    EmptyNodeID,
    DuplicateNodeID,
    EmptyInitial,
    MissingInitial,
    EmptyTextKey,
    EmptyKey,
    EmptyChoiceList,
    EmptyChoiceID,
    DuplicateChoiceID,
    EmptyBranch,
    MissingTarget,
    EmptyEndingKey,
};

struct DialogueDiagnostic {
    DialogueIssue issue{};
    std::string node;
    std::string choice;
    std::string target;
};

// Reports malformed references and identifiers once at load time. Cycles with
// advancing guards are legal; the runtime bounds automatic branch traversal.
[[nodiscard]] std::vector<DialogueDiagnostic> Validate(const DialogueStory& story);

enum class DialogueValueKind : u8 { Flag, Variable, Chapter };

// A staged world mutation. key borrows the story string for the callback only.
struct DialogueWrite {
    i64 value{};
    std::string_view key{};
    DialogueValueKind kind{};
    bool flag{};
};

struct DialogueContext {
    using ReadFlag = bool (*)(void*, std::string_view key, bool& out) noexcept;
    using ReadVariable = bool (*)(void*, std::string_view key, i64& out) noexcept;
    using ReadChapter = bool (*)(void*, i64& out) noexcept;
    // Must apply every write or none; a false result leaves world state unchanged.
    using CommitBatch = bool (*)(void*, std::span<const DialogueWrite> writes) noexcept;
    using ResolveText = std::string_view (*)(void*, std::string_view key, std::string_view locale) noexcept;

    void* user{};
    ReadFlag read_flag{};
    ReadVariable read_variable{};
    ReadChapter read_chapter{};
    CommitBatch commit_batch{};
    ResolveText resolve_text{};
    std::string_view locale{};
    static constexpr u32 kDefaultMaxBranchSteps = 1024u;
    // 0 selects the default 1024 automatic branch transitions per action.
    u32 max_branch_steps{kDefaultMaxBranchSteps};
};

enum class DialogueStatus : u8 { Empty, Active, Ended, Blocked };

enum class DialogueBlock : u8 {
    None,
    MalformedStory,
    InvalidCondition,
    InvalidEffect,
    CommitFailed,
    MissingNode,
    NoBranch,
    BranchStepLimit,
};

enum class DialogueChoiceState : u8 { Available, Unavailable, Invalid };

struct DialogueChoiceView {
    std::string_view id;
    std::string_view text_key;
    std::string_view text;
    bool resolved{};
    DialogueChoiceState state{};
};

struct DialogueFrame {
    DialogueStatus status{};
    DialogueBlock blocked{};
    DialogueNodeKind kind{};
    std::string_view node_id;
    std::string_view text_key;
    std::string_view speaker_key;
    std::string_view text;
    std::string_view speaker;
    std::string_view ending_key;
    bool text_resolved{};
    bool speaker_resolved{};
    std::span<const DialogueChoiceView> choices;
};

struct DialogueCursor {
    std::string story;
    std::string node;
    DialogueStatus status{};
    DialogueBlock blocked{};

    [[nodiscard]] bool operator==(const DialogueCursor&) const = default;
};

// The story and context text provider must outlive the runner; the story stays
// immutable. Choice and branch transitions are guarded, staged over prior
// writes in one action, and committed as one atomic batch. Invalid references,
// unreadable keys or a rejected batch block the action without partial effects.
class DialogueRunner {
public:
    explicit DialogueRunner(const DialogueStory& story, DialogueContext context = {});
    DialogueRunner(const DialogueRunner&) = delete;
    DialogueRunner& operator=(const DialogueRunner&) = delete;

    // True when the action settles on an active or terminal frame.
    bool Start();
    bool Advance();
    bool Choose(std::string_view choice_id);
    // Restores any structural cursor, including terminal and blocked frames.
    bool Resume(const DialogueCursor& cursor);
    // Re-resolves text and choice guards against the current world state.
    bool Refresh();

    [[nodiscard]] DialogueCursor Cursor() const;
    // Frame views borrow the story and text provider until the next mutation.
    [[nodiscard]] const DialogueFrame& Frame() const noexcept { return m_frame; }
    [[nodiscard]] DialogueStatus Status() const noexcept { return m_status; }
    [[nodiscard]] DialogueBlock Blocked() const noexcept { return m_blocked; }
    [[nodiscard]] bool Valid() const noexcept { return m_diagnostics.empty(); }
    [[nodiscard]] std::span<const DialogueDiagnostic> Diagnostics() const noexcept { return m_diagnostics; }

private:
    struct NodeRef {
        std::string_view id;
        usize index{};
    };

    struct StagedState;
    struct SettleResult;

    enum class Check : u8 { True, False, Invalid };

    [[nodiscard]] usize FindNode(std::string_view id) const noexcept;
    [[nodiscard]] Check CheckCondition(const DialogueCondition& condition, const StagedState& staged) const noexcept;
    [[nodiscard]] Check CheckConditions(std::span<const DialogueCondition> conditions,
                                        const StagedState& staged) const noexcept;
    [[nodiscard]] bool StageEffects(std::span<const DialogueEffect> effects, StagedState& staged) const;
    [[nodiscard]] bool CommitStaged(StagedState& staged) const;
    [[nodiscard]] SettleResult Settle(usize start, StagedState& staged) const;
    [[nodiscard]] bool ApplySettle(usize start, StagedState& staged);
    void ResolveText(std::string_view key, std::string_view& text, bool& resolved) const noexcept;
    void RebuildFrame();
    bool Block(DialogueBlock reason, usize node, bool has_node);

    static constexpr usize kNoNode = static_cast<usize>(-1);

    const DialogueStory* m_story{};
    DialogueContext m_context{};
    std::string m_locale;
    std::vector<NodeRef> m_node_order;
    std::vector<DialogueDiagnostic> m_diagnostics;
    std::vector<DialogueChoiceView> m_choices;
    DialogueFrame m_frame;
    usize m_current{kNoNode};
    DialogueStatus m_status{DialogueStatus::Empty};
    DialogueBlock m_blocked{DialogueBlock::None};
};

} // namespace bof3
