#include "simulation_detail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace tim {

using namespace detail;

namespace {

constexpr std::array<std::int16_t, 4> side_x{0, -1, 0, 1};
constexpr std::array<std::int16_t, 4> side_y{-1, 0, 1, 0};

// The point after this one. The end of the first edge is always read, even when it
// is the only one.
std::size_t after(std::size_t point, std::size_t count) {
    return point == 0 ? 1 : (point + 1) % count;
}

// Corners matter only between two edges that turn around the tested normal.
bool corner_faces(Angle before, Angle after, Angle normal) {
    const auto first = s16(before - normal - 0x8000);
    return (first >= 0 || first == -0x8000) && s16(after - normal - 0x8000) <= 0;
}

} // namespace

std::int16_t cosine(Angle angle) noexcept {
    static const auto table = [] {
        std::array<std::int16_t, 0x801> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double turn = static_cast<double>(i) * std::numbers::pi / 0x800;
            values[i] = static_cast<std::int16_t>(std::floor(0x4000 * std::cos(turn)));
        }
        values[0x400] = 0; // Not left to the rounding of the C library.
        return values;
    }();
    auto index = static_cast<unsigned>(static_cast<std::uint16_t>(angle) >> 4);
    if ((index & 0x800) != 0) {
        index = 0x1000 - index;
    }
    return table[index];
}

std::int16_t sine(Angle angle) noexcept {
    return cosine(s16(angle - 0x4000));
}

Angle direction(std::int16_t x, std::int16_t y) noexcept {
    const std::int32_t width = std::abs(std::int32_t{x});
    const std::int32_t height = std::abs(std::int32_t{y});
    // 3A04:0901, a table of the arc tangent of n/512.
    const auto arc_tangent = [](std::int32_t numerator, std::int32_t denominator) {
        const double ratio = static_cast<double>((numerator << 9) / denominator) / 512;
        return static_cast<int>(std::floor(std::atan(ratio) * 0x800 / std::numbers::pi));
    };
    int angle = 0;
    if (width < height) {
        angle = 0x400 - arc_tangent(width, height);
    } else if (width > height) {
        angle = arc_tangent(height, width);
    } else {
        angle = width == 0 ? 0x400 : 0x200;
    }
    if (x < 0) {
        angle = 0x800 - angle;
    }
    if (y < 0) {
        angle = 0x1000 - angle;
    }
    return s16((angle - 0x400) * 16);
}

bool is_simulated(std::uint16_t type) noexcept {
    return type <= electric_motor || (type >= part_55 && type <= part_57);
}

Part Body::drawn() const {
    auto result = initial;
    result.original_pos = {position.x, position.y};
    result.state1 = state;
    result.state2 = activity;
    result.flags1 = flags1;
    result.flags2 = flags2;
    // Mirrors turn around the first size; bars are drawn as they are now.
    const auto& shown = (flags1 & tiled_flag) != 0 ? size : first_size;
    result.size = {shown.width, shown.height};
    return result;
}

Simulation::Simulation(std::int16_t gravity, std::int16_t air_pressure)
    : gravity_(gravity), air_pressure_(air_pressure) {}

Simulation::Simulation(const Level& level)
    : Simulation(s16(level.gravity), s16(level.air_pressure)) {
    for (const auto* parts : {&level.static_parts, &level.moving_parts}) {
        for (const auto& part : *parts) {
            add(part);
        }
    }
    // Links count the parts in file order: fixed ones, moving ones, then the bin.
    for (std::size_t i = 0; i < level.static_parts.size(); ++i) {
        const auto& links = level.static_parts[i].belt_part_indexes;
        if (bodies_[i].type == belt && links && links->first < bodies_.size() &&
            links->second < bodies_.size()) {
            join(i, links->first, links->second);
        }
    }
    read_ropes(level);
    read_plugs(level);
    link_gears();
}

void Simulation::read_plugs(const Level& level) {
    for (std::size_t i = 0; i < level.static_parts.size(); ++i) {
        const auto& links = level.static_parts[i].plug_part_indexes;
        if (!links || !has_sockets(bodies_[i].type)) {
            continue;
        }
        plug(links->first, i, 0);
        plug(links->second, i, 1);
    }
}

std::size_t Simulation::add(const Part& part) {
    const auto* type = find_part_type(part.part_type);
    if (type == nullptr) {
        throw FormatError("type de pièce inconnu: " + std::to_string(part.part_type));
    }
    const auto index = bodies_.size();
    Body body;
    body.initial = part;
    body.type = part.part_type;
    body.moving = (part.flags1 & fixed_flag) == 0;
    bodies_.push_back(std::move(body));
    insert(index);
    update_sockets(bodies_.back());
    reset_body(bodies_.back());
    return index;
}

