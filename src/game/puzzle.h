#pragma once

#include "simulation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace tim {

// Part of the screen used by the board; column 8 is position 0.
inline constexpr int board_left = 8;
inline constexpr int board_top = 8;
inline constexpr int board_width = 560;
inline constexpr int board_height = 352;

// Around the part under the cursor (1000:4830).
enum class Handle { None, Take, Recycle, FlipX, FlipY, Left, Right, Top, Bottom };

// Part of the player that the cursor points at, with its handles.
struct Selection {
    std::size_t body = no_body;   // A belt or a rope can be selected too: then,
    std::size_t anchor = no_body; // the part where it is held,
    std::size_t slot = 0;         // and its attachment.
    Handle handle = Handle::None;
    bool resizing = false; // One side follows the cursor, until the next click.
    // Handles that it has: those for which there is no room are missing.
    bool flips_x = false;
    bool flips_y = false;
    bool resizes_x = false;
    bool resizes_y = false;
    // What is outlined, in screen coordinates.
    Point position;
    PartSize size;
};

// One puzzle being solved, or one freeform machine: the board, the parts bin, and
// the part in hand. All points are screen coordinates, as in the original.
class Puzzle {
public:
    enum class Status { Editing, Running, Solved };

    // `number` selects the goal: 1 for L1.LEV.
    Puzzle(const Level& level, int number);
    // The parts bin never empties, and there is no goal.
    Puzzle(const Level& machine, const std::vector<std::uint16_t>& bin_types);

    bool freeform() const noexcept { return freeform_; }

    // Types present in the level whose behaviour is not simulated.
    const std::vector<std::uint16_t>& missing_types() const noexcept { return missing_types_; }
    // True when the level behaves as designed and its goal can be reached.
    bool is_complete() const noexcept;

    Status status() const noexcept { return status_; }
    const Simulation& simulation() const noexcept { return simulation_; }
    const std::vector<Part>& bin() const noexcept { return bin_; }
    const std::optional<Part>& held() const noexcept { return held_; }
    // What the belt or the rope in hand already goes through: the part where it
    // starts, then the pulleys.
    const std::vector<std::size_t>& path() const noexcept { return path_; }
    // Attachment used on the first part by the rope in hand.
    std::size_t path_slot() const noexcept { return path_slot_; }

    // Nothing is selected while a part is in hand.
    const Selection& selection() const noexcept { return selection_; }
    // The same for the part in hand, unless it is a belt or a rope.
    std::optional<Selection> held_outline() const;
    // Looks for a part under the cursor, or resizes the one being resized.
    void point_at(Point cursor);
    // Uses the handle under the cursor. False when there is nothing to do there.
    bool use_handle(Point cursor);
    void deselect() { selection_ = {}; }
    // Puts all the parts of the player back in the bin (1000:57E6).
    void clear();
    // Freeform machines only.
    void set_gravity(std::int16_t value);
    void set_air_pressure(std::int16_t value);

    // The following do nothing, and return false, when they are not possible.
    bool take_from_bin(std::size_t index);
    // Takes the part of the player under the cursor, or detaches a belt or a rope.
    bool pick_up(Point cursor);
    void move_held(Point cursor);
    bool can_drop(Point cursor) const;
    // Places the part in hand, or attaches the belt or the rope in hand to a part.
    bool drop(Point cursor);
    void return_to_bin();
    bool flip_held(bool vertically);
    // Turns the part in hand, or the selected one when there is room.
    bool flip(bool vertically);
    bool resize(int columns, int rows);
    // In steps of 16 pixels.
    bool resize_held(int columns, int rows);

    bool run();
    void stop();
    void step(); // One tick of the original.

private:
    struct Attachment {
        std::size_t body = no_body;
        std::size_t slot = 0;
    };
    struct SpareRope {
        Part part;
        std::array<std::size_t, 2> ends{}; // no_body for the held part,
        std::array<std::size_t, 2> slots{};
        std::vector<std::size_t> pulleys; // here too.
    };

    bool holds(std::uint16_t type) const noexcept;
    std::size_t belt_target(Point cursor) const;
    Attachment rope_target(Point cursor) const;
    Selection find(Point board) const;
    bool selects(const Selection& candidate, Point board, int margin) const;
    void outline(Selection& selection) const;
    void take(const Selection& selection, Point board);
    void detach_rope(std::size_t rope, std::size_t from);
    bool resize_selected(Point cursor);
    void read(const Level& level);
    void keep_ropes(std::size_t index);
    void drop_rope(Attachment target);
    void add_to_bin(Part part);

    Simulation simulation_;
    Goal goal_;
    bool goal_known_;
    Status status_ = Status::Editing;
    std::vector<Part> bin_;
    std::vector<std::uint16_t> missing_types_;

    bool freeform_ = false;
    Selection selection_;

    std::optional<Part> held_;
    Point grab_; // From the top left corner of the held part to the cursor.
    std::vector<std::size_t> path_;
    std::size_t path_slot_ = 0;
    // Belt of the held part, attached again when the part is dropped near enough.
    std::optional<Part> spare_belt_;
    std::size_t spare_belt_end_ = no_body;
    std::vector<SpareRope> spare_ropes_; // Ropes of the held part, idem.
};

} // namespace tim
