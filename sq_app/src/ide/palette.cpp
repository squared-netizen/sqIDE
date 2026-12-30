// sqIDE: the GUI editor's palette (palette.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.data;
import sqgui.edit;
import std;

namespace sqide {

namespace {

namespace fs = std::filesystem;

/// squared's own widgets: every node type a layout has but `custom`, which is
/// the app's.
[[nodiscard]] std::vector<PaletteEntry> built_in() {
    const auto entry = [](std::string_view group, std::string_view type, std::string_view label,
                          std::string_view icon, std::string_view json,
                          std::string_view note = {}) {
        PaletteEntry e;
        e.name = type;
        e.label = label;
        e.icon = icon;
        e.group = group;
        e.json = json;
        e.note = note;
        return e;
    };
    return {
        entry("Show", "label", "Label", "md-format_text",
              R"({"type": "label", "text": "Label"})"),
        entry("Show", "selectable_text", "Text", "md-text_long",
              R"({"type": "selectable_text", "text": "Words a finger can select and copy"})"),
        entry("Show", "image", "Image", "md-image_outline",
              R"({"type": "image", "text": "white"})"),
        entry("Show", "progress_bar", "Progress", "md-dots_horizontal",
              R"({"type": "progress_bar"})"),
        entry("Show", "separator", "Line", "md-minus",
              R"({"type": "separator"})"),
        entry("Show", "help", "Help", "md-help_circle_outline",
              R"({"type": "help", "text": "What this does."})"),
        entry("Press", "button", "Button", "md-gesture_tap_button",
              R"({"type": "button", "text": "Button"})"),
        entry("Press", "toggle", "Toggle", "md-toggle_switch_outline",
              R"({"type": "toggle", "text": "Toggle"})"),
        entry("Press", "check_box", "Check", "md-checkbox_marked",
              R"({"type": "check_box", "text": "Check"})"),
        entry("Press", "radio", "Radio", "md-radiobox_marked",
              R"({"type": "radio", "items": ["One", "Two"]})"),
        entry("Press", "choice", "Choice", "md-form_dropdown",
              R"({"type": "choice", "items": ["One", "Two"]})"),
        entry("Press", "slider", "Slider", "md-tune_variant",
              R"({"type": "slider"})"),
        entry("Press", "number_field", "Number", "md-plus_minus_variant",
              R"({"type": "number_field", "min": 0, "max": 100, "step": 1})"),
        entry("Press", "card", "Card", "md-card_text_outline",
              R"({"type": "card", "text": "Title", "items": ["A line under it"]})"),
        entry("Press", "swipe_key", "Swipe key", "md-gesture_swipe",
              R"({"type": "swipe_key", "text": "Key", "n": "up", "s": "down"})",
              "A tap and up to eight swipes"),
        entry("Press", "joystick", "Joystick", "md-gamepad_circle_outline",
              R"({"type": "joystick"})",
              "Where a thumb holds it, as a vec2"),
        entry("Press", "track_pad", "Track pad", "md-gesture_tap_hold",
              R"({"type": "track_pad"})",
              "How far a finger moved on it, as a vec2"),
        entry("Type", "text_field", "Field", "md-form_textbox",
              R"({"type": "text_field"})"),
        entry("Type", "text_area", "Text area", "md-form_textarea",
              R"({"type": "text_area"})"),
        entry("Type", "search_bar", "Search", "md-magnify",
              R"({"type": "search_bar", "text": "Search"})"),
        entry("Arrange", "table", "Table", "md-table",
              R"({"type": "table", "rows": [[{"type": "label", "text": "Cell"}]]})"),
        entry("Arrange", "flow", "Flow", "md-wrap",
              R"({"type": "flow", "nodes": [{"type": "label", "text": "One"}, {"type": "label", "text": "Two"}]})"),
        entry("Arrange", "stack", "Layers", "md-layers_outline",
              R"({"type": "stack", "nodes": [{"type": "table", "rows": [[{"type": "space", "grow": true}]]}]})",
              "One over another: a game under its controls"),
        entry("Arrange", "scroll", "Scroll", "md-unfold_more_horizontal",
              R"({"type": "scroll", "node": {"type": "table", "rows": [[{"type": "space"}]]}})"),
        entry("Arrange", "list", "List", "md-format_list_bulleted",
              R"()",
              "Rows of one of the model's lists (names.json); without one it cannot be shown"),
        entry("Arrange", "tabs", "Tabs", "md-tab",
              R"({"type": "tabs", "items": ["One", "Two"], "nodes": [{"type": "label", "text": "First page"}, {"type": "label", "text": "Second page"}]})"),
        entry("Arrange", "drawer", "Drawer", "md-dock_left",
              R"({"type": "drawer", "node": {"type": "table", "rows": [[{"type": "label", "text": "In the drawer"}]]}})",
              "Over a screen: put it in Layers, above the screen's own layer"),
        entry("Arrange", "tree", "Tree", "md-file_tree_outline",
              R"({"type": "tree", "name": "files"})",
              "Rows that open and shut; the app gives them (Stage::tree)"),
        entry("Arrange", "space", "Empty", "md-select",
              R"({"type": "space"})"),
    };
}

/// A node's name: lowercase words, digits and _, with dots between (hud.log).
[[nodiscard]] bool is_name(std::string_view name) noexcept {
    if (name.empty() || !(name.front() >= 'a' && name.front() <= 'z')) {
        return false;
    }
    return std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
    });
}

