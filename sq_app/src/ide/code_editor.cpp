// sqIDE: Code, nvim embedded and painted (code_editor.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.function;
import sqterm;
import sq.nvim;

namespace sqide {

namespace {

/// The glyphs' height in logical units at 100%, as the terminal's.
constexpr float font_units = 20.0F;
constexpr int least_font = 50;
constexpr int most_font = 300;
constexpr int font_step = 5;
/// Where Code's font size was kept before the preferences: moved in once.
constexpr std::string_view old_font_file = "code.font";
/// How far a finger may move and still be a tap, in units.
constexpr float slop_units = 10.0F;
/// nvim-sqide's OSC to the app (:SqShow), written to its stderr when embedded.
constexpr std::string_view osc_show = "\x1b]7766;show ";

/// The process's: 0 until read.
int font_percent = 0;
/// The preferences' generation it was read at (Settings' change: read again).
std::uint64_t font_generation = 0;

/// Code: the font's size, as the terminal's, and the key row.
// Settings' cards (squared's settings cards plan, Sprint 5): Code's own,
// then the native editor's in a card of their own (Jesse's pick, Dec 28: the
// 15 in one card made a long list). The keys stay code.*, so what was kept
// is read as before.
constexpr std::array<std::string_view, 3> font_words{"text", "zoom", "size"};
constexpr std::array<std::string_view, 2> vim_words{"neovim", "nvim"};
constexpr std::array<std::string_view, 2> indent_words{"indent", "spaces"};
constexpr std::array code_entries{
    code_font.described("Code's text size; a pinch on it keeps this too").found_by(font_words),
    code_key_row.described("Off for a keyboard that has these keys, such as Clever Keys"),
    code_vim.described("Off: the native editor's own keys, with no nvim behind it")
        .found_by(vim_words),
    code_grid.described("Vim drawn as nvim's own grid, in place of the native editor")
        .shown_when_on(code_vim.key),
    code_files_compact,
    code_completion_place,
    code_snippet_braces.described("How a snippet's braces are laid out when put in"),
    code_fixes_open.described("When a line's fixes show"),
    code_problems_tab.described("The problems list as a tab after the files, else a sheet"),
};
constexpr std::array native_entries{
    code_tab_width.described("Columns a tab takes").found_by(indent_words),
    code_indent_tabs.found_by(indent_words),
    code_wrap.described("Off: long lines scroll across"),
    code_auto_close,
    code_autosave.described("Saves two seconds after the typing stops"),
    code_symbols,
};

/// Code as nvim's terminal grid (Vim keys, and the grid view asked for);
/// else the native view (nvim behind it with Vim keys).
[[nodiscard]] bool grid_view() noexcept {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    return code_vim.get_bool(kept) && code_grid.get_bool(kept);
}

[[nodiscard]] int to_font_step(float percent) noexcept {
    const auto steps = std::lround(percent / static_cast<float>(font_step));
    return std::clamp(static_cast<int>(steps) * font_step, least_font, most_font);
}

[[nodiscard]] int read_font(sq::files::FileSystem& files) noexcept {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept != nullptr && kept->find(code_font.key) != nullptr) {
        return to_font_step(static_cast<float>(code_font.get_number(kept)));
    }
    int percent = 100;
    if (const sq::files::FileReadResult read =
            files.read(sq::files::FileType::Local, old_font_file);
        read.has_value()) {
        const auto* text = reinterpret_cast<const char*>(read->data());
        int was = 0;
        if (std::from_chars(text, text + read->size(), was).ec == std::errc{}) {
            percent = to_font_step(static_cast<float>(was));
        }
        if (kept != nullptr) {
            static_cast<void>(code_font.set_number(*kept, percent));
            static_cast<void>(files.remove(sq::files::FileType::Local, old_font_file));
        }
    }
    return percent;
}

void keep_font(int percent) noexcept {
    // Quietly: not kept, the next start has the last kept size.
    if (sq::preferences::Preferences* kept = sqterm::preferences()) {
        static_cast<void>(code_font.set_number(*kept, percent));
    }
}

/// UTF-8 text as its scalars (a broken byte as U+FFFD).
[[nodiscard]] std::u32string scalars(std::string_view text) {
    std::u32string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t n = lead < 0x80U ? 1 : lead < 0xE0U ? 2 : lead < 0xF0U ? 3 : 4;
        if (lead >= 0x80U && (lead < 0xC0U || i + n > text.size())) {
            out += U'\uFFFD';
            ++i;
            continue;
        }
        char32_t code = n == 1 ? lead : lead & (0xFFU >> (n + 1));
        for (std::size_t k = 1; k < n; ++k) {
            code = (code << 6U) | (static_cast<unsigned char>(text[i + k]) & 0x3FU);
        }
        out += code;
        i += n;
    }
    return out;
}

/// The most message lines the strip shows at once; more scroll.
constexpr float most_message_lines = 6.0F;

/// The messages strip: the skin's panel behind its lines; a tap anywhere on
/// it is the owner's.
class MessageStrip final : public sq::gui::Widget {
public:
    MessageStrip(std::unique_ptr<Scroller> lines, sq::Callback<void()> tapped)
        : lines_(&static_cast<Scroller&>(add_actor(std::move(lines)))),
          tapped_(std::move(tapped)) {}

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override {
        const sq::gui::Size inner = lines_->content() != nullptr
                                        ? lines_->content()->preferred_size(painter, skin)
                                        : sq::gui::Size{};
        return {inner.width + (2.0F * pad), inner.height + (2.0F * pad)};
    }
    /// Its lines wrapped at `wide`: how tall they are then.
    [[nodiscard]] float height_for_width(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                                         float wide) const override {
        const float inner = lines_->content() != nullptr
                                ? lines_->content()->height_for_width(
                                      painter, skin, std::max(0.0F, wide - (2.0F * pad)))
                                : 0.0F;
        return inner + (2.0F * pad);
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        lines_->set_bounds(pad, pad, std::max(0.0F, width() - (2.0F * pad)),
                           std::max(0.0F, height() - (2.0F * pad)));
        lines_->invalidate_layout();
        lines_->validate_layout(painter, skin);
    }
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override {
        paint_background(painter, skin, {x, y, width(), height()});
    }
    bool pointer_event(const sq::gui::PointerEvent& event) override {
        if (event.action == sq::gui::PointerAction::up && tapped_) {
            tapped_();
        }
        return true;
    }

private:
    static constexpr float pad = 8.0F;
    Scroller* lines_;
    sq::Callback<void()> tapped_;
};

