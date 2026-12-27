#pragma once

#include "core/font.h"
#include "core/resource.h"
#include "game/level_sprites.h"
#include "game/simulation.h"
#include "sdl_support.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tim {

// Where the machine is on the screen: positions, then sizes, are multiplied by
// a number of 1024ths.
struct LevelView {
    int x = 0;
    int y = 0;
    int position_scale = 1024;
    int size_scale = 1024;
};

// Draws levels with the images, palette and font of the game. Without an
// archive, parts are plain outlines and there is no text.
class LevelRenderer {
public:
    struct SpriteSet {
        BitmapSet bitmaps;
        std::vector<TexturePtr> textures;
    };

    LevelRenderer(SDL_Renderer* renderer, const ResourceArchive* archive);

    using View = LevelView;
    static constexpr View board_view{-view_origin, -view_origin};
    void set_view(const View& view) { view_ = view; }

    // The part of the screen where the machine is, with its background.
    void draw_board_background();
    // In the order of the original (24DE:190F and 24DE:197E). The part in hand is
    // drawn after the others of its layer.
    void draw_machine(const Simulation& simulation, const Part* held = nullptr);
    void draw_part(const Part& part);
    void draw_outline(const Part& part, SDL_Color color);

    // Nothing is drawn when the image does not exist.
    const SpriteSet& images(const std::string& resource_name);
    void draw_image(const std::string& resource_name, std::size_t index, int x, int y);

    // Wraps between words. Returns the line after the text. Characters missing
    // from the font, such as accented ones, are skipped.
    int draw_text(std::string_view text, int left, int top, int right, SDL_Color color);
    int text_width(std::string_view text) const;
    int line_height() const { return font_ ? font_->height + 1 : 9; }

    SDL_Color color(std::uint8_t index) const;

private:
    void draw_beam(const Simulation& simulation, const Body& lens);
    void draw_layer(const Part& part, int layer);
    SDL_Point on_screen(int x, int y) const;
    int scaled(int size) const { return size * view_.size_scale >> 10; }
    void set_color(std::uint8_t index);
    void make_glyphs();

    SDL_Renderer* renderer_;
    const ResourceArchive* archive_;
    std::optional<Palette> palette_;
    std::optional<Font> font_;
    TexturePtr glyphs_; // Side by side, in white.
    std::vector<int> glyph_positions_;
    std::map<std::string, SpriteSet> images_;
    View view_ = board_view;
};

// Levels stored in the archives: L2.LEV before L10.LEV.
std::vector<std::string> level_names(const ResourceArchive& archive);
bool is_puzzle_name(std::string_view name);
Level load_level(const ResourceArchive& archive, std::string_view name);

} // namespace tim
