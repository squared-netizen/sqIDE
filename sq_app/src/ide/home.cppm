// sqIDE: the open workspace's Home (docs/design.md): what it is, a button
// for each thing its build can do, and what the last one wrote.
//
// This file is sqIDE's own (sqterm has none of it).
//
// Real widgets: labels, a column of cards across the screen
// (docs/plans/home-cards.md), and the run's output.
//
//   The cards, each a squared Card whose buttons are what it does; a tap on
//   a card's body runs nothing. Open first (Code, GUI editor when the
//   workspace has layouts, Terminal here, the workspace that holds this
//   one), then Build (Build debug, Build release), Run (Run and Install,
//   each debug and release), Test, as sqmake's verbs for this build file
//   say, each with the build.lua actions whose group names it; then the
//   build file's own groups in the order they come, Other last. Each card's
//   lines say what its actions do (their desc). A tap runs the command in
//   the workspace through the Runner, which does not hold the model up; its
//   output fills the area below as it comes, and stays at its end unless it
//   is dragged back (back at its end, it follows again). A tap on a
//   compiler's problem opens its file there, in Code. While one runs,
//   another waits, and Stop is under its output, in a thumb's reach (gone
//   when it ends). The right drawer: Terminal here, Refresh.

export module sqide:home;

import sqterm;
import sq.code;
import :ui;
import :play;
import :plugin_calls;

export namespace sqide {

/// Home shown, and its `verb`'s button (build, run, test, install) tapped
/// once it has them: what Code's Run and Build do.
void run_on_home(sq::Stage& stage, std::string verb);
/// `argv` run on Home under `title` (a plugin's `run` answer), as a verb's is.
void run_argv_on_home(sq::Stage& stage, std::vector<std::string> argv, std::string title);

/// A compiler's problem in a run's output (squared's reading of it): its
/// file, line, column, severity and message.
using Problem = sq::code::BuildProblem;

/// A run's output, as SelectableText shows it (its lines joined by '\n'),
/// each line with its problem, if it is one ("src/main.cpp:12:5: error:
/// ..."). UI thread only.
class OutputLines {
public:
    /// All of it. While a run goes on its output only grows: when `text`
    /// begins with every whole line read last time, those are kept and only
    /// what came after them is read, so a build's next line costs that line,
    /// not the whole output again. Anything else is read anew.
    void set(std::string_view text);
    /// Its lines, joined, without '\r' or trailing blank lines.
    [[nodiscard]] const std::string& text() const noexcept { return text_; }
    /// The line byte `offset` of text() is on.
    [[nodiscard]] std::size_t line_at(std::size_t offset) const noexcept;
    /// Line `index`'s problem; nullptr when it is none.
    [[nodiscard]] const Problem* problem(std::size_t index) const noexcept;
    /// Its errors and warnings (notes are tappable, not counted).
    [[nodiscard]] std::size_t problem_count() const noexcept { return counted_; }
    /// Every problem with a place, in the order they came.
    [[nodiscard]] const std::vector<Problem>& problems() const noexcept { return problems_; }
    /// Its errors (severity 1) and warnings (2), each counted once.
    [[nodiscard]] std::size_t errors() const noexcept { return errors_; }
    [[nodiscard]] std::size_t warnings() const noexcept { return warnings_; }
    /// The build's last step line, sqmake's "[N/M] ...": N and M; 0 and 0
    /// before one.
    [[nodiscard]] std::uint32_t step() const noexcept { return step_; }
    [[nodiscard]] std::uint32_t steps() const noexcept { return steps_; }
    /// Only the lines whose problem has `severity` (1 errors, 2 warnings),
    /// each followed by the lines that belong to it (its code and caret, its
    /// notes) until the next problem or step line; the rest of `text` left
    /// out. What Home shows when its error or warning count is tapped.
    [[nodiscard]] static std::string only(std::string_view text, std::uint8_t severity);

private:
    std::string text_;
    std::vector<std::size_t> line_start_;  ///< where each line begins in text_
    std::vector<int> line_problem_;        ///< an index into problems_, or -1
    std::vector<Problem> problems_;
    std::size_t counted_ = 0;
    std::size_t errors_ = 0;
    std::size_t warnings_ = 0;
    std::uint32_t step_ = 0;
    std::uint32_t steps_ = 0;
    /// What the whole lines read so far left: set() goes on from here when
    /// the next text begins with the same `raw_done_` bytes (their hash).
    struct Kept {
        std::size_t raw_done = 0;
        std::uint64_t raw_hash = 0;
        std::size_t text_size = 0;
        std::size_t lines = 0;
        std::size_t problems = 0;
        std::size_t counted = 0;
        std::size_t errors = 0;
        std::size_t warnings = 0;
        std::uint32_t step = 0;
        std::uint32_t steps = 0;
    };
    Kept kept_{};
};

/// The open workspace, drawn from the model's ws.home and run.output. UI
/// thread only.
class HomeView final : public sq::gui::Widget {
public:
    /// Wider than this many times its height: the cards and the output
    /// side by side (landscape), not stacked.
    static constexpr float landscape_ratio = 1.2F;
    /// Where the cards and the output are (tests: the layout both ways up).
    [[nodiscard]] sq::gui::Rectangle cards_area() const noexcept { return bounds_of(cards_pane_); }
    [[nodiscard]] sq::gui::Rectangle output_area() const noexcept {
        return bounds_of(output_pane_);
    }
    [[nodiscard]] static sq::gui::Rectangle bounds_of(const sq::gui::Actor* a) noexcept {
        return a == nullptr ? sq::gui::Rectangle{}
                            : sq::gui::Rectangle{a->x(), a->y(), a->width(), a->height()};
    }

