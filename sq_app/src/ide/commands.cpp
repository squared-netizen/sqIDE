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
/// The most the list is tall before it scrolls, in logical units.
constexpr float most_height = 460.0F;
/// The most matches listed: a short line can complete to hundreds.
constexpr std::size_t most_matches = 100;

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

enum PinChoice : std::uint32_t { unpin, move_up, move_down };

}  // namespace

CommandTree::CommandTree(ExLine& ex, sq::gui::TextField& line, std::vector<std::string> own)
    : ex_(ex), line_(line), own_(std::move(own)) {
    tree_ = &static_cast<sq::gui::Tree&>(add_actor(std::make_unique<sq::gui::Tree>()));
    fill();
    tree_->set_model(this);
}

CommandTree::~CommandTree() {
    if (pin_menu_ != nullptr) {
        pin_menu_->close();
    }
    tree_->set_model(nullptr);
}

sq::gui::Size CommandTree::preferred_size(sq::gui::Painter& painter,
                                          const sq::gui::Skin& skin) const {
    // The pane: as tall as a sheet gives (it grows), its rows scrolled in it.
    const sq::gui::Size rows = tree_->preferred_size(painter, skin);
    return {rows.width, std::max(rows.height, most_height)};
}

void CommandTree::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    tree_->set_bounds(0.0F, 0.0F, width(), height());
    tree_->invalidate_layout();
    tree_->validate_layout(painter, skin);
}

void CommandTree::act(double delta_seconds) {
    // nvim's commands, asked once; then one question at a time about a
    // line with an argument (a fast typist queues none).
    if (!asked_all_ && !asking_) {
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
            } else {
                matches_ = std::move(*got);
                if (matches_.size() > most_matches) {
                    matches_.resize(most_matches);
                }
            }
            dirty_ = true;
        }
    }
    const std::string& now = line_.text();
    if (!asking_ && has_argument(now) && now != asked_) {
        asked_ = now;
        matches_.clear();
        ex_.ask(asked_);
        asking_ = true;
    }
    if (now != shown_ || preferences_generation() != generation_) {
        dirty_ = true;
    }
    if (dirty_) {
        fill();
        tree_->reload();
    }
    sq::gui::Widget::act(delta_seconds);
}

std::uint64_t CommandTree::group(std::string title, std::uint64_t parent,
                                 const std::vector<std::string>& names, bool open) {
    // Each word of the search in the command's name or a group over it.
    const std::vector<std::string_view> words = words_of(shown_);
    // Copies: nodes_ grows below, and the title moves into it.
    std::vector<std::string> over{title};
    for (std::uint64_t up = parent; up != root; up = nodes_[up - 1].parent) {
        over.push_back(nodes_[up - 1].text);
    }
    const auto passes = [&](std::string_view name) {
        return std::ranges::all_of(words, [&](std::string_view word) {
            return has(name, word) ||
                   std::ranges::any_of(over, [&](const std::string& g) { return has(g, word); });
        });
    };
    const std::size_t at = nodes_.size();
    nodes_.push_back({.text = std::move(title), .parent = parent, .branch = true,
                      .open = open || !words.empty()});
    const std::uint64_t id = at + 1;
    bool any = false;
    for (const std::string& name : names) {
        if (passes(name)) {
            nodes_.push_back({.text = name, .parent = id, .line = name});
            any = true;
        }
    }
    if (!any) {
        nodes_.resize(at);
        return root;
    }
    return id;
}

void CommandTree::fill() {
    dirty_ = false;
    generation_ = preferences_generation();
    shown_ = line_.text();
    nodes_.clear();
    if (has_argument(shown_)) {
        // What the line completes to: a match tapped is put into the line.
        for (const std::string& match : matches_) {
            nodes_.push_back({.text = match, .line = sq::code::completed_line(shown_, match)});
        }
        return;
    }
    const bool searching = !words_of(shown_).empty();
    // The pins first, open: each its line.
    const std::vector<std::string> pins = pinned_lines();
    if (!pins.empty()) {
        const std::size_t first = nodes_.size();
        if (group("Pinned", root, pins, true) != root) {
            for (std::size_t i = first + 1; i < nodes_.size(); ++i) {
                const auto at = std::ranges::find(pins, nodes_[i].line);
                nodes_[i].text = ":" + nodes_[i].line;
                nodes_[i].pin = static_cast<std::size_t>(at - pins.begin()) + 1;
            }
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
                if (std::ranges::find(own_groups, name, [](const auto& p) {
                        return p.first;
                    }) == own_groups.end()) {
                    names.push_back(name);  // not placed yet
                }
            }
        }
        static_cast<void>(group(std::string(title), root, names, false));
    }
    if (!nvim_.empty()) {
        const std::size_t at = nodes_.size();
        nodes_.push_back({.text = "Neovim", .branch = true, .open = searching});
        const std::uint64_t id = at + 1;
        for (const NvimGroup& kind : nvim_groups) {
            std::vector<std::string> names;
            for (const std::string_view name : kind.names) {
                if (!name.empty() && std::ranges::find(nvim_, name) != nvim_.end()) {
                    names.emplace_back(name);
                }
            }
            static_cast<void>(group(std::string(kind.title), id, names, false));
        }
        static_cast<void>(group("All", id, nvim_, false));
        if (nodes_.size() == at + 1) {
            nodes_.resize(at);  // nothing of Neovim's passes
        }
    }
}

