#pragma once

#include "core/level.h"
#include "part_table.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace tim {

// Simulation of the DOS 1.0 machine, one step per original game tick. All values
// use the original 16-bit arithmetic; the comments give the addresses of the
// routines it reproduces.

// Angles are 1/65536 of a turn. 0 is the normal of a floor, 0x4000 of a left wall.
using Angle = std::int16_t;

Angle direction(std::int16_t x, std::int16_t y) noexcept; // 3D29:0006
std::int16_t cosine(Angle angle) noexcept;                // 3A04:043B, 0x4000 is 1.0
std::int16_t sine(Angle angle) noexcept;                  // 3A04:0416

struct Point {
    std::int16_t x = 0;
    std::int16_t y = 0;

    bool operator==(const Point&) const = default;
};

struct OutlinePoint {
    std::uint8_t x = 0;
    std::uint8_t y = 0;
    Angle normal = 0; // Of the edge from this point to the next one.
};

// Numbers of the sounds in TIM.SX.
enum class Sound : std::uint16_t {
    silence = 0, // Cuts all the effects.
    conveyor = 1, // Lasting sounds: conveyor, monkey, fan and motor.
    monkey = 2,
    spring = 3,
    cannon = 6,
    cat = 7,
    explosion = 8,
    fan = 9,
    glass = 10,
    shot = 11,
    motor = 12,
    mouse = 13,
    pop = 14,
    rocket = 15,
    scissors = 16,
    click = 17,
    creak = 18,
    solved = 19,
    bounce = 20
};
inline constexpr std::array lasting_sounds{Sound::conveyor, Sound::monkey, Sound::fan,
                                           Sound::motor};

inline constexpr std::size_t no_body = static_cast<std::size_t>(-1);

struct Contact {
    std::size_t body = no_body;
    bool left = false;  // The edge extends under the left part of the body,
    bool right = false; // under its right part, or both.
    Angle normal = 0;
    int edge = 0;
};

// State of a rope, a part of type 10. It goes from one part to another, through
// any number of pulleys; its two ends are the parts between a tied part and the
// first pulley, or the same single line when there is none.
struct Rope {
    std::array<std::size_t, 2> ends{no_body, no_body};
    std::array<std::size_t, 2> slots{};  // Attachment used on each part, 0 or 1.
    std::vector<std::size_t> pulleys;    // From the first part to the second one.
    std::array<Point, 2> points;         // Where it is tied, after the last step.
    std::array<std::int16_t, 2> lengths{}; // Free length of each end.
    std::int16_t slack = 0;              // Pulls that only stretch the rope again.
};

struct Body {
    Part initial; // State restored by reset().
    bool moving = false;

    std::uint16_t type = 0;
    std::uint16_t flags1 = 0;
    std::uint16_t flags2 = 0;
    std::uint16_t flags3 = 0;
    std::int16_t state = 0;    // Image shown.
    std::int16_t activity = 0; // "state2" in levels: running, triggered...
    std::int16_t counter = 0;
    std::int16_t heat = 0; // Of a fuse under the light; also other delays.
    std::int16_t previous_state = 0; // At the end of the previous step,
    std::int16_t older_state = 0;    // and of the one before.
    std::int32_t energy = 0;         // Compared when several parts push the same one.
    Point position;
    Point previous; // Position at the end of the previous step,
    Point older;    // and of the one before.
    Point velocity; // 1/512 pixel per step.
    std::int32_t fine_x = 0;
    std::int32_t fine_y = 0;
    PartSize size;
    Contact contact;
    std::size_t belt = no_body; // Part at the other end of the belt.
    std::array<std::size_t, 2> ends{no_body, no_body}; // Belts only: what they join.
    std::array<std::size_t, 2> ropes{no_body, no_body}; // By attachment; first one for pulleys.
    std::array<Point, 2> rope_points; // From the position of the part.
    Rope rope;                        // Ropes only.
    Rope tied;                        // The same before it was cut.
    // Parts with sockets: what is plugged in. Parts with a plug: the first one is
    // the part that feeds it.
    std::array<std::size_t, 2> plugs{no_body, no_body};
    std::array<std::size_t, 4> gears{no_body, no_body, no_body, no_body}; // Next to a gear.
    std::size_t focus = no_body; // Magnifiers only: the fuse under the light.
    bool temporary = false;      // Made by the machine itself, until the next reset.
    std::int16_t mass = 0;            // With the content, for buckets.
    std::vector<std::size_t> load;    // Buckets only: the parts inside.
    PartSize first_size;              // Of the initial state: mirrors turn around it.
    std::vector<OutlinePoint> outline;
    std::size_t edges = 0; // Those that can be touched, from the first one.