// 1000:5646
void Simulation::insert(std::size_t index) {
    if (!bodies_[index].moving) {
        fixed_.insert(fixed_.begin(), index);
        return;
    }
    // Lightest first, then oldest first.
    const auto mass = find_part_type(bodies_[index].type)->mass;
    const auto place = std::find_if(moving_.begin(), moving_.end(), [&](std::size_t other) {
        return mass < find_part_type(bodies_[other].type)->mass;
    });
    moving_.insert(place, index);
}

// 1DFF:6143
Body& Simulation::spawn(std::uint16_t type, Point position) {
    Part part;
    part.part_type = type;
    part.flags1 = in_play_flag;
    part.original_pos = {position.x, position.y};
    const auto index = bodies_.size();
    Body body;
    body.type = type;
    body.initial = part;
    body.temporary = true;
    body.moving = type != explosion && type != rope_type;
    bodies_.push_back(std::move(body));
    insert(index);
    reset_body(bodies_.back());
    return bodies_.back();
}

std::size_t Simulation::add_belt(const Part& part, std::size_t first, std::size_t second) {
    const auto index = add(part);
    join(index, first, second);
    return index;
}

void Simulation::join(std::size_t belt_index, std::size_t first, std::size_t second) {
    for (const auto index : {first, second}) {
        const auto& body = bodies_.at(index);
        if (first == second || body.belt != no_body || body.type == belt) {
            return;
        }
    }
    bodies_[belt_index].ends = {first, second};
    bodies_[first].belt = second;
    bodies_[second].belt = first;
}

std::size_t Simulation::belt_of(std::size_t index) const {
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        if (bodies_[i].ends[0] == index || bodies_[i].ends[1] == index) {
            return i;
        }
    }
    return no_body;
}

void Simulation::remove(std::size_t index) {
    if (bodies_.at(index).belt != no_body) {
        remove(belt_of(index));
    }
    unplug(index);
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        const auto& rope = bodies_[i].tied;
        if (i != index && (std::ranges::find(rope.ends, index) != rope.ends.end() ||
                           std::ranges::find(rope.pulleys, index) != rope.pulleys.end())) {
            remove(i);
        }
    }
    if (bodies_[index].type == rope_type) {
        for (auto& body : bodies_) {
            std::ranges::replace(body.ropes, index, no_body);
        }
        bodies_[index].rope = bodies_[index].tied = {};
    }
    for (auto& end : bodies_[index].ends) {
        if (end != no_body) {
            bodies_[end].belt = no_body;
            end = no_body;
        }
    }
    std::erase(fixed_, index);
    std::erase(moving_, index);
}

void Simulation::plug(std::size_t index, std::size_t source, std::size_t socket) {
    if (index >= bodies_.size() || !has_plug(bodies_[index].type) ||
        bodies_[index].plugs[0] != no_body || bodies_[source].plugs[socket] != no_body) {
        return;
    }
    bodies_[index].plugs[0] = source;
    bodies_[source].plugs[socket] = index;
    update_sockets(bodies_[source]);
}

bool Simulation::plug_in(std::size_t index) {
    const auto& body = bodies_.at(index);
    if (!has_plug(body.type)) {
        return false;
    }
    unplug(index);
    for (const auto& neighbor : around(body, among_fixed, -8, 8, -8, 8)) {
        const auto& source = bodies_[neighbor.body];
        if (!has_sockets(source.type)) {
            continue;
        }
        for (const std::size_t socket : {0, 1}) {
            if (source.plugs[socket] == no_body) {
                plug(index, neighbor.body, socket);
                return true;
            }
        }
    }
    return false;
}

// 1000:51CB
void Simulation::unplug(std::size_t index) {
    auto& body = bodies_[index];
    for (auto& other : body.plugs) {
        if (other != no_body) {
            std::ranges::replace(bodies_[other].plugs, index, no_body);
            update_sockets(bodies_[other]);
            other = no_body;
        }
    }
    update_sockets(body);
}

void Simulation::update_sockets(Body& body) {
    if (has_sockets(body.type)) {
        body.state = body.initial.state1 =
            socket_state(body.type, body.initial.state1, body.plugs[0] != no_body,
                         body.plugs[1] != no_body);
        shape(body);
    }
}

void Simulation::reset() {
    steps_ = 0;
    impulses_.clear();
    sounds_.clear();
    lasting_.clear();
    const auto temporary = [this](std::size_t index) { return bodies_[index].temporary; };
    std::erase_if(fixed_, temporary);
    std::erase_if(moving_, temporary);
    while (!bodies_.empty() && bodies_.back().temporary) {
        bodies_.pop_back();
    }
    for (auto& body : bodies_) {
        reset_body(body);
    }
    restore_ropes();
    link_gears();
}

