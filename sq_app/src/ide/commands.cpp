// sqIDE: Code's commands (commands.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.code;
import std;

namespace sqide {

namespace {

constexpr std::string_view pins_key = "code.pins";
/// The pane's width when it can have it, in logical units.
constexpr float pane_width = 340.0F;

[[nodiscard]] std::uint64_t preferences_generation() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    return kept != nullptr ? kept->generation() : 0;
}

}  // namespace

std::vector<std::string> pinned_lines() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    const std::string text = kept != nullptr ? kept->get_text(pins_key, "") : std::string();
    std::vector<std::string> out;
    std::string_view rest = text;
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        if (end > 0) {
            out.emplace_back(rest.substr(0, end));
        }
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return out;
}

void pin_lines(const std::vector<std::string>& lines) {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr) {
        return;
    }
    std::string joined;
    for (const std::string& line : lines) {
        joined += (joined.empty() ? "" : "\n") + line;
    }
    static_cast<void>(kept->set(pins_key, sq::data::JsonValue(joined)));
}

namespace {

/// sqIDE's own commands by group, in the order shown. One not here is
/// under App (a new one shows before it is placed).
constexpr auto own_groups = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"SqSave", "File"},
    {"SqFiles", "File"},
    {"SqSaveAll", "File"},
    {"SqClose", "File"},
    {"SqCloseAll", "File"},
    {"SqUndo", "Edit"},
    {"SqRedo", "Edit"},
    {"SqSelectAll", "Edit"},
    {"SqCut", "Edit"},
    {"SqCopy", "Edit"},
    {"SqPaste", "Edit"},
    {"SqKeyboard", "Edit"},
    {"SqDefinition", "Code"},
    {"SqReferences", "Code"},
    {"SqSymbols", "Code"},
    {"SqFindSymbol", "Code"},
    {"SqInfo", "Code"},
    {"SqRestartServer", "Code"},
    {"SqReplace", "Refactor"},
    {"SqRefactor", "Refactor"},
    {"SqRename", "Refactor"},
    {"SqFormat", "Refactor"},
    {"SqBuild", "Build"},
    {"SqRun", "Build"},
    {"SqTest", "Build"},
    {"SqInstall", "Build"},
    {"SqProblems", "Build"},
    {"SqDebug", "Debug"},
    {"SqDebugProgram", "Debug"},
    {"SqBreakpoint", "Debug"},
    {"SqBreakpointsClear", "Debug"},
    {"SqVariables", "Debug"},
    {"SqDebugOutput", "Debug"},
    {"SqDebugStop", "Debug"},
    {"SqGitChanges", "Git"},
    {"SqGitCommit", "Git"},
    {"SqGitHistory", "Git"},
    {"SqLine", "Go to"},
    {"SqDepth", "Go to"},
    {"SqFind", "Go to"},
    {"SqTop", "Go to"},
    {"SqEnd", "Go to"},
    {"SqHome", "App"},
    {"SqTerminal", "App"},
    {"SqWorkspaces", "App"},
    {"SqSettings", "App"},
});
constexpr std::array<std::string_view, 9> own_order{"File",  "Edit",  "Code", "Refactor", "Build",
                                                    "Debug", "Git",   "Go to", "App"};

