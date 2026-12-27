#include "simulation_detail.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace tim {

using namespace detail;

void Simulation::read_ropes(const Level& level) {
    std::vector<const Part*> parts;
    for (const auto* list : {&level.static_parts, &level.moving_parts}) {
        for (const auto& part : *list) {
            parts.push_back(&part);
        }
    }
    for (std::size_t i = 0; i < level.static_parts.size(); ++i) {
        const auto& data = parts[i]->rope_1_data;
        if (bodies_[i].type != rope_type || !data || data->part1_index >= parts.size()) {
            continue;
        }
        const auto links = [&](std::size_t index, std::size_t slot) -> std::size_t {
            const auto& pair = parts[index]->links_to_part_indexes;
            return slot == 0 ? pair.first : pair.second;
        };
        std::vector<std::size_t> pulleys;
        auto next = links(data->part1_index, data->part1_rope_slot);
        while (next < parts.size() && bodies_[next].type == pulley && pulleys.size() < parts.size()) {
            pulleys.push_back(next);
            next = links(next, 0);
        }
        if (next == data->part2_index) {
            tie(i, {data->part1_index, data->part2_index},
                {data->part1_rope_slot, data->part2_rope_slot}, std::move(pulleys));
        }
    }
}

std::size_t Simulation::add_rope(const Part& part, std::array<std::size_t, 2> ends,
                                 std::array<std::size_t, 2> slots,
                                 std::vector<std::size_t> pulleys) {
    const auto index = add(part);
    if (!tie(index, ends, slots, std::move(pulleys))) {
        remove(index);
        return no_body;
    }
    return index;
}

bool Simulation::tie(std::size_t rope_index, std::array<std::size_t, 2> ends,
                     std::array<std::size_t, 2> slots, std::vector<std::size_t> pulleys) {
    for (const std::size_t i : {0, 1}) {
        if (ends[i] >= bodies_.size() || slots[i] > 1) {
            return false;
        }
        const auto& body = bodies_[ends[i]];
        if (ends[0] == ends[1] || body.ropes[slots[i]] != no_body || body.type == pulley ||
            body.type == rope_type || body.type == belt) {
            return false;
        }
    }
    for (auto place = pulleys.begin(); place != pulleys.end(); ++place) {
        if (*place >= bodies_.size() || bodies_[*place].type != pulley ||
            bodies_[*place].ropes[0] != no_body || std::find(pulleys.begin(), place, *place) != place) {
            return false;
        }
    }
    for (const std::size_t i : {0, 1}) {
        bodies_[ends[i]].ropes[slots[i]] = rope_index;
    }
    for (const auto index : pulleys) {
        bodies_[index].ropes[0] = rope_index;
    }
    auto& rope = bodies_[rope_index].rope;
    rope = {};
    rope.ends = ends;
    rope.slots = slots;
    rope.pulleys = std::move(pulleys);
    turn_pulleys(rope);
    refresh_rope(rope);
    rope.lengths = {rope_distance(rope, 0), rope_distance(rope, 1)};
    bodies_[rope_index].tied = rope;
    return true;
}

// End of 1000:7E45: ropes that broke are whole again.
void Simulation::restore_ropes() {
    for (auto& body : bodies_) {
        body.ropes = {no_body, no_body};
    }
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        auto& rope = bodies_[i].rope;
        rope = bodies_[i].tied;
        if (rope.ends[0] == no_body) {
            continue;
        }
        for (const std::size_t end : {0, 1}) {
            bodies_[rope.ends[end]].ropes[rope.slots[end]] = i;
        }
        for (const auto wheel : rope.pulleys) {
            bodies_[wheel].ropes[0] = i;
        }
        refresh_rope(rope);
        rope.lengths = {rope_distance(rope, 0), rope_distance(rope, 1)};
        rope.slack = 0;
    }
}

// End of 272C:018E: the rope of a balloon that pops is left with a free end.
void Simulation::release_rope(std::size_t index) {
    const auto rope_index = bodies_[index].ropes[0];
    if (rope_index == no_body) {
        return;
    }
    const std::size_t end = bodies_[rope_index].rope.ends[0] == index ? 0 : 1;
    auto& free_end = spawn(rope_end_type, bodies_[rope_index].rope.points[end]);
    free_end.ropes[0] = rope_index;
    auto& rope = bodies_[rope_index].rope;
    rope.ends[end] = bodies_.size() - 1;
    rope.slots[end] = 0;
    bodies_[index].ropes[0] = no_body;
}