/// A message's label style, by its kind: the skin's `error` or `warning`
/// where it has them (its `default` where not).
[[nodiscard]] std::string_view style_of(std::string_view kind) noexcept {
    if (kind == "emsg" || kind == "echoerr" || kind == "lua_error" || kind == "rpc_error") {
        return "error";
    }
    return kind == "wmsg" ? "warning" : "default";
}

/// The command line bar's height, in cells.
constexpr float cmdline_cells_tall = 1.6F;

[[nodiscard]] float snap(float units, float scale) noexcept {
    return scale > 0.0F ? std::round(units * scale) / scale : units;
}

[[nodiscard]] sq::graphics::Color color_of(sq::term::Rgb c) noexcept {
    return {.red = static_cast<float>(c.r) / 255.0F,
            .green = static_cast<float>(c.g) / 255.0F,
            .blue = static_cast<float>(c.b) / 255.0F,
            .alpha = 1.0F};
}

/// One workspace's nvim, and what it said that is not yet handled.
struct Session {
    sq::nvim::NvimClient nvim;
    std::string errors;  ///< stderr read, not yet a whole OSC
    std::string why;     ///< why it did not start, or how it ended
    bool attached = false;
};

/// The process's, by workspace: the widget is made again on a rotation, nvim is not.
std::map<std::string, std::unique_ptr<Session>, std::less<>> sessions;
std::string shown_workspace;  ///< the one Code shows

[[nodiscard]] Session* shown_session() noexcept {
    const auto found = sessions.find(shown_workspace);
    return found == sessions.end() ? nullptr : found->second.get();
}

/// Where the prefix and home are: as squared_main makes them.
[[nodiscard]] sqterm::Places places_of(sq::Stage& stage) {
    sqterm::Places places;
    if (sq::files::FileSystem* files = stage.files()) {
        using sq::files::FileType;
        places.home = files->resolve_platform_path(FileType::Local, "home");
        places.tmp = files->resolve_platform_path(FileType::Local, "usr/tmp");
        places.prefix = files->resolve_platform_path(FileType::Local, "usr");
    }
    return places;
}

/// nvim started in `workspace`, listening on its socket; at `file`'s line.
void start(sq::Stage& stage, Session& session, const std::string& workspace,
           const std::string& file, std::int64_t line) {
    const sqterm::Places places = places_of(stage);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(workspace) / "build", error);
    std::filesystem::remove(nvim_socket(workspace), error);  // a dead one's, left behind
    sq::nvim::NvimClient::Options options;
    options.program = places.prefix.empty() ? std::string("nvim") : places.prefix + "/bin/nvim";
    options.environment = environment(places);
    options.directory = workspace;
    // A line a cell dragged: the wheel as the finger moves.
    options.arguments = {"--cmd", "set mousescroll=ver:1,hor:1", "--listen", "build/.nvim.sock"};
    if (!file.empty()) {
        options.arguments.push_back("+" + std::to_string(std::max<std::int64_t>(1, line)));
        options.arguments.push_back(file);
    }
    if (const auto started = session.nvim.start(options); !started.has_value()) {
        session.why = std::string("nvim could not be started: ") + started.error().what() +
                      " (errno " + std::to_string(started.error().system) + ")";
    }
}

/// What nvim wrote to stderr: nvim-sqide's :SqShow (OSC 7766), for the GUI
/// editor; the rest dropped.
void read_errors(sq::Stage& stage, Session& session) {
    session.errors += session.nvim.take_errors();
    for (;;) {
        const std::size_t at = session.errors.find(osc_show);
        if (at == std::string::npos) {
            // Keep only what could be the start of one.
            const std::size_t escape = session.errors.rfind('\x1b');
            session.errors.erase(0, escape == std::string::npos ? session.errors.size() : escape);
            return;
        }
        const std::size_t end = session.errors.find('\a', at);
        if (end == std::string::npos) {
            session.errors.erase(0, at);
            return;
        }
        const std::size_t from = at + osc_show.size();
        std::string address = session.errors.substr(from, end - from);
        session.errors.erase(0, end + 1);
        show_in_editor(stage, shown_workspace, std::move(address));
    }
}

void go_code(sq::Stage& stage) {
    if (stage.showing<CodeScreen>()) {
        return;
    }
    if (stage.depth() > 2) {
        stage.replace<CodeScreen>();  // one tool at a time, over Home
    } else {
        static_cast<void>(stage.push<CodeScreen>());
    }
}

}  // namespace

void open_code_editor(sq::Stage& stage, std::string workspace, std::string file,
                      std::int64_t line) {
    if (workspace.empty()) {
        return;
    }
    if (!grid_view()) {
        if (open_native_file(stage, workspace, file, line)) {
            go_code(stage);
        }
        return;
    }
    auto& session = sessions[workspace];
    if (session && !session->nvim.running()) {
        session.reset();  // quit: started again
    }
    if (!session) {
        // The native view's nvim listens on the same socket: asked to go
        // first (it stays if anything in it is unsaved), its clangd with it.
        stop_native_helpers(workspace);
        session = std::make_unique<Session>();
        start(stage, *session, workspace, file, line);
    }
    // Running, `file` is not opened here: the caller sent it through nvim's
    // socket (ed.goto).
    shown_workspace = std::move(workspace);
    go_code(stage);
}

