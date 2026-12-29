// sqIDE: Code, the workspace's neovim drawn by sqIDE itself (docs/design.md,
// Sprint 5: CodeEditor). nvim runs embedded (`nvim --embed`, squared's
// sq.nvim: NvimClient), and its grid, kept as sq.term's cells, is painted
// as the terminal paints its screen (sqterm's paint_cells), in the same
// glyphs.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   Keys and typed text go to nvim as nvim_input reads them (sq.nvim's
//   key_keys, text_keys): nvim owns its modes; the cursor's shape follows.
//   A tap is a click at its cell; a drag, nvim's wheel (a line a cell);
//   a pinch, the font's size (kept in the preferences, `code.font`; Settings'
//   Code shows it); two fingers tapped, the
//   keyboard. While the soft keyboard is up, the key row above it: Esc,
//   Tab, Ctrl (held for the next key), the arrows and `:`, the keys a
//   phone's keyboard has not. With more than one tab page, the tab strip
//   along the foot, over the key row (nvim's tabs, ext_tabline): a tap shows one, x closes the
//   one shown. Completion (ext_popupmenu) is a list under the word, each
//   item a button: a tap puts it in. The command line (ext_cmdline), what
//   is typed after `:`, `/` or `?`, is a bar of its own over the grid's
//   foot, in the editor's font on the skin's ground. Messages
//   (ext_messages: errors, warnings, :echo, a press-Enter) are a strip over
//   the grid's foot, the newest last, until nvim clears them; a tap answers
//   a press-Enter, or puts the strip away. nvim's mode and a command being
//   typed are a small muted tag at the grid's corner. The right drawer: nvim-sqide's actions
//   (:SqAction).
//
//   One nvim a workspace, the process's: a rotation makes the widget again,
//   not nvim. It listens on build/.nvim.sock as Code in the terminal did,
//   so Home's problems and the GUI editor reach it there. Quit (:q), it is
//   gone, and Home is shown.

export module sqide:code_editor;

import sqterm;
import :ui;
import :scroller;
import :native_code;
import sq.nvim;