    explicit HomeView(sq::Stage& stage) noexcept;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    /// Its widgets, then its drawers over the whole of it.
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
    struct Action {
        /// What a tap does: runs argv (through the Runner), or shows a screen.
        enum class Does : std::uint8_t {
            run,
            code,
            editor,
            import_key,
            new_key,
            console,          ///< sqmake console: asks first unless a console build is installed
            console_rebuild,  ///< the ask's yes: sqmake --debug run, then the Console
            console_cancel,   ///< the ask's no
            kit_mine,         ///< Add kit's files edited here: keep them
            kit_theirs,       ///< take the kit's
            kit_beside,       ///< the kit's beside them, as .new
            kit_cancel,       ///< not added
            holder,           ///< open the workspace that holds this one (argv: its path)
            terminal,         ///< the terminal, at the workspace's root
            plugin,           ///< a plugin's command, run in Code (argv: its Ex line)
        };
        std::string label;
        std::vector<std::string> argv;  ///< what it runs
        Does does = Does::run;
        /// The card it is a button on: one of Home's own (kit, console,
        /// key, open, build, run, test) or a build.lua action's group
        /// (sqmake's plan; "other" when it names none).
        std::string card{};
        std::string description{};  ///< what it does, from build.lua (an action's desc)
        std::string verb{};         ///< sqmake's verb it runs (build, run, ...), or ""
        bool debug = false;         ///< with --debug
        /// A run waits while another runs; Code and the GUI editor do not.
        [[nodiscard]] bool runs() const noexcept {
            return does == Does::run || does == Does::new_key || does == Does::console ||
                   does == Does::console_rebuild;
        }
    };

    /// The workspace's own nvim session (term.open_session), shown; with a
    /// file, at that line (a problem tapped): through nvim's socket when it
    /// runs (ed.goto), else started there.
    void open_code(std::string_view file = {}, std::int64_t line = 0);
    void output_tapped(sq::gui::SelectableText& text, std::size_t offset) noexcept;

    void read_home(std::string_view json);
    void read_home_json(std::string_view json);
    /// The signing key's buttons and line, while an Android app has none
    /// (~/.android/apkpack.pem, this app's home): Import key (a file from
    /// shared storage, copied in, never over one) and New key (apkpack keygen).
    void key_buttons();
    void import_key();
    void key_chosen(std::string_view path) noexcept;
    /// The play window's Run followed while Home is shown (its build is on
    /// the Run card): what came of it said.
    void follow_play();
    /// On the message line, until a button is pressed or another is opened.
    void say(std::string said);
    void read_output(std::string_view json);
    void run(std::size_t action);
    /// argv through the Runner, under the title; what it was kept, for when it ends.
    void start(const std::vector<std::string>& argv, const std::string& title);
    /// Add kit's ask answered: added again, keeping mine, taking the kit's
    /// or writing them beside; or not added.
    void answer_kit(Action::Does does);
    /// Console, with no console build installed: the ask's line and its two
    /// buttons (Rebuild as console build, Cancel); `false` takes them away.
    void ask_console(bool shown);
    /// What Home last installed here (build/dev/installed): "debug" (a
    /// console build), "release", or "" (not known: installed elsewhere).
    [[nodiscard]] std::string installed() const;
    void set_installed(std::string_view kind) const;
    /// The widgets made again from what is known.
    void show_actions();
    void show_state();