namespace {

/// One of nvim-sqide's actions, by its path (empty: the list of them).
void code_action(std::string_view path) {
    Session* session = shown_session();
    if (session == nullptr || !session->nvim.running()) {
        return;
    }
    // Normal mode first, from wherever nvim is (insert mode, a terminal tab).
    session->nvim.input("<C-\\><C-n>");
    const std::string command =
        path.empty() ? std::string("SqActions") : "SqAction " + std::string(path);
    session->nvim.notify("nvim_command", {sq::data::JsonValue(command)});
}

}  // namespace

CodeEditor::CodeEditor(sq::Stage& stage) noexcept
    : stage_(stage), glyphs_(sqterm::glyphs()), drawers_(stage) {
    make_key_row();
    auto strip = std::make_unique<Scroller>(Scroller::Axis::x);
    strip->set_visible(false);
    tab_strip_ = &static_cast<Scroller&>(add_actor(std::move(strip)));
    auto list = std::make_unique<Scroller>(Scroller::Axis::y);
    list->set_visible(false);
    completions_ = &static_cast<Scroller&>(add_actor(std::move(list)));
    auto lines = std::make_unique<Scroller>(Scroller::Axis::y);
    message_lines_ = lines.get();
    auto shown = std::make_unique<MessageStrip>(std::move(lines), [this] { messages_tapped(); });
    shown->set_visible(false);
    messages_ = &static_cast<sq::gui::Widget&>(add_actor(std::move(shown)));
    auto tag = std::make_unique<sq::gui::Label>();
    tag->set_muted(true);
    tag->set_visible(false);
    mode_tag_ = &static_cast<sq::gui::Label&>(add_actor(std::move(tag)));
    std::vector<Item> actions;
    for (const auto& [label, path] : code_action_paths()) {
        actions.push_back({label, [p = path] { code_action(p); }});
    }
    drawers_.set(screen_items(stage_), std::move(actions));
    drawers_.attach(*this);
}

CodeEditor::~CodeEditor() {
    // As the terminal's: the texture belongs to this activity's context.
    glyphs_.forget_texture();
}

sq::gui::Size CodeEditor::preferred_size(sq::gui::Painter& /*painter*/,
                                         const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 240.0F};  // it grows to fill the screen
}

void CodeEditor::make_key_row() {
    using sq::app::Key;
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    const auto add = [&](std::unique_ptr<sq::gui::Button> button, std::string_view icon) {
        if (!icon.empty()) {
            if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
                button->set_text({});
                button->set_icon(std::move(drawn));
            }
        }
        row->add(std::move(button)).fill().grow_x().pad(gap);
    };
    const auto key = [&](std::string label, Key k, std::string_view icon = {}) {
        add(std::make_unique<sq::gui::Button>(std::move(label), [this, k] { press(k); }), icon);
    };
    key("Esc", Key::escape);
    key("Tab", Key::tab);
    auto ctrl = std::make_unique<sq::gui::ToggleButton>("Ctrl");
    ctrl_ = ctrl.get();
    add(std::move(ctrl), {});
    key("Left", Key::left, "fa-arrow_left");
    key("Down", Key::down, "fa-arrow_down");
    key("Up", Key::up, "fa-arrow_up");
    key("Right", Key::right, "fa-arrow_right");
    add(std::make_unique<sq::gui::Button>(":", [this] { press(std::string_view(":")); }), {});
    row->set_visible(false);
    key_row_ = &static_cast<sq::gui::Table&>(add_actor(std::move(row)));
}

void CodeEditor::fill_tabs() {
    Session* session = shown_session();
    const std::span<const sq::nvim::NvimTab> tabs =
        session != nullptr ? session->nvim.grid().tabs() : std::span<const sq::nvim::NvimTab>();
    const bool shown = tabs.size() > 1;
    if (shown != tab_strip_->visible()) {
        tab_strip_->set_visible(shown);
        invalidate_layout();  // the grid's top, again
    }
    if (!shown) {
        return;
    }
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    const std::int64_t current = session->nvim.grid().current_tab();
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        // Its file's name, not its path; nvim's own for a buffer with none.
        const std::string& name = tabs[i].name;
        std::string label =
            name.empty() ? std::string("[No Name]") : name.substr(name.find_last_of('/') + 1);
        auto button =
            std::make_unique<sq::gui::ToggleButton>(std::move(label), tabs[i].handle == current);
        button->set_on_change([this, number = i + 1](bool /*checked*/) {
            if (Session* s = shown_session()) {
                s->nvim.notify("nvim_command",
                               {sq::data::JsonValue(std::to_string(number) + "tabnext")});
            }
            tabs_dirty_ = true;  // checked as nvim has it, not as the tap left it
        });
        row->add(std::move(button)).pad(gap);
    }
    auto close = std::make_unique<sq::gui::Button>("x", [] {
        if (Session* s = shown_session()) {
            s->nvim.notify("nvim_command", {sq::data::JsonValue("tabclose")});
        }
    });
    row->add(std::move(close)).pad(gap);
    static_cast<void>(tab_strip_->set_content(std::move(row)));
    invalidate_layout();
}

