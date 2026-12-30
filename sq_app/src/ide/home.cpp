// sqIDE: the open workspace's Home (home.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.dialogs;

namespace sqide {

namespace {

/// `n` and its word: "1 step", "2 steps".
[[nodiscard]] std::string count_of(std::size_t n, std::string_view one, std::string_view many) {
    return std::to_string(n) + " " + std::string(n == 1 ? one : many);
}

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

/// sqmake's step line, "[N/M] what": N and M; nullopt for any other line.
std::optional<std::pair<std::uint32_t, std::uint32_t>> step_of(std::string_view l) {
    if (!l.starts_with('[')) {
        return std::nullopt;
    }
    const std::size_t slash = l.find('/');
    const std::size_t close = l.find(']');
    if (slash == std::string_view::npos || close == std::string_view::npos || slash > close) {
        return std::nullopt;
    }
    std::uint32_t n = 0;
    std::uint32_t m = 0;
    const auto [n_end, n_error] = std::from_chars(l.data() + 1, l.data() + slash, n);
    const auto [m_end, m_error] = std::from_chars(l.data() + slash + 1, l.data() + close, m);
    if (n_error != std::errc{} || m_error != std::errc{} || n_end != l.data() + slash ||
        m_end != l.data() + close || m == 0 || n > m) {
        return std::nullopt;
    }
    return std::pair{n, m};
}

}  // namespace

std::string OutputLines::only(std::string_view text, std::uint8_t severity) {
    std::string out;
    bool keeping = false;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view l = text.substr(start, end - start);
        if (auto found = sq::code::build_problem(l); found && found->severity <= 2) {
            keeping = found->severity == severity;  // a problem starts, or another kind
        } else if (step_of(l)) {
            keeping = false;  // the next step: what belonged to the problem has ended
        }
        if (keeping) {
            out.append(l);
            out.push_back('\n');
        }
        start = end + 1;
    }
    return out;
}

// ---- the output ---------------------------------------------------------------------------------

namespace {

/// FNV-1a over `bytes`, from `hash`: what OutputLines keeps of the text it read.
[[nodiscard]] std::uint64_t fnv(std::string_view bytes,
                                std::uint64_t hash = 14695981039346656037ULL) noexcept {
    for (const char c : bytes) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return hash;
}

}  // namespace

