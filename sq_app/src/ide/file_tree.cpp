// sqIDE: the open workspace's files, in Code's left drawer (file_tree.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.dialogs;
import std;

namespace sqide {

namespace {

/// Folders a person does not edit in: the build's output, version control's.
[[nodiscard]] bool skipped(const std::string& name) {
    return name.empty() || name.front() == '.' || name == "build";
}

/// The icon for a file's type, by its extension; a folder's, open or shut.
[[nodiscard]] std::string_view icon_name(const std::filesystem::path& path, bool folder,
                                         bool open) {
    if (folder) {
        return open ? "md-folder_open" : "md-folder";
    }
    const std::string ext = path.extension().string();
    if (ext == ".cpp" || ext == ".cppm" || ext == ".hpp" || ext == ".cc" || ext == ".h") {
        return "md-language_cpp";
    }
    if (ext == ".c") {
        return "md-language_c";
    }
    if (ext == ".json") {
        return "md-code_json";
    }
    if (ext == ".lua") {
        return "md-language_lua";
    }
    if (ext == ".md") {
        return "md-language_markdown";
    }
    if (ext == ".py") {
        return "md-language_python";
    }
    if (ext == ".java" || ext == ".kt") {
        return "md-language_java";
    }
    if (ext == ".xml") {
        return "md-xml";
    }
    if (ext == ".png" || ext == ".jpg" || ext == ".webp" || ext == ".svg") {
        return "md-file_image";
    }
    if (ext == ".mk" || ext == ".toml" || ext == ".yml" || ext == ".yaml" || ext == ".ini") {
        return "md-cog";
    }
    return "md-file_document_outline";
}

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
/// How far a level is indented, in logical units.
constexpr float indent = 16.0F;

}  // namespace

FileTree::FileTree(sq::Stage& stage, std::string root, Open open, Moved moved)
    : stage_(stage), root_(std::move(root)), open_(std::move(open)), moved_(std::move(moved)) {
    scroller_ = &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
    fill();
}

FileTree::~FileTree() {
    if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
        if (sheet_ != nullptr) {
            popups->close(*sheet_);
        }
        if (menu_ != nullptr) {
            popups->close(*menu_);
        }
    }
}

sq::gui::Size FileTree::preferred_size(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    const sq::gui::Size rows = scroller_->preferred_size(painter, skin);
    return {rows.width, std::min(rows.height, most_height)};
}

void FileTree::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    scroller_->set_bounds(0.0F, 0.0F, width(), height());
    scroller_->invalidate_layout();
    scroller_->validate_layout(painter, skin);
}

void FileTree::act(double delta_seconds) {
    if (seen_changes_ != folders_changed) {
        seen_changes_ = folders_changed;
        said_ = import_said;
        dirty_ = true;
    }
    if (chosen_ != sq::gui::ContextMenu::none) {
        const std::uint32_t id = chosen_;
        chosen_ = sq::gui::ContextMenu::none;
        choose(id);
    }
    if (dirty_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void FileTree::fill() {
    dirty_ = false;
    auto rows = std::make_unique<sq::gui::Table>();
    if (!said_.empty()) {
        auto label = std::make_unique<sq::gui::Label>(said_);
        label->set_muted(true);
        label->set_overflow(sq::gui::TextOverflow::wrap);
        rows->add(std::move(label)).fill_x().grow_x().pad(4.0F);
        rows->row();
    }
    // The workspace itself, first: held, what to do in it (a new file at its root).
    const std::string root = root_;
    rows->add(std::make_unique<Held<sq::gui::Button>>(
                  [this, root](float x, float y) { ask(root, true, x, y); },
                  std::filesystem::path(root_).filename().string() + "/"))
        .align(sq::gui::Alignment::start)
        .pad(2.0F);
    rows->row();
    add_rows(*rows, root_, 1);
    static_cast<void>(scroller_->set_content(std::move(rows)));
    invalidate_layout();
}

void FileTree::add_rows(sq::gui::Table& rows, const std::string& folder, int depth) {
    std::vector<std::filesystem::directory_entry> entries;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        if (!skipped(entry.path().filename().string())) {
            entries.push_back(entry);
        }
    }
    // Folders first, then files, each by name.
    std::ranges::sort(entries, [](const auto& a, const auto& b) {
        std::error_code e;
        const bool a_dir = a.is_directory(e);
        const bool b_dir = b.is_directory(e);
        return a_dir != b_dir ? a_dir : a.path().filename() < b.path().filename();
    });
    for (const auto& entry : entries) {
        std::error_code e;
        const bool folder_row = entry.is_directory(e);
        const std::string path = entry.path().string();
        const bool open = folder_row && opened_folders.contains(path);
        auto row = std::make_unique<Held<sq::gui::Button>>(
            [this, path, folder_row](float x, float y) { ask(path, folder_row, x, y); },
            entry.path().filename().string(),
            [this, path, folder_row] {
                if (folder_row) {
                    // Opened or shut: the rows made again next frame.
                    if (!opened_folders.erase(path)) {
                        opened_folders.insert(path);
                    }
                    dirty_ = true;
                } else if (open_) {
                    open_(path);
                }
            });
        if (sq::gui::DrawablePtr icon =
                icon_for(&stage_, icon_name(entry.path(), folder_row, open))) {
            row->set_icon(std::move(icon));
        }
        rows.add(std::move(row))
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = indent * static_cast<float>(depth),
                                 .top = 1.0F,
                                 .right = 2.0F,
                                 .bottom = 1.0F});
        rows.row();
        if (open) {
            add_rows(rows, path, depth + 1);
        }
    }
}

