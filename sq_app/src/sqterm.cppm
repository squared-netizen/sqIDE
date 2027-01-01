// sqterm: what its files share. A terminal for Android, on squared.
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// Two halves, one on each end of the Telegraph:
//
//   Shell         the model, on its own thread: the shell in a pty, its
//                 output fed to a Terminal, the screen published as a
//                 snapshot; keys and the size come in as telegrams.
//   TerminalView  the widget, on the UI thread: the newest screen drawn
//                 from one glyph texture; what is typed sent to the Shell;
//                 a selection (long press, two handles, a Copy and Paste
//                 bar), its text made by the Shell, the clipboard's pasted.
//   Glyphs        the fonts (mapped from the APK), the glyph atlas and its
//                 texture: one for the process, kept while windows come
//                 and go.

export module sqterm;

export import squared;
export import sq.files;
export import sq.font;
export import sq.graphics;
export import sq.term;
export import sq.preferences;
export import sq.settings;
import sq.function;
import sq.icons;
import std;

export namespace sqterm {

/// The addresses between the two ends, written by hand (no names.json).
namespace addresses {

/// Bytes for the shell: what was typed, a key's sequence.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> input{"term.input"};
/// The grid that fits the widget: (columns, rows).
inline constexpr sq::messaging::Key<std::array<float, 2>, sq::messaging::do_> size{"term.size"};
/// How far back into the scrollback to show: lines, 0 for the screen.
inline constexpr sq::messaging::Key<std::int64_t, sq::messaging::do_> scroll{"term.scroll"};
/// Read ~/.config/sqterm/theme.json again (Settings changed it): the Shell
/// takes its palette from it, and says so with theme_generation.
inline constexpr sq::messaging::Key<void, sq::messaging::do_> theme{"term.theme"};
/// How many times the theme has been read: the widget reads it again when
/// this moves, on its own thread (each end keeps its own copy).
inline constexpr sq::messaging::Key<std::int64_t, sq::messaging::state> theme_generation{
    "term.theme_generation"};
/// The screen, as sq::term::ScreenPublisher writes it.
inline constexpr sq::messaging::SnapshotKey screen{"term.screen"};
/// The shown session's program has ended: Enter now closes it (sqterm, with
/// the last one).
inline constexpr sq::messaging::Key<bool, sq::messaging::state> completed{"term.completed"};
/// A new session, shown: empty, a login shell; otherwise a command for the
/// shell to run (`cd DIR && exec nvim`), the session ending with it.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> new_session{
    "term.new_session"};
/// A session of the app's, by name, shown: JSON {"name", "label", "command"}.
/// One by that name still running is shown as it is; one that ended runs
/// the command again in its place; otherwise a new one runs it. Listed as
/// `label`, not its program's title (sqIDE's Code: "code:PATH", "Code ·
/// NAME", `cd PATH && exec nvim`).
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> open_session{
    "term.open_session"};
/// Name the session at this place: "PLACE\tNAME" (a long press on it in
/// the drawer); listed as NAME from then on, whatever its program calls
/// itself. An empty NAME gives it its program's again.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> rename_session{
    "term.rename_session"};
/// The folder new sessions start in (a login shell, or a command): an app's
/// open project (sqIDE's workspace). Empty, or one that is not there: $HOME.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> start_in{
    "term.start_in"};
/// Show the session at this place in the list (term.sessions), from 0.
inline constexpr sq::messaging::Key<std::int64_t, sq::messaging::do_> session{"term.session"};
/// Close the session at this place: its program hung up if it still runs.
inline constexpr sq::messaging::Key<std::int64_t, sq::messaging::do_> close_session{
    "term.close_session"};
