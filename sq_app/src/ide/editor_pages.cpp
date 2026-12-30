// sqIDE: the GUI editor's right drawer (the workspace's screens and panes; the
// model's addresses), the sheets over it, and what the model answers
// (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.edit;
import sqgui.structure;

namespace sqide {

namespace fs = std::filesystem;
using sq::gui::Layout;
using sq::gui::LayoutNode;
using sq::gui::NodeType;

namespace {

constexpr float gap = 6.0F;
/// Under the bar along the top: where the New and Rename sheets open.
constexpr float top_bar = 48.0F;

/// A few words, quiet.
std::unique_ptr<sq::gui::Label> quiet(std::string text) {
    auto label = std::make_unique<sq::gui::Label>(std::move(text));
    label->set_muted(true);
    return label;
}

/// How tall a sheet under the bar is: upright, over the keyboard; on its side
/// there is no room to spare.
float sheet_tall(float screen) noexcept {
    return std::max(std::min(440.0F, screen - top_bar), (screen * 0.6F) - top_bar);
}

/// A value type's word, as names.json says it.
std::string_view type_word(sq::messaging::ValueType t) {
    using sq::messaging::ValueType;
    switch (t) {
        case ValueType::boolean:
            return "bool";
        case ValueType::integer:
            return "int";
        case ValueType::number:
            return "number";
        case ValueType::vec2:
            return "vec2";
        case ValueType::vec3:
            return "vec3";
        case ValueType::vec4:
            return "vec4";
        case ValueType::text:
            return "text";
        case ValueType::uids:
            return "uids";
        case ValueType::none:
            break;
    }
    return "";
}

/// An address's type and verbs, in a line: "bool · state set", "list of item".
std::string address_line(const sq::gui::NameEntry& e) {
    using sq::messaging::Verb;
    std::string out = !e.list.empty() ? "list of " + e.list : std::string(type_word(e.type));
    std::string verbs;
    for (const auto& [v, word] : {std::pair{Verb::state, "state"}, std::pair{Verb::event, "event"},
                                  std::pair{Verb::set, "set"}, std::pair{Verb::do_, "do"}}) {
        if (e.verbs.has(v)) {
            verbs += (verbs.empty() ? "" : " ") + std::string(word);
        }
    }
    if (!verbs.empty()) {
        out += (out.empty() ? "" : " | ") + verbs;
    }
    if (e.uid) {
        out += " | per row";
    }
    return out;
}

/// The address a tap line names: `do file.open "a.txt"`, `set settings.sound
/// false`; none for a navigation (push, back, ...).
std::string_view tap_address(std::string_view line) {
    for (const std::string_view verb : {"do ", "set "}) {
        if (line.starts_with(verb)) {
            const std::string_view rest = line.substr(verb.size());
            return rest.substr(0, rest.find(' '));
        }
    }
    return {};
}

}  // namespace

// ---- what the model answers

void EditorView::edited(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    std::int64_t status = -1;
    if (const sq::data::JsonValue* s = parsed->find("status")) {
        if (const std::int64_t* n = s->signed_integer_if()) {
            status = *n;
        } else if (const std::uint64_t* u = s->unsigned_integer_if()) {
            status = static_cast<std::int64_t>(*u);
        }
    }
    const std::string output = text_of(parsed->find("output"));
    if (status != 0) {
        // sqgui's words: the last line says why (the build's problem first).
        std::string said = output;
        while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) {
            said.pop_back();
        }
        const std::size_t first_line = said.find('\n');
        say(first_line == std::string::npos ? said : said.substr(0, first_line), true);
        open_after_.clear();
        tap_after_.reset();
        return;
    }
    const auto result = sq::data::parse_json(output);
    const std::string did = result.has_value() ? text_of(result->find("did")) : std::string();
    read_again();
    say(did.empty() ? "no change" : did);
    // The screen a button opens, now that the app has it.
    if (const auto path = std::exchange(tap_after_, std::nullopt); path && node_at_path(*path)) {
        static_cast<void>(apply(
            sqgui::set_key(desk_.text(file_), *path, "tap", sqgui::json_string("push settings"))));
    }
    // A file New made: opened, now it is read.
    if (const std::string name = std::exchange(open_after_, {}); !name.empty()) {
        for (std::size_t i = 0; i < book_.size(); ++i) {
            if (book_.name(i) == name) {
                open(i);
                break;
            }
        }
    }
}

