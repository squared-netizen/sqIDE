// sqIDE: the navigation and the drawers (ui.cppm says what they are).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;

namespace sqide {

namespace {

constexpr float margin = 16.0F;

bool open_workspace = false;
std::string open_path;    ///< the open workspace's folder
std::string terminal_in;  ///< where the terminal's shell was last sent (a cd)

}  // namespace

bool workspace_open() noexcept {
    return open_workspace;
}

void set_workspace_open(bool open) noexcept {
    open_workspace = open;
}

const std::string& workspace_path() noexcept {
    return open_path;
}

void set_workspace_path(std::string path) {
    open_path = std::move(path);
}

// The stack: Workspaces at 1, Home at 2, a tool (the terminal) at 3. A
// change waits for the frame, and depth() counts what waits.
void go_workspaces(sq::Stage& stage) {
    while (stage.depth() > 1) {
        if (!stage.back()) {
            break;
        }
    }
}

void close_workspace(sq::Stage& stage) {
    open_workspace = false;
    open_path.clear();
    terminal_in.clear();
    // New terminal sessions start in home again.
    static_cast<void>(stage.telegraph().do_(sqterm::addresses::start_in, std::string_view{}));
    go_workspaces(stage);
}

void go_home(sq::Stage& stage) {
    if (!open_workspace) {
        go_workspaces(stage);  // no Home yet: the cards, to open one
        return;
    }
    if (stage.depth() == 1) {
        static_cast<void>(stage.push<HomeScreen>());  // back to it from the cards
        return;
    }
    if (stage.depth() == 2 && stage.showing<HomeScreen>()) {
        return;
    }
    // Whatever is over the cards (the terminal opened from them, New, or
    // a tool over Home) gives way to Home.
    while (stage.depth() > 2) {
        if (!stage.back()) {
            break;
        }
    }
    stage.replace<HomeScreen>();
}

void go_terminal(sq::Stage& stage, InWorkspace in) {
    // With a workspace open, its shell in the workspace: a cd typed for it
    // (the shell runs from the app's start, in home, before any workspace).
    const bool cd =
        in == InWorkspace::root || (in == InWorkspace::first_time && terminal_in != open_path);
    if (cd && open_workspace && !open_path.empty()) {
        terminal_in = open_path;
        const std::string cd = "cd " + shell_quoted(open_path) + "\r";
        static_cast<void>(stage.telegraph().do_(sqterm::addresses::input, std::string_view(cd)));
    }
    if (stage.showing<sqterm::Screen>()) {
        return;
    }
    if (stage.depth() > 2) {
        stage.replace<sqterm::Screen>();  // one tool at a time, over Home
    } else {
        static_cast<void>(stage.push<sqterm::Screen>());
    }
}

std::vector<sqterm::DrawerButton> screens() {
    return {{.label = "Workspaces", .tap = &go_workspaces},
            {.label = "Home", .tap = &go_home},
            {.label = "Settings", .tap = &sqterm::show_settings}};
}

std::vector<std::pair<std::string, std::string>> code_action_paths() {
    return {{"Build", "Build/build"},
            {"Run", "Build/run"},
            {"Test", "Build/test"},
            {"Problems", "Build/problems"},
            {"Next problem", "Build/next problem"},
            {"Go to definition", "Code/definition"},
            {"Save all", "Files/save all"},
            {"File tree", "Files/tree"},
            {"Git status", "Git/status"},
            {"All actions...", ""}};
}

std::vector<sqterm::SessionAction> code_actions() {
    // Ctrl-\ Ctrl-N first: normal mode from wherever nvim is (insert mode, a
    // terminal tab), so the command line is there to type into.
    std::vector<sqterm::SessionAction> out;
    for (auto& [label, path] : code_action_paths()) {
        out.push_back({.label = std::move(label),
                       .input = path.empty() ? std::string("\x1c\x0e:SqActions\r")
                                             : "\x1c\x0e:SqAction " + path + "\r"});
    }
    return out;
}

std::vector<Item> screen_items(sq::Stage& stage) {
    // Home is there always; with no workspace open it shows the cards.
    return {{"Workspaces", [&stage] { go_workspaces(stage); }},
            {"Home", [&stage] { go_home(stage); }},
            {"Terminal", [&stage] { go_terminal(stage, InWorkspace::first_time); }},
            {"Settings", [&stage] { sqterm::show_settings(stage); }}};
}

// ---- the drawers --------------------------------------------------------------------------------

namespace {}  // namespace

void Drawers::ask_workspace(const std::string& name) {
    sq::gui::Popups* popups = left_drawer_ != nullptr ? sq::gui::popups_of(*left_drawer_) : nullptr;
    if (popups == nullptr) {
        return;
    }
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>(name))
        .align(sq::gui::Alignment::start)
        .pad(sq::gui::Insets{.bottom = margin});
    body->row();
    // Each button closes the sheet, which frees it and what it captured:
    // what it needs is copied out first, and only those copies are used.
    sq::gui::Widget** sheet = &close_sheet_;
    const auto choice = [popups, sheet](std::string label, std::function<void()> then) {
        return std::make_unique<sq::gui::Button>(std::move(label),
                                                 [popups, sheet, then = std::move(then)] {
                                                     const std::function<void()> act = then;
                                                     if (*sheet != nullptr) {
                                                         popups->close(**sheet);
                                                     }
                                                     if (act) {
                                                         act();
                                                     }
                                                 });
    };
    sq::Stage* stage = &stage_;
    Drawers* self = this;
    // At the foot of the screen, in a thumb's reach: Cancel, Home, Close.
    auto buttons = std::make_unique<sq::gui::Table>();
    buttons->add(choice("Cancel", {})).fill_x().grow_x().pad(4.0F);
    buttons->add(choice("Home", [stage] { go_home(*stage); })).fill_x().grow_x().pad(4.0F);
    buttons->add(choice("Add kit", [self] { self->ask_kit(); })).fill_x().grow_x().pad(4.0F);
    buttons
        ->add(choice("Close workspace",
                     [stage, self] {
                         close_workspace(*stage);
                         self->refresh();  // on Workspaces, nothing is left: the card goes
                     }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x();
    close_sheet_ = popups->open(
        *left_drawer_, std::make_unique<Sheet>(std::move(body)),
        sq::gui::root_bounds(*left_drawer_), sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { *static_cast<sq::gui::Widget**>(context) = nullptr; },
        &close_sheet_);
}

void Drawers::ask_kit() {
    sq::gui::Popups* popups = left_drawer_ != nullptr ? sq::gui::popups_of(*left_drawer_) : nullptr;
    if (popups == nullptr || !workspace_open()) {
        return;
    }
    auto body = std::make_unique<sq::gui::Table>();
    const auto line = [&](std::unique_ptr<sq::gui::Widget> w) {
        body->add(std::move(w)).fill_x().grow_x().pad(4.0F);
        body->row();
    };
    line(std::make_unique<sq::gui::Label>("Add a kit"));
    // sqpg's list, as New asked for it (ws.template_list's kits).
    std::vector<std::pair<std::string, std::string>> kits;  // id, what
    if (const auto shot = stage_.telegraph().snapshot(addresses::template_list)) {
        const auto parsed = sq::data::parse_json(
            {reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        const sq::data::JsonValue* list = parsed ? parsed.value.find("kits") : nullptr;
        if (list != nullptr && list->array_if() != nullptr) {
            for (const auto& k : *list->array_if()) {
                if (std::string id = text_of(k.find("id")); !id.empty()) {
                    kits.emplace_back(std::move(id), text_of(k.find("title")));
                }
            }
        }
    }
    sq::gui::Widget** sheet = &close_sheet_;
    sq::Stage* stage = &stage_;
    const std::string path = workspace_path();
    if (kits.empty()) {
        // Not asked yet (New asks): asked now, for the next time.
        static_cast<void>(stage_.telegraph().do_(addresses::templates));
        auto said = std::make_unique<sq::gui::Label>(
            "Asking sqpg for its kits: open this again in a moment");
        said->set_muted(true);
        said->set_overflow(sq::gui::TextOverflow::wrap);
        line(std::move(said));
    }
    for (const auto& [id, what] : kits) {
        line(std::make_unique<sq::gui::Button>(
            what.empty() ? id : what + "  (" + id + ")", [popups, sheet, stage, path, id = id] {
                // Copies first: closing the sheet frees this button.
                const std::string request =
                    "{\"path\": " + json_string(path) + ", \"id\": " + json_string(id) + "}";
                sq::Stage* on = stage;
                if (*sheet != nullptr) {
                    popups->close(**sheet);
                }
                static_cast<void>(
                    on->telegraph().do_(addresses::add_kit, std::string_view(request)));
                go_home(*on);  // Home says what square did
            }));
    }
    line(std::make_unique<sq::gui::Button>("Cancel", [popups, sheet] {
        if (*sheet != nullptr) {
            popups->close(**sheet);
        }
    }));
    close_sheet_ = popups->open(
        *left_drawer_, std::make_unique<Sheet>(std::move(body)),
        sq::gui::root_bounds(*left_drawer_), sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { *static_cast<sq::gui::Widget**>(context) = nullptr; },
        &close_sheet_);
}

void Drawers::refresh() {
    const std::string now = workspace_open() ? workspace_path() : std::string{};
    if (left_drawer_ == nullptr || now == shown_path_) {
        return;
    }
    static_cast<void>(left_drawer_->set_content(make_content(Side::left, left_drawer_)));
}

std::unique_ptr<sq::gui::Drawer> Drawers::make(Side side) {
    const bool left = side == Side::left;
    auto drawer = std::make_unique<sq::gui::Drawer>(left ? sq::gui::Drawer::Edge::left
                                                         : sq::gui::Drawer::Edge::right);
    static_cast<void>(drawer->set_content(make_content(side, drawer.get())));
    return drawer;
}

std::unique_ptr<sq::gui::Table> Drawers::make_content(Side side, sq::gui::Drawer* made) {
    const bool left = side == Side::left;
    auto table = std::make_unique<sq::gui::Table>();
    if (left) {
        shown_path_ = workspace_open() ? workspace_path() : std::string{};
    }
    if (left && !shown_path_.empty()) {
        // The open workspace, first: a tap offers what to do with it.
        const std::string& path = shown_path_;
        const std::string name = path.substr(path.find_last_of('/') + 1);
        table
            ->add([&] {
                auto card = std::make_unique<sq::gui::Card>(name, [this, made, name] {
                    made->close();
                    ask_workspace(name);
                });
                card->set_lines({path});
                return card;
            }())
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = 4.0F, .top = margin, .right = 4.0F, .bottom = 0.0F});
        table->row();
    }
    if (left && left_extra_ && made != nullptr) {
        if (std::unique_ptr<sq::gui::Widget> extra = left_extra_(*made)) {
            table->add(std::move(extra)).fill_x().grow_x();
            table->row();
        }
    }
    table->add(std::make_unique<sq::gui::Label>(left ? "sqIDE" : "Here"))
        .align(sq::gui::Alignment::start)
        .pad(margin);
    table->row();
    for (const Item& item : left ? left_ : right_) {
        // The drawer closes, then the item runs: it may leave this screen.
        const std::function<void()> tap = item.tap;
        table
            ->add(std::make_unique<sq::gui::Button>(item.label,
                                                    [made, tap] {
                                                        made->close();
                                                        if (tap) {
                                                            tap();
                                                        }
                                                    }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        table->row();
    }
    table->add(std::make_unique<sq::gui::Space>()).grow_y();  // the rest above the foot
    table->row();
    if (left) {
        // Along the foot, in a thumb's reach: Keyboard and Exit.
        auto foot = std::make_unique<sq::gui::Table>();
        auto keyboard = std::make_unique<sq::gui::Button>("Keyboard", [this, made] {
            made->close();
            stage_.toggle_keyboard();
        });
        keyboard_ = keyboard.get();
        foot->add(std::move(keyboard)).fill_x().grow_x().pad(4.0F);
        foot->add(std::make_unique<sq::gui::Button>(
                      "Exit",
                      [made] {
                          made->close();
                          sqterm::quit_app();  // the model saves and stops; the app closes
                      }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        table->add(std::move(foot)).fill_x().grow_x();
    }
    return table;
}

void Drawers::set(std::vector<Item> left, std::vector<Item> right) {
    left_ = std::move(left);
    right_ = std::move(right);
}

void Drawers::set(std::vector<Item> left, std::unique_ptr<sq::gui::Widget> right) {
    left_ = std::move(left);
    right_.clear();
    right_content_ = std::move(right);
}

void Drawers::changed(void* context, sq::gui::Drawer& /*drawer*/, bool open) noexcept {
    auto& self = *static_cast<Drawers*>(context);
    if (open) {
        self.refresh();  // a workspace opened or closed since it was made
    }
    if (open && self.keyboard_ != nullptr) {
        // Opened: Keyboard says what a tap on it will do.
        self.keyboard_->set_text(self.stage_.keyboard_shown() ? "Hide keyboard" : "Keyboard");
    } else if (!open && self.owner_ != nullptr) {
        // Closed (a button in it tapped, before what it does): the focus back
        // on the screen, which the button took; the keyboard is shown for the
        // focused widget, and what is typed goes to it.
        static_cast<void>(self.stage_.focus(*self.owner_));
    }
}

void Drawers::attach(sq::gui::Widget& owner) {
    owner_ = &owner;
    // Its last children, so over everything else it draws and first to be touched.
    if (!left_.empty()) {
        left_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(make(Side::left)));
    }
    if (right_content_) {
        auto drawer = std::make_unique<sq::gui::Drawer>(sq::gui::Drawer::Edge::right);
        static_cast<void>(drawer->set_content(std::move(right_content_)));
        right_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(std::move(drawer)));
    } else if (!right_.empty()) {
        right_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(make(Side::right)));
    }
    for (sq::gui::Drawer* drawer : {left_drawer_, right_drawer_}) {
        if (drawer != nullptr) {
            drawer->set_on_change(&Drawers::changed, this);
        }
    }
}

namespace {

constexpr std::array<std::string_view, 2> looks{"Motif", "Dark"};
constexpr std::array look_entries{
    sq::SettingEntry::choice(look_key, "Look", looks, "Motif"),
};
/// The look given to the Stage, and the preferences' generation it was read at.
std::string look_given;
std::uint64_t look_generation = ~std::uint64_t{0};

}  // namespace

sq::SettingSection look_settings() noexcept {
    return {.title = "Look", .entries = look_entries};
}

void apply_look(sq::Stage& stage) {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    const std::uint64_t generation = kept != nullptr ? kept->generation() : 0;
    if (generation == look_generation) {
        return;
    }
    look_generation = generation;
    const std::string look = kept != nullptr ? kept->get_text(look_key, "Motif") : "Motif";
    if (look == look_given) {
        return;
    }
    look_given = look;
    stage.set_look(look == "Dark" ? sq::gui::dark_tokens() : sq::gui::motif_tokens());
}

void Drawers::place(float width, float height, sq::gui::Painter& painter,
                    const sq::gui::Skin& skin) {
    apply_look(stage_);
    for (sq::gui::Drawer* drawer : {left_drawer_, right_drawer_}) {
        if (drawer != nullptr) {
            drawer->set_bounds(0.0F, 0.0F, width, height);
            drawer->invalidate_layout();
            drawer->validate_layout(painter, skin);
        }
    }
}

float Drawers::covering() const noexcept {
    if (left_drawer_ != nullptr && left_drawer_->progress() > 0.0F && !left_drawer_->pinned()) {
        const sq::gui::Rectangle panel = left_drawer_->panel_bounds();
        return std::max(0.0F, panel.x + panel.width);
    }
    if (right_drawer_ != nullptr && right_drawer_->progress() > 0.0F && !right_drawer_->pinned()) {
        return -std::max(0.0F, right_drawer_->width() - right_drawer_->panel_bounds().x);
    }
    return 0.0F;
}

bool Drawers::open() const noexcept {
    return (left_drawer_ != nullptr && left_drawer_->is_open()) ||
           (right_drawer_ != nullptr && right_drawer_->is_open());
}

}  // namespace sqide