// 272C:2068: gears turn together when they are side by side.
void Simulation::link_gears() {
    for (const auto index : fixed_) {
        auto& body = bodies_[index];
        if (body.type != gear) {
            continue;
        }
        body.gears.fill(no_body);
        for (const auto other_index : fixed_) {
            const auto& other = bodies_[other_index];
            const auto x = s16(body.position.x - other.position.x);
            const auto y = s16(body.position.y - other.position.y);
            if (other_index == index || other.type != gear) {
                continue;
            }
            if (y == 0 && magnitude(x) == 32) {
                body.gears[x > 0 ? 0 : 1] = other_index;
            } else if (x == 0 && magnitude(y) == 32) {
                body.gears[y > 0 ? 2 : 3] = other_index;
            }
        }
    }
}

// 1000:7E45
void Simulation::reset_body(Body& body) const {
    const auto& part = body.initial;
    body.flags1 = static_cast<std::uint16_t>(part.flags1 & ~touching_flag);
    body.flags2 = part.flags2;
    body.flags3 = part.flags3.value_or(0);
    body.state = body.previous_state = body.older_state = part.state1;
    body.energy = 0;
    body.activity = part.state2;
    body.counter = 0;
    body.heat = 0;
    body.focus = no_body;
    body.position = body.previous = body.older = {part.original_pos.first, part.original_pos.second};
    body.velocity = {};
    body.fine_x = fine(body.position.x);
    body.fine_y = fine(body.position.y);
    body.contact = {};
    body.first_size = body.size = state_size(body);
    body.mass = find_part_type(body.type)->mass;
    body.load.clear();
    shape(body);
}

// 1000:0F86, then 1000:7CA2.
void Simulation::step() {
    sounds_.clear();
    lasting_.clear();
    // The lists may grow meanwhile: parts added after the current one are handled
    // too, those added before it are not.
    const auto each = [this](const std::vector<std::size_t>& list, const auto& action) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto index = list[i];
            action(index, bodies_[index]);
            while (list[i] != index) {
                ++i;
            }
        }
    };
    const auto update_fixed = [&](const auto& chosen) {
        each(fixed_, [&](std::size_t index, Body& body) {
            if ((body.flags2 & (removed_flag | updated_flag)) == 0 && chosen(body)) {
                update(index);
            }
        });
    };
    for (const auto index : fixed_) {
        bodies_[index].flags2 &= 0xf9bf;
    }
    for (std::size_t i = 0; i < impulses_.size(); ++i) {
        if ((bodies_[impulses_[i].target].flags2 & updated_flag) == 0) {
            update(impulses_[i].target);
        }
    }
    impulses_.clear();
    update_fixed([](const Body& body) { return (body.flags2 & first_flag) != 0; });
    update_fixed([](const Body& body) { return body.type == gear; });
    update_fixed([](const Body& body) { return (body.flags2 & first_flag) == 0; });
    each(moving_, [&](std::size_t, Body& body) {
        if ((body.flags2 & removed_flag) == 0) {
            accelerate(body);
        }
        body.mass = find_part_type(body.type)->mass;
        body.flags3 &= static_cast<std::uint16_t>(~pushing_flag);
    });
    each(moving_, [&](std::size_t index, Body& body) {
        if (body.type != bucket) {
            move_and_collide(index);
        }
    });
    // Buckets come last: they are as heavy as what fell into them.
    const auto each_bucket = [&](const auto& action) {
        each(moving_, [&](std::size_t index, Body& body) {
            if (body.type == bucket) {
                fill_bucket(index);
                action(index, body);
            }
        });
    };
    each_bucket([this](std::size_t, Body& body) {
        for (const auto other : body.load) {
            body.mass = s16(std::min(body.mass + bodies_[other].mass, 32000));
        }
    });
    each_bucket([this](std::size_t index, Body&) { move_and_collide(index); });
    each_bucket([this](std::size_t index, Body&) { carry_load(index); });
    each(moving_, [&](std::size_t index, Body& body) {
        if ((body.flags1 & handled_flag) != 0 || (body.flags2 & removed_flag) != 0 ||
            (body.flags1 & (on_fixed_flag | on_moving_flag)) == 0 || !react(index)) {
            return;
        }
        // 1000:3009
        if (body.type == bowling_ball &&
            magnitude(body.velocity.x) + magnitude(body.velocity.y) > 0x1000) {
            play(Sound::bounce);
        }
        if ((body.flags1 & on_fixed_flag) == 0) {
            exchange(body, bodies_[body.contact.body]);
        } else if ((body.flags1 & sliding_flag) != 0) {
            slide(body);
        } else {
            bounce(body);
        }
    });
    for (auto& body : bodies_) {
        if (body.rope.ends[0] != no_body) {
            refresh_rope(body.rope);
        }
        body.older = body.previous;
        body.previous = body.position;
        body.older_state = body.previous_state;
        body.previous_state = body.state;
    }
    ++steps_;
}

