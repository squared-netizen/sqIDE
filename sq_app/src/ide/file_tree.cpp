// sqIDE: the open workspace's files, in Code's left drawer (file_tree.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.dialogs;
import std;

namespace sqide {

namespace {

/// The folders opened, the process's: kept while the drawer is made again.
std::set<std::string> opened_folders;

/// Import: the folder a chosen file is copied into (the file dialog answers
/// later, the tree perhaps made again since), and what came of it.
std::string import_into;
std::string import_said;
/// Moves on when something changed the folders from outside a tree's own taps.
std::uint64_t folders_changed = 0;

void imported(void* /*context*/, std::string_view path) noexcept {
    if (path.empty() || import_into.empty()) {
        return;  // cancelled
    }
    const std::filesystem::path from(path);
    const std::filesystem::path to = std::filesystem::path(import_into) / from.filename();
    std::error_code error;
    if (std::filesystem::exists(to, error)) {
        import_said = to.filename().string() + " is there already";
    } else {
        std::filesystem::copy_file(from, to, error);
        import_said = error ? to.filename().string() + ": " + error.message() : std::string();
    }
    opened_folders.insert(import_into);
    ++folders_changed;
}

/// The most the tree is tall before it scrolls, in logical units.
constexpr float most_height = 520.0F;

/// A chosen card's buttons: a file's, then a folder's (More… is the menu).
const std::vector<std::string> file_buttons{"Open", "Copy path", "Rename", "More\u2026"};
const std::vector<std::string> folder_buttons{"New file", "New folder", "Import\u2026",
                                              "More\u2026"};

sq::gui::DrawablePtr stage_icon(void* stage, std::string_view name) {
    return static_cast<sq::Stage*>(stage)->icon_named(name);
}

}  // namespace

FileTree::FileTree(sq::Stage& stage, std::string root, Open open, Moved moved)
    : stage_(stage), root_(std::move(root)), open_(std::move(open)), moved_(std::move(moved)) {
    auto column = std::make_unique<sq::gui::LinearLayout>(sq::gui::Direction::vertical);
    column->set_padding(0.0F);
    column->set_spacing(4.0F);
    column_ = column.get();
    // The workspace itself, first: held (or tapped), what to do in it.
    const std::string at = root_;
    auto own = std::make_unique<Held<sq::gui::Button>>(
        [this, at](float x, float y) { ask(at, true, x, y); },
        std::filesystem::path(root_).filename().string() + "/");
    Held<sq::gui::Button>* own_at = own.get();
    own->set_on_click([this, at, own_at] {
        const sq::gui::Rectangle b = sq::gui::root_bounds(*own_at);
        ask(at, true, b.x + (b.width / 2.0F), b.y + (b.height / 2.0F));
    });
    static_cast<void>(column->add(std::move(own)));
    static_cast<void>(add_actor(std::move(column)));
    follow_settings();
    make_view();
}

FileTree::~FileTree() {
    if (view_ != nullptr) {
        opened_folders.insert(view_->open_folders().begin(), view_->open_folders().end());
    }
    if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
        if (menu_ != nullptr) {
            popups->close(*menu_);
        }
    }
}

void FileTree::make_view() {
    if (view_ != nullptr) {
        // The folders it had open, kept for the next (and for the process).
        std::erase_if(opened_folders, [this](const std::string& f) {
            return f.starts_with(root_) && !view_->open_folders().contains(f);
        });
        opened_folders.insert(view_->open_folders().begin(), view_->open_folders().end());
        static_cast<void>(column_->remove_actor(*view_));
        view_ = nullptr;
    }
    sq::FilesViewOptions options;
    options.root = root_;
    options.skipped = {"build"};
    options.compact = compact_;
    options.file_actions = file_buttons;
    options.folder_actions = folder_buttons;
    options.icons = &stage_icon;
    options.icons_context = &stage_;
    for (const std::string& folder : opened_folders) {
        if (folder.starts_with(root_)) {
            options.open.push_back(folder);
        }
    }
    auto view = std::make_unique<sq::FilesView>(std::move(options));
    view->set_on_action(&FileTree::action, this);
    view->set_on_open(&FileTree::opened, this);
    view_ = view.get();
    static_cast<void>(column_->add(std::move(view), 1.0F));
    if (!reveal_.empty()) {
        view_->reveal(reveal_);
        reveal_.clear();
    }
    invalidate_layout();
}

