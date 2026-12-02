// sqterm: the terminal widget, on the UI thread.
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// Each frame it takes the newest screen the Shell published (a snapshot: the
// UI never waits and never sees half a screen), makes sure every glyph on it
// is in the atlas, uploads what the atlas drew, and paints: the backgrounds
// first, then the glyphs, then underlines, so the painter's batch changes
// texture twice a frame, not twice a cell. What is typed goes to the Shell
// as the bytes a program reads (sq::term::key_bytes); a vertical drag
// scrolls back into the scrollback. While a full-screen program runs (the
// alternate screen), or a program takes the mouse, a touch is the program
// pane's (program_pane.cpp: its wheel, its keys, its click), and the
// scrollback goes back to the bottom when one starts or ends. Once the shell has ended
// (term.completed), Enter closes sqterm and nothing else is sent.
//
// Selecting (12.4), as Termux does: a long press selects the word under the
// finger (a long press on blank space shows Paste alone), and a drag that
// follows moves its end; two handles below the ends move either; a bar above
// it has Copy and Paste; a tap anywhere else puts it away. A handle dragged
// to the top or bottom edge scrolls, so a selection runs through the whole
// scrollback: its ends are the terminal's line numbers (ScreenView::top_line),
// and the Shell makes its text (do term.copy), which comes back as the
// snapshot term.copied for the clipboard. A paste is the clipboard's text as
// sq::term::paste_text makes it, sent in pieces the Telegraph takes.
//
// A pinch (12.6b) is the terminal's: squared offers it to the widget under
// the fingers before it zooms the UI, and this one takes it to scale the
// font, from 50% to 300% in steps of 5, the glyphs made again and the grid
// sent again at each step. The size is kept in the app's files
// (`terminal.font`), written as the fingers lift.

#include <stdio.h>

#include "sqterm.hpp"