// ---- the New sheet ------------------------------------------------------------------------------

void EditorView::open_new() {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || new_sheet_ != nullptr || workspace_.empty()) {
        return;
    }
    NewLayoutSheet::Hooks hooks;
    hooks.context = this;
    hooks.make = &EditorView::new_make;
    hooks.cancel = &EditorView::new_cancel;
    // At the top, under the bar, as the properties: the keyboard has the bottom.
    const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
    auto sheet =
        std::make_unique<NewLayoutSheet>(hooks, sq::gui::Size{here.width, sheet_tall(here.height)});
    NewLayoutSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::new_closed, this) == nullptr) {
        return;
    }
    new_sheet_ = made;
    popups_ = popups;
}

void EditorView::new_make(void* context, std::string name, std::string_view kind,
                          std::string_view shape) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.new_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.new_sheet_);  // after the tap: the Ui waits
    }
    // sqgui new NAME KIND SHAPE: it says why a name will not do (the bar
    // shows it); once made, it is opened.
    self.open_after_ = name;
    // An app's first layout: its folder made first (sqgui new needs one).
    if (!has_layouts(self.workspace_) && make_layouts_folder(self.workspace_).empty()) {
        self.say("could not make the layouts folder (sq/layouts/)", true);
        return;
    }
    self.ask_sqgui({"new", std::move(name), std::string(kind), std::string(shape)});
}

void EditorView::ask_sqgui(const std::vector<std::string>& args) {
    if (workspace_.empty()) {
        // Never a tap that does nothing: say why.
        say("open a workspace first: sqgui edits a workspace's app", true);
        return;
    }
    std::string list = "[";
    for (const std::string& a : args) {
        list += (list.size() > 1 ? ", " : "") + json_string(a);
    }
    list += "]";
    const std::string app = (fs::path(workspace_) / "sq_app").string();
    const std::string request = "{\"app\": " + json_string(app) + ", \"args\": " + list + "}";
    say("...");
    static_cast<void>(stage_.telegraph().do_(addresses::edit, std::string_view(request)));
}

void EditorView::open_rename() {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || rename_sheet_ != nullptr || book_.size() == 0) {
        return;
    }
    NameSheet::Hooks hooks;
    hooks.context = this;
    hooks.done = &EditorView::rename_done;
    hooks.cancel = &EditorView::rename_cancel;
    const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
    const std::string& now = book_.name(file_);
    auto sheet = std::make_unique<NameSheet>(
        "Rename " + now, now, "Rename", hooks,
        sq::gui::Size{here.width, std::max(200.0F, here.height * 0.4F)});
    NameSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::rename_closed, this) == nullptr) {
        return;
    }
    rename_sheet_ = made;
    popups_ = popups;
}

void EditorView::rename_done(void* context, std::string name) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.rename_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.rename_sheet_);  // after the tap: the Ui waits
    }
    const std::string now = self.book_.name(self.file_);
    if (name == now) {
        return;
    }
    // Opened by its new name once it is read again; sqgui says why not.
    self.open_after_ = name;
    self.ask_sqgui({"rename", now, std::move(name)});
}

void EditorView::rename_cancel(void* context) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.rename_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.rename_sheet_);
    }
}

void EditorView::rename_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->rename_sheet_ = nullptr;
}

void EditorView::make_landing() {
    if (book_.size() == 0) {
        return;
    }
    const std::string& name = book_.name(file_);
    if (book_.kind(file_) == sq::gui::LayoutKind::pane) {
        say(name + " is a pane: the landing is a screen", true);
        return;
    }
    if (name == book_.landing()) {
        say(name + " is the landing already");
        return;
    }
    // sqgui landing NAME: squared_main's push changed in its C++.
    ask_sqgui({"landing", name});
}

void EditorView::new_cancel(void* context) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.new_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.new_sheet_);
    }
}

void EditorView::new_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->new_sheet_ = nullptr;
}

// ---- the icon picker ----------------------------------------------------------------------------

void EditorView::icon_asked(void* context, const std::string& key) {
    static_cast<EditorView*>(context)->open_picker(key);
}