/// The sessions, UTF-8 text: the shown one's place on the first line, then a
/// line each, "ENDED\tNAME\tLABEL" (ENDED 0 or 1; NAME the app's for it,
/// term.open_session's, or empty; LABEL its title, or what it runs).
inline constexpr sq::messaging::SnapshotKey sessions{"term.sessions"};
/// A selection's text, asked for: "from_line from_column to_line to_column"
/// (sq::term::TextPoint's, decimal), either way round.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> copy{"term.copy"};
/// That text, UTF-8, as Terminal::copy_text makes it: for the clipboard.
inline constexpr sq::messaging::SnapshotKey copied{"term.copied"};
/// A program's message to the app (OSC 7766, sq::term's app message): the
/// session's name, a tab, then the text: "code:/path\tshow settings.sound".
/// What it means is the app's (sqIDE's GUI editor shows the address);
/// sqterm itself asks nothing of it. The Shell's fourth snapshot: squared's
/// default of 4 is enough for sqterm; an app with more parts says more.
inline constexpr sq::messaging::SnapshotKey app_message{"term.app_message"};
/// The prefix's programs are all there: what the APK carries is unpacked. Said
/// once, as the Shell starts: a model that runs them (sqIDE's) waits for it.
inline constexpr sq::messaging::Key<void, sq::messaging::event> ready{"term.ready"};

}  // namespace addresses

/// A package copied out of the APK, to be unpacked into the prefix.
struct Staged {
    std::string name;     ///< "zsh 5.9.2": what the terminal says it unpacks
    std::string archive;  ///< the copy's path: a .tar.zst
};

/// Where the shell runs: given by squared_main, from the app's private files.
/// sqterm's colours (theme.cpp): the 16 named colours, the text and
/// background where a program chooses none, the cursor and the selection.
struct Theme {
    std::string_view name;
    sq::term::Rgb foreground;
    sq::term::Rgb background;
    sq::term::Rgb cursor;
    sq::term::Rgb selection;
    sq::term::Palette palette;
};
/// "cyberpunk dream", with what `home`/.config/sqterm/theme.json changes, if
/// there is one. Each end keeps its own (the Shell its palette, the widget
/// the rest): read again when term.theme asks.
[[nodiscard]] Theme read_theme(std::string_view home);

/// A button in the terminal's drawer, after Keyboard: an app's own (sqIDE's
/// Workspaces, Settings). Its tap runs on the UI thread, with the Stage.
struct DrawerButton {
    std::string label;
    void (*tap)(sq::Stage& stage) = nullptr;
};
/// A button in the right drawer of an app's sessions: what it says, and
/// what a tap types into the session (sqIDE's Code: nvim's `:SqAction`).
struct SessionAction {
    std::string label;
    std::string input;
};
/// What the drawer shows: its title, and the app's buttons after Keyboard.
/// sqterm's: "sqterm", and Settings. Set in squared_main, before the widget
/// is made.
///
/// A right drawer too, swiped in from the right edge, while the session
/// shown is one the app named (term.open_session) with a name starting
/// `actions_for` ("code:"): its `actions`, each typed into it when tapped.
///
/// `panel`: the app's own part of the right drawer, made for it, on every
/// session (sqIDE's Commands panel), after the session's actions; the
/// right drawer shows while there is either. None: sqterm's, which has
/// none, and nullptr from it while the app has nothing there.
///
/// `message`: what a program in a session sent the app (OSC 7766,
/// term.app_message): the session's name and the text, on the UI thread,
/// while the terminal is shown (sqIDE's: `show ADDRESS` from neovim opens
/// the GUI editor there). None: sqterm's, which asks nothing of them.
struct Drawer {
    std::string title = "sqterm";
    std::vector<DrawerButton> buttons;
    std::string actions_for;
    std::vector<SessionAction> actions;
    std::unique_ptr<sq::gui::Widget> (*panel)(sq::Stage& stage, sq::gui::Drawer& drawer) = nullptr;
    void (*message)(sq::Stage& stage, std::string_view session, std::string_view text) = nullptr;
};
void set_drawer(Drawer drawer);

