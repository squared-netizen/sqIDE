// sqIDE: the GUI editor's palette, from widget descriptors (squared's
// docs/design/widgets.md, "Hand-made widgets"): squared's own widgets, then
// the workspace's (widgets/<name>.json), each a descriptor checked as the
// standard says; one that is wrong is a problem, not an entry.
//
// For now a hand-made entry puts in its custom node by name; its keys, its
// preview and components' layouts come as squared takes them (custom nodes'
// keys, then components). Installed widget packages come with pkg's kind
// "widget".
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:palette;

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
    bool hand_made = false;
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

/// squared's widgets, then those of `workspace`'s widgets/ (its root, where
/// sq_app/ is).
[[nodiscard]] Palette read_palette(const std::string& workspace);

/// One descriptor, read from `text` (its file `where`, for problems): the
/// entry, or nothing with `problems` told why.
[[nodiscard]] std::optional<PaletteEntry> read_descriptor(std::string_view text,
                                                          const std::string& where,
                                                          std::vector<PaletteProblem>& problems);

}  // namespace sqide