void CodeEditor::fill_completions() {
    Session* session = shown_session();
    const sq::nvim::NvimPopup* popup = session != nullptr ? &session->nvim.grid().popup() : nullptr;
    const bool shown = popup != nullptr && popup->shown && !popup->items.empty();
    completions_->set_visible(shown);
    invalidate_layout();
    if (!shown) {
        return;
    }
    auto column = std::make_unique<sq::gui::Table>();
    for (std::size_t i = 0; i < popup->items.size(); ++i) {
        const sq::nvim::NvimPopupItem& item = popup->items[i];
        std::string label = item.word;
        if (!item.kind.empty()) {
            label += "  " + item.kind;
        }
        auto button = std::make_unique<sq::gui::ToggleButton>(
            std::move(label), static_cast<std::int64_t>(i) == popup->selected);
        button->set_on_change([index = static_cast<std::int64_t>(i)](bool /*checked*/) {
            // Put in, the menu closed: nvim's popupmenu_hide makes the list go.
            if (Session* s = shown_session()) {
                s->nvim.select_popup_item(index, true, true);
            }
        });
        column->add(std::move(button)).fill_x().grow_x();
        column->row();
    }
    static_cast<void>(completions_->set_content(std::move(column)));
}

void CodeEditor::place_completions(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    const Session* session = shown_session();
    if (!completions_->visible() || session == nullptr || cell_h_ <= 0.0F) {
        return;
    }
    const sq::nvim::NvimPopup& popup = session->nvim.grid().popup();
    const sq::gui::Size wanted = completions_->content() != nullptr
                                     ? completions_->content()->preferred_size(painter, skin)
                                     : sq::gui::Size{};
    const std::size_t count = std::max<std::size_t>(1, popup.items.size());
    const float item_h = wanted.height / static_cast<float>(count);
    // Five and a half items at most: the half says there are more.
    const float w = std::clamp(wanted.width, std::min(160.0F, width()), width());
    const float h = std::min(wanted.height, item_h * 5.5F);
    const float x = std::clamp(static_cast<float>(popup.column) * cell_w_, 0.0F, width() - w);
    const float word_top = static_cast<float>(popup.row) * cell_h_;
    const float below = word_top + cell_h_;
    // Under the word when it fits above the grid's foot, else over it.
    const float y = below + h <= grid_height_ ? below : std::max(0.0F, word_top - h);
    completions_->set_bounds(x, y, w, h);
    completions_->invalidate_layout();
    completions_->validate_layout(painter, skin);
    if (popup.selected >= 0) {
        // The chosen one in sight.
        const float at = item_h * static_cast<float>(popup.selected);
        if (at < completions_->scroll() || at + item_h > completions_->scroll() + h) {
            completions_->set_scroll(at + item_h - h * 0.5F);
        }
    }
}

void CodeEditor::read_cmdline() {
    cmdline_cells_.clear();
    const Session* session = shown_session();
    if (session == nullptr || !session->nvim.grid().cmdline().shown) {
        return;
    }
    const sq::nvim::NvimCmdline& line = session->nvim.grid().cmdline();
    // What it starts with (`:`, or an input()'s prompt), its indent, then the
    // text; the cursor in the text, counted in scalars, after the rest.
    const std::u32string head =
        scalars(line.first + line.prompt) +
        std::u32string(static_cast<std::size_t>(std::max<std::int64_t>(0, line.indent)), U' ');
    const std::u32string before = scalars(std::string_view(line.text).substr(0, line.cursor));
    const std::u32string all = head + scalars(line.text);
    cmdline_cells_.reserve(all.size() + 1);
    for (const char32_t code : all) {
        sq::term::Cell cell;
        cell.code = code;
        cmdline_cells_.push_back(cell);
    }
    cmdline_cells_.push_back(sq::term::Cell{});  // the cursor's room at the end
    cmdline_cursor_ = static_cast<std::uint16_t>(
        std::min<std::size_t>(head.size() + before.size(), cmdline_cells_.size() - 1));
}

void CodeEditor::paint_cmdline(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                               float stage_y) const {
    if (cmdline_cells_.empty() || cell_w_ <= 0.0F || cell_h_ <= 0.0F) {
        return;
    }
    const float h = cell_h_ * cmdline_cells_tall;
    const float top = stage_y + grid_height_ - h;
    paint_background(painter, skin, {stage_x, top, width(), h});
    // As much as fits, the cursor in sight: the start scrolled past when not.
    const float pad = cell_w_;
    const auto fits =
        static_cast<std::uint16_t>(std::max(1.0F, (width() - (2.0F * pad)) / cell_w_));
    const std::uint16_t start = cmdline_cursor_ >= fits ? cmdline_cursor_ - fits + 1 : 0;
    const std::span<const sq::term::Cell> shown = std::span(cmdline_cells_).subspan(start);
    sqterm::CellCursor cursor;
    cursor.shown = true;
    cursor.column = static_cast<std::uint16_t>(cmdline_cursor_ - start);
    cursor.shape = sqterm::CellCursor::Shape::vertical;
    cursor.percent = 25;
    const sqterm::CellPlace place{.x = snap(stage_x + pad, scale_),
                                  .y = snap(top + ((h - cell_h_) * 0.5F), scale_),
                                  .cell_width = cell_w_,
                                  .cell_height = cell_h_,
                                  .scale = scale_,
                                  .foreground = skin.text,
                                  .background = skin.surface,
                                  .cursor = skin.text};
    sqterm::paint_cells(
        painter, glyphs_,
        {.columns = static_cast<std::uint16_t>(std::min<std::size_t>(shown.size(), fits)),
         .rows = 1,
         .source = &shown,
         .row =
             [](const void* s, std::uint16_t /*row*/) {
                 return *static_cast<const std::span<const sq::term::Cell>*>(s);
             }},
        place, cursor);
}