void OutputLines::set(std::string_view text) {
    const bool grows = kept_.raw_done > 0 && kept_.raw_done <= text.size() &&
                       fnv(text.substr(0, kept_.raw_done)) == kept_.raw_hash;
    if (!grows) {
        text_.clear();
        line_start_.clear();
        line_problem_.clear();
        problems_.clear();
        kept_ = {};
        kept_.raw_hash = fnv({});
    } else {
        // Back to the whole lines read last time: what came after them (a
        // line not yet ended, the blank lines taken off the end) read again.
        if (line_start_.size() >= kept_.lines) {
            line_start_.resize(kept_.lines);
            line_problem_.resize(kept_.lines);
            text_.resize(kept_.text_size);
        }
        while (line_start_.size() < kept_.lines) {  // blank lines taken off: put back
            if (!line_start_.empty()) {
                text_ += '\n';
            }
            line_start_.push_back(text_.size());
            line_problem_.push_back(-1);
        }
        problems_.erase(problems_.begin() + static_cast<std::ptrdiff_t>(kept_.problems),
                        problems_.end());
    }
    counted_ = kept_.counted;
    errors_ = kept_.errors;
    warnings_ = kept_.warnings;
    step_ = kept_.step;
    steps_ = kept_.steps;
    std::size_t start = kept_.raw_done;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        const bool whole = end != std::string_view::npos;
        if (!whole) {
            end = text.size();
        }
        std::string_view l = text.substr(start, end - start);
        if (l.ends_with('\r')) {
            l.remove_suffix(1);
        }
        int problem = -1;
        // Only one with a place to open; a tool's own (lld's) is text.
        auto found = sq::code::build_problem(l);
        if (found) {
            // Counted whether or not it has a place: a linker's error is one.
            errors_ += found->severity == 1 ? 1 : 0;
            warnings_ += found->severity == 2 ? 1 : 0;
        }
        if (found && !found->path.empty() && found->line > 0) {
            problem = static_cast<int>(problems_.size());
            counted_ += found->severity <= 2 ? 1 : 0;
            problems_.push_back(std::move(*found));
        } else if (const auto at = found ? std::nullopt : step_of(l)) {
            step_ = at->first;
            steps_ = at->second;
        }
        if (!line_start_.empty()) {
            text_ += '\n';
        }
        line_start_.push_back(text_.size());
        text_ += l;
        line_problem_.push_back(problem);
        if (whole) {
            kept_.raw_hash = fnv(text.substr(start, end + 1 - start), kept_.raw_hash);
            kept_.raw_done = end + 1;
            kept_.text_size = text_.size();
            kept_.lines = line_start_.size();
            kept_.problems = problems_.size();
            kept_.counted = counted_;
            kept_.errors = errors_;
            kept_.warnings = warnings_;
            kept_.step = step_;
            kept_.steps = steps_;
        }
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
    bring_back_workspace(stage);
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
    auto subtitle = message_text(stage, {}, true);
    subtitle_label_ = subtitle.get();
    body->add(std::move(subtitle)).fill_x().grow_x().pad(sides);
    body->row();
    auto message = message_text(stage);
    message_label_ = message.get();
    body->add(std::move(message)).fill_x().grow_x().pad(sides);
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
    // The cards: a column across the screen, scrolled when they are more
    // than it holds.
    auto cards = std::make_unique<sq::gui::Table>();
    cards_ = cards.get();
    auto cards_pane = std::make_unique<sq::gui::ScrollPane>();
    cards_pane->set_axes(sq::gui::ScrollAxes::vertical);
    cards_pane->set_content(std::move(cards));
    cards_pane_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::move(cards_pane)));
    // What the last run said, then its output.
    auto tail = std::make_unique<sq::gui::Table>();
    auto run_card = std::make_unique<sq::gui::Card>();  // its body runs nothing
    run_card->set_on_action(&HomeView::run_card_tapped, this);
    run_card->set_visible(false);
    run_card_ = run_card.get();
    tail->add(std::move(run_card))
        .fill_x()
        .grow_x()
        .pad(sq::gui::Insets{.left = margin, .top = 8.0F, .right = margin});
    tail->row();
    auto progress = std::make_unique<sq::gui::ProgressBar>();
    progress->set_visible(false);
    progress_ = progress.get();
    tail->add(std::move(progress)).fill_x().grow_x().pad(sides);
    tail->row();
    auto state = message_text(stage);
    state_label_ = state.get();
    tail->add(std::move(state)).fill_x().grow_x().pad(sides);
    tail->row();
    auto command = message_text(stage, {}, true);
    command_label_ = command.get();
    tail->add(std::move(command)).fill_x().grow_x().pad(sides);
    tail_ = &static_cast<sq::gui::Table&>(add_actor(std::move(tail)));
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
    output_pane_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::move(pane)));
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
    // Top to bottom: what it is, the cards, what the last run said, its
    // output. Before any run the cards have the room; after one, the
    // output has what the cards leave, and at least two fifths of it.
    const float w = width();
    const auto place_at = [&](sq::gui::Widget& widget, float x, float y, float wide, float h) {
        widget.set_bounds(x, y, wide, h);
        widget.invalidate_layout();
        widget.validate_layout(painter, skin);
    };
    const auto place = [&](sq::gui::Widget& widget, float y, float h) {
        place_at(widget, 0.0F, y, w, h);
    };
    const bool output = output_shows_ != OutputShows::none;  // its tab open
    if (w > height() * landscape_ratio) {
        // Landscape: two columns, each about as wide as the phone upright,
        // so the cards look as they do in portrait and keep the whole
        // height; what the last run said and its output beside them. Fixed,
        // whether a run has output or not: nothing moves when one starts.
        // Stacked, the output took the most of a short screen (Jesse, Dec 30:
        // "The output area takes a disproportionate amount of space in
        // landscape").
        const float left = std::floor(w * 0.5F);
        const float right = w - left;
        const float top = body_->height_for_width(painter, skin, left);
        const float tail = tail_->height_for_width(painter, skin, right);
        const float tall = std::max(0.0F, height() - below);
        place_at(*body_, 0.0F, 0.0F, left, top);
        place_at(*cards_pane_, 0.0F, top, left, std::max(0.0F, tall - top));
        place_at(*tail_, left, 0.0F, right, tail);
        output_pane_->set_visible(output);
        place_at(*output_pane_, left, tail, right, std::max(0.0F, tall - tail));
        output_end_ = std::max(0.0F, output_text_->height() - output_pane_->height());
        if (output_follows_) {
            output_pane_->set_scroll_y(output_end_);
        }
        drawers_.place(width(), height(), painter, skin);
        sq::gui::Widget::layout(painter, skin);
        return;
    }
    const float top = body_->height_for_width(painter, skin, w);
    const float tail = tail_->height_for_width(painter, skin, w);
    const float room = std::max(0.0F, height() - below - top - tail);
    const float cards = cards_->height_for_width(painter, skin, w) + margin;
    const float cards_h = output ? std::min(cards, room * 0.6F) : room;
    place(*body_, 0.0F, top);
    place(*cards_pane_, top, cards_h);
    place(*tail_, top + cards_h, tail);
    output_pane_->set_visible(output);
    place(*output_pane_, top + cards_h + tail, std::max(0.0F, room - cards_h));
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
    if (const std::size_t tapped = std::exchange(tapped_, no_tap); tapped != no_tap) {
        run(tapped);
    }
    if (!pending_verb.empty() && have_home_) {
        // Its release variant, as Code's Run and Build always ran.
        for (std::size_t i = 0; i < buttons_.size(); ++i) {
            if (buttons_[i].verb == pending_verb && !buttons_[i].debug) {
                pending_verb.clear();
                run(i);
                break;
            }
        }
    }
    if (!pending_argv.empty() && have_home_) {
        start(std::exchange(pending_argv, {}), std::exchange(pending_title, {}));
    }
    // The plugins' card buttons (a plugin's own Home buttons, as sqgame's
    // Play window): read for this workspace, shown once they are in.
    PluginCatalog& catalog = PluginCatalog::the();
    if (have_home_ && !path_.empty()) {
        catalog.set_workspace(path_);
        static_cast<void>(catalog.follow());
        if (catalog.asking()) {
            request_frame_in(0.25);
        } else if (catalog.version() != plugins_seen_) {
            plugin_buttons();
            show_actions();
            show_state();
        }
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
    follow_play();
    // Last, after what the model's answer said (read again when Home is made
    // again, which cleared it before it was seen).
    if (std::string said = take_home_said(); !said.empty()) {
        message_ = std::move(said);  // a button's line Code could not run
        show_state();
    }
}