/// Neovim's own commands by kind: those nvim has (its list is the truth),
/// every one of them under All too.
struct NvimGroup {
    std::string_view title;
    std::array<std::string_view, 16> names;
};
constexpr std::array<NvimGroup, 9> nvim_groups{{
    {"Files",
     {"edit", "enew", "write", "update", "wall", "saveas", "read", "file", "find", "Explore", "cd",
      "pwd", "browse", "oldfiles", "checktime", "wq"}},
    {"Buffers",
     {"buffers", "ls", "buffer", "bnext", "bprevious", "bfirst", "blast", "bdelete", "bwipeout",
      "badd", "ball", "sbuffer", "bunload", "files", "hide", "quit"}},
    {"Search and replace",
     {"substitute", "global", "vglobal", "vimgrep", "grep", "lvimgrep", "nohlsearch", "sort",
      "normal", "retab", "left", "center", "right", "copy", "move", "delete"}},
    {"Lists",
     {"copen", "cclose", "cnext", "cprevious", "cfirst", "clast", "make", "lopen", "lclose",
      "lnext", "lprevious", "chistory", "colder", "cnewer", "cdo", "cfdo"}},
    {"Undo", {"undo", "redo", "earlier", "later", "undolist"}},
    {"Marks and jumps",
     {"marks", "delmarks", "jumps", "changes", "registers", "tag", "tags", "pop", "tselect",
      "tjump", "clearjumps", "keepjumps"}},
    {"Help", {"help", "helpgrep", "options", "version", "messages", "checkhealth", "intro"}},
    {"Settings",
     {"set", "setlocal", "setglobal", "colorscheme", "filetype", "syntax", "highlight", "map",
      "noremap", "autocmd", "command", "let", "source", "runtime", "lua", "luafile"}},
    {"Folds and views",
     {"fold", "foldopen", "foldclose", "mkview", "loadview", "mksession", "diffthis", "diffoff",
      "diffupdate", "redraw", "terminal"}},
}};

[[nodiscard]] char lower(char c) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

/// `part` in `whole`, case aside.
[[nodiscard]] bool has(std::string_view whole, std::string_view part) {
    return part.empty() ||
           !std::ranges::search(whole, part, {}, lower, lower).empty();
}

/// The line's words, its ':' and spaces left out.
[[nodiscard]] std::vector<std::string_view> words_of(std::string_view line) {
    std::vector<std::string_view> out;
    while (!line.empty()) {
        const std::size_t from = line.find_first_not_of(" :\t");
        if (from == std::string_view::npos) {
            break;
        }
        line.remove_prefix(from);
        const std::size_t end = std::min(line.find_first_of(" \t"), line.size());
        out.push_back(line.substr(0, end));
        line.remove_prefix(end);
    }
    return out;
}

/// The line has an argument: a command's name, then more.
[[nodiscard]] bool has_argument(std::string_view line) {
    const std::size_t from = line.find_first_not_of(" :");
    return from != std::string_view::npos &&
           line.find_first_of(" \t", from) != std::string_view::npos &&
           line.find_first_not_of(" \t", line.find_first_of(" \t", from)) !=
               std::string_view::npos;
}

/// The name `line` starts with: a ':' and blanks before it, and a '!' or
/// an argument after it, left out (`SqBuild`, `write`, `w`).
[[nodiscard]] std::string_view name_of(std::string_view line) {
    const std::size_t from = std::min(line.find_first_not_of(" \t:"), line.size());
    line.remove_prefix(from);
    const auto end = std::ranges::find_if(line, [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) == 0 && c != '_';
    });
    return line.substr(0, static_cast<std::size_t>(end - line.begin()));
}

/// `path` (under the app's own files: `usr/…`) read in place; empty when
/// it is not there.
[[nodiscard]] sq::files::MappedFile mapped(sq::Stage& stage, const std::string& path) {
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr) {
        return {};
    }
    sq::files::MapResult got = files->map(sq::files::FileType::Local, path);
    return got.has_value() ? std::move(*got) : sq::files::MappedFile{};
}

