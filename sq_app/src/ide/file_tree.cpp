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

/// The most the tree is tall before it scrolls, in logical units.
constexpr float most_height = 520.0F;

/// Who asked for the new file (one dialog at a time).
FileTree::Open new_file_open;

void new_file_made(void* /*context*/, std::string_view path) noexcept {
    const FileTree::Open open = std::exchange(new_file_open, {});
    std::error_code error;
    if (open && std::filesystem::is_regular_file(path, error)) {  // not Cancel, nor a folder
        open(std::string(path));
    }
}

}  // namespace

std::vector<sq::FileKind> file_kinds() {
    return {
        {.name = "Module interface",
         .extension = ".cppm",
         .text = "export module {id};\n\nimport std;\n"},
        {.name = "Module partition",
         .extension = ".cppm",
         .text = "export module {folder}:{id};\n\nimport std;\n"},
        {.name = "Module implementation",
         .extension = ".cpp",
         .text = "module {id};\n\nimport std;\n"},
        {.name = "Program",
         .extension = ".cpp",
         .text = "import std;\n\nint\nmain()\n{\n    std::println(\"{name}\");\n    return 0;\n}\n"},
        {.name = "Header", .extension = ".hpp", .text = "#pragma once\n"},
        {.name = "Lua", .extension = ".lua"},
        {.name = "Markdown", .extension = ".md", .text = "# {name}\n"},
    };
}

void ask_new_file(sq::Stage& stage, std::string_view folder, FileTree::Open open) {
    sq::FileDialogOptions options;
    options.mode = sq::FileDialogMode::create;
    options.title = "New";
    options.folder = folder;
    options.kinds = file_kinds();
    options.places = {{.label = std::filesystem::path(folder).filename().string(),
                       .path = std::string(folder)}};
    options.chosen = &new_file_made;
    new_file_open = std::move(open);
    if (!sq::FileDialog::show(stage, std::move(options))) {
        new_file_open = {};
    }
}

FileTree::FileTree(sq::Stage& stage, std::string root, Open open, Moved moved)
    : stage_(stage), root_(std::move(root)), open_(std::move(open)), moved_(std::move(moved)) {
    follow_settings();
    make_view();
}

FileTree::~FileTree() {
    if (view_ != nullptr) {
        opened_folders.insert(view_->open_folders().begin(), view_->open_folders().end());
    }
}

void FileTree::make_view() {
    if (view_ != nullptr) {
        // The folders it had open, kept for the next (and for the process).
        std::erase_if(opened_folders, [this](const std::string& f) {
            return f.starts_with(root_) && !view_->open_folders().contains(f);
        });
        opened_folders.insert(view_->open_folders().begin(), view_->open_folders().end());
        static_cast<void>(remove_actor(*view_));
        view_ = nullptr;
    }
    sq::FilesViewOptions options;
    options.root = root_;
    options.skipped = {"build"};
    options.compact = compact_;
    options.stage = &stage_;
    options.acts = true;
    options.kinds = file_kinds();
    for (const std::string& folder : opened_folders) {
        if (folder.starts_with(root_)) {
            options.open.push_back(folder);
        }
    }
    auto view = std::make_unique<sq::FilesView>(std::move(options));
    view->set_on_open(&FileTree::opened, this);
    view->set_on_made(&FileTree::opened, this);  // a new file opens in its tab
    view->set_on_moved(&FileTree::moved, this);
    view_ = &static_cast<sq::FilesView&>(add_actor(std::move(view)));
    invalidate_layout();
}

sq::gui::Size FileTree::preferred_size(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    const sq::gui::Size rows = view_->preferred_size(painter, skin);
    return {rows.width, std::min(rows.height, most_height)};
}

void FileTree::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    view_->set_bounds(0.0F, 0.0F, width(), height());
    view_->invalidate_layout();
    view_->validate_layout(painter, skin);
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
    if (remake_) {
        remake_ = false;
        make_view();
    }
    sq::gui::Widget::act(delta_seconds);
}

void FileTree::opened(void* context, sq::FilesView& /*view*/, std::string_view path) noexcept {
    auto& self = *static_cast<FileTree*>(context);
    if (self.open_) {
        const Open open = self.open_;  // it may close the drawer, and this with it
        open(std::string(path));
    }
}

void FileTree::moved(void* context, sq::FilesView& /*view*/, std::string_view from,
                     std::string_view to) noexcept {
    auto& self = *static_cast<FileTree*>(context);
    if (self.moved_) {
        self.moved_(std::string(from), std::string(to));
    }
}

}  // namespace sqide