void EditorView::open_picker(const std::string& key) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || picker_ != nullptr) {
        return;
    }
    auto picker = std::make_unique<sq::icons::IconPicker>(app_icons(stage_));
    picker->set_on_chosen(&EditorView::icon_chosen, this);
    for (const Property& p : inspector_->properties()) {
        if (p.key == key) {
            picker->choose(p.value);
        }
    }
    picker_key_ = key;
    picker_ = popups->open(*this, std::move(picker), sq::gui::root_bounds(*this),
                           sq::gui::PopupPlace::sheet, &EditorView::picker_closed, this);
    popups_ = popups;
}

void EditorView::icon_chosen(void* context, std::string_view name) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.picker_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.picker_);  // after the tap: the Ui waits
    }
    self.inspector_->set_value(self.picker_key_, std::string(name));
}

void EditorView::picker_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->picker_ = nullptr;
}

// ---- the right drawer: File, Tree, Model ------------------------------------------------------

std::unique_ptr<sq::gui::Widget> EditorView::make_tabs() {
    auto tabs = std::make_unique<sq::gui::TabbedPane>();
    tabs_ = tabs.get();
    // Screens: the workspace's screens and panes, a card each (show_screens);
    // under them, what makes and names one.
    auto page = std::make_unique<sq::gui::Table>();
    auto list = std::make_unique<Scroller>(Scroller::Axis::y);
    screens_list_ = list.get();
    page->add(std::move(list)).fill().grow();
    page->row();
    auto tools = std::make_unique<sq::gui::Table>();
    for (const auto& [words, command] :
         {std::pair{"New", Command::new_layout}, std::pair{"Rename", Command::rename},
          std::pair{"Landing", Command::landing}}) {
        tools
            ->add(std::make_unique<sq::gui::Button>(words,
                                                    [this, command] {
                                                        close_drawer();
                                                        run(command);
                                                    }))
            .fill_x()
            .grow_x()
            .pad(2.0F);
    }
    page->add(std::move(tools)).fill_x().grow_x().pad(4.0F);
    static_cast<void>(tabs->add_tab("Screens", std::move(page)));
    auto model = std::make_unique<sq::gui::MarginContainer>();
    model_page_ = model.get();
    static_cast<void>(tabs->add_tab("Model", std::move(model)));
    return tabs;
}

void EditorView::open_tab(Tab tab) {
    if (tabs_ != nullptr) {
        tabs_->select(static_cast<std::size_t>(tab));
    }
    model_dirty_ = true;
    screens_dirty_ = true;
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->open();
    }
}

void EditorView::close_drawer() noexcept {
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->close();
    }
}

bool EditorView::drawer_open() noexcept {
    const sq::gui::Drawer* right = drawers_.right();
    return right != nullptr && (right->is_open() || right->pinned());
}

void EditorView::drawer_changed(void* context, sq::gui::Drawer& /*drawer*/, bool open) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (open) {
        self.model_dirty_ = true;  // what is chosen now, marked
        self.screens_dirty_ = true;
    }
}