/// The app's Settings (settings.cpp): its preferences (`app_id`'s, in its
/// private files) opened, squared's Settings screen made over them and its
/// sections applied (the zoom's range, pinch to zoom). In squared_main, once.
/// squared's cards and starting look are every app's: nothing here says them.
void start_settings(sq::Stage& stage, std::string_view app_id);
/// The Settings screen shown: a drawer button's tap.
void show_settings(sq::Stage& stage);
/// The app's preferences (start_settings opened them); nullptr before, or
/// when they could not be opened (squared's defaults, then).
[[nodiscard]] sq::preferences::Preferences* preferences() noexcept;
/// A section of an app's own on the Settings screen, after sqterm's
/// (Terminal): an app built on sqterm adds its own (sqIDE's Code). After
/// start_settings; its entries live as long as the process. False when
/// there is no Settings, or no room for another.
bool add_settings(sq::SettingSection section) noexcept;
/// The terminal's font, in percent of its size at 100 (terminal.font): what
/// a pinch on it keeps, and Settings' Terminal shows.
inline constexpr auto terminal_font =
    sq::SettingEntry::number("terminal.font", "Font size (%)", 50.0, 300.0, 5.0, 100.0);

struct Places {
    /// The app's name, as the terminal says it ("[sqterm: unpacking zsh]"):
    /// another app built on sqterm (sqIDE) gives its own.
    std::string name = "sqterm";
    std::string home;    ///< $HOME and where the shell starts
    std::string tmp;     ///< $TMPDIR: the prefix's tmp/
    std::string prefix;  ///< $PREFIX: files/usr, the packages' (12.5)
    /// The packages to unpack before the shell starts (stage_packages);
    /// empty when the prefix holds what the APK carries.
    std::vector<Staged> staged;
    std::string index;      ///< the APK's package index, recorded once they are in
    std::string installed;  ///< where it is recorded
};

/// The prefix (12.5, prefix.cpp). On the UI thread, as the app starts: when
/// the APK's packages are not the ones installed, each is copied out of the
/// APK for the Shell to unpack (into `places.staged`).
void stage_packages(sq::files::FileSystem& files, Places& places);
/// On the model's thread: one staged archive (a tar.zst) unpacked into
/// `prefix`. Empty when it was; else what went wrong.
[[nodiscard]] std::string unpack_package(std::string_view archive, std::string_view prefix,
                                         std::string_view name);
/// The index recorded as installed: the next start copies nothing.
bool record_installed(const Places& places);

/// The model: the shell in a pty, on the model's thread.
class Shell final {
public:
    explicit Shell(Places places);
    ~Shell();
    Shell(const Shell&) = delete;
    Shell& operator=(const Shell&) = delete;
    Shell(Shell&&) = delete;
    Shell& operator=(Shell&&) = delete;

    /// The names it takes, as a part of a composite model (sq::messaging::Composite).
    static constexpr std::array takes{
        addresses::input.name(),        addresses::size.name(),
        addresses::copy.name(),         addresses::scroll.name(),
        addresses::theme.name(),        addresses::new_session.name(),
        addresses::session.name(),      addresses::close_session.name(),
        addresses::open_session.name(), addresses::rename_session.name(),
        addresses::start_in.name()};

    void start(sq::messaging::Telegraph& t);
    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);
    void readable(sq::messaging::Telegraph& t, int fd);
    /// Whether `fd` is one of its sessions': a composite gives it only those.
    [[nodiscard]] bool watches(int fd) const noexcept;

