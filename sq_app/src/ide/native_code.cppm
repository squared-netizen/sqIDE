// sqIDE: Code without Vim keys: squared's own code view (sq.code's
// CodeView), not nvim's grid (the reference: "sqIDE Code Screen:
// Reference").
//
//   The code, the whole height: a file of any size (mapped, its lines found
//   by a thread of their own), edited (EditText: the edits laid over the
//   mapping), line numbers, the current line's band, indent guides, smooth
//   scroll and fling, a pinch that zooms the code smoothly (its size kept
//   for the workspace).
//   Under it, over the keyboard where the thumbs are: the open files' tabs
//   (a dot on one with unsaved changes; held, Close Current, Close Others,
//   Close All: a close that would lose unsaved changes asks first, Save and
//   close or Close without saving), and the symbol row when Settings has it
//   on (off by default): → = . '' "" () {} [] ; a pair puts both halves in,
//   the caret between. Under them, while the soft keyboard is up and
//   Settings' key row is on: Esc, Tab, Ctrl (held for one key: the row's
//   own, or with Vim keys the next one typed), the arrows and ':'.
//   Saving is by hand (the right drawer's Save, Ctrl+S); Settings' Autosave
//   saves two seconds after the typing stops. A save that fails says why
//   over the tabs (nvim's error, with Vim keys).
//   A file changed on the disk while it is open (git, a formatter): read
//   again when it has no edits here; when it has, said over the tabs, and a
//   save asks first, Overwrite or Reload (nvim's own question, with Vim keys).
//   With Vim keys, a paste goes to nvim whole (nvim_paste), not as keys.
//
// The glyphs are the terminal's (JetBrains Mono, sqterm::Glyphs), the
// colours the look's (the skin's code style). The files are the process's:
// a rotation makes the widget again, not the files or their edits.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:native_code;

import sqterm;
import :ui;
import :play;
import :scroller;
import :completion_list;
import :file_tree;
import :commands;
import :plugins;
import :libraries;
import sq.code;
import sq.data;
import sq.nvim;
import sq.text;