// 1000:1216
void Simulation::move_and_collide(std::size_t index) {
    auto& body = bodies_[index];
    if ((body.flags2 & removed_flag) != 0) {
        return;
    }
    update(index);
    move(body);
    body.flags1 &= static_cast<std::uint16_t>(~touching_flag);
    collide(index);
    if (body.ropes[0] == no_body) {
        return;
    }
    if (hold_by_rope(index)) {
        body.flags1 &= static_cast<std::uint16_t>(~touching_flag);
        collide(index);
    } else {
        const auto contact = body.contact;
        body.contact.body = no_body;
        collide(index);
        if (body.contact.body == no_body) {
            body.contact.body = contact.body;
            body.contact.left = contact.left;
            body.contact.right = contact.right;
        }
    }
}

// 1000:3972
bool Simulation::in_bucket(const Body& body, const Body& other) const {
    const int center = other.previous.x + (s16(other.size.width) >> 1);
    if (&other == &body || (other.flags2 & removed_flag) != 0 || other.type == bird_cage ||
        center <= body.previous.x + 4 || center >= body.previous.x + 0x20) {
        return false;
    }
    const int bottom = other.previous.y + s16(other.size.height);
    return (other.contact.body != no_body && &bodies_[other.contact.body] == &body &&
            other.velocity.y > 0) ||
           (bottom > body.previous.y + 0x14 && bottom < body.previous.y + s16(body.size.height));
}

void Simulation::fill_bucket(std::size_t index) {
    auto& body = bodies_[index];
    body.load.clear();
    for (const auto other_index : moving_) {
        auto& other = bodies_[other_index];
        if (in_bucket(body, other)) {
            body.load.insert(body.load.begin(), other_index);
            other.flags3 |= pushing_flag;
            other.velocity = body.velocity;
        }
    }
}

// 1000:3A8D
void Simulation::carry_load(std::size_t index) {
    const auto& body = bodies_[index];
    const Point shift{s16(body.position.x - body.previous.x), s16(body.position.y - body.previous.y)};
    if (shift == Point{}) {
        return;
    }
    for (const auto other_index : body.load) {
        auto& other = bodies_[other_index];
        other.position = {s16(other.position.x + shift.x), s16(other.position.y + shift.y)};
        other.fine_x = fine(other.position.x);
        other.fine_y = fine(other.position.y);
    }
}

std::int16_t Simulation::acceleration(const Body& body) const {
    return fall_parameters(body.type, gravity_, air_pressure_).acceleration;
}

// 1000:2BCC
void Simulation::clamp_velocity(Body& body) const {
    const auto limit = fall_parameters(body.type, gravity_, air_pressure_).terminal_velocity;
    for (auto* speed : {&body.velocity.x, &body.velocity.y}) {
        if (*speed > limit) {
            *speed = limit;
        } else if (*speed < -limit) {
            *speed = s16(-limit);
        }
    }
}

// 1000:2C39
void Simulation::accelerate(Body& body) const {
    body.velocity.y = s16(body.velocity.y + acceleration(body));
    clamp_velocity(body);
    body.energy = s32(std::int64_t{s16(magnitude(body.velocity.x) + magnitude(body.velocity.y))} *
                      body.mass);
}

// 1000:2C93
void Simulation::move(Body& body) const {
    constexpr std::int16_t minimum = -1000;
    constexpr std::int16_t maximum = 6000;
    body.fine_x = s32(std::int64_t{body.fine_x} + body.velocity.x);
    body.fine_y = s32(std::int64_t{body.fine_y} + body.velocity.y);
    if ((body.flags1 & sliding_flag) != 0) {
        // Keeps a sliding part against its support.
        body.fine_y = s32(std::int64_t{body.fine_y} + (acceleration(body) < 1 ? -0x400 : 0x400));
    }
    const auto place = [](std::int32_t& exact, std::int16_t& pixels) {
        pixels = s16(exact >> fine_bits);
        if (pixels < minimum || pixels > maximum) {
            pixels = pixels < minimum ? minimum : maximum;
            exact = fine(pixels);
        }
    };
    place(body.fine_x, body.position.x);
    place(body.fine_y, body.position.y);
}

// After a contact, the part lies at the far end of its pixel, seen from where it
// goes, so that the next move is immediately visible.
void Simulation::align(Body& body, bool horizontally) const {
    if (horizontally) {
        body.fine_x = body.velocity.x < 0 ? fine(body.position.x)
                                          : s32(std::int64_t{fine(body.position.x)} + 511);
    }
    body.fine_y = acceleration(body) < 0 ? fine(body.position.y)
                                         : s32(std::int64_t{fine(body.position.y)} + 511);
}

// Globals of the original collision code: the move of the current part.
struct Simulation::Sweep {
    Contact before;
    Point position; // DAT_5420, DAT_541C
    Point shift;    // DAT_5414, DAT_5402
    std::int16_t left = 0, top = 0, right = 0, bottom = 0;
    std::int16_t center = 0;
    Angle heading = 0; // DAT_5426, 0 is down.

