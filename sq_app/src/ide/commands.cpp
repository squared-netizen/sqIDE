// sqIDE: Code's commands (commands.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.code;
import sq.text;
import std;

namespace sqide {

namespace {

constexpr std::string_view pins_key = "code.pins";
/// Each command's last arguments: a line each, its name, a tab, them.
constexpr std::string_view arguments_key = "code.args";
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

void unpin_commands(const std::vector<std::string>& commands) {
    if (commands.empty()) {
        return;
    }
    std::vector<std::string> pins = pinned_lines();
    const std::size_t before = pins.size();
    std::erase_if(pins, [&commands](const std::string& line) {
        std::string_view name = line;
        if (name.starts_with(':')) {
            name.remove_prefix(1);
        }
        name = name.substr(0, name.find(' '));
        return std::ranges::find(commands, name) != commands.end();
    });
    if (pins.size() != before) {
        pin_lines(pins);
    }
}

std::string last_arguments(std::string_view name) {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr || name.empty()) {
        return {};
    }
    const std::string text = kept->get_text(arguments_key, "");
    std::string_view rest = text;
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        const std::string_view line = rest.substr(0, end);
        if (const std::size_t tab = line.find('\t');
            tab != std::string_view::npos && line.substr(0, tab) == name) {
            return std::string(line.substr(tab + 1));
        }
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return {};
}

void remember_arguments(std::string_view name, std::string_view arguments) {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr || name.empty() || arguments.find('\n') != std::string_view::npos) {
        return;
    }
    const std::string text = kept->get_text(arguments_key, "");
    std::string joined;
    std::string_view rest = text;
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        const std::string_view line = rest.substr(0, end);
        const std::size_t tab = line.find('\t');
        if (!line.empty() && (tab == std::string_view::npos || line.substr(0, tab) != name)) {
            joined += (joined.empty() ? "" : "\n") + std::string(line);
        }
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    if (!arguments.empty()) {
        joined += (joined.empty() ? "" : "\n") + std::string(name) + "\t" + std::string(arguments);
    }
    if (joined != text) {
        static_cast<void>(kept->set(arguments_key, sq::data::JsonValue(joined)));
    }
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
    {"SqComplete", "Code"},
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

/// What the line searches for: squared's query, as every search bar reads
/// it, or (a line that starts with ':') a command line's words alone, so
/// nvim's own :match stays a command.
[[nodiscard]] sq::text::Query query_of(std::string_view line) {
    const std::size_t from = line.find_first_not_of(" \t");
    if (from != std::string_view::npos && line[from] == ':') {
        std::string words(line.substr(from + 1));
        std::ranges::replace(words, '\'', ' ');
        std::ranges::replace(words, '"', ' ');
        return sq::text::Query::parse(words);
    }
    return sq::text::Query::parse(line);
}

/// A search with a pattern (sqedit's match), not a command to run.
[[nodiscard]] bool is_pattern(const sq::text::Query& query) {
    return query.kind() == sq::text::Query::Kind::pattern ||
           query.kind() == sq::text::Query::Kind::broken;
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
                 sq::gui::Size room, std::optional<ArgumentForm> form) {
        room_ = room;
        auto rows = std::make_unique<sq::gui::Table>();
        auto name = std::make_unique<sq::gui::Label>(std::move(title));
        rows->add(std::move(name)).align(sq::gui::Alignment::start).pad(4.0F);
        rows->row();
        if (form) {
            // Its arguments first: the last ones, to change; Run runs them.
            auto line = std::make_unique<sq::gui::Table>();
            auto field = std::make_unique<sq::gui::TextField>();
            field->set_text(form->arguments);
            arguments_ = field.get();
            auto said = std::make_unique<sq::gui::Label>("Arguments");
            said->set_muted(true);
            line->add(std::move(said)).pad(4.0F);
            run_ = std::move(form->run);
            line->add(std::move(field)).fill_x().grow_x().pad(4.0F);
            line->add(std::make_unique<sq::gui::Button>("Run", [this] {
                    if (run_) {
                        run_(arguments_->text());
                    }
                    close();
                }))
                .pad(4.0F);
            rows->add(std::move(line)).fill_x().grow_x();
            rows->row();
        }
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
    sq::gui::TextField* arguments_ = nullptr;
    std::function<void(std::string)> run_;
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
                   float root_y, std::vector<QuickrefAction> actions,
                   std::optional<ArgumentForm> form) {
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
                                               sq::gui::Size{screen.width, screen.height},
                                               std::move(form));
    QuickrefCard& made = *card;
    if (popups->open(owner, std::move(card), sq::gui::Rectangle{root_x, root_y, 1.0F, 1.0F},
                     sq::gui::PopupPlace::below) != nullptr) {
        made.opened(popups);
    }
}