namespace sqterm {

namespace {

/// The glyphs' height, in logical units (720 across the shorter side): about
/// 60 columns on a phone held upright.
constexpr float font_units = 20.0F;

/// The font's size in percent of that: what a pinch makes it, from the least
/// to the most, in steps; kept in the app's private files.
constexpr int least_font = 50;
constexpr int most_font = 300;
constexpr int font_step = 5;
constexpr std::string_view font_file = "terminal.font";
/// The process's (the widget is made again on each rotation): 0 until read.
int font_percent = 0;

[[nodiscard]] int to_font_step(float percent) noexcept {
    const auto steps = std::lround(percent / static_cast<float>(font_step));
    return std::clamp(static_cast<int>(steps) * font_step, least_font, most_font);
}

/// The kept size, or 100 when there is none (the first launch).
[[nodiscard]] int read_font(sq::files::FileSystem& files) noexcept {
    const sq::files::FileReadResult read = files.read(sq::files::FileType::Local, font_file);
    if (!read) {
        return 100;
    }
    const auto* text = reinterpret_cast<const char*>(read.bytes.data());
    int percent = 0;
    const auto parsed = std::from_chars(text, text + read.bytes.size(), percent);
    return parsed.ec == std::errc{} ? to_font_step(static_cast<float>(percent)) : 100;
}

void keep_font(sq::files::FileSystem& files, int percent) noexcept {
    std::array<char, 8> text{};
    const auto written = std::to_chars(text.data(), text.data() + text.size() - 1, percent);
    *written.ptr = '\n';
    const auto size = static_cast<std::size_t>(written.ptr + 1 - text.data());
    if (const sq::files::FileError error = files.write_atomically(
            sq::files::FileType::Local, font_file, std::as_bytes(std::span(text.data(), size)))) {
        std::fprintf(stderr, "sqterm: the font size could not be kept: %s\n",
                     error.message.c_str());
    }
}

/// A press held this long without moving selects (Android's long press).
constexpr double long_press_seconds = 0.45;
/// How far a finger may move and still be a tap or a long press, in units.
constexpr float slop_units = 10.0F;
/// The handles: a square this big below each end; a finger this near takes it.
constexpr float handle_units = 22.0F;
constexpr float handle_reach_units = 40.0F;
/// The bar's buttons, and how far it sits from the line.
constexpr float button_width_units = 110.0F;
constexpr float button_height_units = 52.0F;
constexpr float bar_gap_units = 10.0F;
/// The drawer: a swipe from this near the left edge brings it in (wider than
/// the strip gesture navigation keeps for Back), this far to count, and how
/// wide it is at most.
constexpr float drawer_edge_units = 48.0F;
constexpr float drawer_swipe_units = 40.0F;
constexpr float drawer_width_units = 280.0F;
constexpr float drawer_margin_units = 16.0F;
/// A handle at the edge scrolls a line this often.
constexpr double edge_scroll_seconds = 0.06;
/// The most a paste sends in one telegram (a quarter of the data ring is
/// the most a telegram can carry).
constexpr std::size_t paste_piece = 1024;

constexpr sq::graphics::Color handle_color{
    .red = 0.24F, .green = 0.55F, .blue = 0.99F, .alpha = 1.0F};
constexpr sq::graphics::Color bar_color{
    .red = 0.20F, .green = 0.20F, .blue = 0.22F, .alpha = 0.96F};
constexpr sq::graphics::Color bar_pressed_color{
    .red = 0.30F, .green = 0.30F, .blue = 0.34F, .alpha = 1.0F};
constexpr sq::graphics::Color drawer_shade_color{
    .red = 0.0F, .green = 0.0F, .blue = 0.0F, .alpha = 0.45F};
/// The drawer's own buttons, before the app's and the sessions: Keyboard,
/// New session, Exit.
constexpr std::size_t drawer_fixed = 3;
constexpr sq::graphics::Color drawer_button_color{
    .red = 0.26F, .green = 0.26F, .blue = 0.29F, .alpha = 1.0F};
constexpr sq::graphics::Color bar_text_color{
    .red = 0.95F, .green = 0.95F, .blue = 0.95F, .alpha = 1.0F};

[[nodiscard]] sq::graphics::Color color_of(sq::term::Rgb rgb, float alpha = 1.0F) noexcept {
    constexpr float unit = 1.0F / 255.0F;
    return {.red = static_cast<float>(rgb.r) * unit,
            .green = static_cast<float>(rgb.g) * unit,
            .blue = static_cast<float>(rgb.b) * unit,
            .alpha = alpha};
}

// The widget's copy of the theme (theme.cpp), UI thread only: read when
// the widget is made and again when the Shell says it changed
// (term.theme_generation). Where a program chooses no colour, the cursor,
// and the selection, laid over the text at a little over half strength.
Theme& ui_theme() noexcept {
    static Theme one = read_theme("");
    return one;
}
[[nodiscard]] sq::graphics::Color default_foreground() noexcept {
    return color_of(ui_theme().foreground);
}
[[nodiscard]] sq::graphics::Color default_background() noexcept {
    return color_of(ui_theme().background);
}
[[nodiscard]] sq::graphics::Color cursor_color() noexcept {
    return color_of(ui_theme().cursor);
}
[[nodiscard]] sq::graphics::Color selection_color() noexcept {
    return color_of(ui_theme().selection, 0.6F);
}

/// The drawer's title and the app's buttons (set_drawer): UI thread only.
Drawer& the_drawer() noexcept {
    static Drawer one;
    return one;
}

/// The home folder, whose .config/sqterm/theme.json the theme is read from.
[[nodiscard]] std::string home_of(sq::Stage& stage) {
    sq::files::FileSystem* files = stage.files();
    return files != nullptr ? files->resolve_platform_path(sq::files::FileType::Local, "home")
                            : std::string();
}

[[nodiscard]] sq::graphics::Color mix(sq::graphics::Color a, sq::graphics::Color b,
                                      float t) noexcept {
    return {.red = a.red + ((b.red - a.red) * t),
            .green = a.green + ((b.green - a.green) * t),
            .blue = a.blue + ((b.blue - a.blue) * t),
            .alpha = 1.0F};
}

/// A cell's colours as drawn: the theme's for the defaults, swapped for
/// inverse, the theme's cursor colour for the cursor's cell, faint halfway to the background,
/// concealed as the background.
struct Colors {
    sq::graphics::Color foreground;
    sq::graphics::Color background;
    bool default_background = true;
};

[[nodiscard]] Colors colors_of(const sq::term::Cell& cell, bool cursor) noexcept {
    Colors out{
        .foreground =
            cell.flags.default_foreground ? default_foreground() : color_of(cell.foreground),
        .background =
            cell.flags.default_background ? default_background() : color_of(cell.background),
        .default_background = cell.flags.default_background,
    };
    if (cursor) {
        // The cursor's cell: the theme's cursor colour, its glyph in the
        // background's, whatever the program asked for there.
        out.background = cursor_color();
        out.foreground = default_background();
        out.default_background = false;
    } else if (cell.attributes.inverse) {
        std::swap(out.foreground, out.background);
        out.default_background = false;
    }
    if (cell.attributes.faint) {
        out.foreground = mix(out.foreground, out.background, 0.5F);
    }
    if (cell.attributes.conceal) {
        out.foreground = out.background;
    }
    return out;
}

[[nodiscard]] bool drawn(const sq::term::Cell& cell) noexcept {
    return !cell.flags.wide_tail && cell.code > U' ' && !cell.attributes.conceal;
}

[[nodiscard]] sq::font::GlyphStyle style_of(const sq::term::Cell& cell) noexcept {
    return {.bold = cell.attributes.bold, .italic = cell.attributes.italic};
}

/// To whole pixels, in units.
[[nodiscard]] float snap(float units, float scale) noexcept {
    return std::round(units * scale) / scale;
}

[[nodiscard]] bool inside(const sq::gui::Rectangle& r, float x, float y) noexcept {
    return r.width > 0.0F && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

/// A cell that is part of a word: anything but a blank (a wide character's
/// second cell is its character's).
[[nodiscard]] bool word_cell(const sq::term::Cell& cell) noexcept {
    return cell.flags.wide_tail || (cell.code != U' ' && cell.code != 0);
}

}  // namespace

void set_drawer(Drawer drawer) {
    the_drawer() = std::move(drawer);
}

TerminalView::TerminalView(sq::Stage& stage, Glyphs& glyphs) noexcept
    : stage_(stage), glyphs_(glyphs) {
    ui_theme() = read_theme(home_of(stage_));
    theme_generation_ = stage_.telegraph().value(addresses::theme_generation).value_or(0);
    // A text copied before this widget was made (a rotation makes it again)
    // is the clipboard's already.
    if (const auto copied = stage_.telegraph().snapshot(addresses::copied)) {
        copied_sequence_ = copied->sequence;
    }
}

TerminalView::~TerminalView() {
    // The Stage lets go of its widgets as the activity goes: so does the
    // glyphs' texture, which belongs to that activity's GL context.
    glyphs_.forget_texture();
}

sq::gui::Size TerminalView::preferred_size(sq::gui::Painter& /*painter*/,
                                           const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 240.0F};  // it grows to fill the screen
}

void TerminalView::fit() noexcept {
    const float scale = stage_.pixels_per_unit();
    sq::files::FileSystem* files = stage_.files();
    if (scale <= 0.0F || files == nullptr) {
        return;
    }
    if (font_percent == 0) {
        font_percent = read_font(*files);
    }
    if (scale != scale_) {
        const float units = font_units * static_cast<float>(font_percent) / 100.0F;
        const auto pixels = static_cast<std::uint16_t>(std::lround(units * scale));
        if (!glyphs_.prepare(*files, pixels)) {
            return;
        }
        scale_ = scale;
        const sq::font::FontMetrics metrics = glyphs_.metrics();
        cell_w_ = static_cast<float>(metrics.cell_width) / scale;
        cell_h_ = static_cast<float>(metrics.cell_height) / scale;
    }
    if (cell_w_ <= 0.0F || cell_h_ <= 0.0F) {
        return;
    }
    const auto columns = static_cast<std::uint16_t>(std::max(2.0F, width() / cell_w_));
    const auto rows = static_cast<std::uint16_t>(std::max(2.0F, height() / cell_h_));
    if (columns != columns_ || rows != rows_) {
        columns_ = columns;
        rows_ = rows;
        const std::array<float, 2> grid{static_cast<float>(columns), static_cast<float>(rows)};
        static_cast<void>(stage_.telegraph().do_(addresses::size, grid));
    }
}

void TerminalView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    fit();
    // A session held in the drawer: its menu (name it, Ctrl-C, Ctrl-D, close).
    const std::size_t apps = the_drawer().buttons.size();
    if (drawer_open_ && drawer_press_ && drawer_held_ && *drawer_held_ >= drawer_fixed + apps &&
        *drawer_held_ - drawer_fixed - apps < sessions_.size()) {
        drawer_hold_ += delta_seconds;
        if (drawer_hold_ >= long_press_seconds) {
            menu_ = *drawer_held_ - drawer_fixed - apps;
            renaming_ = false;
            drawer_open_ = false;
            drawer_press_ = false;
            drawer_held_.reset();
            drawer_hold_ = 0.0;
        }
    } else {
        drawer_hold_ = 0.0;
    }
    // The Shell read theme.json again (term.theme): this end reads its part too.
    if (const std::int64_t generation =
            stage_.telegraph().value(addresses::theme_generation).value_or(0);
        generation != theme_generation_) {
        theme_generation_ = generation;
        ui_theme() = read_theme(home_of(stage_));
    }
    if (const auto shot = stage_.telegraph().snapshot(addresses::screen)) {
        if (shot->sequence != sequence_ || !view_) {
            view_ = sq::term::ScreenView::read(shot->bytes);
            sequence_ = shot->sequence;
        }
    }
    // The sessions: "SHOWN\n", then "ENDED\tNAME\tLABEL\n" each.
    if (const auto list = stage_.telegraph().snapshot(addresses::sessions);
        list && list->sequence != sessions_sequence_) {
        sessions_sequence_ = list->sequence;
        const std::string_view text(reinterpret_cast<const char*>(list->bytes.data()),
                                    list->bytes.size());
        sessions_.clear();
        std::size_t at = 0;
        bool first = true;
        while (at < text.size()) {
            const std::size_t end = std::min(text.find('\n', at), text.size());
            const std::string_view line = text.substr(at, end - at);
            at = end + 1;
            if (first) {
                first = false;
                std::size_t shown = 0;
                static_cast<void>(std::from_chars(line.data(), line.data() + line.size(), shown));
                if (shown != shown_session_) {
                    // Another session shown: the scroll, the selection and a
                    // flick were the last one's.
                    shown_session_ = shown;
                    scrolled_ = 0;
                    program_.stop();
                    if (selecting_ || bar_shown_) {
                        clear_selection();
                    }
                }
            } else if (line.size() >= 2) {
                const std::string_view rest = line.substr(2);
                const std::size_t tab = std::min(rest.find('\t'), rest.size());
                sessions_.push_back(
                    {.label = std::string(rest.substr(std::min(tab + 1, rest.size()))),
                     .name = std::string(rest.substr(0, tab)),
                     .ended = line[0] == '1'});
            }
        }
    }
    // A full-screen program started or ended: its screen, or the shell's, at
    // the bottom, not the scrollback where a drag left it.
    if (view_ && view_->modes().alternate_screen != alternate_) {
        alternate_ = view_->modes().alternate_screen;
        program_.stop();
        if (scrolled_ != 0) {
            scrolled_ = 0;
            static_cast<void>(stage_.telegraph().do_(addresses::scroll, scrolled_));
        }
    }
    if (view_) {
        std::string out;
        program_.act(delta_seconds, view_->modes(),
                     {.cell_w = cell_w_,
                      .cell_h = cell_h_,
                      .columns = view_->columns(),
                      .rows = view_->rows()},
                     out);
        to_program(out);
    }
    // A selection's text the Shell made: the clipboard's now.
    if (const auto copied = stage_.telegraph().snapshot(addresses::copied);
        copied && copied->sequence != copied_sequence_) {
        copied_sequence_ = copied->sequence;
        if (sq::app::ClipboardService* clipboard = stage_.clipboard()) {
            static_cast<void>(clipboard->set_text(
                {reinterpret_cast<const char*>(copied->bytes.data()), copied->bytes.size()}));
        }
    }
    // A program's message to the app (term.app_message): the app's to act
    // on; one from before this view was made is no one's.
    const auto shot = stage_.telegraph().snapshot(addresses::app_message);
    if (!have_message_) {
        // Where things stood when the view was made: only what comes after is new.
        have_message_ = true;
        message_sequence_ = shot ? shot->sequence : 0;
    } else if (shot && shot->sequence != message_sequence_) {
        message_sequence_ = shot->sequence;
        if (the_drawer().message != nullptr) {
            const std::string_view all(reinterpret_cast<const char*>(shot->bytes.data()),
                                       shot->bytes.size());
            const std::size_t tab = all.find('\t');
            if (tab != std::string_view::npos) {
                the_drawer().message(stage_, all.substr(0, tab), all.substr(tab + 1));
            }
        }
    }
    send_paste();
    if (pressing_ && !moved_) {
        held_ += delta_seconds;
        if (held_ >= long_press_seconds) {
            if (program_touch_) {
                // A full-screen program's touch, held: the terminal's selection
                // takes the rest of it (the program was sent nothing yet).
                program_.stop();
                program_touch_ = false;
            }
            long_press();
        }
    }
    follow_finger(delta_seconds);
    if (!view_ || !glyphs_.ready()) {
        return;
    }
    // Every glyph on the screen in the atlas before it is drawn; again, once,
    // if the atlas filled and started over part way.
    for (int pass = 0; pass < 2; ++pass) {
        const std::uint32_t generation = glyphs_.generation();
        for (std::uint16_t r = 0; r < view_->rows(); ++r) {
            for (const sq::term::Cell& cell : view_->row(r)) {
                if (drawn(cell)) {
                    static_cast<void>(glyphs_.glyph(cell.code, style_of(cell)));
                }
            }
        }
        if (glyphs_.generation() == generation) {
            break;
        }
    }
    glyphs_.upload();
}