export namespace sqide {

// Code's settings, each declared once: Settings' Code section shows these
// entries, and Code reads each through its entry (get_bool, get_number), so
// a default or a range is said in one place.

/// Whether Code is nvim's (Vim keys, the default) or the native view.
inline constexpr auto code_vim = sq::SettingEntry::toggle("code.vim", "Vim keys (neovim)", true);
/// Vim keys shown in the terminal-grid view of before (off: the native view, nvim behind it).
inline constexpr auto code_grid =
    sq::SettingEntry::toggle("code.grid", "Vim in the terminal-grid view (as before)", false);
/// Save two seconds after the typing stops (off: by hand).
inline constexpr auto code_autosave =
    sq::SettingEntry::toggle("code.autosave", "Autosave", false);
/// The symbol row under the tabs (off by default).
inline constexpr auto code_symbols =
    sq::SettingEntry::toggle("code.symbols", "Symbol row under the tabs", false);
/// Columns a tab takes (4 by default, 1 to 8).
inline constexpr auto code_tab_width =
    sq::SettingEntry::number("code.tab_width", "Tab width", 1.0, 8.0, 1.0, 4.0);
/// Tab and new indents put in tabs (off by default: spaces).
inline constexpr auto code_indent_tabs =
    sq::SettingEntry::toggle("code.indent_tabs", "Indent with tabs", false);
/// Typing an opening bracket or quote puts its closer after it (on by default).
inline constexpr auto code_auto_close =
    sq::SettingEntry::toggle("code.auto_close", "Close brackets and quotes", true);
/// Long lines wrapped at the view's edge (on by default, 2026-12-28: a line cut
/// at the right edge gave no sign there was more; off, the view scrolls across).
inline constexpr auto code_wrap =
    sq::SettingEntry::toggle("code.wrap", "Wrap long lines", true);

/// Show `file` (a workspace's, relative to it or absolute; empty: the one
/// shown, or the workspace's main.cpp) natively, at `line` (1-based; 0: where
/// it was). Opened beside the files open already. False when a file named
/// cannot be mapped; with none named and no main.cpp, Code with no tab. UI
/// thread.
/// A file or folder renamed or deleted outside Code (the drawers' file
/// tree): Code's open files follow it, as a move in Code's own tree does.
void files_moved(const std::string& from, const std::string& to);
bool open_native_file(sq::Stage& stage, const std::string& workspace, const std::string& file,
                      std::int64_t line);

/// What the Commands panel (in every left drawer, and the terminal's
/// right) asks of Code: a line run, a line's pane (`pin`: its index among
/// the pins; at `at`, in the root's units, where the finger was on Code, or
/// a third of the way down), or the Commands pane. Taken as Code acts, so
/// from any screen: the caller shows Code (code_editor's start_drawers).
enum class CodeAsk : std::uint8_t { run, hold, pane };
struct CodeAt {
    float x = 0.0F;
    float y = 0.0F;
};
/// `from_home`: a Home button's line, so one Code cannot run sends its
/// reason back to Home, which is shown again, rather than leaving Code shown.
void ask_code(CodeAsk ask, std::string line = {}, std::optional<std::size_t> pin = std::nullopt,
              std::optional<CodeAt> at = std::nullopt, bool from_home = false);
/// What ask_code left for Code forgotten (Code could not be shown).
void forget_code_ask() noexcept;

/// `nvim` asked to quit, unless a buffer has unsaved changes or a terminal's
/// job is running: then it stays, and they with it.
void quit_nvim_if_saved(sq::nvim::NvimClient& nvim);

/// `nvim` ended now, whatever it holds: its buffers written first (`save`;
/// one that cannot be written keeps it running, with the rest written),
/// else their changes dropped. Its terminals' jobs end with it.
void end_nvim(sq::nvim::NvimClient& nvim, bool save);

/// The grid view's nvims, for the native view to ask about when the view
/// changes to it: one asked to quit and still running holds unsaved
/// changes or a terminal's job.
struct GridNvims {
    /// The workspaces whose grid view nvim is still running.
    std::function<std::vector<std::string>()> running;
    /// One ended (end_nvim): written first (`save`), else dropped.
    std::function<void(const std::string& workspace, bool save)> end;
};

/// `workspace`'s native Code helpers stopped, as Code goes to another
/// workspace or the grid view: its language server (started again with its
/// next C or C++ file), and its nvim unless something in it is unsaved
/// (started again when Vim keys need it).
void stop_native_helpers(const std::string& workspace);

/// The widget: the file shown, its tabs, the screens' drawers.
class NativeCode final : public sq::gui::Widget {
public:
    /// nvim was sent a key, text or a tap: every frame for a moment, so its
    /// answer shows as soon as it comes (not at the next quarter second).
    void woken() noexcept;
    /// At `percent` of `font_units` logical units: Settings' Code font size,
    /// which a pinch sets too (followed when Settings changes it).
    /// `grid`: the grid view's nvims (it was shown before), asked about a
    /// moment after.
    NativeCode(sq::Stage& stage, float font_units, int percent, GridNvims grid = {});
    ~NativeCode() override;
    NativeCode(const NativeCode&) = delete;
    NativeCode& operator=(const NativeCode&) = delete;
    NativeCode(NativeCode&&) = delete;
    NativeCode& operator=(NativeCode&&) = delete;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;

protected:
    /// A key or a touch on its way to the view: nvim's or the server's to
    /// answer, so the frames that take the answer come (PipeFrames).
    void input_capture(sq::gui::InputEvent& event) override;

private:
    /// sqterm's glyphs, as a CodeView asks for them.
    class Glyphs final : public sq::code::CodeGlyphs {
    public:
        Glyphs(sq::Stage& stage, sqterm::Glyphs& glyphs) noexcept
            : stage_(stage), glyphs_(glyphs) {}
        bool prepare(std::uint16_t pixels) override;
        [[nodiscard]] sq::font::FontMetrics metrics() const noexcept override {
            return glyphs_.metrics();
        }
        [[nodiscard]] std::optional<sq::font::AtlasGlyph> glyph(
            char32_t code, sq::font::GlyphStyle style) noexcept override {
            return glyphs_.glyph(code, style);
        }
        [[nodiscard]] std::uint32_t generation() const noexcept override {
            return glyphs_.generation();
        }
        void upload() noexcept override { glyphs_.upload(); }
        [[nodiscard]] const sq::graphics::Texture& texture() const noexcept override {
            return glyphs_.texture();
        }

    private:
        sq::Stage& stage_;
        sqterm::Glyphs& glyphs_;
    };