std::string with_last_arguments(const std::string& line) {
    if (has_argument(line)) {
        return line;
    }
    const std::string arguments = last_arguments(name_of(line));
    return arguments.empty() ? line : line + " " + arguments;
}

void open_command(sq::gui::Widget& owner, sq::Stage& stage, const std::string& line, float root_x,
                  float root_y, std::optional<std::size_t> pin, bool takes_arguments,
                  std::function<void(std::string)> run) {
    std::vector<QuickrefAction> actions;
    if (pin) {
        actions = pin_actions(*pin);
    } else {
        // Pinned as it would run now: with the arguments it would take.
        actions.push_back({"Pin", [pinned = with_last_arguments(line)] {
                               std::vector<std::string> pins = pinned_lines();
                               if (std::ranges::find(pins, pinned) == pins.end()) {
                                   pins.push_back(pinned);
                                   pin_lines(pins);
                               }
                           }});
    }
    std::optional<ArgumentForm> form;
    if (takes_arguments) {
        // A pin's arguments are its own (in its line); a command's its last.
        const std::string name(name_of(line));
        const std::size_t after = line.find(name) + name.size();
        const std::string_view given = std::string_view(line).substr(std::min(after, line.size()));
        const std::size_t from = given.find_first_not_of(" \t");
        std::string arguments = from == std::string_view::npos ? std::string()
                                                                : std::string(given.substr(from));
        if (arguments.empty() && !pin) {
            arguments = last_arguments(name);
        }
        form = ArgumentForm{
            .arguments = std::move(arguments),
            .run = [name, pin, run = std::move(run)](std::string typed) {
                if (!pin) {
                    remember_arguments(name, typed);
                }
                if (run) {
                    run(typed.empty() ? name : name + " " + typed);
                }
            }};
    }
    open_quickref(owner, stage, line, root_x, root_y, std::move(actions), std::move(form));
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

}  // namespace

// ---- ids: a group's row, and a command's in it --------------------------------

namespace {

/// A group's id: its index + 1, in the high bits; a command's adds its
/// place in the group + 1 (0 is the root's).
constexpr unsigned group_shift = 24;
constexpr std::uint64_t in_group_mask = (std::uint64_t{1} << group_shift) - 1;
/// The "type to narrow" row at the end of a long group: no command.
constexpr std::uint64_t more_row = in_group_mask;

[[nodiscard]] constexpr std::uint64_t group_id(std::size_t group) noexcept {
    return std::uint64_t{group + 1} << group_shift;
}
[[nodiscard]] constexpr std::uint64_t command_id(std::size_t group, std::size_t at) noexcept {
    return group_id(group) | std::uint64_t{at + 1};
}

/// Where the tree's point (`x`, `y`) is in the root's units.
[[nodiscard]] std::pair<float, float> on_screen(const sq::gui::Widget& widget, float x, float y) {
    const sq::gui::Rectangle at = sq::gui::root_bounds(widget);
    return {at.x + x, at.y + y};
}

/// What a command's row says: ':' and the line, and its key in Normal mode.
[[nodiscard]] std::string row_text(const std::string& line) {
    std::string out = ":" + line;
    if (const std::string_view keys = looked_up(command_keys, name_of(line)); !keys.empty()) {
        out += "   ";
        out += keys;
    }
    return out;
}

}  // namespace