[[nodiscard]] std::string word(const sq::data::JsonValue& object, std::string_view key) {
    const sq::data::JsonValue* found = object.find(key);
    const std::string* text = found != nullptr ? found->string_if() : nullptr;
    return text != nullptr ? *text : std::string{};
}

[[nodiscard]] float size(const sq::data::JsonValue& object, std::string_view key) {
    const sq::data::JsonValue* found = object.find(key);
    double number = 0.0;
    if (found != nullptr) {
        if (const double* real = found->real_if()) {
            number = *real;
        } else if (const std::int64_t* whole = found->signed_integer_if()) {
            number = static_cast<double>(*whole);
        } else if (const std::uint64_t* counted = found->unsigned_integer_if()) {
            number = static_cast<double>(*counted);
        }
    }
    return static_cast<float>(std::clamp(number, 0.0, 10000.0));
}

[[nodiscard]] std::string custom_node(std::string_view name) {
    return std::format(R"({{"type": "custom", "name": "{}"}})", name);
}

constexpr std::array<std::string_view, 11> descriptor_keys = {
    "name",    "label",  "icon", "group", "note",   "keys",
    "preview", "layout", "bind", "width", "height",
};
constexpr std::array<std::string_view, 6> key_types = {
    "bool", "int", "number", "text", "icon", "style",
};
constexpr std::array<std::string_view, 6> key_keys = {
    "type", "default", "min", "max", "one_of", "note",
};

}  // namespace

std::optional<PaletteEntry> read_descriptor(std::string_view text, const std::string& where,
                                            std::vector<PaletteProblem>& problems) {
    const auto problem = [&](std::string what) {
        problems.push_back({where, std::move(what)});
        return std::nullopt;
    };
    const auto parsed = sq::data::parse_json(text);
    if (!parsed.has_value()) {
        return problem("not JSON");
    }
    const sq::data::JsonValue& root = *parsed;
    if (root.object_if() == nullptr) {
        return problem("a descriptor is an object: {\"name\": \"swatch\", ...}");
    }
    for (const auto& [key, ignored] : *root.object_if()) {
        if (std::ranges::find(descriptor_keys, key) == descriptor_keys.end()) {
            return problem(key + ": not a key of a widget descriptor");
        }
    }
    PaletteEntry e;
    e.name = word(root, "name");
    if (!is_name(e.name)) {
        return problem("name: lowercase words, digits, _ and dots (\"swatch\")");
    }
    e.label = word(root, "label");
    if (e.label.empty()) {
        e.label = e.name;
    }
    e.icon = word(root, "icon");
    e.group = word(root, "group");
    if (e.group.empty()) {
        e.group = "This app";
    }
    e.note = word(root, "note");
    const bool code = root.find("preview") != nullptr;
    const bool component = root.find("layout") != nullptr;
    if (code && component) {
        return problem("preview (a code widget's) or layout (a component's), not both");
    }
    if (const sq::data::JsonValue* keys = root.find("keys")) {
        if (keys->object_if() == nullptr) {
            return problem("keys: an object, a key each: {\"size\": {\"type\": \"number\"}}");
        }
        for (const auto& [name, spec] : *keys->object_if()) {
            if (!is_name(name)) {
                return problem("keys." + name + ": lowercase words, digits and _");
            }
            if (spec.object_if() == nullptr) {
                return problem("keys." + name + ": an object: {\"type\": \"number\"}");
            }
            for (const auto& [k, ignored] : *spec.object_if()) {
                if (std::ranges::find(key_keys, k) == key_keys.end()) {
                    return problem("keys." + name + "." + k + ": not a key of a key (type, default, min, max, one_of, note)");
                }
            }
            if (std::ranges::find(key_types, word(spec, "type")) == key_types.end()) {
                return problem("keys." + name + ".type: bool, int, number, text, icon or style");
            }
        }
    }
    if (component) {
        const sq::data::JsonValue& layout = *root.find("layout");
        if (word(layout, "type").empty()) {
            return problem("layout: one node, with its type: {\"type\": \"table\", ...}");
        }
        const auto at = sqgui::find_value(text, *sqgui::parse_path("layout"));
        e.json = std::string(text.substr(at->begin, at->end - at->begin));
        e.saved = true;
    } else {
        e.json = custom_node(e.name);
    }
    e.width = size(root, "width");
    e.height = size(root, "height");
    e.hand_made = true;
    return e;
}