    // 1000:02DD
    void update_area(const Body& body) {
        position = body.position;
        shift = {s16(position.x - body.previous.x), s16(position.y - body.previous.y)};
        left = std::min(position.x, body.previous.x);
        top = std::min(position.y, body.previous.y);
        right = s16(position.x + body.size.width + magnitude(shift.x));
        bottom = s16(position.y + body.size.height + magnitude(shift.y));
        center = s16(position.x + (s16(body.size.width) >> 1));
    }

    // 1000:04AB
    void update_heading(const Body& body) {
        heading = direction(s16(body.previous.x - body.position.x),
                            s16(body.position.y - body.previous.y));
    }

    bool meets(const Body& other, bool edges_included) const {
        const int margin = edges_included ? 1 : 0;
        return other.position.x < right + margin && other.position.y < bottom + margin &&
               left < s16(other.position.x + other.size.width) + margin &&
               top < s16(other.position.y + other.size.height) + margin;
    }
};

// 1000:0556 and 1000:0687
void Simulation::collide(std::size_t index) {
    auto& body = bodies_[index];
    if (body.edges == 0) {
        return;
    }
    Sweep sweep;
    sweep.before = body.contact;
    body.contact.left = body.contact.right = false;
    sweep.update_heading(body);
    sweep.update_area(body);

    bool touched = false;
    const auto test = [&](std::size_t other_index, bool edges_included) {
        const auto& other = bodies_[other_index];
        if (other.edges == 0 || (other.flags2 & removed_flag) != 0 ||
            std::ranges::find(body.load, other_index) != body.load.end()) {
            return;
        }
        if (sweep.meets(other, false) && collide_edges(index, other_index, sweep)) {
            touched = true;
            sweep.update_heading(body);
        }
        if (sweep.meets(other, edges_included) && collide_corners(index, other_index, sweep)) {
            touched = true;
            sweep.update_heading(body);
        }
    };
    // The part it already touched comes first.
    if (sweep.before.body != no_body) {
        test(sweep.before.body, false);
    }
    for (const auto* list : {&fixed_, &moving_}) {
        for (const auto other : *list) {
            if (other != index && other != sweep.before.body &&
                !(body.type == cat && bodies_[other].type == mouse)) {
                test(other, true);
            }
        }
    }
    if (!touched) {
        body.contact.body = no_body;
    } else if (keeps_sliding(body.contact.normal, sweep.before)) {
        body.flags1 |= sliding_flag;
    }
}

// 1000:03DF: same side as the previous contact, without passing a corner.
bool Simulation::keeps_sliding(Angle normal, const Contact& before) const {
    if (before.body == no_body || side(normal) != side(before.normal)) {
        return false;
    }
    const auto within = [](std::int16_t value) { return value >= 0 && value <= 0x4000; };
    auto now = s16(normal + 0x2000);
    auto then = s16(before.normal + 0x2000);
    if (!within(now) || !within(then)) {
        now = s16(normal - 0x6000);
        then = s16(before.normal - 0x6000);
        if (!within(now) || !within(then)) {
            return false; // Walls.
        }
    }
    return normal == before.normal || now == 0x2000 || then == 0x2000 ||
           (now < 0x2000 && then < 0x2000) || (now > 0x2000 && then > 0x2000);
}

void Simulation::touch(std::size_t index, std::size_t other_index, Angle normal, int edge) {
    auto& body = bodies_[index];
    const auto& other = bodies_[other_index];
    body.flags1 &= static_cast<std::uint16_t>(~(on_fixed_flag | on_moving_flag));
    const bool fixed = ((body.flags2 | other.flags2) & solid_flag) != 0 ||
                       (other.flags1 & fixed_flag) != 0;
    body.flags1 |= fixed ? on_fixed_flag : on_moving_flag;
    body.contact.body = other_index;
    body.contact.normal = normal;
    body.contact.edge = edge;
}

