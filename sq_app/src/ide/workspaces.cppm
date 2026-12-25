// sqIDE: the Workspaces screen (docs/design.md): every workspace under the
// home folder, as cards, newest first; tap one to open it.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   Workspaces      the model's part: asks square for the cards (`square
//                   --json find HOME`) at start and on ws.refresh, and opens
//                   one on ws.open: a .sq is exploded first (`square explode`,
//                   always: one is never worked on packed), then `square
//                   info` says what it is. The cards as ws.cards, the open
//                   one as ws.home, each with the commands it ran. For New:
//                   the templates sqpg knows (ws.templates, each with its
//                   parameters), and `sqpg new` (ws.create), which opens the
//                   workspace it made.
//   WorkspacesView  the widget: the cards as buttons in a list that scrolls,
//                   a workspace another holds indented under it, joined by
//                   a thin line (docs/plans/nested-workspaces.md; square
//                   lists it right after its holder, with "inside");
//                   a tap shows what one is and what can be done with it:
//                   Open (and Home), Terminal here, Export (.sq: ws.export),
//                   Close (the open one), Delete (asked twice: ws.remove).
//                   The left drawer moves between screens, the right one has
//                   this screen's: New, Refresh.
//   WorkspacesScreen  the screen: the root of sqIDE's stack.
//
// The terminal is not needed for any of it: the model runs square and sqpg
// itself, as programs from the prefix (they are packages); the design
// links libsquare later, when sqIDE's build builds it.

export module sqide:workspaces;

import sqterm;
import :ui;
import :scroller;

export namespace sqide {

namespace addresses {
/// Ask square again: the cards, as they are now.
inline constexpr sq::messaging::Key<void, sq::messaging::do_> refresh{"ws.refresh"};
/// Open the workspace at this path (a folder, or a .sq to explode first).
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> open{"ws.open"};
/// square's answer to `find` (its JSON, as written), with "said": what a
/// change to them said (an export, a delete), or {"error": "..."}.
inline constexpr sq::messaging::SnapshotKey cards{"ws.cards"};
/// A workspace packed into a .sq beside it (square pack): its folder.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> export_{"ws.export"};
/// A workspace (a folder, or a .sq) deleted: only one under the home folder.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> remove{"ws.remove"};
/// The open workspace: {"path", "info" (square info's), "ran": [commands]}, or
/// {"error", "ran"}; {"opening": path} while it is being opened.
inline constexpr sq::messaging::SnapshotKey home{"ws.home"};
/// Ask sqpg for the templates, each with its parameters (`sqpg show`).
inline constexpr sq::messaging::Key<void, sq::messaging::do_> templates{"ws.templates"};
/// {"templates": [sqpg show's, ...], "kits": [sqpg list kit's], "packages": [...]},
/// or {"error": "..."}.
inline constexpr sq::messaging::SnapshotKey template_list{"ws.template_list"};
/// Make a workspace: {"template": ID, "name": NAME, "params": {KEY: VALUE},
/// "kits": [ID, ...], "packages": [ID, ...]} (kits and packages optional).
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> create{"ws.create"};
/// What became of it: {"workspace": path, "ran": [...]} (then ws.home has
/// it, opened), or {"error": "...", "ran": [...]}; {"creating": NAME} first.
inline constexpr sq::messaging::SnapshotKey created{"ws.created"};
/// Add a kit (or package) to a workspace: {"path": PATH, "id": ID,
/// "on_conflict": "mine" | "theirs" | "beside" (optional)}. square adds it
/// (square add); then ws.home has the workspace again, its "note" what
/// square said; and when files it would change were edited here and
/// on_conflict was not given, "ask": {"kit": ID, "conflicts": [PATH, ...]}.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> add_kit{"ws.add_kit"};
/// Clone a git repository into the home folder (git clone), in a folder
/// named after it (clone_name), then open it as ws.open does. ws.home has
/// {"cloning": URL} first, and {"error", "ran"} when git could not.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> clone{"ws.clone"};
}  // namespace addresses

/// The model's part that knows the workspaces (sq::messaging::Composite).
class Workspaces final {
public:
    static constexpr std::array takes{addresses::refresh.name(),   addresses::open.name(),
                                      addresses::templates.name(), addresses::create.name(),
                                      addresses::add_kit.name(),   addresses::export_.name(),
                                      addresses::remove.name(),    addresses::clone.name()};

    explicit Workspaces(sqterm::Places places);

