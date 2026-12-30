// sqIDE: the GUI editor's camera and pointer pads, a setting of its own, off
// unless asked for (sqgui's docs/plans/gui-editor.md, question 3), and its
// Settings card.
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;

namespace sqide {

namespace {

constexpr float gap = 6.0F;
/// How fast the camera's joystick pans, pushed all the way: view units a second.
constexpr float pan_speed = 700.0F;
/// The pads' side, in the UI's units: in their strip under the preview
/// (Settings' GUI editor: Pad size).
constexpr float pad_small = 120.0F;
/// How fast the camera zooms in its zoom mode, pushed all the way: e-folds a second.
constexpr float zoom_speed = 1.6F;
/// The share of the pointer pad, from each edge, where a finger keeps the
/// pointer going, at one speed (view units a second): steady, so it can be
/// aimed (Settings' GUI editor: Edge speed; the pad's own is Pointer speed).
constexpr float edge_band = 0.1F;
constexpr float edge_speed = 360.0F;
/// The pointer pad's own speed: the pointer moves this many times the finger.
constexpr float pointer_speed = 1.5F;

/// Settings' GUI editor: the pads' side in the UI's units, the pointer pad's
/// speed (times the finger), and the pointer's speed at the pad's edges.
constexpr auto pad_size_setting =
    sq::SettingEntry::number("editor.pad_size", "Pad size", 80.0, 220.0, 10.0, pad_small);
constexpr auto pointer_speed_setting =
    sq::SettingEntry::number("editor.pointer_speed", "Pointer speed", 0.5, 4.0, 0.1, pointer_speed);
constexpr auto edge_speed_setting =
    sq::SettingEntry::number("editor.edge_speed", "Edge speed", 100.0, 1200.0, 20.0, edge_speed);
constexpr auto pads_setting =
    sq::SettingEntry::toggle("editor.pads", "Camera and pointer pads", false);
constexpr auto keep_undo_setting =
    sq::SettingEntry::toggle("editor.keep_undo", "Undo after a restart", false);
constexpr std::array editor_entries{
    keep_undo_setting.described("Undo and redo work again after sqIDE is closed and opened"),
    pads_setting.described("Two pads under the preview: one moves it, one points in it"),
    pad_size_setting.described("The side of the camera and pointer pads"),
    pointer_speed_setting.described("How far the pointer moves for a finger's move"),
    edge_speed_setting.described("The pointer's speed while held at a pad's edge"),
};

/// A number of Settings', read through its entry (its default without
/// preferences, and never outside its range).
[[nodiscard]] float setting(const sq::SettingEntry& entry) noexcept {
    return static_cast<float>(entry.get_number(sqterm::preferences()));
}
/// The camera pad's dead zone, a share of its radius: a press held still to
/// lock it does not pan first.
constexpr float camera_dead_zone = 0.35F;

}  // namespace

void EditorView::watch_pad(const sq::gui::Widget& part, const sq::gui::PointerEvent& local) {
    using sq::gui::PointerAction;
    if (&part == pad_) {
        if (local.action == PointerAction::down && !pad_finger_) {
            pad_finger_ = local.pointer_id;
            pad_down_x_ = local.x;
            pad_down_y_ = local.y;
            pad_dragged_ = false;
        }
        if (pad_finger_ && *pad_finger_ == local.pointer_id) {
            pad_finger_x_ = local.x;
            pad_finger_y_ = local.y;
            pad_dragged_ =
                pad_dragged_ || std::hypot(local.x - pad_down_x_, local.y - pad_down_y_) >
                                    sq::gui::TrackPad::tap_slop;
            if (local.action != PointerAction::move && local.action != PointerAction::down) {
                pad_finger_.reset();
            }
        }
    }
}

void EditorView::act_pads(double seconds) {
    // A finger dragged to the pointer pad's edge: the pointer keeps going
    // that way, at one steady speed, as if the pad went on. Not a finger
    // that went down there and has not moved: that is a tap on its way,
    // and the pointer stays where the tap is meant.
    if (pad_finger_ && pad_dragged_ && pad_->touched() && !preview_) {
        const float w = pad_->width();
        const float h = pad_->height();
        const auto push = [](float at, float side) {
            const float band = side * edge_band;
            if (at < band) {
                return -1.0F;
            }
            if (at > side - band) {
                return 1.0F;
            }
            return 0.0F;
        };
        const float px = push(pad_finger_x_, w);
        const float py = push(pad_finger_y_, h);
        if (px != 0.0F || py != 0.0F) {
            // The same speed into a corner as along an edge.
            const float across =
                px != 0.0F && py != 0.0F ? std::numbers::sqrt2_v<float> * 0.5F : 1.0F;
            const float step = setting(edge_speed_setting) * across * static_cast<float>(seconds);
            moved(this, px * step, py * step);
            request_frame();  // the pointer goes on while the finger stays
        }
    }
}

void EditorView::set_camera_mode(CameraMode mode) {
    camera_mode_ = mode;  // first: the toggles' own callbacks then find it so
    if (mode == CameraMode::locked) {
        locked_at_ = view_->camera();
    }
    lock_button_->set_checked(mode == CameraMode::locked);
    zoom_button_->set_checked(mode == CameraMode::zoom);
    say(mode == CameraMode::locked ? "camera: locked (Lock again: unlock)"
        : mode == CameraMode::zoom ? "camera: zoom (push up, in; down, out)"
                                   : "camera: pan");
}

void EditorView::keep_camera() noexcept {
    if (camera_mode_ == CameraMode::locked) {
        view_->set_camera(locked_at_);
        return;
    }
    // The screen stays in view: in the middle where all of it fits, else no
    // further than its edges.
    const sq::gui::Size screen = view_->design_size();
    sq::gui::LayoutView::Camera camera = view_->camera();
    const auto kept = [&](float at, float screen_side, float view_side) {
        constexpr float edge = 16.0F;  // as LayoutView::reveal leaves
        const float seen = view_side / camera.zoom;
        const float past = edge / camera.zoom;
        return screen_side + (past * 2.0F) <= seen
                   ? (screen_side - seen) * 0.5F
                   : std::clamp(at, -past, screen_side - seen + past);
    };
    const float x = kept(camera.x, screen.width, view_->width());
    const float y = kept(camera.y, screen.height, view_->height());
    if (std::abs(x - camera.x) > 0.01F || std::abs(y - camera.y) > 0.01F) {
        camera.x = x;
        camera.y = y;
        view_->set_camera(camera);
    }
}

void EditorView::held(void* context, float x, float y, double seconds) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.camera_mode_ == CameraMode::locked) {
        return;
    }
    if (self.camera_mode_ == CameraMode::zoom) {
        // Pushed up (y below 0), in; down, out: about the view's middle.
        const float factor = std::exp(-y * zoom_speed * static_cast<float>(seconds));
        self.view_->zoom_by(factor, self.view_->width() * 0.5F, self.view_->height() * 0.5F);
        return;
    }
    // Pushed right, the camera goes right: what it shows moves left.
    const float step = pan_speed * static_cast<float>(seconds);
    self.view_->pan(-x * step, -y * step);
}