    sq::Stage& stage_;
    Drawers drawers_;
    sq::gui::Table* body_ = nullptr;
    sq::gui::Label* title_label_ = nullptr;
    sq::gui::SelectableText* subtitle_label_ = nullptr;
    /// The cards, a column in a pane of their own that scrolls.
    sq::gui::ScrollPane* cards_pane_ = nullptr;
    sq::gui::Table* cards_ = nullptr;
    /// A card shown: which of buttons_ its action buttons are, in order.
    struct Shown {
        HomeView* home = nullptr;
        std::vector<std::size_t> actions;
    };
    std::vector<std::unique_ptr<Shown>> shown_;
    static void card_action(Shown* shown, std::size_t index) noexcept;
    static constexpr std::size_t no_tap = static_cast<std::size_t>(-1);
    std::size_t tapped_ = no_tap;  ///< a card's button tapped, run at the next act
    /// The state and command lines, over the output.
    sq::gui::Table* tail_ = nullptr;
    /// The run's line (Jesse, 2026-12-27: "A line on the card, a tab"): a
    /// card with what runs and its step, a bar, and buttons for its errors
    /// (red), its warnings (orange) and the whole output.
    sq::gui::Card* run_card_ = nullptr;
    sq::gui::ProgressBar* progress_ = nullptr;
    /// What the output shows: nothing (its tab closed), all of it, or only
    /// the errors or the warnings.
    enum class OutputShows : std::uint8_t { none, all, errors, warnings };
    OutputShows output_shows_ = OutputShows::none;
    /// The run card's buttons, in order: what each shows.
    std::vector<OutputShows> run_buttons_;
    std::string raw_output_;  ///< the run's whole output, as the Runner gives it
    OutputLines all_;         ///< all of it read: its counts and its step
    void run_card_tapped(std::size_t index) noexcept;
    /// The output's text again, for what is shown.
    void show_output();
    sq::gui::SelectableText* message_label_ = nullptr;
    sq::gui::SelectableText* state_label_ = nullptr;
    sq::gui::SelectableText* command_label_ = nullptr;
    // The output: wrapped, never cut; a tap opens a problem's line; it
    // selects as every squared text does (a hold, handles, a tap to grow,
    // Copy in the menu). It follows the end until a finger scrolls
    // it back, and again once it is back at the end.
    sq::gui::ScrollPane* output_pane_ = nullptr;
    sq::gui::SelectableText* output_text_ = nullptr;
    bool output_follows_ = true;
    float output_end_ = 0.0F;          ///< its scroll at the end, at the last layout
    bool copied_ = false;              ///< said in the state line until the output changes
    sq::gui::Button* stop_ = nullptr;  ///< under the output, while one runs

    std::uint64_t home_sequence_ = 0;
    bool have_home_ = false;
    std::uint64_t output_sequence_ = 0;
    bool have_output_ = false;

    std::string path_;
    std::string title_;
    std::string subtitle_;  ///< id, version, what it was made from
    std::string holder_;    ///< the workspace that holds this one (square info's "inside"), or ""
    std::vector<Action> buttons_;
    /// The plugins' commands a card shows (PluginCommand::home), as of this
    /// catalog version: added again when it moves.
    std::uint64_t plugins_seen_ = 0;
    void plugin_buttons();
    std::vector<std::string> ran_;  ///< "ran: square ..." lines, from opening it
    std::string message_;           ///< opening, or square's error
    std::string key_path_;          ///< where an Android app's signing key goes; empty: none needed
    std::string key_said_;          ///< what became of an import
    std::string asked_kit_;         ///< Add kit's, while Home asks about files edited here

    std::string run_title_;
    std::string run_command_;
    std::string run_state_;  ///< "" (none yet), running, done, failed, stopped
    int run_status_ = 0;
    /// What plugins and the play window answer, taken while this Home is.
    std::array<sq::Taken, 2> takes_;
    std::string play_said_;                        ///< the last of it, for the message line
    std::string told_;     ///< what say() said last: still so when ws.home is read again
    std::string told_of_;  ///< the workspace it is about
    std::uint64_t play_seen_ = ~std::uint64_t{0};  ///< play_now's version, as last shown
    void plugin_answered(PluginAnswer answer);
    std::vector<std::string> started_;  ///< what Home started last, while it runs
    bool started_running_ = false;      ///< its output said running (not the last run's end)
    bool console_after_ = false;        ///< the Console, once the console build is in
    OutputLines output_;
};

/// The screen: over Workspaces, once one is open.
struct HomeScreen {
    static constexpr std::string_view name = "home";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_home(sq::Stage& stage);

}  // namespace sqide
