#include "screens.h"

#include "game/level_sprites.h"
#include "game/machine.h"

#include <algorithm>
#include <array>
#include <ranges>

namespace tim {
namespace {

constexpr std::uint8_t black = 5; // 0 and 5 are both black.
constexpr std::uint8_t board_color = 3;
constexpr std::uint8_t orange = 6;
constexpr std::uint8_t light_green = 10;
constexpr std::uint8_t light_blue = 11;
constexpr std::uint8_t light_red = 12;
constexpr std::uint8_t yellow = 14;
constexpr std::uint8_t white = 15;

constexpr std::uint16_t belt = 8;
constexpr std::uint16_t rope = 10;
constexpr std::uint16_t pulley = 7;

constexpr int score_top = 368;

// First images of the moving outlines in MOUSE.BMP.
constexpr std::size_t selected_outline = 10;
constexpr std::size_t free_outline = 12;
constexpr std::size_t blocked_outline = 14;

int round_up(int value) {
    return (value + 7) & ~7;
}

std::size_t cursor_image(const Session& session) {
    constexpr std::size_t arrow = 0;
    if (session.dialog()) {
        return arrow;
    }
    const bool building = session.screen() == Session::Screen::Board && !session.replaying();
    if (const auto& held = session.puzzle().held(); held && building) {
        return held->part_type == belt ? 8 : held->part_type == rope ? 9 : arrow;
    }
    switch (session.hovered()) {
    case Widget::Run: return 26;
    case Widget::Bin0:
    case Widget::Bin1:
    case Widget::Bin2:
    case Widget::Bin3:
    case Widget::Bin4: {
        const auto slot = static_cast<std::size_t>(session.hovered()) -
                          static_cast<std::size_t>(Widget::Bin0);
        return session.first_bin() + slot < session.bin().size() ? 2 : arrow;
    }
    case Widget::Play:
    case Widget::Preview: return 16;
    case Widget::VolumeUp:
    case Widget::VolumeDown: return 17;
    case Widget::Restart: return 18;
    case Widget::Select: return 19;
    case Widget::Freeform: return 20;
    case Widget::Quit: return 21;
    case Widget::Save: return 22;
    case Widget::Load: return 23;
    case Widget::Gravity: return 24;
    case Widget::AirPressure: return 25;
    default: break;
    }
    if (!building) {
        return arrow;
    }
    switch (session.puzzle().selection().handle) {
    case Handle::None: return arrow;
    case Handle::Take: return 2;
    case Handle::Recycle: return 3;
    case Handle::FlipX: return 4;
    case Handle::FlipY: return 5;
    case Handle::Left:
    case Handle::Right: return 6;
    case Handle::Top:
    case Handle::Bottom: return 7;
    }
    return arrow;
}

} // namespace

Screens::Screens(SDL_Renderer* renderer, const ResourceArchive& archive)
    : renderer_(renderer), level_(renderer, &archive) {
    if (archive.find("SIERRA.SCR") != nullptr && archive.find("SIERRA.PAL") != nullptr &&
        archive.find("SIERRA.BMP") != nullptr) {
        const auto palette = parse_vga_palette(archive.load("SIERRA.PAL"));
        logo_ = make_texture(renderer, decode_scr(archive.load("SIERRA.SCR")), palette);
        for (const auto& image : decode_bmp(archive.load("SIERRA.BMP")).images) {
            logo_images_.push_back(make_texture(renderer, image, palette));
        }
    }
}

void Screens::fill(int x, int y, int width, int height, std::uint8_t color) {
    const auto value = level_.color(color);
    SDL_SetRenderDrawColor(renderer_, value.r, value.g, value.b, 255);
    const SDL_Rect area{x, y, width, height};
    SDL_RenderFillRect(renderer_, &area);
}

void Screens::clip(int left, int top, int right, int bottom) {
    const SDL_Rect area{left, top, right - left + 1, bottom - top + 1};
    SDL_RenderSetClipRect(renderer_, &area);
}

void Screens::text(std::string_view value, int x, int y, std::uint8_t color) {
    level_.draw_text(value, x, y, screen_width, level_.color(color));
}

// ---- Widgets --------------------------------------------------------------

void Screens::draw_wood(int left, int top, int right, int bottom, Shadow shadow) { // 24DE:000C
    if (shadow == Shadow::yes) {
        fill(left - 12, top + 12, right - left, bottom - top, 0);
        border(37, left - 15, top + 7);
        border(38, left - 15, bottom - 9);
        border(39, right - 32, bottom - 9);
    }
    clip(left, top, right, bottom);
    for (int y = top; y < bottom; y += 64) {
        for (int x = left; x < right; x += 128) {
            border(42, x, y);
        }
    }
    unclip();
    for (int x = left; x < right; x += 8) {
        border(18, x, top - 4);
        border(19, x, bottom);
    }
    for (int y = top; y < bottom; y += 8) {
        border(16, left - 4, y);
        border(17, right, y);
    }
    border(12, left - 7, top - 7);
    border(13, right - 17, top - 7);
    border(14, left - 7, bottom - 17);
    border(15, right - 17, bottom - 17);
}

void Screens::draw_sign(std::string_view value, int x, int y, int width) { // 24DE:0224
    panel(0, x, y);
    for (int i = x + 24; i < x + width - 24; i += 8) {
        panel(1, i, y + 2);
    }
    panel(2, x + width - 24, y);
    const int left = x + ((width - level_.text_width(value)) >> 1);
    text(value, left - 1, y + 6, white);
    text(value, left, y + 5, black);
}

void Screens::draw_button(std::string_view value, int x, int y, bool pressed) { // 24DE:02FB
    const int width = level_.text_width(value);
    const int rounded = round_up(width);
    const std::size_t down = pressed ? 1 : 0;
    panel(44 + down, x, y);
    for (int i = x + 8; i < x + rounded + 8; i += 8) {
        panel(46 + down, i, y);
    }
    panel(48 + down, x + rounded + 8, y);
    text(value, x + ((rounded - width) >> 1) + (pressed ? 7 : 8), y + (pressed ? 6 : 4), black);
}

void Screens::draw_paper(int x, int y, int width, int height) { // 24DE:03E8
    clip(x, y, x + width - 1, y + height - 1);
    for (int i = y; i < y + height; i += 64) {
        for (int j = x; j < x + width; j += 64) {
            panel(58, j, i);
        }
    }
    unclip();
    fill(x, y + 1, width + 1, 1, white);
    fill(x + width - 1, y + 1, 1, height - 1, white);
    fill(x, y, width + 1, 1, yellow);
    fill(x + width, y, 1, height, orange);
    for (int i = y + 19; i < y + height - 8; i += 8) {
        panel(14, x - 2, i);
    }
    for (int i = x + 16; i < x + width - 8; i += 8) {
        panel(15, i, y + height - 4);
    }
    panel(10, x - 7, y - 4);
    panel(11, x + width - 16, y - 4);
    panel(12, x - 7, y + height - 16);
    panel(13, x + width - 19, y + height - 14);
}

void Screens::draw_small_frame(int x, int y, int width, int height) { // 24DE:05D8
    for (int i = y + 8; i < y + height - 8; i += 8) {
        for (int j = x + 8; j < x + width - 8; j += 8) {
            panel(43, j, i);
        }
    }
    for (int i = y + 8; i < y + height - 8; i += 8) {
        panel(54, x, i);
        panel(55, x + width - 8, i);
    }
    for (int i = x + 8; i < x + width - 8; i += 8) {
        panel(56, i, y);
        panel(57, i, y + height - 8);
    }
    panel(50, x, y);
    panel(51, x + width - 16, y);
    panel(52, x, y + height - 16);
    panel(53, x + width - 16, y + height - 16);
}

void Screens::draw_inset(int x, int y, int width, int height, std::uint8_t color) { // 24DE:0743
    fill(x, y, width, height, color);
    for (int i = x; i < x + width; i += 8) {
        border(26, i, y - 8);
        border(27, i, y + height);
    }
    for (int i = y; i < y + height; i += 8) {
        border(24, x - 8, i);
        border(25, x + width, i);
    }
    border(20, x - 8, y - 8);
    border(21, x + width - 8, y - 8);
    border(22, x - 8, y + height - 5);
    border(23, x + width - 8, y + height - 8);
}

void Screens::draw_text_box(const std::string& value, int x, int y, int width,
                            int height) { // 1DFF:5DD7
    constexpr std::size_t most_lines = 7;
    std::vector<std::string> lines(1);
    // Not std::views::split: its parts do not make a string with GCC 11.
    for (std::size_t start = 0, end = 0; end != std::string::npos; start = end + 1) {
        end = value.find(' ', start);
        const auto word = value.substr(start, end - start);
        auto& line = lines.back();
        const auto longer = line.empty() ? word : line + ' ' + word;
        if (!line.empty() && level_.text_width(longer) > width) {
            lines.push_back(word);
        } else {
            line = longer;
        }
    }
    lines.resize(std::min(lines.size(), most_lines));
    int top = y + ((height - static_cast<int>(lines.size()) * level_.line_height()) >> 1);
    for (const auto& line : lines) {
        const int left = x + ((width - level_.text_width(line)) >> 1);
        text(line, left - 1, top + 1, white);
        text(line, left, top, black);
        top += level_.line_height();
    }
}

// ---- Before the game (1DFF:04CE) ------------------------------------------

void Screens::draw_logo(const Session& session) {
    if (!logo_) {
        return;
    }
    SDL_RenderCopy(renderer_, logo_.get(), nullptr, nullptr);
    if (const auto step = session.logo_images()) {
        clip(448, 425, 639, 479);
        fill(448, 415, 192, 65, 0);
        for (const auto& [image, x, y] : *step) {
            if (image < logo_images_.size()) {
                SDL_Rect area{x, y, 0, 0};
                SDL_QueryTexture(logo_images_[image].get(), nullptr, nullptr, &area.w, &area.h);
                SDL_RenderCopy(renderer_, logo_images_[image].get(), nullptr, &area);
            }
        }
        unclip();
    }
}

void Screens::draw_title(const Session& session) {
    clip(0, 0, 639, 399);
    fill(0, 0, 640, 400, board_color);
    level_.set_view({session.shows_credits() ? 16 : 8, 0});
    level_.draw_machine(session.show());
    level_.set_view(LevelRenderer::board_view);
    unclip();
    level_.draw_image("CORNERS.BMP", 0, 0, 0);
    level_.draw_image("CORNERS.BMP", 1, 0x262, 0);
    level_.draw_image("CORNERS.BMP", 2, 0, 0x175);
    level_.draw_image("CORNERS.BMP", 3, 0x262, 0x175);
}

// ---- Board ----------------------------------------------------------------

void Screens::draw_frame(const Session& session) { // 24DE:0D18 to 24DE:11CA
    const auto pressed = [&](Widget widget) {
        return session.pressing() && session.pressed() == widget;
    };
    for (int x = 16; x < 0x22f; x += 8) {
        border(6, x, 0);
        border(7, x, 0x168);
    }
    for (int y = 8; y < 0x162; y += 8) {
        border(4, 0, y);
        border(5, 0x238, y);
    }
    fill(0x240, 10, 0x38, 0x32, board_color);
    clip(0x240, 10, 0x277, 0x3b); // 24DE:11CA
    level_.draw_image("GP_MENU.BMP", 0, 0x240, 10);
    level_.draw_image("GP_MENU.BMP", 1, 0x208, 0x1a);
    level_.draw_image("GP_MENU.BMP", 2, 0x208, 0x20);
    level_.draw_image("GP_MENU.BMP", 3, 600, 19);
    level_.draw_image("GP_MENU.BMP", 7, 0x24a, 0x2a);
    unclip();
    for (int y = 0; y < 0x16f; y += 8) {
        border(8, 0x278, y);
    }
    border(0, 0, 0);
    border(1, 0x230, 0);
    border(2, 0, 0x160);
    border(3, 0x230, 0x160);
    fill(0x238, 0, 0x48, 1, 0);
    border(10, 0x238, 0);
    border(10, 0x238, 0x3b);
    border(11, 0x23f, 0x42);
    if (pressed(Widget::BinPrevious)) {
        border(40, 0x248, 0x45);
    } else if (pressed(Widget::BinNext)) {
        border(41, 0x25d, 0x45);
    }
    border(10, 0x238, 0x59);
    border(9, 0x240, 0x168);
}

void Screens::draw_bin(const Session& session) { // 24DE:101D
    fill(0x241, 99, 0x37, 2, light_blue);
    fill(0x240, 0x65, 0x38, 0x103, light_blue);
    const auto bin = session.bin();
    const auto& icons = level_.images("ICONS.BMP");
    int y = 100;
    for (auto i = session.first_bin(); i < bin.size() && y < 0x135; ++i, y += 0x34) {
        const auto& group = bin[i];
        if (group.type >= icons.textures.size()) {
            continue;
        }
        const auto& image = icons.bitmaps.images[group.type];
        const int top = y + ((0x2a - image.height) >> 1);
        level_.draw_image("ICONS.BMP", group.type, 0x240 + ((0x38 - image.width) >> 1), top);
        const auto count = std::to_string(group.count);
        const int x = 0x240 + ((0x38 - level_.text_width(count)) >> 1);
        const int under = std::min(top + image.height + 1, 0x161);
        text(count, x - 2, under + 1, 0);
        text(count, x - 1, under, yellow);
    }
}

void Screens::draw_board(const Session& session) {
    const auto& puzzle = session.puzzle();
    const auto cursor = session.cursor();
    const bool over_board = on_board(cursor);
    const auto& held = puzzle.held();
    const bool shows_held = held && held->part_type != belt && held->part_type != rope;
    level_.draw_board_background();
    clip(8, 8, 0x237, 0x167);
    level_.draw_machine(puzzle.simulation(), shows_held && over_board ? &*held : nullptr);
    if (puzzle.status() == Puzzle::Status::Editing) {
        draw_selection(session);
        draw_path(session);
    }
    unclip();
    draw_bin(session);
    draw_frame(session);
    if (shows_held && !over_board) { // 24DE:131C
        level_.draw_image("ICONS.BMP", held->part_type, cursor.x, cursor.y);
    }
}

void Screens::draw_selection(const Session& session) {
    const auto& puzzle = session.puzzle();
    const auto cursor = session.cursor();
    const auto held = puzzle.held_outline();
    if (held && !on_board(cursor)) {
        return;
    }
    const auto& shown = held ? *held : puzzle.selection();
    if (!held && shown.body == no_body) {
        return;
    }
    const auto image = !held                    ? selected_outline
                       : puzzle.can_drop(cursor) ? free_outline
                                                 : blocked_outline;
    draw_outline(shown, image);
}

void Screens::draw_outline(const Selection& shown, std::size_t image) { // 24DE:1429
    const auto position = shown.position;
    const auto size = shown.size;
    const int phase = static_cast<int>(frame_ & 3);
    const int left = std::max<int>(position.x, 8);
    const int top = std::max<int>(position.y, 8);
    const int right = std::min(position.x + size.width - 1, 0x237);
    const int bottom = std::min(position.y + size.height - 1, 0x167);
    if (left > right || top > bottom) {
        return;
    }
    const auto mouse = [this](std::size_t index, int x, int y) {
        level_.draw_image("MOUSE.BMP", index, x, y);
    };
    if (image == blocked_outline) {
        for (const int shift : {1, 0}) {
            const auto value = level_.color(shift != 0 ? std::uint8_t{0} : light_red);
            SDL_SetRenderDrawColor(renderer_, value.r, value.g, value.b, 255);
            SDL_RenderDrawLine(renderer_, left, top + shift, right, bottom + shift);
            SDL_RenderDrawLine(renderer_, left, bottom + shift, right, top + shift);
        }
    }
    clip(left, top, right, bottom);
    if (position.x >= 8) {
        mouse(image + 1, left, top - 4 + phase);
        mouse(image + 1, left, top + 124 + phase);
    }
    if (position.y >= 8) {
        mouse(image, left - phase, top);
    }
    if (position.x + size.width - 1 <= 0x237) {
        mouse(image + 1, right, top - phase);
        mouse(image + 1, right, top + 128 - phase);
    }
    if (position.y + size.height - 1 <= 0x167) {
        mouse(image, left - 4 + phase, bottom);
    }
    clip(8, 8, 0x237, 0x167);
    const int width = right - left + 1;
    const int height = bottom - top + 1;
    const int x1 = left - 12;
    const int x2 = x1 + (width >> 1) + 6;
    const int x3 = x1 + width + 12;
    const int y1 = top - 11;
    const int y2 = y1 + (height >> 1) + 6;
    const int y3 = y1 + height + 12;
    mouse(27, x1, y1);
    if (shown.resizes_x) {
        mouse(28, x1, y2);
        mouse(28, x3, y2);
    }
    if (shown.resizes_y) {
        mouse(29, x2, y1);
        mouse(29, x2, y3);
    }
    if (shown.flips_x) {
        mouse(30, x1, y3);
    }
    if (shown.flips_y) {
        mouse(31, x3, y3);
    }
}

// 1DFF:1E94 and 1DFF:1F90: from the last part tied to the cursor.
void Screens::draw_path(const Session& session) {
    const auto& puzzle = session.puzzle();
    const auto& path = puzzle.path();
    const auto cursor = session.cursor();
    if (!puzzle.held() || path.empty() || !on_board(cursor)) {
        return;
    }
    const auto line = [&](Point from, Point to, std::uint8_t color) {
        const auto value = level_.color(color);
        SDL_SetRenderDrawColor(renderer_, value.r, value.g, value.b, 255);
        SDL_RenderDrawLine(renderer_, from.x, from.y, to.x, to.y);
    };
    const auto on_screen = [](int x, int y) {
        return Point{static_cast<std::int16_t>(x - view_origin),
                     static_cast<std::int16_t>(y - view_origin)};
    };
    const auto& bodies = puzzle.simulation().bodies();
    const auto& start = bodies[path.front()];
    Point last;
    if (puzzle.held()->part_type == belt) {
        last = on_screen(start.position.x + start.initial.belt_loc.first,
                         start.position.y + start.initial.belt_loc.second);
    } else {
        const auto& knot = start.rope_points[puzzle.path_slot()];
        last = on_screen(start.position.x + knot.x, start.position.y + knot.y);
        for (const auto index : path | std::views::drop(1)) {
            const auto& body = bodies[index];
            const auto side = body.type == pulley ? pulley_point(body, 1) : body.position;
            const auto next = on_screen(side.x, side.y);
            line(last, next, orange);
            last = next;
        }
    }
    line(last, cursor, puzzle.can_drop(cursor) ? light_green : light_red);
}

void Screens::draw_scores(const Session& session) { // 1DFF:0F29 and 1000:25D8
    fill(0, score_top, 640, 80, 0);
    level_.draw_image("SCORE1.BMP", 0, 3, score_top);
    level_.draw_image("SCORE1.BMP", 1, 0x107, score_top);
    level_.draw_image("SCORE1.BMP", 2, 0x1bb, score_top);
    clip(0, score_top + 27, 639, score_top + 69);
    draw_digits(static_cast<int>(session.score() % 1'000'000), 6, 0xd0, 0);
    draw_digits(session.building_bonus(), 4, 0x184, session.building_roll());
    draw_digits(session.running_bonus(), 4, 0x238, session.running_roll());
    unclip();
}

// 1000:262B: a digit turns with the previous one when that one goes back to nine.
void Screens::draw_digits(int value, int count, int right, int roll) {
    bool turns = roll > 0;
    for (int i = 0; i < count; ++i, value /= 10, right -= 0x20) {
        const int digit = value % 10;
        level_.draw_image("SCORE2.BMP", digit < 5 ? 0 : 1, right,
                          score_top + 6 - Session::digit_height * (digit % 5) + (turns ? roll : 0));
        turns = turns && digit == 0;
    }
}

// ---- Control panel (1DFF:3642) --------------------------------------------

void Screens::draw_panel(const Session& session) {
    const auto pressed = [&](Widget widget) -> std::size_t {
        return session.pressing() && session.pressed() == widget ? 1 : 0;
    };
    const auto& puzzle = session.puzzle();
    level_.draw_board_background();
    draw_bin(session);
    draw_frame(session);
    draw_wood(0x20, 0x20, 0x220, 0x158, Shadow::yes);
    draw_inset(0x110, 0x48, 0x100, 0xa0, board_color);
    draw_sign(session.freeform()
                  ? session.title()
                  : "PUZZLE " + std::to_string(session.number()) + ": " + session.title(),
              0x3c, 0x27, 0x1bc);
    draw_paper(0x110, 0xff, 0x100, 0x4c);
    draw_text_box(session.objective(), 0x114, 0x104, 0xf8, 0x44);

    clip(0x110, 0x48, 0x20f, 0xe7); // 1DFF:376C
    constexpr int preview_scale = 0x40000 / (board_width + view_origin);
    level_.set_view({0x110 + (-view_origin * preview_scale >> 10),
                     0x48 + (-view_origin * preview_scale >> 10), preview_scale, 0x200});
    level_.draw_machine(puzzle.simulation());
    level_.set_view(LevelRenderer::board_view);
    unclip();

    draw_paper(0x2c, 0x42, 0xd0, 0x109);
    panel(16 + pressed(Widget::Play), 0x3a, 0x5b);
    panel(18 + pressed(Widget::Quit), 0xd8, 0x60);
    panel(31 + pressed(Widget::Restart), 0xbc, 0x5c);
    panel(41 + pressed(Widget::Select), 0x6d, 0x85);
    if (session.freeform()) {
        panel(33 + pressed(Widget::Load), 0x96, 0x8c);
        panel(29 + pressed(Widget::Load), 0xa6, 0x8b);
        panel(35 + pressed(Widget::Save), 200, 0x8c);
        panel(29 + pressed(Widget::Save), 0xd8, 0x8b);
    } else {
        panel(27 + pressed(Widget::Freeform), 0x39, 0x86);
    }

    for (int x = 0x84; x < 0xb4; x += 8) { // 1DFF:3ADF
        for (int y = 0x5f; y < 0x78; y += 8) {
            panel(43, x, y);
        }
    }
    panel(37 + pressed(Widget::VolumeUp), 0x58, 0x5d);
    panel(39 + pressed(Widget::VolumeDown), 0x58, 0x6f);
    panel(20, 0x6e, 0x60);
    constexpr std::array<int, 6> bars{133, 136, 142, 148, 155, 163};
    for (int i = 0; i < session.progress().volume; ++i) {
        panel(21 + static_cast<std::size_t>(i), bars[static_cast<std::size_t>(i)], 0x69 - 2 * i);
    }
    const auto& machine = puzzle.simulation();
    panel(7, 0x41, 200); // 1DFF:3BE6
    panel(9, 0x3d, 0xe5);
    panel(6, machine.gravity() * 0xa0 / maximum_gravity + 0x3d, 0xe0);
    panel(8, 0x41, 0x114); // 1DFF:3C7B
    panel(9, 0x3d, 0x131);
    panel(6, machine.air_pressure() * 0xa0 / maximum_air_pressure + 0x3d, 300);
    panel(3, 0x53, 0x42);
    panel(5, 100, 0xb2);
    panel(4, 0x5b, 0xfe);
}

// ---- Puzzle selection (1DFF:14C5) -----------------------------------------

void Screens::draw_puzzles(const Session& session) {
    const auto pressed = [&](Widget widget) -> std::size_t {
        return session.pressing() && session.pressed() == widget ? 1 : 0;
    };
    draw_wood(0x20, 0x20, 0x220, 0x158, Shadow::no);
    draw_sign("SELECT PUZZLE", 0xa8, 0x27, 0xc0);
    draw_sign("PASSWORD", 0x20, 0x13c, 0x60);
    draw_small_frame(0x1cc, 0x42, 32, 32);
    draw_small_frame(0x1cc, 0x108, 32, 32);
    draw_small_frame(0x1f0, 300, 40, 40);
    panel(37 + pressed(Widget::ListUp), 0x1d4, 0x46);
    panel(39 + pressed(Widget::ListDown), 0x1d4, 0x110);
    panel(16 + pressed(Widget::Accept), 0x200, 0x12e);
    draw_inset(0x30, 0x48, 400, 0xd8, 0);
    for (int line = 0; line < Session::list_lines; ++line) {
        const int number = session.first_listed() + line;
        if (number > session.puzzle_count()) {
            break;
        }
        text("PUZZLE " + std::to_string(number) + ": " + session.puzzle_title(number), 0x34,
             0x4c + 10 * line,
             number == session.selected_puzzle()       ? white
             : number > session.progress().unlocked ? light_red
                                                       : light_green);
    }
    draw_inset(0x90, 0x13c, 0x130, 0x10, 0);
    const bool star = session.typing() && (frame_ & 8) != 0;
    text(session.field() + (star ? "*" : ""), 0x94, 0x140, white);
}

// ---- Files of the freeform mode -------------------------------------------

void Screens::draw_files(const Session& session) {
    const auto pressed = [&](Widget widget) {
        return session.pressing() && session.pressed() == widget;
    };
    draw_wood(0x30, 0x31, 0x110, 0x149, Shadow::yes);
    draw_small_frame(0x36, 0x129, 0x40, 0x20);
    draw_small_frame(0xb6, 0x129, 0x50, 0x20);
    draw_small_frame(0xbc, 0x74, 32, 32);
    draw_small_frame(0xbc, 0xe0, 32, 32);
    draw_sign(session.saving() ? "SAVE MACHINE" : "LOAD MACHINE", 0x50, 0x34, 0xa0);
    draw_button(session.saving() ? "SAVE" : "LOAD", 0x40, 0x130, pressed(Widget::FileOk));
    draw_button("CANCEL", 0xc0, 0x130, pressed(Widget::FileCancel));
    panel(pressed(Widget::FileUp) ? 38 : 37, 0xc4, 0x78);
    panel(pressed(Widget::FileDown) ? 40 : 39, 0xc4, 0xe8);
    draw_inset(0x40, 0x56, 0xb8, 0x10, 0);
    text("*.TIM", 0x44, 0x5a, white);
    draw_inset(0x40, 0x78, 0x70, 0x80, 0);
    const auto& files = session.files();
    for (int line = 0; line < Session::file_lines; ++line) {
        const auto index = static_cast<std::size_t>(session.first_file() + line);
        if (index < files.size()) {
            const bool chosen = files[index] == session.field() + ".TIM";
            text(files[index], 0x44, 0x7c + 10 * line, chosen ? white : light_green);
        }
    }
    draw_sign("File Name:", 0x30, 0x10c, 0x54);
    draw_inset(0x90, 0x10c, 0x70, 0x10, 0);
    const bool star = session.typing() && (frame_ & 8) != 0;
    text(session.field() + (star ? "*" : ""), 0x94, 0x110, white);
}

// ---- Windows --------------------------------------------------------------

void Screens::draw_dialog(const Session::Dialog& dialog) { // 24DE:08B8
    draw_wood(0xb0, 0x70, 400, 0xf8, Shadow::yes);
    draw_sign(dialog.title, 0xb8, 0x74, 0xd0);
    draw_paper(0xb8, 0x90, 0xd0, 0x5a);
    draw_text_box(dialog.text, 0xbc, 0x94, 200, 0x30);
    draw_button(dialog.yes, 200, 0xd4, false);
    if (!dialog.no.empty()) {
        draw_button(dialog.no, 0x168 - round_up(level_.text_width(dialog.no)), 0xd4, false);
    }
}

void Screens::draw_solved(const Session& session) { // 24DE:0AE5
    draw_wood(0xb0, 0x70, 400, 0xf8, Shadow::yes);
    draw_sign("PUZZLE " + std::to_string(session.number()) + " COMPLETED!", 0xb8, 0x80, 0xd0);
    draw_sign("Total bonus points: " + std::to_string(session.points()), 0xb8, 0x9c, 0xd0);
    if (!session.password().empty()) {
        draw_sign("New Password", 0xb8, 0xc4, 0xd0);
        draw_sign(session.password(), 0xb8, 0xd8, 0xd0);
    }
    constexpr std::string_view label = "(click button to continue)";
    text(label, 0xd3, 0xee, 0);
    text(label, 0xd4, 0xed, white);
}

void Screens::draw_cursor(const Session& session) { // 1000:467D
    constexpr std::array<Point, 9> hot_spots{
        {{0, 0}, {8, 10}, {4, 0}, {5, 0}, {6, 0}, {3, 0}, {7, 0}, {0, 0}, {3, 0}}};
    const auto image = cursor_image(session);
    const auto spot = image < hot_spots.size() ? hot_spots[image] : Point{};
    level_.draw_image("MOUSE.BMP", image, session.cursor().x - spot.x, session.cursor().y - spot.y);
}

void Screens::draw_hint(std::string_view value) {
    const auto grey = level_.color(7);
    level_.draw_text(value, 8, score_top + 92, screen_width, grey);
}

void Screens::draw(const Session& session) {
    ++frame_;
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    switch (session.screen()) {
    case Session::Screen::Logo: draw_logo(session); return;
    case Session::Screen::Title: draw_title(session); return;
    case Session::Screen::Finished: return;
    case Session::Screen::Board: draw_board(session); break;
    case Session::Screen::Solved:
        draw_board(session);
        draw_solved(session);
        break;
    case Session::Screen::Panel: draw_panel(session); break;
    case Session::Screen::Puzzles:
        draw_panel(session);
        draw_puzzles(session);
        break;
    case Session::Screen::Files:
        draw_panel(session);
        draw_files(session);
        break;
    }
    draw_scores(session);
    if (const auto& dialog = session.dialog()) {
        draw_dialog(*dialog);
    }
    draw_cursor(session);
}

} // namespace tim
