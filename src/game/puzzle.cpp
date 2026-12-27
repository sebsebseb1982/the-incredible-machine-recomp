#include "puzzle.h"

#include "level_sprites.h"
#include "machine.h"
#include "simulation_detail.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace tim {
namespace {

using namespace detail;

constexpr std::uint16_t flip_y_allowed = 0x0200;   // flags1
constexpr std::uint16_t flip_x_allowed = 0x0400;   // flags1
constexpr std::uint16_t in_bin_flag = 0x0800;      // flags1
constexpr std::uint16_t locked_flag = 0x8000;      // flags1: placed by the designer.
constexpr std::uint16_t takes_belt_flag = 0x0001;  // flags2
constexpr std::uint16_t takes_rope_flag = 0x0004;  // flags2
constexpr std::uint16_t two_ropes_flag = 0x0008;   // flags2
constexpr std::uint16_t resizable_x = 0x0080;      // flags2
constexpr std::uint16_t resizable_y = 0x0100;      // flags2
constexpr std::uint16_t free_position_flag = 0x08; // flags3: not aligned on the grid.

constexpr int grid = 16;
constexpr int belt_reach = 140; // 1000:4B53
constexpr int handle_size = 11;

bool within_belt_reach(Point a, Point b) {
    return std::abs(a.x - b.x) <= belt_reach && std::abs(a.y - b.y) <= belt_reach;
}

Point position_of(const Part& part) {
    return {part.original_pos.first, part.original_pos.second};
}

// 1000:42A2 compares without the edges.
bool contains(int left, int top, int width, int height, Point board) {
    return left < board.x && board.x < left + width && top < board.y && board.y < top + height;
}

Point to_board(Point screen) {
    return {static_cast<std::int16_t>(screen.x + view_origin),
            static_cast<std::int16_t>(screen.y + view_origin)};
}

// Function at +2E of the part table.
bool flip(Part& part, bool vertically) {
    if ((part.flags1 & (vertically ? flip_y_allowed : flip_x_allowed)) == 0) {
        return false;
    }
    const auto turn = [&part] {
        part.flags2 ^= flip_x_flag;
        return (part.flags2 & flip_x_flag) != 0;
    };
    switch (part.part_type) {
    case cat:             // 272C:0F3D
    case jack_in_the_box: // 272C:2999
    case bellows:         // 272C:03D2
    case cannon:          // 272C:0BE9
    case dynamite:        // 272C:12FC
    case detonator:       // 272C:33E5
    case fan:             // 272C:1BBD
    case flashlight:      // 272C:1DA8
    case gun:             // 272C:2412
    case magnifier:       // 272C:31AF
    case glove:           // 272C:06C6
    case scissors:        // 272C:3944
    case windmill:        // 272C:4A22
    case mouse:           // 272C:35C7
    case ramp:            // 272C:27B6, the same in both directions.
        turn();
        return true;
    case seesaw: // 272C:41BB
        part.state1 = part.state1 == 0 ? 2 : 0;
        return true;
    case mouse_cage: // 272C:2FBA
        part.belt_loc.first = turn() ? 3 : 0x1e;
        return true;
    case monkey: // 272C:2E0C
        part.belt_loc.first = turn() ? 0x24 : 0x2f;
        return true;
    case electric_motor: // 272C:149B
        part.belt_loc.first = turn() ? 0x25 : 0;
        return true;
    case power_switch: // 272C:15FC
        part.state1 = part.state1 < 4 ? 4 : 0;
        return true;
    case hook: // 272C:19FA
        part.flags2 ^= flip_y_flag;
        return true;
    case lamp: // 272C:2BC5
        part.state1 = part.state1 == 0 ? 2 : 0;
        return true;
    case curved_pipe: // 272C:37E5
        part.state1 = static_cast<std::int16_t>(part.state1 ^ (vertically ? 2 : 1));
        return true;
    default:
        return false;
    }
}

// Function at +32 of the part table.
void resize(Part& part, Part::Size size) {
    part.size = part.size_something2 = size;
    if (part.part_type == ramp) { // 272C:2789
        part.state1 = static_cast<std::int16_t>(size.first / grid - 1);
    } else if (part.part_type == conveyor) { // 272C:261D
        constexpr std::array<std::uint8_t, 5> belt_x{9, 23, 38, 44, 59}; // DS:3330
        const auto step = std::clamp<std::size_t>(size.first / grid, 2, 6) - 2;
        part.state1 = static_cast<std::int16_t>(step * 7);
        part.belt_loc.first = belt_x[step];
    }
}

// Limits of 1DFF:2A10 and following, then function at +32 of the part table.
bool resize(Part& part, int columns, int rows) {
    const auto& type = *find_part_type(part.part_type);
    auto size = part.size_something2;
    const bool tiled = (part.flags1 & tiled_flag) != 0;
    if ((part.flags2 & resizable_x) == 0 || (tiled && size.second > grid)) {
        columns = 0;
    }
    if ((part.flags2 & resizable_y) == 0 || (tiled && columns != 0) ||
        (tiled && size.first > grid)) {
        rows = 0;
    }
    const auto change = [](std::uint16_t value, int steps, int low, int high) {
        return steps == 0 || low > high
                   ? value
                   : static_cast<std::uint16_t>(std::clamp(value + steps * grid, low, high));
    };
    size.first = change(size.first, columns, type.min_size.width, type.max_size.width);
    size.second = change(size.second, rows, type.min_size.height, type.max_size.height);
    if (size == part.size_something2) {
        return false;
    }
    resize(part, size);
    return true;
}

} // namespace