void EditorView::show_screens() {
    if (screens_list_ == nullptr) {
        return;
    }
    constexpr float margin = 8.0F;
    constexpr float gap = 6.0F;
    auto rows = std::make_unique<sq::gui::Table>();
    const auto add = [&](std::unique_ptr<sq::gui::Card> card) {
        rows->add(std::move(card))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = gap, .right = margin});
        rows->row();
    };
    // The layout files in the flow's order (the landing, then what its taps
    // reach): tapped, opened in the canvas.
    const std::vector<std::size_t> order = book_.flow();
    std::vector<bool> reached(book_.size(), false);
    for (std::size_t i = 0; i < book_.size(); ++i) {
        for (const sq::gui::LayoutTap& e : book_.exits(i)) {
            for (std::size_t j = 0; j < book_.size(); ++j) {
                reached[j] = reached[j] || book_.name(j) == e.target;
            }
        }
    }
    for (const std::size_t i : order) {
        const bool pane = book_.kind(i) == sq::gui::LayoutKind::pane;
        std::string what = pane ? "pane" : "screen";
        if (book_.name(i) == book_.landing()) {
            what += "  ·  landing";
        }
        if (i == file_) {
            what += "  ·  open";
        }
        auto card = std::make_unique<sq::gui::Card>(book_.name(i), [this, i] {
            close_drawer();
            open(i);
        });
        if (!reached[i] && book_.name(i) != book_.landing()) {
            // A pane no layout opens is opened by the app's C++, if at all.
            what += pane ? "  ·  from code" : "  ·  no tap reaches it";
        }
        // Where its taps go, a line each: "to settings, numbers", "opens quit".
        std::string to;
        std::string opens;
        for (const sq::gui::LayoutTap& e : book_.exits(i)) {
            std::string& list = e.verb == "open" ? opens : to;
            list += (list.empty() ? "" : ", ") + e.target;
        }
        std::vector<std::string> lines{std::move(what)};
        if (!to.empty()) {
            lines.push_back("to " + to);
        }
        if (!opens.empty()) {
            lines.push_back("opens " + opens);
        }
        card->set_lines(std::move(lines));
        add(std::move(card));
        // Under the open screen: each pane it opens and the widget whose tap
        // opens it; tapped, that widget selected.
        if (i == file_ && layout_) {
            const Layout::Nodes nodes = layout_->nodes();
            for (std::size_t n = 0; n < nodes.size(); ++n) {
                const std::string_view tap = layout_->text(nodes[n].tap);
                if (!tap.starts_with("open ")) {
                    continue;
                }
                std::string by(sq::gui::node_type_name(nodes[n].type));
                if (const std::string_view text = layout_->text(nodes[n].text); !text.empty()) {
                    by += " \"" + std::string(text) + "\"";
                }
                rows->add(std::make_unique<sq::gui::Button>(
                              "opens " + std::string(tap.substr(5)) + "  ·  " + by,
                              [this, n] {
                                  close_drawer();
                                  choose(paths_[n]);
                              }))
                    .align(sq::gui::Alignment::start)
                    .pad(sq::gui::Insets{.left = margin * 3.0F, .top = 2.0F, .right = margin});
                rows->row();
            }
        }
    }
    // names.json's C++ screens: drawn by code, so not in the canvas. A tap
    // makes the selected button open it (its tap: `push NAME`).
    for (const std::string& name : book_.schema().screens) {
        auto card = std::make_unique<sq::gui::Card>(name, [this, name] {
            close_drawer();
            const auto node = node_at_path(path_);
            if (!node || layout_->nodes()[*node].type != NodeType::button) {
                say("choose a button, then tap " + name + ": the button opens it", true);
                return;
            }
            static_cast<void>(apply(sqgui::set_key(desk_.text(file_), path_, "tap",
                                                   sqgui::json_string("push " + name))));
        });
        card->set_lines({"C++ screen  ·  tap: the chosen button opens it"});
        add(std::move(card));
        if (name == "settings") {
            // squared's Settings: its entries are the app's settings.json.
            auto entries = std::make_unique<sq::gui::Card>("Settings entries", [this] {
                close_drawer();
                static_cast<void>(stage_.push<SettingsEditScreen>());
            });
            entries->set_lines({"tap: add and edit the app's settings, with a preview"});
            add(std::move(entries));
        }
    }
    // squared's built-in screens, added by name (`sqgui add`): its line in
    // squared_main, its import, names.json and build.lua. Once added, it is
    // one of names.json's C++ screens above.
    constexpr std::array<std::pair<std::string_view, std::string_view>, 1> built_ins{{
        {"settings", "squared's Settings screen"},
    }};
    for (const auto& [name, what] : built_ins) {
        if (std::ranges::contains(book_.schema().screens, name)) {
            continue;
        }
        auto card = std::make_unique<sq::gui::Card>(std::string(name), [this, name] {
            close_drawer();
            ask_sqgui({"add", std::string(name)});
        });
        card->set_lines({"built-in  ·  tap to add", std::string(what)});
        add(std::move(card));
    }
    if (book_.size() == 0 && book_.schema().screens.empty()) {
        rows->add(quiet("No screens yet")).fill_x().grow_x().pad(margin);
        rows->row();
    }
    rows->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(screens_list_->set_content(std::move(rows)));
}

