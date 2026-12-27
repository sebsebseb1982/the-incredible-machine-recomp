#include "simulation_detail.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace tim {

using namespace detail;

namespace {

// 272C:1748 and 272C:29C6: what is thrown by an explosion or by a jack-in-the-box.
constexpr std::array<std::array<std::int16_t, 2>, 8> thrown_speeds{{{2, 0x1800},
                                                                    {6, 0x1600},
                                                                    {10, 0x1400},
                                                                    {0x15, 0x1200},
                                                                    {0x79, 0x1000},
                                                                    {0x97, 0xe00},
                                                                    {0xc9, 0xc00},
                                                                    {0x709, 0xa00}}};

std::int16_t thrown_speed(const Body& body) {
    return speed_for(thrown_speeds, find_part_type(body.type)->mass, 0x800);
}

bool is_flipped(const Body& body) {
    return (body.flags2 & flip_x_flag) != 0;
}

std::int16_t center_x(const Body& body) {
    return s16(body.position.x + (s16(body.size.width) >> 1));
}

std::int16_t center_y(const Body& body) {
    return s16(body.position.y + (s16(body.size.height) >> 1));
}

// Parts that catch fire some time after they get hot.
void light_when_hot(Body& body) {
    if (body.activity == 0 && body.heat > 20) {
        body.activity = 1;
    }
}

} // namespace

void Simulation::play(Sound sound) {
    sounds_.push_back(sound);
}

// Parts that make a noise as long as they run; those starting restart it.
void Simulation::keep_playing(Sound sound, bool starts) {
    if (starts) {
        play(sound);
    }
    lasting_.push_back(sound);
}

// 272C:2FFD
void Simulation::shake_cage(Body& cage) {
    if (cage.activity == 0) {
        play(Sound::mouse);
    }
    cage.activity = is_flipped(cage) ? -1 : 1;
    cage.counter = 100;
}

// 272C:1C9E. The normals of the outline are not computed again.
void Simulation::break_bowl(Body& bowl) {
    constexpr std::int16_t broken = 11;
    if (bowl.state < broken) {
        bowl.state = broken;
        show(bowl);
        play(Sound::glass);
        bowl.edges = 3;
        constexpr std::array<Point, 3> points{{{8, 47}, {24, 44}, {39, 47}}};
        for (std::size_t i = 0; i < points.size(); ++i) {
            bowl.outline[i].x = static_cast<std::uint8_t>(points[i].x);
            bowl.outline[i].y = static_cast<std::uint8_t>(points[i].y);
        }
    }
}

void Simulation::startle(Body& body) {
    if (body.type == cat && body.state == 0) {
        body.state = 1;
        body.counter = 0;
        show(body);
        play(Sound::cat);
    }
}

// 272C:14D3 and 272C:2ACB
void Simulation::toggle_switch(Body& body) {
    body.state = s16(body.state < 4 ? body.state + 4 : body.state - 4);
    shape(body);
    body.activity = body.state == body.initial.state1 ? 0 : 1;
    play(Sound::click);
}

// 1000:3566. The last one found comes first.
std::vector<Simulation::Neighbor> Simulation::around(const Body& body, unsigned lists, int left,
                                                     int right, int top, int bottom) const {
    std::vector<Neighbor> result;
    const auto search = [&](const std::vector<std::size_t>& list) {
        for (const auto index : list) {
            const auto& other = bodies_[index];
            if (&other == &body || (other.flags2 & removed_flag) != 0) {
                continue;
            }
            const auto from_left = s16(other.position.x + other.size.width - body.position.x);
            const auto from_right = s16(other.position.x - (body.position.x + body.size.width));
            const auto from_top = s16(other.position.y + other.size.height - body.position.y);
            const auto from_bottom = s16(other.position.y - (body.position.y + body.size.height));
            if (from_left < left || from_right > right || from_top < top || from_bottom > bottom) {
                continue;
            }
            const auto distance = magnitude(from_right) < magnitude(from_left)
                                      ? std::max<std::int16_t>(from_right, 1)
                                      : std::min<std::int16_t>(from_left, -1);
            result.insert(result.begin(), {index, distance});
        }
    };
    if ((lists & among_fixed) != 0) {
        search(fixed_);
    }
    if ((lists & among_moving) != 0) {
        search(moving_);
    }
    return result;
}

// 1000:36DE. The last one found comes first.
std::vector<std::size_t> Simulation::inside(const Body& body, unsigned lists, int left, int right,
                                            int top, int bottom) const {
    std::vector<std::size_t> result;
    const auto search = [&](const std::vector<std::size_t>& list) {
        for (const auto index : list) {
            const auto& other = bodies_[index];
            if (&other != &body && (other.flags2 & removed_flag) == 0 &&
                other.position.x < body.position.x + right &&
                body.position.x + left < s16(other.position.x + other.size.width) &&
                other.position.y < body.position.y + bottom &&
                body.position.y + top < s16(other.position.y + other.size.height)) {
                result.insert(result.begin(), index);
            }
        }
    };
    if ((lists & among_fixed) != 0) {
        search(fixed_);
    }
    if ((lists & among_moving) != 0) {
        search(moving_);
    }
    return result;
}

// Part at the other end of the belt, unless it is a motor itself.
Body* Simulation::driven_by(const Body& body) {
    if (body.belt == no_body || (bodies_[body.belt].flags2 & first_flag) != 0) {
        return nullptr;
    }
    return &bodies_[body.belt];
}

// Gives power to what is plugged into a part.
void Simulation::feed(const Body& source) {
    for (const auto index : source.plugs) {
        if (index != no_body) {
            bodies_[index].activity = source.activity;
        }
    }
}