// 1000:07AF: corners of the moving part against edges of the other one.
bool Simulation::collide_edges(std::size_t index, std::size_t other_index, Sweep& sweep) {
    auto& body = bodies_[index];
    const auto& other = bodies_[other_index];
    const auto count = other.edges;
    const auto corners = body.edges;
    bool touched = false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& from = other.outline[i];
        const auto& to = other.outline[after(i, count)];
        const auto from_x = s16(other.position.x + from.x);
        const auto from_y = s16(other.position.y + from.y);
        if (s16(sweep.heading - from.normal + 0x4000) <= 0) {
            continue;
        }
        const auto direction_index = static_cast<std::size_t>(side(from.normal));
        for (std::size_t j = 1; j <= corners; ++j) {
            const auto& corner = body.outline[after(j - 1, corners)];
            if (!corner_faces(body.outline[j - 1].normal, corner.normal, from.normal) ||
                sweep.shift == Point{}) {
                continue;
            }
            Segment path{};
            path.x1 = s16(body.previous.x + corner.x - from_x);
            path.y1 = s16(body.previous.y + corner.y - from_y);
            path.x2 = s16(path.x1 + sweep.shift.x);
            path.y2 = s16(path.y1 + sweep.shift.y);
            Segment edge{0, 0, s16(to.x - from.x), s16(to.y - from.y)};
            include_end(edge);
            Point hit;
            if (!intersect(path, edge, hit) || (hit.y == edge.y2 && hit.x == edge.x2)) {
                continue;
            }
            // Stop one pixel before the edge.
            edge.x1 = side_x[direction_index];
            edge.y1 = side_y[direction_index];
            edge.x2 = s16(edge.x2 + edge.x1);
            edge.y2 = s16(edge.y2 + edge.y1);
            if (!keeps_sliding(from.normal, sweep.before)) {
                if (intersect(path, edge, hit)) {
                    body.position.x = s16(body.position.x + hit.x - path.x2);
                    body.position.y = s16(body.position.y + hit.y - path.y2);
                } else {
                    body.position = body.previous;
                }
            } else {
                // Sliding: only the height follows the edge.
                const auto height = s16(edge.y2 - edge.y1);
                const auto width = s16(edge.x2 - edge.x1);
                const auto constant =
                    s16(std::int32_t{height} * edge.x1 - std::int32_t{width} * edge.y1);
                if (width == 0) {
                    body.position = body.previous;
                } else {
                    const auto y = s16(s16(constant - std::int32_t{height} * path.x2) / -width);
                    body.position.y = s16(body.position.y + y - path.y2);
                }
            }
            sweep.update_area(body);
            touch(index, other_index, from.normal, static_cast<int>(i));
            // 1000:04FD
            const auto center = s16(sweep.center - from_x);
            if (between(center, edge.x1, edge.x2)) {
                body.contact.left = body.contact.right = true;
            } else if (edge.x1 < edge.x2) {
                (center < edge.x1 ? body.contact.right : body.contact.left) = true;
            } else {
                (center < edge.x2 ? body.contact.left : body.contact.right) = true;
            }
            touched = true;
        }
    }
    return touched;
}

// 1000:0B6C: corners of the other part against edges of the moving one.
bool Simulation::collide_corners(std::size_t index, std::size_t other_index, Sweep& sweep) {
    auto& body = bodies_[index];
    const auto& other = bodies_[other_index];
    const auto count = body.edges;
    const auto corners = other.edges;
    const auto at = [&sweep](const OutlinePoint& point) {
        return Point{s16(sweep.position.x + point.x), s16(sweep.position.y + point.y)};
    };
    bool touched = false;
    // A correction moves only the points read after it, as in the original.
    const auto first = at(body.outline[0]);
    auto from = first;
    auto to = at(body.outline[1 % count]);
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) {
            from = to;
            to = i + 1 == count ? first : at(body.outline[i + 1]);
        }
        const auto normal = body.outline[i].normal;
        if (s16(sweep.heading - normal - 0x4000) <= 0) {
            continue;
        }
        const auto opposite = s16(normal - 0x8000);
        const auto direction_index = static_cast<std::size_t>(side(opposite));
        for (std::size_t j = 1; j <= corners; ++j) {
            const auto& corner = other.outline[after(j - 1, corners)];
            if (!corner_faces(other.outline[j - 1].normal, corner.normal, normal) ||
                sweep.shift == Point{}) {
                continue;
            }
            Segment path{};
            path.x2 = s16(other.position.x + corner.x - from.x);
            path.y2 = s16(other.position.y + corner.y - from.y);
            path.x1 = s16(path.x2 + sweep.shift.x);
            path.y1 = s16(path.y2 + sweep.shift.y);
            Segment edge{0, 0, s16(to.x - from.x), s16(to.y - from.y)};
            include_end(edge);
            Point hit;
            if (!intersect(path, edge, hit) || (hit.y == edge.y2 && hit.x == edge.x2)) {
                continue;
            }
            edge.x1 = s16(-side_x[direction_index]);
            edge.y1 = s16(-side_y[direction_index]);
            edge.x2 = s16(edge.x2 + edge.x1);
            edge.y2 = s16(edge.y2 + edge.y1);
            if (!keeps_sliding(opposite, sweep.before)) {
                if (intersect(path, edge, hit)) {
                    body.position.x = s16(body.position.x - (hit.x - path.x2));
                    body.position.y = s16(body.position.y - (hit.y - path.y2));
                } else {
                    body.position = body.previous;
                }
            } else {
                const auto height = s16(edge.y2 - edge.y1);
                const auto width = s16(edge.x2 - edge.x1);
                const auto constant =
                    s16(std::int32_t{height} * edge.x1 - std::int32_t{width} * edge.y1);
                if (width == 0) {
                    body.position = body.previous;
                } else {
                    const auto y = s16(s16(constant - std::int32_t{height} * path.x2) / -width);
                    body.position.y = s16(body.position.y - (y - path.y2));
                }
            }
            const auto center = s16(sweep.center - from.x);
            sweep.update_area(body);
            touch(index, other_index, opposite, static_cast<int>(j) - 1);
            const bool on_left = (to.x < from.x) == (hit.x < center);
            (on_left ? body.contact.left : body.contact.right) = true;
            touched = true;
        }
    }
    return touched;
}