void EditorView::show_model() {
    if (model_page_ == nullptr) {
        return;
    }
    const auto& names = book_.schema().names;
    // What the selected widget uses: marked.
    std::string_view bound;
    std::string_view tapped;
    if (const auto node = node_at_path(path_)) {
        const LayoutNode& n = layout_->nodes()[*node];
        bound = layout_->text(n.bind_text);
        tapped = tap_address(layout_->text(n.tap));
    }
    auto rows = std::make_unique<sq::gui::Table>();
    if (names.empty()) {
        rows->add(quiet("names.json has no addresses")).fill_x().grow_x().pad(8.0F);
        rows->row();
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        const sq::gui::NameEntry& e = names[i];
        const std::size_t users = users_of(e.name).size();
        std::string head = e.name == bound || e.name == tapped ? "> " : "";
        head += e.name;
        if (users > 0) {
            head += "  (" + std::to_string(users) + " here)";
        }
        rows->add(std::make_unique<sq::gui::Button>(head,
                                                    [this, i] {
                                                        model_card_ = i;
                                                        model_next_ = 0;
                                                        model_dirty_ = true;
                                                    }))
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = 4.0F, .top = 6.0F, .right = 4.0F});
        rows->row();
        rows->add(quiet(address_line(e)))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = 12.0F, .right = 4.0F});
        rows->row();
    }
    rows->add(std::make_unique<sq::gui::Space>()).grow_y();
    auto list = std::make_unique<Scroller>(Scroller::Axis::y);
    static_cast<void>(list->set_content(std::move(rows)));
    auto page = std::make_unique<sq::gui::Table>();
    page->add(std::move(list)).fill().grow();
    page->row();
    if (model_card_ && *model_card_ < names.size()) {
        // The card, at the bottom: the address, what it is, where; Widget,
        // Code, Types, Close.
        const sq::gui::NameEntry& e = names[*model_card_];
        const std::size_t users = users_of(e.name).size();
        auto card = std::make_unique<sq::gui::Table>();
        const auto line_of = [&](std::unique_ptr<sq::gui::Widget> w) {
            card->add(std::move(w))
                .fill_x()
                .grow_x()
                .pad(sq::gui::Insets{.left = 8.0F, .right = 8.0F});
            card->row();
        };
        line_of(std::make_unique<sq::gui::Label>(e.name));
        line_of(quiet(address_line(e)));
        line_of(quiet(
            (users == 0 ? std::string("no widget here binds it")
                        : std::to_string(users) + " widget" + (users == 1 ? "" : "s") + " here") +
            (e.note.empty() ? "" : "  |  " + e.note)));
        if (types_for_ == e.name) {
            for (const std::string& t : types_) {
                line_of(std::make_unique<sq::gui::Label>(t));
            }
        }
        auto buttons = std::make_unique<sq::gui::Flow>();
        buttons->set_spacing(gap);
        const std::string name = e.name;
        auto widget = std::make_unique<sq::gui::Button>("Widget", [this, name] {
            // The next of this file's widgets using it, selected.
            const std::vector<std::size_t> found = users_of(name);
            if (!found.empty()) {
                const std::size_t node = found[model_next_++ % found.size()];
                choose(paths_[node]);
                close_drawer();
            }
        });
        widget->set_enabled(users > 0);
        static_cast<void>(buttons->add(std::move(widget)));
        static_cast<void>(buttons->add(std::make_unique<sq::gui::Button>("Code", [this, name] {
            if (!open_address_code(name)) {
                say("no C++ under sq_app/src names " + name, true);
            }
            close_drawer();
        })));
        const std::size_t card_index = *model_card_;
        static_cast<void>(
            buttons->add(std::make_unique<sq::gui::Button>("Types", [this, card_index] {
                if (card_index < book_.schema().names.size()) {
                    ask_types(book_.schema().names[card_index]);
                    model_dirty_ = true;
                }
            })));
        static_cast<void>(buttons->add(std::make_unique<sq::gui::Button>("Close", [this] {
            model_card_.reset();
            model_dirty_ = true;
        })));
        card->add(std::move(buttons)).fill_x().grow_x().pad(8.0F);
        page->add(std::move(card)).fill_x().grow_x();
    }
    static_cast<void>(model_page_->set_content(std::move(page)));
}

std::vector<std::size_t> EditorView::users_of(std::string_view address) const {
    std::vector<std::size_t> found;
    if (!layout_) {
        return found;
    }
    const Layout::Nodes nodes = layout_->nodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (layout_->text(nodes[i].bind_text) == address ||
            tap_address(layout_->text(nodes[i].tap)) == address) {
            found.push_back(i);
        }
    }
    return found;
}