void CodeEditor::fill_messages() {
    const Session* session = shown_session();
    if (session == nullptr) {
        return;
    }
    const sq::nvim::NvimGrid& grid = session->nvim.grid();
    // The mode tag: nvim's showmode and what is being typed, at the corner.
    std::string tag(grid.showmode());
    if (!grid.showcmd().empty()) {
        tag += (tag.empty() ? "" : "  ") + std::string(grid.showcmd());
    }
    mode_tag_->set_text(tag);
    mode_tag_->set_visible(!tag.empty());
    // The strip: each message's lines, the newest last, in its kind's style.
    auto column = std::make_unique<sq::gui::Table>();
    std::size_t count = 0;
    for (const sq::nvim::NvimMessage& message : grid.messages()) {
        std::string_view rest = message.text;
        while (!rest.empty()) {
            const std::size_t end = std::min(rest.find('\n'), rest.size());
            auto label = std::make_unique<sq::gui::Label>(std::string(rest.substr(0, end)));
            label->set_style(std::string(style_of(message.kind)));
            label->set_overflow(sq::gui::TextOverflow::wrap);  // a long path in sight, not cut off
            column->add(std::move(label)).fill_x().grow_x();
            column->row();
            ++count;
            rest = rest.substr(std::min(end + 1, rest.size()));
        }
    }
    messages_->set_visible(count > 0 && !messages_away_);
    static_cast<void>(message_lines_->set_content(std::move(column)));
    invalidate_layout();
}

void CodeEditor::messages_tapped() {
    Session* session = shown_session();
    if (session == nullptr) {
        return;
    }
    const auto messages = session->nvim.grid().messages();
    if (!messages.empty() && messages.back().kind == "return_prompt") {
        session->nvim.input("<CR>");  // what nvim waits for
        return;
    }
    messages_away_ = true;
    messages_->set_visible(false);
    invalidate_layout();
}

void CodeEditor::messages_on_key() {
    // What nvim said before this key goes with it (nvim keeps E490 and the
    // like until something writes over them); one that waits for Enter stays.
    const Session* session = shown_session();
    if (session == nullptr || !messages_->visible()) {
        return;
    }
    const auto messages = session->nvim.grid().messages();
    if (!messages.empty() && messages.back().kind == "return_prompt") {
        return;
    }
    messages_away_ = true;
    messages_->set_visible(false);
    invalidate_layout();
}

sq::app::KeyModifiers CodeEditor::held(sq::app::KeyModifiers modifiers) noexcept {
    if (ctrl_ != nullptr && ctrl_->checked()) {
        modifiers.control = true;
        ctrl_->set_checked(false);  // held for one key
    }
    return modifiers;
}

void CodeEditor::press(sq::app::Key key) {
    if (Session* session = shown_session()) {
        messages_on_key();
        session->nvim.input(sq::nvim::key_keys(key, held({})));
    }
}

void CodeEditor::press(std::string_view text) {
    if (Session* session = shown_session()) {
        messages_on_key();
        session->nvim.input(sq::nvim::text_keys(text, held({})));
    }
}

void CodeEditor::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    // From the foot up, where the thumbs are: the key row while the
    // keyboard is up (over the keyboard), the tab strip with tabs, then the
    // grid above them.
    float foot_top = height();
    if (key_row_->visible()) {
        const float h = key_row_->preferred_size(painter, skin).height;
        foot_top = std::max(0.0F, foot_top - h);
        key_row_->set_bounds(0.0F, foot_top, width(), h);
        key_row_->invalidate_layout();
        key_row_->validate_layout(painter, skin);
    }
    if (tab_strip_->visible()) {
        const float h = tab_strip_->preferred_size(painter, skin).height;
        foot_top = std::max(0.0F, foot_top - h);
        tab_strip_->set_bounds(0.0F, foot_top, width(), h);
        tab_strip_->invalidate_layout();
        tab_strip_->validate_layout(painter, skin);
    }
    grid_height_ = foot_top;
    // The messages over the grid's foot (over the command line bar while it
    // is up); the mode tag at the grid's bottom right.
    const float foot =
        grid_height_ - (cmdline_cells_.empty() ? 0.0F : cell_h_ * cmdline_cells_tall);
    if (messages_->visible()) {
        const sq::gui::Size wanted = messages_->preferred_size(painter, skin);
        const float line =
            message_lines_->content() != nullptr
                ? std::max(1.0F, wanted.height) /
                      std::max(1.0F, static_cast<float>(
                                         static_cast<sq::gui::Table*>(message_lines_->content())
                                             ->child_count()))
                : wanted.height;
        // As tall as its lines wrapped at the editor's width, up to so many lines.
        const float tall = messages_->height_for_width(painter, skin, width());
        const float h = std::min(tall, (line * most_message_lines) + 16.0F);
        messages_->set_bounds(0.0F, std::max(0.0F, foot - h), width(), h);
        messages_->invalidate_layout();
        messages_->validate_layout(painter, skin);
        message_lines_->set_scroll(1.0e9F);  // the newest in sight (kept inside)
    }
    if (mode_tag_->visible()) {
        const sq::gui::Size size = mode_tag_->preferred_size(painter, skin);
        const float below = messages_->visible() ? messages_->y() : foot;
        mode_tag_->set_bounds(width() - size.width - 8.0F, below - size.height - 4.0F, size.width,
                              size.height);
    }
    place_completions(painter, skin);
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

