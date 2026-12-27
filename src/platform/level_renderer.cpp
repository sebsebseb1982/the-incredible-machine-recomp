#include "level_renderer.h"

#include "core/file_io.h"
#include "game/level_sprites.h"
#include "game/puzzle.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <ranges>

namespace tim {
namespace {

constexpr std::uint16_t belt = 8;
constexpr std::uint16_t rope = 10;
constexpr std::uint16_t rope_end = 49;       // Never drawn: the rope is.
constexpr std::uint16_t removed_flag = 0x2000; // flags2
constexpr std::uint8_t beam_color = 14;      // 24DE:23D5
constexpr std::uint8_t belt_color = 0;       // 24DE:1A1A
constexpr std::uint8_t rope_color = 6;       // 24DE:1DCF
constexpr std::uint8_t background_color = 3; // 24DE:0C4F

bool has_suffix(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           ascii_iequals(value.substr(value.size() - suffix.size()), suffix);
}

} // namespace

LevelRenderer::LevelRenderer(SDL_Renderer* renderer, const ResourceArchive* archive)
    : renderer_(renderer), archive_(archive) {
    if (archive_ != nullptr) {
        palette_ = parse_vga_palette(archive_->load("TIM.PAL"));
        if (archive_->find("MEMOFNT8.FNT") != nullptr) {
            font_ = parse_font(archive_->load("MEMOFNT8.FNT"));
            make_glyphs();
        }
    }
}

SDL_Color LevelRenderer::color(std::uint8_t index) const {
    if (!palette_) {
        return index == background_color ? SDL_Color{32, 90, 100, 255}
                                         : SDL_Color{235, 235, 235, 255};
    }
    const auto& value = (*palette_)[index];
    return {value.r, value.g, value.b, 255};
}

void LevelRenderer::set_color(std::uint8_t index) {
    const auto value = color(index);
    SDL_SetRenderDrawColor(renderer_, value.r, value.g, value.b, 255);
}

SDL_Point LevelRenderer::on_screen(int x, int y) const {
    return {view_.x + (x * view_.position_scale >> 10), view_.y + (y * view_.position_scale >> 10)};
}

void LevelRenderer::make_glyphs() {
    int width = 0;
    for (const auto& glyph : font_->glyphs) {
        glyph_positions_.push_back(width);
        width += glyph.width;
    }
    IndexedBitmap image;
    image.width = static_cast<std::uint16_t>(width);
    image.height = font_->height;
    image.pixels.resize(static_cast<std::size_t>(width) * font_->height);
    for (std::size_t i = 0; i < font_->glyphs.size(); ++i) {
        const auto& glyph = font_->glyphs[i];
        for (std::size_t j = 0; j < glyph.pixels.size(); ++j) {
            if (glyph.pixels[j]) {
                image.pixels[j / glyph.width * static_cast<std::size_t>(width) +
                             static_cast<std::size_t>(glyph_positions_[i]) + j % glyph.width] = std::uint8_t{0};
            }
        }
    }
    Palette white{};
    white[0] = {255, 255, 255, 255};
    glyphs_ = make_texture(renderer_, image, white);
}

const LevelRenderer::SpriteSet& LevelRenderer::images(const std::string& resource_name) {
    const auto [position, inserted] = images_.try_emplace(resource_name);
    auto& set = position->second;
    if (inserted && archive_ != nullptr && archive_->find(resource_name) != nullptr) {
        set.bitmaps = decode_bmp(archive_->load(resource_name));
        for (auto& image : set.bitmaps.images) {
            if (resource_name == "MOUSE.BMP") { // Cursors are stored on a black background.
                std::ranges::replace(image.pixels, std::optional<std::uint8_t>(std::uint8_t{0}),
                                     std::nullopt);
            }
            set.textures.push_back(make_texture(renderer_, image, *palette_));
        }
    }
    return set;
}

void LevelRenderer::draw_image(const std::string& resource_name, std::size_t index, int x, int y) {
    const auto& set = images(resource_name);
    if (index < set.textures.size()) {
        const auto& image = set.bitmaps.images[index];
        const SDL_Rect destination{x, y, image.width, image.height};
        SDL_RenderCopy(renderer_, set.textures[index].get(), nullptr, &destination);
    }
}

void LevelRenderer::draw_board_background() {
    set_color(background_color);
    const SDL_Rect board{board_left, board_top, board_width, board_height};
    SDL_RenderFillRect(renderer_, &board);
}

void LevelRenderer::draw_machine(const Simulation& simulation, const Part* held) {
    const auto& bodies = simulation.bodies();
    const auto draw_line = [this](Point from, Point to) {
        const auto start = on_screen(from.x, from.y);
        const auto end = on_screen(to.x, to.y);
        SDL_RenderDrawLine(renderer_, start.x, start.y, end.x, end.y);
    };
    const auto draw_belt = [&](const Body& body) {
        if (body.ends[0] == no_body || body.ends[1] == no_body) {
            return;
        }
        set_color(belt_color);
        for (const auto& line : belt_lines(bodies[body.ends[0]], bodies[body.ends[1]])) {
            draw_line(line.from, line.to);
        }
    };
    const auto draw_rope = [&](std::size_t index) {
        set_color(rope_color);
        for (const auto& line : rope_lines(simulation, index)) {
            if (line.sag < 5) { // 24DE:1D59
                draw_line(line.from, line.to);
                continue;
            }
            // 24DE:1B9D: a parabola drawn as sixteen lines.
            constexpr int count = 16;
            const int middle_x = (line.from.x + line.to.x) >> 1;
            const int middle_y = ((line.from.y + line.to.y) >> 1) + line.sag;
            std::array<SDL_Point, count + 1> points{};
            for (int i = 0; i <= count; ++i) {
                const auto at = [i](int from, int middle, int to) {
                    return ((count - i) * (count - i) * from + 2 * i * (count - i) * middle +
                            i * i * to) >> 8;
                };
                points[static_cast<std::size_t>(i)] = on_screen(
                    at(line.from.x, middle_x, line.to.x), at(line.from.y, middle_y, line.to.y));
            }
            SDL_RenderDrawLines(renderer_, points.data(), static_cast<int>(points.size()));
        }
        if (bodies[index].rope.ends[0] != no_body) {
            constexpr std::size_t knot = 36;
            const auto& set = images("GP_BORD.BMP");
            for (const auto& point : bodies[index].rope.points) {
                if (knot < set.textures.size()) {
                    const auto place = on_screen(point.x - 5, point.y - 2);
                    const auto& image = set.bitmaps.images[knot];
                    const SDL_Rect destination{place.x, place.y, scaled(image.width),
                                               scaled(image.height)};
                    SDL_RenderCopy(renderer_, set.textures[knot].get(), nullptr, &destination);
                }
            }
        }
    };
    // Each part is inserted at the head of its layer: the last one is drawn first.
    for (int layer = static_cast<int>(sprite_layer_count) - 1; layer >= 0; --layer) {
        for (const auto* list : {&simulation.moving(), &simulation.fixed()}) {
            for (const auto index : *list | std::views::reverse) {
                const auto& body = bodies[index];
                if ((body.flags2 & removed_flag) != 0 || body.type == rope_end) {
                    continue;
                }
                if (body.focus != no_body && find_part_type(body.type)->layer == layer) {
                    draw_beam(simulation, body);
                }
                if (body.type != belt && body.type != rope) {
                    draw_layer(body.drawn(), layer);
                } else if (find_part_type(body.type)->layer != layer) {
                    continue;
                } else if (body.type == belt) {
                    draw_belt(body);
                } else {
                    draw_rope(index);
                }
            }
        }
        if (held != nullptr && find_part_type(held->part_type)->layer == layer) {
            draw_part(*held);
        }
    }
}

// 24DE:23D5: from the lens of a magnifier to what it burns.
void LevelRenderer::draw_beam(const Simulation& simulation, const Body& lens) {
    const auto fill = color(beam_color);
    const auto target = fuse_position(simulation.bodies()[lens.focus]);
    const int x = lens.position.x + ((lens.drawn().flags2 & 0x10) != 0 ? -1 : 15);
    const auto top = on_screen(x, lens.position.y + 6);
    const auto bottom = on_screen(x, lens.position.y + 16);
    const auto point = on_screen(target.x, target.y);
    // By columns: SDL 2.0.12, which some consoles have, cannot fill triangles.
    SDL_SetRenderDrawColor(renderer_, fill.r, fill.g, fill.b, fill.a);
    const int length = std::abs(point.x - top.x);
    const int direction = point.x < top.x ? -1 : 1;
    for (int i = 0; i <= length; ++i) {
        const auto towards_point = [&](int y) {
            return length == 0 ? y : y + (point.y - y) * i / length;
        };
        const int column = top.x + direction * i;
        SDL_RenderDrawLine(renderer_, column, towards_point(top.y), column,
                           towards_point(bottom.y));
    }
}

void LevelRenderer::draw_part(const Part& part) {
    for (int layer = static_cast<int>(sprite_layer_count) - 1; layer >= 0; --layer) {
        draw_layer(part, layer);
    }
}

void LevelRenderer::draw_layer(const Part& part, int layer) {
    const auto& set = images("PART" + std::to_string(part.part_type) + ".BMP");
    const auto sprites = place_part_sprites(part, set.bitmaps);
    for (const auto& placement : sprites.placements) {
        if (placement.layer != layer) {
            continue;
        }
        const auto& image = set.bitmaps.images[placement.image];
        const auto place = on_screen(placement.x, placement.y);
        const SDL_Rect destination{place.x, place.y, scaled(image.width), scaled(image.height)};
        const auto flip = static_cast<SDL_RendererFlip>(
            (placement.flip_x ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE) |
            (placement.flip_y ? SDL_FLIP_VERTICAL : SDL_FLIP_NONE));
        SDL_RenderCopyEx(renderer_, set.textures[placement.image].get(), nullptr, &destination,
                         0.0, nullptr, flip);
    }
    // Red outline: not drawable. Belts and ropes have no size to outline.
    if (layer == 0 && !sprites.complete && part.size.first != 0 && part.size.second != 0) {
        draw_outline(part, SDL_Color{220, 80, 80, 255});
    }
}

void LevelRenderer::draw_outline(const Part& part, SDL_Color value) {
    const auto place = on_screen(part.original_pos.first, part.original_pos.second);
    const SDL_Rect rectangle{place.x, place.y, scaled(std::max<int>(part.size.first, 4)),
                             scaled(std::max<int>(part.size.second, 4))};
    SDL_SetRenderDrawColor(renderer_, value.r, value.g, value.b, 255);
    SDL_RenderDrawRect(renderer_, &rectangle);
}

int LevelRenderer::text_width(std::string_view text) const {
    return font_ ? static_cast<int>(font_->text_width(text)) : 0;
}

int LevelRenderer::draw_text(std::string_view text, int left, int top, int right,
                             SDL_Color value) {
    if (!font_) {
        return top;
    }
    SDL_SetTextureColorMod(glyphs_.get(), value.r, value.g, value.b);
    int x = left;
    int y = top;
    while (!text.empty()) {
        const auto space = text.find(' ');
        const auto word = text.substr(0, space);
        if (x > left && x + text_width(word) > right) {
            x = left;
            y += font_->height + 1;
        }
        for (const char character : text.substr(0, space == text.npos ? space : space + 1)) {
            const auto* glyph = font_->find(character);
            if (glyph == nullptr) {
                continue;
            }
            const auto position = glyph_positions_[static_cast<std::size_t>(
                glyph - font_->glyphs.data())];
            const SDL_Rect source{position, 0, glyph->width, font_->height};
            const SDL_Rect destination{x, y, glyph->width, font_->height};
            SDL_RenderCopy(renderer_, glyphs_.get(), &source, &destination);
            x += glyph->width;
        }
        text = space == text.npos ? std::string_view{} : text.substr(space + 1);
    }
    return y + font_->height + 1;
}

bool is_puzzle_name(std::string_view name) {
    return has_suffix(name, ".LEV");
}

std::vector<std::string> level_names(const ResourceArchive& archive) {
    std::vector<std::string> result;
    for (const auto& entry : archive.entries()) {
        if (is_puzzle_name(entry.resource_name) || has_suffix(entry.resource_name, ".GKC")) {
            result.push_back(entry.resource_name);
        }
    }
    std::ranges::sort(result, [](const std::string& a, const std::string& b) {
        return a.size() != b.size() ? a.size() < b.size() : a < b;
    });
    return result;
}

Level load_level(const ResourceArchive& archive, std::string_view name) {
    return Level::parse(archive.load(name),
                        is_puzzle_name(name) ? LevelMode::Puzzle : LevelMode::Freeform);
}

} // namespace tim