void Simulation::blow(Body& body, std::int16_t force, std::int16_t distance) const {
    const auto strength = s16(0x100 - magnitude(distance));
    const auto push = (std::int32_t{force} * strength) >> 8;
    body.velocity.x = s16(body.velocity.x + push / find_part_type(body.type)->mass);
    clamp_velocity(body);
    if (body.type == candle) {
        body.heat = 0;
        body.activity = 0;
        body.state = 0;
    }
}

// End of 272C:098A and 272C:3635: a flame lights fuses, pops balloons, and frightens
// cats.
void Simulation::burn(const Body& flame, int left, int right, int top, int bottom) {
    for (const auto* list : {&fixed_, &moving_}) { // 1000:38B9
        for (const auto index : *list) {
            auto& other = bodies_[index];
            const auto fuse = fuse_of(other);
            const int x = other.position.x + fuse.x - flame.position.x;
            const int y = other.position.y + fuse.y - flame.position.y;
            if (&other != &flame && (other.flags2 & removed_flag) == 0 &&
                (other.flags3 & fuse_flag) != 0 && x >= left && x <= right && y >= top &&
                y <= bottom && other.activity == 0) {
                other.activity = 1;
            }
        }
    }
    if ((flame.state & 1) != 0) {
        for (const auto index : inside(flame, among_moving, left, right, top, bottom)) {
            auto& other = bodies_[index];
            if (other.type == balloon) {
                other.activity = 1;
            }
            startle(other);
        }
    }
}

// 272C:1328
void Simulation::explode(Body& body) {
    body.state = 5;
    play(Sound::explosion);
    add_explosion({s16(body.position.x - 15), s16(body.position.y - 19)});
    body.flags2 |= removed_flag;
}

void Simulation::add_explosion(Point position) {
    spawn(explosion, position);
}

// 272C:1649
void Simulation::blast(const Body& center) {
    for (const auto& neighbor : around(center, among_all, -20, 20, -24, 24)) {
        auto& other = bodies_[neighbor.body];
        if ((other.flags1 & placed_moving) == 0) {
            if (other.type == wall || other.type == wood_wall) {
                break_wall(neighbor.body, center);
            } else if (other.type == mouse_cage) {
                shake_cage(other);
            } else if (other.type == fish_bowl) {
                break_bowl(other);
            }
        } else if (other.type == balloon) {
            other.activity = 1;
        } else if (other.type == dynamite) {
            explode(other);
        } else { // 1000:3DA5 and 1000:7223
            const auto speed = thrown_speed(other);
            const auto angle = direction(s16(center_x(center) - center_x(other)),
                                         s16(center_y(other) - center_y(center)));
            other.velocity = {scale(speed, sine(angle), 14), scale(speed, cosine(angle), 14)};
        }
    }
}

// 272C:17BC: makes a hole in a wall, which may leave two parts.
void Simulation::break_wall(std::size_t index, const Body& center) {
    auto& body = bodies_[index];
    const bool horizontal = s16(body.size.height) < s16(body.size.width);
    const auto middle = horizontal ? center_x(center) : center_y(center);
    const auto on_grid = [](int value) { return s16((value & 0xfff0) + 8); };
    const auto hole_start = on_grid(middle - 32);
    const auto hole_end = on_grid(middle + 24);
    auto& place = horizontal ? body.position.x : body.position.y;
    auto& length = horizontal ? body.size.width : body.size.height;
    const int end = place + length;
    if (place < hole_start) {
        if (hole_end < end) {
            Body rest = body;
            rest.temporary = true;
            rest.flags1 |= in_play_flag;
            (horizontal ? rest.position.x : rest.position.y) = hole_end;
            (horizontal ? rest.size.width : rest.size.height) =
                static_cast<std::uint16_t>(end - hole_end);
            shape(rest);
            bodies_.push_back(std::move(rest));
            insert(bodies_.size() - 1);
        }
        if (hole_start < end) {
            length = static_cast<std::uint16_t>(hole_start - place);
        }
        shape(body);
    } else if (hole_end < end) {
        if (place < hole_end) {
            length = static_cast<std::uint16_t>(end - hole_end);
            place = hole_end;
            shape(body);
        }
    } else if (place < hole_end && hole_start < end) {
        body.flags2 |= removed_flag;
    }
}

