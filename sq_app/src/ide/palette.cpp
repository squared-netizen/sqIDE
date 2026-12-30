// sqIDE: the GUI editor's palette (palette.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.data;
import std;

namespace sqide {

namespace {

namespace fs = std::filesystem;

/// squared's own widgets: what the palette always has.
[[nodiscard]] std::vector<PaletteEntry> built_in() {
    const auto entry = [](std::string_view type, std::string_view label, std::string_view icon,
                          std::string_view json) {
        PaletteEntry e;
        e.name = type;
        e.label = label;
        e.icon = icon;
        e.group = "squared";
        e.json = json;
        return e;
    };
    return {
        entry("label", "Label", "md-format_text", R"({"type": "label", "text": "Label"})"),
        entry("button", "Button", "md-gesture_tap_button", R"({"type": "button", "text": "Button"})"),
        entry("check_box", "Check", "md-checkbox_marked", R"({"type": "check_box", "text": "Check"})"),
        entry("text_field", "Field", "md-form_textbox", R"({"type": "text_field"})"),
        entry("slider", "Slider", "md-tune_variant", R"({"type": "slider"})"),
        entry("progress_bar", "Progress", "md-dots_horizontal", R"({"type": "progress_bar"})"),
        entry("choice", "Choice", "md-form_dropdown", R"({"type": "choice", "items": ["One", "Two"]})"),
        entry("number_field", "Number", "md-plus_minus_variant", R"({"type": "number_field", "min": 0, "max": 100, "step": 1})"),
        entry("help", "Help", "md-help_circle_outline", R"({"type": "help", "text": "What this does."})"),
        entry("separator", "Line", "md-minus", R"({"type": "separator"})"),
        entry("table", "Table", "md-table", R"({"type": "table", "rows": [[{"type": "label", "text": "Cell"}]]})"),
        entry("flow", "Flow", "md-wrap", R"({"type": "flow", "nodes": [{"type": "label", "text": "One"}, {"type": "label", "text": "Two"}]})"),
        entry("scroll", "Scroll", "md-unfold_more_horizontal", R"({"type": "scroll", "node": {"type": "table", "rows": [[{"type": "space"}]]}})"),
        entry("space", "Space", "md-select", R"({"type": "space"})"),
    };
}

/// A node's name: lowercase words, digits and _ (as a layout's).
[[nodiscard]] bool is_name(std::string_view name) noexcept {
    if (name.empty() || !(name.front() >= 'a' && name.front() <= 'z')) {
        return false;
    }
    return std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    });
}

[[nodiscard]] std::string word(const sq::data::JsonValue& object, std::string_view key) {
    const sq::data::JsonValue* found = object.find(key);
    const std::string* text = found != nullptr ? found->string_if() : nullptr;
    return text != nullptr ? *text : std::string{};
}

constexpr std::array<std::string_view, 9> descriptor_keys = {
    "name", "label", "icon", "group", "note", "keys", "preview", "layout", "bind",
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
        return problem("name: lowercase words, digits and _ (\"swatch\")");
    }
    e.label = word(root, "label");
    if (e.label.empty()) {
        e.label = e.name;
    }
    e.icon = word(root, "icon");
    e.group = word(root, "group");
    if (e.group.empty()) {
        e.group = "workspace";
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
    e.json = "{\"type\": \"custom\", \"name\": \"" + e.name + "\"}";
    e.hand_made = true;
    return e;
}

Palette read_palette(const std::string& workspace) {
    Palette palette;
    palette.entries = built_in();
    const fs::path dir = fs::path(workspace) / "widgets";
    std::error_code error;
    if (workspace.empty() || !fs::is_directory(dir, error)) {
        return palette;
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& f : fs::directory_iterator(dir, error)) {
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