    // The part as it should be drawn now.
    Part drawn() const;
};

class Simulation {
public:
    Simulation(std::int16_t gravity, std::int16_t air_pressure);
    explicit Simulation(const Level& level); // Everything except the parts bin.

    // Returns the index of the new body, which never changes. Throws FormatError
    // for an unknown type.
    std::size_t add(const Part& part);
    // Neither part may already have a belt.
    std::size_t add_belt(const Part& part, std::size_t first, std::size_t second);
    // The belt attached to a part, or no_body.
    std::size_t belt_of(std::size_t body) const;
    // Returns no_body if the attachments are not free.
    std::size_t add_rope(const Part& part, std::array<std::size_t, 2> ends,
                         std::array<std::size_t, 2> slots, std::vector<std::size_t> pulleys);
    // Removing a part removes the belt and the ropes attached to it too.
    void remove(std::size_t body);
    // Gives a part another image, size or position; its belt and its ropes follow.
    void change(std::size_t body, const Part& part);
    // 1000:50A6. Plugs a fan or a motor into the nearest free socket, if any.
    bool plug_in(std::size_t body);

    void reset();
    void step();

    // Of the level, or of the sliders of the control panel.
    std::int16_t gravity() const noexcept { return gravity_; }
    std::int16_t air_pressure() const noexcept { return air_pressure_; }
    void set_gravity(std::int16_t value) noexcept { gravity_ = value; }
    // A part as it would be on the board.
    Body preview(const Part& part) const;
    void set_air_pressure(std::int16_t value) noexcept { air_pressure_ = value; }

    // Sounds started by the last step, and those to keep playing until the next one.
    const std::vector<Sound>& sounds() const noexcept { return sounds_; }
    const std::vector<Sound>& lasting() const noexcept { return lasting_; }

    // Running adds temporary bodies at the end.
    const std::deque<Body>& bodies() const noexcept { return bodies_; }
    // Same order as the original lists: fixed parts, then moving ones.
    const std::vector<std::size_t>& fixed() const noexcept { return fixed_; }
    const std::vector<std::size_t>& moving() const noexcept { return moving_; }
    unsigned long long steps() const noexcept { return steps_; }

    // 1000:3E23. True when there is no room for this new part.
    bool overlaps(const Part& part) const;
    // The same if this part of the machine became that one.
    bool overlaps(const Part& part, std::size_t instead_of) const;

private:
    struct Sweep;

    // A part found around another one.
    struct Neighbor {
        std::size_t body = no_body;
        std::int16_t distance = 0; // Along x, negative on the left.
    };
    enum : unsigned { among_moving = 1, among_fixed = 2, among_all = 3 };