[[nodiscard]] std::string_view text_of(const sq::files::MappedFile& file) noexcept {
    const std::span<const std::byte> bytes = file.bytes();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/// Where the help is: nvim-sqide's for sqIDE's own commands, Neovim's runtime's.
constexpr std::string_view own_help = "usr/share/nvim/site/pack/sq/opt/nvim-sqide/doc/sqide.txt";
constexpr std::string_view nvim_doc = "usr/share/nvim/runtime/doc/";

/// The quickref pane: a command's help entry, under its name, in a card
/// as wide as a help marker's (wider on a wide screen) and as tall as it
/// needs, up to most of the screen (it scrolls past that); buttons under it.
class QuickrefCard final : public sq::gui::Widget {
public:
    QuickrefCard(std::string title, std::string text, std::vector<QuickrefAction> actions,
                 sq::gui::Size room) {
        room_ = room;
        auto rows = std::make_unique<sq::gui::Table>();
        auto name = std::make_unique<sq::gui::Label>(std::move(title));
        rows->add(std::move(name)).align(sq::gui::Alignment::start).pad(4.0F);
        rows->row();
        auto entry = std::make_unique<sq::gui::Label>(std::move(text));
        entry->set_overflow(sq::gui::TextOverflow::wrap);
        rows->add(std::move(entry)).fill_x().grow_x().pad(4.0F);
        rows->row();
        if (!actions.empty()) {
            auto buttons = std::make_unique<sq::gui::Table>();
            for (QuickrefAction& action : actions) {
                buttons
                    ->add(std::make_unique<sq::gui::Button>(
                        std::move(action.label),
                        [this, run = std::move(action.run)] {
                            if (run) {
                                run();
                            }
                            close();
                        }))
                    .pad(4.0F);
            }
            rows->add(std::move(buttons)).align(sq::gui::Alignment::start);
            rows->row();
        }
        rows_ = rows.get();
        back_ = &static_cast<sq::gui::Panel&>(
            add_actor(std::make_unique<sq::gui::Panel>("tooltip")));
        scroller_ =
            &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
        static_cast<void>(scroller_->set_content(std::move(rows)));
    }

    /// Where it was opened, for a button to close it with.
    void opened(sq::gui::Popups* popups) noexcept { popups_ = popups; }

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override {
        const float wide = std::min(std::max(skin.help_marker_style("default").card_width, 360.0F),
                                    std::max(160.0F, room_.width - 16.0F));
        const float tall = rows_->height_for_width(painter, skin, wide - (pad * 2.0F));
        return {wide, std::min(tall + (pad * 2.0F), std::max(120.0F, room_.height * 0.6F))};
    }

    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        back_->set_bounds(0.0F, 0.0F, width(), height());
        scroller_->set_bounds(pad, pad, std::max(0.0F, width() - (pad * 2.0F)),
                              std::max(0.0F, height() - (pad * 2.0F)));
        for (sq::gui::Widget* part : {static_cast<sq::gui::Widget*>(back_),
                                      static_cast<sq::gui::Widget*>(scroller_)}) {
            part->invalidate_layout();
            part->validate_layout(painter, skin);
        }
    }

    /// A tap on the pane stays on it (one outside closes it).
    bool pointer_event(const sq::gui::PointerEvent& event) override {
        return contains(event.x, event.y);
    }

private:
    static constexpr float pad = 8.0F;

    void close() {
        if (popups_ != nullptr) {
            popups_->close(*this);  // after the tap is delivered
        }
    }

    sq::gui::Size room_;
    sq::gui::Panel* back_ = nullptr;
    Scroller* scroller_ = nullptr;
    sq::gui::Table* rows_ = nullptr;
    sq::gui::Popups* popups_ = nullptr;
};

}  // namespace

std::string quickref(sq::Stage& stage, std::string_view line) {
    const std::string name(name_of(line));
    if (name.empty()) {
        return "Hold a command to read its entry in the help.";
    }
    const std::string tag = ":" + name;
    std::string entry;
    if (name.starts_with("Sq")) {
        const sq::files::MappedFile help = mapped(stage, std::string(own_help));
        entry = sq::nvim::help_entry(text_of(help), tag);
    } else {
        const sq::files::MappedFile tags = mapped(stage, std::string(nvim_doc) + "tags");
        const std::string_view file = sq::nvim::help_file_of(text_of(tags), tag);
        if (!file.empty()) {
            const sq::files::MappedFile help =
                mapped(stage, std::string(nvim_doc) + std::string(file));
            entry = sq::nvim::help_entry(text_of(help), tag);
        }
    }
    if (entry.empty()) {
        // A plugin's command: what it says of itself.
        if (const std::optional<PluginCommand> plugin = PluginCatalog::the().find(name)) {
            return plugin_quickref(*plugin);
        }
        return "No entry for :" + name + " in the help.";
    }
    return entry;
}