private:
    /// One terminal and what runs in it (shell.cpp, "Sessions").
    struct Session {
        explicit Session(const sq::term::TerminalConfig& config) : terminal(config) {}
        sq::term::Terminal terminal;
        sq::term::Pty pty;
        sq::term::ScreenPublisher publisher;
        std::string label;  ///< what it runs: "zsh", or its command; a named one's own
        std::string name;   ///< the app's name for it (term.open_session); most have none
        std::string given;  ///< the person's name for it (term.rename_session); first in the list
        /// Its program has ended (or never started): what is typed is dropped.
        bool completed = false;
        /// A login shell (no command), and when it was started: one that ends
        /// at once with 127 could not be run, and Android's sh takes its place.
        bool login = false;
        std::chrono::steady_clock::time_point started{};
    };

    void environment();
    void install(sq::messaging::Telegraph& t);
    void unpack_staged(sq::messaging::Telegraph& t);
    Session& add();
    /// `command` in `session` (none: a login shell), with the app's shell,
    /// or `program` in its place when it is given.
    void spawn(sq::messaging::Telegraph& t, Session& session, std::string_view command,
               std::string_view program = {});
    void ended(sq::messaging::Telegraph& t, Session& session);
    void show(sq::messaging::Telegraph& t, std::size_t which);
    void close(sq::messaging::Telegraph& t, std::size_t which);
    void open(sq::messaging::Telegraph& t, std::string_view request);
    void copy(sq::messaging::Telegraph& t, std::span<const std::byte> asked);
    void publish(sq::messaging::Telegraph& t);
    void publish_list(sq::messaging::Telegraph& t);
    void say(std::string_view text);
    [[nodiscard]] Session& shown() noexcept { return *sessions_[active_]; }

    Places places_;
    Theme theme_;  ///< the model's copy: the palette (term.theme reads it again)
    std::int64_t theme_generation_ = 0;
    std::array<std::string, 12> environment_text_;
    std::array<std::string_view, 12> environment_{};
    std::size_t environment_count_ = 0;
    std::string program_;  ///< the prefix's zsh, or Android's sh without it
    std::string start_in_;  ///< where new sessions start (term.start_in); empty: home
    bool have_zsh_ = false;
    std::uint16_t columns_ = 80;  ///< the grid every session has (term.size)
    std::uint16_t rows_ = 24;
    std::vector<std::unique_ptr<Session>> sessions_;
    std::size_t active_ = 0;  ///< the one shown, typed to
    std::string listed_;  ///< the list last sent (term.sessions): the same one is not sent again
    std::unique_ptr<std::byte[]> buffer_;
};

/// The fonts, the atlas and its texture. UI thread only.
class Glyphs final {
public:
    Glyphs() = default;
    Glyphs(const Glyphs&) = delete;
    Glyphs& operator=(const Glyphs&) = delete;
    Glyphs(Glyphs&&) = delete;
    Glyphs& operator=(Glyphs&&) = delete;

    /// Ready to draw glyphs `pixels` high: the fonts mapped and opened the
    /// first time, the size set (the atlas started again when it changes).
    /// False, and said once, when the bundled font is missing.
    bool prepare(sq::files::FileSystem& files, std::uint16_t pixels);

    [[nodiscard]] bool ready() const noexcept { return opened_ && pixels_ != 0; }
    /// The bundled font did not open: the widget says so instead of drawing.
    [[nodiscard]] bool failed() const noexcept { return failed_; }
    [[nodiscard]] sq::font::FontMetrics metrics() const noexcept { return fonts_.metrics(); }

    /// Where `code` is in the atlas, rendered now if it was not.
    [[nodiscard]] std::optional<sq::font::AtlasGlyph> glyph(char32_t code,
                                                            sq::font::GlyphStyle style) noexcept;

    /// Moves on when the atlas starts again: every glyph looked up before is stale.
    [[nodiscard]] std::uint32_t generation() const noexcept { return atlas_.generation(); }

    /// What the atlas drew since the last call, into the texture (made the
    /// first time, or whole again after the atlas started again).
    void upload() noexcept;

    [[nodiscard]] const sq::graphics::Texture& texture() const noexcept { return texture_; }

    /// The Stage's surface hook: the texture back after Android took the surface.
    static void restore(void* context, sq::graphics::Context& graphics) noexcept;