// Function at +26 of the part table.
void Simulation::update(std::size_t index) {
    auto& body = bodies_[index];
    // A gear that is jammed holds the parts behind its belt.
    const auto stop_with_gear = [&] {
        if (body.activity != 0 && body.belt != no_body) {
            const auto& other = bodies_[body.belt];
            if (other.type == gear && other.previous_state == other.older_state) {
                body.activity = 0;
            }
        }
    };
    switch (body.type) {
    case balloon: // 272C:018E
        if (body.activity == 0) {
            break;
        }
        body.flags2 |= updated_flag;
        if (body.state == 6) {
            body.flags2 |= removed_flag;
            break;
        }
        if (body.activity == 1) {
            release_rope(index);
        }
        if (body.state == 0) {
            play(Sound::pop);
        }
        body.state = s16(body.state + 1);
        show(body);
        break;
    case conveyor: // 272C:2592, seven images per width.
        stop_with_gear();
        if (body.activity != 0) {
            keep_playing(Sound::conveyor, body.state == body.previous_state);
        }
        if (body.activity > 0) {
            body.state = s16((body.state + 1) % 7 == 0 ? body.state - 6 : body.state + 1);
        } else if (body.activity < 0) {
            body.state = s16(body.state % 7 == 0 ? body.state + 6 : body.state - 1);
        }
        break;
    case mouse_cage: // 272C:2F3E
        if (body.activity == 0) {
            // A cat next to the cage frightens the mouse.
            for (const auto& neighbor : around(body, among_moving, -16, 16, 0, 0)) {
                if (bodies_[neighbor.body].type == cat) {
                    body.activity = 1;
                }
            }
        }
        if (auto* other = driven_by(body)) {
            other->activity = body.activity;
        }
        if (body.activity != 0) {
            body.state ^= 1;
            body.counter = s16(body.counter - 1);
            if (body.counter == 0) {
                body.activity = 0;
            }
        }
        break;
    case seesaw:
        update_seesaw(index);
        break;
    case cat:
        update_cat(body);
        break;
    case jack_in_the_box:
        update_jack(body);
        break;
    case gear:
        turn_gear(index);
        break;
    case fish_bowl: // 272C:1C5F
        if (body.heat < 20) {
            body.state = s16(body.state + 1);
        }
        if (body.state == 11) {
            body.state = 0;
        } else if (body.state >= 23) {
            body.state = 14;
            body.heat = s16(body.heat + 1);
        }
        show(body);
        break;
    case bellows: // 272C:0405
        body.flags2 |= updated_flag;
        if (body.activity == 1 && body.state != 2) {
            body.state = s16(body.state + 1);
            const bool flipped = is_flipped(body);
            for (const auto& neighbor :
                 around(body, among_all, flipped ? -128 : 0, flipped ? 0 : 128, -10, 0)) {
                auto& other = bodies_[neighbor.body];
                if ((other.flags1 & placed_moving) != 0) {
                    blow(other, flipped ? -0x800 : 0x800, neighbor.distance);
                } else if (other.type == windmill) {
                    other.activity = 1;
                    other.heat = 20;
                }
            }
        }
        if (body.state != body.previous_state) {
            shape(body);
            show(body);
            if (body.previous_state == 0 || body.previous_state == 2) {
                play(Sound::creak);
            }
        }
        break;
    case cannon: { // 272C:0A5D
        light_when_hot(body);
        constexpr std::int16_t last_state = 11;
        if (body.activity == 0 || body.state == last_state) {
            break;
        }
        if (body.state != 7) {
            body.state = s16(body.state + 1);
        } else {
            body.heat = s16(body.heat + 1);
            if (body.heat > 3) {
                body.state = s16(body.state + 1);
            }
        }
        show(body);
        if (body.state == 8) {
            play(Sound::cannon);
        }
        if (body.state == 9) {
            const bool flipped = is_flipped(body);
            auto& ball = spawn(cannonball, {s16(body.position.x + (flipped ? -48 : 97)),
                                            s16(body.position.y - 7)});
            ball.previous = ball.older = {s16(ball.position.x + (flipped ? 24 : -24)),
                                          s16(ball.position.y + 8)};
            ball.velocity = {s16(flipped ? -0x3000 : 0x3000), -0x1000};
            clamp_velocity(ball);
        }
        break;
    }
    case dynamite: // 272C:12C2
        light_when_hot(body);
        if (body.activity != 0) {
            if (body.state == 5) {
                explode(body);
            } else {
                body.state = s16(body.state + 1);
                show(body);
            }
        }
        break;
    case bullet: // 272C:08F1: it disappears once it is no longer at full speed.
        if (body.state == 2) {
            body.flags2 |= removed_flag;
        } else if (body.state == 1 || magnitude(body.velocity.x) != 0x3000) {
            if (body.state == 0) {
                body.edges = 0;
                play(Sound::shot);
            }
            body.state = s16(body.state + 1);
            show(body);
        }
        break;
    case power_switch: // 272C:15CE
        body.flags2 |= updated_flag;
        feed(body);
        break;
    case detonator: // 272C:332A
        if (body.activity == 0) {
            break;
        }
        if (body.state == 1) {
            play(Sound::explosion);
            add_explosion({s16(body.position.x + (is_flipped(body) ? 80 : -16)), body.position.y});
        }
        if (body.state != 2) {
            body.state = s16(body.state + 1);
            shape(body);
            show(body);
        }
        break;
    case fan: { // 272C:1A82
        if (body.activity == 0) {
            break;
        }
        keep_playing(Sound::fan, body.state == body.previous_state);
        body.state = s16(body.state == 3 ? 0 : body.state + 1);
        const bool flipped = is_flipped(body);
        for (const auto& neighbor :
             around(body, among_all, flipped ? -256 : 0, flipped ? 0 : 256, -10, 0)) {
            auto& other = bodies_[neighbor.body];
            if (other.moving) {
                blow(other, flipped ? -0x1000 : 0x1000, neighbor.distance);
            } else if (other.type == windmill && magnitude(neighbor.distance) < 200) {
                other.activity = 1;
                other.heat = 20;
            }
        }
        show(body);
        break;
    }
    case flashlight: // 272C:1D78
        if (body.activity != 0 && body.state == 0) {
            body.state = 1;
            shape(body);
            show(body);
            play(Sound::click);
        }
        break;
    case generator: // 272C:1E5C
        stop_with_gear();
        if (body.activity != 0) {
            keep_playing(Sound::motor, body.state == body.previous_state);
            const int step = body.activity > 0 ? 1 : -1;
            body.state = s16((body.state & ~3) | ((body.state + step) & 3));
            show(body);
        }
        feed(body);
        break;
    case gun: // 272C:22AE
        if (body.activity == 0 || body.state == 6) {
            break;
        }
        body.state = s16(body.state + 1);
        show(body);
        if (body.state == 2) {
            play(Sound::shot);
        }
        if (body.state == 3) {
            const bool flipped = is_flipped(body);
            auto& shot = spawn(bullet, {s16(body.position.x + (flipped ? -32 : 36)),
                                        s16(body.position.y + 3)});
            if (flipped) {
                shot.flags2 |= flip_x_flag;
                shape(shot);
            }
            shot.previous.x = shot.older.x = s16(shot.position.x + (flipped ? 24 : -24));
            shot.velocity.x = s16(flipped ? -0x3000 : 0x3000);
            clamp_velocity(shot);
        }
        break;
    case lamp: // 272C:2B99
        if (body.activity != 0 && (body.state == 0 || body.state == 2)) {
            body.state = s16(body.state + 1);
            shape(body);
            show(body);
        }
        break;
    case magnifier:
        update_magnifier(body);
        break;
    case monkey:
        update_monkey(body);
        break;
    case glove:
        update_glove(body);
        break;
    case rocket: // 272C:3635
        body.contact.body = no_body;
        light_when_hot(body);
        if (body.activity == 0) {
            break;
        }
        body.state = s16(body.state == 9 ? 7 : body.state + 1);
        if (body.state == 6) {
            play(Sound::rocket);
        }
        if (body.state > 6) {
            body.velocity.y = s16(body.velocity.y - 0x400);
            clamp_velocity(body);
        }
        show(body);
        if (body.state > 6) {
            burn(body, -4, 18, 48, 81);
        }
        break;
    case scissors: // 272C:38FC
        if (body.activity != 0 && body.state == 0) {
            cut_ropes(body);
            body.state = 1;
            shape(body);
            show(body);
            play(Sound::scissors);
        }
        break;
    case solar_panel: // 272C:3E08: it looks for light every eight steps.
        body.flags2 |= updated_flag;
        if ((steps_ & 7) == 4) {
            body.activity = 0;
            for (const auto& neighbor : around(body, among_all, -26, 26, -26, 26)) {
                const auto& other = bodies_[neighbor.body];
                if (other.activity != 0 &&
                    (other.type == lamp || other.type == candle || other.type == explosion ||
                     (other.type == flashlight && is_flipped(other) == (neighbor.distance >= 0)))) {
                    body.activity = 1;
                }
            }
        }
        feed(body);
        break;
    case trampoline: // 272C:3FAE
        if (body.activity != 0) {
            body.state = s16(body.state + 1);
            if (body.state == 3) {
                play(Sound::spring);
            }
            if (body.state == 5) {
                body.state = 0;
                body.activity = 0;
            }
            show(body);
        }
        break;
    case windmill: { // 272C:49A1
        if (body.heat != 0) {
            body.heat = s16(body.heat - 1);
        }
        body.activity = body.heat != 0 ? 1 : 0;
        if (auto* other = driven_by(body)) {
            other->activity = s16(is_flipped(body) ? -body.activity : body.activity);
        }
        if (body.activity != 0) {
            body.state = s16(body.state == 3 ? 0 : body.state + 1);
            show(body);
        }
        break;
    }
    case explosion: // 272C:1649
        if (body.state == 5) {
            body.flags2 |= removed_flag;
        } else {
            body.state = s16(body.state + 1);
            show(body);
        }
        if (body.state == 2) {
            blast(body);
        }
        break;
    case mouse:
        update_mouse(body);
        break;
    case candle: // 272C:098A
        light_when_hot(body);
        if (body.activity != 0) {
            body.state = s16(body.state == 5 ? 1 : body.state + 1);
            show(body);
            burn(body, 9, 18, -10, 5);
        }
        break;
    case electric_motor: // 272C:13C9
        if (auto* other = driven_by(body)) {
            other->activity = s16(body.activity == 0 ? 0 : is_flipped(body) ? 1 : -1);
        }
        if (body.activity != 0) {
            keep_playing(Sound::motor, body.state == body.previous_state);
            body.state = s16(body.state == 0 ? 2 : body.state - 1);
        }
        break;
    case part_57: // 272C:11A6
        if (body.state == 1 && body.velocity.x != 0) {
            body.state = 3;
            show(body);
            play(Sound::spring);
        }
        break;
    default:
        break;
    }
}