// ---- the drawer: the pins, then Commands ----------------------------------------

CommandsDrawer::CommandsDrawer(sq::Stage& /*stage*/, CommandUse use, std::function<void()> commands)
    : use_(std::move(use)) {
    auto tree = std::make_unique<sq::gui::Tree>();
    // As tall as the pins are: the drawer gives it all it has above Commands.
    tree->set_preferred_rows(std::numeric_limits<std::uint32_t>::max());
    pins_tree_ = &static_cast<sq::gui::Tree&>(add_actor(std::move(tree)));
    auto button = std::make_unique<sq::gui::Button>("Commands", std::move(commands));
    commands_ = &static_cast<sq::gui::Button&>(add_actor(std::move(button)));
    pins_ = pinned_lines();
    generation_ = preferences_generation();
    pins_tree_->set_model(this);
}

sq::gui::Size CommandsDrawer::preferred_size(sq::gui::Painter& painter,
                                             const sq::gui::Skin& skin) const {
    const sq::gui::Size pins = pins_tree_->preferred_size(painter, skin);
    const sq::gui::Size button = commands_->preferred_size(painter, skin);
    return {std::max({pane_width, pins.width, button.width}), pins.height + button.height};
}

void CommandsDrawer::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    // Commands at the foot, one touch high and the drawer's width; the pins
    // from the top down, as tall as they are, scrolling past what is left.
    const float foot = std::max(skin.minimum_touch_size,
                                commands_->preferred_size(painter, skin).height);
    commands_->set_bounds(0.0F, std::max(0.0F, height() - foot), width(), foot);
    const float room = std::max(0.0F, height() - foot);
    const float rows = pins_.empty() ? 0.0F
                                     : std::min(room, pins_tree_->preferred_size(painter, skin).height);
    pins_tree_->set_visible(!pins_.empty());
    pins_tree_->set_bounds(0.0F, 0.0F, width(), rows);
    for (sq::gui::Widget* part : {static_cast<sq::gui::Widget*>(pins_tree_),
                                  static_cast<sq::gui::Widget*>(commands_)}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void CommandsDrawer::act(double delta_seconds) {
    // The pins changed (pinned in the pane, moved, unpinned): shown again.
    if (preferences_generation() != generation_) {
        generation_ = preferences_generation();
        if (std::vector<std::string> now = pinned_lines(); now != pins_) {
            pins_ = std::move(now);
            pins_tree_->reload();
            invalidate_layout();
        }
    }
    sq::gui::Widget::act(delta_seconds);
}

void CommandsDrawer::children(sq::gui::Tree& /*tree*/, std::uint64_t parent,
                              sq::gui::TreeChildren& out) {
    if (parent != root) {
        return;
    }
    for (std::size_t i = 0; i < pins_.size(); ++i) {
        out.add(i + 1, row_text(pins_[i]));
    }
}

void CommandsDrawer::activated(sq::gui::Tree& /*tree*/, std::uint64_t id) {
    if (id >= 1 && id <= pins_.size() && use_.run) {
        use_.run(pins_[id - 1]);
    }
}

void CommandsDrawer::held(sq::gui::Tree& tree, std::uint64_t id, float x, float y) {
    if (id >= 1 && id <= pins_.size() && use_.hold) {
        const auto [root_x, root_y] = on_screen(tree, x, y);
        use_.hold(pins_[id - 1], root_x, root_y, id - 1);
    }
}

// ---- the pane: the line, the pins and every command by group --------------------

CommandsPane::CommandsPane(sq::Stage& stage, ExLine& ex, std::vector<std::string> own,
                           CommandUse use, std::function<void()> close)
    : stage_(stage),
      ex_(ex),
      own_(std::move(own)),
      use_(std::move(use)),
      close_(std::move(close)) {
    // squared's search bar, as every search line is (words, or sqedit's
    // match PATTERN); its field is also the command line Enter runs.
    auto top = std::make_unique<sq::gui::SearchBar>();
    top->set_leading(std::make_unique<sq::gui::Button>("Close", [this] {
        if (close_) {
            close_();
        }
    }));
    top->set_hint("a command, words, or match 'PEG' (:match is nvim's)");
    line_ = &top->field();
    top_ = &static_cast<sq::gui::SearchBar&>(add_actor(std::move(top)));
    tree_ = &static_cast<sq::gui::Tree&>(add_actor(std::make_unique<sq::gui::Tree>()));
    fill();
    tree_->set_model(this);
}

void CommandsPane::set_plugins(
    std::vector<std::pair<std::string, std::vector<std::string>>> groups) {
    plugins_ = std::move(groups);
    dirty_ = true;
}

void CommandsPane::opened() {
    line_->set_text("");
    dirty_ = true;
    static_cast<void>(stage_.focus(*line_));
}

sq::gui::Size CommandsPane::preferred_size(sq::gui::Painter& painter,
                                           const sq::gui::Skin& skin) const {
    const sq::gui::Size line = top_->preferred_size(painter, skin);
    return {std::max(line.width, pane_width), line.height};  // it is given the code's place
}

void CommandsPane::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    const float line = top_->preferred_size(painter, skin).height;
    top_->set_bounds(0.0F, 0.0F, width(), line);
    tree_->set_bounds(0.0F, line, width(), std::max(0.0F, height() - line));
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(top_), static_cast<sq::gui::Widget*>(tree_)}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void CommandsPane::input_capture(sq::gui::InputEvent& event) {
    // Enter on the line runs what it says. Android sends Enter as a key and
    // as navigation's activate: one run, the other swallowed.
    if (line_->focused() &&
        ((event.type == sq::gui::InputType::key_down && event.key == sq::app::Key::enter) ||
         (event.type == sq::gui::InputType::navigation &&
          event.navigation == sq::app::Navigation::activate))) {
        if (event.type == sq::gui::InputType::key_down) {
            const std::string typed = line_->text();
            // A pattern searches; it is not a command (its rows are tapped).
            if (typed.find_first_not_of(" :") != std::string::npos &&
                !is_pattern(query_of(typed))) {
                run(typed);
            }
        }
        event.cancel();
        return;
    }
    sq::gui::Widget::input_capture(event);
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
    static_cast<void>(top_->read());  // the bar's query first: its count comes from fill()
    const std::string& now = line_->text();
    if (!asking_ && has_argument(now) && now != asked_ && !is_pattern(query_of(now))) {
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
    if (dirty_ && visible()) {
        fill();
        tree_->reload();
    }
    sq::gui::Widget::act(delta_seconds);
}

bool CommandsPane::is_open(const std::string& key) const {
    return std::ranges::find(opened_, key) != opened_.end();
}

void CommandsPane::run(std::string line) {
    if (use_.run) {
        use_.run(std::move(line));  // the pane closes, then it runs
    }
}

std::uint16_t CommandsPane::icon(std::string_view name) {
    if (name.empty()) {
        return 0;
    }
    if (const auto at = std::ranges::find(icons_, name, [](const auto& p) { return p.first; });
        at != icons_.end()) {
        return at->second;
    }
    sq::gui::DrawablePtr drawn = icon_for(&stage_, name);
    const std::uint16_t number = drawn ? tree_->add_icon(std::move(drawn)) : std::uint16_t{0};
    icons_.emplace_back(std::string(name), number);
    return number;
}

void CommandsPane::add_group(Group group) {
    if (group.lines.empty() && group.parent == no_parent && group.key != "Neovim") {
        return;
    }
    groups_.push_back(std::move(group));
}

void CommandsPane::fill() {
    dirty_ = false;
    generation_ = preferences_generation();
    shown_ = line_->text();
    groups_.clear();
    const std::vector<std::string> pins = pinned_lines();
    const sq::text::Query query = query_of(shown_);
    const bool searching = !query.empty();
    // The search (squared's query) over the command's name and its group's.
    const auto passing = [&](const std::vector<std::string>& names,
                             std::initializer_list<std::string_view> over) {
        std::vector<std::string> out;
        std::vector<std::string_view> texts;
        for (const std::string& name : names) {
            texts.assign({name});
            texts.insert(texts.end(), over.begin(), over.end());
            if (query.matches(texts)) {
                out.push_back(name);
            }
        }
        return out;
    };
    const auto group = [&](const std::string& key, const std::string& title,
                           std::string_view icon_name, std::vector<std::string> lines,
                           std::size_t total, std::size_t parent = no_parent) {
        Group made{.key = key,
                   .title = title,
                   .icon = parent == no_parent ? icon(icon_name) : std::uint16_t{0},
                   .lines = std::move(lines),
                   .total = total,
                   .parent = parent};
        made.open = searching ? !made.lines.empty() : is_open(key);
        add_group(std::move(made));
    };
    if (has_argument(shown_) && !is_pattern(query)) {
        // What the line completes to: a match tapped runs.
        std::vector<std::string> lines;
        lines.reserve(matches_.size());
        for (const std::string& match : matches_) {
            lines.push_back(sq::code::completed_line(shown_, match));
        }
        const std::size_t count = lines.size();
        group("Completions", "Completions", looked_up(section_icons, "Completions"),
              std::move(lines), count);
        if (!groups_.empty()) {
            groups_.back().open = true;
        }
        return;
    }
    // The pins first, open (a row's place among the pins is kept for Unpin).
    if (!pins.empty()) {
        std::vector<std::string> shown_pins = passing(pins, {"Pinned"});
        if (!shown_pins.empty()) {
            const std::size_t count = pins.size();
            group("Pinned", "Pinned", looked_up(section_icons, "Pinned"), std::move(shown_pins),
                  count);
            groups_.back().pins = true;
            groups_.back().open = searching || !is_open("Pinned:shut");
        }
    }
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
                if (std::ranges::find(own_groups, name, [](const auto& p) { return p.first; }) ==
                    own_groups.end()) {
                    names.push_back(name);  // not placed yet
                }
            }
        }
        const std::string t(title);
        const std::size_t total = names.size();
        group(t, t, looked_up(section_icons, title), passing(names, {title}), total);
    }
    // The plugins', each under its title.
    for (const auto& [title, names] : plugins_) {
        group(title, title, "md-puzzle", passing(names, {title}), names.size());
    }
    if (!nvim_.empty()) {
        // Neovim's: a group of groups, its kinds then All.
        std::vector<std::string> all = passing(nvim_, {"Neovim", "All"});
        if (!all.empty()) {
            const std::size_t count = searching ? all.size() : nvim_.size();
            group("Neovim", "Neovim", looked_up(section_icons, "Neovim"), {}, count);
            groups_.back().total = count;
            const std::size_t neovim = groups_.size() - 1;
            for (const NvimGroup& kind : nvim_groups) {
                std::vector<std::string> names;
                for (const std::string_view name : kind.names) {
                    if (!name.empty() && std::ranges::find(nvim_, name) != nvim_.end()) {
                        names.emplace_back(name);
                    }
                }
                const std::string title(kind.title);
                const std::size_t total = names.size();
                std::vector<std::string> shown = passing(names, {"Neovim", kind.title});
                if (!shown.empty()) {
                    group("Neovim/" + title, title, {}, std::move(shown), total, neovim);
                }
            }
            const std::size_t total = nvim_.size();
            group("Neovim/All", "All", {}, std::move(all), total, neovim);
            groups_[neovim].open = searching || is_open("Neovim");
        }
    }
    // How many commands it found (Neovim's All holds its kinds' again).
    if (searching) {
        std::size_t found = 0;
        for (const Group& made : groups_) {
            const bool kind = made.parent != no_parent && made.key != "Neovim/All";
            found += kind ? 0 : made.lines.size();
        }
        top_->set_found(found);
    }
}