namespace {
/// The last Run whose end Home has said: once a Run, on any Home.
std::uint64_t home_told_run = 0;
}  // namespace

void HomeView::follow_play() {
    // The play window's Run, while Home is shown: its build runs on the Run
    // card here, and Code, which asked for it, is gone, so Home starts the
    // window once the build is done and says what came of it. It once
    // waited for Code, which never came back (Jesse, Dec 29: Play window
    // "flashed and brought me back to home").
    PlayWindow& play = PlayWindow::the();
    if (!play.busy()) {
        // A Run that ended while no Home followed it (the window closed at
        // once and Android made sqIDE's window again): how, once.
        if (play.state() == PlayState::stopped && play.runs() != home_told_run) {
            home_told_run = play.runs();
            if (std::string ended = play.status(); !ended.empty()) {
                message_ = std::move(ended);
                show_state();
            }
        }
        return;
    }
    // The Runner's last run as read_output read it, when its snapshot
    // changed: nothing copied or parsed here, each frame.
    std::vector<PlayAnswer> answers;
    std::string said = play.follow(runner_, answers);
    for (const PlayAnswer& answer : answers) {
        said = answer.title + ": " + answer.text;  // the last says most
    }
    if (!said.empty()) {
        message_ = std::move(said);
        show_state();
    }
    if (play.busy()) {
        request_frame_in(0.25);
    } else {
        home_told_run = play.runs();  // its end said here
    }
}