// 272C:3970: each rope is cut once at most, where it first meets the blades.
void Simulation::cut_ropes(const Body& blades) {
    const Segment edge = (blades.flags2 & flip_x_flag) == 0 ? Segment{22, 15, 39, 15}
                                                            : Segment{0, 15, 16, 15};
    const auto parts = fixed_; // Cutting adds ropes, which are not cut again.
    for (const auto rope_index : parts) {
        if (bodies_[rope_index].type != rope_type || bodies_[rope_index].rope.ends[0] == no_body) {
            continue;
        }
        const auto rope = bodies_[rope_index].rope;
        const auto count = rope.pulleys.size();
        for (std::size_t i = 0; i <= count; ++i) {
            const auto from = i == 0 ? rope_end(rope, 0) : pulley_point(bodies_[rope.pulleys[i - 1]], 1);
            const auto to = i == count ? rope_end(rope, 1) : pulley_point(bodies_[rope.pulleys[i]], 0);
            const auto origin = blades.position;
            const Segment line{s16(from.x - origin.x), s16(from.y - origin.y), s16(to.x - origin.x),
                               s16(to.y - origin.y)};
            Point hit;
            if (!intersect(edge, line, hit)) {
                continue;
            }
            const Point cut{s16(hit.x + origin.x), s16(hit.y + origin.y)};
            spawn(rope_end_type, cut).ropes[0] = rope_index;
            const auto first_end = bodies_.size() - 1;
            spawn(rope_end_type, cut);
            const auto second_end = bodies_.size() - 1;
            spawn(rope_type, {});
            const auto other_index = bodies_.size() - 1;
            bodies_[second_end].ropes[0] = other_index;

            const auto middle = rope.pulleys.begin() + static_cast<std::ptrdiff_t>(i);
            auto& other = bodies_[other_index].rope;
            other.ends = {second_end, rope.ends[1]};
            other.slots = {0, rope.slots[1]};
            other.pulleys = {middle, rope.pulleys.end()};
            for (const auto wheel : other.pulleys) {
                bodies_[wheel].ropes[0] = other_index;
            }
            bodies_[rope.ends[1]].ropes[rope.slots[1]] = other_index;
            auto& kept = bodies_[rope_index].rope;
            kept.ends[1] = first_end;
            kept.slots[1] = 0;
            kept.pulleys = {rope.pulleys.begin(), middle};
            refresh_rope(kept);
            refresh_rope(other); // Its length stays zero, as in the original.
            break;
        }
    }
}

// 1000:4D4C: the rope goes around the side of each pulley away from its neighbours.
void Simulation::turn_pulleys(const Rope& rope) {
    for (std::size_t i = 0; i < rope.pulleys.size(); ++i) {
        auto& body = bodies_[rope.pulleys[i]];
        const auto angle_from = [&](std::size_t index, std::size_t end) {
            const auto& other = bodies_[index];
            const auto offset = other.type == pulley ? Point{} : other.rope_points[rope.slots[end]];
            return static_cast<std::uint16_t>(
                direction(s16(body.position.x - (other.position.x + offset.x)),
                          s16(body.position.y - (other.position.y + offset.y))));
        };
        const auto before = i == 0 ? angle_from(rope.ends[0], 0) : angle_from(rope.pulleys[i - 1], 0);
        const auto after = i + 1 == rope.pulleys.size() ? angle_from(rope.ends[1], 1)
                                                        : angle_from(rope.pulleys[i + 1], 0);
        const auto turn = static_cast<std::uint16_t>(after - before);
        const bool forward = turn < 0x8000;
        const auto half = static_cast<std::uint16_t>(forward ? turn : -turn) >> 1;
        const auto quarter =
            static_cast<std::uint16_t>((forward ? before : after) + 0x2000 + half) >> 14;
        const std::uint8_t fixed = quarter == 0 || quarter == 3 ? 10 : 6;
        const bool low_first = forward == (quarter < 2);
        const std::uint8_t entry = low_first ? 0 : 15;
        const std::uint8_t exit = low_first ? 15 : 0;
        const bool flat = quarter == 0 || quarter == 2;
        body.initial.rope_1_loc = flat ? Part::BytePair{entry, fixed} : Part::BytePair{fixed, entry};
        body.initial.rope_2_loc = flat ? Part::BytePair{exit, fixed} : Part::BytePair{fixed, exit};
        body.initial.state1 = body.state = s16(quarter);
        shape(body);
    }
}