void TerminalView::paint(sq::gui::Painter& painter, const sq::gui::Skin& /*skin*/, float stage_x,
                         float stage_y) const {
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, default_background());
    if (glyphs_.failed()) {
        painter.draw_text(the_drawer().title + ": the bundled font does not open (assets/fonts/)",
                          stage_x + 8.0F, stage_y + 8.0F, default_foreground());
        return;
    }
    if (!view_ || !glyphs_.ready() || scale_ <= 0.0F || !glyphs_.texture().has_content()) {
        return;
    }
    const sq::term::ScreenView& view = *view_;
    const float x0 = snap(stage_x, scale_);
    const float y0 = snap(stage_y, scale_);
    const auto rows = std::min<std::uint16_t>(view.rows(), rows_);
    const auto columns = std::min<std::uint16_t>(view.columns(), columns_);
    const bool show_cursor = view.cursor_shown();
    const sq::term::Cursor cursor = view.cursor();
    const auto is_cursor = [&](std::uint16_t c, std::uint16_t r) {
        return show_cursor && c == cursor.column && r == cursor.row;
    };

    // 1. Backgrounds, a run of one colour at a time.
    for (std::uint16_t r = 0; r < rows; ++r) {
        const std::span<const sq::term::Cell> line = view.row(r);
        const float y = y0 + (static_cast<float>(r) * cell_h_);
        std::uint16_t c = 0;
        while (c < columns) {
            const Colors first = colors_of(line[c], is_cursor(c, r));
            std::uint16_t end = c + 1;
            while (end < columns) {
                const Colors next = colors_of(line[end], is_cursor(end, r));
                if (next.default_background != first.default_background ||
                    next.background.red != first.background.red ||
                    next.background.green != first.background.green ||
                    next.background.blue != first.background.blue) {
                    break;
                }
                ++end;
            }
            if (!first.default_background) {
                const float x = x0 + (static_cast<float>(c) * cell_w_);
                painter.fill_rectangle({x, y, static_cast<float>(end - c) * cell_w_, cell_h_},
                                       first.background);
            }
            c = end;
        }
    }

    // The selection over the backgrounds, under the glyphs.
    if (selecting_) {
        const auto [first, last] = ends();
        const std::uint64_t top = view.top_line();
        for (std::uint16_t r = 0; r < rows; ++r) {
            const std::uint64_t line = top + r;
            if (line < first.line || line > last.line) {
                continue;
            }
            const std::uint16_t from = line == first.line ? first.column : 0;
            const std::uint16_t to =
                line == last.line ? std::min<std::uint16_t>(last.column, columns - 1) : columns - 1;
            if (to < from) {
                continue;
            }
            painter.fill_rectangle(
                {x0 + (static_cast<float>(from) * cell_w_), y0 + (static_cast<float>(r) * cell_h_),
                 static_cast<float>(to - from + 1) * cell_w_, cell_h_},
                selection_color());
        }
    }

    // 2. Glyphs, from the atlas.
    const sq::font::FontMetrics metrics = glyphs_.metrics();
    const sq::graphics::Texture& texture = glyphs_.texture();
    for (std::uint16_t r = 0; r < rows; ++r) {
        const std::span<const sq::term::Cell> line = view.row(r);
        const float y = y0 + (static_cast<float>(r) * cell_h_);
        for (std::uint16_t c = 0; c < columns; ++c) {
            const sq::term::Cell& cell = line[c];
            if (!drawn(cell)) {
                continue;
            }
            const std::optional<sq::font::AtlasGlyph> glyph =
                glyphs_.glyph(cell.code, style_of(cell));
            if (!glyph || glyph->width == 0 || glyph->height == 0) {
                continue;
            }
            const sq::graphics::TextureRegion region(texture, glyph->x, glyph->y, glyph->width,
                                                     glyph->height, false);
            const float x = x0 + (static_cast<float>(c) * cell_w_);
            // A glyph wider than its cell (a Nerd Font icon: a whole em, the
            // cell about 0.6 of one) is drawn smaller to fit it, about the
            // same middle; the rest as they are.
            const float fit =
                static_cast<int>(glyph->advance) > static_cast<int>(metrics.cell_width)
                    ? static_cast<float>(metrics.cell_width) / static_cast<float>(glyph->advance)
                    : 1.0F;
            const float height = static_cast<float>(glyph->height) * fit;
            const float middle = static_cast<float>(metrics.ascender - glyph->top) +
                                 (static_cast<float>(glyph->height) * 0.5F);
            const sq::gui::Rectangle at{
                x + (static_cast<float>(glyph->left) * fit / scale_),
                y + ((middle - (height * 0.5F)) / scale_),
                static_cast<float>(glyph->width) * fit / scale_,
                height / scale_,
            };
            painter.draw_region(region, at, colors_of(cell, is_cursor(c, r)).foreground);
        }
    }

    // 3. Underlines and lines through.
    const float thickness =
        std::max(1.0F, static_cast<float>(metrics.underline_thickness)) / scale_;
    const float under = static_cast<float>(metrics.ascender - metrics.underline_position) / scale_;
    for (std::uint16_t r = 0; r < rows; ++r) {
        const std::span<const sq::term::Cell> line = view.row(r);
        const float y = y0 + (static_cast<float>(r) * cell_h_);
        for (std::uint16_t c = 0; c < columns; ++c) {
            const sq::term::Cell& cell = line[c];
            if (!cell.attributes.underline && !cell.attributes.crossed_out) {
                continue;
            }
            const float x = x0 + (static_cast<float>(c) * cell_w_);
            const sq::graphics::Color ink = colors_of(cell, is_cursor(c, r)).foreground;
            if (cell.attributes.underline) {
                painter.fill_rectangle(
                    {x, y + std::min(under, cell_h_ - thickness), cell_w_, thickness}, ink);
            }
            if (cell.attributes.crossed_out) {
                painter.fill_rectangle({x, y + (cell_h_ * 0.5F), cell_w_, thickness}, ink);
            }
        }
    }

    // 4. The handles and the bar, over everything; the drawer over those.
    paint_selection(painter, x0, y0);
    paint_drawer(painter, x0, y0);
    paint_actions(painter, x0, y0);
    paint_menu(painter, x0, y0);
}