void HomeView::read_home(std::string_view json) {
    read_home_json(json);
    // A Home made while a game runs (sqIDE left and come back to) says so:
    // PlayWindow::follow says its line only when it changes.
    if (message_.empty() && PlayWindow::the().busy()) {
        message_ = PlayWindow::the().status();
    }
    plugin_buttons();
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
        buttons_.push_back(
            {.label = "Keep mine", .argv = {}, .does = Action::Does::kit_mine, .card = "kit"});
        buttons_.push_back({.label = "Take the kit's",
                            .argv = {},
                            .does = Action::Does::kit_theirs,
                            .card = "kit"});
        buttons_.push_back({.label = "The kit's beside (.new)",
                            .argv = {},
                            .does = Action::Does::kit_beside,
                            .card = "kit"});
        buttons_.push_back(
            {.label = "Don't add", .argv = {}, .does = Action::Does::kit_cancel, .card = "kit"});
    }
    set_workspace_path(path_);  // the terminal goes there (go_terminal)
    // And the drawers' workspace card says it is open: Home shows one
    // (opened from its holder, Refresh, or Add kit), not only Workspaces.
    set_workspace_open(!path_.empty());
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
        }  // Held by another (square's "inside", docs/plans/nested-workspaces.md):
        // which one, and a button back to it.
        holder_ = text_of(info->find("inside"));
        if (!holder_.empty()) {
            subtitle_ += "  |  in " + std::filesystem::path(holder_).filename().string();
        }
    }
    // The screens: the Open card.
    if (!path_.empty()) {
        buttons_.push_back(
            {.label = "Code", .argv = {}, .does = Action::Does::code, .card = "open"});
    }
    if (is_squared_app(path_)) {
        buttons_.push_back(
            {.label = "GUI editor", .argv = {}, .does = Action::Does::editor, .card = "open"});
    }
    if (!path_.empty()) {
        buttons_.push_back(
            {.label = "Terminal here", .argv = {}, .does = Action::Does::terminal, .card = "open"});
    }
    if (!holder_.empty()) {
        buttons_.push_back({.label = "Open " + std::filesystem::path(holder_).filename().string(),
                            .argv = {holder_},
                            .does = Action::Does::holder,
                            .card = "open"});
    }
    if (const sq::data::JsonValue* verbs = home.find("verbs");
        verbs != nullptr && verbs->array_if() != nullptr) {
        for (const auto& v : *verbs->array_if()) {
            const std::string verb = text_of(&v);
            // Each verb twice, debug and release (sqmake's --debug), on its
            // card: Build's, Run's (run and install) or Test's. Test once:
            // its tests are the debug build's.
            const std::string card = verb == "install" ? "run" : verb;
            if (verb != "test") {
                buttons_.push_back({.label = label_of(verb) + " debug",
                                    .argv = {"sqmake", "--debug", verb},
                                    .card = card,
                                    .verb = verb,
                                    .debug = true});
            }
            buttons_.push_back(
                {.label = verb == "test" ? label_of(verb) : label_of(verb) + " release",
                 .argv = {"sqmake", verb},
                 .card = card,
                 .verb = verb});
        }
    }
    if (const sq::data::JsonValue* actions = home.find("actions");
        actions != nullptr && actions->array_if() != nullptr) {
        for (const auto& a : *actions->array_if()) {
            // {name, description, group}; a name alone from an older sqIDE's model.
            const std::string name =
                a.string_if() != nullptr ? text_of(&a) : text_of(a.find("name"));
            std::string group = a.string_if() != nullptr ? std::string() : text_of(a.find("group"));
            // squared's console-start (build/android.lua): Build console, on
            // Build, always the debug build: installed and started with only
            // its Console, so a crash at start can be read.
            if (name == "console-start") {
                buttons_.push_back({.label = "Build console",
                                    .argv = {"sqmake", "--debug", name},
                                    .card = "build",
                                    .description = text_of(a.find("description")),
                                    .debug = true});
                continue;
            }
            buttons_.push_back(
                {.label = name,
                 .argv = {"sqmake", name},
                 .does = name == "console" ? Action::Does::console : Action::Does::run,
                 .card = group.empty() ? std::string("other") : group,
                 .description =
                     a.string_if() != nullptr ? std::string() : text_of(a.find("description"))});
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

namespace {

/// A card's title: Home's own, or a group's name with its first letter up
/// and '-' or '_' as spaces ("dev-tools": "Dev tools").
std::string card_title(std::string_view group) {
    if (group == "kit") {
        return "Add kit";
    }
    if (group == "key") {
        return "Signing key";
    }
    std::string t(group);
    for (char& c : t) {
        if (c == '-' || c == '_') {
            c = ' ';
        }
    }
    if (!t.empty() && t.front() >= 'a' && t.front() <= 'z') {
        t.front() = static_cast<char>(t.front() - 'a' + 'A');
    }
    return t;
}

/// What Home's own cards are for, the first of their lines.
std::string_view card_line(std::string_view group) {
    if (group == "open") {
        return "Screens for this workspace";
    }
    if (group == "build") {
        return "Debug has the Console and debug code; release is what you ship";
    }
    if (group == "run") {
        return "Put it on this device, and start it (Run)";
    }
    if (group == "test") {
        return "The build file's tests";
    }
    return {};
}

}  // namespace

void HomeView::card_action(void* context, std::size_t index) noexcept {
    // Run at the next act, not inside the card's event: what it runs may
    // make the cards again, this one with them.
    auto* shown = static_cast<Shown*>(context);
    if (index < shown->actions.size()) {
        shown->home->tapped_ = shown->actions[index];
    }
}

void HomeView::show_actions() {
    // A new column each time (a Table keeps counting rows past a clear).
    const float scrolled = cards_pane_->scroll_y();
    auto column = std::make_unique<sq::gui::Table>();
    cards_ = column.get();
    cards_pane_->set_content(std::move(column));
    cards_pane_->set_scroll_y(scrolled);
    shown_.clear();
    // The cards' order: what Home asks first, then the screens, then
    // sqmake's verbs' cards, then the build file's groups as they come,
    // Other last (docs/plans/home-cards.md, answer 2).
    std::vector<std::string> order{"kit", "console", "key", "open", "build", "run", "test"};
    for (const Action& a : buttons_) {
        if (a.card != "other" && !std::ranges::contains(order, a.card)) {
            order.push_back(a.card);
        }
    }
    order.emplace_back("other");
    bool first = true;
    for (const std::string& group : order) {
        auto shown = std::make_unique<Shown>();
        shown->home = this;
        std::vector<std::string> labels;
        std::vector<std::string> lines;
        if (const std::string_view line = card_line(group); !line.empty()) {
            lines.emplace_back(line);
        }
        for (std::size_t i = 0; i < buttons_.size(); ++i) {
            if (buttons_[i].card != group) {
                continue;
            }
            shown->actions.push_back(i);
            labels.push_back(buttons_[i].label);
            if (!buttons_[i].description.empty()) {
                lines.push_back(buttons_[i].label + ": " + buttons_[i].description);
            }
        }
        if (labels.empty()) {
            continue;
        }
        auto card = std::make_unique<sq::gui::Card>(card_title(group));  // its body runs nothing
        card->set_lines(std::move(lines));
        card->set_actions(std::move(labels));
        card->set_on_action(&HomeView::card_action, shown.get());
        shown_.push_back(std::move(shown));
        if (!first) {
            cards_->row();
        }
        first = false;
        static_cast<void>(cards_->add(std::move(card))
                              .fill_x()
                              .grow_x()
                              .pad(sq::gui::Insets{.left = margin, .top = 8.0F, .right = margin}));
    }
    cards_->invalidate_layout();
    show_state();
}

void HomeView::show_state() {
    title_label_->set_text(title_.empty() ? std::string_view("Home") : std::string_view(title_));
    set_message(*subtitle_label_, subtitle_);
    set_message(*message_label_, message_);
    const bool running = run_state_ == "running";
    stop_->set_visible(running);
    if (run_state_.empty()) {
        // Before a run: how Home was opened.
        std::string ran;
        for (const std::string& r : ran_) {
            ran += (ran.empty() ? "" : "  ·  ") + r;
        }
        run_card_->set_visible(false);
        progress_->set_visible(false);
        set_message(*state_label_, {});
        set_message(*command_label_, ran);
    } else {
        // The run's line: its title and state, its step while it builds, a
        // bar, and its counts as buttons (Jesse, 2026-12-27).
        const bool plain = running || run_state_ == "done" || run_state_ == "stopped";
        const std::string said =
            plain ? run_state_ : "failed (" + std::to_string(run_status_) + ")";
        run_card_->set_title(run_title_ + ": " + said);
        std::vector<std::string> lines;
        if (all_.steps() > 0 && run_state_ == "done" && all_.step() < all_.steps()) {
            // sqmake counts only the steps it runs, out of all of them: "[1/700]"
            // then done is one step run and the rest already up to date, not a
            // build that stopped (Jesse's player build, 2026-12-28).
            const std::size_t current = all_.steps() - all_.step();
            lines.push_back(count_of(all_.step(), "step", "steps") + " ran; " +
                            std::to_string(current) + " were already up to date");
        } else if (all_.steps() > 0) {
            lines.push_back("step " + std::to_string(all_.step()) + " of " +
                            std::to_string(all_.steps()));
        }
        lines.push_back("ran: " + run_command_);
        if (copied_) {
            lines.emplace_back("Copied");
        }
        run_card_->set_lines(std::move(lines));
        std::vector<std::string> labels;
        std::vector<std::string> styles;
        run_buttons_.clear();
        const auto count = [](std::size_t n, std::string_view one, std::string_view many) {
            return std::to_string(n) + " " + std::string(n == 1 ? one : many);
        };
        if (const std::size_t n = all_.errors(); n > 0) {
            labels.push_back(count(n, "error", "errors"));
            styles.emplace_back("danger");
            run_buttons_.push_back(OutputShows::errors);
        }
        if (const std::size_t n = all_.warnings(); n > 0) {
            labels.push_back(count(n, "warning", "warnings"));
            styles.emplace_back("warning");
            run_buttons_.push_back(OutputShows::warnings);
        }
        labels.emplace_back(output_shows_ == OutputShows::all ? "Hide output" : "Output");
        styles.emplace_back();
        run_buttons_.push_back(OutputShows::all);
        if (run_card_->actions() != labels) {
            run_card_->set_actions(std::move(labels));
        }
        run_card_->set_action_styles(std::move(styles));
        run_card_->set_visible(true);
        progress_->set_visible(running && all_.steps() > 0);
        progress_->set_range(0.0F, static_cast<float>(std::max<std::uint32_t>(all_.steps(), 1)));
        progress_->set_value(static_cast<float>(all_.step()));
        set_message(*state_label_, {});
        set_message(*command_label_, {});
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
    buttons_.push_back(
        {.label = "Import key", .argv = {}, .does = Action::Does::import_key, .card = "key"});
    buttons_.push_back({.label = "New key",
                        .argv = {"apkpack", "keygen", key_path_},
                        .does = Action::Does::new_key,
                        .card = "key"});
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
    // For the play window's build (follow_play), from this one reading.
    runner_.state.assign(run_state_);
    runner_.status = run_status_;
    if (const sq::data::JsonValue* id = o.find("id"); id != nullptr) {
        if (const std::uint64_t* u = id->unsigned_integer_if()) {
            runner_.id = *u;
        } else if (const std::int64_t* n = id->signed_integer_if(); n != nullptr && *n > 0) {
            runner_.id = static_cast<std::uint64_t>(*n);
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
                              std::ranges::contains(was, std::string("run")) ||
                              std::ranges::contains(was, std::string("console-start"));
        if (ok && installs) {
            set_installed(std::ranges::contains(was, std::string("--debug")) ? "debug" : "release");
        }
        if (std::exchange(console_after_, false) && ok) {
            start({"sqmake", "console"}, "console");
        }
    }
    // Into raw_output_'s own storage: no new string once it held as much.
    const sq::data::JsonValue* output = o.find("output");
    const std::string* said = output != nullptr ? output->string_if() : nullptr;
    raw_output_.assign(said != nullptr ? std::string_view(*said) : std::string_view());
    all_.set(raw_output_);
    // A failed run with nothing counted to tap (a link error's words, a
    // tool's own): its output opened, or the reason is nowhere to be seen.
    if (run_state_ == "failed" && output_shows_ == OutputShows::none && all_.errors() == 0) {
        output_shows_ = OutputShows::all;
    }
    show_output();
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

void HomeView::plugin_buttons() {
    const PluginCatalog& catalog = PluginCatalog::the();
    plugins_seen_ = catalog.version();
    std::erase_if(buttons_, [](const Action& a) { return a.does == Action::Does::plugin; });
    for (const PluginCommand& c : catalog.commands()) {
        const bool needs_one = std::ranges::any_of(
            c.arguments, [](const sq::tool::ToolArgument& a) { return a.required; });
        if (c.home.empty() || needs_one) {
            continue;
        }
        buttons_.push_back({.label = c.label.empty() ? c.ex : c.label,
                            .argv = {":" + c.ex},
                            .does = Action::Does::plugin,
                            .card = c.home,
                            .description = c.summary});
    }
}

void HomeView::run(std::size_t action) {
    if (action >= buttons_.size()) {
        return;
    }
    const Action b = buttons_[action];  // a copy: showing again replaces them
    if (b.does == Action::Does::plugin) {
        if (!b.argv.empty()) {
            play_trace(std::format("Home: {} pressed (runs {}) in workspace {}", b.label,
                                   b.argv.front(), path_),
                       true);
            run_from_home(stage_, b.argv.front());  // Code runs it, as from Commands
        }
        return;
    }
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
    if (b.does == Action::Does::terminal) {
        go_terminal(stage_, InWorkspace::root);  // the shell to its root, every time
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
    if (output_shows_ == OutputShows::errors || output_shows_ == OutputShows::warnings) {
        output_shows_ =
            OutputShows::all;  // a new run's counts start again: all of it, if it was open
    }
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
                            .does = Action::Does::console_rebuild,
                            .card = "console"});
        buttons_.push_back({.label = "Cancel",
                            .argv = {},
                            .does = Action::Does::console_cancel,
                            .card = "console"});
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

void HomeView::show_output() {
    // All of it read straight from raw_output_ (no copy: while a run goes on,
    // only its new lines are read); errors or warnings filtered first.
    std::string filtered;
    if (output_shows_ == OutputShows::errors || output_shows_ == OutputShows::warnings) {
        filtered = OutputLines::only(raw_output_, output_shows_ == OutputShows::errors ? 1 : 2);
    }
    output_.set(output_shows_ == OutputShows::errors || output_shows_ == OutputShows::warnings
                    ? std::string_view(filtered)
                    : std::string_view(raw_output_));
    if (output_.text() != output_text_->text()) {
        output_text_->set_text(output_.text());  // following its end, if it was (layout)
        copied_ = false;
    }
    invalidate_layout();
}

void HomeView::run_card_tapped(void* context, std::size_t index) noexcept {
    auto* self = static_cast<HomeView*>(context);
    if (index >= self->run_buttons_.size()) {
        return;
    }
    // A count: only those lines, from the top; tapped again, closed. Output:
    // all of it, at its end; tapped again, closed.
    const OutputShows wanted = self->run_buttons_[index];
    self->output_shows_ = self->output_shows_ == wanted ? OutputShows::none : wanted;
    self->output_follows_ = self->output_shows_ == OutputShows::all;
    if (self->output_shows_ != OutputShows::all) {
        self->output_pane_->set_scroll_y(0.0F);
    }
    try {
        self->show_output();
        self->show_state();
    } catch (...) {
    }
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
