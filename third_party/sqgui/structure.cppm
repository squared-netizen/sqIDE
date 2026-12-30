// sqgui.structure: the editor's named commands on a layout's text: insert,
// remove, duplicate, move, nudge, wrap, unwrap, a column, how a widget takes
// its cell. Each takes the file's text and a place in it, and gives the whole
// new text (every byte it does not touch kept: sqgui.edit), what to select
// afterwards, and what was done, in words for an undo's label.
//
// One set for every face: sqgui's command line, and sqIDE's editor, which
// carries this module (docs/plans/gui-editor.md, Sprint 4).
//
// A place is a path (sqgui.edit's): a widget's (`rows[1][0]`,
// `rows[3][0].nodes[2]`, a scroll's `.node`, a list's `.row`) or a row's
// (`rows[1]`). What each command does to the rows around it:
//
//   - A row holds one widget or more. The last one leaving takes its row
//     with it; nothing leaves an empty row behind.
//   - A nudge up or down goes one step you can see: a widget among others
//     gets a row of its own there; one alone in its row joins the next one
//     (its end going up, its start going down). So the four arrows reach
//     every place, and the opposite arrow undoes each.
//   - Put into an empty cell (a space), a widget takes the cell's keys.
//
// Nothing here checks what a layout may hold: the caller compiles the text as
// the build does (sqgui.reading, squared's LayoutBook) and keeps the old one
// when it is refused.

export module sqgui.structure;

import sqgui.edit;
import std;

export namespace sqgui {

/// A command's result: the text, the place to select ("" for none), and what
/// was done ("Moved button \"Roll\" up").
struct Change {
  std::string text;
  std::string select;
  std::string did;
};
using Changed = std::expected<Change, std::string>;

/// Where something goes, beside a widget or a row: before or after it in its
/// list, in a new row above or below its row, or into it (an empty cell's
/// place; a container's or a row's end).
enum class Where : std::uint8_t { before, after, above, below, into };
enum class Direction : std::uint8_t { left, right, up, down };
/// What a widget is wrapped in.
enum class Wrap : std::uint8_t { table, flow, scroll, stack };
/// How wide (or tall) a widget is in its cell: its own size; its column's (or
/// row's); or that, with the column taking the spare room.
enum class Sizing : std::uint8_t { hug, fill, grow };
enum class Axis : std::uint8_t { x, y };

// --- places ----------------------------------------------------------------

/// An element of a list: the list's path and where in it.
struct Place {
  std::string list;
  std::size_t index = 0;
  bool operator==(const Place &) const = default;
};
/// "rows[1][0]" as "rows[1]" and 0; nothing for one that is in no list (a
/// scroll's node).
[[nodiscard]] std::optional<Place> place_of(std::string_view path);
[[nodiscard]] std::string path_of(const Place &place);
/// Whether `path` is a row ("rows[1]"), not a widget.
[[nodiscard]] bool is_row(std::string_view path);
/// A table cell's row: "rows[1][0]" as {"rows", 1}; nothing for a widget in
/// no table's row, or for a row.
[[nodiscard]] std::optional<Place> row_of(std::string_view path);
/// The place holding `path`: a cell's row, a row's table, a widget in a flow
/// its flow; "" for a row of the layout itself.
[[nodiscard]] std::string holder_of(std::string_view path);
/// `path` as it reads once an element goes in at `at` / is taken out of it.
[[nodiscard]] std::string shifted(std::string_view path, const Place &at);
[[nodiscard]] std::string closed(std::string_view path, const Place &gone);

/// A widget's or a row's words: `button "Roll"`, `row 2`, `slider`.
[[nodiscard]] std::string words_of(std::string_view text,
                                   std::string_view path);

// --- the commands ------------------------------------------------------------

/// Put `node` (a widget's JSON) in, `where` of `at`; with `at` empty, in a
/// new row at the layout's end.
[[nodiscard]] Changed insert_at(std::string_view text, std::string_view at,
                                Where where, std::string_view node);
/// Take a widget or a row out.
[[nodiscard]] Changed remove_at(std::string_view text, std::string_view path);
/// The same again, after it.
[[nodiscard]] Changed duplicate(std::string_view text, std::string_view path);
/// `from` (a widget or a row) moved to `where` of `to`.
[[nodiscard]] Changed move_to(std::string_view text, std::string_view from,
                              std::string_view to, Where where);
/// One step.
[[nodiscard]] Changed nudge(std::string_view text, std::string_view path,
                            Direction direction);
/// A widget in a container of its own, which takes its cell's keys; a row's
/// widgets in one (a row of its own: a table or a flow).
[[nodiscard]] Changed wrap(std::string_view text, std::string_view path,
                           Wrap in);
/// A container's content in its place.
[[nodiscard]] Changed unwrap(std::string_view text, std::string_view path);
/// An empty column after (or before) the cell's; the cell's own row always
/// gets a space, another only where it has cells past it.
[[nodiscard]] Changed add_column(std::string_view text, std::string_view cell,
                                 bool after);
/// The cell's column, out of every row; a wider cell over it one narrower.
[[nodiscard]] Changed remove_column(std::string_view text,
                                    std::string_view cell);

/// How the widget at `path` takes its cell along `axis`, as its keys say.
[[nodiscard]] Sizing sizing_of(std::string_view text, std::string_view path,
                               Axis axis);
[[nodiscard]] Changed set_sizing(std::string_view text, std::string_view path,
                                 Axis axis, Sizing sizing);
/// `key` of the thing at `path` ("" for the file) set to `value` (JSON), or
/// taken out when `value` is empty.
[[nodiscard]] Changed set_key(std::string_view text, std::string_view path,
                              std::string_view key, std::string_view value);

} // namespace sqgui

