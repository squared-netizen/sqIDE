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

/// ls -l's permissions: the type ('d', 'l' or '-'), then rwx for owner, group and others.
[[nodiscard]] std::string mode_text(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::file_status link = std::filesystem::symlink_status(path, error);
    const std::filesystem::perms perms = link.permissions();
    std::string text;
    text += std::filesystem::is_symlink(link)     ? 'l'
            : std::filesystem::is_directory(link) ? 'd'
                                                  : '-';
    using P = std::filesystem::perms;
    constexpr std::array<std::pair<P, char>, 9> bits{{{P::owner_read, 'r'},
                                                      {P::owner_write, 'w'},
                                                      {P::owner_exec, 'x'},
                                                      {P::group_read, 'r'},
                                                      {P::group_write, 'w'},
                                                      {P::group_exec, 'x'},
                                                      {P::others_read, 'r'},
                                                      {P::others_write, 'w'},
                                                      {P::others_exec, 'x'}}};
    for (const auto& [bit, letter] : bits) {
        text += (perms & bit) != P::none ? letter : '-';
    }
    return text;
}

/// A size as people read it: "512 B", "1.2 KB", "34 MB".
[[nodiscard]] std::string size_text(std::uintmax_t bytes) {
    if (bytes < 1024) {
        return std::format("{} B", bytes);
    }
    constexpr std::array units{"KB", "MB", "GB", "TB"};
    double size = static_cast<double>(bytes);
    std::size_t unit = 0;
    for (size /= 1024.0; size >= 1024.0 && unit + 1 < units.size(); size /= 1024.0) {
        ++unit;
    }
    return size < 10.0 ? std::format("{:.1f} {}", size, units[unit])
                       : std::format("{:.0f} {}", size, units[unit]);
}

/// When `path` last changed, in local time: "Dec 16 10:04" this year, "Dec 16 2025" before.
[[nodiscard]] std::string changed_text(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::file_time_type changed = std::filesystem::last_write_time(path, error);
    if (error) {
        return {};
    }
    const std::time_t at = std::chrono::system_clock::to_time_t(
        std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            std::chrono::file_clock::to_sys(changed)));
    const std::time_t now = std::time(nullptr);
    // Code's UI thread alone reads the time here: localtime's one buffer, copied at once.
    const std::tm* local = std::localtime(&now);
    if (local == nullptr) {
        return {};
    }
    const std::tm today = *local;
    local = std::localtime(&at);
    if (local == nullptr) {
        return {};
    }
    const std::tm when = *local;
    std::array<char, 32> text{};
    const std::size_t length =
        std::strftime(text.data(), text.size(),
                      when.tm_year == today.tm_year ? "%b %e %H:%M" : "%b %e %Y", &when);
    return {text.data(), length};
}

/// ls -l's line for `path`: permissions, size (a folder's: how many it holds), when it changed.
[[nodiscard]] std::string listing(const std::filesystem::directory_entry& entry, bool folder) {
    std::error_code error;
    std::string text = mode_text(entry.path()) + "  ";
    if (folder) {
        std::size_t count = 0;
        for (auto it = std::filesystem::directory_iterator(entry.path(), error);
             !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
            ++count;
        }
        text += std::format("{} item{}", count, count == 1 ? "" : "s");
    } else {
        text += size_text(entry.file_size(error));
    }
    if (const std::string changed = changed_text(entry.path()); !changed.empty()) {
        text += "  " + changed;
    }
    return text;
}

/// What the i shows: the full path, the type from the first bytes (read
/// now, and only these), the magic number and the extension.
[[nodiscard]] std::vector<std::string> about(const std::filesystem::path& path, bool folder) {
    std::vector<std::string> lines{"Path: " + path.string()};
    if (folder) {
        lines.emplace_back("Type: folder");
        return lines;
    }
    std::array<std::byte, sq::files::sniff_length> head{};
    std::size_t read = 0;
    if (std::ifstream in(path, std::ios::binary); in) {
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        read = static_cast<std::size_t>(in.gcount());
    } else {
        lines.emplace_back("Type: cannot be read");
        return lines;
    }
    const std::span<const std::byte> bytes(head.data(), read);
    const sq::files::Sniffed found = sq::files::sniff(bytes);
    lines.push_back(std::format("Type: {} ({})", found.kind, found.mime));
    if (read != 0) {
        lines.push_back("Magic: " + sq::files::magic_hex(bytes));
    }
    const std::string extension = path.extension().string();
    lines.push_back("Extension: " + (extension.empty() ? std::string("none") : extension));
    return lines;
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
    follow_settings();
    fill();
}