    /// The shown file's edits written; why not in the status line when they cannot be.
    void save();
    /// Every open file's edits written (before a build).
    void save_all();
    /// sqIDE's own commands, by their Ex names (`:SqBuild`).
    void make_commands();
    /// One of sqIDE's own commands run, by its Ex name, with what followed
    /// it (`args`); false when there is none, or it takes no arguments and
    /// was given some.
    bool run_command(std::string_view name, std::string_view args = {});
    /// Why `:name` is not a command here, for the status line: plugins off,
    /// still being read, or not offered (and the first plugin that failed).
    [[nodiscard]] std::string why_no_command(std::string_view name) const;
    /// The Commands pane shown (`shown`) in the code's place, or left.
    void show_commands(bool shown);
    /// A command tapped, in the drawer or the pane: run with its last
    /// arguments; one that needs arguments and has none yet opens its form.
    void use_command(std::string line);
    /// A command held: its pane where the finger is (`pin`: its place among the pins).
    void hold_command(const std::string& line, float root_x, float root_y,
                      std::optional<std::size_t> pin);
    /// Whether `name` (`SqRefactor`, `substitute`) is offered a form for
    /// its arguments: sqIDE's own that take some, and Neovim's.
    [[nodiscard]] bool takes_arguments(std::string_view name) const;
    /// The question about the grid view's nvims still running (`grid_`).
    void ask_grid();
    static void grid_chosen(void* context, std::uint32_t id);
    /// Go to line: a sheet asking which line (1 to the last), the caret put
    /// at its start (with Vim keys, nvim's `<n>G`).
    void go_to_line();
    /// Find and replace: a sheet with what to find and what to put in its
    /// place, kept up while the caret moves from one to the next (with Vim
    /// keys, nvim's search, `cgn` and `:s`).
    void open_find();
    /// `what` found next (or, `back`, before) the selection, selected; how
    /// many there are, said in `said`.
    void find_next(std::string_view what, bool back, sq::gui::SelectableText& said);
    /// find_next with `what` read as a pattern (sq.text's, as sqedit's):
    /// the match found next or before, selected (with Vim keys, nvim's
    /// cursor put at its start).
    void find_pattern_next(std::string_view what, bool back, sq::gui::SelectableText& said);
    /// Find's Replace (`all`: Replace all) with `what` a pattern and `with`
    /// its replacement ({1}, {name}, {0}): made in the text as one undo step
    /// (with Vim keys, in nvim's buffer).
    void replace_pattern(std::string_view what, std::string_view with, bool all,
                         sq::gui::SelectableText& said);
    /// :SqReplace: what to find and what to put in its place, in every file
    /// of the workspace; Preview plans the changes (on a thread of their own)
    /// and shows each, and only then are they made.
    void ask_replace();
    /// The changes planned on a thread (plan_replace), what was typed in
    /// ask_replace's sheet read; the sheet that shows them once it is done.
    void plan_replace(std::string what, std::string with, bool pattern);
    void follow_replace();
    /// The planned changes made, as a rename's are (an undo step a file),
    /// when every file is still as it was planned: else none, and said. A
    /// refactor that moves files is made by sqedit (replace.apply: every
    /// file or none, then the moves), its tabs following (follow_refactor).
    void apply_replace();
    /// :SqRefactor: one of sqedit's recipes (`sqedit recipe`, refactors in
    /// Lua) run over the workspace, `line` its name and arguments (`module
    /// app.net app.network`), planned on a thread and shown as :SqReplace's
    /// changes are, made only then. Empty: a sheet lists the recipes.
    void refactor(std::string_view line);
    /// The workspace's recipes asked of sqedit (recipe.list, on a thread):
    /// :SqRefactor's first argument completes from their names.
    void ask_recipes();
    void follow_recipes();
    /// The plugins' commands taken in when they change: in commands_ after
    /// sqIDE's own, in the Commands sheet, and given to nvim again.
    void follow_plugins();
    /// A plugin's command run with a line's words as its arguments, off the UI thread.
    void run_plugin(const PluginCommand& command, std::string_view line);
    /// Its answer shown once it is in: a note, or why not on the status line.
    void follow_plugin_run();
    /// sqgame's test play (sqide:play): the play window's state in the
    /// status line, its commands' answers as notes, and what the running
    /// game offers checked against the plugin once it is up.
    void follow_play();
    bool play_checked_ = false;
    /// sqedit's replace.apply, done: the moved files' tabs follow, and what
    /// was made is said.
    void follow_refactor();
    /// The tabs made again (in act: never from inside one of their own taps).
    void fill_tabs();
    /// Files shown (`shown`, :SqFiles) or left: the tree in the view's place.
    void show_tree(bool shown);
    /// The shown file seen down to `depth` (CodeView::set_depth), kept with it.
    void set_depth(std::size_t depth);
    /// Which depth: a menu under (`root_x`, `root_y`), a choice there set_depth's.
    void ask_depth(float root_x, float root_y);
    static void depth_chosen(void* context, std::uint32_t id);
    /// Tab `index` held at (`root_x`, `root_y`): what to close, in a context menu there.
    void ask_close(std::size_t index, float root_x, float root_y);
    /// A close chosen in that menu, for the file held.
    static void close_chosen(void* context, std::uint32_t id);
    /// The open files `keep` says no to, closed; when any has unsaved
    /// changes, asked first (at the next frame, in a menu at `x`, `y`).
    void close_files(const std::function<bool(std::size_t)>& keep, float x, float y);
    /// Save and close, Close without saving, or Cancel: for the files in `closing_`.
    void ask_unsaved();
    /// What was chosen in that menu.
    static void unsaved_chosen(void* context, std::uint32_t id);
    /// The open files looked at on the disk (every second): one changed
    /// outside Code is read again when it has no edits here, and when it has,
    /// said, and a save asks first (Vim keys: nvim's :checktime, nvim asks).
    void check_disk(double delta_seconds);
    /// The question before saving over a file changed on the disk: Overwrite,
    /// Reload (its edits dropped), or Cancel, for the file in `disk_path_`.
    void ask_disk();
    /// Settings' Code font size followed, and a pinch's size kept there once
    /// the fingers have rested half a second.
    void follow_font(double delta_seconds);
    /// What was chosen in that menu.
    static void disk_chosen(void* context, std::uint32_t id);
    /// `said` in the status line over the tabs (empty: the line hidden).
    void show_status(const std::string& said);
    /// The symbol row's buttons, made once.
    void make_symbols();
    /// The key row's buttons (Esc, Tab, Ctrl, the arrows, ':'), made once.
    void make_key_row();
    /// A key row key to the view (with Ctrl when it is held, then let go).
    void press(sq::app::Key key);
    /// The key row's ':' to the view (Ctrl+: when Ctrl is held).
    void press_colon();
    /// The shown file into the view (after a tab, a close, an open).
    void show();
    /// The language server's news: diagnostics into the view, completions
    /// shown, a definition gone to (each frame).
    void follow_server(double delta_seconds);
    /// What was asked of the language server, and its problems, dropped
    /// (it stopped, or is started again).
    void forget_server();
    /// The language server started again (Restart language server): after
    /// compile_commands.json changes, or once it was left stopped.
    void restart_server();
    /// A gutter mark tapped: that line's problems, in a sheet (and a
    /// breakpoint to set or take away there).
    void show_problems(std::size_t line);
    /// A breakpoint set on the shown file's `line` (0-based), or taken away.
    void toggle_breakpoint(std::size_t line);
    /// The breakpoints into the view and the debugger; the debugger's news
    /// (a stop opens its file at its line; the debug row while it runs).
    void follow_debugger();
    /// Start debugging: the workspace's program under lldb-dap, its
    /// breakpoints set (asked which program first, when none is chosen).
    /// While stopped: on from there.
    void start_debugging();
    /// The programs the workspace has built (its build folder's), in a
    /// sheet: a tap chooses one and starts it.
    void choose_program();
    /// The debugging ended (the program with it).
    void stop_debugging();
    /// The stopped frame's locals in a sheet, the stack's frames over them
    /// (a tap chooses one); a variable with members opens them.
    void show_variables();
    /// The debugged program's output, in a sheet.
    void show_debug_output();
    /// The debug row's buttons (Continue, the steps, Variables, Stop), made once.
    void make_debug_row();
    /// The completion list made again for the word being typed (empty: away).
    void fill_completions();
    /// The list's item `index` tapped: the server's put in, or nvim's chosen.
    void pick_completion(std::size_t index);
    /// `:SqComplete`: the server asked now, whatever was typed; what it gave
    /// said when it gives nothing here.
    void complete_now();
    /// Where the definition of what is at the caret is: asked of the server.
    void go_to_definition();
    /// The shown file formatted by the server (clang-format's style), with
    /// Settings' tab width and tabs or spaces.
    void format_file();
    /// Rename: a sheet asking the new name of what is at the caret; the
    /// server's edits made in every file it names.
    void ask_rename();
    /// What is at the caret, described by the server, in a sheet.
    void show_hover();
    /// Where what is at the caret is used, asked of the server; a sheet of
    /// them, each opening its file there.
    void find_references();
    /// The shown file's symbols, asked of the server; a sheet of them,
    /// nested ones indented, each opening the file at it (Symbols).
    void find_outline();
    /// A sheet asking a name (the word at the caret to start); the
    /// workspace's symbols that match, asked of the server (Find symbol).
    void ask_symbol();
    /// The word at the caret: its start and end on the caret's line.
    [[nodiscard]] std::pair<std::size_t, std::size_t> word_at_caret() const;
    /// The server's edits (a format's, a rename's) made: through nvim with
    /// Vim keys, else into the open files (one undo step each), opening the
    /// workspace's files they name; files outside it are left as they are.
    void apply_edits(std::vector<sq::code::LspEdit> edits);
    /// The edits waiting on a file's lines being found, made once they are.
    void apply_pending();
    /// `title` and `text` in a sheet with a Close button.
    void show_note(const std::string& title, const std::string& text);
    /// One line of a places sheet: what it says, and the file and line
    /// (0-based) a tap opens.
    struct Place {
        std::string label;
        std::string path;
        std::uint32_t line = 0;
    };
    /// `places` in a sheet under `title`, scrolling, the ones past them of
    /// `total` counted (callers give at most `most_places`): a tap closes it
    /// and opens that file at that line.
    void show_places(const std::string& title, const std::vector<Place>& places, std::size_t total);
    /// A sheet shows at most this many places: buttons cost memory.
    static constexpr std::size_t most_places = 500;
    /// `path` as the sheets say it: from the workspace, when it is inside.
    [[nodiscard]] std::string workspace_name(const std::string& path) const;
    /// The last references found, in a sheet.
    void show_references();
    /// The last outline (the shown file's symbols), in a sheet.
    void show_outline();
    /// The last symbols found in the workspace, in a sheet.
    void show_found_symbols();
    /// Every problem: the last build's (its output, read again) and clangd's
    /// for each file it has looked at. A tap opens one at its line.
    void show_all_problems();
    /// The problems, as rows of text, into `into`; false when there are none.
    bool fill_problems(sq::gui::Table& into);
    /// The Problems tab's list shown in the code's place, or the code again.
    void show_problems_tab(bool shown);
    /// The Problems tab's list filled again as clangd's problems change.
    void follow_problems_tab();
    /// A problem row's text tapped at byte `offset` (problem_rows_ has it).
    void problem_tapped(const sq::gui::SelectableText& text, std::size_t offset);
    /// Text held and copied: said in the status line.
    void text_copied();
    /// With Settings' "Fixes" on "Automatically": the caret's line's fixes
    /// shown, once a visit, when its problem has one.
    void follow_fixes();
    /// The ghost text gone once the caret or the text moves on from it.
    void follow_ghost();
    /// The ghost text shown for the server's best item, or none.
    void show_ghost(const std::string& insert, std::string_view word);
    /// A form (snippet) picked: the word typed replaced by it, laid out in
    /// the project's style; with Vim keys nvim's vim.snippet takes it, so
    /// Alt+l and Alt+h move between its stops.
    void put_form(const std::string& snippet, std::size_t typed);
    /// How forms are laid out: Settings' brace style (or the project's
    /// .clang-format's), the view's indent.
    [[nodiscard]] sq::code::SnippetShape snippet_shape() const;
    /// The person's own forms for `language` (`cpp`, `c`): read from
    /// `folder` once, and again only when the file changed.
    [[nodiscard]] const std::vector<sq::code::SnippetForm>& user_forms(const std::string& folder,
                                                                       std::string_view language);
    /// What Code's sheets' actions are, beside Close (told to `sheet_ran`).
    enum SheetAction : std::uint32_t {
        rename_action = 1,
        symbol_action,
        line_action,
        commit_action,
        commit_all_action,
        history_action,
        breakpoint_action,
        next_action,
        previous_action,
        preview_replace_action,
        apply_replace_action,
        preview_refactor_action,
    };
    /// A sheet titled `title` (none when empty), its actions told to `sheet_ran`.
    [[nodiscard]] std::unique_ptr<sq::gui::Sheet> new_sheet(std::string_view title);
    /// `sheet` open, in place of the one that was (one at a time); its
    /// first field focused.
    void show_sheet(std::unique_ptr<sq::gui::Sheet> sheet);
    /// `sheet` with a Close action, open.
    void show_closable(std::unique_ptr<sq::gui::Sheet> sheet);
    /// An action of the sheet open: what it does, with what its fields hold.
    static void sheet_ran(void* context, sq::gui::Sheet& sheet, std::uint32_t id);
    /// The sheet open, closed.
    void close_sheet();
    /// git asked `what` about the shown workspace (Git's git.ask): "status",
    /// "log", "diff" (of `path`; `untracked`: a new file) or "commit" (all
    /// changes, with `message`); its answer shown once it comes (follow_git).
    void ask_git(std::string_view what, std::string_view path = {}, bool untracked = false,
                 std::string_view message = {});
    /// git's answer to the last ask, when it has come: a sheet, a diff opened (each frame).
    void follow_git();
    /// The changes git found, in a sheet: a tap shows one's diff; Commit all, History.
    void show_changes(const sq::code::GitStatus& status);
    /// The last commits, in a sheet.
    void show_history(const std::vector<sq::code::GitCommit>& commits);
    /// Commit all: a sheet asking the message; the open files saved, then committed.
    void ask_commit();
    /// True when the shown file has a language server; else said in a sheet.
    [[nodiscard]] bool server_ready();
    /// Vim keys: the workspace's nvim following the file shown, its news
    /// polled, its command line and messages in the status line (each frame).
    void follow_vim();
    /// Vim mode's edits (nvim's, so the view's change callback is quiet):
    /// Autosave's pause started again, and in Insert mode completion's.
    void follow_vim_edits();
    /// nvim's completion menu (Ctrl-N, Ctrl-X Ctrl-O, its own popups),
    /// which nvim leaves to the app: the completions list shows it, its
    /// pick sent back with nvim_select_popupmenu_item.
    void follow_vim_popup();
    /// Settings' tab width, tabs or spaces, auto close and wrap, into the view
    /// when the preferences change.
    void follow_editing();
    /// Undo or redo: nvim's with Vim keys, the view's own without.
    void undo(bool redo);
    /// Cut or copy (:SqCut, :SqCopy) to the clipboard: with Vim keys, visual
    /// mode's last selection by nvim's own delete or yank; else the view's.
    void clip(bool cut);
    /// With Vim keys on the file shown: `keys` sent to nvim from normal mode
    /// (Top, End, Select all), true; else false, for the view to do it.
    bool vim_keys(std::string_view keys);