    /// The activity's context is going (the widget that draws them goes with
    /// it): the texture is forgotten, without a GL call, and made again in the
    /// next one. The glyphs are the process's and outlive an activity; a
    /// texture does not (2026-11-04: after Exit, the process stayed, and the
    /// next launch drew with the old context's texture name: blocks).
    void forget_texture() noexcept;

private:
    static bool regenerate(void* context, sq::graphics::TextureRecoveryTarget& target) noexcept;

    sq::files::MappedFile regular_file_;
    sq::files::MappedFile bold_file_;
    sq::files::MappedFile symbols_file_;
    sq::font::FontSet fonts_;
    sq::font::GlyphAtlas atlas_{1024, 1024, 2048};
    sq::graphics::Texture texture_;
    std::uint32_t uploaded_generation_ = 0;
    std::uint16_t pixels_ = 0;
    bool opened_ = false;
    bool failed_ = false;
};

/// The process's glyphs, made on first use (on the UI thread).
Glyphs& glyphs();

/// The app's icons by name (sq.icons, icons.cpp), given to the Stage for its
/// layouts and Settings' cards, and the surface hook that brings their texture
/// and the glyphs' back. In squared_main, once. `side`: their atlas's, room
/// for the icons shown at once (256 a dozen, 1024 about 250: sqIDE's).
void start_icons(sq::Stage& stage, std::uint16_t side = 256);
/// The icons themselves, opened the first time they are asked for.
sq::icons::IconFont& app_icons(sq::Stage& stage);
/// One of them, `stage` a sq::Stage's (sq::gui::IconFor); nullptr for no such name.
sq::gui::DrawablePtr icon_for(void* stage, std::string_view name);

/// A grid of cells to paint (cell_painter.cpp): a terminal's screen
/// (ScreenView), or nvim's (sq.nvim's NvimGrid, sqIDE's CodeEditor). The
/// rows through a function, so the painter takes either.
struct CellRows {
    std::uint16_t columns = 0;
    std::uint16_t rows = 0;
    const void* source = nullptr;
    std::span<const sq::term::Cell> (*row)(const void* source, std::uint16_t row) = nullptr;
};

/// The cursor as drawn: a block shows its cell inverted (the cursor colour
/// behind, the background's in front); a bar is drawn over the cell, at its
/// left (vertical, insert mode) or its foot (horizontal), `percent` of it.
struct CellCursor {
    enum class Shape : std::uint8_t { block, vertical, horizontal };
    bool shown = false;
    std::uint16_t column = 0;
    std::uint16_t row = 0;
    Shape shape = Shape::block;
    std::uint8_t percent = 100;
};

/// Where and how: the grid's corner (snapped to pixels), a cell's size in
/// units, the pixels a unit is, the colours of a cell without its own and
/// of the cursor.
struct CellPlace {
    float x = 0.0F;
    float y = 0.0F;
    float cell_width = 0.0F;
    float cell_height = 0.0F;
    float scale = 1.0F;
    sq::graphics::Color foreground{};
    sq::graphics::Color background{};
    sq::graphics::Color cursor{};
};

/// Every glyph the grid shows put in the atlas, and uploaded: before a
/// frame is painted (act), again once if the atlas started over.
void prepare_cells(Glyphs& glyphs, const CellRows& rows);

/// The cells painted: backgrounds a run at a time, then `between` (a
/// selection, over the backgrounds and under the glyphs), then the glyphs,
/// then underlines and lines through, then a bar cursor.
void paint_cells(sq::gui::Painter& painter, Glyphs& glyphs, const CellRows& rows,
                 const CellPlace& place, const CellCursor& cursor,
                 sq::FunctionRef<void() noexcept> between = {});