void CommandTree::children(sq::gui::Tree& /*tree*/, std::uint64_t parent,
                           sq::gui::TreeChildren& out) {
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const Node& node = nodes_[i];
        if (node.parent == parent) {
            out.add(i + 1, node.text, {.branch = node.branch, .open = node.open});
        }
    }
}

void CommandTree::activated(sq::gui::Tree& /*tree*/, std::uint64_t id) {
    if (id == root || id > nodes_.size() || nodes_[id - 1].branch) {
        return;
    }
    // Into the line: Run runs it, Pin keeps it; an argument can be typed.
    const std::string line = nodes_[id - 1].line;
    line_.set_text(line);
    shown_ = line;  // the tree stays as it is: a choice, not a search
}

void CommandTree::held(sq::gui::Tree& /*tree*/, std::uint64_t id, float x, float y) {
    if (id == root || id > nodes_.size() || nodes_[id - 1].pin == 0) {
        return;
    }
    held_pin_ = nodes_[id - 1].pin;
    const std::size_t count = pinned_lines().size();
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(nodes_[id - 1].text);
    menu->add(unpin, "Unpin", {}, {}, 'u');
    menu->add(move_up, "Move up", {}, {.disabled = held_pin_ <= 1}, 'k');
    menu->add(move_down, "Move down", {}, {.disabled = held_pin_ >= count}, 'j');
    menu->set_on_choose(&CommandTree::pin_chosen, this);
    if (pin_menu_ != nullptr) {
        pin_menu_->close();
    }
    pin_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *tree_, x, y,
        [](void* context) noexcept { static_cast<CommandTree*>(context)->pin_menu_ = nullptr; },
        this);
}

void CommandTree::pin_chosen(void* context, std::uint32_t choice) {
    auto& self = *static_cast<CommandTree*>(context);
    std::vector<std::string> pins = pinned_lines();
    const std::size_t at = self.held_pin_ - 1;
    if (self.held_pin_ == 0 || at >= pins.size()) {
        return;
    }
    if (choice == unpin) {
        pins.erase(pins.begin() + static_cast<std::ptrdiff_t>(at));
    } else if (choice == move_up && at > 0) {
        std::swap(pins[at], pins[at - 1]);
    } else if (choice == move_down && at + 1 < pins.size()) {
        std::swap(pins[at], pins[at + 1]);
    } else {
        return;
    }
    pin_lines(pins);  // the tree is made again (the preferences moved)
}

PinnedPanel::PinnedPanel(ExLine& ex, std::function<void()> before, std::function<void()> sheet)
    : ex_(ex), before_(std::move(before)), sheet_(std::move(sheet)) {
    scroller_ = &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
    fill();
}

sq::gui::Size PinnedPanel::preferred_size(sq::gui::Painter& painter,
                                          const sq::gui::Skin& skin) const {
    return rows_ != nullptr ? rows_->preferred_size(painter, skin) : sq::gui::Size{};
}

void PinnedPanel::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    scroller_->set_bounds(0.0F, 0.0F, width(), height());
    scroller_->invalidate_layout();
    scroller_->validate_layout(painter, skin);
}

void PinnedPanel::act(double delta_seconds) {
    if (preferences_generation() != generation_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void PinnedPanel::fill() {
    generation_ = preferences_generation();
    std::vector<std::string> pins = pinned_lines();
    if (rows_ != nullptr && pins == shown_) {
        return;
    }
    shown_ = std::move(pins);
    auto rows = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets side{.left = 16.0F, .top = 4.0F, .right = 16.0F, .bottom = 4.0F};
    const auto button = [&](std::string label, std::function<void()> then) {
        rows->add(std::make_unique<sq::gui::Button>(
                      std::move(label),
                      [before = before_, then = std::move(then)] {
                          const std::function<void()> act = then;
                          if (before) {
                              before();  // the drawer closes, then it runs
                          }
                          if (act) {
                              act();
                          }
                      }))
            .fill_x()
            .grow_x()
            .pad(side);
        rows->row();
    };
    button("Commands…", sheet_);
    for (const std::string& pin : shown_) {
        button(":" + pin, [&ex = ex_, pin] { ex.run(pin); });
    }
    rows_ = rows.get();
    static_cast<void>(scroller_->set_content(std::move(rows)));
    invalidate_layout();
}

}  // namespace sqide