// 272C:0CA3. States: 0 watching, 1 startled or falling, 2 to 9 jumping forward.
void Simulation::update_cat(Body& body) {
    constexpr std::int16_t jump = 32;
    const auto forward = [&body] { return s16(is_flipped(body) ? jump : -jump); };
    const auto shift = [&body](int distance) {
        body.position.x = s16(body.position.x + distance);
        show(body);
    };
    // Looks for something to eat, then jumps to it.
    const auto hunt = [&](bool already_running) {
        const bool flipped = is_flipped(body);
        for (const auto& neighbor :
             around(body, among_all, flipped ? 0 : -240, flipped ? 240 : 0, 0, 0)) {
            auto& other = bodies_[neighbor.body];
            int reach = -1;
            if (other.type == fish_bowl) {
                reach = other.state < 11 ? 0x60 : 0x124;
            } else if (other.type == mouse) {
                const int x = other.position.x - body.position.x + 16;
                const int y = other.position.y - body.position.y;
                if (x < 1 || x > 55 || y < 1 || y > 39) {
                    reach = already_running ? 0xc0 : 0x80;
                } else {
                    other.flags2 |= removed_flag;
                    play(Sound::mouse);
                }
            }
            if (magnitude(neighbor.distance) >= reach) {
                continue;
            }
            const auto step = forward();
            body.counter = 0;
            shift(step);
            if (blocked(body)) {
                shift(-step);
                body.state = 0;
            } else {
                body.state = 2;
            }
            body.fine_x = fine(body.position.x);
            break;
        }
    };
    if ((body.flags2 & flip_y_flag) != 0) {
        if ((body.flags1 & on_fixed_flag) != 0) { // Back on its feet.
            body.flags2 &= static_cast<std::uint16_t>(~flip_y_flag);
            body.state = 0;
        }
    } else if (magnitude(s16(body.position.y - body.older.y)) > 1 && body.state < 2) {
        if (body.counter < 5) {
            body.counter = s16(body.counter + 1);
        } else {
            body.flags2 |= flip_y_flag;
            body.state = 1;
            body.counter = 0;
        }
    } else if (body.state == 1) {
        body.counter = s16(body.counter + 1);
        if (body.counter > 12) {
            const auto step = forward();
            body.counter = 0;
            shift(step);
            if (!blocked(body)) {
                body.state = 2;
            } else {
                shift(-2 * step);
                if (!blocked(body)) {
                    body.state = 2;
                    body.flags2 ^= flip_x_flag;
                } else {
                    shift(step);
                    body.state = 0;
                }
            }
            body.fine_x = fine(body.position.x);
        }
    } else {
        const bool running = body.state != 0;
        if (running) {
            body.state = s16(body.state == 9 ? 0 : body.state + 1);
        }
        if (body.state == 0) {
            hunt(running);
        }
    }
    if (body.state != body.previous_state) {
        show(body);
    }
}