/// The terminal widget: the newest screen, drawn; what is typed, sent.
/// Touch for a full-screen program (program_pane.cpp): while one runs on the
/// alternate screen (nvim, less, man, htop), or a program takes the mouse,
/// the terminal view gives the screen's touch to this pane, and its own
/// (the scrollback, selecting) waits until the program ends.
///
/// A drag is the program's wheel at the finger where it takes the mouse
/// (across too: its wheel's left and right), and a tap its click; otherwise
/// cursor keys, Up or Down a line at a time (xterm's alternate scroll, CSI ?
/// 1007). A flick keeps scrolling, slowing. What it sends, it appends to
/// `out`: the view sends it to the program.
class ProgramPane final {
public:
    /// The screen's grid, in the view's logical units.
    struct Grid {
        float cell_w = 0.0F;
        float cell_h = 0.0F;
        std::uint16_t columns = 0;
        std::uint16_t rows = 0;
    };

    /// Whether the pane has the screen's touch, for a program's modes.
    [[nodiscard]] static bool wanted(sq::term::TerminalModes modes) noexcept {
        return modes.alternate_screen || modes.mouse != sq::term::MouseTracking::none;
    }

    void pointer(const sq::gui::PointerEvent& event, sq::term::TerminalModes modes, Grid grid,
                 std::string& out);
    /// A frame: a flick's lines.
    void act(double delta_seconds, sq::term::TerminalModes modes, Grid grid, std::string& out);
    /// A flick stops (the program ended, the pane let go).
    void stop() noexcept { fling_ = 0.0; }
    /// A flick still scrolling: act() wants every frame until it stops.
    [[nodiscard]] bool flinging() const noexcept { return fling_ != 0.0 && !down_; }

private:
    enum class Axis : std::uint8_t { none, vertical, horizontal };
    void lines(std::int64_t n, float x, float y, sq::term::TerminalModes modes, Grid grid,
               std::string& out) const;
    void across(std::int64_t n, float x, float y, sq::term::TerminalModes modes, Grid grid,
                std::string& out) const;
    [[nodiscard]] static std::pair<std::uint16_t, std::uint16_t> cell_at(float x, float y,
                                                                         Grid grid) noexcept;

    float press_x_ = 0.0F;
    float press_y_ = 0.0F;
    float last_x_ = 0.0F;
    float last_y_ = 0.0F;
    float rest_y_ = 0.0F;  ///< part of a line dragged, not yet sent
    float rest_x_ = 0.0F;  ///< part of a sideways step, not yet sent
    Axis axis_ = Axis::none;
    bool down_ = false;
    bool moved_ = false;
    double velocity_ = 0.0;  ///< lines a second the finger was moving, lately
    std::chrono::steady_clock::time_point last_move_{};
    double fling_ = 0.0;       ///< lines a second still scrolling after a flick
    double fling_rest_ = 0.0;  ///< part of a line flung, not yet sent
    float fling_x_ = 0.0F;
    float fling_y_ = 0.0F;
};

class TerminalView final : public sq::gui::Widget {
public:
    TerminalView(sq::Stage& stage, Glyphs& glyphs) noexcept;
    ~TerminalView() override;
    TerminalView(const TerminalView&) = delete;
    TerminalView& operator=(const TerminalView&) = delete;
    TerminalView(TerminalView&&) = delete;
    TerminalView& operator=(TerminalView&&) = delete;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;

    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// Lines back from the newest, as a finger scrolled it.
    [[nodiscard]] std::int64_t scrolled_back() const noexcept { return scrolled_; }
    /// A pinch scales the font, not the UI (12.6b), as Termux's does.
    bool pinch(const sq::gui::PinchEvent& event) override;
    bool key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) override;
    bool text_input(std::string_view text) override;
    bool key_text(std::string_view text, sq::app::KeyModifiers modifiers) override;
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    [[nodiscard]] bool wants_text_input() const noexcept override { return true; }
    /// A touch scrolls or selects: the soft keyboard comes and goes with a
    /// two-finger tap (pinch), not with focus.
    [[nodiscard]] bool keyboard_on_focus() const noexcept override { return false; }

