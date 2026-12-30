// sqgui.history: undo and redo of one layout's text, in memory (docs/plans/
// gui-editor.md, Sprint 2). A step is what changed, not the file: where, the
// bytes that were there and the bytes put there, so a hundred edits of a
// screen take a few kilobytes. Steps carry their words ("Moved button
// \"Roll\" up") and what was selected before and after.
//
// A run of small edits is one step: a step given the same non-empty `run` as
// the last (typing in one field, a handle dragged) joins it, until another
// edit, an undo or `end_run` comes between.
//
// Kept to a number of bytes: the oldest steps go first. `saved` gives it as
// text, for an editor that keeps undo across restarts; `restored` reads it
// back, for a file that still holds the text it was for.

export module sqgui.history;

import sqgui.edit;
import std;

export namespace sqgui {

class History {
public:
  /// What `undo` and `redo` give: the text, what to select, the step's words.
  struct Turn {
    std::string text;
    std::string select;
    std::string did;
  };

  explicit History(std::size_t most_bytes = 256 * 1024) : most_(most_bytes) {}

  /// `before` became `after`: a step, and nothing left to redo. Nothing when
  /// they are the same.
  void record(std::string_view before, std::string_view after,
              std::string_view did, std::string_view selected_before = {},
              std::string_view selected_after = {}, std::string_view run = {});
  /// The next edit is a step of its own, whatever its run.
  void end_run() noexcept { run_.clear(); }

  /// `text`, the last step taken back; nothing when there is none, or it is
  /// not the text the step made.
  [[nodiscard]] std::optional<Turn> undo(std::string_view text);
  [[nodiscard]] std::optional<Turn> redo(std::string_view text);

  /// How many steps can be taken back, and made again.
  [[nodiscard]] std::size_t undoes() const noexcept { return at_; }
  [[nodiscard]] std::size_t redoes() const noexcept {
    return steps_.size() - at_;
  }
  /// The words of the step `undo` / `redo` would take; "" for none.
  [[nodiscard]] std::string_view undo_words() const noexcept {
    return at_ > 0 ? std::string_view(steps_[at_ - 1].did) : "";
  }
  [[nodiscard]] std::string_view redo_words() const noexcept {
    return at_ < steps_.size() ? std::string_view(steps_[at_].did) : "";
  }
  /// What the steps hold, in bytes.
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
  void clear() noexcept;

  /// Every step as text, for `text` as it is now.
  [[nodiscard]] std::string saved(std::string_view text) const;
  /// `saved`'s steps, when `text` is what they were saved for: false, and
  /// nothing kept, for another text or a damaged save.
  bool restored(std::string_view saved, std::string_view text);

private:
  struct Step {
    std::size_t at = 0;
    std::string gone;
    std::string came;
    std::string did;
    std::string before;     ///< selected before
    std::string after;      ///< and after
    std::uint64_t from = 0; ///< the whole text before, marked (mark_of)
    std::uint64_t to = 0;   ///< and after: undone only from what it made
  };
  [[nodiscard]] static std::size_t weight(const Step &s) noexcept {
    return sizeof(Step) + s.gone.size() + s.came.size() + s.did.size() +
           s.before.size() + s.after.size();
  }
  [[nodiscard]] static Step difference(std::string_view before,
                                       std::string_view after);
  /// `text` with `out` at `at` replaced by `in`; nothing when it is not there.
  [[nodiscard]] static std::optional<std::string> swapped(std::string_view text,
                                                          std::size_t at,
                                                          std::string_view out,
                                                          std::string_view in);
  void keep_within();

  std::vector<Step> steps_;
  std::size_t at_ = 0; ///< steps before it are done, from it on undone
  std::size_t bytes_ = 0;
  std::size_t most_;
  std::string run_;
};

} // namespace sqgui