void EditorView::moved(void* context, float dx, float dy) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    constexpr double regrab = 0.5;  // seconds from a tap to the touch that drags
    using Phase = sq::gui::LayoutView::GrabPhase;
    const std::size_t chosen = self.view_->selected();
    if (!self.pointer_grab_ && !self.preview_ && self.since_tap_ < regrab &&
        chosen != sq::gui::LayoutView::none &&
        inside(self.view_->bounds_of(chosen), self.view_->pointer_x(), self.view_->pointer_y())) {
        self.pointer_grab_ = true;
        view_grabbed(context, Phase::begin, chosen, self.view_->pointer_x(),
                     self.view_->pointer_y());
    }
    self.view_->move_pointer(dx, dy);
    if (self.pointer_grab_) {
        view_grabbed(context, Phase::move, chosen, self.view_->pointer_x(),
                     self.view_->pointer_y());
    }
}

void EditorView::tapped(void* context, int taps) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    self.since_tap_ = 0.0;
    if (taps == 1 || !self.layout_) {
        static_cast<void>(self.view_->select_at_pointer());
    } else {
        static_cast<void>(self.choose_holder());  // twice: what holds it
    }
}

void EditorView::show_pads() {
    const bool on = pads_ && !sizes_;
    camera_->set_visible(on);
    pad_->set_visible(on);
    lock_button_->set_visible(on);
    zoom_button_->set_visible(on);
    view_->set_pointer_shown(on);
    if (!pads_ && camera_mode_ != CameraMode::pan) {
        set_camera_mode(CameraMode::pan);
    }
}

void EditorView::place_pads(const sq::gui::Skin& skin, sq::gui::Painter& painter, float side) {
    const float top = std::max(0.0F, canvas_->height() - side - gap);
    camera_->set_bounds(gap, top, side, side);
    pad_->set_bounds(std::max(0.0F, canvas_->width() - side - gap), top, side, side);
    // Lock over Zoom, a column beside the camera pad, as tall as it.
    const float toggle = std::max(skin.minimum_touch_size, side * 0.5F);
    lock_button_->set_bounds(gap + side + gap, top + side - (2.0F * toggle), toggle, toggle);
    zoom_button_->set_bounds(gap + side + gap, top + side - toggle, toggle, toggle);
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(camera_), static_cast<sq::gui::Widget*>(pad_),
          static_cast<sq::gui::Widget*>(lock_button_),
          static_cast<sq::gui::Widget*>(zoom_button_)}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

sq::gui::Widget* EditorView::pad_at(float x, float y) const noexcept {
    if (!pads_) {
        return nullptr;
    }
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(lock_button_), static_cast<sq::gui::Widget*>(zoom_button_),
          static_cast<sq::gui::Widget*>(camera_), static_cast<sq::gui::Widget*>(pad_)}) {
        if (inside({part->x(), part->y(), part->width(), part->height()}, x, y)) {
            return part;
        }
    }
    return nullptr;
}

bool undo_kept() noexcept {
    return keep_undo_setting.get_bool(sqterm::preferences());
}

bool pads_wanted() noexcept {
    return pads_setting.get_bool(sqterm::preferences());
}

float pad_side() noexcept {
    return setting(pad_size_setting);
}

float pad_pointer_speed() noexcept {
    return setting(pointer_speed_setting);
}

float pad_dead_zone() noexcept {
    return camera_dead_zone;
}

sq::SettingSection editor_settings() noexcept {
    return {.title = "GUI editor",
            .entries = editor_entries,
            .plugin = {},
            .id = "gui_editor",
            .icon = "md-view_dashboard_edit_outline"};
}

}  // namespace sqide