protected:
    void input_event(sq::gui::InputEvent& event) override;

private:
    /// The Copy and Paste bar's buttons, in the widget's units.
    struct Bar {
        sq::gui::Rectangle copy{};  ///< empty with Paste alone
        sq::gui::Rectangle paste{};
    };
    enum class Button : std::uint8_t { none, copy, paste };

    void fit() noexcept;
    void send(std::string_view bytes) noexcept;
    /// What the program pane made: to the program, not as typing (no
    /// selection put away, no scrollback reset).
    void to_program(std::string_view bytes) noexcept;

    // The selection (12.4).
    [[nodiscard]] sq::term::TextPoint point_at(float x, float y) const noexcept;
    [[nodiscard]] std::optional<std::pair<sq::term::TextPoint, sq::term::TextPoint>> word_at(
        sq::term::TextPoint at) const noexcept;
    /// The selection's two ends, the first one first.
    [[nodiscard]] std::pair<sq::term::TextPoint, sq::term::TextPoint> ends() const noexcept;
    /// Where a handle hangs, below its end's cell; nothing when off screen.
    [[nodiscard]] std::optional<std::pair<float, float>> handle_at(sq::term::TextPoint end,
                                                                   bool first) const noexcept;
    [[nodiscard]] Bar bar() const noexcept;
    [[nodiscard]] Button button_at(float x, float y) const noexcept;
    void long_press() noexcept;
    void clear_selection() noexcept;
    void copy_selection() noexcept;
    void start_paste() noexcept;
    void send_paste() noexcept;
    void follow_finger(double delta_seconds) noexcept;
    void paint_selection(sq::gui::Painter& painter, float x0, float y0) const;

    // The drawers, squared's, each behind a small tag on its edge, drawn by
    // the skin: the left one the app's buttons and the sessions (each with a
    // menu: Rename, Ctrl-C, Ctrl-D, Close), New session, Keyboard and Exit
    // at its foot; the right one the shown session's actions (Drawer::actions).
    /// What they hold, made again: in act, never from inside one of their taps.
    void fill_drawers();
    /// A session's row in the left drawer: "> 2  label  (ended)".
    [[nodiscard]] std::string session_label(std::size_t i) const;
    /// Only labels changed: set on the buttons fill_drawers made.
    void relabel_sessions();
    /// A session's menu, a popup; renaming, a field for its name.
    void open_menu(std::size_t session, bool renaming);
    void close_menu() noexcept;
    void menu_closed() noexcept;
    /// The name typed, sent (term.rename_session), the menu closed.
    void save_rename();
    void rename_committed(sq::gui::TextField& field) noexcept;
    std::optional<std::size_t> rename_soon_;  ///< Rename tapped: its field opens in act
    bool save_soon_ = false;                  ///< Enter in the field: saved in act
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;

    sq::Stage& stage_;
    Glyphs& glyphs_;
    std::optional<sq::term::ScreenView> view_;
    std::uint64_t sequence_ = 0;
    std::uint64_t copied_sequence_ = 0;  ///< the last copied text given to the clipboard
    std::uint64_t message_sequence_ = 0;  ///< the last app message handed on
    bool have_message_ = false;           ///< one read since the view was made
    /// A paste being sent, in pieces the Telegraph takes (empty: none).
    std::string paste_;
    std::size_t pasted_ = 0;
    sq::term::TextPoint anchor_{};  ///< the selection's end that stays
    sq::term::TextPoint head_{};    ///< the end a finger moves
    std::uint64_t bar_line_ = 0;    ///< the line the bar sits by
    /// Where the bar is centred: set when it is shown, never by a later
    /// touch (a tap on the bar must not move it under the finger).
    float bar_x_ = 0.0F;
    float press_x_ = 0.0F;  ///< where the finger went down
    float press_y_ = 0.0F;
    float finger_x_ = 0.0F;  ///< where it is, moving a handle
    float finger_y_ = 0.0F;
    float grab_offset_ = 0.0F;  ///< a handle's finger is this far below its line
    double held_ = 0.0;         ///< seconds down without moving
    double scroll_wait_ = 0.0;  ///< seconds since a handle at the edge scrolled
    Button pressed_ = Button::none;
    bool pressing_ = false;    ///< down, not moved: may become a long press
    bool moved_ = false;       ///< moved past a tap
    bool selecting_ = false;   ///< a selection is shown
    bool grabbing_ = false;    ///< a finger moves the head
    bool word_held_ = false;   ///< a long press's word, kept whole while the finger is on it
    bool bar_shown_ = false;   ///< the bar is shown
    bool paste_only_ = false;  ///< with Paste alone
    int pinch_start_ = 100;    ///< the font's size, in percent, as a pinch began
    std::chrono::steady_clock::time_point pinch_began_{};  ///< for a two-finger tap
    bool pinch_moved_ = false;  ///< the fingers spread or closed: a pinch, not a tap
    float scale_ = 0.0F;        ///< pixels to a logical unit, as the glyphs were made
    float cell_w_ = 0.0F;       ///< a cell, in logical units
    float cell_h_ = 0.0F;
    std::uint16_t columns_ = 0;  ///< the grid asked of the Shell
    std::uint16_t rows_ = 0;
    float drag_y_ = 0.0F;        ///< where a drag last was, for scrolling back
    float drag_rest_ = 0.0F;     ///< part of a line dragged, not yet scrolled
    std::int64_t scrolled_ = 0;  ///< lines back, as asked
    bool dragging_ = false;
    ProgramPane program_;         ///< a full-screen program's touch
    bool program_touch_ = false;  ///< the pane has this touch, from its press to its lift
    bool alternate_ = false;      ///< the snapshot's screen was the alternate one
    sq::gui::Drawer* left_ = nullptr;
    sq::gui::Drawer* right_ = nullptr;
    sq::gui::Button* keyboard_ = nullptr;  ///< says what a tap will do, the drawer opened
    /// The left drawer's session buttons and the right drawer's title, as
    /// fill_drawers made them: a label changed is set on them in place.
    std::vector<sq::gui::Button*> session_buttons_;
    sq::gui::Label* right_title_ = nullptr;
    bool drawers_dirty_ = true;            ///< to be filled again (fill_drawers), in act
    sq::gui::Widget* menu_ = nullptr;      ///< the open session menu (a popup)
    std::optional<std::size_t> menu_session_;
    sq::gui::TextField* rename_field_ = nullptr;  ///< the menu's, renaming
    /// The sessions (term.sessions): each one's label, the app's name for
    /// it, and whether it ended.
    struct SessionRow {
        std::string label;
        std::string name;
        bool ended = false;
    };
    /// The right drawer (Drawer::actions): whether the session shown has one.
    [[nodiscard]] bool has_actions() const noexcept;
    std::vector<SessionRow> sessions_;
    std::size_t shown_session_ = 0;        ///< the one shown
    std::uint64_t sessions_sequence_ = 0;  ///< the list read
    std::int64_t theme_generation_ = -1;  ///< the theme read: term.theme_generation's
};

// The app's own, defined by its main.cpp (sqterm's, or an app built on it:
// sqIDE's), outside this module: so they belong to no module.
extern "C++" {

/// The one screen: the terminal, filling it.
struct Screen {
    static constexpr std::string_view name = "terminal";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_terminal(sq::Stage& stage);

/// Close sqterm, as Termux does after its last session: the model stops
/// (the shell with it) and Android closes the activity; the next launch
/// starts afresh. The App is the one squared_main was given.
void quit_app() noexcept;

}  // extern "C++"

}  // namespace sqterm
