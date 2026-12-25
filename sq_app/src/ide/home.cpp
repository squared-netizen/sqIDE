// sqIDE: the open workspace's Home (home.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.dialogs;

namespace sqide {

namespace {

constexpr float margin = 16.0F;

/// A verb's button: what it says.
std::string label_of(std::string_view verb) {
    if (verb == "build") {
        return "Build";
    }
    if (verb == "run") {
        return "Run";
    }
    if (verb == "test") {
        return "Test";
    }
    if (verb == "install") {
        return "Install";
    }
    return std::string(verb);
}

std::unique_ptr<sq::gui::Label> muted(std::string text) {
    auto label = std::make_unique<sq::gui::Label>(std::move(text));
    label->set_muted(true);
    return label;
}

}  // namespace

// ---- the output ---------------------------------------------------------------------------------

void OutputLines::set(std::string_view text) {
    text_.clear();
    line_start_.clear();
    line_problem_.clear();
    problems_.clear();
    counted_ = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view l = text.substr(start, end - start);
        if (l.ends_with('\r')) {
            l.remove_suffix(1);
        }
        int problem = -1;
        // Only one with a place to open; a tool's own (lld's) is text.
        if (auto found = sq::code::build_problem(l);
            found && !found->path.empty() && found->line > 0) {
            problem = static_cast<int>(problems_.size());
            counted_ += found->severity <= 2 ? 1 : 0;
            problems_.push_back(std::move(*found));
        }
        if (!line_start_.empty()) {
            text_ += '\n';
        }
        line_start_.push_back(text_.size());
        text_ += l;
        line_problem_.push_back(problem);
        start = end + 1;
    }
    while (line_start_.size() > 1 && line_start_.back() == text_.size()) {
        line_start_.pop_back();
        line_problem_.pop_back();
        text_.pop_back();  // the '\n' before the blank line
    }
}

std::size_t OutputLines::line_at(std::size_t offset) const noexcept {
    const auto after = std::ranges::upper_bound(line_start_, offset);
    return after == line_start_.begin() ? 0
                                        : static_cast<std::size_t>(after - line_start_.begin()) - 1;
}

const Problem* OutputLines::problem(std::size_t index) const noexcept {
    if (index >= line_problem_.size() || line_problem_[index] < 0) {
        return nullptr;
    }
    return &problems_[static_cast<std::size_t>(line_problem_[index])];
}

// ---- Home ---------------------------------------------------------------------------------------

HomeView::HomeView(sq::Stage& stage) noexcept : stage_(stage), drawers_(stage) {
    // What it is; what it can do; what the last run said, then its output.
    auto body = std::make_unique<sq::gui::Table>();
    auto title = std::make_unique<sq::gui::Label>("Home");
    title_label_ = title.get();
    body->add(std::move(title))
        .fill_x()
        .grow_x()
        .pad(sq::gui::Insets{.left = margin, .top = margin, .right = margin});
    body->row();
    const sq::gui::Insets sides{.left = margin, .right = margin};
    auto subtitle = muted({});
    subtitle_label_ = subtitle.get();
    body->add(std::move(subtitle)).fill_x().grow_x().pad(sides);
    body->row();
    auto actions = std::make_unique<sq::gui::Flow>();
    actions->set_spacing(8.0F);
    actions_ = actions.get();
    body->add(std::move(actions)).fill_x().grow_x().pad(margin);
    body->row();
    auto message = std::make_unique<sq::gui::Label>();
    message_label_ = message.get();
    body->add(std::move(message)).fill_x().grow_x().pad(sides);
    body->row();
    auto state = std::make_unique<sq::gui::Label>();
    state_label_ = state.get();
    body->add(std::move(state)).fill_x().grow_x().pad(sides);
    body->row();
    auto command = muted({});
    command_label_ = command.get();
    body->add(std::move(command)).fill_x().grow_x().pad(sides);
    body->row();
    auto text = std::make_unique<sq::gui::SelectableText>();
    text->set_clipboard(stage.clipboard());
    text->set_on_tap(&HomeView::output_tapped, this);
    text->set_on_copy(
        [](void* context, sq::gui::SelectableText& /*text*/, std::string_view /*copied*/) noexcept {
            auto* self = static_cast<HomeView*>(context);
            self->copied_ = true;
            self->show_state();
        },
        this);
    output_text_ = text.get();
    auto pane = std::make_unique<sq::gui::ScrollPane>();
    pane->set_content(std::move(text));
    output_pane_ = pane.get();
    body->add(std::move(pane))
        .fill()
        .grow()
        .pad(sq::gui::Insets{.left = margin, .top = 8.0F, .right = margin});
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
    // Stop: under the output while one runs, its room taken only then.
    auto stop = std::make_unique<sq::gui::Button>(
        "Stop", [this] { static_cast<void>(stage_.telegraph().do_(addresses::stop)); });
    stop->set_visible(false);
    stop_ = &static_cast<sq::gui::Button&>(add_actor(std::move(stop)));
    show_actions();
    show_state();

    drawers_.set(screen_items(stage_),
                 {{"Terminal here",
                   [this] {
                       go_terminal(stage_, InWorkspace::root);  // the shell to its root, every time
                   }},
                  {"Refresh", [this] {
                       if (!path_.empty()) {
                           static_cast<void>(
                               stage_.telegraph().do_(addresses::open, std::string_view(path_)));
                       }
                   }}});
    drawers_.attach(*this);  // over this screen, behind their tags
}