// 272C:34D0: runs away from the nearest cat, when it stands on something.
void Simulation::update_mouse(Body& body) {
    if (body.counter != 0) {
        body.counter = s16(body.counter - 1);
        body.state ^= 1;
        const int step = body.state == 0 ? 3 : 4;
        body.position.x = s16(body.position.x + (is_flipped(body) ? step : -step));
    } else if ((body.flags1 & sliding_flag) != 0) {
        constexpr std::int16_t nobody = 400;
        auto nearest = nobody;
        for (const auto& neighbor : around(body, among_moving, -128, 128, -8, 8)) {
            if (bodies_[neighbor.body].type == cat &&
                magnitude(neighbor.distance) < magnitude(nearest)) {
                nearest = neighbor.distance;
            }
        }
        if (nearest != nobody) {
            const bool to_right = nearest < 1;
            body.state = 1;
            body.counter = 5;
            body.flags2 = static_cast<std::uint16_t>(
                to_right ? body.flags2 | flip_x_flag : body.flags2 & ~flip_x_flag);
            body.position.x = s16(body.position.x + (to_right ? 3 : -3));
        }
    }
    if (body.state != body.previous_state) {
        body.fine_x = fine(body.position.x);
        show(body);
    }
}

// 272C:27E2. The belt winds it six times, then it opens.
void Simulation::update_jack(Body& body) {
    constexpr std::int16_t open = 8;
    constexpr std::int16_t last_state = 18;
    if (body.state < open) {
        if (body.activity != 0) {
            body.state = s16(body.state + (is_flipped(body) ? -body.activity : body.activity));
            if (body.state == open || body.state == -1) {
                body.state = s16(body.state == open ? 0 : open - 1);
                body.counter = s16(body.counter + 1);
            }
            if (body.counter == 6) {
                play(Sound::spring);
                body.state = open;
            }
        }
    } else if (body.state != last_state) {
        body.state = s16(body.state + 1);
    }
    if (body.state >= open && body.state < 11) {
        spring_out(body);
    }
    if (body.state != body.previous_state) {
        show(body);
    }
}

void Simulation::spring_out(const Body& box) {
    constexpr std::array<std::int16_t, 3> tops{-21, -34, -59};
    const auto top = tops[static_cast<std::size_t>(box.state - 8)];
    const auto middle = center_x(box);
    for (const auto index : inside(box, among_all, 0, 31, top, 0)) {
        auto& other = bodies_[index];
        const auto distance = s16(middle - other.position.x);
        const bool flipped = is_flipped(other);
        if ((other.flags1 & placed_moving) != 0) {
            const auto speed = thrown_speed(other);
            other.velocity = {s16(is_flipped(box) ? speed : -speed), s16(-speed)};
            continue;
        }
        switch (other.type) {
        case seesaw: // 272C:2A3A
            if ((other.state == 0 && distance < 36) || (other.state == 1 && distance < 40)) {
                other.activity = 1;
            } else if (other.state == 1 || (other.state == 2 && distance > 44)) {
                other.activity = -1;
            }
            break;
        case mouse_cage:
            shake_cage(other);
            break;
        case fish_bowl:
            break_bowl(other);
            break;
        case bellows: // 272C:2A91
            if (other.state == 0 && (flipped ? distance > 12 : distance < 44)) {
                other.activity = 1;
            }
            break;
        case power_switch:
            if (other.state > 3 && distance > -2 && distance < 20) {
                toggle_switch(other);
            }
            break;
        case scissors: // 272C:2B1E
            if (other.state == 0 && (flipped ? distance > 18 : distance < 24)) {
                other.activity = 1;
            }
            break;
        default:
            break;
        }
    }
}

// 272C:3035: heats the nearest fuse on its other side, when there is light.
void Simulation::update_magnifier(Body& body) {
    const bool flipped = is_flipped(body);
    bool lit = false;
    bool same = false;
    std::int16_t nearest = 400;
    auto target = no_body;
    for (const auto& neighbor : around(body, among_all, -32, 32, 0, 0)) {
        const auto& other = bodies_[neighbor.body];
        const bool behind = flipped ? neighbor.distance > 0 : neighbor.distance < 0;
        if ((other.type == lamp || other.type == flashlight || other.type == candle) &&
            other.state != 0) {
            lit = lit || behind;
            if ((other.type == flashlight && is_flipped(other) != flipped) ||
                (other.type == lamp && other.state == 2)) {
                lit = false;
            }
        } else if ((other.flags3 & fuse_flag) != 0 && other.state == 0 && !same) {
            const auto fuse = fuse_of(other); // 272C:31DC
            const auto edge = body.position.x + (flipped ? 0 : body.size.width);
            const auto x = magnitude(s16(edge - (other.position.x + fuse.x)));
            const auto y = magnitude(s16(body.position.y + 8 - (other.position.y + fuse.y)));
            if (behind || x > 47 || x < y) {
                continue;
            }
            if (body.focus == neighbor.body) {
                same = true;
                target = neighbor.body;
            } else if (magnitude(neighbor.distance) < magnitude(nearest)) {
                nearest = neighbor.distance;
                target = neighbor.body;
            }
        }
        if (lit && same) {
            break;
        }
    }
    body.focus = lit ? target : no_body;
    if (body.focus != no_body) {
        auto& other = bodies_[body.focus];
        other.heat = s16(other.heat + 1);
    }
}