    void start(sq::messaging::Telegraph& t);
    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    /// `said`: what a change to the cards said, shown over them.
    void find(sq::messaging::Telegraph& t, std::string_view said = {});
    void export_workspace(sq::messaging::Telegraph& t, const std::string& path);
    void remove(sq::messaging::Telegraph& t, const std::string& path);
    /// `note`: a line for Home (what a change said), when there is one;
    /// `ask`: a question for Home, as JSON (an Add kit's conflicts).
    void open(sq::messaging::Telegraph& t, std::string path, std::string note = {},
              std::string ask = {});
    void add_kit(sq::messaging::Telegraph& t, std::string_view request);
    void templates(sq::messaging::Telegraph& t);
    void create(sq::messaging::Telegraph& t, std::string_view request);
    void clone(sq::messaging::Telegraph& t, std::string_view url);
    /// A program from the prefix's bin/ with `arguments` (each quoted): its
    /// exit status and what it wrote: stderr too, so its error says why,
    /// unless it answers in JSON on stdout alone (sqpg --json). `also`:
    /// more of the environment, as NAME=value words, each quoted.
    [[nodiscard]] std::pair<int, std::string> run(std::string_view program,
                                                  std::string_view arguments,
                                                  bool with_stderr = true,
                                                  std::string_view also = {}) const;
    [[nodiscard]] std::pair<int, std::string> square(std::string_view arguments) const {
        return run("square", arguments);
    }

    sqterm::Places places_;
};

/// The cards, as squared's widgets: a title, then a list that scrolls, each
/// card a button (a tap opens it) over a quiet label. UI thread only.
class WorkspacesView final : public sq::gui::Widget {
public:
    explicit WorkspacesView(sq::Stage& stage) noexcept;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    /// Its drawers over the whole of it.
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    /// Two fingers tapped: the keyboard (the drawers' Keyboard button too).
    /// Focusable and taking text, so the keyboard can be shown on it; it
    /// comes with Keyboard or two fingers, never with focus.
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    [[nodiscard]] bool wants_text_input() const noexcept override { return true; }
    [[nodiscard]] bool keyboard_on_focus() const noexcept override { return false; }

private:
    struct Card {
        std::string path;
        std::string form;  ///< "exploded" or "compressed"
        std::string id;
        std::string title;
        std::string version;
        std::string template_id;
        std::string inside;  ///< the workspace that holds it (square's "inside"), or ""
    };

    void read_cards(std::string_view json);
    /// The list made again from the cards (or the message).
    void show_cards();
    void open(const std::string& path);
    /// A card tapped: a sheet with what it is and what can be done with it.
    void ask(const Card& card);
    /// Delete's second question: the folder and all in it go.
    void ask_remove(const Card& card);
    /// Clone: a sheet that asks for a git URL.
    void ask_clone();
    /// A sheet titled `title`, its actions told to sheet_ran.
    [[nodiscard]] std::unique_ptr<sq::gui::Sheet> new_sheet(std::string_view title);
    enum SheetAction : std::uint32_t { open_action = 1, clone_action, remove_action };
    static void sheet_ran(void* context, sq::gui::Sheet& sheet, std::uint32_t id);

    sq::Stage& stage_;
    Drawers drawers_;
    sq::gui::Table* body_ = nullptr;
    Scroller* scroll_ = nullptr;  ///< dragged from anywhere, a card included
    std::uint64_t sequence_ = 0;
    bool have_cards_ = false;
    std::vector<Card> cards_;
    std::string message_;        ///< square's error, or "no workspaces"
    std::string said_;           ///< what a change to the cards said (an export, a delete)
    Card asked_;                 ///< the card its sheet is about
    sq::gui::SheetSlot sheets_;  ///< a card's sheet, Delete's or Clone's
};

/// The screen: the root of sqIDE's stack.
struct WorkspacesScreen {
    static constexpr std::string_view name = "workspaces";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_workspaces(sq::Stage& stage);

/// The folder a clone of `url` goes in: its last part, without ".git" (for
/// https://host/owner/name.git and git@host:owner/name, "name"); "" when
/// that is no name a folder can have.
[[nodiscard]] std::string clone_name(std::string_view url);
/// `s` in single quotes for the shell, each ' as '\''.
[[nodiscard]] std::string shell_quoted(std::string_view s);
/// `s` as a JSON string, quotes and all.
[[nodiscard]] std::string json_string(std::string_view s);
/// A JSON value's text, or "" (missing, or not a string).
[[nodiscard]] std::string text_of(const sq::data::JsonValue* value);

}  // namespace sqide