sq::gui::Rectangle TerminalView::drawer() const noexcept {
    return {0.0F, 0.0F, std::min(width() * 0.75F, drawer_width_units), height()};
}

// The drawer's buttons: 0 Keyboard and 2 Exit along the bottom (every exit
// is at the bottom, in a thumb's reach), 1 New session above them; then the
// app's buttons (sqIDE's screens, sqterm's Settings) from the top; then the
// sessions, one a row, the shown one lit.
std::size_t TerminalView::drawer_count() const noexcept {
    return drawer_fixed + the_drawer().buttons.size() + sessions_.size();
}

sq::gui::Rectangle TerminalView::drawer_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle pane = drawer();
    const float half = (pane.width - (drawer_margin_units * 3.0F)) * 0.5F;
    const float bottom = pane.height - drawer_margin_units - button_height_units;
    const float step = button_height_units + drawer_margin_units;
    if (i == 0) {
        return {drawer_margin_units, bottom, half, button_height_units};
    }
    if (i == 2) {
        return {(drawer_margin_units * 2.0F) + half, bottom, half, button_height_units};
    }
    if (i == 1) {
        return {drawer_margin_units, bottom - step, pane.width - (drawer_margin_units * 2.0F),
                button_height_units};
    }
    // The app's buttons, then the sessions, from the top.
    return {drawer_margin_units,
            (drawer_margin_units * 4.0F) + (static_cast<float>(i - drawer_fixed) * step),
            pane.width - (drawer_margin_units * 2.0F), button_height_units};
}

std::optional<std::size_t> TerminalView::drawer_button_at(float x, float y) const noexcept {
    for (std::size_t i = 0; i < drawer_count(); ++i) {
        if (inside(drawer_button(i), x, y)) {
            return i;
        }
    }
    return std::nullopt;
}

void TerminalView::paint_drawer(sq::gui::Painter& painter, float x0, float y0) const {
    if (!drawer_open_) {
        return;
    }
    painter.fill_rectangle({x0, y0, width(), height()}, drawer_shade_color);
    const sq::gui::Rectangle pane = drawer();
    painter.fill_rectangle({x0 + pane.x, y0 + pane.y, pane.width, pane.height}, bar_color);
    painter.draw_text(the_drawer().title, x0 + drawer_margin_units, y0 + drawer_margin_units,
                      bar_text_color);
    const std::size_t apps = the_drawer().buttons.size();
    for (std::size_t i = 0; i < drawer_count(); ++i) {
        const sq::gui::Rectangle button = drawer_button(i);
        if (i >= drawer_fixed &&
            button.y + button.height > drawer_button(1).y - drawer_margin_units) {
            break;  // no room for more sessions above the bottom rows
        }
        const sq::gui::Rectangle at{x0 + button.x, y0 + button.y, button.width, button.height};
        const bool session = i >= drawer_fixed + apps;
        const bool lit = session && i - drawer_fixed - apps == shown_session_;
        painter.fill_rectangle(at,
                               drawer_held_ == i || lit ? bar_pressed_color : drawer_button_color);
        std::string label;
        if (i == 0) {
            label = stage_.keyboard_shown() ? "Hide keyboard" : "Keyboard";
        } else if (i == 1) {
            label = "+ New session";
        } else if (i == 2) {
            label = "Exit";
        } else if (!session) {
            label = the_drawer().buttons[i - drawer_fixed].label;
        } else {
            const SessionRow& row = sessions_[i - drawer_fixed - apps];
            label = std::to_string(i - drawer_fixed - apps + 1) + "  " + row.label +
                    (row.ended ? "  (ended)" : "");
        }
        const sq::gui::Size size = painter.measure_text(label);
        // A session's label from the left, the buttons' centred.
        const float text_x = session ? at.x + 12.0F : at.x + ((at.width - size.width) * 0.5F);
        painter.draw_text(label, text_x, at.y + ((at.height - size.height) * 0.5F), bar_text_color);
    }
}

bool TerminalView::drawer_pointer(const sq::gui::PointerEvent& event) noexcept {
    using sq::gui::PointerAction;
    if (drawer_open_) {
        switch (event.action) {
            case PointerAction::down:
                drawer_press_ = true;
                drawer_x_ = event.x;
                drawer_y_ = event.y;
                drawer_held_ = drawer_button_at(event.x, event.y);
                break;
            case PointerAction::move:
                if (drawer_press_ && event.x - drawer_x_ < -drawer_swipe_units) {
                    drawer_open_ = false;  // swiped back out
                    drawer_press_ = false;
                    drawer_held_.reset();
                } else if (drawer_held_ && drawer_button_at(event.x, event.y) != drawer_held_) {
                    drawer_held_.reset();
                }
                break;
            case PointerAction::up:
            case PointerAction::cancel:
                if (drawer_press_ && event.action == PointerAction::up) {
                    if (drawer_held_ && drawer_button_at(event.x, event.y) == drawer_held_) {
                        const std::size_t i = *drawer_held_;
                        const std::size_t apps = the_drawer().buttons.size();
                        drawer_open_ = false;
                        if (i == 0) {
                            stage_.toggle_keyboard();
                        } else if (i == 1) {
                            static_cast<void>(
                                stage_.telegraph().do_(addresses::new_session, std::string_view{}));
                        } else if (i == 2) {
                            quit_app();  // the model saves and stops; the app closes
                        } else if (i < drawer_fixed + apps) {
                            if (const auto tap = the_drawer().buttons[i - drawer_fixed].tap) {
                                tap(stage_);
                            }
                        } else {
                            static_cast<void>(stage_.telegraph().do_(
                                addresses::session,
                                static_cast<std::int64_t>(i - drawer_fixed - apps)));
                        }
                    } else if (!inside(drawer(), event.x, event.y)) {
                        drawer_open_ = false;  // a tap beside it puts it away
                    }
                }
                drawer_press_ = false;
                drawer_held_.reset();
                break;
        }
        return true;
    }
    switch (event.action) {
        case PointerAction::down:
            edge_press_ = event.x < drawer_edge_units && !selecting_ && !bar_shown_;
            drawer_x_ = event.x;
            drawer_y_ = event.y;
            return false;
        case PointerAction::move: {
            if (!edge_press_) {
                return false;
            }
            const float dx = event.x - drawer_x_;
            const float dy = event.y - drawer_y_;
            if (dx > drawer_swipe_units && std::abs(dy) < dx) {
                drawer_open_ = true;  // swiped in: the rest of this touch is the drawer's
                edge_press_ = false;
                pressing_ = false;
                dragging_ = false;
                moved_ = true;
                return true;
            }
            if (std::abs(dy) > drawer_swipe_units || dx < -slop_units) {
                edge_press_ = false;
            }
            return false;
        }
        case PointerAction::up:
        case PointerAction::cancel:
            edge_press_ = false;
            return false;
    }
    return false;
}