void FileTree::show_sheet(std::unique_ptr<sq::gui::Table> body) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr) {
        return;
    }
    if (sheet_ != nullptr) {
        popups->close(*sheet_);
    }
    sheet_ = popups->open(
        *this, std::make_unique<Sheet>(std::move(body)), sq::gui::root_bounds(*this),
        sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { *static_cast<sq::gui::Widget**>(context) = nullptr; },
        &sheet_);
}

std::function<void()> FileTree::closing(std::function<void()> then) {
    // Closing the sheet frees the button: what it does is copied out first.
    sq::gui::Widget** sheet = &sheet_;
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    return [popups, sheet, then = std::move(then)] {
        const std::function<void()> act = then;
        if (popups != nullptr && *sheet != nullptr) {
            popups->close(**sheet);
        }
        if (act) {
            act();
        }
    };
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
                         if (std::filesystem::exists(made, error)) {
                             said_ = name + " is there already";
                         } else {
                             std::ofstream out(made);
                             said_ = out ? std::string() : made.string() + " cannot be made";
                         }
                         opened_folders.insert(where);
                         dirty_ = true;
                         if (said_.empty() && open_) {
                             open_(made.string());
                         }
                     });
            break;
        case new_folder:
            ask_name("New folder in " + std::filesystem::path(where).filename().string(), {},
                     [this, where](const std::string& name) {
                         std::error_code error;
                         std::filesystem::create_directory(std::filesystem::path(where) / name,
                                                           error);
                         said_ = error ? name + ": " + error.message() : std::string();
                         opened_folders.insert(where);
                         dirty_ = true;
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
                             said_ = name + " is there already";
                         } else {
                             std::filesystem::rename(path, to, error);
                             said_ = error ? name + ": " + error.message() : std::string();
                             if (!error && moved_) {
                                 moved_(path, to.string());
                             }
                         }
                         dirty_ = true;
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
            said_ = error ? path + ": " + error.message() : std::string();
            if (!error && moved_) {
                moved_(path, {});
            }
            dirty_ = true;
            break;
        }
        default:
            break;
    }
}

void FileTree::ask_name(std::string title, std::string start,
                        std::function<void(const std::string& name)> then) {
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>(std::move(title)))
        .fill_x()
        .grow_x()
        .align(sq::gui::Alignment::start);
    body->row();
    auto field = std::make_unique<sq::gui::TextField>(std::move(start));
    sq::gui::TextField* typed = field.get();
    body->add(std::move(field)).fill_x().grow_x().pad(4.0F);
    body->row();
    const auto done = [typed, then] {
        // A name, not a path: no '/', not "." or "..".
        const std::string name = typed->text();
        if (!name.empty() && name.find('/') == std::string::npos && name != "." && name != "..") {
            return std::function<void()>([then, name] { then(name); });
        }
        return std::function<void()>();
    };
    auto buttons = std::make_unique<sq::gui::Table>();
    sq::gui::Widget** sheet = &sheet_;
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    buttons
        ->add(std::make_unique<sq::gui::Button>("OK",
                                                [popups, sheet, done] {
                                                    const std::function<void()> act = done();
                                                    if (popups != nullptr && *sheet != nullptr) {
                                                        popups->close(**sheet);
                                                    }
                                                    if (act) {
                                                        act();
                                                    }
                                                }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    buttons->add(std::make_unique<sq::gui::Button>("Cancel", closing({})))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x();
    show_sheet(std::move(body));
    static_cast<void>(stage_.focus(*typed));
}

}  // namespace sqide
