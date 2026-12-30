// sqIDE: the GUI editor's palette: everything a layout can hold, a button
// each (sqgui's docs/plans/gui-editor-on-the-go.md, D35).
//
//   squared's own: every node type there is (test/elements_test.cpp fails
//   when squared has one this has not), by what it is for.
//   The app's: each widget its C++ registers (`stage.custom( "name"`), each
//   its layouts name, and each file in the workspace's widgets/:
//     NAME.json  {"name": "hud.log", "label": "Log", "icon": "md-text",
//                 "group": "HUD", "note": "...", "width": 300, "height": 120}
//     NAME.png   its picture, taken by the app (squared's Console: `widgets`)
//   A NAME.json with a "layout" is a piece of a screen saved to be put in
//   again (Edit > Save as a widget): what it puts in is a copy.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:palette;

import sq.data;
import std;

export namespace sqide {

/// One entry: what it says and shows, where it is listed, what it puts in.
struct PaletteEntry {
    std::string name;   ///< its node's name (a custom node's); squared's: its type
    std::string label;  ///< the palette's words
    std::string icon;   ///< a Nerd Font icon's name (sq.icons), or none
    std::string group;  ///< listed with the rest of its group
    std::string note;   ///< what it is, for a long press
    std::string json;   ///< the node it puts in
    bool hand_made = false;  ///< the app's, not squared's
    bool saved = false;      ///< a piece saved from a screen (its "layout")
    float width = 0.0F;      ///< its size in the app, where that is known
    float height = 0.0F;
};

/// A descriptor that is wrong: which file, and what.
struct PaletteProblem {
    std::string where;
    std::string what;
};

struct Palette {
    std::vector<PaletteEntry> entries;  ///< squared's, then the workspace's, by group
    std::vector<PaletteProblem> problems;
};

/// What an app's C++ says that its layouts do not: the custom widgets it
/// registers, and the look it starts in (`set_default_look( "look.bunker" )`).
struct AppCode {
    std::vector<std::string> customs;
    std::string look;  ///< a built-in look's id; empty: squared's default
};
[[nodiscard]] AppCode read_app_code(const std::filesystem::path& sources);
/// One file's, added to `code`.
void read_app_code(std::string_view text, AppCode& code);

/// The names of the custom nodes in a layout file's text.
void custom_names(const sq::data::JsonValue& node, std::vector<std::string>& out);

/// squared's widgets, then those of `workspace`'s widgets/ (its root, where
/// sq_app/ is).
[[nodiscard]] Palette read_palette(const std::string& workspace);
/// The same, with what its layouts and its code name (`names`) that widgets/ does not.
[[nodiscard]] Palette read_palette(const std::string& workspace,
                                   const std::vector<std::string>& names);

/// One descriptor, read from `text` (its file `where`, for problems): the
/// entry, or nothing with `problems` told why.
[[nodiscard]] std::optional<PaletteEntry> read_descriptor(std::string_view text,
                                                          const std::string& where,
                                                          std::vector<PaletteProblem>& problems);

}  // namespace sqide
