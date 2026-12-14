// sqIDE: the open workspace's Home (docs/design.md): what it is, a button
// for each thing its build can do, and what the last one wrote.
//
// This file is sqIDE's own (sqterm has none of it).
//
// Real widgets (the design doc's "sqIDE rebuild", Sprint 2): labels, the
// buttons in a Flow, and the output in a read-only TextArea.
//
//   The buttons: sqmake's verbs for this build file (Build always; Run,
//   Test, Install as it says) and its actions, from ws.home, after Code
//   (the workspace's own nvim, in a session of its own) and GUI editor
//   (when the workspace has layouts, sq/layouts/). A tap runs
//   `sqmake VERB` in the workspace through the Runner, which does not hold
//   the model up; its output fills the area below as it comes, and stays
//   at its end unless it is dragged back (back at its end, it follows
//   again). A tap on a compiler's problem opens its file there, in Code.
//   While one runs, Stop under its output, in a thumb's reach (gone when
//   it ends). The right drawer: Terminal here, Refresh.

export module sqide:home;

import sqterm;
import sq.code;
import :ui;

export namespace sqide {

/// Home shown, and its `verb`'s button (build, run, test, install) tapped
/// once it has them: what Code's Run and Build do.
void run_on_home(sq::Stage& stage, std::string verb);

/// A compiler's problem in a run's output (squared's reading of it): its
/// file, line, column, severity and message.
using Problem = sq::code::BuildProblem;

/// A run's output as the lines a TextArea shows, each with its problem, if
/// it is one ("src/main.cpp:12:5: error: ..."). UI thread only.
class OutputLines final : public sq::gui::TextModel {
public:
    /// All of it anew.
    void set(std::string_view text);
    [[nodiscard]] std::size_t line_count() const noexcept override {
        return std::max<std::size_t>(1, lines_.size());
    }
    [[nodiscard]] std::string_view line(std::size_t index) const noexcept override {
        return index < lines_.size() ? std::string_view(lines_[index]) : std::string_view();
    }
    [[nodiscard]] std::uint64_t version() const noexcept override { return version_; }
    /// Line `index`'s problem; nullptr when it is none.
    [[nodiscard]] const Problem* problem(std::size_t index) const noexcept;
    /// Its errors and warnings (notes are tappable, not counted).
    [[nodiscard]] std::size_t problem_count() const noexcept { return counted_; }
    /// Every problem with a place, in the order they came.
    [[nodiscard]] const std::vector<Problem>& problems() const noexcept { return problems_; }

private:
    std::vector<std::string> lines_;
    std::vector<int> line_problem_;  ///< an index into problems_, or -1
    std::vector<Problem> problems_;
    std::size_t counted_ = 0;
    std::uint64_t version_ = 0;
};

/// The output's TextArea: read-only, and it says which line a tap (not a
/// drag) landed on. It follows the output's end until a finger moves it.
class OutputArea final : public sq::gui::TextArea {
public:
    using Tapped = void (*)(void* context, std::size_t line) noexcept;
    OutputArea(Tapped tapped, void* context) noexcept : tapped_(tapped), context_(context) {}
    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// A tap's line is known here (TextArea measures it at its layout).
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    /// The caret to the last line, shown; following again.
    void follow() noexcept;
    /// Moved by a finger since it last followed.
    [[nodiscard]] bool moved() const noexcept { return moved_; }
    /// Its last line in view.
    [[nodiscard]] bool at_end() const noexcept;

private:
    Tapped tapped_;
    void* context_;
    float down_y_ = 0.0F;
    bool dragged_ = false;
    bool tapped_now_ = false;
    bool moved_ = false;
};

/// The open workspace, drawn from the model's ws.home and run.output. UI
/// thread only.
class HomeView final : public sq::gui::Widget {
public:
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
        };
        std::string label;
        std::vector<std::string> argv;  ///< what it runs
        Does does = Does::run;
        /// Its button while shown.
        sq::gui::Button* button = nullptr;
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
    static void line_tapped(void* context, std::size_t line) noexcept;

    void read_home(std::string_view json);
    void read_home_json(std::string_view json);
    /// The signing key's buttons and line, while an Android app has none
    /// (~/.android/apkpack.pem, this app's home): Import key (a file from
    /// shared storage, copied in, never over one) and New key (apkpack keygen).
    void key_buttons();
    void import_key();
    static void key_chosen(void* context, std::string_view path) noexcept;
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
    sq::gui::Label* subtitle_label_ = nullptr;
    sq::gui::Flow* actions_ = nullptr;
    sq::gui::Label* message_label_ = nullptr;
    sq::gui::Label* state_label_ = nullptr;
    sq::gui::Label* command_label_ = nullptr;
    OutputArea* output_area_ = nullptr;
    sq::gui::Button* stop_ = nullptr;  ///< under the output, while one runs

    std::uint64_t home_sequence_ = 0;
    bool have_home_ = false;
    std::uint64_t output_sequence_ = 0;
    bool have_output_ = false;

    std::string path_;
    std::string title_;
    std::string subtitle_;  ///< id, version, what it was made from
    std::vector<Action> buttons_;
    std::vector<std::string> ran_;  ///< "ran: square ..." lines, from opening it
    std::string message_;           ///< opening, or square's error
    std::string key_path_;          ///< where an Android app's signing key goes; empty: none needed
    std::string key_said_;          ///< what became of an import
    std::string asked_kit_;         ///< Add kit's, while Home asks about files edited here

    std::string run_title_;
    std::string run_command_;
    std::string run_state_;  ///< "" (none yet), running, done, failed, stopped
    int run_status_ = 0;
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
