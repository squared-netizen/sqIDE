// sqIDE: how the GUI editor shows what is the app's own (own_widgets.cppm
// says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;

namespace sqide {

namespace {

namespace fs = std::filesystem;
using sq::gui::Rectangle;

/// A box as big as the widget is in the app, until that is known.
constexpr sq::gui::Size unknown{140.0F, 60.0F};

/// The app's own widget: its picture, or its name in a box.
class OwnWidget final : public sq::gui::Widget {
public:
    OwnWidget(std::string name, sq::gui::Size size, const sq::graphics::Texture* picture)
        : name_(std::move(name)), size_(size), picture_(picture) {}

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& /*painter*/,
                                               const sq::gui::Skin& /*skin*/) const override {
        return size_;
    }
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override {
        if (picture_ != nullptr) {
            // As big as it is in the app, from the top left, never stretched
            // out of shape: a bigger cell is the app's to fill.
            const sq::graphics::TextureRegion region(*picture_);
            const float scale = std::min(width() / std::max(1.0F, size_.width),
                                         height() / std::max(1.0F, size_.height));
            const float share = std::min(1.0F, scale);
            const bool fills = over() || width() > size_.width * 1.5F;
            const float wide = fills ? width() : size_.width * share;
            const float tall =
                fills ? wide * size_.height / std::max(1.0F, size_.width) : size_.height * share;
            painter.push_clip({x, y, width(), height()});
            painter.draw_region(region, {x + ((width() - wide) * 0.5F),
                                         y + (fills ? (height() - tall) * 0.5F : 0.0F), wide, tall});
            painter.pop_clip();
            return;
        }
        const Rectangle all{x, y, width(), height()};
        sq::graphics::Color edge = skin.muted_text;
        if (!over()) {
            painter.fill_rectangle(all, skin.surface);
        }
        edge.alpha *= 0.6F;
        painter.stroke_rectangle(all, edge, 1.0F);
        const sq::gui::FontResource* font = skin.label_style("default").font.get();
        const std::string_view words =
            std::string_view(name_).substr(name_.rfind('.') + 1);  // hud.log: log
        const sq::gui::Size size = painter.measure_text(words, font);
        painter.push_clip(all);
        painter.draw_text(words, x + std::max(4.0F, (width() - size.width) * 0.5F),
                          y + ((height() - size.height) * 0.5F), font, skin.muted_text);
        painter.pop_clip();
    }
    /// One laid over others (a game's top layer) lets a finger through to
    /// what is under it: the tree chooses it.
    [[nodiscard]] sq::gui::Actor* hit(float x, float y, bool require_touchable) noexcept override {
        return over() ? nullptr : sq::gui::Widget::hit(x, y, require_touchable);
    }

private:
    [[nodiscard]] bool over() const noexcept {
        const auto* stack = sq::gui::actor_cast<sq::gui::Stack>(parent());
        return stack != nullptr && stack->child_count() > 1 && stack->child_at(0) != this;
    }
    std::string name_;
    sq::gui::Size size_;
    const sq::graphics::Texture* picture_;
};

[[nodiscard]] std::unique_ptr<sq::graphics::Texture> picture_of(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto read =
        sq::graphics::decode_png(std::as_bytes(std::span(bytes.data(), bytes.size())));
    if (!read) {
        return nullptr;
    }
    auto made = std::make_unique<sq::graphics::Texture>();
    if (!made->create_rgba(read->width, read->height, read->rgba.data(),
                           {sq::graphics::TextureRecoveryPolicy::RetainPixels, nullptr, nullptr})) {
        return nullptr;
    }
    made->set_filter(sq::graphics::TextureFilter::Linear, sq::graphics::TextureFilter::Linear);
    return made;
}

}  // namespace

OwnWidgets& OwnWidgets::shared() {
    static OwnWidgets own;
    return own;
}

void OwnWidgets::read(const std::string& workspace, const Palette& palette,
                      const std::string& look) {
    if (workspace != workspace_) {
        own_.clear();
        workspace_ = workspace;
    }
    if (look != look_) {
        look_ = look;
        skin_.reset();
    }
    for (const PaletteEntry& e : palette.entries) {
        if (!e.hand_made || e.saved) {
            continue;
        }
        Own& own = own_[e.name];
        own.size = e.width > 0.0F && e.height > 0.0F ? sq::gui::Size{e.width, e.height} : unknown;
        const fs::path file = fs::path(workspace) / "widgets" / (e.name + ".png");
        std::error_code error;
        const auto written = fs::last_write_time(file, error);
        if (error) {
            own.picture.reset();
        } else if (own.picture == nullptr || own.read != written) {
            own.read = written;
            own.picture = picture_of(file);
        }
    }
}

const sq::gui::Skin& OwnWidgets::skin(const sq::gui::Skin& window) {
    const sq::gui::BuiltInLook* look = sq::gui::find_built_in_look(look_);
    if (skin_ == nullptr || over_ != &window) {
        over_ = &window;
        skin_ = std::make_unique<sq::gui::LookSkin>(
            window, look != nullptr ? look->tokens() : sq::gui::dark_tokens());
    }
    return skin_->ok() ? skin_->skin() : window;
}

sq::graphics::Color OwnWidgets::ground() const {
    const sq::gui::BuiltInLook* look = sq::gui::find_built_in_look(look_);
    return (look != nullptr ? look->tokens() : sq::gui::dark_tokens()).screen;
}

std::unique_ptr<sq::gui::Widget> OwnWidgets::make(std::string_view name) const {
    const auto found = own_.find(name);
    return found == own_.end()
               ? std::make_unique<OwnWidget>(std::string(name), unknown, nullptr)
               : std::make_unique<OwnWidget>(std::string(name), found->second.size,
                                             found->second.picture.get());
}

bool OwnWidgets::has_picture(std::string_view name) const {
    const auto found = own_.find(name);
    return found != own_.end() && found->second.picture != nullptr;
}

std::size_t OwnWidgets::without_picture() const {
    return static_cast<std::size_t>(std::ranges::count_if(
        own_, [](const auto& each) { return each.second.picture == nullptr; }));
}

void OwnWidgets::restore(sq::graphics::Context& graphics) {
    if (skin_ != nullptr) {
        skin_->restore(graphics);
    }
    for (auto& [name, own] : own_) {
        if (own.picture != nullptr) {
            static_cast<void>(own.picture->restore(graphics));
        }
    }
}

}  // namespace sqide