void CodeEditor::fit() noexcept {
    const float scale = stage_.pixels_per_unit();
    sq::files::FileSystem* files = stage_.files();
    if (scale <= 0.0F || files == nullptr) {
        return;
    }
    const sq::preferences::Preferences* kept = sqterm::preferences();
    if (font_percent == 0 || (kept != nullptr && kept->generation() != font_generation)) {
        // The first time, or the preferences changed (Settings): read again.
        font_generation = kept != nullptr ? kept->generation() : 0;
        if (const int percent = read_font(*files); percent != font_percent) {
            font_percent = percent;
            scale_ = 0.0F;  // made again at the new size: nvim resized to fit
        }
    }
    if (scale != scale_) {
        const float units = font_units * static_cast<float>(font_percent) / 100.0F;
        const auto pixels = static_cast<std::uint16_t>(std::lround(units * scale));
        if (!glyphs_.prepare(*files, pixels)) {
            return;
        }
        scale_ = scale;
        const sq::font::FontMetrics metrics = glyphs_.metrics();
        cell_w_ = static_cast<float>(metrics.cell_width) / scale;
        cell_h_ = static_cast<float>(metrics.cell_height) / scale;
    }
    if (cell_w_ <= 0.0F || cell_h_ <= 0.0F) {
        return;
    }
    columns_ = static_cast<std::uint16_t>(std::max(2.0F, width() / cell_w_));
    const float tall = grid_height_ > 0.0F ? grid_height_ : height();  // before a layout
    rows_ = static_cast<std::uint16_t>(std::max(2.0F, tall / cell_h_));
    Session* session = shown_session();
    if (session == nullptr || !session->nvim.running()) {
        return;
    }
    if (!session->attached) {
        session->attached = true;
        static_cast<void>(session->nvim.attach(
            columns_, rows_,
            {.tabline = true, .popupmenu = true, .cmdline = true, .messages = true}));
    } else if (session->nvim.grid().columns() != columns_ || session->nvim.grid().rows() != rows_) {
        session->nvim.resize(columns_, rows_);
    }
}

void CodeEditor::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    Session* session = shown_session();
    if (session == nullptr) {
        go_home(stage_);
        return;
    }
    const sq::preferences::Preferences* kept = sqterm::preferences();
    // Off unless Settings turns it on: a keyboard such as Clever Keys has
    // Esc, Tab and the arrows of its own.
    const bool wanted = code_key_row.get_bool(kept);
    if (const bool shown = wanted && stage_.keyboard_shown(); shown != key_row_->visible()) {
        key_row_->set_visible(shown);
        invalidate_layout();  // the grid's height, again
    }
    fit();
    if (!focused_once_) {
        // Typing goes to nvim from the start, not after a first tap (a
        // keyboard plugged in, or the soft one brought up by two fingers).
        focused_once_ = true;
        static_cast<void>(stage_.focus(*this));
    }
    for (const sq::data::RpcMessage& m : session->nvim.poll()) {
        if (m.kind == sq::data::RpcMessage::Kind::request) {
            // Nothing here answers nvim's own requests: said, so it does not wait.
            session->nvim.respond(m.id, sq::data::JsonValue("sqide does not answer " + m.method),
                                  sq::data::JsonValue());
        }
    }
    const bool running = session->nvim.running();
    nvim_frames_.act(*this, delta_seconds, running);
    read_errors(stage_, *session);
    if (session->attached && !running) {
        // Quit (:q): gone, and Home shown.
        sessions.erase(shown_workspace);
        go_home(stage_);
        return;
    }
    if (const std::uint32_t seen = session->nvim.grid().tabs_version();
        seen != tabs_seen_ || tabs_dirty_) {
        tabs_seen_ = seen;
        tabs_dirty_ = false;
        fill_tabs();
    }
    if (const std::uint32_t seen = session->nvim.grid().cmdline_version(); seen != cmdline_seen_) {
        cmdline_seen_ = seen;
        read_cmdline();
        invalidate_layout();  // the strip sits over the bar
    }
    if (const std::uint32_t seen = session->nvim.grid().messages_version();
        seen != messages_seen_) {
        messages_seen_ = seen;
        messages_away_ = false;  // nvim's new ones, shown again
        fill_messages();
    }
    if (const std::uint32_t seen = session->nvim.grid().popup_version(); seen != popup_seen_) {
        popup_seen_ = seen;
        fill_completions();
    }
    if (!glyphs_.ready()) {
        return;
    }
    const sq::nvim::NvimGrid& grid = session->nvim.grid();
    sqterm::prepare_cells(glyphs_, {.columns = grid.columns(),
                                    .rows = grid.rows(),
                                    .source = &grid,
                                    .row = [](const void* g, std::uint16_t r) {
                                        return static_cast<const sq::nvim::NvimGrid*>(g)->row(r);
                                    }});
    if (!cmdline_cells_.empty()) {
        sqterm::prepare_cells(glyphs_, {.columns = static_cast<std::uint16_t>(
                                            std::min<std::size_t>(cmdline_cells_.size(), 0xFFFF)),
                                        .rows = 1,
                                        .source = &cmdline_cells_,
                                        .row = [](const void* c, std::uint16_t /*row*/) {
                                            const auto& cells =
                                                *static_cast<const std::vector<sq::term::Cell>*>(c);
                                            return std::span<const sq::term::Cell>(cells);
                                        }});
    }
}