Puzzle::Puzzle(const Level& level, int number)
    : simulation_(level), goal_(number), goal_known_(Goal::is_known(number)) {
    read(level);
}

Puzzle::Puzzle(const Level& machine, const std::vector<std::uint16_t>& bin_types)
    : simulation_(machine), goal_(0), goal_known_(false), freeform_(true) {
    auto level = machine;
    level.bin_parts.emplace();
    for (const auto type : bin_types) {
        level.bin_parts->push_back(new_part(type));
    }
    read(level);
}

void Puzzle::read(const Level& level) {
    const auto check = [this](std::uint16_t type) {
        if (!is_simulated(type) && std::ranges::find(missing_types_, type) == missing_types_.end()) {
            missing_types_.push_back(type);
        }
    };
    for (const auto& body : simulation_.bodies()) {
        check(body.type);
    }
    if (level.bin_parts) {
        for (const auto& part : *level.bin_parts) {
            if (find_part_type(part.part_type) == nullptr) {
                throw FormatError("type de pièce inconnu dans le bac");
            }
            check(part.part_type);
            add_to_bin(part);
        }
    }
    std::ranges::sort(missing_types_);
}

bool Puzzle::is_complete() const noexcept {
    return (goal_known_ || freeform_) && missing_types_.empty();
}

// 1000:5646
void Puzzle::add_to_bin(Part part) {
    if (freeform_ && std::ranges::find(bin_, part.part_type, &Part::part_type) != bin_.end()) {
        return; // 1000:5457: there is always another one.
    }
    part.flags1 = static_cast<std::uint16_t>(
        (part.flags1 & ~(placed_moving | placed_fixed)) | in_bin_flag);
    const auto order = [](const Part& value) { return find_part_type(value.part_type)->bin_order; };
    const auto place = std::ranges::upper_bound(bin_, order(part), {}, order);
    bin_.insert(place, std::move(part));
}

bool Puzzle::holds(std::uint16_t type) const noexcept {
    return held_ && held_->part_type == type;
}

bool Puzzle::take_from_bin(std::size_t index) {
    if (status_ != Status::Editing || held_ || index >= bin_.size() ||
        !is_simulated(bin_[index].part_type)) {
        return false;
    }
    selection_ = {};
    held_ = bin_[index];
    if (!freeform_) {
        bin_.erase(bin_.begin() + static_cast<std::ptrdiff_t>(index));
    }
    grab_ = {static_cast<std::int16_t>(held_->size.first / 2),
             static_cast<std::int16_t>(held_->size.second / 2)};
    return true;
}