namespace {

// On a horizontal edge, a part that sticks out of it falls to that side.
Angle supporting_normal(const Contact& contact) {
    auto normal = contact.normal;
    if (normal == 0 || normal == -0x8000) {
        if (!contact.left) {
            normal = s16(normal + 0x1000);
        } else if (!contact.right) {
            normal = s16(normal - 0x1000);
        }
    }
    return normal;
}

} // namespace

// 1000:3046
void Simulation::bounce(Body& body) const {
    const auto& own = *find_part_type(body.type);
    const auto& other = *find_part_type(bodies_[body.contact.body].type);
    const auto normal = supporting_normal(body.contact);
    auto along = body.velocity.x;
    auto across = body.velocity.y;
    rotate(along, across, normal);
    across = s16(-scale(across, std::min(own.elasticity, other.elasticity), 8));
    if (across < 0) {
        across = std::min<std::int16_t>(s16(across + 0x40), 0);
    } else {
        across = std::max<std::int16_t>(s16(across - 0x40), 0);
    }
    rotate(along, across, s16(-normal));
    body.velocity = {along, across};
    clamp_velocity(body);
    align(body, true);
}

// 1000:2DA0
void Simulation::slide(Body& body) const {
    const auto& own = *find_part_type(body.type);
    const auto& support = bodies_[body.contact.body];
    const auto normal = supporting_normal(body.contact);
    const auto friction = support.type == conveyor && support.activity != 0
                              ? std::int16_t{0x100}
                              : std::max(own.friction, find_part_type(support.type)->friction);
    const auto c = cosine(s16(-normal));
    const auto s = sine(s16(-normal));
    const auto weight = magnitude(acceleration(body));
    auto speed = body.velocity.x;

    const auto pressure = scale(c, weight, 14);
    const bool uphill = (speed > 0 && normal > 0) || (speed < 0 && normal < 0);
    const auto push = uphill ? scale(s, speed, 14) : std::int16_t{0};
    auto drag = scale(s16(magnitude(pressure) + magnitude(push)), friction, 8);
    drag = magnitude(scale(c, drag, 14));
    drag = s16(drag + ((body.flags1 & rough_flag) != 0 ? 0x20 : 2));

    speed = s16(speed + scale(magnitude(c), scale(s, weight, 14), 14));
    if (speed < 0) {
        speed = std::min<std::int16_t>(s16(speed + drag), 0);
    } else {
        speed = std::max<std::int16_t>(s16(speed - drag), 0);
    }
    body.velocity.x = speed;
    const bool under = s16(normal + 0x4000) < 0;
    body.velocity.y = scale(s, under ? s16(-speed) : speed, 14);
    clamp_velocity(body);
    align(body, false);
}

// 1000:3201
void Simulation::exchange(Body& first, Body& second) const {
    const auto& type1 = *find_part_type(first.type);
    const auto& type2 = *find_part_type(second.type);
    first.flags1 |= handled_flag;
    second.flags1 |= handled_flag;

    const auto center = [](const Body& body) {
        return Point{s16(body.position.x + (s16(body.size.width) >> 1)),
                     s16(body.position.y + (s16(body.size.height) >> 1))};
    };
    const auto center1 = center(first);
    const auto center2 = center(second);
    const auto axis = s16(direction(s16(center1.x - center2.x), s16(center2.y - center1.y)) - 0x4000);
    auto speed1 = first.velocity;
    auto speed2 = second.velocity;
    rotate(speed1.x, speed1.y, axis);
    rotate(speed2.x, speed2.y, axis);
    const std::int64_t mass1 = type1.mass;
    const std::int64_t mass2 = type2.mass;
    const auto total = mass1 + mass2;
    const auto momentum1 = mass1 * speed1.x;
    const auto momentum2 = mass2 * speed2.x;
    const auto new1 = s16(s32(momentum1 + 2 * momentum2 - mass2 * speed1.x) / total);
    speed2.x = s16(s32(2 * momentum1 + momentum2 - mass1 * speed2.x) / total);
    speed1.x = new1;
    rotate(speed1.x, speed1.y, s16(-axis));
    rotate(speed2.x, speed2.y, s16(-axis));
    first.velocity = {s16(speed1.x >> 1), s16(speed1.y >> 1)};
    second.velocity = {s16(speed2.x >> 1), s16(speed2.y >> 1)};

    const bool pushing = (first.flags3 & pushing_flag) != 0;
    if (pushing || (first.flags1 & sliding_flag) != 0 ||
        (magnitude(first.velocity.x) < 0x100 && magnitude(second.velocity.x) < 0x100)) {
        // Too slow to part: separate them.
        auto& left = center1.x < center2.x ? first : second;
        auto& right = center1.x < center2.x ? second : first;
        if (!pushing || &left == &first) {
            left.velocity.x = std::min<std::int16_t>(left.velocity.x, -0x200);
        }
        if (!pushing || &right == &first) {
            right.velocity.x = std::max<std::int16_t>(right.velocity.x, 0x200);
        }
    }
    for (auto* body : {&first, &second}) {
        clamp_velocity(*body);
        align(*body, true);
    }
}