void HomeView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    float below = 0.0F;  // Stop's row, while one runs
    if (stop_->visible()) {
        const sq::gui::Size size = stop_->preferred_size(painter, skin);
        const float w = std::min(width() - 2.0F * margin, std::max(size.width, width() / 3.0F));
        below = size.height + margin;
        stop_->set_bounds((width() - w) * 0.5F, height() - size.height - margin * 0.5F, w,
                          size.height);
        stop_->invalidate_layout();
        stop_->validate_layout(painter, skin);
    }
    // Back at the end (a finger scrolled there): following again; scrolled
    // back from it: not.
    if (output_pane_->scroll_y() + 1.0F >= output_end_) {
        output_follows_ = true;
    } else if (output_pane_->scroll_y() < output_end_) {
        output_follows_ = false;
    }
    body_->set_bounds(0.0F, 0.0F, width(), height() - below);
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
    output_end_ = std::max(0.0F, output_text_->height() - output_pane_->height());
    if (output_follows_) {
        output_pane_->set_scroll_y(output_end_);
    }
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

sq::gui::Size HomeView::preferred_size(sq::gui::Painter& /*painter*/,
                                       const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

namespace {

/// A verb asked for from another screen (run_on_home), until Home runs it.
std::string pending_verb;
std::vector<std::string> pending_argv;
std::string pending_title;

}  // namespace

void run_on_home(sq::Stage& stage, std::string verb) {
    pending_verb = std::move(verb);
    go_home(stage);
}

void run_argv_on_home(sq::Stage& stage, std::vector<std::string> argv, std::string title) {
    pending_argv = std::move(argv);
    pending_title = std::move(title);
    go_home(stage);
}

void HomeView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (!pending_verb.empty() && have_home_) {
        const std::string label = label_of(pending_verb);
        for (std::size_t i = 0; i < buttons_.size(); ++i) {
            if (buttons_[i].does == Action::Does::run && buttons_[i].label == label) {
                pending_verb.clear();
                run(i);
                break;
            }
        }
    }
    if (!pending_argv.empty() && have_home_) {
        start(std::exchange(pending_argv, {}), std::exchange(pending_title, {}));
    }
    auto& t = stage_.telegraph();
    if (const auto shot = t.snapshot(addresses::home);
        shot && (!have_home_ || shot->sequence != home_sequence_)) {
        home_sequence_ = shot->sequence;
        have_home_ = true;
        read_home({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
    }
    if (const auto shot = t.snapshot(addresses::output);
        shot && (!have_output_ || shot->sequence != output_sequence_)) {
        output_sequence_ = shot->sequence;
        have_output_ = true;
        read_output({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
    }
}

void HomeView::read_home(std::string_view json) {
    read_home_json(json);
    show_actions();
    show_state();
}

void HomeView::read_home_json(std::string_view json) {
    buttons_.clear();
    ran_.clear();
    message_.clear();
    key_path_.clear();
    holder_.clear();
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        message_ = "square's answer is not JSON";
        return;
    }
    const sq::data::JsonValue& home = *parsed;
    if (const std::string opening = text_of(home.find("opening")); !opening.empty()) {
        message_ = "opening " + opening + " ...";
        return;
    }
    if (const std::string cloning = text_of(home.find("cloning")); !cloning.empty()) {
        message_ = "cloning " + cloning + " ...";
        return;
    }
    if (const sq::data::JsonValue* ran = home.find("ran");
        ran != nullptr && ran->array_if() != nullptr) {
        for (const auto& command : *ran->array_if()) {
            ran_.push_back("ran: " + text_of(&command));
        }
    }
    if (const std::string error = text_of(home.find("error")); !error.empty()) {
        message_ = error;
        return;
    }
    path_ = text_of(home.find("path"));
    message_ = text_of(home.find("note"));  // what a change said (Add kit)
    // Add kit found files it changes edited here: what to do with them, first.
    asked_kit_.clear();
    if (const sq::data::JsonValue* ask = home.find("ask"); ask != nullptr) {
        asked_kit_ = text_of(ask->find("kit"));
    }
    if (!asked_kit_.empty()) {
        buttons_.push_back({.label = "Keep mine", .argv = {}, .does = Action::Does::kit_mine});
        buttons_.push_back(
            {.label = "Take the kit's", .argv = {}, .does = Action::Does::kit_theirs});
        buttons_.push_back(
            {.label = "The kit's beside (.new)", .argv = {}, .does = Action::Does::kit_beside});
        buttons_.push_back({.label = "Don't add", .argv = {}, .does = Action::Does::kit_cancel});
    }
    set_workspace_path(path_);  // the terminal goes there (go_terminal)
    // A terminal opened now starts here, in the workspace (term.start_in).
    static_cast<void>(stage_.telegraph().do_(sqterm::addresses::start_in, std::string_view(path_)));
    if (const sq::data::JsonValue* info = home.find("info")) {
        title_ = text_of(info->find("title"));
        const std::string id = text_of(info->find("id"));
        if (title_.empty()) {
            title_ = id;
        }
        subtitle_ = id + "  " + text_of(info->find("version"));
        if (const sq::data::JsonValue* made = info->find("made_from")) {
            if (const std::string from = text_of(made->find("template")); !from.empty()) {
                subtitle_ += "  |  " + from;
            }
        }        // Held by another (square's "inside", docs/plans/nested-workspaces.md):
        // which one, and a button back to it.
        holder_ = text_of(info->find("inside"));
        if (!holder_.empty()) {
            subtitle_ += "  |  in " + std::filesystem::path(holder_).filename().string();
        }
    }
    if (!path_.empty()) {
        buttons_.push_back({.label = "Code", .argv = {}, .does = Action::Does::code});
    }
    if (!holder_.empty()) {
        buttons_.push_back({.label = "Open " + std::filesystem::path(holder_).filename().string(),
                            .argv = {holder_},
                            .does = Action::Does::holder});
    }
    if (has_layouts(path_)) {
        buttons_.push_back({.label = "GUI editor", .argv = {}, .does = Action::Does::editor});
    }
    if (const sq::data::JsonValue* verbs = home.find("verbs");
        verbs != nullptr && verbs->array_if() != nullptr) {
        for (const auto& v : *verbs->array_if()) {
            const std::string verb = text_of(&v);
            // `sqmake` alone builds the defaults: build's own argv.
            buttons_.push_back({.label = label_of(verb),
                                .argv = verb == "build"
                                            ? std::vector<std::string>{"sqmake"}
                                            : std::vector<std::string>{"sqmake", verb}});
        }
    }
    if (const sq::data::JsonValue* actions = home.find("actions");
        actions != nullptr && actions->array_if() != nullptr) {
        for (const auto& a : *actions->array_if()) {
            const std::string name = text_of(&a);
            buttons_.push_back(
                {.label = name,
                 .argv = {"sqmake", name},
                 .does = name == "console" ? Action::Does::console : Action::Does::run});
        }
    }
    if (const sq::data::JsonValue* key = home.find("key"); key != nullptr) {
        key_path_ = text_of(key->find("path"));
    }
    key_buttons();
    if (buttons_.empty()) {
        message_ = "Its build says nothing it can do (sqmake plan): see Terminal here";
    }
}

void HomeView::show_actions() {
    while (actions_->child_count() > 0) {
        static_cast<void>(actions_->remove_actor(*actions_->child_at(actions_->child_count() - 1)));
    }
    for (std::size_t i = 0; i < buttons_.size(); ++i) {
        auto b = std::make_unique<sq::gui::Button>(buttons_[i].label, [this, i] { run(i); });
        buttons_[i].button = b.get();
        static_cast<void>(actions_->add(std::move(b)));
    }
    actions_->invalidate_layout();
    show_state();
}

void HomeView::show_state() {
    title_label_->set_text(title_.empty() ? std::string_view("Home") : std::string_view(title_));
    subtitle_label_->set_text(subtitle_);
    message_label_->set_text(message_);
    const bool running = run_state_ == "running";
    stop_->set_visible(running);
    for (const Action& a : buttons_) {
        if (a.button != nullptr) {
            a.button->set_enabled(!(running && a.runs()));
        }
    }
    if (run_state_.empty()) {
        // Before a run: how Home was opened.
        std::string ran;
        for (const std::string& r : ran_) {
            ran += (ran.empty() ? "" : "  ·  ") + r;
        }
        state_label_->set_text({});
        command_label_->set_text(ran);
    } else {
        const bool plain = running || run_state_ == "done" || run_state_ == "stopped";
        std::string said = plain ? run_state_ : "failed (" + std::to_string(run_status_) + ")";
        if (const std::size_t n = output_.problem_count(); n > 0 && !running) {
            said += "  ·  " + std::to_string(n) + (n == 1 ? " problem" : " problems") +
                    ": tap one to open it, hold to copy";
        }
        state_label_->set_text(run_title_ + "  |  " + said + (copied_ ? "  ·  Copied" : ""));
        command_label_->set_text("ran: " + run_command_);
    }
    invalidate_layout();
}

void HomeView::key_buttons() {
    std::erase_if(buttons_, [](const Action& b) {
        return b.does == Action::Does::import_key || b.does == Action::Does::new_key;
    });
    std::error_code error;
    if (key_path_.empty() || std::filesystem::exists(key_path_, error)) {
        if (message_.starts_with("No signing key")) {
            message_ = key_said_;
        }
        return;
    }
    message_ = "No signing key (" + key_path_ +
               "): Import key (yours, from shared storage) or New key (a new one)";
    buttons_.push_back({.label = "Import key", .argv = {}, .does = Action::Does::import_key});
    buttons_.push_back({.label = "New key",
                        .argv = {"apkpack", "keygen", key_path_},
                        .does = Action::Does::new_key});
}

void HomeView::import_key() {
    sq::FileDialogOptions options;
    options.title = "Import signing key (apkpack.pem)";
    options.folder = sq::FileDialog::shared_folder(stage_);
    options.chosen = &HomeView::key_chosen;
    options.context = this;
    static_cast<void>(sq::FileDialog::show(stage_, std::move(options)));
}

void HomeView::key_chosen(void* context, std::string_view path) noexcept {
    auto* self = static_cast<HomeView*>(context);
    if (path.empty()) {
        return;  // cancelled
    }
    try {
        std::error_code error;
        const std::filesystem::path to(self->key_path_);
        if (std::filesystem::exists(to, error)) {
            self->key_said_ = "A key is there already: it is never replaced";
        } else {
            std::ifstream in{std::string(path), std::ios::binary};
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            // apkpack's key: the private key and its certificate, as keygen writes them.
            if (!in.good() && !in.eof()) {
                self->key_said_ = "Could not read " + std::string(path);
            } else if (text.find("PRIVATE KEY-----") == std::string::npos ||
                       text.find("BEGIN CERTIFICATE-----") == std::string::npos) {
                self->key_said_ =
                    std::string(path) + " is not apkpack's key (a PRIVATE KEY and its CERTIFICATE)";
            } else {
                std::filesystem::create_directories(to.parent_path(), error);
                std::filesystem::permissions(to.parent_path(), std::filesystem::perms::owner_all,
                                             error);
                {
                    std::ofstream out(to, std::ios::binary | std::ios::trunc);
                    out << text;
                }
                std::filesystem::permissions(
                    to, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                    error);
                self->key_said_ = std::filesystem::exists(to, error)
                                      ? "Signing key imported: " + self->key_path_
                                      : "Could not write " + self->key_path_;
            }
        }
    } catch (...) {
        self->key_said_ = "Could not import the key";
    }
    self->message_ = self->key_said_;
    self->key_buttons();
    if (self->message_.starts_with("No signing key")) {
        self->message_ = self->key_said_;  // why it is still missing
    }
    self->show_actions();
    self->show_state();
}

void HomeView::read_output(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    const sq::data::JsonValue& o = *parsed;
    run_title_ = text_of(o.find("title"));
    run_command_ = text_of(o.find("command"));
    run_state_ = text_of(o.find("state"));
    if (const sq::data::JsonValue* s = o.find("status"); s != nullptr) {
        if (const std::int64_t* n = s->signed_integer_if()) {
            run_status_ = static_cast<int>(*n);
        } else if (const std::uint64_t* u = s->unsigned_integer_if()) {
            run_status_ = static_cast<int>(*u);
        }
    }
    // A run Home started, ended: what it installed, and the Console after a
    // console build.
    if (run_state_ == "running" && !started_.empty()) {
        started_running_ = true;
    } else if (started_running_ && !started_.empty()) {
        started_running_ = false;
        const std::vector<std::string> was = std::exchange(started_, {});
        const bool ok = run_state_ == "done";
        const bool installs = std::ranges::contains(was, std::string("install")) ||
                              std::ranges::contains(was, std::string("run"));
        if (ok && installs) {
            set_installed(std::ranges::contains(was, std::string("--debug")) ? "debug" : "release");
        }
        if (std::exchange(console_after_, false) && ok) {
            start({"sqmake", "console"}, "console");
        }
    }
    output_.set(text_of(o.find("output")));
    if (output_.text() != output_text_->text()) {
        output_text_->set_text(output_.text());  // following its end, if it was (layout)
        copied_ = false;
    }
    if (run_state_ != "running" && !key_path_.empty()) {
        key_buttons();
        show_actions();
    }
    show_state();
}

void HomeView::output_tapped(void* context, sq::gui::SelectableText& /*text*/,
                             std::size_t offset) noexcept {
    auto* self = static_cast<HomeView*>(context);
    if (const Problem* p = self->output_.problem(self->output_.line_at(offset))) {
        const Problem at = *p;  // open_code may not keep it
        try {
            self->open_code(at.path, at.line);
        } catch (...) {
        }
    }
}

void HomeView::open_code(std::string_view file, std::int64_t line) {
    if (path_.empty()) {
        return;
    }
    // A file at a line, nvim running: there, through its socket.
    std::error_code error;
    const bool running = std::filesystem::exists(nvim_socket(path_), error);
    if (!file.empty() && running) {
        const std::string go = "{\"workspace\": " + json_string(path_) +
                               ", \"file\": " + json_string(file) +
                               ", \"line\": " + std::to_string(line) + "}";
        static_cast<void>(stage_.telegraph().do_(addresses::go_to, std::string_view(go)));
    }
    // Code: the workspace's nvim, embedded (code_editor.cppm), started at
    // the file when it is not running.
    open_code_editor(stage_, path_, std::string(file), line);
}

void HomeView::run(std::size_t action) {
    if (action >= buttons_.size()) {
        return;
    }
    const Action b = buttons_[action];  // a copy: showing again replaces them
    if (b.does == Action::Does::code) {
        open_code();
        return;
    }
    if (b.does == Action::Does::holder) {
        // Opened as any card is: Home shows it once the model has it.
        if (!b.argv.empty()) {
            static_cast<void>(
                stage_.telegraph().do_(addresses::open, std::string_view(b.argv.front())));
        }
        return;
    }
    if (b.does == Action::Does::editor) {
        set_editor_workspace(path_);
        go_editor(stage_);
        return;
    }
    if (b.does == Action::Does::import_key) {
        import_key();
        return;
    }
    if (b.does == Action::Does::new_key) {
        // apkpack writes the key; its folder is made here, private.
        std::error_code error;
        const std::filesystem::path folder = std::filesystem::path(key_path_).parent_path();
        std::filesystem::create_directories(folder, error);
        std::filesystem::permissions(folder, std::filesystem::perms::owner_all, error);
    }
    if (b.does == Action::Does::console_cancel) {
        ask_console(false);
        return;
    }
    if (b.does == Action::Does::kit_mine || b.does == Action::Does::kit_theirs ||
        b.does == Action::Does::kit_beside || b.does == Action::Does::kit_cancel) {
        answer_kit(b.does);
        return;
    }
    if (path_.empty() || run_state_ == "running") {
        return;
    }
    if (b.does == Action::Does::console && installed() != "debug") {
        ask_console(true);  // a release build, or not known: its Console would never answer
        return;
    }
    if (b.does == Action::Does::console_rebuild) {
        ask_console(false);
        console_after_ = true;
        start({"sqmake", "--debug", "run"}, "Console build");
        return;
    }
    start(b.argv, b.label);
}

void HomeView::start(const std::vector<std::string>& argv, const std::string& title) {
    std::string list = "[";
    for (const std::string& a : argv) {
        list += (list.size() > 1 ? ", " : "") + json_string(a);
    }
    list += "]";
    const std::string request = "{\"cwd\": " + json_string(path_) + ", \"argv\": " + list +
                                ", \"title\": " + json_string(title) + "}";
    output_follows_ = true;  // to the end of what it writes
    invalidate_layout();
    started_ = argv;
    started_running_ = false;
    static_cast<void>(stage_.telegraph().do_(addresses::run, std::string_view(request)));
}

void HomeView::answer_kit(Action::Does does) {
    const std::string kit = std::exchange(asked_kit_, {});
    std::erase_if(buttons_, [](const Action& a) {
        return a.does == Action::Does::kit_mine || a.does == Action::Does::kit_theirs ||
               a.does == Action::Does::kit_beside || a.does == Action::Does::kit_cancel;
    });
    if (does == Action::Does::kit_cancel || kit.empty() || path_.empty()) {
        message_ = kit.empty() ? std::string() : "not added: " + kit;
        show_actions();
        // Opened again: ws.home without the ask, so it is not asked again.
        if (!path_.empty()) {
            static_cast<void>(stage_.telegraph().do_(addresses::open, std::string_view(path_)));
        }
        return;
    }
    const char* on = does == Action::Does::kit_mine     ? "mine"
                     : does == Action::Does::kit_theirs ? "theirs"
                                                        : "beside";
    const std::string request = "{\"path\": " + json_string(path_) +
                                ", \"id\": " + json_string(kit) +
                                ", \"on_conflict\": " + json_string(on) + "}";
    static_cast<void>(stage_.telegraph().do_(addresses::add_kit, std::string_view(request)));
}

void HomeView::ask_console(bool shown) {
    std::erase_if(buttons_, [](const Action& b) {
        return b.does == Action::Does::console_rebuild || b.does == Action::Does::console_cancel;
    });
    if (shown) {
        message_ =
            "The installed build has no Console. Rebuild it as a console build "
            "(sqmake --debug run), install it and open the Console?";
        buttons_.push_back({.label = "Rebuild as console build",
                            .argv = {},
                            .does = Action::Does::console_rebuild});
        buttons_.push_back({.label = "Cancel", .argv = {}, .does = Action::Does::console_cancel});
    } else if (message_.starts_with("The installed build has no Console")) {
        message_.clear();
    }
    show_actions();
}

std::string HomeView::installed() const {
    std::ifstream in{(std::filesystem::path(path_) / "build" / "dev" / "installed").string()};
    std::string kind;
    std::getline(in, kind);
    return kind;
}

void HomeView::set_installed(std::string_view kind) const {
    std::error_code error;
    const std::filesystem::path dev = std::filesystem::path(path_) / "build" / "dev";
    std::filesystem::create_directories(dev, error);
    std::ofstream out{(dev / "installed").string(), std::ios::trunc};
    out << kind << '\n';
}

void HomeView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                     float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

void HomeScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("home_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_home(sq::Stage& stage) {
    return std::make_unique<HomeView>(stage);
}

}  // namespace sqide