// 1000:42A2. A selected part keeps its handles within reach: they are `margin` pixels
// around it.
bool Puzzle::selects(const Selection& candidate, Point board, int margin) const {
    const auto& bodies = simulation_.bodies();
    const auto& anchor = bodies[candidate.anchor];
    const auto& part = anchor.initial;
    const auto origin = image_position(anchor);
    const auto type = bodies[candidate.body].type;
    if (type == belt) {
        const int width = part.belt_width;
        const int height = anchor.size.height / 2 < width ? 10 : width;
        return contains(origin.x + part.belt_loc.first - margin,
                        origin.y + part.belt_loc.second - margin, width + margin, height + margin,
                        board);
    }
    if (type == rope_type) {
        const auto& knot = anchor.rope_points[candidate.slot];
        return contains(origin.x + knot.x - 8 - margin, origin.y + knot.y - 4 - margin, 16 + margin,
                        8 + margin, board);
    }
    return contains(origin.x - margin, origin.y - margin, anchor.size.width + 2 * margin,
                    anchor.size.height + 2 * margin, board);
}

// 1000:4500
Selection Puzzle::find(Point board) const {
    const auto& bodies = simulation_.bodies();
    for (const auto* list : {&simulation_.fixed(), &simulation_.moving()}) {
        for (const auto index : *list) {
            const auto& body = bodies[index];
            if (body.type == belt || body.type == rope_type) {
                continue;
            }
            const auto free = [&](std::size_t other, std::size_t slot) {
                Selection result;
                result.body = other;
                result.anchor = index;
                result.slot = slot;
                return other != no_body && (bodies[other].initial.flags1 & locked_flag) == 0 &&
                               selects(result, board, 0)
                           ? result
                           : Selection{};
            };
            if (body.belt != no_body) {
                const auto found = free(simulation_.belt_of(index), 0);
                if (found.body != no_body) {
                    return found;
                }
            }
            for (std::size_t slot = 0; body.type != pulley && slot < body.ropes.size(); ++slot) {
                const auto found = free(body.ropes[slot], slot);
                if (found.body != no_body) {
                    return found;
                }
            }
            const auto found = free(index, 0);
            if (found.body != no_body) {
                return found;
            }
        }
    }
    return {};
}