    sq::Stage& stage_;
    sqterm::Glyphs& terminal_glyphs_;
    Glyphs glyphs_;
    Drawers drawers_;
    std::vector<Command> commands_;
    /// The Commands pane's line: nvim's command line with Vim keys, else
    /// sqIDE's own commands alone.
    class Line final : public ExLine {
    public:
        explicit Line(NativeCode& code) noexcept : code_(code) {}
        void ask(std::string_view line) override;
        [[nodiscard]] std::optional<std::vector<std::string>> matches() override;
        void run(std::string_view line) override;

    private:
        NativeCode& code_;
        /// The nvim asked (an answer from another is never waited for).
        const sq::code::NvimMode* asked_of_ = nullptr;
        std::uint32_t asked_ = 0;
        std::optional<std::vector<std::string>> ready_;
    };
    Line line_{*this};
    sq::code::CodeView* view_ = nullptr;
    /// In the view's place while the Files tab is chosen: the workspace's
    /// tree (`tree_root_`'s), made when first shown and again for another
    /// workspace.
    sq::gui::MarginContainer* files_pane_ = nullptr;
    std::string tree_root_;
    bool tree_shown_ = false;
    Scroller* tabs_ = nullptr;
    Scroller* symbols_ = nullptr;
    sq::gui::Table* key_row_ = nullptr;
    /// Over the tabs while debugging: Continue, Step over, in, out, Variables, Stop.
    sq::gui::Table* debug_row_ = nullptr;
    /// The breakpoints' generation (and file) the view and the debugger have.
    std::uint64_t breakpoints_shown_ = 0;
    std::string breakpoints_path_;
    std::uint64_t breakpoints_sent_ = 0;
    /// The debugger's version last looked at, and the place last opened (file, line, frame).
    std::uint64_t debug_seen_ = 0;
    std::string debug_opened_;
    /// The Variables sheet, while it is the one open: made again as the debugger answers.
    const sq::gui::Widget* variables_sheet_ = nullptr;
    sq::gui::SheetSlot sheets_;  ///< the one sheet open (the slot closes it when Code goes)
    /// What the open sheet's actions need beside its field: where Rename
    /// was asked, the line whose problems show, Find's line of what it found.
    sq::gui::TextPosition rename_at_{};
    std::size_t problems_line_ = 0;
    /// The problems sheet's rows, as text: what a tap on each opens. A tap
    /// on its file and line goes there; elsewhere on a row with a fix, the
    /// line's sheet with its fixes opens too.
    struct ProblemRow {
        const sq::gui::SelectableText* text = nullptr;
        std::string path;
        std::uint32_t line = 0;
        std::size_t place = 0;  ///< bytes of "file:line" at the row's start
        bool fixable = false;
    };
    std::vector<ProblemRow> problem_rows_;
    /// Settings' "Fixes": the line's sheet opens by itself when the caret
    /// reaches a line whose problem has a fix (else on a tap); the line it
    /// last opened for, so it opens once a visit.
    bool fixes_open_by_themselves_ = false;
    std::optional<std::size_t> fixes_opened_line_;
    /// A problem row's line whose fixes show once its file is open there.
    std::optional<std::size_t> fixes_line_;
    sq::gui::SelectableText* find_said_ = nullptr;
    /// Find reads what to find as a pattern: its Pattern box, kept while Code is.
    bool find_pattern_ = false;
    /// :SqReplace's fields, while its sheet is open.
    sq::gui::TextField* replace_what_ = nullptr;
    sq::gui::TextField* replace_with_ = nullptr;
    /// A file's changes as planned: the file as it was (its stamp), and the
    /// edits that make them.
    struct PlannedFile {
        std::string path;
        sq::text::TextStamp stamp;
        std::vector<sq::code::TextEdit> edits;
    };
    /// What :SqReplace's Preview found: the files to change, a line for each
    /// of the first changes (what the sheet shows), or why none.
    struct ReplacePlan {
        std::vector<PlannedFile> files;
        std::vector<std::string> shown;
        std::size_t count = 0;
        std::size_t looked_at = 0;
        bool cut = false;  ///< more files than are looked through
        std::string failed;
        /// A refactor's: the files it moves (from, to), and its plan as sqedit
        /// gave it, sent back to make it; what to say when it changes nothing.
        std::vector<std::pair<std::string, std::string>> moves;
        sq::data::JsonValue sqedit_plan{};
        std::string nothing;
        std::atomic<bool> done = false;
    };
    std::shared_ptr<ReplacePlan> replace_plan_;
    /// sqedit's plan shape (`replace.plan`, a plugin's `edits`) read into
    /// `plan`, each file checked against the disk; off the UI thread.
    static void read_plan(const sq::data::JsonValue& result, const std::string& root,
                          ReplacePlan& plan, const std::stop_token& stop);
    /// Where the last refactor failed, when sqedit named a recipe's or a
    /// grammar's line: shown with the build's and clangd's in Problems.
    std::vector<sq::code::BuildProblem> refactor_problems_;
    /// sqedit's recipes, as recipe.list gives them.
    struct Recipe {
        std::string name;
        std::string summary{};
        std::vector<std::string> args{};
    };
    struct RecipeList {
        std::vector<Recipe> recipes;
        std::string failed;  ///< why there are none (no sqedit, one too old)
        std::atomic<bool> done = false;
    };
    std::shared_ptr<RecipeList> recipe_list_;  ///< being asked
    std::vector<Recipe> recipes_;              ///< the last asked
    std::string recipes_failed_;
    std::string recipes_root_;  ///< the workspace they were asked for
    std::jthread recipe_worker_;
    /// How many of commands_ are sqIDE's own (the plugins' come after).
    std::size_t own_commands_ = 0;
    /// The plugin catalog's version the commands were last taken from.
    std::uint64_t plugins_seen_ = 0;
    /// The file last checked for a removed plugin's kind (PluginCatalog::made_by).
    std::string made_by_seen_;
    /// In the code's place while shown (Commands, at the right drawer's foot).
    CommandsPane* commands_pane_ = nullptr;
    /// The problems list as a tab of its own (Settings, Code), in the code's place.
    Scroller* problems_pane_ = nullptr;
    bool problems_tab_on_ = false;
    bool problems_shown_ = false;
    bool tabs_problems_ = false;
    std::uint64_t problems_seen_ = ~std::uint64_t{0};
    bool commands_shown_ = false;
    /// A plugin command being run: its answer, or why there is none.
    struct PluginRun {
        std::string title;      ///< `:SqgameMapOpen`
        std::string plugin_id;  ///< its plugin's id: its settings (a play answer's link port)
        bool ok = false;
        std::string text;  ///< why not, when not ok
        sq::tool::ToolAnswer answer;
        std::shared_ptr<ReplacePlan> plan;  ///< an `edits` answer's, read off the UI thread
        std::atomic<bool> done = false;
        /// A Home button's: why it failed is said on Home, shown again.
        bool from_home = false;
    };
    /// The line being run is a Home button's (run_from_home): its plugin
    /// run is marked so. Set and cleared around that one line.
    bool running_from_home_ = false;
    bool traced_waiting_ = false;
    RunnerNow runner_;  ///< the Runner's last run, for the play window's build  // the trace said
                        ///< it waits for the plugins' commands
    /// Why a plugin run failed: on Home for a Home button's, else the status line.
    void say_failed(const PluginRun& run, const std::string& why);
    /// A plugin's `play` answer: start, stop, or the crash log.
    void follow_play_answer(const PluginRun& run);
    /// The plugin commands running, side by side, each on a thread of its own.
    std::vector<std::pair<std::shared_ptr<PluginRun>, std::jthread>> plugin_runs_;
    /// Each running plugin command stopped (:SqPluginStop).
    void stop_plugins();
    /// Each plugin asked `health` (:SqPluginCheck), or the one `id` (or
    /// title) names: the Health tab opened with what it said.
    void check_plugins(std::string_view id = {});
    /// The Health tab (plugin Sprint 6b, "A temporary tab"): each plugin's
    /// health, in the code's place while shown, and on the bar only while
    /// open. :SqPluginCheck opens it; a long press on it, Back, or going to
    /// a file or Problems closes it.
    struct HealthAsk {
        std::string id;
        std::atomic<bool> done = false;
        bool found = true;
        std::string version;
        std::string failure;
        std::vector<sq::tool::HealthLine> lines;
    };
    std::vector<sq::PluginHealth> health_;
    std::vector<std::pair<std::shared_ptr<HealthAsk>, std::jthread>> health_asks_;
    Scroller* health_pane_ = nullptr;
    bool health_open_ = false;   ///< its tab is on the bar
    bool health_shown_ = false;  ///< in the code's place
    bool health_dirty_ = false;  ///< drawn again at the next follow_health
    bool tabs_health_ = false;   ///< health_open_ when the tabs were made
    void show_health(bool shown);
    void close_health();
    void follow_health();
    /// Back, asked first (Stage::take_back): the Health tab closed, if open.
    static bool took_back(void* context) noexcept;
    /// Loads sqterm's sqplugin-hello library from the prefix through
    /// sq.plugin and shows its answer (:SqPluginTryLoad): its id and its
    /// greeting, a later interface asked for by name (plugin Sprint 3).
    void try_load_library();
    /// A refactor being made (replace.apply): the moves to follow once done.
    struct RefactorMade {
        std::vector<std::pair<std::string, std::string>> moves;
        std::size_t count = 0;
        std::string failed;
        std::atomic<bool> done = false;
    };
    std::shared_ptr<RefactorMade> refactor_made_;
    std::jthread refactor_worker_;
    std::jthread replace_worker_;                 ///< planning (joined, stopped, when Code goes)
    sq::gui::ContextMenu* tab_menu_ = nullptr;    ///< a tab's context menu, while open
    sq::gui::ContextMenu* depth_menu_ = nullptr;  ///< the depth's menu, while open
    std::string tab_held_;                        ///< the file whose tab was held
    float held_x_ = 0.0F;                         ///< where it was held, in this widget
    float held_y_ = 0.0F;
    GridNvims grid_;                      ///< the grid view's nvims, asked about once
    double grid_wait_ = 0.0;              ///< till they are asked about (their quit takes a moment)
    std::vector<std::string> grid_left_;  ///< the workspaces that question is about
    sq::gui::ContextMenu* grid_menu_ = nullptr;     ///< that question, while open
    sq::gui::ContextMenu* unsaved_menu_ = nullptr;  ///< the question before a close, while open
    std::vector<std::string> closing_;              ///< the files a close waits on that answer for
    bool ask_unsaved_ = false;                      ///< the question to open at the next frame
    float ask_x_ = 0.0F;                            ///< where it opens, in this widget
    float ask_y_ = 0.0F;
    sq::gui::ContextMenu* disk_menu_ = nullptr;  ///< the question before saving over a change
    std::string disk_path_;                      ///< the file that question is about
    bool ask_disk_ = false;                      ///< that question to open at the next frame
    double disk_check_ = 0.0;                    ///< since the files were last looked at
    /// What the tabs show: the files (their workspace's, at `generation`),
    /// which is shown and whether each is saved. Compared each frame
    /// without building anything; the tabs are built again when it differs.
    const void* tabs_files_ = nullptr;
    std::uint64_t tabs_generation_ = 0;
    std::size_t tabs_index_ = 0;
    std::vector<bool> tabs_modified_;
    bool tabs_valid_ = false;
    bool tabs_tree_ = false;  ///< the Files tab chosen, as the tabs show it
    /// The files' generation the view shows (opening, closing move it on).
    std::uint64_t shown_ = 0;
    /// The density the view was given its glyphs at.
    float pixels_per_unit_ = 0.0F;
    /// Settings' Code font size: 100% is `font_units_`; read at the
    /// preferences' `font_generation_`.
    float font_units_ = 20.0F;
    int font_percent_ = 100;
    std::uint64_t font_generation_ = 0;
    /// A pinch's size, and how long since it changed; negative: none to keep.
    float zoom_size_ = 0.0F;
    double zoom_wait_ = -1.0;
    /// Since the last edit, for Autosave; negative: nothing to save.
    double idle_ = -1.0;
    /// Since the last edit, for a completion's ask; negative: none to ask.
    double typed_ = -1.0;
    /// Since the language server was last checked for running.
    double server_checked_ = 0.0;
    /// The text nvim edits, and its version when last looked at.
    const sq::code::EditText* vim_text_ = nullptr;
    std::uint64_t vim_version_ = 0;
    /// The preferences' generation the editing settings were read at, and
    /// the switches read with them (not looked up each frame).
    std::uint64_t editing_generation_ = ~std::uint64_t{0};
    bool vim_on_ = true;
    bool symbols_on_ = false;
    bool key_row_on_ = false;
    bool autosave_on_ = false;
    /// nvim's status line as last built: from which nvim, at which of its
    /// grid's versions, with which `said_`. Built again only when one moves.
    const void* status_vim_ = nullptr;
    std::uint32_t status_cmdline_ = 0;
    std::uint32_t status_messages_ = 0;
    std::string status_said_;
    /// The keys sent when the status line last looked, and when nvim's
    /// messages last changed: a message shows until the next key.
    std::uint32_t status_keys_ = 0;
    std::uint32_t message_keys_ = 0;
    /// What nvim last printed in more than a line (`:ls`, `:!make`), as
    /// last shown: from which nvim, at which version.
    const void* output_vim_ = nullptr;
    std::uint32_t output_seen_ = 0;
    /// The completions to pick from: the server's, or nvim's own menu while
    /// it is up. Above the keyboard or under the caret, as Settings has it.
    CompletionList* completions_ = nullptr;
    /// What each of the server's items shown puts in, and how much of the
    /// word typed it replaces.
    std::vector<std::string> completion_inserts_;
    /// Which of them is a form (a snippet), not a name.
    std::vector<bool> completion_forms_;
    /// The person's own forms, by language, with the file's time and size
    /// when read: read again only when either changed.
    struct UserForms {
        std::filesystem::file_time_type time{};
        std::uintmax_t size = 0;
        bool read = false;
        std::vector<sq::code::SnippetForm> forms;
    };
    std::map<std::string, UserForms, std::less<>> user_forms_;
    /// Settings' brace style for forms: 0 the project's .clang-format, 1
    /// attached, 2 Allman.
    std::size_t snippet_braces_ = 0;
    std::size_t completion_typed_ = 0;
    /// Settings' place for the list: above the keyboard (else under the caret).
    bool completions_above_keys_ = true;
    /// Settings' ghost text: no list, the best item's rest faint after the
    /// caret; and where the caret was, and the text's version, when it was
    /// set (it goes as either moves).
    bool completion_ghost_ = false;
    sq::gui::TextPosition ghost_caret_{};
    std::uint64_t ghost_version_ = 0;
    /// nvim's command line, its last message, or its mode's: over the tabs.
    sq::gui::SelectableText* status_ = nullptr;
    /// nvim's command line while one is open (`:`, `/`, a prompt), in the
    /// status line's place: a read-only field that shows nvim's cursor,
    /// selects and copies, and sends a paste to nvim.
    sq::gui::TextField* cmdline_ = nullptr;
    /// A paste from the command line's menu, sent to nvim as typed.
    static void cmdline_pasted(void* context, sq::gui::TextField& field, std::string_view text);
    std::int64_t completion_asked_ = 0;
    std::int64_t completion_shown_ = 0;
    std::string completion_word_;
    /// The word at the caret is worth asking the server about (a name
    /// begun, a member reached), as last filled.
    bool completion_asks_ = false;
    /// :SqComplete's request: what came of it said (0: none waiting).
    std::int64_t completion_said_ = 0;
    /// nvim's menu shown in the completions list (the server's waits), and
    /// the menu's version last drawn.
    bool vim_popup_shown_ = false;
    std::uint32_t vim_popup_seen_ = 0;
    std::int64_t definition_asked_ = 0;
    /// Asked of the server and not yet answered (0: none).
    std::int64_t format_asked_ = 0;
    std::int64_t rename_asked_ = 0;
    std::int64_t hover_asked_ = 0;
    std::int64_t references_asked_ = 0;
    std::int64_t outline_asked_ = 0;
    std::int64_t symbols_asked_ = 0;
    /// The shown text, and its version, when a format or rename was asked:
    /// an answer to a text edited since is not made.
    const sq::code::EditText* asked_text_ = nullptr;
    std::uint64_t asked_version_ = 0;
    /// A rename's edits to files whose lines are still being found.
    std::vector<sq::code::LspEdit> pending_edits_;
    std::uint64_t diagnostics_seen_ = ~std::uint64_t{0};
    /// What git was last asked ("status", "log", ...; empty: nothing waits),
    /// and git.state's sequence when it was asked.
    std::string git_asked_;
    std::uint64_t git_seen_ = 0;
    /// A save that failed ("Not saved: ..."), in the status line until a
    /// save works or nothing is left unsaved.
    std::string said_;
    /// The frames the server's and nvim's news need, and the shown file's
    /// lines as they are found: the app sleeps when nothing changes.
    PipeFrames pipe_frames_;
};

}  // namespace sqide