void open_quickref(sq::gui::Widget& owner, sq::Stage& stage, std::string_view line, float root_x,
                   float root_y, std::vector<QuickrefAction> actions) {
    sq::gui::Popups* popups = sq::gui::popups_of(owner);
    if (popups == nullptr) {
        return;
    }
    // The room the screen has: the root's, from the owner up.
    const sq::gui::Actor* top = &owner;
    while (top->parent() != nullptr) {
        top = top->parent();
    }
    const sq::gui::Rectangle screen = sq::gui::root_bounds(*top);
    const std::string_view name = name_of(line);
    auto card = std::make_unique<QuickrefCard>(":" + std::string(name), quickref(stage, line),
                                               std::move(actions),
                                               sq::gui::Size{screen.width, screen.height});
    QuickrefCard& made = *card;
    if (popups->open(owner, std::move(card), sq::gui::Rectangle{root_x, root_y, 1.0F, 1.0F},
                     sq::gui::PopupPlace::below) != nullptr) {
        made.opened(popups);
    }
}

std::vector<QuickrefAction> pin_actions(std::size_t index) {
    const std::size_t count = pinned_lines().size();
    if (index >= count) {
        return {};
    }
    // Each acts on the pins as they are when it is pressed.
    const auto change = [index](auto how) {
        return [index, how] {
            std::vector<std::string> pins = pinned_lines();
            if (index < pins.size()) {
                how(pins);
                pin_lines(pins);  // the tree and the drawer are made again
            }
        };
    };
    std::vector<QuickrefAction> out;
    out.push_back({"Unpin", change([index](std::vector<std::string>& pins) {
                       pins.erase(pins.begin() + static_cast<std::ptrdiff_t>(index));
                   })});
    if (index > 0) {
        out.push_back({"Move up", change([index](std::vector<std::string>& pins) {
                           std::swap(pins[index], pins[index - 1]);
                       })});
    }
    if (index + 1 < count) {
        out.push_back({"Move down", change([index](std::vector<std::string>& pins) {
                           std::swap(pins[index], pins[index + 1]);
                       })});
    }
    return out;
}

namespace {

/// Each section's icon (Nerd Fonts' names, as icon_for takes them).
constexpr auto section_icons = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"Pinned", "md-pin"},
    {"File", "md-file"},
    {"Edit", "md-pencil"},
    {"Code", "md-code_braces"},
    {"Refactor", "md-wrench"},
    {"Build", "md-hammer"},
    {"Debug", "md-bug"},
    {"Git", "md-git"},
    {"Go to", "md-arrow_right_bold"},
    {"App", "md-apps"},
    {"Neovim", "custom-vim"},
    {"Completions", "md-format_list_bulleted"},
});

/// A command's own icon, where it has one; else its section's.
constexpr auto command_icons = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"SqSave", "md-content_save"},
    {"SqSaveAll", "md-content_save_all"},
    {"SqFiles", "md-file_tree"},
    {"SqClose", "md-close"},
    {"SqUndo", "md-undo"},
    {"SqRedo", "md-redo"},
    {"SqCut", "md-content_cut"},
    {"SqCopy", "md-content_copy"},
    {"SqPaste", "md-content_paste"},
    {"SqKeyboard", "md-keyboard"},
    {"SqFind", "md-magnify"},
    {"SqFindSymbol", "md-magnify"},
    {"SqDepth", "md-arrow_collapse_vertical"},
    {"SqRun", "md-play"},
    {"SqTest", "md-test_tube"},
    {"SqTerminal", "md-console"},
    {"SqSettings", "md-cog"},
    {"SqHome", "md-home"},
    {"write", "md-content_save"},
    {"undo", "md-undo"},
    {"redo", "md-redo"},
    {"help", "md-help_circle"},
    {"terminal", "md-console"},
});

