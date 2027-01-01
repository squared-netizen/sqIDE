// sqterm: the app's icons, by name (sq.icons), from the symbols font in the
// APK, which the terminal's glyphs read too.
//
// This file is sqterm's own (sqIDE, built on sqterm, uses it too).
//
// The font is mapped the first time an icon is asked for, and read in place.
// The glyphs are the process's and outlive an activity, as the terminal's do;
// their texture does not (after Exit, Android keeps the process and the next
// launch has a new context): start_icons forgets it.

module;

#include <stdio.h>

module sqterm;

namespace sqterm {

namespace {

constexpr std::string_view symbols_path = "fonts/SymbolsNerdFontMono-Regular.ttf";

/// How large the atlas is, as start_icons was told: before the first use.
std::uint16_t atlas_side = 256;

/// The surface hook: both textures back after Android took the surface away.
void restore_surface(void* stage, sq::graphics::Context& graphics) noexcept {
    Glyphs::restore(&glyphs(), graphics);
    static_cast<void>(app_icons(*static_cast<sq::Stage*>(stage)).restore(graphics));
}

}  // namespace

sq::icons::IconFont& app_icons(sq::Stage& stage) {
    static sq::icons::IconFont icons(atlas_side);
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (sq::files::FileSystem* files = stage.files()) {
            sq::files::MapResult font = files->map(sq::files::FileType::Internal, symbols_path);
            if (!font.has_value() || !icons.open(std::move(*font)).has_value()) {
                std::fprintf(stderr, "sqterm: %.*s does not open: no icons\n",
                             static_cast<int>(symbols_path.size()), symbols_path.data());
            }
        }
    }
    return icons;
}

sq::gui::DrawablePtr icon_for(void* stage, std::string_view name) {
    return app_icons(*static_cast<sq::Stage*>(stage)).icon(name);
}

void start_icons(sq::Stage& stage, std::uint16_t side) {
    atlas_side = side;
    app_icons(stage).forget_texture();
    stage.set_icons(sq::bind_front<&icon_for>(&stage));
    stage.on_surface(sq::bind_front<&restore_surface>(&stage));
}

}  // namespace sqterm