// ---- a session's menu: a long press on it in the drawer -------------------

namespace {

/// The menu's buttons; renaming, Save and Cancel under the field.
constexpr std::array<std::string_view, 5> menu_labels{"Rename", "Ctrl-C", "Ctrl-D", "Close",
                                                      "Cancel"};
constexpr std::array<std::string_view, 2> rename_labels{"Save", "Cancel"};

}  // namespace

std::size_t TerminalView::menu_count() const noexcept {
    return renaming_ ? rename_labels.size() : menu_labels.size();
}

sq::gui::Rectangle TerminalView::menu_pane() const noexcept {
    const float w = std::min(width() * 0.85F, 360.0F);
    const float rows = static_cast<float>(menu_count() + (renaming_ ? 1 : 0));
    const float h =
        (drawer_margin_units * 3.0F) + 24.0F + (rows * (button_height_units + drawer_margin_units));
    // Renaming: high up, where the keyboard leaves it.
    const float y = renaming_ ? drawer_margin_units * 2.0F : (height() - h) * 0.5F;
    return {(width() - w) * 0.5F, std::max(0.0F, y), w, h};
}

sq::gui::Rectangle TerminalView::menu_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle pane = menu_pane();
    const float step = button_height_units + drawer_margin_units;
    const float first = pane.y + (drawer_margin_units * 2.0F) + 24.0F + (renaming_ ? step : 0.0F);
    return {pane.x + drawer_margin_units, first + (static_cast<float>(i) * step),
            pane.width - (drawer_margin_units * 2.0F), button_height_units};
}

void TerminalView::paint_menu(sq::gui::Painter& painter, float x0, float y0) const {
    if (!menu_) {
        return;
    }
    painter.fill_rectangle({x0, y0, width(), height()}, drawer_shade_color);
    const sq::gui::Rectangle pane = menu_pane();
    painter.fill_rectangle({x0 + pane.x, y0 + pane.y, pane.width, pane.height}, bar_color);
    const std::string title = std::to_string(*menu_ + 1) + "  " +
                              (*menu_ < sessions_.size() ? sessions_[*menu_].label : std::string());
    painter.draw_text(title, x0 + pane.x + drawer_margin_units, y0 + pane.y + drawer_margin_units,
                      bar_text_color);
    if (renaming_) {
        const sq::gui::Rectangle field = menu_button(0);
        const float step = button_height_units + drawer_margin_units;
        const sq::gui::Rectangle at{x0 + field.x, y0 + field.y - step, field.width, field.height};
        painter.fill_rectangle(at, bar_pressed_color);
        const std::string shown = rename_text_ + "_";
        const sq::gui::Size size = painter.measure_text(shown);
        painter.draw_text(shown, at.x + 12.0F, at.y + ((at.height - size.height) * 0.5F),
                          bar_text_color);
    }
    for (std::size_t i = 0; i < menu_count(); ++i) {
        const sq::gui::Rectangle b = menu_button(i);
        const sq::gui::Rectangle at{x0 + b.x, y0 + b.y, b.width, b.height};
        painter.fill_rectangle(at, menu_held_ == i ? bar_pressed_color : drawer_button_color);
        const std::string_view label = renaming_ ? rename_labels[i] : menu_labels[i];
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, at.x + ((at.width - size.width) * 0.5F),
                          at.y + ((at.height - size.height) * 0.5F), bar_text_color);
    }
}

bool TerminalView::menu_pointer(const sq::gui::PointerEvent& event) noexcept {
    using sq::gui::PointerAction;
    const auto at = [&](float x, float y) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < menu_count(); ++i) {
            if (inside(menu_button(i), x, y)) {
                return i;
            }
        }
        return std::nullopt;
    };
    switch (event.action) {
        case PointerAction::down:
            // Only a press that starts here counts: the long press that
            // opened the menu lifts after it, and is no tap on it.
            menu_held_ = at(event.x, event.y);
            if (!menu_held_ && !inside(menu_pane(), event.x, event.y)) {
                close_menu();  // a tap beside it: as Cancel
            }
            break;
        case PointerAction::move:
            if (menu_held_ && at(event.x, event.y) != menu_held_) {
                menu_held_.reset();
            }
            break;
        case PointerAction::up:
            if (menu_held_ && at(event.x, event.y) == menu_held_) {
                const std::size_t button = *menu_held_;
                menu_held_.reset();
                menu_tap(button);
            }
            menu_held_.reset();
            break;
        case PointerAction::cancel:
            menu_held_.reset();
            break;
    }
    return true;
}

void TerminalView::menu_tap(std::size_t button) noexcept {
    if (!menu_) {
        return;
    }
    const auto which = static_cast<std::int64_t>(*menu_);
    auto& telegraph = stage_.telegraph();
    if (renaming_) {
        if (button == 0) {
            const std::string request = std::to_string(which) + "\t" + rename_text_;
            static_cast<void>(telegraph.do_(addresses::rename_session, std::string_view(request)));
        }
        close_menu();
        return;
    }
    switch (button) {
        case 0:  // Rename: a field, the keyboard up
            renaming_ = true;
            rename_text_ = *menu_ < sessions_.size() ? sessions_[*menu_].label : std::string();
            stage_.show_keyboard(true);
            return;
        case 1:  // Ctrl-C, to it: shown, then the byte
        case 2:  // Ctrl-D
            static_cast<void>(telegraph.do_(addresses::session, which));
            static_cast<void>(
                telegraph.do_(addresses::input, std::string_view(button == 1 ? "\x03" : "\x04")));
            break;
        case 3:
            static_cast<void>(telegraph.do_(addresses::close_session, which));
            break;
        default:
            break;
    }
    close_menu();
}

void TerminalView::close_menu() noexcept {
    if (renaming_) {
        stage_.show_keyboard(false);
    }
    menu_.reset();
    menu_held_.reset();
    renaming_ = false;
    rename_text_.clear();
}

// ---- the right drawer: an app's session's actions ----------------------------

bool TerminalView::has_actions() const noexcept {
    const Drawer& d = the_drawer();
    if (d.actions_for.empty() || d.actions.empty() || shown_session_ >= sessions_.size()) {
        return false;
    }
    return sessions_[shown_session_].name.starts_with(d.actions_for);
}

sq::gui::Rectangle TerminalView::actions_pane() const noexcept {
    const float w = std::min(width() * 0.75F, drawer_width_units);
    return {width() - w, 0.0F, w, height()};
}

sq::gui::Rectangle TerminalView::action_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle pane = actions_pane();
    const float step = button_height_units + drawer_margin_units;
    return {pane.x + drawer_margin_units,
            (drawer_margin_units * 4.0F) + (static_cast<float>(i) * step),
            pane.width - (drawer_margin_units * 2.0F), button_height_units};
}

std::optional<std::size_t> TerminalView::action_at(float x, float y) const noexcept {
    for (std::size_t i = 0; i < the_drawer().actions.size(); ++i) {
        if (inside(action_button(i), x, y)) {
            return i;
        }
    }
    return std::nullopt;
}