void Simulation::change(std::size_t index, const Part& part) {
    auto& body = bodies_.at(index);
    body.initial = part;
    update_sockets(body);
    reset_body(body);
    for (const auto rope_index : body.ropes) {
        if (rope_index != no_body) {
            auto& rope = bodies_[rope_index].rope;
            turn_pulleys(rope);
            refresh_rope(rope);
            rope.lengths = {rope_distance(rope, 0), rope_distance(rope, 1)};
            bodies_[rope_index].tied = rope;
        }
    }
}

bool Simulation::overlaps(const Part& part) const {
    return overlaps(part, no_body);
}

bool Simulation::overlaps(const Part& part, std::size_t instead_of) const {
    return blocked(preview(part), instead_of);
}

Body Simulation::preview(const Part& part) const {
    Body body;
    body.initial = part;
    body.type = part.part_type;
    body.moving = (part.flags1 & fixed_flag) == 0;
    reset_body(body);
    return body;
}

bool Simulation::blocked(const Body& body, std::size_t except) const {
    const auto outlines_cross = [](const Body& a, const Body& b) { // 1000:3F4D
        for (std::size_t i = 0; i < a.edges; ++i) {
            const auto& from = a.outline[i];
            const auto& to = a.outline[after(i, a.edges)];
            const auto x = s16(a.position.x + from.x);
            const auto y = s16(a.position.y + from.y);
            Segment first{0, 0, s16(to.x - from.x), s16(to.y - from.y)};
            include_end(first);
            for (std::size_t j = 0; j < b.edges; ++j) {
                const auto& start = b.outline[j];
                const auto& stop = b.outline[after(j, b.edges)];
                Segment second{s16(b.position.x + start.x - x), s16(b.position.y + start.y - y),
                               s16(b.position.x + stop.x - x), s16(b.position.y + stop.y - y)};
                include_end(second);
                Point hit;
                if (intersect(first, second, hit) && !(hit == Point{first.x2, first.y2})) {
                    return true;
                }
            }
        }
        return false;
    };
    for (const auto* list : {&fixed_, &moving_}) {
        for (const auto other_index : *list) {
            const auto& other = bodies_[other_index];
            if (&other == &body || other_index == except || (other.flags2 & removed_flag) != 0 ||
                (body.type == cat && other.type == mouse) ||
                (body.type == mouse && other.type == cat)) {
                continue;
            }
            const auto crosses = [&](int w1, int h1, int w2, int h2) {
                return other.position.x < body.position.x + w1 &&
                       body.position.x < other.position.x + w2 &&
                       other.position.y < body.position.y + h1 &&
                       body.position.y < other.position.y + h2;
            };
            const auto& own_size = body.initial.size_something2;
            const auto& other_size = other.initial.size_something2;
            if (!body.moving && !other.moving
                    ? crosses(own_size.first, own_size.second, other_size.first, other_size.second)
                    : crosses(body.size.width, body.size.height, other.size.width,
                              other.size.height) &&
                          outlines_cross(body, other)) {
                return true;
            }
        }
    }
    return false;
}

std::array<BeltLine, 2> belt_lines(const Body& first, const Body& second) noexcept {
    const auto start = [](const Body& body) {
        return Point{s16(body.position.x + body.initial.belt_loc.first),
                     s16(body.position.y + body.initial.belt_loc.second)};
    };
    const auto a = start(first);
    const auto b = start(second);
    const bool upright = std::abs(a.x - b.x) < std::abs(a.y - b.y);
    // The belt goes around the wheels: it leaves them at both ends of a diameter.
    const auto side_point = [upright](Point origin, std::uint16_t width, bool far_side) {
        const auto along = s16(far_side ? width : 0);
        const auto middle = s16(s16(width) >> 1);
        return Point{s16(origin.x + (upright ? along : middle)),
                     s16(origin.y + (upright ? middle : along))};
    };
    return {BeltLine{side_point(a, first.initial.belt_width, false),
                     side_point(b, second.initial.belt_width, false)},
            BeltLine{side_point(a, first.initial.belt_width, true),
                     side_point(b, second.initial.belt_width, true)}};
}

} // namespace tim