// 272C:2D40. States: 1 to 4 pedalling, 5 to 8 hit, 9 to 12 hit while pedalling.
void Simulation::update_monkey(Body& body) {
    constexpr std::int16_t rope_pulled = 0x35;
    if (auto* other = driven_by(body)) {
        other->activity = body.activity;
    }
    if (body.counter == 0) {
        if (body.activity != 0) {
            body.rope_points[0].y = rope_pulled;
            body.state = s16(body.state == 4 ? 1 : body.state + 1);
        }
        if (body.state != body.previous_state) {
            show(body);
            keep_playing(Sound::monkey);
        }
        return;
    }
    body.counter = s16(body.counter - 1);
    if (body.counter == 0) {
        if (body.state < 9) {
            body.state = 0;
        } else {
            keep_playing(Sound::monkey, true);
            body.activity = is_flipped(body) ? -1 : 1;
            body.state = 1;
        }
    } else {
        if (body.state > 8) {
            body.rope_points[0].y = rope_pulled;
        }
        body.state = s16(body.state + 1);
        if (body.state == 9 || body.state == 13) {
            body.state = s16(body.state - 4);
        }
    }
    show(body);
}

// 272C:20FC: the first gear that turns drives all those it touches; they stay still
// when two of them would turn against each other.
void Simulation::turn_gear(std::size_t index) {
    auto& body = bodies_[index];
    if (body.activity == 0) {
        return;
    }
    body.flags2 |= updated_flag;
    bool jammed = false;
    for (const auto other : body.gears) {
        if (other != no_body) {
            jammed = drive(body, other, false, jammed);
        }
    }
    if (jammed) {
        body.activity = 0;
    }
    advance_gear(index, jammed);
}

// 272C:215D
bool Simulation::drive(const Body& source, std::size_t index, bool same_way, bool jammed) {
    auto& body = bodies_[index];
    if (body.activity == 0) {
        body.activity = s16(same_way ? source.activity : -source.activity);
    } else if ((body.activity == source.activity) != same_way) {
        jammed = true;
    }
    if (body.type == gear && (body.flags2 & updated_flag) == 0) {
        body.flags2 |= updated_flag;
        for (const auto other : body.gears) {
            if (other != no_body) {
                jammed = drive(body, other, false, jammed);
            }
        }
        if (driven_by(body) != nullptr) {
            jammed = drive(body, body.belt, true, jammed);
        }
    }
    return jammed;
}

// 272C:2225
void Simulation::advance_gear(std::size_t index, bool jammed) {
    auto& body = bodies_[index];
    body.state = s16((body.state + body.activity) & 3);
    body.activity = 0;
    const auto follow = [&](std::size_t other_index) {
        auto& other = bodies_[other_index];
        if (other.activity == 0 || (other.flags2 & first_flag) != 0) {
            return;
        }
        if (jammed) {
            other.activity = 0;
        }
        if (other.type == gear) {
            advance_gear(other_index, jammed);
        }
    };
    for (const auto other : body.gears) {
        if (other != no_body) {
            follow(other);
        }
    }
    if (body.belt != no_body) {
        follow(body.belt);
    }
}

// 272C:1F78
void Simulation::push_from_gear(Body& body, const Body& wheel) const {
    int turn = wheel.state - wheel.previous_state;
    turn = turn >= 2 ? -1 : turn < -1 ? 1 : turn;
    if (turn == 0) {
        return;
    }
    if (body.type == balloon) {
        body.activity = 1;
        return;
    }
    const auto towards = [](std::int16_t& speed, int force) {
        if (force > 0) {
            speed = s16(std::min(s16(speed + force), s16(force)));
        } else if (force < 0) {
            speed = s16(speed + force);
            if (speed < -force) { // The sign is wrong in the original too.
                speed = s16(force);
            }
        }
    };
    constexpr std::array<std::array<std::int16_t, 2>, 8> forces{{{0x1000, 0},
                                                                 {0x800, 0x800},
                                                                 {0, 0x1000},
                                                                 {-0x800, 0x800},
                                                                 {-0x1000, 0},
                                                                 {-0x800, -0x800},
                                                                 {0, -0x1000},
                                                                 {0x800, -0x800}}};
    const auto& force = forces[static_cast<std::size_t>(body.contact.edge + (turn > 0 ? 0 : 4)) & 7];
    towards(body.velocity.x, force[0]);
    towards(body.velocity.y, force[1]);
}

// 1000:7B6F. False when a part at least as fast already pushes the same one.
bool Simulation::add_impulse(const Body& source, std::size_t target) {
    for (const auto& impulse : impulses_) {
        if (impulse.target == target && impulse.energy >= source.energy) {
            return false;
        }
    }
    // The original compares the first entry, then the others, not quite alike.
    auto place = impulses_.begin();
    if (place != impulses_.end() && place->energy >= source.energy) {
        place = std::find_if(place + 1, impulses_.end(), [&](const Impulse& impulse) {
            return impulse.energy <= source.energy;
        });
    }
    impulses_.insert(place, {target, source.energy});
    return true;
}