/// Normal mode's keys for the same thing, where there are some.
constexpr auto command_keys = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"SqUndo", "u"},
    {"SqRedo", "Ctrl-R"},
    {"undo", "u"},
    {"redo", "Ctrl-R"},
    {"fold", "zf"},
    {"foldopen", "zo"},
    {"foldclose", "zc"},
    {"tag", "Ctrl-]"},
    {"pop", "Ctrl-T"},
    {"file", "Ctrl-G"},
    {"redraw", "Ctrl-L"},
    {"nohlsearch", ""},
});

[[nodiscard]] std::string_view looked_up(
    std::span<const std::pair<std::string_view, std::string_view>> table, std::string_view key) {
    const auto at = std::ranges::find(table, key, [](const auto& p) { return p.first; });
    return at != table.end() ? at->second : std::string_view{};
}

/// A row's button: `icon` and `text`, flat to the left.
[[nodiscard]] std::unique_ptr<sq::gui::Button> icon_button(sq::Stage& stage, std::string text,
                                                           std::string_view icon,
                                                           std::function<void()> tap) {
    auto button = std::make_unique<sq::gui::Button>(std::move(text), std::move(tap));
    if (!icon.empty()) {
        if (sq::gui::DrawablePtr drawn = icon_for(&stage, icon)) {
            button->set_icon(std::move(drawn));
        }
    }
    return button;
}

}  // namespace

CommandsPane::CommandsPane(sq::Stage& stage, ExLine& ex, std::vector<std::string> own,
                           std::function<void()> before)
    : stage_(stage), ex_(ex), own_(std::move(own)), before_(std::move(before)) {
    auto top = std::make_unique<sq::gui::Table>();
    top->add(std::make_unique<sq::gui::Label>(":")).pad(4.0F);
    auto line = std::make_unique<sq::gui::TextField>();
    line_ = line.get();
    top->add(std::move(line)).fill_x().grow_x().pad(4.0F);
    top->add(icon_button(stage_, "Run", "md-play",
                         [this] {
                             const std::string typed = line_->text();
                             if (typed.find_first_not_of(" :") != std::string::npos) {
                                 run(typed);
                             }
                         }))
        .pad(4.0F);
    top_ = &static_cast<sq::gui::Table&>(add_actor(std::move(top)));
    scroller_ = &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
    fill();
}

void CommandsPane::set_plugins(
    std::vector<std::pair<std::string, std::vector<std::string>>> groups) {
    plugins_ = std::move(groups);
    fill();
}

sq::gui::Size CommandsPane::preferred_size(sq::gui::Painter& painter,
                                           const sq::gui::Skin& skin) const {
    // As wide as it can be up to its width (the drawer gives at most its
    // share), as tall as the drawer: its rows scroll.
    const sq::gui::Size line = top_->preferred_size(painter, skin);
    return {std::max(line.width, pane_width), line.height};
}