void CodeEditor::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const {
    const Session* session = shown_session();
    const sq::nvim::NvimGrid* grid = session != nullptr ? &session->nvim.grid() : nullptr;
    const sq::graphics::Color background = grid != nullptr && grid->columns() != 0
                                               ? color_of(grid->default_background())
                                               : skin.surface;
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, background);
    // The tab strip and the key row on the skin's own ground, not nvim's.
    if (tab_strip_->visible()) {
        paint_background(painter, skin,
                         {stage_x, stage_y + tab_strip_->y(), width(), tab_strip_->height()});
    }
    if (key_row_->visible()) {
        paint_background(painter, skin,
                         {stage_x, stage_y + key_row_->y(), width(), key_row_->height()});
    }
    if (glyphs_.failed()) {
        painter.draw_text("Code: the bundled font does not open (assets/fonts/)", stage_x + 8.0F,
                          stage_y + 8.0F, skin.text);
        return;
    }
    if (session != nullptr && !session->why.empty()) {
        painter.draw_text("Code: " + session->why, stage_x + 8.0F, stage_y + 8.0F, skin.text);
        return;
    }
    if (grid == nullptr || grid->columns() == 0 || !glyphs_.ready() || scale_ <= 0.0F ||
        !glyphs_.texture().has_content()) {
        return;
    }
    sqterm::CellCursor cursor;
    cursor.shown = cmdline_cells_.empty();  // the command line's own, while it is up
    cursor.column = grid->cursor().column;
    cursor.row = grid->cursor().row;
    cursor.percent = grid->cursor_percentage();
    switch (grid->cursor_shape()) {
        case sq::nvim::CursorShape::vertical:
            cursor.shape = sqterm::CellCursor::Shape::vertical;
            break;
        case sq::nvim::CursorShape::horizontal:
            cursor.shape = sqterm::CellCursor::Shape::horizontal;
            break;
        case sq::nvim::CursorShape::block:
            cursor.shape = sqterm::CellCursor::Shape::block;
            break;
    }
    const sqterm::CellPlace place{.x = snap(stage_x, scale_),
                                  .y = snap(stage_y, scale_),
                                  .cell_width = cell_w_,
                                  .cell_height = cell_h_,
                                  .scale = scale_,
                                  .foreground = color_of(grid->default_foreground()),
                                  .background = color_of(grid->default_background()),
                                  .cursor = color_of(grid->default_foreground())};
    sqterm::paint_cells(
        painter, glyphs_,
        {.columns = std::min(grid->columns(), columns_),
         .rows = std::min(grid->rows(), rows_),
         .source = grid,
         .row = [](const void* g,
                   std::uint16_t r) { return static_cast<const sq::nvim::NvimGrid*>(g)->row(r); }},
        place, cursor);
    paint_cmdline(painter, skin, stage_x, stage_y);
}

std::pair<std::uint16_t, std::uint16_t> CodeEditor::cell_at(float x, float y) const noexcept {
    if (cell_w_ <= 0.0F || cell_h_ <= 0.0F || columns_ == 0 || rows_ == 0) {
        return {0, 0};
    }
    const auto column = static_cast<int>(std::max(0.0F, x) / cell_w_);
    const auto row = static_cast<int>(std::max(0.0F, y) / cell_h_);
    return {static_cast<std::uint16_t>(std::min<int>(row, rows_ - 1)),
            static_cast<std::uint16_t>(std::min<int>(column, columns_ - 1))};
}

bool CodeEditor::pointer_event(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    Session* session = shown_session();
    if (session == nullptr || !session->nvim.running() || cell_h_ <= 0.0F) {
        return true;
    }
    sq::nvim::NvimClient& nvim = session->nvim;
    if (event.action == PointerAction::down) {
        down_ = true;
        moved_ = false;
        press_x_ = last_x_ = event.x;
        press_y_ = last_y_ = event.y;
        rest_x_ = rest_y_ = 0.0F;
        return true;
    }
    if (!down_) {
        return true;
    }
    if (event.action == PointerAction::move) {
        if (!moved_ && std::hypot(event.x - press_x_, event.y - press_y_) <= slop_units) {
            return true;
        }
        moved_ = true;
        // A drag is nvim's wheel, a line (a column) a cell: up the screen, down the file.
        rest_y_ += last_y_ - event.y;
        rest_x_ += last_x_ - event.x;
        last_x_ = event.x;
        last_y_ = event.y;
        const auto [row, column] = cell_at(event.x, event.y);
        while (std::abs(rest_y_) >= cell_h_) {
            nvim.input_mouse("wheel", rest_y_ > 0.0F ? "down" : "up", "", row, column);
            rest_y_ -= std::copysign(cell_h_, rest_y_);
        }
        while (std::abs(rest_x_) >= cell_w_) {
            nvim.input_mouse("wheel", rest_x_ > 0.0F ? "right" : "left", "", row, column);
            rest_x_ -= std::copysign(cell_w_, rest_x_);
        }
        return true;
    }
    down_ = false;
    if (event.action == PointerAction::up && !moved_) {
        // A tap: a click at its cell (the cursor there, a tab chosen).
        const auto [row, column] = cell_at(press_x_, press_y_);
        nvim.input_mouse("left", "press", "", row, column);
        nvim.input_mouse("left", "release", "", row, column);
    }
    return true;
}

bool CodeEditor::pinch(const sq::gui::PinchEvent& event) {
    using sq::gui::PinchPhase;
    if (font_percent == 0) {
        return false;
    }
    if (event.phase == PinchPhase::begin) {
        pinch_start_ = font_percent;
        pinch_began_ = std::chrono::steady_clock::now();
        pinch_moved_ = false;
        down_ = false;  // a finger's touch was the pinch's
        return true;
    }
    if (event.phase == PinchPhase::change) {
        pinch_moved_ = true;
    }
    constexpr auto tap_time = std::chrono::milliseconds(400);
    if (event.phase == PinchPhase::end && !pinch_moved_ &&
        std::chrono::steady_clock::now() - pinch_began_ < tap_time) {
        stage_.toggle_keyboard();
        return true;
    }
    const int percent = to_font_step(static_cast<float>(pinch_start_) * event.scale);
    if (percent != font_percent) {
        font_percent = percent;
        scale_ = 0.0F;  // made again, at the new size: nvim resized to fit
        fit();
    }
    if (event.phase == PinchPhase::end && font_percent != pinch_start_) {
        keep_font(font_percent);
    }
    return true;
}

bool CodeEditor::key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) {
    Session* session = shown_session();
    // A space without Ctrl, Alt or Meta comes as its text too: typed once,
    // from the text (as squared's NvimMode does).
    if (const sq::app::KeyModifiers on = held(modifiers);
        key == sq::app::Key::space && !on.control && !on.alt && !on.meta) {
        return false;
    }
    const std::string keys = sq::nvim::key_keys(key, held(modifiers));
    if (session == nullptr || keys.empty()) {
        return false;
    }
    messages_on_key();
    session->nvim.input(keys);
    return true;
}