void CommandsPane::children(sq::gui::Tree& /*tree*/, std::uint64_t parent,
                            sq::gui::TreeChildren& out) {
    const bool searching = !query_of(shown_).empty();
    const auto group_row = [&](std::size_t g) {
        const Group& made = groups_[g];
        const std::size_t count = searching ? made.lines.size() : made.total;
        out.add(group_id(g), made.title + "   " + std::to_string(count),
                sq::gui::TreeItem{.branch = true, .open = made.open, .icon = made.icon});
    };
    if (parent == root) {
        for (std::size_t g = 0; g < groups_.size(); ++g) {
            if (groups_[g].parent == no_parent) {
                group_row(g);
            }
        }
        return;
    }
    if ((parent & in_group_mask) != 0) {
        return;  // a command: no children
    }
    const std::size_t g = static_cast<std::size_t>(parent >> group_shift) - 1;
    if (g >= groups_.size()) {
        return;
    }
    for (std::size_t sub = 0; sub < groups_.size(); ++sub) {
        if (groups_[sub].parent == g) {
            group_row(sub);
        }
    }
    const std::vector<std::string>& lines = groups_[g].lines;
    const std::size_t shown = std::min(lines.size(), most_matches);
    for (std::size_t i = 0; i < shown; ++i) {
        out.add(command_id(g, i), row_text(lines[i]));
    }
    if (lines.size() > shown) {
        out.add(group_id(g) | more_row,
                std::to_string(lines.size() - shown) + " more: type to narrow them");
    }
}