// 272C:057E
void Simulation::update_glove(Body& body) {
    constexpr std::int16_t last_state = 9;
    if (body.activity != 0 && body.state != last_state) {
        if (body.state == 0) {
            play(Sound::spring);
        }
        body.state = s16(body.state + 1);
        shape(body);
        show(body);
    }
    if (body.state != 2 && body.state != 3) {
        return;
    }
    const bool flipped = (body.flags2 & flip_x_flag) != 0;
    const int reach = body.state == 2 ? 32 : 82;
    const int left = body.position.x + (flipped ? 48 : -reach);
    const int right = left + reach;
    // 272C:06F9
    constexpr std::array<std::array<std::int16_t, 2>, 7> speeds{{{6, 0x1a00},
                                                                 {10, 0x1800},
                                                                 {0x15, 0x1600},
                                                                 {0x79, 0x1400},
                                                                 {0x97, 0x1200},
                                                                 {0xc9, 0x1000},
                                                                 {0x709, 0xe00}}};
    const auto hit = [&](Body& other) {
        if (&other == &body || (other.flags2 & removed_flag) != 0 || other.position.x >= right ||
            left >= s16(other.position.x + other.size.width) ||
            other.position.y >= body.position.y + 0x1f ||
            body.position.y >= s16(other.position.y + other.size.height)) {
            return;
        }
        if ((other.flags1 & placed_moving) != 0) {
            const auto speed = speed_for(speeds, find_part_type(other.type)->mass, 0xc00);
            other.velocity.x = s16(flipped ? speed : -speed);
        } else if (other.type == mouse_cage) {
            shake_cage(other);
        } else if (other.type == fish_bowl) {
            break_bowl(other);
        }
    };
    for (const auto* list : {&fixed_, &moving_}) {
        for (const auto index : *list) {
            hit(bodies_[index]);
        }
    }
}

// 272C:3FE8. False when the part makes the seesaw turn instead of bouncing.
bool Simulation::push_seesaw(Body& body, std::size_t index) {
    auto& board = bodies_[index];
    if ((board.flags2 & blocked_flag) != 0) {
        return true;
    }
    int side = 0; // -1: the left end goes down.
    if (body.contact.edge == 0) {
        const auto distance =
            s16(s16(body.position.x + (s16(body.size.width) >> 1)) - board.position.x);
        side = distance < 0x25 ? -1 : distance < 0x2c ? 0 : 1;
    } else if (body.contact.edge == 2) {
        side = -1;
    } else if (body.contact.edge == 6) {
        side = 1;
    }
    if (side == 0 || board.state == (side < 0 ? 0 : 2) || !add_impulse(body, index)) {
        return true;
    }
    board.activity = s16(side);
    board.energy = body.energy;
    body.contact.body = no_body;
    return false;
}

// 272C:420F
void Simulation::update_seesaw(std::size_t index) {
    auto& board = bodies_[index];
    if (board.activity != 0) {
        board.flags2 |= updated_flag;
        if ((board.flags2 & pulled_flag) != 0) {
            board.state = s16(board.state + board.activity);
        } else if (pull_ropes(no_body, index, pull_test, board.energy, 0)) {
            board.flags2 |= blocked_flag;
        } else {
            pull_ropes(no_body, index, 0, board.energy, 0);
            board.state = s16(board.state + board.activity);
        }
        board.state = std::clamp<std::int16_t>(board.state, 0, 2);
        if (board.state != board.previous_state) {
            shape(board);
            show(board);
            if (board.previous_state == 0 || board.previous_state == 2) {
                play(Sound::creak);
            }
            // 1000:3782: the parts crossed by the board, the last one first.
            const auto& points = board.outline;
            const Segment line{points[0].x, points[0].y, points[1].x, points[1].y};
            std::vector<std::size_t> crossed;
            for (const auto other_index : moving_) {
                const auto& other = bodies_[other_index];
                const auto at = [&](std::size_t i) {
                    const auto& point = other.outline[i % other.outline.size()];
                    return Point{s16(other.position.x + point.x - board.position.x),
                                 s16(other.position.y + point.y - board.position.y)};
                };
                for (std::size_t i = 0; i < other.outline.size(); ++i) {
                    const auto from = at(i);
                    const auto to = at(i + 1);
                    Point hit;
                    if (intersect(line, {from.x, from.y, to.x, to.y}, hit)) {
                        crossed.insert(crossed.begin(), other_index);
                        break;
                    }
                }
            }
            for (const auto other : crossed) {
                throw_from_seesaw(index, other);
            }
        }
        board.activity = 0;
        board.energy = 0;
    }
    // Once down, each end hits what is under it, and the other what is above.
    if (board.previous_state == 0 && board.older_state != 0) {
        nudge(board, true, false);
        nudge(board, false, true);
    } else if (board.previous_state == 2 && board.older_state != 2) {
        nudge(board, true, true);
        nudge(board, false, false);
    }
}

void Simulation::throw_from_seesaw(std::size_t index, std::size_t other_index) {
    auto& board = bodies_[index];
    auto& body = bodies_[other_index];
    // 272C:471F
    constexpr std::array<std::array<std::int16_t, 2>, 6> speeds{{
        {2, 0x1c00}, {6, 0x1a00}, {10, 0x1800}, {0x15, 0x1600}, {0x79, 0x1400}, {0x97, 0x1200}}};
    const auto mass = find_part_type(body.type)->mass;
    const auto speed = speed_for(speeds, mass, 0x1000);

    const auto center = [](const Body& value) {
        return s16(value.position.x + (s16(value.size.width) >> 1));
    };
    const bool left = center(body) < center(board);
    const bool down = left == (board.activity < 0);
    body.velocity = {s16(left ? -(speed >> 2) : speed >> 2), s16(down ? speed : -speed)};

    // Pushed out of the board, then moved back against the other parts.
    const std::int16_t step = down ? 16 : -16;
    body.previous.y = s16(body.position.y + step);
    collide(other_index);
    body.previous.y = s16(body.position.y - step);
    board.flags2 |= removed_flag;
    collide(other_index);
    board.flags2 &= static_cast<std::uint16_t>(~removed_flag);
    body.previous.y = body.position.y;
    body.fine_y = s32(std::int64_t{fine(body.position.y)} + (down ? 511 : 0));
}