// 1000:4F7F
Point Simulation::rope_end(const Rope& rope, std::size_t end) const {
    const auto& body = bodies_[rope.ends[end]];
    const auto origin = image_position(body);
    const auto& offset = body.rope_points[rope.slots[end]];
    return {s16(origin.x + offset.x), s16(origin.y + offset.y)};
}

void Simulation::refresh_rope(Rope& rope) const {
    rope.points = {rope_end(rope, 0), rope_end(rope, 1)};
}

// The other point of the line that leaves this end.
Point Simulation::rope_neighbor(const Rope& rope, std::size_t end) const {
    if (rope.pulleys.empty()) {
        return rope_end(rope, 1 - end);
    }
    return pulley_point(bodies_[end == 0 ? rope.pulleys.front() : rope.pulleys.back()], end);
}

// 1000:6F8E and 1000:7947
std::int16_t Simulation::rope_distance(const Rope& rope, std::size_t end) const {
    return rough_length(rope_end(rope, end), rope_neighbor(rope, end));
}

// 1000:6DE9: what the part at the other end feels when this end moves.
unsigned Simulation::pull_direction(const Rope& rope, std::size_t end, bool down) const {
    const auto other = 1 - end;
    auto near_own = rope.points[other];
    auto near_other = rope.points[end];
    if (!rope.pulleys.empty()) {
        const bool from_first = end == 0;
        near_own = pulley_point(bodies_[from_first ? rope.pulleys.front() : rope.pulleys.back()], other);
        near_other = pulley_point(bodies_[from_first ? rope.pulleys.back() : rope.pulleys.front()], end);
    }
    const auto& own_point = rope.points[end];
    const auto& other_point = rope.points[other];
    if (down ? own_point.y < near_own.y : near_own.y < own_point.y) {
        return pull_loosens;
    }
    const unsigned sideways = near_other.x < other_point.x ? 8 : 0x10;
    const bool lower = down ? other_point.y < near_other.y : other_point.y <= near_other.y;
    return sideways | (lower ? pull_down : pull_up);
}