void read_app_code(std::string_view text, AppCode& code) {
    // As the code is written, `custom( "hud.log"`: a word, a bracket, a string.
    const auto strings = [&](std::string_view word, auto take) {
        for (std::size_t at = text.find(word); at != std::string_view::npos;
             at = text.find(word, at + 1)) {
            std::size_t open = at + word.size();
            while (open < text.size() && std::isspace(static_cast<unsigned char>(text[open]))) {
                ++open;
            }
            if (open >= text.size() || text[open] != '"') {
                continue;
            }
            const std::size_t end = text.find('"', open + 1);
            if (end != std::string_view::npos && end - open < 80) {
                take(std::string(text.substr(open + 1, end - open - 1)));
            }
        }
    };
    strings("custom(", [&](std::string name) {
        if (is_name(name) && !std::ranges::contains(code.customs, name)) {
            code.customs.push_back(std::move(name));
        }
    });
    for (const std::string_view word : {"set_default_look(", "find_built_in_look("}) {
        strings(word, [&](std::string look) {
            if (code.look.empty() && look.starts_with("look.")) {
                code.look = std::move(look);
            }
        });
    }
}

AppCode read_app_code(const fs::path& sources) {
    AppCode code;
    std::error_code error;
    for (auto it = fs::recursive_directory_iterator(sources, error);
         !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        const std::string kind = it->path().extension().string();
        if (kind != ".cpp" && kind != ".cppm" && kind != ".hpp" && kind != ".h") {
            continue;
        }
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in),
                               std::istreambuf_iterator<char>()};
        read_app_code(text, code);
    }
    std::ranges::sort(code.customs);
    return code;
}

void custom_names(const sq::data::JsonValue& node, std::vector<std::string>& out) {
    if (const auto* list = node.array_if()) {
        for (const sq::data::JsonValue& each : *list) {
            custom_names(each, out);
        }
        return;
    }
    const auto* object = node.object_if();
    if (object == nullptr) {
        return;
    }
    if (word(node, "type") == "custom") {
        if (std::string name = word(node, "name");
            !name.empty() && !std::ranges::contains(out, name)) {
            out.push_back(std::move(name));
        }
        return;
    }
    for (const auto& [key, inside] : *object) {
        custom_names(inside, out);
    }
}

Palette read_palette(const std::string& workspace) {
    return read_palette(workspace, {});
}

Palette read_palette(const std::string& workspace, const std::vector<std::string>& names) {
    Palette palette;
    palette.entries = built_in();
    const fs::path dir = fs::path(workspace) / "widgets";
    std::error_code error;
    std::vector<fs::path> files;
    const bool has = !workspace.empty() && fs::is_directory(dir, error);
    for (const fs::directory_entry& f :
         has ? fs::directory_iterator(dir, error) : fs::directory_iterator()) {
        if (f.path().extension() == ".json") {
            files.push_back(f.path());
        }
    }
    std::ranges::sort(files);
    std::vector<PaletteEntry> mine;
    for (const fs::path& f : files) {
        std::ifstream in(f, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const std::string where = "widgets/" + f.filename().string();
        std::optional<PaletteEntry> e = read_descriptor(text, where, palette.problems);
        if (!e) {
            continue;
        }
        if (e->name + ".json" != f.filename().string()) {
            palette.problems.push_back({where, "its name is " + e->name + ": the file is " + e->name + ".json"});
            continue;
        }
        const bool taken = std::ranges::any_of(palette.entries, [&](const PaletteEntry& b) {
            return b.name == e->name;
        });
        if (taken) {
            palette.problems.push_back({where, e->name + " is squared's own"});
            continue;
        }
        mine.push_back(std::move(*e));
    }
    // What the app has and widgets/ says nothing of: by its name alone.
    for (const std::string& name : names) {
        if (!is_name(name) || std::ranges::contains(mine, name, &PaletteEntry::name)) {
            continue;
        }
        PaletteEntry e;
        e.name = name;
        e.label = name;
        e.group = "This app";
        e.json = custom_node(name);
        e.hand_made = true;
        mine.push_back(std::move(e));
    }
    // By group, in the order each first appears; within one, by file.
    std::vector<std::string> groups;
    for (const PaletteEntry& e : mine) {
        if (std::ranges::find(groups, e.group) == groups.end()) {
            groups.push_back(e.group);
        }
    }
    for (const std::string& g : groups) {
        for (PaletteEntry& e : mine) {
            if (e.group == g) {
                palette.entries.push_back(std::move(e));
            }
        }
    }
    return palette;
}

}  // namespace sqide