// 272C:477D: fixed parts touched by one end of the seesaw.
void Simulation::nudge(const Body& board, bool right, bool below) {
    const int left = right ? 0x4a : 0;
    for (const auto index : inside(board, among_fixed, left, right ? 0x4f : 6, below ? 0x20 : -2,
                                   below ? 0x24 : 2)) {
        auto& other = bodies_[index];
        const auto distance = s16(board.position.x + left - other.position.x);
        const auto press = [&](int first, int last, int flipped_first, int flipped_last) {
            const bool flipped = is_flipped(other);
            if (distance >= (flipped ? flipped_first : first) &&
                distance <= (flipped ? flipped_last : last)) {
                other.activity = 1;
            }
        };
        switch (other.type) {
        case mouse_cage:
            shake_cage(other);
            break;
        case fish_bowl:
            break_bowl(other);
            break;
        case bellows:
            press(0, 8, 0x36, 0x3c);
            break;
        case detonator:
            if (below) {
                press(0x67, 0x87, 0, 0x1f);
            }
            break;
        case flashlight:
            if (below) {
                press(5, 0x10, 0x0d, 0x18);
            }
            break;
        case scissors:
            press(0, 0x0c, 0x19, 0x25);
            break;
        default:
            break;
        }
    }
}

// Function at +22 of the part touched. False cancels the usual response.
bool Simulation::react(std::size_t index) {
    auto& body = bodies_[index];
    auto& other = bodies_[body.contact.body];
    switch (other.type) {
    case conveyor: { // 272C:2514
        if ((body.contact.edge != 0 && body.contact.edge != 2) || other.activity == 0) {
            break;
        }
        const bool forward = (other.activity > 0) == (body.contact.edge == 0);
        if (forward) {
            body.velocity.x = std::min<std::int16_t>(s16(body.velocity.x + 0x1000), 0x1000);
        } else {
            // The comparison with +0x1000 instead of -0x1000 is in the original.
            body.velocity.x = s16(body.velocity.x - 0x1000);
            if (body.velocity.x < 0x1000) {
                body.velocity.x = -0x1000;
            }
        }
        break;
    }
    case balloon: // 272C:016E
        if (body.type == bullet) {
            other.activity = 1;
        }
        break;
    case cat: // 272C:0C6C
        startle(other);
        break;
    case gear:
        push_from_gear(body, other);
        break;
    case fish_bowl: { // 272C:1C39
        const bool breaks = other.state < 11;
        break_bowl(other);
        return !breaks;
    }
    case bellows: { // 272C:0332
        const auto edge = body.contact.edge;
        if (is_flipped(other) ? edge == 1 || edge == 3 : edge == 0 || edge == 4) {
            other.activity = 1;
        }
        break;
    }
    case dynamite: // 272C:1237
        if (body.type == bullet) {
            explode(other);
        }
        break;
    case bullet: // 272C:0867
        if (body.type == balloon) {
            body.activity = 1;
        } else if (body.type == dynamite) {
            explode(body);
        }
        break;
    case power_switch: { // 272C:14D3: pushed up or down, never stops anything.
        const bool from_above = s16(body.contact.normal + 0x4000) >= 0;
        if ((other.state < 4) == from_above) {
            toggle_switch(other);
        }
        if (body.type == bullet) {
            body.velocity.x = s16(body.velocity.x - 1);
        }
        return false;
    }
    case detonator: // 272C:323F
        if (body.contact.edge == 0 ||
            (body.velocity.y > 0 && s16(body.contact.normal + 0x800) < 0x1000 &&
             s16(body.position.y + body.first_size.height) < other.position.y + 12)) {
            other.activity = 1;
        }
        break;
    case flashlight: // 272C:1D07
        if (body.contact.normal == 0) {
            other.activity = 1;
        }
        break;
    case monkey: // 272C:2C83
        if (other.counter == 0 && body.contact.edge < 3) {
            other.counter = 28;
            other.activity = 0;
            other.state = other.state == 0 ? 5 : 9;
        }
        break;
    case scissors: { // 272C:3824
        const auto edge = body.contact.edge;
        if (is_flipped(other) ? edge == 1 || edge == 2 || edge == 4 || edge == 5
                              : edge == 0 || edge == 1 || edge == 5 || edge == 6) {
            other.activity = 1;
        } else if (edge == (is_flipped(other) ? 7 : 3) && body.type == balloon) {
            body.activity = 1;
        }
        break;
    }
    case mouse_cage:
        shake_cage(other);
        break;
    case seesaw:
        return push_seesaw(body, body.contact.body);
    case glove: // 272C:0552: the button.
        if (body.contact.edge == 2) {
            other.activity = 1;
        }
        break;
    case bucket: { // 272C:0763: falls inside.
        const auto center = s16(body.previous.x + (s16(body.size.width) >> 1));
        return body.velocity.y < 1 || center <= other.previous.x + 4 ||
               center >= other.previous.x + 0x20;
    }
    case trampoline: { // 272C:3EBF
        const auto distance = s16(s16(body.position.x + (s16(body.size.width) >> 1)) -
                                  s16(other.position.x + (s16(other.size.width) >> 1)));
        if (body.contact.edge != 0 || distance < -14 || distance > 14) {
            break;
        }
        other.activity = 1;
        if (magnitude(body.velocity.x) >= 0x400) {
            body.velocity.x = s16(body.velocity.x >> 1);
        }
        body.contact.body = no_body;
        body.flags1 &= static_cast<std::uint16_t>(~sliding_flag);
        body.fine_y = fine(body.position.y);
        if (other.state == 3) {
            body.velocity.y = s16(-magnitude(body.velocity.y) - 0x400);
            clamp_velocity(body);
        }
        return false;
    }
    default:
        break;
    }
    return true;
}

} // namespace tim
