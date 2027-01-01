// sqIDE: Refactors, the model's part that plans and makes changes to many
// files at once for Code: sqedit's recipes (:SqRefactor), :SqReplace's look
// through the workspace, and a plan with moves made on the disk. Each is a
// job (Telegraph::work): no frame waits for it, and a plan asked for stops
// the one before it.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   refactor.list     a workspace: its recipes asked of sqedit
//   refactor.recipes  a RecipeList, to Code
//   refactor.plan     a PlanAsk: what would change, nothing changed yet
//   refactor.planned  a ReplacePlan, to Code: shown for a yes
//   refactor.apply    a ReplacePlan to make, by sqedit (one with moves; one
//                     without is made by Code, in the files it has open)
//   refactor.made     a RefactorMade, to Code

export module sqide:refactors;

import sqterm;
import :programs;
import sq.code;
import sq.data;
import sq.text;

export namespace sqide {

/// A file's changes as planned: the file as it was (its stamp), and the
/// edits that make them.
struct PlannedFile {
    std::string path;
    sq::text::TextStamp stamp;
    std::vector<sq::code::TextEdit> edits;
};

/// What would change: the files, a line for each of the first changes (what
/// Code's sheet shows), or why none.
struct ReplacePlan {
    std::string root;  ///< the workspace it is for
    std::vector<PlannedFile> files = {};
    std::vector<std::string> shown = {};
    std::size_t count = 0;
    std::size_t looked_at = 0;
    bool cut = false;  ///< more files than are looked through
    std::string failed = {};
    /// A refactor's: the files it moves (from, to), and its plan as sqedit
    /// gave it, sent back to make it; what to say when it changes nothing.
    std::vector<std::pair<std::string, std::string>> moves = {};
    sq::data::JsonValue sqedit_plan{};
    std::string nothing = {};
};
/// The most files :SqReplace looks through.
inline constexpr std::size_t replace_most_files = 20000;

/// A sqedit recipe to plan (`name`), or, without one, a text to replace.
struct PlanAsk {
    std::string root;
    std::string name = {};
    std::vector<std::string> args = {};
    std::string what = {};
    std::string with = {};
    bool pattern = false;  ///< `what` is a pattern, not a text
};

/// sqedit's recipes, as recipe.list gives them.
struct Recipe {
    std::string name;
    std::string summary = {};
    std::vector<std::string> args = {};
};
struct RecipeList {
    std::string root;
    std::vector<Recipe> recipes = {};
    std::string failed = {};  ///< why there are none (no sqedit, one too old)
};

/// A refactor made: the moves to follow.
struct RefactorMade {
    std::string root;
    std::vector<std::pair<std::string, std::string>> moves = {};
    std::size_t count = 0;
    std::string failed = {};
};

namespace addresses {
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> recipes_ask{
    "refactor.list"};
inline constexpr sq::messaging::ParcelKey<RecipeList> recipes{"refactor.recipes"};
inline constexpr sq::messaging::ParcelKey<PlanAsk> plan_ask{"refactor.plan"};
inline constexpr sq::messaging::ParcelKey<ReplacePlan> planned{"refactor.planned"};
inline constexpr sq::messaging::ParcelKey<ReplacePlan> plan_apply{"refactor.apply"};
inline constexpr sq::messaging::ParcelKey<RefactorMade> refactor_made{"refactor.made"};
}  // namespace addresses

/// sqedit's plan shape (`replace.plan`, a plugin's `edits`) read into `plan`
/// (its root says where), each file checked against the disk. A job's.
void read_plan(const sq::data::JsonValue& result, ReplacePlan& plan, const std::stop_token& stop);

/// The model's part.
class Refactors final {
public:
    static constexpr auto takes = sq::messaging::names_of(
        addresses::recipes_ask, addresses::plan_ask, addresses::plan_apply);

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    sq::messaging::Job listing_;
    sq::messaging::Job planning_;
};

}  // namespace sqide