bool CodeEditor::text_input(std::string_view text) {
    Session* session = shown_session();
    if (session == nullptr || text.empty()) {
        return false;
    }
    // Typed text never passes input_capture (the Ui gives it to the
    // focused widget alone): nvim's answer still needs the frames.
    nvim_frames_.poked();
    request_frame();
    messages_on_key();
    session->nvim.input(sq::nvim::text_keys(text, held({})));
    return true;
}

bool CodeEditor::key_text(std::string_view text, sq::app::KeyModifiers modifiers) {
    Session* session = shown_session();
    if (session == nullptr || text.empty()) {
        return false;
    }
    nvim_frames_.poked();  // as text_input: no input_capture on the way
    request_frame();
    messages_on_key();
    session->nvim.input(sq::nvim::text_keys(text, held(modifiers)));
    return true;
}

void CodeEditor::input_event(sq::gui::InputEvent& event) {
    nvim_frames_.poked();  // nvim answers it: the frames that take the answer
    // Tab and the arrows are nvim's, not the focus's.
    if (event.type == sq::gui::InputType::navigation) {
        event.handle();
        event.stop();
        return;
    }
    sq::gui::Widget::input_event(event);
}

void CodeEditor::input_capture(sq::gui::InputEvent& event) {
    nvim_frames_.poked();
    sq::gui::Widget::input_capture(event);
}

void CodeScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("code_view").grow();
}

sq::SettingSection code_settings() noexcept {
    return {.title = "Code", .entries = code_entries, .plugin = {}, .id = "code", .icon = "md-code_tags"};
}

sq::SettingSection native_editor_settings() noexcept {
    return {.title = "Native editor",
            .entries = native_entries,
            .plugin = {},
            .id = "native_editor",
            .icon = "md-pencil_outline"};
}

std::unique_ptr<sq::gui::Widget> make_code(sq::Stage& stage) {
    if (!workspace_open()) {
        // Brought back by Android after it ended the app: the same workspace.
        bring_back_workspace(stage);
        if (workspace_open()) {
            open_code_editor(stage, workspace_path(), {}, 0);
        }
    }
    if (!grid_view()) {
        // The grid view's nvims are not shown now: asked to quit, so the
        // native view's nvim has the socket (one with anything unsaved, or a
        // terminal's job running, stays, and the native view asks about it).
        bool asked = false;
        for (const auto& [workspace, session] : sessions) {
            if (session != nullptr && session->nvim.running()) {
                quit_nvim_if_saved(session->nvim);
                asked = true;
            }
        }
        GridNvims grid;
        if (asked) {
            grid.running = [] {
                std::vector<std::string> out;
                for (const auto& [workspace, session] : sessions) {
                    if (session != nullptr && session->nvim.running()) {
                        out.push_back(workspace);
                    }
                }
                return out;
            };
            grid.end = [](const std::string& workspace, bool save) {
                const auto at = sessions.find(workspace);
                if (at != sessions.end() && at->second != nullptr && at->second->nvim.running()) {
                    end_nvim(at->second->nvim, save);
                }
            };
        }
        int percent = 100;
        if (sq::files::FileSystem* files = stage.files()) {
            if (const int read = read_font(*files); read > 0) {
                percent = read;
            }
        }
        return std::make_unique<NativeCode>(stage, font_units, percent, std::move(grid));
    }
    return std::make_unique<CodeEditor>(stage);
}

namespace {

/// `ask` for Code: there at once where Code is shown, else Code shown first
/// (the open workspace's, as it was left), which takes it as it acts.
void in_code(sq::Stage& stage, CodeAsk ask, std::string line, std::optional<std::size_t> pin,
             std::optional<CodeAt> at, bool from_home = false) {
    const bool here = stage.showing<CodeScreen>();
    ask_code(ask, std::move(line), pin, here ? at : std::nullopt, from_home);
    if (here) {
        return;
    }
    if (!workspace_open() || !open_native_file(stage, workspace_path(), {}, 0)) {
        forget_code_ask();  // no Code to show it in
        return;
    }
    go_code(stage);
}

}  // namespace

void run_in_code(sq::Stage& stage, std::string line) {
    in_code(stage, CodeAsk::run, std::move(line), std::nullopt, std::nullopt);
}

void run_from_home(sq::Stage& stage, std::string line) {
    in_code(stage, CodeAsk::run, std::move(line), std::nullopt, std::nullopt, true);
}

std::unique_ptr<sq::gui::Widget> commands_panel(sq::Stage& stage, sq::gui::Drawer& drawer) {
    if (grid_view() || !workspace_open()) {
        return nullptr;
    }
    sq::Stage* on = &stage;
    sq::gui::Drawer* made = &drawer;
    const CommandUse use{
        .run =
            [on, made](std::string line) {
                made->close();
                in_code(*on, CodeAsk::run, std::move(line), std::nullopt, std::nullopt);
            },
        .hold =
            [on, made](std::string line, float x, float y, std::optional<std::size_t> pin) {
                if (!on->showing<CodeScreen>()) {
                    made->close();  // its pane opens over Code
                }
                in_code(*on, CodeAsk::hold, std::move(line), pin, CodeAt{.x = x, .y = y});
            }};
    return std::make_unique<CommandsDrawer>(stage, use, [on, made] {
        made->close();
        in_code(*on, CodeAsk::pane, {}, std::nullopt, std::nullopt);
    });
}

void start_drawers() noexcept {
    set_commands_panel(&commands_panel);
}

}  // namespace sqide