FileTree::~FileTree() {
    if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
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
        dirty_ = true;
    }
}

void FileTree::act(double delta_seconds) {
    follow_settings();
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
        rows.add(card(entry, folder_row, open))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = indent * static_cast<float>(depth),
                                 .top = 2.0F,
                                 .right = 4.0F,
                                 .bottom = 2.0F});
        rows.row();
        if (open) {
            add_rows(rows, path, depth + 1);
        }
    }
}

std::unique_ptr<sq::gui::Button> FileTree::small(std::string_view icon, std::function<void()> tap) {
    auto button = std::make_unique<sq::gui::Button>(std::string(), std::move(tap));
    button->set_style("plain");
    if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
        button->set_icon(std::move(drawn));
    }
    return button;
}

std::unique_ptr<sq::gui::Widget> FileTree::card(const std::filesystem::directory_entry& entry,
                                                bool folder, bool open) {
    const std::string path = entry.path().string();
    const bool expanded = !folder && expanded_ == path;
    auto body = std::make_unique<sq::gui::Table>();
    // Top: the name (a folder's tap opens or shuts it; a file's grows its
    // buttons, then opens it), the i at the right.
    auto name = std::make_unique<Held<sq::gui::Button>>(
        [this, path, folder](float x, float y) { ask(path, folder, x, y); },
        entry.path().filename().string() + (folder ? "/" : ""),
        [this, path, folder] {
            if (folder) {
                // Opened or shut: the cards made again next frame.
                if (!opened_folders.erase(path)) {
                    opened_folders.insert(path);
                }
            } else if (expanded_ == path) {
                if (open_) {
                    open_(path);
                }
                return;
            } else {
                expanded_ = path;
            }
            dirty_ = true;
        });
    name->set_style("plain");
    if (sq::gui::DrawablePtr icon = icon_for(&stage_, icon_name(entry.path(), folder, open))) {
        name->set_icon(std::move(icon));
    }
    body->add(std::move(name)).align(sq::gui::Alignment::start).grow_x();
    const bool shown = !compact_ || expanded || info_ == path;
    if (shown) {
        body->add(small("md-information_outline",
                        [this, path] {
                            info_ = info_ == path ? std::string() : path;
                            dirty_ = true;
                        }))
            .align(sq::gui::Alignment::end);
    }
    body->row();
    // Under it: ls -l's line, then what the i says, when open.
    const auto quiet = [&body](std::string text) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(true);
        label->set_overflow(sq::gui::TextOverflow::wrap);
        body->add(std::move(label))
            .column_span(2)
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = 12.0F, .top = 0.0F, .right = 8.0F, .bottom = 2.0F});
        body->row();
    };
    if (shown) {
        quiet(listing(entry, folder));
    }
    if (info_ == path) {
        for (std::string& line : about(entry.path(), folder)) {
            quiet(std::move(line));
        }
    }
    // A file tapped: its buttons, bottom right.
    if (expanded) {
        auto buttons = std::make_unique<sq::gui::Table>();
        buttons->add(small("md-open_in_app", [this, path] {
            if (open_) {
                open_(path);
            }
        }));
        buttons->add(small("md-content_copy", [this, path] {
            if (sq::app::ClipboardService* clip = stage_.clipboard()) {
                clip->set_text(path);
            }
        }));
        buttons->add(small("md-rename_box", [this, path] {
            held_path_ = path;
            held_folder_ = false;
            chosen_ = rename_it;  // done in act, as the menu's choices are
            request_frame();
        }));
        auto more = std::make_unique<Held<sq::gui::Button>>(
            [this, path](float x, float y) { ask(path, false, x, y); }, std::string());
        more->set_style("plain");
        if (sq::gui::DrawablePtr icon = icon_for(&stage_, "md-dots_vertical")) {
            more->set_icon(std::move(icon));
        }
        Held<sq::gui::Button>* more_at = more.get();
        more->set_on_click([this, path, more_at] {
            const sq::gui::Rectangle at = sq::gui::root_bounds(*more_at);
            ask(path, false, at.x + (at.width / 2.0F), at.y + (at.height / 2.0F));
        });
        buttons->add(std::move(more));
        body->add(std::move(buttons)).column_span(2).align(sq::gui::Alignment::end);
        body->row();
    }
    auto card = std::make_unique<sq::gui::Stack>();
    card->add(std::make_unique<sq::gui::Panel>("raised"));
    card->add(std::move(body));
    return card;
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