export namespace sqide {

/// The workspace Code shows, at a file's line when one is given (a problem
/// tapped): nvim started there if it is not running. UI thread.
void open_code_editor(sq::Stage& stage, std::string workspace, std::string file = {},
                      std::int64_t line = 0);

/// The Commands panel in every left drawer (Drawers, set_commands_panel):
/// a pin or Commands tapped runs in Code, shown first where another screen
/// is (CodeAsk); nothing in the grid view, whose right drawer has nvim's
/// actions. In squared_main, before any screen is made.
void start_drawers() noexcept;

/// An Ex line (":SqgameRun") run in Code: there at once where Code is
/// shown, else Code shown first (the open workspace's), as the Commands
/// panel runs one. UI thread.
void run_in_code(sq::Stage& stage, std::string line);
/// run_in_code for a Home button: a line Code cannot run says why on Home,
/// shown again, instead of leaving Code shown with it in its status line.
void run_from_home(sq::Stage& stage, std::string line);
/// That panel, made for `drawer`: the terminal's right drawer has it too
/// (sqterm's Drawer::panel). nullptr while no workspace is open.
[[nodiscard]] std::unique_ptr<sq::gui::Widget> commands_panel(sq::Stage& stage,
                                                              sq::gui::Drawer& drawer);

/// The widget: nvim's grid, painted; keys, taps and drags, to it.
class CodeEditor final : public sq::gui::Widget {
public:
    explicit CodeEditor(sq::Stage& stage) noexcept;
    ~CodeEditor() override;
    CodeEditor(const CodeEditor&) = delete;
    CodeEditor& operator=(const CodeEditor&) = delete;
    CodeEditor(CodeEditor&&) = delete;
    CodeEditor& operator=(CodeEditor&&) = delete;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;

    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// A pinch scales the font, not the UI, as on the terminal.
    bool pinch(const sq::gui::PinchEvent& event) override;
    bool key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) override;
    bool text_input(std::string_view text) override;
    bool key_text(std::string_view text, sq::app::KeyModifiers modifiers) override;
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    [[nodiscard]] bool wants_text_input() const noexcept override { return true; }
    /// The keyboard comes with two fingers (or the drawer's Keyboard), not focus.
    [[nodiscard]] bool keyboard_on_focus() const noexcept override { return false; }

protected:
    void input_event(sq::gui::InputEvent& event) override;
    /// A touch on the tab strip, the key row or the strip: nvim's, so it is woken too.
    void input_capture(sq::gui::InputEvent& event) override;

private:
    /// The font made for this scale and size; the grid nvim is asked for, to fit.
    void fit() noexcept;
    /// The key row's buttons, made once (as children, before the drawers).
    void make_key_row();
    /// The tab strip's buttons made again from nvim's tabs (in act: never
    /// from inside one of their own taps).
    void fill_tabs();
    /// The completion list made again from nvim's menu (in act, as the tabs).
    void fill_completions();
    /// The list under its word's cell (above it when there is no room below).
    void place_completions(sq::gui::Painter& painter, const sq::gui::Skin& skin);
    /// nvim's command line into cmdline_cells_ (in act).
    void read_cmdline();
    /// The messages strip and the mode tag made again from nvim's (in act).
    void fill_messages();
    /// A tap on the strip: Enter for a press-Enter, else the strip put away.
    void messages_tapped();
    /// A key, text or a tap sent: the messages shown before it go.
    void messages_on_key();
    /// The bar, over the grid's foot.
    void paint_cmdline(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const;
    /// Keys to nvim, as a key row's button sends them: Ctrl held with them
    /// when the Ctrl button is checked, which lets go after one.
    void press(sq::app::Key key);
    void press(std::string_view text);
    /// Ctrl, as the Ctrl button holds it (and lets it go).
    [[nodiscard]] sq::app::KeyModifiers held(sq::app::KeyModifiers modifiers) noexcept;
    [[nodiscard]] std::pair<std::uint16_t, std::uint16_t> cell_at(float x, float y) const noexcept;

    sq::Stage& stage_;
    sqterm::Glyphs& glyphs_;
    Drawers drawers_;
    float scale_ = 0.0F;   ///< pixels to a logical unit, as the glyphs were made
    float cell_w_ = 0.0F;  ///< a cell, in logical units
    float cell_h_ = 0.0F;
    float grid_height_ = 0.0F;  ///< the height nvim's grid has: above the tab strip and key row
    Scroller* tab_strip_ = nullptr;
    std::uint32_t tabs_seen_ = 0;  ///< the grid's tabs_version, as the strip shows it
    bool tabs_dirty_ = true;       ///< to be filled again (fill_tabs), in act
    Scroller* completions_ = nullptr;
    std::uint32_t popup_seen_ = 0;  ///< the grid's popup_version, as the list shows it
    /// The command line as one row of cells, and the cursor's column in it;
    /// empty while there is none.
    std::vector<sq::term::Cell> cmdline_cells_;
    std::uint16_t cmdline_cursor_ = 0;
    std::uint32_t cmdline_seen_ = 0;       ///< the grid's cmdline_version, as the bar shows it
    sq::gui::Widget* messages_ = nullptr;  ///< the strip: a panel over a Scroller of labels
    Scroller* message_lines_ = nullptr;
    sq::gui::Label* mode_tag_ = nullptr;
    std::uint32_t messages_seen_ = 0;  ///< the grid's messages_version, as the strip shows it
    bool messages_away_ = false;       ///< put away by a tap, until nvim's change
    sq::gui::Table* key_row_ = nullptr;
    sq::gui::ToggleButton* ctrl_ = nullptr;
    std::uint16_t columns_ = 0;  ///< the grid asked of nvim
    std::uint16_t rows_ = 0;
    // A touch: a tap clicks, a drag scrolls (nvim's wheel).
    float press_x_ = 0.0F;
    float press_y_ = 0.0F;
    float last_x_ = 0.0F;
    float last_y_ = 0.0F;
    float rest_x_ = 0.0F;  ///< part of a cell dragged, not yet sent
    float rest_y_ = 0.0F;
    bool down_ = false;
    bool moved_ = false;
    int pinch_start_ = 100;
    std::chrono::steady_clock::time_point pinch_began_{};
    bool pinch_moved_ = false;
    bool focused_once_ = false;
    /// The frames nvim's answers need: the app sleeps when nothing changes.
    PipeFrames nvim_frames_;
};

/// The screen: over Home, from its Code button.
struct CodeScreen {
    static constexpr std::string_view name = "code";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_code(sq::Stage& stage);

/// Code's font size, in percent (as the terminal's terminal.font).
inline constexpr auto code_font =
    sq::SettingEntry::number("code.font", "Font size (%)", 50.0, 300.0, 5.0, 100.0);
/// Whether the key row (Esc, Tab, Ctrl, the arrows) comes up with the
/// keyboard: off for a keyboard that has them (Clever Keys, a plugged-in one).
inline constexpr auto code_key_row =
    sq::SettingEntry::toggle("code.key_row", "Key row with the keyboard (Esc, Tab, arrows)", false);
/// Where the completions to pick from show: just above the keyboard, under
/// the thumbs with the code left in view (the default), under the caret, or
/// only the best one's rest, faint after the caret at a line's end, put in
/// with Alt+l.
inline constexpr std::array<std::string_view, 3> completion_places{
    "Above the keyboard", "Under the caret", "Ghost text (Alt+l puts it in)"};
inline constexpr auto code_completion_place = sq::SettingEntry::choice(
    "code.completion_place", "Completions", completion_places, completion_places[0]);
/// How a form (a snippet: a loop, a call's arguments) is laid out when put
/// in: as the project's .clang-format says (the default), or braces attached
/// or on their own line (Allman) whatever it says.
inline constexpr std::array<std::string_view, 3> snippet_brace_choices{
    "As .clang-format says", "Braces attached", "Braces on their own line (Allman)"};
inline constexpr auto code_snippet_braces = sq::SettingEntry::choice(
    "code.snippet_braces", "Form style", snippet_brace_choices, snippet_brace_choices[0]);
/// When a line's fixes show: on a tap on its mark (the default), or by
/// themselves when the caret reaches a line whose problem has one.
inline constexpr std::array<std::string_view, 2> fixes_open_choices{"On tap", "Automatically"};
inline constexpr auto code_fixes_open =
    sq::SettingEntry::choice("code.fixes_open", "Fixes", fixes_open_choices, fixes_open_choices[0]);
/// The problems list as a tab of its own after the files (else a sheet).
inline constexpr auto code_problems_tab =
    sq::SettingEntry::toggle("code.problems_tab", "Problems as a tab", false);
/// Settings' Code card: its font's size, the key row, Vim keys, the
/// completions and fixes (sqterm::add_settings).
[[nodiscard]] sq::SettingSection code_settings() noexcept;
/// Settings' Native editor card: tab width, wrapping and the rest of the
/// native editor's own (keys code.*, as they were in Code).
[[nodiscard]] sq::SettingSection native_editor_settings() noexcept;

}  // namespace sqide
