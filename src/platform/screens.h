#pragma once

#include "game/session.h"
#include "level_renderer.h"

#include <string>
#include <string_view>
#include <vector>

namespace tim {

// Draws a Session with the images of the game, at the places of the original
// (segment 24DE and the end of 1DFF).
class Screens {
public:
    Screens(SDL_Renderer* renderer, const ResourceArchive& archive);

    void draw(const Session& session);
    // One line under the picture, where the original has nothing.
    void draw_hint(std::string_view text);

private:
    enum class Shadow { no, yes };

    // Widgets.
    void draw_wood(int left, int top, int right, int bottom, Shadow shadow);
    void draw_sign(std::string_view text, int x, int y, int width);
    void draw_button(std::string_view text, int x, int y, bool pressed);
    void draw_paper(int x, int y, int width, int height);
    void draw_small_frame(int x, int y, int width, int height);
    void draw_inset(int x, int y, int width, int height, std::uint8_t color);
    void draw_text_box(const std::string& text, int x, int y, int width, int height);
    void draw_digits(int value, int count, int right, int roll);

    // Screens.
    void draw_logo(const Session& session);
    void draw_title(const Session& session);
    void draw_frame(const Session& session);
    void draw_bin(const Session& session);
    void draw_board(const Session& session);
    void draw_selection(const Session& session);
    void draw_outline(const Selection& shown, std::size_t image);
    void draw_path(const Session& session);
    void draw_scores(const Session& session);
    void draw_panel(const Session& session);
    void draw_puzzles(const Session& session);
    void draw_files(const Session& session);
    void draw_solved(const Session& session);
    void draw_dialog(const Session::Dialog& dialog);
    void draw_cursor(const Session& session);

    void border(std::size_t image, int x, int y) { level_.draw_image("GP_BORD.BMP", image, x, y); }
    void panel(std::size_t image, int x, int y) { level_.draw_image("CP.BMP", image, x, y); }
    void fill(int x, int y, int width, int height, std::uint8_t color);
    void clip(int left, int top, int right, int bottom); // Edges included.
    void unclip() { SDL_RenderSetClipRect(renderer_, nullptr); }
    void text(std::string_view value, int x, int y, std::uint8_t color);

    SDL_Renderer* renderer_;
    LevelRenderer level_;
    TexturePtr logo_;
    std::vector<TexturePtr> logo_images_;
    unsigned frame_ = 0; // Makes outlines and the text cursor move.
};

} // namespace tim