void EditorView::open_code(std::string_view file, std::int64_t line) {
    if (workspace_.empty()) {
        return;
    }
    std::error_code error;
    const bool running = fs::exists(nvim_socket(workspace_), error);
    if (running) {
        const std::string go = "{\"workspace\": " + json_string(workspace_) +
                               ", \"file\": " + json_string(file) +
                               ", \"line\": " + std::to_string(line) + "}";
        static_cast<void>(stage_.telegraph().do_(addresses::go_to, std::string_view(go)));
    }
    // Code: the workspace's nvim, embedded (code_editor.cppm), started at
    // the file when it is not running.
    open_code_editor(stage_, workspace_, std::string(file), line);
}

bool EditorView::open_address_code(std::string_view address) {
    const auto at = address_code(address);
    if (!at) {
        return false;
    }
    open_code(at->first, at->second);
    return true;
}

std::optional<std::pair<std::string, std::int64_t>> EditorView::address_code(
    std::string_view address) const {
    // Where the C++ names it: "settings.sound", in quotes (a Key's name).
    const std::string quoted = "\"" + std::string(address) + "\"";
    const fs::path src = fs::path(workspace_) / "sq_app" / "src";
    std::error_code error;
    if (!fs::is_directory(src, error)) {
        return std::nullopt;
    }
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(src, error);
         !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        const std::string ext = it->path().extension().string();
        if (ext == ".cpp" || ext == ".cppm" || ext == ".hpp" || ext == ".h") {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);
    for (const fs::path& f : files) {
        std::ifstream in(f);
        std::string text;
        for (std::int64_t n = 1; std::getline(in, text); ++n) {
            if (text.find(quoted) != std::string::npos) {
                return std::pair{f.lexically_relative(workspace_).string(), n};
            }
        }
    }
    return std::nullopt;
}

void EditorView::ask_types(const sq::gui::NameEntry& entry) {
    types_for_ = entry.name;
    const auto at = address_code(entry.name);
    if (!at) {
        types_ = {"no C++ under sq_app/src names it: nothing to ask clangd"};
        return;
    }
    types_ = {"asking clangd (Code's neovim) ..."};
    const std::string request =
        "{\"workspace\": " + json_string(workspace_) + ", \"file\": " + json_string(at->first) +
        ", \"line\": " + std::to_string(at->second) + ", \"address\": " + json_string(entry.name) +
        ", \"element\": " + json_string(entry.list) + "}";
    static_cast<void>(stage_.telegraph().do_(addresses::describe, std::string_view(request)));
}

void EditorView::described(std::string_view json) {
    model_dirty_ = true;  // the card says what clangd did
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value() || text_of(parsed->find("address")) != types_for_) {
        return;
    }
    types_.clear();
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        types_.push_back(error);
        return;
    }
    const sq::data::JsonValue* answer = parsed->find("answer");
    if (answer == nullptr) {
        return;
    }
    if (const std::string error = text_of(answer->find("error")); !error.empty()) {
        types_.push_back(error);
        return;
    }
    // The hover's first line of code: the Key's type.
    const std::string hover = text_of(answer->find("hover"));
    for (std::size_t i = 0; i < hover.size();) {
        const std::size_t end = std::min(hover.find('\n', i), hover.size());
        std::string l = hover.substr(i, end - i);
        i = end + 1;
        if (!l.empty() && !l.starts_with("```") && !l.starts_with("---")) {
            types_.push_back(std::move(l));
            if (types_.size() >= 2) {
                break;
            }
        }
    }
    if (const sq::data::JsonValue* e = answer->find("element"); e != nullptr) {
        std::string head = "row: " + text_of(e->find("name"));
        std::int64_t size = 0;
        if (const sq::data::JsonValue* s = e->find("size")) {
            if (const auto* u = s->unsigned_integer_if()) {
                size = static_cast<std::int64_t>(*u);
            } else if (const auto* v = s->signed_integer_if()) {
                size = *v;
            }
        }
        if (size > 0) {
            head += std::format("  {} bytes  (100 rows: {} KB)", size, (size * 100 + 1023) / 1024);
        }
        types_.push_back(std::move(head));
        std::string fields;
        if (const sq::data::JsonValue* f = e->find("fields"); f != nullptr && f->array_if()) {
            for (const auto& field : *f->array_if()) {
                fields += (fields.empty() ? "" : " | ") + text_of(field.find("name")) + " " +
                          text_of(field.find("type"));
            }
        }
        if (!fields.empty()) {
            types_.push_back(std::move(fields));
        }
    }
    if (types_.empty()) {
        types_.push_back("clangd said nothing of it");
    }
}

}  // namespace sqide