void CommandsPane::toggled(sq::gui::Tree& /*tree*/, std::uint64_t id, bool open) {
    const std::size_t g = static_cast<std::size_t>(id >> group_shift) - 1;
    if ((id & in_group_mask) != 0 || g >= groups_.size()) {
        return;
    }
    // Kept open (or, the pins, shut) as the rows are made again.
    groups_[g].open = open;
    const std::string key = groups_[g].pins ? "Pinned:shut" : groups_[g].key;
    const bool keep = groups_[g].pins ? !open : open;
    const auto at = std::ranges::find(opened_, key);
    if (keep && at == opened_.end()) {
        opened_.push_back(key);
    } else if (!keep && at != opened_.end()) {
        opened_.erase(at);
    }
}

void CommandsPane::activated(sq::gui::Tree& /*tree*/, std::uint64_t id) {
    const std::size_t g = static_cast<std::size_t>(id >> group_shift) - 1;
    const std::uint64_t at = id & in_group_mask;
    if (at == 0 || at == more_row || g >= groups_.size() || at > groups_[g].lines.size()) {
        return;
    }
    run(groups_[g].lines[at - 1]);
}

void CommandsPane::held(sq::gui::Tree& tree, std::uint64_t id, float x, float y) {
    const std::size_t g = static_cast<std::size_t>(id >> group_shift) - 1;
    const std::uint64_t at = id & in_group_mask;
    if (at == 0 || at == more_row || g >= groups_.size() || at > groups_[g].lines.size() ||
        !use_.hold) {
        return;
    }
    const std::string& line = groups_[g].lines[at - 1];
    std::optional<std::size_t> pin;
    if (groups_[g].pins) {
        const std::vector<std::string> pins = pinned_lines();
        if (const auto found = std::ranges::find(pins, line); found != pins.end()) {
            pin = static_cast<std::size_t>(found - pins.begin());
        }
    }
    const auto [root_x, root_y] = on_screen(tree, x, y);
    use_.hold(line, root_x, root_y, pin);
}

}  // namespace sqide