void Puzzle::outline(Selection& selection) const {
    const auto& bodies = simulation_.bodies();
    const auto& body = bodies[selection.body];
    const auto& anchor = bodies[selection.anchor];
    const auto origin = image_position(anchor);
    int x = origin.x - view_origin;
    int y = origin.y - view_origin;
    selection.flips_x = selection.flips_y = selection.resizes_x = selection.resizes_y = false;
    if (body.type == belt) {
        const auto width = anchor.initial.belt_width;
        x += anchor.initial.belt_loc.first;
        y += anchor.initial.belt_loc.second;
        selection.size = {width, std::min<std::uint16_t>(
                                     width, anchor.size.height / 2 < width ? 10 : width)};
    } else if (body.type == rope_type) {
        x += anchor.rope_points[selection.slot].x - 8;
        y += anchor.rope_points[selection.slot].y - 4;
        selection.size = {16, 8};
    } else {
        selection.size = body.size;
        selection.resizes_x = (body.initial.flags2 & resizable_x) != 0;
        selection.resizes_y = (body.initial.flags2 & resizable_y) != 0;
        // 1000:4748: is there room for the part once it has turned?
        const auto turns = [&](bool vertically) {
            auto part = body.initial;
            return tim::flip(part, vertically) && !simulation_.overlaps(part, selection.body);
        };
        selection.flips_x = turns(false);
        selection.flips_y = turns(true);
    }
    selection.position = {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
}

// 1DFF:1C1E, then 1000:4830.
void Puzzle::point_at(Point cursor) {
    if (status_ != Status::Editing || held_) {
        selection_ = {};
        return;
    }
    if (selection_.resizing) {
        resize_selected(cursor);
        outline(selection_);
        return;
    }
    const auto board = to_board(cursor);
    if (selection_.body == no_body || !selects(selection_, board, handle_size)) {
        const auto found = find(board);
        if (found.body == no_body) {
            // The handles stay until the next click elsewhere, except around knots.
            if (selection_.body != no_body && simulation_.bodies()[selection_.body].type == rope_type) {
                selection_ = {};
            }
        } else {
            selection_ = found;
        }
    }
    selection_.handle = Handle::None;
    if (selection_.body == no_body) {
        return;
    }
    outline(selection_);
    const int left = selection_.position.x;
    const int top = selection_.position.y;
    const int right = left + selection_.size.width;
    const int bottom = top + selection_.size.height;
    const auto between = [](int value, int from, int to) { return value >= from && value < to; };
    const bool before = between(cursor.x, left - handle_size, left);
    const bool after = cursor.x > right && cursor.x < right + handle_size;
    const bool above = between(cursor.y, top - handle_size, top);
    const bool below = cursor.y > bottom && cursor.y < bottom + handle_size;
    const int middle_x = left + selection_.size.width / 2;
    const int middle_y = top + selection_.size.height / 2;
    const bool beside = between(cursor.y, middle_y - 6, middle_y + 5);
    const bool aligned = between(cursor.x, middle_x - 6, middle_x + 5);
    selection_.handle = before && above                              ? Handle::Recycle
                        : selection_.resizes_x && before && beside   ? Handle::Left
                        : selection_.resizes_x && after && beside    ? Handle::Right
                        : selection_.resizes_y && above && aligned   ? Handle::Top
                        : selection_.resizes_y && below && aligned   ? Handle::Bottom
                        : selection_.flips_x && before && below      ? Handle::FlipX
                        : selection_.flips_y && after && below       ? Handle::FlipY
                        : between(cursor.x, left, right) && between(cursor.y, top, bottom)
                            ? Handle::Take
                            : Handle::None;
}

bool Puzzle::use_handle(Point cursor) {
    point_at(cursor);
    if (selection_.body == no_body) {
        return false;
    }
    if (selection_.resizing) {
        selection_ = {};
        return true;
    }
    switch (selection_.handle) {
    case Handle::Take:
    case Handle::Recycle: {
        const bool recycle = selection_.handle == Handle::Recycle;
        const auto selected = selection_;
        take(selected, to_board(cursor));
        if (recycle) {
            return_to_bin();
        }
        return true;
    }
    case Handle::FlipX:
    case Handle::FlipY:
        flip(selection_.handle == Handle::FlipY);
        point_at(cursor);
        return true;
    case Handle::None:
        selection_ = {};
        return false;
    default:
        selection_.resizing = true;
        return true;
    }
}

// 1DFF:2826: the side follows the cursor by steps of 16 pixels, as far as there is room.
bool Puzzle::resize_selected(Point cursor) {
    const auto index = selection_.body;
    const auto before = simulation_.bodies()[index].initial;
    const auto& type = *find_part_type(before.part_type);
    const bool sideways = selection_.handle == Handle::Left || selection_.handle == Handle::Right;
    const bool from_start = selection_.handle == Handle::Left || selection_.handle == Handle::Top;
    const int origin = sideways ? before.original_pos.first : before.original_pos.second;
    const int length = sideways ? before.size_something2.first : before.size_something2.second;
    const int low = sideways ? type.min_size.width : type.min_size.height;
    const int high = sideways ? type.max_size.width : type.max_size.height;
    const int cell = ((sideways ? cursor.x : cursor.y) & ~(grid - 1)) + view_origin;
    const int end = origin + length;
    int size = std::clamp(from_start ? end - cell : cell + grid - origin, low, high);
    for (; size > 0 && size != length; size += size > length ? -grid : grid) {
        auto part = before;
        const auto start = static_cast<std::int16_t>(from_start ? end - size : origin);
        auto dimensions = before.size_something2;
        if (sideways) {
            dimensions.first = static_cast<std::uint16_t>(size);
            part.original_pos.first = start;
        } else {
            dimensions.second = static_cast<std::uint16_t>(size);
            part.original_pos.second = start;
        }
        tim::resize(part, dimensions);
        if (!simulation_.overlaps(part, index)) {
            simulation_.change(index, part);
            return true;
        }
    }
    return false;
}

bool Puzzle::pick_up(Point cursor) {
    if (status_ != Status::Editing || held_) {
        return false;
    }
    const auto board = to_board(cursor);
    const auto found = find(board);
    if (found.body == no_body) {
        return false;
    }
    take(found, board);
    return true;
}

// 1DFF:2668
void Puzzle::take(const Selection& selected, Point board) {
    selection_ = {};
    const auto index = selected.body;
    const auto& body = simulation_.bodies()[index];
    if (body.type == belt) {
        path_ = {simulation_.bodies()[selected.anchor].belt};
        held_ = body.initial;
        simulation_.remove(index);
        return;
    }
    if (body.type == rope_type) {
        detach_rope(index, selected.anchor);
        return;
    }
    held_ = body.initial;
    grab_ = {static_cast<std::int16_t>(board.x - body.position.x),
             static_cast<std::int16_t>(board.y - body.position.y)};
    if (body.belt != no_body) {
        spare_belt_end_ = body.belt;
        spare_belt_ = simulation_.bodies()[simulation_.belt_of(index)].initial;
    }
    // 1000:51CB: nothing is plugged into a part in hand.
    held_->state1 = socket_state(body.type, held_->state1, false, false);
    keep_ropes(index);
    simulation_.remove(index);
}

// The rope stays tied to the other part and to its pulleys.
void Puzzle::detach_rope(std::size_t rope_index, std::size_t from) {
    const auto& body = simulation_.bodies()[rope_index];
    const auto& tied = body.rope;
    const std::size_t other = tied.ends[0] == from ? 1 : 0;
    path_ = {tied.ends[other]};
    path_slot_ = tied.slots[other];
    path_.insert(path_.end(), tied.pulleys.begin(), tied.pulleys.end());
    if (other == 1) {
        std::reverse(path_.begin() + 1, path_.end());
    }
    held_ = body.initial;
    simulation_.remove(rope_index);
}

void Puzzle::keep_ropes(std::size_t index) {
    for (const auto rope_index : simulation_.bodies()[index].ropes) {
        if (rope_index == no_body) {
            continue;
        }
        const auto& tied = simulation_.bodies()[rope_index].rope;
        spare_ropes_.push_back(
            {simulation_.bodies()[rope_index].initial, tied.ends, tied.slots, tied.pulleys});
        std::ranges::replace(spare_ropes_.back().ends, index, no_body);
        std::ranges::replace(spare_ropes_.back().pulleys, index, no_body);
    }
}

// 1DFF:21EC
void Puzzle::move_held(Point cursor) {
    if (!held_ || holds(belt) || holds(rope_type)) {
        return;
    }
    const auto place = [&](int pointer, int offset, int size, int last) {
        const int corner = pointer - offset;
        if ((held_->flags3.value_or(0) & free_position_flag) == 0) {
            // Division toward minus infinity; the part keeps at least one cell.
            const int cell = (corner & ~(grid - 1)) + view_origin;
            return cell + size <= view_origin ? cell + grid : cell;
        }
        constexpr int margin = 12;
        return std::clamp(corner + view_origin, view_origin + margin - size, view_origin + last);
    };
    held_->original_pos = {
        static_cast<std::int16_t>(place(cursor.x, grab_.x, held_->size.first, 0x235)),
        static_cast<std::int16_t>(place(cursor.y, grab_.y, held_->size.second, 0x165))};
}

std::size_t Puzzle::belt_target(Point cursor) const {
    const auto board = to_board(cursor);
    for (const auto* list : {&simulation_.fixed(), &simulation_.moving()}) {
        for (const auto index : *list) {
            const auto& body = simulation_.bodies()[index];
            if ((body.flags2 & takes_belt_flag) == 0 || body.belt != no_body ||
                std::ranges::find(path_, index) != path_.end() || !is_simulated(body.type) ||
                !contains(body.position.x, body.position.y, body.size.width, body.size.height,
                          board)) {
                continue;
            }
            if (path_.empty() ||
                within_belt_reach(simulation_.bodies()[path_.front()].position, body.position)) {
                return index;
            }
        }
    }
    return no_body;
}

// 1000:45B8
Puzzle::Attachment Puzzle::rope_target(Point cursor) const {
    const auto board = to_board(cursor);
    for (const auto* list : {&simulation_.fixed(), &simulation_.moving()}) {
        for (const auto index : *list) {
            const auto& body = simulation_.bodies()[index];
            if ((body.flags2 & takes_rope_flag) == 0 || !is_simulated(body.type) ||
                std::ranges::find(path_, index) != path_.end() ||
                (path_.empty() && body.type == pulley) ||
                !contains(body.position.x, body.position.y, body.size.width, body.size.height,
                          board)) {
                continue;
            }
            const auto distance = [&](std::size_t slot) {
                return std::abs(board.x - body.position.x - body.rope_points[slot].x);
            };
            const std::size_t slot =
                (body.flags2 & two_ropes_flag) == 0 || distance(0) < distance(1) ? 0 : 1;
            if (body.ropes[slot] == no_body) {
                return {index, slot};
            }
        }
    }
    return {};
}

bool Puzzle::can_drop(Point cursor) const {
    if (!held_ || status_ != Status::Editing) {
        return false;
    }
    if (holds(rope_type)) {
        return rope_target(cursor).body != no_body;
    }
    return holds(belt) ? belt_target(cursor) != no_body : !simulation_.overlaps(*held_);
}

std::optional<Selection> Puzzle::held_outline() const {
    if (!held_ || holds(belt) || holds(rope_type)) {
        return std::nullopt;
    }
    const auto body = simulation_.preview(*held_);
    const auto origin = image_position(body);
    Selection result;
    result.position = {static_cast<std::int16_t>(origin.x - view_origin),
                       static_cast<std::int16_t>(origin.y - view_origin)};
    result.size = body.size;
    // 1000:4748: whether there is room does not matter here.
    result.resizes_x = (held_->flags2 & resizable_x) != 0;
    result.resizes_y = (held_->flags2 & resizable_y) != 0;
    result.flips_x = (held_->flags1 & flip_x_allowed) != 0;
    result.flips_y = (held_->flags1 & flip_y_allowed) != 0;
    return result;
}

bool Puzzle::drop(Point cursor) {
    move_held(cursor);
    if (!can_drop(cursor)) {
        return false;
    }
    if (holds(belt) && path_.empty()) {
        path_ = {belt_target(cursor)};
        return true;
    }
    // 1000:578C
    held_->flags1 = static_cast<std::uint16_t>(
        (held_->flags1 & ~in_bin_flag) |
        ((held_->flags1 & fixed_flag) != 0 ? placed_fixed : placed_moving));
    if (holds(rope_type)) {
        drop_rope(rope_target(cursor));
        return true;
    }
    if (holds(belt)) {
        simulation_.add_belt(*held_, path_.front(), belt_target(cursor));
        path_.clear();
    } else {
        const auto index = simulation_.add(*held_);
        simulation_.plug_in(index);
        if (spare_belt_) {
            if (within_belt_reach(position_of(*held_),
                                  simulation_.bodies()[spare_belt_end_].position)) {
                simulation_.add_belt(*spare_belt_, spare_belt_end_, index);
            } else {
                add_to_bin(*std::move(spare_belt_));
            }
            spare_belt_.reset();
        }
        for (auto& spare : spare_ropes_) {
            std::ranges::replace(spare.ends, no_body, index);
            std::ranges::replace(spare.pulleys, no_body, index);
            if (simulation_.add_rope(spare.part, spare.ends, spare.slots,
                                     std::move(spare.pulleys)) == no_body) {
                add_to_bin(std::move(spare.part));
            }
        }
        spare_ropes_.clear();
    }
    held_.reset();
    return true;
}

// 1DFF:1F90
void Puzzle::drop_rope(Attachment target) {
    if (path_.empty()) {
        path_slot_ = target.slot;
    }
    if (path_.empty() || simulation_.bodies()[target.body].type == pulley) {
        path_.push_back(target.body);
        return;
    }
    simulation_.add_rope(*held_, {path_.front(), target.body}, {path_slot_, target.slot},
                         {path_.begin() + 1, path_.end()});
    path_.clear();
    held_.reset();
}

void Puzzle::return_to_bin() {
    for (auto* part : {&held_, &spare_belt_}) {
        if (*part) {
            add_to_bin(*std::move(*part));
            part->reset();
        }
    }
    // 1000:5482: without one of its pulleys, a rope stays in place.
    for (auto& spare : spare_ropes_) {
        if (std::ranges::find(spare.ends, no_body) == spare.ends.end()) {
            std::erase(spare.pulleys, no_body);
            simulation_.add_rope(spare.part, spare.ends, spare.slots, std::move(spare.pulleys));
        } else {
            add_to_bin(std::move(spare.part));
        }
    }
    spare_ropes_.clear();
    path_.clear();
}

bool Puzzle::flip_held(bool vertically) {
    return held_ && tim::flip(*held_, vertically);
}

bool Puzzle::flip(bool vertically) {
    if (held_) {
        return flip_held(vertically);
    }
    if (selection_.body == no_body || selection_.resizing ||
        !(vertically ? selection_.flips_y : selection_.flips_x)) {
        return false;
    }
    auto part = simulation_.bodies()[selection_.body].initial;
    tim::flip(part, vertically);
    simulation_.change(selection_.body, part);
    return true;
}

bool Puzzle::resize_held(int columns, int rows) {
    return held_ && tim::resize(*held_, columns, rows);
}

bool Puzzle::resize(int columns, int rows) {
    if (held_) {
        return resize_held(columns, rows);
    }
    if (selection_.body == no_body || selection_.resizing) {
        return false;
    }
    auto part = simulation_.bodies()[selection_.body].initial;
    if (part.part_type == belt || part.part_type == rope_type ||
        !tim::resize(part, columns, rows) || simulation_.overlaps(part, selection_.body)) {
        return false;
    }
    simulation_.change(selection_.body, part);
    outline(selection_);
    return true;
}

void Puzzle::clear() {
    if (status_ != Status::Editing) {
        stop();
    }
    return_to_bin();
    const auto free = [this]() -> std::size_t {
        for (const auto* list : {&simulation_.fixed(), &simulation_.moving()}) {
            for (const auto index : *list) {
                if ((simulation_.bodies()[index].initial.flags1 & locked_flag) == 0) {
                    return index;
                }
            }
        }
        return no_body;
    };
    for (auto index = free(); index != no_body; index = free()) {
        const auto type = simulation_.bodies()[index].type;
        if (type == belt || type == rope_type) {
            add_to_bin(simulation_.bodies()[index].initial);
            simulation_.remove(index);
        } else {
            Selection selected;
            selected.body = selected.anchor = index;
            take(selected, simulation_.bodies()[index].position);
            return_to_bin();
        }
    }
}

void Puzzle::set_gravity(std::int16_t value) {
    if (freeform_) {
        simulation_.set_gravity(value);
    }
}

void Puzzle::set_air_pressure(std::int16_t value) {
    if (freeform_) {
        simulation_.set_air_pressure(value);
    }
}

bool Puzzle::run() {
    if (status_ != Status::Editing || held_) {
        return false;
    }
    selection_ = {};
    simulation_.reset();
    goal_.reset();
    status_ = Status::Running;
    return true;
}

void Puzzle::stop() {
    simulation_.reset();
    status_ = Status::Editing;
}

void Puzzle::step() {
    if (status_ == Status::Running) {
        simulation_.step();
        const bool gun_in_bin = std::ranges::find(bin_, gun, &Part::part_type) != bin_.end();
        if (goal_known_ && goal_.reached(simulation_, gun_in_bin)) {
            status_ = Status::Solved;
        }
    }
}

} // namespace tim