    void reset_body(Body& body) const;
    void insert(std::size_t index);
    Body& spawn(std::uint16_t type, Point position);
    void restore_ropes();
    void link_gears();
    void read_plugs(const Level& level);
    void plug(std::size_t body, std::size_t source, std::size_t socket);
    void unplug(std::size_t index);
    void update_sockets(Body& body);
    std::vector<Neighbor> around(const Body& body, unsigned lists, int left, int right, int top,
                                 int bottom) const;
    std::vector<std::size_t> inside(const Body& body, unsigned lists, int left, int right, int top,
                                    int bottom) const;
    bool blocked(const Body& body, std::size_t except = no_body) const;
    Body* driven_by(const Body& body);
    bool in_bucket(const Body& bucket, const Body& other) const;
    void join(std::size_t belt, std::size_t first, std::size_t second);
    bool tie(std::size_t rope, std::array<std::size_t, 2> ends, std::array<std::size_t, 2> slots,
             std::vector<std::size_t> pulleys);
    void turn_pulleys(const Rope& rope);
    void read_ropes(const Level& level);
    void refresh_rope(Rope& rope) const;
    Point rope_end(const Rope& rope, std::size_t end) const;
    Point rope_neighbor(const Rope& rope, std::size_t end) const;
    std::int16_t rope_distance(const Rope& rope, std::size_t end) const;
    unsigned pull_direction(const Rope& rope, std::size_t end, bool down) const;
    bool hold_by_rope(std::size_t index);
    bool pull_part(std::size_t source, std::size_t index, std::size_t slot, unsigned flags,
                   std::int32_t energy, int depth);
    bool pull_ropes(std::size_t source, std::size_t index, unsigned test, std::int32_t energy,
                    int depth);
    void update(std::size_t index);
    void move_and_collide(std::size_t index);
    void cut_ropes(const Body& blades);
    void release_rope(std::size_t balloon);
    void feed(const Body& source);
    void blow(Body& body, std::int16_t force, std::int16_t distance) const;
    void burn(const Body& flame, int left, int right, int top, int bottom);
    void play(Sound sound);
    void keep_playing(Sound sound, bool starts = false);
    void shake_cage(Body& cage);
    void break_bowl(Body& bowl);
    void startle(Body& body);
    void toggle_switch(Body& body);
    void explode(Body& dynamite);
    void add_explosion(Point position);
    void blast(const Body& center);
    void break_wall(std::size_t index, const Body& center);
    void spring_out(const Body& box);
    void turn_gear(std::size_t index);
    bool drive(const Body& source, std::size_t index, bool same_way, bool jammed);
    void advance_gear(std::size_t index, bool jammed);
    void push_from_gear(Body& body, const Body& gear) const;
    void update_cat(Body& body);
    void update_mouse(Body& body);
    void update_magnifier(Body& body);
    void update_monkey(Body& body);
    void update_jack(Body& body);
    void fill_bucket(std::size_t index);
    void carry_load(std::size_t index);
    void update_glove(Body& glove);
    void update_seesaw(std::size_t index);
    void throw_from_seesaw(std::size_t seesaw, std::size_t index);
    bool push_seesaw(Body& body, std::size_t seesaw);
    void nudge(const Body& seesaw, bool right, bool below);
    bool add_impulse(const Body& source, std::size_t target);
    void move(Body& body) const;
    void accelerate(Body& body) const;
    void clamp_velocity(Body& body) const;
    void align(Body& body, bool horizontally) const;
    void collide(std::size_t index);
    bool collide_edges(std::size_t index, std::size_t other, Sweep& sweep);
    bool collide_corners(std::size_t index, std::size_t other, Sweep& sweep);
    void touch(std::size_t index, std::size_t other, Angle normal, int edge);
    bool keeps_sliding(Angle normal, const Contact& before) const;
    bool react(std::size_t index);
    void bounce(Body& body) const;
    void slide(Body& body) const;
    void exchange(Body& first, Body& second) const;
    std::int16_t acceleration(const Body& body) const;

    std::int16_t gravity_;
    std::int16_t air_pressure_;
    std::deque<Body> bodies_; // References stay valid when parts are added.
    std::vector<std::size_t> fixed_;
    std::vector<std::size_t> moving_;

    struct Impulse {
        std::size_t target = no_body;
        std::int32_t energy = 0;
    };
    std::vector<Impulse> impulses_; // Strongest first; handled by the next step.
    std::vector<Sound> sounds_;
    std::vector<Sound> lasting_;
    unsigned long long steps_ = 0;
};

// False for the parts whose behaviour is still missing: they are drawn, but
// nothing collides with them.
bool is_simulated(std::uint16_t type) noexcept;

// 1000:4E65: both sides of a belt, in board coordinates.
struct BeltLine {
    Point from;
    Point to;
};
std::array<BeltLine, 2> belt_lines(const Body& first, const Body& second) noexcept;

// 24DE:1DCF: the lines of a rope, in board coordinates. `sag` is how far below
// the middle of the line its control point hangs.
struct RopeLine {
    Point from;
    Point to;
    std::int16_t sag = 0;
};
std::vector<RopeLine> rope_lines(const Simulation& simulation, std::size_t rope);

// 1000:4F7F: entry (0) and exit (1) of a rope on a pulley, in board coordinates.
Point pulley_point(const Body& pulley, std::size_t side) noexcept;

// 1000:5BE4: the top left corner of the image of a part, in board coordinates.
Point image_position(const Body& body) noexcept;

// Where fire or light reaches a part that burns, in board coordinates.
Point fuse_position(const Body& body) noexcept;

// Goals of the puzzles, tested after each step.
class Goal {
public:
    explicit Goal(int level) noexcept : level_(level) {}

    static bool is_known(int level) noexcept;
    // The parts bin still matters for puzzles that need every gun to have fired.
    bool reached(const Simulation& simulation, bool gun_in_bin = false);
    void reset() noexcept {
        delay_ = 0;
        seen_ = {};
    }

private:
    int level_;
    int delay_ = 0;
    int elapsed_ = 0; // In all the runs since the level was opened.
    std::array<bool, 10> seen_{};
};

} // namespace tim