void CommandsPane::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    const float line = top_->preferred_size(painter, skin).height;
    top_->set_bounds(0.0F, 0.0F, width(), line);
    scroller_->set_bounds(0.0F, line, width(), std::max(0.0F, height() - line));
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(top_), static_cast<sq::gui::Widget*>(scroller_)}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void CommandsPane::act(double delta_seconds) {
    // nvim's commands, asked until they come (nvim may start after the
    // pane is made, or Vim keys be turned on), a second apart; then one
    // question at a time about a line with an argument (a fast typist
    // queues none).
    retry_ += delta_seconds;
    if (asked_all_ && nvim_.empty() && !asking_ && retry_ >= 1.0) {
        asked_all_ = false;
    }
    if (!asked_all_ && !asking_) {
        retry_ = 0.0;
        asked_all_ = true;
        ex_.ask("");
        asking_ = true;
        asked_.clear();
    }
    if (asking_) {
        if (std::optional<std::vector<std::string>> got = ex_.matches()) {
            asking_ = false;
            if (nvim_.empty() && asked_.empty()) {
                nvim_ = std::move(*got);
                std::erase_if(nvim_, [](const std::string& n) { return n.starts_with("Sq"); });
                dirty_ = dirty_ || !nvim_.empty();  // none yet: nothing to show again
            } else {
                matches_ = std::move(*got);
                if (matches_.size() > most_matches) {
                    matches_.resize(most_matches);
                }
                dirty_ = true;
            }
        }
    }
    const std::string& now = line_->text();
    if (!asking_ && has_argument(now) && now != asked_) {
        asked_ = now;
        matches_.clear();
        ex_.ask(asked_);
        asking_ = true;
    }
    if (now != shown_ || preferences_generation() != generation_) {
        dirty_ = true;
    }
    // Made again here, never inside a row's own tap: the row would go
    // while it is being told.
    if (dirty_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

bool CommandsPane::is_open(const std::string& key) const {
    return std::ranges::find(opened_, key) != opened_.end();
}

void CommandsPane::run(std::string line) {
    if (before_) {
        before_();  // the drawer closes, then it runs
    }
    ex_.run(line);
}

void CommandsPane::add_header(sq::gui::Table& rows, const std::string& key,
                              const std::string& title, std::string_view icon, std::size_t count,
                              bool open, int depth) {
    // Tapped: open or shut (made again next frame).
    const auto toggle = [this, key] {
        if (const auto at = std::ranges::find(opened_, key); at != opened_.end()) {
            opened_.erase(at);
        } else {
            opened_.push_back(key);
        }
        dirty_ = true;
    };
    auto row = std::make_unique<sq::gui::Table>();
    row->add(icon_button(stage_, title, icon, toggle)).fill_x().grow_x();
    auto counted = std::make_unique<sq::gui::Label>(std::to_string(count));
    counted->set_muted(true);
    row->add(std::move(counted)).pad(sq::gui::Insets{.left = 6.0F, .right = 6.0F});
    row->add(icon_button(stage_, {}, open ? "md-chevron_down" : "md-chevron_right", toggle));
    rows.add(std::move(row))
        .fill_x()
        .grow_x()
        .pad(sq::gui::Insets{
            .left = 4.0F + (16.0F * static_cast<float>(depth)), .top = 4.0F, .right = 4.0F});
    rows.row();
}

void CommandsPane::add_command(sq::gui::Table& rows, const std::string& line, std::string_view icon,
                               int depth, bool pinned) {
    const std::string_view name = name_of(line);
    auto row = std::make_unique<sq::gui::Table>();
    // Its box: pinned or not (the pins are made again next frame).
    auto box = std::make_unique<sq::gui::CheckBox>(std::string(), pinned);
    box->set_on_change([line](bool on) {
        std::vector<std::string> pins = pinned_lines();
        const auto at = std::ranges::find(pins, line);
        if (on && at == pins.end()) {
            pins.push_back(line);
        } else if (!on && at != pins.end()) {
            pins.erase(at);
        }
        pin_lines(pins);
    });
    row->add(std::move(box));
    const std::string_view own_icon = looked_up(command_icons, name);
    auto button = std::make_unique<Held<sq::gui::Button>>(
        [this, line](float x, float y) { open_quickref(*this, stage_, line, x, y); }, ":" + line,
        [this, line] {
            // Into the line: Run runs it; an argument can be typed after it.
            line_->set_text(line);
            shown_ = line;  // the rows stay as they are: a choice, not a search
        });
    if (sq::gui::DrawablePtr drawn = icon_for(&stage_, own_icon.empty() ? icon : own_icon)) {
        button->set_icon(std::move(drawn));
    }
    row->add(std::move(button)).fill_x().grow_x();
    if (const std::string_view keys = looked_up(command_keys, name); !keys.empty()) {
        auto shown = std::make_unique<sq::gui::Label>(std::string(keys));
        shown->set_muted(true);
        row->add(std::move(shown)).pad(sq::gui::Insets{.left = 6.0F, .right = 6.0F});
    }
    rows.add(std::move(row))
        .fill_x()
        .grow_x()
        .pad(sq::gui::Insets{
            .left = 12.0F + (16.0F * static_cast<float>(depth)), .top = 1.0F, .right = 4.0F});
    rows.row();
}

void CommandsPane::add_pin(sq::gui::Table& rows, std::size_t index) {
    const std::string line = pins_[index];
    auto row = std::make_unique<sq::gui::Table>();
    auto box = std::make_unique<sq::gui::CheckBox>(std::string(), true);
    box->set_on_change([index](bool /*on*/) {
        for (QuickrefAction& unpin : pin_actions(index)) {
            unpin.run();  // the first: Unpin
            break;
        }
    });
    row->add(std::move(box));
    std::string_view icon = looked_up(command_icons, name_of(line));
    auto button = std::make_unique<Held<sq::gui::Button>>(
        [this, index, line](float x, float y) {
            open_quickref(*this, stage_, line, x, y, pin_actions(index));
        },
        ":" + line, [this, line] { run(line); });
    if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon.empty() ? "md-pin" : icon)) {
        button->set_icon(std::move(drawn));
    }
    row->add(std::move(button)).fill_x().grow_x();
    // Up and down: the order the pins have.
    const auto move = [index](bool up) {
        return [index, up] {
            std::vector<std::string> pins = pinned_lines();
            const std::size_t other = up ? index - 1 : index + 1;
            if (index < pins.size() && other < pins.size()) {
                std::swap(pins[index], pins[other]);
                pin_lines(pins);
            }
        };
    };
    auto up = icon_button(stage_, {}, "md-chevron_up", move(true));
    up->set_enabled(index > 0);
    row->add(std::move(up));
    auto down = icon_button(stage_, {}, "md-chevron_down", move(false));
    down->set_enabled(index + 1 < pins_.size());
    row->add(std::move(down));
    rows.add(std::move(row))
        .fill_x()
        .grow_x()
        .pad(sq::gui::Insets{.left = 12.0F, .top = 1.0F, .right = 4.0F});
    rows.row();
}