void TerminalView::paint_actions(sq::gui::Painter& painter, float x0, float y0) const {
    if (!actions_open_) {
        return;
    }
    painter.fill_rectangle({x0, y0, width(), height()}, drawer_shade_color);
    const sq::gui::Rectangle pane = actions_pane();
    painter.fill_rectangle({x0 + pane.x, y0 + pane.y, pane.width, pane.height}, bar_color);
    const std::string_view title = shown_session_ < sessions_.size()
                                       ? std::string_view(sessions_[shown_session_].label)
                                       : std::string_view("Actions");
    painter.draw_text(title, x0 + pane.x + drawer_margin_units, y0 + drawer_margin_units,
                      bar_text_color);
    const auto& actions = the_drawer().actions;
    for (std::size_t i = 0; i < actions.size(); ++i) {
        const sq::gui::Rectangle button = action_button(i);
        if (button.y + button.height > height() - drawer_margin_units) {
            break;  // no room for more
        }
        const sq::gui::Rectangle at{x0 + button.x, y0 + button.y, button.width, button.height};
        painter.fill_rectangle(at, action_held_ == i ? bar_pressed_color : drawer_button_color);
        const sq::gui::Size size = painter.measure_text(actions[i].label);
        painter.draw_text(actions[i].label, at.x + ((at.width - size.width) * 0.5F),
                          at.y + ((at.height - size.height) * 0.5F), bar_text_color);
    }
}

bool TerminalView::actions_pointer(const sq::gui::PointerEvent& event) noexcept {
    using sq::gui::PointerAction;
    if (actions_open_) {
        switch (event.action) {
            case PointerAction::down:
                actions_press_ = true;
                drawer_x_ = event.x;
                drawer_y_ = event.y;
                action_held_ = action_at(event.x, event.y);
                break;
            case PointerAction::move:
                if (actions_press_ && event.x - drawer_x_ > drawer_swipe_units) {
                    actions_open_ = false;  // swiped back out, to the right
                    actions_press_ = false;
                    action_held_.reset();
                } else if (action_held_ && action_at(event.x, event.y) != action_held_) {
                    action_held_.reset();
                }
                break;
            case PointerAction::up:
            case PointerAction::cancel:
                if (actions_press_ && event.action == PointerAction::up) {
                    if (action_held_ && action_at(event.x, event.y) == action_held_) {
                        const auto& actions = the_drawer().actions;
                        actions_open_ = false;
                        if (*action_held_ < actions.size()) {
                            send(actions[*action_held_].input);
                        }
                    } else if (!inside(actions_pane(), event.x, event.y)) {
                        actions_open_ = false;  // a tap beside it puts it away
                    }
                }
                actions_press_ = false;
                action_held_.reset();
                break;
        }
        return true;
    }
    if (drawer_open_ || !has_actions()) {
        right_edge_press_ = false;
        return false;
    }
    switch (event.action) {
        case PointerAction::down:
            right_edge_press_ = event.x > width() - drawer_edge_units && !selecting_ && !bar_shown_;
            drawer_x_ = event.x;
            drawer_y_ = event.y;
            return false;
        case PointerAction::move: {
            if (!right_edge_press_) {
                return false;
            }
            const float dx = drawer_x_ - event.x;
            const float dy = event.y - drawer_y_;
            if (dx > drawer_swipe_units && std::abs(dy) < dx) {
                actions_open_ = true;  // swiped in: the rest of this touch is the drawer's
                right_edge_press_ = false;
                edge_press_ = false;
                pressing_ = false;
                dragging_ = false;
                moved_ = true;
                if (program_touch_) {
                    program_.stop();
                    program_touch_ = false;
                }
                return true;
            }
            if (std::abs(dy) > drawer_swipe_units || dx < -slop_units) {
                right_edge_press_ = false;
            }
            return false;
        }
        case PointerAction::up:
        case PointerAction::cancel:
            right_edge_press_ = false;
            return false;
    }
    return false;
}

void TerminalView::paint_selection(sq::gui::Painter& painter, float x0, float y0) const {
    if (selecting_) {
        const auto [first, last] = ends();
        for (const bool is_first : {true, false}) {
            const auto at = handle_at(is_first ? first : last, is_first);
            if (!at) {
                continue;
            }
            const auto [hx, hy] = *at;
            // A stem from the line down to a square.
            painter.fill_rectangle({x0 + hx - 1.0F, y0 + hy - handle_units, 2.0F, handle_units},
                                   handle_color);
            painter.fill_rectangle({x0 + hx - (handle_units * 0.5F),
                                    y0 + hy - (handle_units * 0.5F), handle_units, handle_units},
                                   handle_color);
        }
    }
    if (!bar_shown_ || grabbing_) {
        return;
    }
    const Bar buttons = bar();
    const auto draw = [&](const sq::gui::Rectangle& r, std::string_view label, Button which) {
        if (r.width <= 0.0F) {
            return;
        }
        const sq::gui::Rectangle at{x0 + r.x, y0 + r.y, r.width, r.height};
        painter.fill_rectangle(at, pressed_ == which ? bar_pressed_color : bar_color);
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, at.x + ((at.width - size.width) * 0.5F),
                          at.y + ((at.height - size.height) * 0.5F), bar_text_color);
    };
    draw(buttons.copy, "Copy", Button::copy);
    draw(buttons.paste, "Paste", Button::paste);
}