// 1000:72C7. Brings a moving part back when its rope is too short. True if so.
bool Simulation::hold_by_rope(std::size_t index) {
    auto& body = bodies_[index];
    auto& rope = bodies_[body.ropes[0]].rope;
    const std::size_t end = rope.ends[0] == index ? 0 : 1;
    const std::size_t other_index = rope.ends[1 - end];
    auto& other = bodies_[other_index];
    auto& own_length = rope.lengths[end];
    auto& other_length = rope.lengths[1 - end];
    const auto vertical = body.position.y - body.previous.y;

    const auto own_point = rope_end(rope, end);
    const auto neighbor = rope_neighbor(rope, end);
    const auto distance = rough_length(own_point, neighbor);
    const auto other_distance = rope_distance(rope, 1 - end);
    auto stretch = s16(distance - own_length);
    auto spare = s16(other_distance - other_length);
    const bool free_end = body.type == rope_end_type;
    if (!free_end && stretch > 0 && spare < 0) {
        // The other end is loose: the rope slides.
        const auto sum = s16(stretch + spare);
        spare = std::min<std::int16_t>(sum, 0);
        stretch = std::max<std::int16_t>(sum, 0);
        own_length = s16(distance - stretch);
        other_length = s16(other_distance - spare);
    }
    if (stretch > 0 && !free_end && other.type != rope_end_type &&
        (other.flags1 & placed_moving) != 0 && other.mass < body.mass) {
        // The heavier part pulls the other one up.
        const std::int32_t mass = body.mass;
        auto pulled = s16((std::int32_t{stretch} * s16(mass - other.mass) + mass) / mass);
        const auto available = magnitude(other_length);
        pulled = std::max<std::int16_t>(pulled, 1) < available ? std::max<std::int16_t>(pulled, 1)
                                                               : available;
        if (pulled != 0) {
            other_length = s16(other_length - pulled);
            hold_by_rope(other_index);
            other.flags1 &= static_cast<std::uint16_t>(~touching_flag);
            collide(other_index);
            const auto missing = s16(rope_distance(rope, 1 - end) - other_length);
            other_length = s16(other_length + missing);
            pulled = s16(pulled - missing);
            if (pulled != 0) {
                own_length = s16(own_length + pulled);
                stretch = s16(distance - own_length);
            }
        }
    }
    if (stretch <= 0 || distance <= 0) {
        return false;
    }
    if (other.type == rope_end_type && !free_end) {
        // Nothing holds the rope: it runs through the pulleys, one after the other.
        if (!rope.pulleys.empty()) {
            other_length = s16(other_length - stretch);
            if (other_length < 0) {
                stretch = s16(stretch + other_length);
                const auto wheel = end == 0 ? rope.pulleys.end() - 1 : rope.pulleys.begin();
                bodies_[*wheel].ropes[0] = no_body;
                rope.pulleys.erase(wheel);
                const auto next = rope.pulleys.empty()
                                      ? rope.points[end]
                                      : pulley_point(bodies_[end == 0 ? rope.pulleys.back()
                                                                      : rope.pulleys.front()],
                                                     1 - end);
                other_length = rough_length(rope.points[1 - end], next);
            }
            own_length = s16(own_length + stretch);
        }
        return false;
    }
    const auto shorten = [&](std::int16_t from, std::int16_t to) {
        const auto length = s16(from - to);
        return s16(std::int32_t{length} * own_length / distance - length);
    };
    body.position.x = s16(body.position.x + shorten(own_point.x, neighbor.x));
    body.position.y = s16(body.position.y + shorten(own_point.y, neighbor.y));
    body.fine_x = fine(body.position.x);
    body.fine_y = fine(body.position.y);
    // 1000:7283
    body.velocity.x = s16(fine(s16(body.position.x - body.previous.x)));
    clamp_velocity(body);
    if (body.position.x == body.previous.x) {
        body.velocity.y = 0;
    }
    if (vertical == 0 || free_end) {
        return true;
    }
    const auto pull = pull_direction(rope, end, vertical > 0);
    if (other.type != seesaw) {
        pull_part(index, other_index, 0, pull, body.energy, 0);
        return true;
    }
    const bool first_slot = rope.slots[1 - end] == 0;
    std::int16_t side = 0;
    if (((pull & pull_down) == 0) == first_slot) {
        side = other.state < 2 ? 1 : 0;
    } else if (other.state > 0) {
        side = -1;
    }
    if (add_impulse(body, other_index)) {
        other.activity = side;
        other.energy = body.energy;
    }
    return true;
}