namespace sqgui {

namespace {

/// FNV-1a: which text a step made, and which one a save is for.
[[nodiscard]] std::uint64_t mark_of(std::string_view text) noexcept {
  std::uint64_t mark = 14695981039346656037ULL;
  for (const char c : text) {
    mark ^= static_cast<unsigned char>(c);
    mark *= 1099511628211ULL;
  }
  return mark;
}

} // namespace

History::Step History::difference(std::string_view before,
                                  std::string_view after) {
  const std::size_t most = std::min(before.size(), after.size());
  std::size_t head = 0;
  while (head < most && before[head] == after[head]) {
    ++head;
  }
  std::size_t tail = 0;
  while (tail < most - head &&
         before[before.size() - 1 - tail] == after[after.size() - 1 - tail]) {
    ++tail;
  }
  Step step;
  step.at = head;
  step.gone = std::string(before.substr(head, before.size() - head - tail));
  step.came = std::string(after.substr(head, after.size() - head - tail));
  step.from = mark_of(before);
  step.to = mark_of(after);
  return step;
}

std::optional<std::string> History::swapped(std::string_view text,
                                            std::size_t at,
                                            std::string_view out,
                                            std::string_view in) {
  if (at > text.size() || !text.substr(at).starts_with(out)) {
    return std::nullopt;
  }
  std::string made;
  made.reserve(text.size() - out.size() + in.size());
  made += text.substr(0, at);
  made += in;
  made += text.substr(at + out.size());
  return made;
}

void History::record(std::string_view before, std::string_view after,
                     std::string_view did, std::string_view selected_before,
                     std::string_view selected_after, std::string_view run) {
  if (before == after) {
    return;
  }
  while (steps_.size() > at_) { // a new edit: what was undone is gone
    bytes_ -= weight(steps_.back());
    steps_.pop_back();
  }
  if (!run.empty() && run == run_ && at_ > 0) {
    // One step with the last: from the text that was before that one.
    Step &last = steps_.back();
    if (const auto first = swapped(before, last.at, last.came, last.gone)) {
      Step joined = difference(*first, after);
      joined.did = std::string(did);
      joined.before = last.before;
      joined.after = std::string(selected_after);
      bytes_ -= weight(last);
      if (*first == after) { // back where the run began: no step at all
        steps_.pop_back();
        --at_;
        return;
      }
      last = std::move(joined);
      bytes_ += weight(last);
      keep_within();
      return;
    }
  }
  Step step = difference(before, after);
  step.did = std::string(did);
  step.before = std::string(selected_before);
  step.after = std::string(selected_after);
  bytes_ += weight(step);
  steps_.push_back(std::move(step));
  at_ = steps_.size();
  run_ = std::string(run);
  keep_within();
}

void History::keep_within() {
  std::size_t gone = 0;
  while (bytes_ > most_ && gone + 1 < steps_.size() && gone < at_) {
    bytes_ -= weight(steps_[gone]);
    ++gone;
  }
  steps_.erase(steps_.begin(),
               steps_.begin() + static_cast<std::ptrdiff_t>(gone));
  at_ -= gone;
}

std::optional<History::Turn> History::undo(std::string_view text) {
  end_run();
  if (at_ == 0) {
    return std::nullopt;
  }
  const Step &step = steps_[at_ - 1];
  auto made = mark_of(text) == step.to
                  ? swapped(text, step.at, step.came, step.gone)
                  : std::nullopt;
  if (!made) {
    return std::nullopt;
  }
  --at_;
  return Turn{std::move(*made), step.before, step.did};
}

std::optional<History::Turn> History::redo(std::string_view text) {
  end_run();
  if (at_ == steps_.size()) {
    return std::nullopt;
  }
  const Step &step = steps_[at_];
  auto made = mark_of(text) == step.from
                  ? swapped(text, step.at, step.gone, step.came)
                  : std::nullopt;
  if (!made) {
    return std::nullopt;
  }
  ++at_;
  return Turn{std::move(*made), step.after, step.did};
}

void History::clear() noexcept {
  steps_.clear();
  at_ = 0;
  bytes_ = 0;
  run_.clear();
}

namespace {

/// A field as its length, a colon and its bytes: no escapes to read back.
void add(std::string &out, std::string_view field) {
  out += std::format("{}:", field.size());
  out += field;
}
[[nodiscard]] std::optional<std::string_view> next(std::string_view &in) {
  std::size_t size = 0;
  const auto [end, error] =
      std::from_chars(in.data(), in.data() + in.size(), size);
  if (error != std::errc() || end == in.data() + in.size() || *end != ':') {
    return std::nullopt;
  }
  in.remove_prefix(static_cast<std::size_t>(end - in.data()) + 1);
  if (size > in.size()) {
    return std::nullopt;
  }
  const std::string_view field = in.substr(0, size);
  in.remove_prefix(size);
  return field;
}
[[nodiscard]] std::optional<std::uint64_t> next_number(std::string_view &in) {
  const auto field = next(in);
  std::uint64_t value = 0;
  if (!field ||
      std::from_chars(field->data(), field->data() + field->size(), value)
              .ptr != field->data() + field->size()) {
    return std::nullopt;
  }
  return value;
}

constexpr std::string_view kind_of_save = "sqgui history 1\n";

} // namespace

std::string History::saved(std::string_view text) const {
  std::string out(kind_of_save);
  add(out, std::to_string(mark_of(text)));
  add(out, std::to_string(at_));
  add(out, std::to_string(steps_.size()));
  for (const Step &s : steps_) {
    for (const std::uint64_t number : {std::uint64_t{s.at}, s.from, s.to}) {
      add(out, std::to_string(number));
    }
    for (const std::string *field :
         {&s.gone, &s.came, &s.did, &s.before, &s.after}) {
      add(out, *field);
    }
  }
  return out;
}

bool History::restored(std::string_view saved, std::string_view text) {
  clear();
  if (!saved.starts_with(kind_of_save)) {
    return false;
  }
  saved.remove_prefix(kind_of_save.size());
  const auto mark = next_number(saved);
  const auto at = next_number(saved);
  const auto count = next_number(saved);
  if (!mark || !at || !count || *mark != mark_of(text) || *at > *count) {
    return false;
  }
  std::vector<Step> steps;
  std::size_t bytes = 0;
  for (std::uint64_t i = 0; i < *count; ++i) {
    Step s;
    const auto where = next_number(saved);
    const auto from = next_number(saved);
    const auto to = next_number(saved);
    if (!where || !from || !to) {
      return false;
    }
    s.at = static_cast<std::size_t>(*where);
    s.from = *from;
    s.to = *to;
    for (std::string *field : {&s.gone, &s.came, &s.did, &s.before, &s.after}) {
      const auto read = next(saved);
      if (!read) {
        return false;
      }
      *field = std::string(*read);
    }
    bytes += weight(s);
    steps.push_back(std::move(s));
  }
  steps_ = std::move(steps);
  bytes_ = bytes;
  at_ = static_cast<std::size_t>(*at);
  keep_within();
  return true;
}

} // namespace sqgui