bool TerminalView::pointer_event(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    if (menu_) {
        return menu_pointer(event);
    }
    if (actions_pointer(event) || drawer_pointer(event)) {
        return true;
    }
    // A full-screen program's touch is the program pane's, from the press to
    // the lift (a program that starts or ends under the finger does not split
    // a touch between them).
    if (event.action == PointerAction::down) {
        program_touch_ = view_ && ProgramPane::wanted(view_->modes()) && !selecting_ && !bar_shown_;
        if (program_touch_) {
            // Held still, it may yet be a long press: the terminal's selection,
            // as in Termux (the pane sends nothing until the finger moves or lifts).
            press_x_ = event.x;
            press_y_ = event.y;
            held_ = 0.0;
            moved_ = false;
            pressing_ = true;
        }
    }
    if (program_touch_ && view_) {
        if (event.action == PointerAction::move &&
            std::hypot(event.x - press_x_, event.y - press_y_) > slop_units) {
            moved_ = true;
        } else if (event.action != PointerAction::move) {
            pressing_ = false;
        }
        std::string out;
        program_.pointer(event, view_->modes(),
                         {.cell_w = cell_w_,
                          .cell_h = cell_h_,
                          .columns = view_->columns(),
                          .rows = view_->rows()},
                         out);
        to_program(out);
        if (event.action == PointerAction::up || event.action == PointerAction::cancel) {
            program_touch_ = false;
        }
        return true;
    }
    switch (event.action) {
        case PointerAction::down: {
            press_x_ = event.x;
            press_y_ = event.y;
            drag_y_ = event.y;
            drag_rest_ = 0.0F;
            dragging_ = false;
            moved_ = false;
            held_ = 0.0;
            pressed_ = bar_shown_ ? button_at(event.x, event.y) : Button::none;
            if (pressed_ != Button::none) {
                return true;
            }
            // A handle: the finger takes that end, the other one stays.
            if (selecting_) {
                const auto [first, last] = ends();
                for (const bool is_first : {true, false}) {
                    const auto at = handle_at(is_first ? first : last, is_first);
                    if (at && std::hypot(event.x - at->first, event.y - at->second) <
                                  handle_reach_units) {
                        anchor_ = is_first ? last : first;
                        head_ = is_first ? first : last;
                        grabbing_ = true;
                        // The finger is below the line it moves: by as
                        // much as it is below that line's middle now.
                        const float line_middle =
                            at->second - (handle_units * 0.5F) - 2.0F - (cell_h_ * 0.5F);
                        grab_offset_ = event.y - line_middle;
                        word_held_ = false;
                        finger_x_ = event.x;
                        finger_y_ = event.y;
                        return true;
                    }
                }
            }
            pressing_ = true;
            return true;  // the Ui focuses it; the keyboard waits for a two-finger tap
        }
        case PointerAction::move: {
            if (pressed_ != Button::none) {
                return true;
            }
            if (grabbing_) {
                finger_x_ = event.x;
                finger_y_ = event.y;
                follow_finger(0.0);
                return true;
            }
            if (std::abs(event.x - press_x_) > slop_units ||
                std::abs(event.y - press_y_) > slop_units) {
                moved_ = true;
                pressing_ = false;
            }
            if (cell_h_ <= 0.0F || !view_) {
                return true;
            }
            drag_rest_ += event.y - drag_y_;
            drag_y_ = event.y;
            if (!dragging_ && std::abs(drag_rest_) < cell_h_ * 0.5F) {
                return true;
            }
            dragging_ = true;
            moved_ = true;
            pressing_ = false;
            const auto lines = static_cast<std::int64_t>(drag_rest_ / cell_h_);
            if (lines != 0) {
                drag_rest_ -= static_cast<float>(lines) * cell_h_;
                const auto most = static_cast<std::int64_t>(view_->history_size());
                const std::int64_t back = std::clamp<std::int64_t>(scrolled_ + lines, 0, most);
                if (back != scrolled_) {
                    scrolled_ = back;
                    static_cast<void>(stage_.telegraph().do_(addresses::scroll, scrolled_));
                }
            }
            return true;
        }
        case PointerAction::up:
        case PointerAction::cancel: {
            const bool up = event.action == PointerAction::up;
            const bool tapped = pressing_ && !moved_;
            pressing_ = false;
            dragging_ = false;
            if (pressed_ != Button::none) {
                const Button which = pressed_;
                pressed_ = Button::none;
                if (up && button_at(event.x, event.y) == which) {
                    if (which == Button::copy) {
                        copy_selection();
                    } else {
                        start_paste();
                    }
                    clear_selection();
                }
                return true;
            }
            if (grabbing_) {
                grabbing_ = false;
                bar_line_ = ends().first.line;
                bar_x_ = finger_x_;  // over where the finger left the selection
                bar_shown_ = true;   // shown again where the selection is now
                paste_only_ = false;
                return true;
            }
            if (up && tapped && (selecting_ || bar_shown_)) {
                clear_selection();  // a tap anywhere else puts it away
            }
            return true;
        }
    }
    return true;
}

bool TerminalView::pinch(const sq::gui::PinchEvent& event) {
    using sq::gui::PinchPhase;
    if (font_percent == 0) {
        return false;  // not fitted yet: the UI's zoom, as anywhere
    }
    if (event.phase == PinchPhase::begin) {
        pinch_start_ = font_percent;
        pinch_began_ = std::chrono::steady_clock::now();
        pinch_moved_ = false;
        return true;
    }
    if (event.phase == PinchPhase::change) {
        pinch_moved_ = true;  // past the Stage's slop: a pinch
    }
    // Two fingers down and up again, not spread: the soft keyboard up or away.
    constexpr auto tap_time = std::chrono::milliseconds(400);
    if (event.phase == PinchPhase::end && !pinch_moved_ &&
        std::chrono::steady_clock::now() - pinch_began_ < tap_time) {
        stage_.toggle_keyboard();
        return true;
    }
    const int percent = to_font_step(static_cast<float>(pinch_start_) * event.scale);
    if (percent != font_percent) {
        font_percent = percent;
        scale_ = 0.0F;  // made again at the next frame, at the new size
        fit();
    }
    if (event.phase == PinchPhase::end && font_percent != pinch_start_) {
        if (sq::files::FileSystem* files = stage_.files()) {
            keep_font(*files, font_percent);  // once a pinch, as the fingers lift
        }
    }
    return true;
}

sq::term::TextPoint TerminalView::point_at(float x, float y) const noexcept {
    if (!view_ || cell_w_ <= 0.0F || cell_h_ <= 0.0F) {
        return {};
    }
    const auto rows = std::min<std::uint16_t>(view_->rows(), rows_);
    const auto columns = std::min<std::uint16_t>(view_->columns(), columns_);
    const auto row = static_cast<std::uint16_t>(std::clamp(
        std::floor(y / cell_h_), 0.0F, static_cast<float>(std::max(rows, std::uint16_t{1}) - 1)));
    const auto column = static_cast<std::uint16_t>(
        std::clamp(std::floor(x / cell_w_), 0.0F,
                   static_cast<float>(std::max(columns, std::uint16_t{1}) - 1)));
    return {.line = view_->top_line() + row, .column = column};
}

std::optional<std::pair<sq::term::TextPoint, sq::term::TextPoint>> TerminalView::word_at(
    sq::term::TextPoint at) const noexcept {
    if (!view_ || at.line < view_->top_line() || at.line >= view_->top_line() + view_->rows()) {
        return std::nullopt;
    }
    const std::span<const sq::term::Cell> cells =
        view_->row(static_cast<std::uint16_t>(at.line - view_->top_line()));
    if (at.column >= cells.size() || !word_cell(cells[at.column])) {
        return std::nullopt;
    }
    std::uint16_t first = at.column;
    while (first > 0 && word_cell(cells[first - 1])) {
        --first;
    }
    std::uint16_t last = at.column;
    while (last + 1U < cells.size() && word_cell(cells[last + 1U])) {
        ++last;
    }
    return std::pair{sq::term::TextPoint{.line = at.line, .column = first},
                     sq::term::TextPoint{.line = at.line, .column = last}};
}

std::pair<sq::term::TextPoint, sq::term::TextPoint> TerminalView::ends() const noexcept {
    return head_ < anchor_ ? std::pair{head_, anchor_} : std::pair{anchor_, head_};
}

std::optional<std::pair<float, float>> TerminalView::handle_at(sq::term::TextPoint end,
                                                               bool first) const noexcept {
    if (!view_ || end.line < view_->top_line() ||
        end.line >= view_->top_line() + std::min<std::uint16_t>(view_->rows(), rows_)) {
        return std::nullopt;
    }
    const auto row = static_cast<float>(end.line - view_->top_line());
    // The first end's handle at its cell's left, the last's at its right.
    const float x = (static_cast<float>(end.column) + (first ? 0.0F : 1.0F)) * cell_w_;
    const float y = ((row + 1.0F) * cell_h_) + (handle_units * 0.5F) + 2.0F;
    return std::pair{x, y};
}

TerminalView::Bar TerminalView::bar() const noexcept {
    const float bar_width = button_width_units * (paste_only_ ? 1.0F : 2.0F);
    float y = 0.0F;
    if (view_ && bar_line_ >= view_->top_line()) {
        const auto row = static_cast<float>(bar_line_ - view_->top_line());
        y = (row * cell_h_) - button_height_units - bar_gap_units;
        if (y < 0.0F) {
            // No room above the line: below it, under the handles.
            y = ((row + 1.0F) * cell_h_) + handle_units + bar_gap_units;
        }
    }
    y = std::clamp(y, 0.0F, std::max(0.0F, height() - button_height_units));
    const float x =
        std::clamp(bar_x_ - (bar_width * 0.5F), 0.0F, std::max(0.0F, width() - bar_width));
    Bar out;
    if (paste_only_) {
        out.paste = {x, y, button_width_units, button_height_units};
    } else {
        out.copy = {x, y, button_width_units, button_height_units};
        out.paste = {x + button_width_units, y, button_width_units, button_height_units};
    }
    return out;
}