void FileTree::say(std::string said) {
    if (view_ != nullptr) {
        view_->search().set_hint(said);  // empty: the bar's own hint again
    }
}

sq::gui::Size FileTree::preferred_size(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    const sq::gui::Size rows = column_->preferred_size(painter, skin);
    return {rows.width, std::min(rows.height, most_height)};
}

void FileTree::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    column_->set_bounds(0.0F, 0.0F, width(), height());
    column_->invalidate_layout();
    column_->validate_layout(painter, skin);
}

void FileTree::follow_settings() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    const std::uint64_t generation = kept != nullptr ? kept->generation() : 0;
    if (generation == settings_generation_) {
        return;
    }
    settings_generation_ = generation;
    const bool compact = code_files_compact.get_bool(kept);
    if (compact != compact_) {
        compact_ = compact;
        remake_ = view_ != nullptr;
    }
}

void FileTree::act(double delta_seconds) {
    follow_settings();
    if (seen_changes_ != folders_changed) {
        seen_changes_ = folders_changed;
        say(import_said);
        if (view_ != nullptr) {
            view_->refresh();
        }
    }
    if (chosen_ != sq::gui::ContextMenu::none) {
        const std::uint32_t id = chosen_;
        chosen_ = sq::gui::ContextMenu::none;
        choose(id);
    }
    if (remake_) {
        remake_ = false;
        make_view();
    }
    sq::gui::Widget::act(delta_seconds);
}

void FileTree::opened(void* context, sq::FilesView& /*view*/, std::string_view path) noexcept {
    auto& self = *static_cast<FileTree*>(context);
    if (self.open_) {
        self.open_(std::string(path));
    }
}

void FileTree::action(void* context, sq::FilesView& view, std::string_view path,
                      std::size_t index) noexcept {
    auto& self = *static_cast<FileTree*>(context);
    const bool folder = view.chosen_folder();
    self.held_path_ = std::string(path);
    self.held_folder_ = folder;
    if (index + 1 == (folder ? folder_buttons : file_buttons).size()) {
        // More…: the menu, where the card is.
        if (const sq::gui::Card* card = view.card_of(path)) {
            const sq::gui::Rectangle at = sq::gui::root_bounds(*card);
            self.ask(self.held_path_, folder, at.x + (at.width / 2.0F), at.y + (at.height / 2.0F));
        }
        return;
    }
    static constexpr std::array<std::uint32_t, 3> files{std::uint32_t{0}, copy_path, rename_it};
    static constexpr std::array<std::uint32_t, 3> folders{new_file, new_folder, import_file};
    if (!folder && index == 0) {
        if (self.open_) {
            self.open_(self.held_path_);
        }
        return;
    }
    const auto ids = folder ? folders : files;
    self.held_x_ = 0.0F;
    self.held_y_ = 0.0F;
    self.chosen_ = ids.at(index);  // done in act, as the menu's choices are
    self.request_frame();
}

void FileTree::ask(const std::string& path, bool folder, float root_x, float root_y) {
    const sq::gui::Rectangle at = sq::gui::root_bounds(*this);
    held_path_ = path;
    held_folder_ = folder;
    held_x_ = root_x - at.x;
    held_y_ = root_y - at.y;
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(std::filesystem::path(path).filename().string() + (folder ? "/" : ""));
    // New things go in a folder held, or beside a file held.
    menu->add(new_file, "New file", {}, {}, 'n');
    menu->add(new_folder, "New folder", {}, {}, 'f');
    menu->add(import_file, "Import…", {}, {}, 'i');
    menu->add_separator();
    menu->add(copy_path, "Copy path", {}, {}, 'c');
    if (path != root_) {
        menu->add(rename_it, "Rename", {}, {}, 'r');
        menu->add_separator();
        menu->add(delete_it, "Delete", {}, {.danger = true}, 'd');
    }
    open_menu(std::move(menu));
}

void FileTree::open_menu(std::unique_ptr<sq::gui::ContextMenu> menu) {
    if (menu_ != nullptr) {
        menu_->close();  // from act, never a tap: gone at once
    }
    menu->set_on_choose(&FileTree::chosen, this);
    menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, held_x_, held_y_,
        [](void* context) noexcept { static_cast<FileTree*>(context)->menu_ = nullptr; }, this);
}

void FileTree::chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<FileTree*>(context);
    self.chosen_ = id;
    self.request_frame();
}