void CommandsPane::fill() {
    dirty_ = false;
    generation_ = preferences_generation();
    shown_ = line_->text();
    pins_ = pinned_lines();
    const float scrolled = scroller_->scroll();
    auto rows = std::make_unique<sq::gui::Table>();
    const std::vector<std::string_view> words = words_of(shown_);
    const bool searching = !words.empty();
    // Each word of the search in the command's name or its section's.
    const auto passing = [&](const std::vector<std::string>& names,
                             std::initializer_list<std::string_view> over) {
        std::vector<std::string> out;
        for (const std::string& name : names) {
            if (std::ranges::all_of(words, [&](std::string_view word) {
                    return has(name, word) || std::ranges::any_of(over, [&](std::string_view g) {
                               return has(g, word);
                           });
                })) {
                out.push_back(name);
            }
        }
        return out;
    };
    // The pins, always open, unless the search leaves none.
    if (!pins_.empty() && !has_argument(shown_)) {
        std::vector<std::size_t> shown_pins;
        for (std::size_t i = 0; i < pins_.size(); ++i) {
            if (!passing({pins_[i]}, {"Pinned"}).empty()) {
                shown_pins.push_back(i);
            }
        }
        if (!shown_pins.empty()) {
            add_header(*rows, "Pinned", "Pinned", "md-pin", shown_pins.size(), true, 0);
            for (const std::size_t i : shown_pins) {
                add_pin(*rows, i);
            }
        }
    }
    const auto section = [&](const std::string& key, const std::string& title,
                             std::string_view icon, const std::vector<std::string>& names,
                             std::size_t total, int depth) {
        if (names.empty()) {
            return;
        }
        const bool open = searching || is_open(key);
        add_header(*rows, key, title, icon, searching ? names.size() : total, open, depth);
        if (!open) {
            return;
        }
        const std::size_t shown = std::min(names.size(), most_matches);
        for (std::size_t i = 0; i < shown; ++i) {
            add_command(*rows, names[i], icon, depth + 1,
                        std::ranges::find(pins_, names[i]) != pins_.end());
        }
        if (names.size() > shown) {
            auto more = std::make_unique<sq::gui::Label>(std::to_string(names.size() - shown) +
                                                         " more: type to narrow them");
            more->set_muted(true);
            rows->add(std::move(more))
                .align(sq::gui::Alignment::start)
                .pad(sq::gui::Insets{.left = 28.0F + (16.0F * static_cast<float>(depth)),
                                     .top = 2.0F});
            rows->row();
        }
    };
    if (has_argument(shown_)) {
        // What the line completes to: a match tapped is put into the line.
        std::vector<std::string> lines;
        lines.reserve(matches_.size());
        for (const std::string& match : matches_) {
            lines.push_back(sq::code::completed_line(shown_, match));
        }
        if (!lines.empty()) {
            add_header(*rows, "Completions", "Completions", "md-format_list_bulleted", lines.size(),
                       true, 0);
            for (const std::string& l : lines) {
                add_command(*rows, l, "md-format_list_bulleted", 1,
                            std::ranges::find(pins_, l) != pins_.end());
            }
        }
    } else {
        for (const std::string_view title : own_order) {
            std::vector<std::string> names;
            for (const auto& [name, in] : own_groups) {
                if (in == title && std::ranges::find(own_, name) != own_.end() &&
                    std::ranges::find(names, name) == names.end()) {
                    names.emplace_back(name);
                }
            }
            if (title == "App") {
                for (const std::string& name : own_) {
                    if (std::ranges::find(own_groups, name, [](const auto& p) {
                            return p.first;
                        }) == own_groups.end()) {
                        names.push_back(name);  // not placed yet
                    }
                }
            }
            const std::string t(title);
            section(t, t, looked_up(section_icons, title), passing(names, {title}), names.size(),
                    0);
        }
        // The plugins', each under its title (Settings, Plugins).
        for (const auto& [title, names] : plugins_) {
            section(title, title, "md-puzzle", passing(names, {title}), names.size(), 0);
        }
        if (!nvim_.empty()) {
            // Neovim's: a section of sections, its kinds then All.
            std::vector<std::pair<std::string, std::vector<std::string>>> kinds;
            std::size_t passing_count = 0;
            for (const NvimGroup& kind : nvim_groups) {
                std::vector<std::string> names;
                for (const std::string_view name : kind.names) {
                    if (!name.empty() && std::ranges::find(nvim_, name) != nvim_.end()) {
                        names.emplace_back(name);
                    }
                }
                kinds.emplace_back(std::string(kind.title), std::move(names));
            }
            std::vector<std::string> all = passing(nvim_, {"Neovim", "All"});
            passing_count = all.size();
            if (passing_count > 0) {
                const bool open = searching || is_open("Neovim");
                add_header(*rows, "Neovim", "Neovim", "custom-vim",
                           searching ? passing_count : nvim_.size(), open, 0);
                if (open) {
                    for (const auto& [title, names] : kinds) {
                        section("Neovim/" + title, title, "custom-vim",
                                passing(names, {"Neovim", title}), names.size(), 1);
                    }
                    section("Neovim/All", "All", "custom-vim", all, nvim_.size(), 1);
                }
            }
        }
    }
    static_cast<void>(scroller_->set_content(std::move(rows)));
    scroller_->set_scroll(scrolled);  // where it was (clamped to what is there)
    invalidate_layout();
}

}  // namespace sqide