// Function at +36 of the part table. True when the part resists.
bool Simulation::pull_part(std::size_t source, std::size_t index, std::size_t slot, unsigned flags,
                           std::int32_t energy, int depth) {
    auto& body = bodies_[index];
    const auto side = flags & pull_sides;
    const auto loosened = [&] {
        if (flags != pull_loosens) {
            return false;
        }
        if (body.ropes[slot] != no_body) {
            auto& slack = bodies_[body.ropes[slot]].rope.slack;
            slack = s16(slack + 1);
        }
        return true;
    };
    switch (body.type) {
    case balloon:
    case bucket:
    case heart_balloon:
    case part_55:
    case part_57:
    case bird_cage: { // 272C:02CD, 272C:0802, 272C:26C3, 272C:11D2, 272C:0FFC
        if (loosened()) {
            return false;
        }
        const std::int64_t own = bodies_[source].type == seesaw ? body.energy : s32(std::int64_t{2} * body.energy);
        if (energy < own) {
            return true;
        }
        if (body.type == bird_cage && flags == pull_up) {
            body.position.y = s16(body.position.y - 20);
            body.activity = s16(body.activity + 1);
            show(body);
        }
        return false;
    }
    case detonator:
    case lamp:
    case monkey: { // 272C:341D, 272C:2C19, 272C:2E4B
        if (loosened()) {
            return false;
        }
        const bool done = body.type == detonator ? body.state == 2
                                                 : body.activity != 0 ||
                                                       (body.type == monkey && body.state > 8);
        const bool down = (flags & (pull_up | pull_down)) == pull_down;
        if ((flags & (pull_up | pull_down)) == pull_up || (down && done)) {
            return true;
        }
        if (!down || (flags & pull_test) != 0 || body.activity != 0) {
            return false;
        }
        if (body.type != monkey) {
            body.activity = 1;
            if (body.type == lamp) {
                play(Sound::click);
            }
        } else if (body.state < 5) {
            keep_playing(Sound::monkey, true);
            body.activity = (body.flags2 & flip_x_flag) == 0 ? 1 : -1;
        } else { // Stunned by a fall: it starts later.
            body.state = s16(body.state + 4);
        }
        return false;
    }
    case gun: { // 272C:2451: only backwards.
        if (loosened()) {
            return false;
        }
        const unsigned sideways = flags & (pull_left | pull_right);
        const bool flipped = (body.flags2 & flip_x_flag) != 0;
        const bool backwards = sideways == (flipped ? pull_right : pull_left);
        if ((sideways != 0 && !backwards) || (backwards && body.activity != 0)) {
            return true;
        }
        if (backwards && (flags & pull_test) == 0) {
            body.activity = 1;
        }
        return false;
    }
    case seesaw: { // 272C:44FE
        // The original does not expect ropes going round in circles.
        constexpr int depth_limit = 32;
        if (depth > depth_limit) {
            return true;
        }
        if (body.ropes[slot] == no_body) {
            return false;
        }
        const auto rope_index = body.ropes[slot];
        const bool test = (flags & pull_test) != 0;
        if (side != pull_loosens && bodies_[rope_index].rope.slack != 0) {
            if (!test) {
                auto& slack = bodies_[rope_index].rope.slack;
                slack = s16(slack - 1);
            }
            return false;
        }
        if (side != pull_loosens) {
            const bool left_down = (side == pull_down) == (slot == 0);
            bool blocked = body.state == (left_down ? 0 : 2);
            if (!blocked) {
                const auto activity = body.activity;
                body.activity = left_down ? -1 : 1;
                blocked = pull_ropes(source, index, flags & pull_test, energy, depth + 1);
                if (test) {
                    body.activity = activity;
                } else if (!blocked) {
                    body.flags2 |= pulled_flag;
                }
            }
            if (blocked) {
                body.flags2 |= blocked_flag;
            }
        }
        if ((body.flags2 & blocked_flag) != 0) {
            return true;
        }
        if (side == pull_loosens && !test) {
            auto& slack = bodies_[rope_index].rope.slack;
            slack = s16(slack + 1);
        }
        return false;
    }
    default: // 1000:02B5
        return false;
    }
}

// 272C:461A: the seesaw pulls its ropes, except the one that makes it turn.
bool Simulation::pull_ropes(std::size_t source, std::size_t index, unsigned test,
                            std::int32_t energy, int depth) {
    if ((bodies_[index].flags2 & blocked_flag) != 0) {
        return true;
    }
    for (const std::size_t slot : {0, 1}) {
        const auto rope_index = bodies_[index].ropes[slot];
        if (rope_index == no_body) {
            continue;
        }
        const auto& rope = bodies_[rope_index].rope;
        const std::size_t end = rope.ends[0] == index ? 0 : 1;
        const auto other = rope.ends[1 - end];
        if (other == source) {
            continue;
        }
        const bool down = (bodies_[index].activity < 1) == (slot == 0);
        const auto flags = pull_direction(rope, end, down) | test;
        if (pull_part(index, other, rope.slots[1 - end], flags, energy, depth)) {
            return true;
        }
    }
    return false;
}

Point pulley_point(const Body& body, std::size_t side) noexcept {
    const auto& offset = body.rope_points[side];
    return {s16(body.position.x + offset.x), s16(body.position.y + offset.y)};
}

std::vector<RopeLine> rope_lines(const Simulation& simulation, std::size_t index) {
    const auto& bodies = simulation.bodies();
    const auto& rope = bodies.at(index).rope;
    std::vector<RopeLine> result;
    if (rope.ends[0] == no_body) {
        return result;
    }
    auto from = rope.points[0];
    for (const auto wheel : rope.pulleys) {
        result.push_back({from, pulley_point(bodies[wheel], 0)});
        from = pulley_point(bodies[wheel], 1);
    }
    result.push_back({from, rope.points[1]});
    // 1000:713D: only both ends can hang loose.
    const auto sag = [&](const RopeLine& line, std::size_t end) {
        return s16(rope.lengths[end] - rough_length(line.from, line.to));
    };
    if (result.size() > 1) {
        result.back().sag = sag(result.back(), 1);
    }
    result.front().sag = sag(result.front(), 0);
    return result;
}

} // namespace tim