void FileTree::choose(std::uint32_t id) {
    const std::string path = held_path_;
    const bool folder = held_folder_;
    const std::string where = folder ? path : std::filesystem::path(path).parent_path().string();
    switch (id) {
        case new_file:
            ask_name("New file in " + std::filesystem::path(where).filename().string(), {},
                     [this, where](const std::string& name) {
                         const std::filesystem::path made = std::filesystem::path(where) / name;
                         std::error_code error;
                         std::string said;
                         if (std::filesystem::exists(made, error)) {
                             said = name + " is there already";
                         } else {
                             std::ofstream out(made);
                             said = out ? std::string() : made.string() + " cannot be made";
                         }
                         say(said);
                         // Read again where it was, and the new one shown and chosen.
                         view_->refresh();
                         view_->reveal(made.string());
                         if (said.empty() && open_) {
                             open_(made.string());
                         }
                     });
            break;
        case new_folder:
            ask_name("New folder in " + std::filesystem::path(where).filename().string(), {},
                     [this, where](const std::string& name) {
                         std::error_code error;
                         const std::filesystem::path made = std::filesystem::path(where) / name;
                         std::filesystem::create_directory(made, error);
                         say(error ? name + ": " + error.message() : std::string());
                         // Read again where it was, and the new one shown and chosen.
                         view_->refresh();
                         view_->reveal(made.string());
                     });
            break;
        case import_file: {
            // A file from anywhere the app may read (Downloads, shared
            // storage), copied into this folder.
            import_into = where;
            sq::FileDialogOptions options;
            options.mode = sq::FileDialogMode::open;
            options.title = "Import into " + std::filesystem::path(where).filename().string();
            options.folder = sq::FileDialog::shared_folder(stage_);
            options.chosen = &imported;
            static_cast<void>(sq::FileDialog::show(stage_, std::move(options)));
            break;
        }
        case copy_path:
            if (sq::app::ClipboardService* clip = stage_.clipboard()) {
                clip->set_text(path);
            }
            break;
        case rename_it:
            ask_name("Rename", std::filesystem::path(path).filename().string(),
                     [this, path](const std::string& name) {
                         const std::filesystem::path to =
                             std::filesystem::path(path).parent_path() / name;
                         std::error_code error;
                         if (std::filesystem::exists(to, error)) {
                             say(name + " is there already");
                         } else {
                             std::filesystem::rename(path, to, error);
                             say(error ? name + ": " + error.message() : std::string());
                             if (!error && moved_) {
                                 moved_(path, to.string());
                             }
                             view_->reveal(to.string());
                         }
                         view_->refresh();
                     });
            break;
        case delete_it: {
            // Asked once more, where it was held: Delete alone, a tap away keeps it.
            auto confirm = std::make_unique<sq::gui::ContextMenu>();
            confirm->set_title("Delete " + std::filesystem::path(path).filename().string() +
                               (folder ? "/ and everything in it?" : "?"));
            confirm->add(delete_now, "Delete", {}, {.danger = true}, 'd');
            open_menu(std::move(confirm));
            break;
        }
        case delete_now: {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            say(error ? path + ": " + error.message() : std::string());
            if (!error && moved_) {
                moved_(path, {});
            }
            view_->refresh();
            break;
        }
        default:
            break;
    }
}

void FileTree::ask_name(std::string title, std::string start,
                        std::function<void(const std::string& name)> then) {
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title(title);
    sheet->body()
        .add(std::make_unique<sq::gui::TextField>(std::move(start)))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    sheet->add_action(0, "OK");
    sheet->add_close("Cancel");
    sheet->set_on_run(&FileTree::named, this);
    name_then_ = std::move(then);
    static_cast<void>(sheets_.open(std::move(sheet), *this));  // the last one closes
}

void FileTree::named(void* context, sq::gui::Sheet& sheet, std::uint32_t /*id*/) {
    auto& self = *static_cast<FileTree*>(context);
    // A name, not a path: no '/', not "." or "..".
    const std::string name = sheet.field() != nullptr ? sheet.field()->text() : std::string();
    if (name.empty() || name.find('/') != std::string::npos || name == "." || name == ".." ||
        !self.name_then_) {
        return;
    }
    const std::function<void(const std::string&)> then = self.name_then_;  // it may ask again
    then(name);
}

}  // namespace sqide