TerminalView::Button TerminalView::button_at(float x, float y) const noexcept {
    const Bar buttons = bar();
    if (inside(buttons.copy, x, y)) {
        return Button::copy;
    }
    if (inside(buttons.paste, x, y)) {
        return Button::paste;
    }
    return Button::none;
}

void TerminalView::long_press() noexcept {
    pressing_ = false;
    const sq::term::TextPoint at = point_at(press_x_, press_y_);
    if (const auto word = word_at(at)) {
        anchor_ = word->first;
        head_ = word->second;
        selecting_ = true;
        // The finger still down moves the end, as it does in Termux.
        grabbing_ = true;
        grab_offset_ = 0.0F;
        finger_x_ = press_x_;
        finger_y_ = press_y_;
        word_held_ = true;  // the word stays whole until the finger leaves it
        bar_shown_ = false;
        paste_only_ = false;
    } else {
        selecting_ = false;
        bar_line_ = at.line;
        bar_x_ = press_x_;
        bar_shown_ = true;
        paste_only_ = true;
    }
}

void TerminalView::follow_finger(double delta_seconds) noexcept {
    if (!grabbing_ || !view_ || cell_h_ <= 0.0F) {
        return;
    }
    const float y = finger_y_ - grab_offset_;
    // At the top or bottom edge: a line at a time, back or forward.
    int step = 0;
    if (y < cell_h_ * 0.5F) {
        step = 1;
    } else if (y > height() - (cell_h_ * 0.5F)) {
        step = -1;
    }
    scroll_wait_ += delta_seconds;
    if (step != 0 && scroll_wait_ >= edge_scroll_seconds) {
        scroll_wait_ = 0.0;
        const auto most = static_cast<std::int64_t>(view_->history_size());
        const std::int64_t back = std::clamp<std::int64_t>(scrolled_ + step, 0, most);
        if (back != scrolled_) {
            scrolled_ = back;
            static_cast<void>(stage_.telegraph().do_(addresses::scroll, scrolled_));
        }
    }
    // A long press's word stays whole until the finger leaves it.
    const sq::term::TextPoint at = point_at(finger_x_, y);
    if (word_held_) {
        if (at.line == anchor_.line && at.column >= anchor_.column && at.column <= head_.column) {
            return;
        }
        word_held_ = false;
    }
    head_ = at;
}

void TerminalView::clear_selection() noexcept {
    selecting_ = false;
    grabbing_ = false;
    word_held_ = false;
    bar_shown_ = false;
    paste_only_ = false;
    pressed_ = Button::none;
}

void TerminalView::copy_selection() noexcept {
    if (!selecting_) {
        return;
    }
    const auto [first, last] = ends();
    std::array<char, 96> text{};
    const int n = std::snprintf(
        text.data(), text.size(), "%llu %u %llu %u", static_cast<unsigned long long>(first.line),
        static_cast<unsigned>(first.column), static_cast<unsigned long long>(last.line),
        static_cast<unsigned>(last.column));
    if (n > 0) {
        static_cast<void>(stage_.telegraph().do_(
            addresses::copy, std::string_view(text.data(), static_cast<std::size_t>(n))));
    }
}

void TerminalView::start_paste() noexcept {
    sq::app::ClipboardService* clipboard = stage_.clipboard();
    if (clipboard == nullptr || !paste_.empty() ||
        stage_.telegraph().value(addresses::completed).value_or(false)) {
        return;
    }
    // Read whole: the size, then the text (twice more if it changed between).
    std::string text;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const std::size_t size = clipboard->text({});
        text.assign(size, '\0');
        if (clipboard->text(text) == size) {
            break;
        }
        text.clear();
    }
    if (text.empty()) {
        return;
    }
    const sq::term::TerminalModes modes = view_ ? view_->modes() : sq::term::TerminalModes{};
    paste_.assign(sq::term::paste_text(text, modes, {}), '\0');
    static_cast<void>(sq::term::paste_text(text, modes, paste_));
    pasted_ = 0;
    scrolled_ = 0;  // the Shell goes back to the prompt for input
    send_paste();
}

void TerminalView::send_paste() noexcept {
    // As much as the rings take now; the rest at the next frame.
    while (pasted_ < paste_.size()) {
        const std::size_t n = std::min(paste_.size() - pasted_, paste_piece);
        const sq::messaging::DoResult sent =
            stage_.telegraph().do_(addresses::input, std::string_view(paste_).substr(pasted_, n));
        if (sent.result != sq::messaging::SendResult::sent) {
            break;
        }
        pasted_ += n;
    }
    if (!paste_.empty() && pasted_ >= paste_.size()) {
        std::string().swap(paste_);  // its memory back
        pasted_ = 0;
    }
}

bool TerminalView::key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) {
    if (renaming_) {
        using sq::app::Key;
        if (key == Key::backspace) {
            while (!rename_text_.empty() &&
                   (static_cast<unsigned char>(rename_text_.back()) & 0xC0U) == 0x80U) {
                rename_text_.pop_back();
            }
            if (!rename_text_.empty()) {
                rename_text_.pop_back();
            }
        } else if (key == Key::enter) {
            menu_tap(0);  // Save
        } else if (key == Key::escape) {
            close_menu();
        }
        return true;
    }
    const sq::term::TerminalModes modes = view_ ? view_->modes() : sq::term::TerminalModes{};
    const sq::term::KeyBytes bytes = sq::term::key_bytes(key, modifiers, modes);
    if (bytes.empty()) {
        return false;
    }
    send(bytes.view());
    return true;
}

bool TerminalView::text_input(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    if (renaming_) {
        for (const char c : text) {
            if (c == '\n' || c == '\r') {
                menu_tap(0);  // Enter: Save
                return true;
            }
        }
        rename_text_ += text;
        return true;
    }
    send(text);
    return true;
}

bool TerminalView::key_text(std::string_view text, sq::app::KeyModifiers modifiers) {
    if (renaming_) {
        return text_input(text);
    }
    const sq::term::KeyBytes bytes = sq::term::key_text_bytes(text, modifiers);
    if (bytes.empty()) {
        return false;
    }
    send(bytes.view());
    return true;
}

void TerminalView::input_event(sq::gui::InputEvent& event) {
    // A key arrives as itself (key_down) and as a navigation: the second is
    // the terminal's too, or Tab and the arrows would move the focus away.
    if (event.type == sq::gui::InputType::navigation) {
        event.handle();
        event.stop();
        return;
    }
    sq::gui::Widget::input_event(event);
}

void TerminalView::to_program(std::string_view bytes) noexcept {
    if (bytes.empty() || stage_.telegraph().value(addresses::completed).value_or(false)) {
        return;
    }
    static_cast<void>(stage_.telegraph().do_(addresses::input, bytes));
}

void TerminalView::send(std::string_view bytes) noexcept {
    if (stage_.telegraph().value(addresses::completed).value_or(false)) {
        // The shown session has ended: Enter closes it (sqterm, with the last
        // one), the rest is dropped.
        if (bytes.find_first_of("\r\n") != std::string_view::npos) {
            if (sessions_.size() > 1) {
                static_cast<void>(stage_.telegraph().do_(
                    addresses::close_session, static_cast<std::int64_t>(shown_session_)));
            } else {
                quit_app();
            }
        }
        return;
    }
    if (scrolled_ != 0) {
        scrolled_ = 0;  // the Shell goes back to the prompt for a key
    }
    if (selecting_ || bar_shown_) {
        clear_selection();  // typing puts a selection away
    }
    static_cast<void>(stage_.telegraph().do_(addresses::input, bytes));
}

}  // namespace sqterm