namespace sqgui {

namespace {

using Text = std::expected<std::string, std::string>;

[[nodiscard]] std::vector<Step> steps(std::string_view path) {
  return parse_path(path).value_or(std::vector<Step>{});
}

/// The bytes at `path`; nothing when nothing is there.
[[nodiscard]] std::optional<std::string> value_at(std::string_view text,
                                                  std::string_view path) {
  const auto found = find_value(text, steps(path));
  if (!found) {
    return std::nullopt;
  }
  return std::string(text.substr(found->begin, found->end - found->begin));
}

[[nodiscard]] std::string key_of(std::string_view path, std::string_view key) {
  return path.empty() ? std::string(key)
                      : std::string(path) + "." + std::string(key);
}

/// A string at `path`, its quotes off (escapes as they are: for words shown).
[[nodiscard]] std::string string_at(std::string_view text,
                                    std::string_view path) {
  const auto value = value_at(text, path);
  return value && value->size() >= 2 && value->front() == '"'
             ? value->substr(1, value->size() - 2)
             : std::string();
}

[[nodiscard]] std::string type_at(std::string_view text,
                                  std::string_view path) {
  const std::string type = string_at(text, key_of(path, "type"));
  return type.empty() ? std::string("label") : type;
}

[[nodiscard]] bool true_at(std::string_view text, std::string_view path) {
  return value_at(text, path) == "true";
}

[[nodiscard]] std::size_t size_at(std::string_view text,
                                  std::string_view list) {
  return list_size(text, steps(list)).value_or(0);
}

[[nodiscard]] Text put(std::string_view text, const Place &at,
                       std::string_view value) {
  return insert_value(text, steps(path_of(at)), value);
}
[[nodiscard]] Text take(std::string_view text, const Place &at) {
  return remove_value(text, steps(path_of(at)));
}
[[nodiscard]] Text set(std::string_view text, std::string_view path,
                       std::string_view value) {
  return set_value(text, steps(path), value);
}

/// The keys that say how a widget sits in its cell.
constexpr std::array<std::string_view, 10> cell_keys{
    "grow",   "grow_x", "grow_y", "fill",  "fill_x",
    "fill_y", "pad",    "span",   "align", "when"};

/// `object` (JSON) without its cell keys, and those keys as they were.
struct Parted {
  std::string object;
  std::vector<std::pair<std::string_view, std::string>> keys;
};
[[nodiscard]] Parted parted(std::string object) {
  Parted out;
  out.object = std::move(object);
  for (const std::string_view key : cell_keys) {
    if (auto value = value_at(out.object, key)) {
      out.keys.emplace_back(key, std::move(*value));
      if (auto without = unset_value(out.object, steps(key))) {
        out.object = std::move(*without);
      }
    }
  }
  return out;
}
[[nodiscard]] std::string
with_keys(std::string object,
          const std::vector<std::pair<std::string_view, std::string>> &keys) {
  for (const auto &[key, value] : keys) {
    if (auto set_one = set(object, key, value)) {
      object = std::move(*set_one);
    }
  }
  return object;
}

/// What is at `path` taken out, its row with it when it was the last in it.
struct Taken {
  std::string text;
  /// What went: the element, or its row. Nothing when a space took its place.
  std::optional<Place> gone;
};
[[nodiscard]] std::expected<Taken, std::string>
taken_out(std::string_view text, std::string_view path) {
  constexpr std::string_view space = R"({"type": "space"})";
  std::optional<Place> at = place_of(path);
  if (!at) { // a scroll's or a list's one widget: never without one
    return set(text, path, space).transform([](std::string t) {
      return Taken{std::move(t), std::nullopt};
    });
  }
  if (const auto row = row_of(path); row && size_at(text, at->list) == 1) {
    at = row;
  }
  // A nested table's last row: an empty cell stays, so the table does.
  if (is_row(path_of(*at)) && at->list != "rows" &&
      size_at(text, at->list) == 1) {
    return set(text, path_of(*at), "[" + std::string(space) + "]")
        .transform(
            [](std::string t) { return Taken{std::move(t), std::nullopt}; });
  }
  return take(text, *at).transform(
      [&](std::string t) { return Taken{std::move(t), at}; });
}

[[nodiscard]] Changed failed(std::string why) {
  return std::unexpected(std::move(why));
}

/// A cell's column in its table (what comes before it, by spans), and its span.
[[nodiscard]] std::size_t span_at(std::string_view text,
                                  std::string_view cell) {
  std::size_t span = 1;
  if (const auto value = value_at(text, key_of(cell, "span"))) {
    std::from_chars(value->data(), value->data() + value->size(), span);
  }
  return std::max<std::size_t>(span, 1);
}

} // namespace

// --- places ----------------------------------------------------------------

std::optional<Place> place_of(std::string_view path) {
  if (path.empty() || path.back() != ']') {
    return std::nullopt;
  }
  const std::size_t open = path.rfind('[');
  if (open == std::string_view::npos) {
    return std::nullopt;
  }
  std::size_t index = 0;
  const char *const last = path.data() + path.size() - 1;
  const auto [end, error] =
      std::from_chars(path.data() + open + 1, last, index);
  if (error != std::errc() || end != last) {
    return std::nullopt;
  }
  return Place{std::string(path.substr(0, open)), index};
}

std::string path_of(const Place &place) {
  return std::format("{}[{}]", place.list, place.index);
}

bool is_row(std::string_view path) {
  const auto at = place_of(path);
  return at && (at->list == "rows" || at->list.ends_with(".rows"));
}

std::optional<Place> row_of(std::string_view path) {
  const auto at = place_of(path);
  return at && is_row(at->list) ? place_of(at->list) : std::nullopt;
}

std::string holder_of(std::string_view path) {
  if (const auto row = row_of(path)) {
    return path_of(*row);
  }
  // A row's table, a flow's widget's flow, a scroll's node's scroll: up to
  // the last dot.
  const std::size_t dot = path.rfind('.');
  return dot == std::string_view::npos ? std::string()
                                       : std::string(path.substr(0, dot));
}

namespace {
/// `path`'s index in `list`, and what follows it.
[[nodiscard]] std::optional<std::pair<std::size_t, std::string_view>>
index_in(std::string_view path, std::string_view list) {
  if (!path.starts_with(list) || path.size() <= list.size() ||
      path[list.size()] != '[') {
    return std::nullopt;
  }
  std::size_t index = 0;
  const char *const last = path.data() + path.size();
  const auto [end, error] =
      std::from_chars(path.data() + list.size() + 1, last, index);
  if (error != std::errc() || end == last || *end != ']') {
    return std::nullopt;
  }
  return std::pair{index, std::string_view(end + 1, last)};
}
} // namespace

std::string shifted(std::string_view path, const Place &at) {
  const auto found = index_in(path, at.list);
  if (!found || found->first < at.index) {
    return std::string(path);
  }
  return path_of({at.list, found->first + 1}) + std::string(found->second);
}

std::string closed(std::string_view path, const Place &gone) {
  const auto found = index_in(path, gone.list);
  if (!found || found->first <= gone.index) {
    return std::string(path);
  }
  return path_of({gone.list, found->first - 1}) + std::string(found->second);
}

std::string words_of(std::string_view text, std::string_view path) {
  if (path.empty()) {
    return "the screen";
  }
  if (is_row(path)) {
    return std::format("row {}", place_of(path)->index + 1);
  }
  std::string type = type_at(text, path);
  std::ranges::replace(type, '_', ' ');
  if (type == "space") {
    return "empty cell";
  }
  for (const std::string_view key : {"text", "name", "bind"}) {
    if (std::string said = string_at(text, key_of(path, key)); !said.empty()) {
      constexpr std::size_t most = 24;
      if (said.size() > most) {
        std::size_t cut = most;
        while (cut > 0 &&
               (static_cast<unsigned char>(said[cut]) & 0xC0U) == 0x80U) {
          --cut; // never inside a letter
        }
        said = said.substr(0, cut) + "...";
      }
      return key == "text" ? type + " \"" + said + "\"" : type + " " + said;
    }
  }
  return type;
}

// --- the commands ------------------------------------------------------------

Changed insert_at(std::string_view text, std::string_view at, Where where,
                  std::string_view node) {
  // The node's own words: read as the one thing in a file.
  const std::string alone = "{\"node\": " + std::string(node) + "}";
  const std::string did = "Added " + words_of(alone, "node");
  const auto done = [&](Text made, std::string select) -> Changed {
    return made.transform([&](std::string t) {
      return Change{std::move(t), std::move(select), did};
    });
  };
  const std::string row_of_one = "[" + std::string(node) + "]";
  if (at.empty()) {
    if (!value_at(text, "rows")) {
      return done(set(text, "rows", "[" + row_of_one + "]"), "rows[0][0]");
    }
    const Place end{"rows", size_at(text, "rows")};
    return done(put(text, end, row_of_one), path_of(end) + "[0]");
  }
  if (is_row(at)) {
    const Place row = *place_of(at);
    if (where == Where::into) {
      const Place end{std::string(at), size_at(text, at)};
      return done(put(text, end, node), path_of(end));
    }
    const bool below = where == Where::after || where == Where::below;
    const Place to{row.list, row.index + (below ? 1 : 0)};
    return done(put(text, to, row_of_one), path_of(to) + "[0]");
  }
  if (where == Where::into) {
    const std::string type = type_at(text, at);
    if (type == "space") {
      const auto there = value_at(text, at);
      return done(
          set(text, at,
              with_keys(std::string(node), parted(there.value_or("{}")).keys)),
          std::string(at));
    }
    if (type == "table") {
      const Place end{key_of(at, "rows"), size_at(text, key_of(at, "rows"))};
      return done(put(text, end, row_of_one), path_of(end) + "[0]");
    }
    if (type == "flow" || type == "stack" || type == "tabs") {
      const Place end{key_of(at, "nodes"), size_at(text, key_of(at, "nodes"))};
      return done(put(text, end, node), path_of(end));
    }
    if (type == "scroll" || type == "drawer") {
      const std::string child = key_of(at, "node");
      if (!value_at(text, child) || type_at(text, child) == "space") {
        return done(set(text, child, node), child);
      }
      return failed("a " + type +
                    " holds one widget: add to that one, or wrap it first");
    }
    return failed(words_of(text, at) + " holds no widgets");
  }
  const auto spot = place_of(at);
  if (!spot) {
    return failed(words_of(text, at) +
                  " is the only one there: wrap it in a table first");
  }
  if (where == Where::above || where == Where::below) {
    if (const auto row = row_of(at)) {
      const Place to{row->list,
                     row->index + (where == Where::below ? std::size_t{1} : 0)};
      return done(put(text, to, row_of_one), path_of(to) + "[0]");
    }
  }
  const bool later = where == Where::after || where == Where::below;
  const Place to{spot->list, spot->index + (later ? 1 : 0)};
  return done(put(text, to, node), path_of(to));
}

Changed remove_at(std::string_view text, std::string_view path) {
  if (path.empty() || !value_at(text, path)) {
    return failed("select a widget or a row first");
  }
  const std::string did = "Deleted " + words_of(text, path);
  auto taken = taken_out(text, path);
  if (!taken) {
    return failed(taken.error());
  }
  // What is near: the one that took its place, else the one before, else
  // what held it.
  std::string select = is_row(path) && !taken->gone ? std::string(path) + "[0]"
                                                    : std::string(path);
  if (taken->gone) {
    const std::size_t left = size_at(taken->text, taken->gone->list);
    if (left == 0) {
      select = holder_of(path_of(*taken->gone));
    } else {
      Place near = *taken->gone;
      near.index = std::min(near.index, left - 1);
      select = path_of(near);
      if (is_row(select) && !is_row(path)) {
        select += "[0]";
      }
    }
  }
  return Change{std::move(taken->text), std::move(select), did};
}

Changed duplicate(std::string_view text, std::string_view path) {
  const auto at = place_of(path);
  const auto value = value_at(text, path);
  if (!at || !value) {
    return failed(path.empty() ? std::string("select a widget or a row first")
                               : words_of(text, path) +
                                     " is the only one there: wrap it first");
  }
  const Place to{at->list, at->index + 1};
  return put(text, to, *value).transform([&](std::string t) {
    return Change{std::move(t), path_of(to),
                  "Duplicated " + words_of(text, path)};
  });
}

Changed move_to(std::string_view text, std::string_view from,
                std::string_view to, Where where) {
  const auto value = value_at(text, from);
  if (!value || from.empty()) {
    return failed("select what to move first");
  }
  if (to == from) {
    return failed("it is there already");
  }
  if (to.starts_with(from) &&
      (to[from.size()] == '.' || to[from.size()] == '[')) {
    return failed(words_of(text, from) + " cannot go inside itself");
  }
  const std::string did = "Moved " + words_of(text, from);
  Place spot;
  std::string moving = *value;
  bool replaced = false;
  if (is_row(from)) {
    // A row goes among rows: beside the target's.
    const auto row = is_row(to) ? place_of(to) : row_of(to);
    if (!row) {
      return failed("a row goes between rows");
    }
    spot = {row->list,
            row->index +
                (where == Where::after || where == Where::below ? 1U : 0U)};
    const Place own = *place_of(from);
    if (spot.list == own.list &&
        (spot.index == own.index || spot.index == own.index + 1)) {
      return failed("it is there already");
    }
  } else if (where == Where::into && !is_row(to) &&
             type_at(text, to) == "space") {
    moving = with_keys(parted(std::move(moving)).object,
                       parted(value_at(text, to).value_or("{}")).keys);
    replaced = true;
  } else {
    // Where an insert would put it, and what it would put there (a row of
    // its own, or the widget).
    const auto trial = insert_at(text, to, where, moving);
    if (!trial) {
      return failed(trial.error());
    }
    spot = *place_of(trial->select).or_else([] {
      return std::optional<Place>(Place{});
    });
    if (spot.list.empty()) {
      return failed("not there: wrap it first");
    }
    const auto row = row_of(trial->select);
    if (row && size_at(trial->text, spot.list) == 1) {
      moving = "[" + moving + "]";
      spot = *row;
    }
    // There already: beside itself, or a row of its own by its own row.
    const Place own =
        *place_of(from).or_else([] { return std::optional<Place>(Place{}); });
    const auto own_row = row_of(from);
    if (spot.list == own.list &&
        (spot.index == own.index || spot.index == own.index + 1)) {
      return failed("it is there already");
    }
    if (own_row && size_at(text, own.list) == 1 && spot.list == own_row->list &&
        (spot.index == own_row->index || spot.index == own_row->index + 1)) {
      return failed("it is there already");
    }
  }
  // In first, then out of where it was, which going in may have moved.
  const Text in = replaced ? set(text, to, moving) : put(text, spot, moving);
  if (!in) {
    return failed(in.error());
  }
  const std::string old = replaced ? std::string(from) : shifted(from, spot);
  auto taken = taken_out(*in, old);
  if (!taken) {
    return failed(taken.error());
  }
  std::string select = replaced ? std::string(to) : path_of(spot);
  if (is_row(select) && !is_row(from)) {
    select += "[0]";
  }
  if (taken->gone) {
    select = closed(select, *taken->gone);
  }
  return Change{std::move(taken->text), std::move(select), did};
}

Changed nudge(std::string_view text, std::string_view path,
              Direction direction) {
  const auto at = place_of(path);
  if (!at || !value_at(text, path)) {
    return failed(path.empty()
                      ? std::string("select a widget or a row first")
                      : words_of(text, path) + " is the only one there");
  }
  constexpr std::array<std::string_view, 4> names{"left", "right", "up",
                                                  "down"};
  const std::string did =
      "Moved " + words_of(text, path) + " " +
      std::string(names[static_cast<std::size_t>(direction)]);
  const auto within = [&](const Place &place, bool back) -> Changed {
    // Past one neighbour in its own list.
    const std::size_t size = size_at(text, place.list);
    if (back ? place.index == 0 : place.index + 1 >= size) {
      return failed(back ? "it is the first there" : "it is the last there");
    }
    const Place to{place.list, back ? place.index - 1 : place.index + 1};
    return move_value(text, steps(path_of(place)), steps(path_of(to)))
        .transform([&](std::string t) {
          return Change{std::move(t), path_of(to), did};
        });
  };
  const bool back = direction == Direction::left || direction == Direction::up;
  const bool across =
      direction == Direction::left || direction == Direction::right;
  if (is_row(path)) {
    if (across) {
      return failed("a row moves up and down");
    }
    return within(*at, back);
  }
  const auto row = row_of(path);
  if (!row || across) {
    return within(*at, back);
  }
  const auto told = [&](Changed made) {
    return made.transform([&](Change c) {
      c.did = did;
      return c;
    });
  };
  if (size_at(text, at->list) > 1) { // out of its row, into one of its own
    return told(
        move_to(text, path, path_of(*row), back ? Where::above : Where::below));
  }
  // Alone in its row: into the next one that way.
  const std::size_t rows = size_at(text, row->list);
  if (back ? row->index == 0 : row->index + 1 >= rows) {
    return failed(back ? "it is at the top" : "it is at the bottom");
  }
  const std::string next =
      path_of({row->list, back ? row->index - 1 : row->index + 1});
  if (back) {
    return told(move_to(text, path, next, Where::into));
  }
  return told(move_to(text, path, next + "[0]", Where::before));
}

Changed wrap(std::string_view text, std::string_view path, Wrap in) {
  constexpr std::array<std::string_view, 4> types{"table", "flow", "scroll",
                                                  "stack"};
  const std::string type(types[static_cast<std::size_t>(in)]);
  const auto value = value_at(text, path);
  if (!value || path.empty()) {
    return failed("select a widget or a row first");
  }
  const std::string did = "Wrapped " + words_of(text, path) + " in a " + type;
  const auto holding = [&](std::string_view inside, bool list) {
    // `inside`: one widget, or a row's list of them.
    const std::string many =
        list ? std::string(inside) : "[" + std::string(inside) + "]";
    std::string body;
    switch (in) {
    case Wrap::table:
      body = "\"rows\": [" + many + "]";
      break;
    case Wrap::scroll:
      body = "\"node\": " +
             (list ? "{\"type\": \"table\", \"rows\": [" + many + "]}"
                   : std::string(inside));
      break;
    default:
      body = "\"nodes\": " + many;
    }
    return "{\"type\": \"" + type + "\", " + body + "}";
  };
  if (is_row(path)) {
    const std::string made = holding(*value, true);
    const auto wide = set(made, "grow_x", "true");
    return set(text, path, "[" + wide.value_or(made) + "]")
        .transform([&](std::string t) {
          return Change{std::move(t), std::string(path) + "[0]", did};
        });
  }
  // The container takes the cell's keys. Inside, the widget keeps how it
  // takes its room, so it is as wide and as tall as it was.
  Parted parts = parted(*value);
  std::vector<std::pair<std::string_view, std::string>> kept;
  if (in == Wrap::table) {
    std::ranges::copy_if(
        parts.keys, std::back_inserter(kept), [](const auto &key) {
          return key.first.starts_with("grow") || key.first.starts_with("fill");
        });
  }
  const std::string outer = with_keys(
      holding(with_keys(std::move(parts.object), kept), false), parts.keys);
  return set(text, path, outer).transform([&](std::string t) {
    return Change{std::move(t), std::string(path), did};
  });
}

Changed unwrap(std::string_view text, std::string_view path) {
  const auto value = value_at(text, path);
  if (path.empty() || is_row(path) || !value) {
    return failed("select a table, a flow, a scroll or a stack first");
  }
  const std::string type = type_at(text, path);
  const std::string did = "Unwrapped " + words_of(text, path);
  const auto keys = parted(*value).keys;
  if (type == "scroll" || type == "drawer") {
    const auto child = value_at(text, key_of(path, "node"));
    if (!child) {
      return failed("it is empty: delete it");
    }
    // The widget takes the cell the scroll had.
    return set(text, path, with_keys(parted(*child).object, keys))
        .transform([&](std::string t) {
          return Change{std::move(t), std::string(path), did};
        });
  }
  const auto at = place_of(path);
  if (type != "table" && type != "flow" && type != "stack") {
    return failed(words_of(text, path) + " holds no widgets");
  }
  const std::string list = key_of(path, type == "table" ? "rows" : "nodes");
  const std::size_t count = size_at(text, list);
  if (count == 0) {
    return failed("it is empty: delete it");
  }
  // One widget in all: it takes the container's cell, whatever holds that.
  const bool one =
      count == 1 && (type != "table" || size_at(text, list + "[0]") == 1);
  if (one) {
    const auto child =
        value_at(text, list + (type == "table" ? "[0][0]" : "[0]"));
    return set(text, path, with_keys(parted(child.value_or("{}")).object, keys))
        .transform([&](std::string t) {
          return Change{std::move(t), std::string(path), did};
        });
  }
  if (!at) {
    return failed("its holder takes one widget, and it holds more");
  }
  // Elements put in one after another at `to`, then what was there taken out.
  const auto spill = [&](Place to, const std::string &from,
                         std::size_t n) -> Changed {
    std::string now(text);
    for (std::size_t i = 0; i < n; ++i) {
      const auto each = value_at(text, path_of({from, i}));
      auto next = put(now, {to.list, to.index + 1 + i}, each.value_or("{}"));
      if (!next) {
        return failed(next.error());
      }
      now = std::move(*next);
    }
    return take(now, to).transform(
        [&](std::string t) { return Change{std::move(t), path_of(to), did}; });
  };
  if (type != "table") {
    return spill(*at, list, count);
  }
  if (count == 1) {
    return spill(*at, list + "[0]", size_at(text, list + "[0]"));
  }
  // Rows go among rows: only from a row of its own.
  const auto row = row_of(path);
  if (!row || size_at(text, at->list) != 1) {
    return failed("it has rows of its own: give it a row to itself first");
  }
  return spill(*row, list, count);
}

Changed add_column(std::string_view text, std::string_view cell, bool after) {
  const auto row = row_of(cell);
  const auto at = place_of(cell);
  if (!row || !at) {
    return failed("select a table's cell first");
  }
  constexpr std::string_view space = R"({"type": "space"})";
  std::size_t column = after ? span_at(text, cell) : 0;
  for (std::size_t c = 0; c < at->index; ++c) {
    column += span_at(text, path_of({at->list, c}));
  }
  std::string now(text);
  std::string select;
  for (std::size_t r = 0; r < size_at(text, row->list); ++r) {
    const std::string cells = path_of({row->list, r});
    const std::size_t count = size_at(now, cells);
    std::size_t start = 0;
    std::size_t c = 0;
    for (; c < count && start < column; ++c) {
      start += span_at(now, path_of({cells, c}));
    }
    const bool own = r == row->index;
    if (start > column) { // one over both sides: it takes the new one too
      const std::string over = path_of({cells, c - 1});
      auto next =
          set(now, over + ".span", std::to_string(span_at(now, over) + 1));
      if (!next) {
        return failed(next.error());
      }
      now = std::move(*next);
      continue;
    }
    if (c == count && !own) {
      continue; // a shorter row: nothing after it to keep in line
    }
    auto next = put(now, {cells, c}, space);
    if (!next) {
      return failed(next.error());
    }
    now = std::move(*next);
    if (own) {
      select = path_of({cells, c});
    }
  }
  return Change{std::move(now), std::move(select), "Added a column"};
}

Changed remove_column(std::string_view text, std::string_view cell) {
  const auto row = row_of(cell);
  const auto at = place_of(cell);
  if (!row || !at) {
    return failed("select a table's cell first");
  }
  std::size_t column = 0;
  for (std::size_t c = 0; c < at->index; ++c) {
    column += span_at(text, path_of({at->list, c}));
  }
  std::string now(text);
  std::size_t gone_rows = 0;
  // From the last row, so one that goes moves none still to do.
  for (std::size_t r = size_at(text, row->list); r-- > 0;) {
    const std::string cells = path_of({row->list, r});
    const std::size_t count = size_at(now, cells);
    std::size_t start = 0;
    for (std::size_t c = 0; c < count; ++c) {
      const std::string each = path_of({cells, c});
      const std::size_t span = span_at(now, each);
      if (column < start + span) {
        Text next = "";
        if (span == 2) {
          next = unset_value(now, steps(each + ".span"));
        } else if (span > 2) {
          next = set(now, each + ".span", std::to_string(span - 1));
        } else {
          auto taken = taken_out(now, each);
          if (!taken) {
            return failed(taken.error());
          }
          gone_rows += taken->gone && is_row(path_of(*taken->gone)) ? 1 : 0;
          next = std::move(taken->text);
        }
        if (!next) {
          return failed(next.error());
        }
        now = std::move(*next);
        break;
      }
      start += span;
    }
  }
  // Near where it was, while something is.
  std::string select;
  if (const std::size_t rows = size_at(now, row->list); rows > 0) {
    const std::string line =
        path_of({row->list, std::min(row->index, rows - 1)});
    if (const std::size_t cells = size_at(now, line); cells > 0) {
      select = path_of({line, std::min(at->index, cells - 1)});
    }
  }
  return Change{std::move(now), std::move(select),
                std::format("Deleted column {}", column + 1)};
}

Sizing sizing_of(std::string_view text, std::string_view path, Axis axis) {
  const std::string_view one = axis == Axis::x ? "_x" : "_y";
  const auto on = [&](std::string_view key) {
    return true_at(text, key_of(path, key)) ||
           true_at(text, key_of(path, std::string(key) + std::string(one)));
  };
  return on("grow") ? Sizing::grow : on("fill") ? Sizing::fill : Sizing::hug;
}

Changed set_sizing(std::string_view text, std::string_view path, Axis axis,
                   Sizing sizing) {
  if (path.empty() || is_row(path) || !value_at(text, path)) {
    return failed("select a widget first");
  }
  const Sizing x = axis == Axis::x ? sizing : sizing_of(text, path, Axis::x);
  const Sizing y = axis == Axis::y ? sizing : sizing_of(text, path, Axis::y);
  std::string now(text);
  for (const auto &[key, what] :
       {std::pair{std::string("grow"), Sizing::grow},
        std::pair{std::string("fill"), Sizing::fill}}) {
    // One key says it: grow, grow_x or grow_y.
    const std::string wanted = x == what && y == what ? key
                               : x == what            ? key + "_x"
                               : y == what            ? key + "_y"
                                                      : std::string();
    for (const std::string_view end : {"", "_x", "_y"}) {
      const std::string each = key + std::string(end);
      const std::string at = key_of(path, each);
      const auto there = value_at(now, at);
      Text next = now;
      if (each == wanted) {
        next = there == "true" ? Text(now) : set(now, at, "true");
      } else if (there) {
        next = unset_value(now, steps(at));
      }
      if (!next) {
        return failed(next.error());
      }
      now = std::move(*next);
    }
  }
  constexpr std::array<std::string_view, 3> names{"its own size", "fill",
                                                  "grow"};
  return Change{std::move(now), std::string(path),
                std::format("{} of {}: {}",
                            axis == Axis::x ? "Width" : "Height",
                            words_of(text, path),
                            names[static_cast<std::size_t>(sizing)])};
}

Changed set_key(std::string_view text, std::string_view path,
                std::string_view key, std::string_view value) {
  const std::string at = key_of(path, key);
  std::string words(key);
  std::ranges::replace(words, '_', ' ');
  if (!words.empty()) {
    words.front() = static_cast<char>(
        std::toupper(static_cast<unsigned char>(words.front())));
  }
  const std::string did = words + " of " + words_of(text, path);
  if (value.empty()) {
    if (!value_at(text, at)) {
      return Change{std::string(text), std::string(path), did};
    }
    return unset_value(text, steps(at)).transform([&](std::string t) {
      return Change{std::move(t), std::string(path), did};
    });
  }
  return set(text, at, value).transform([&](std::string t) {
    return Change{std::move(t), std::string(path), did};
  });
}

} // namespace sqgui
