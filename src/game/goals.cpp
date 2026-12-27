#include "simulation_detail.h"

#include <algorithm>
#include <array>

namespace tim {

using namespace detail;

namespace {

constexpr std::uint16_t locked_flag = 0x8000; // flags1: the player cannot move it.

// Parts removed while running stay in the lists, as in the original.
class Parts {
public:
    Parts(const Simulation& simulation, const std::vector<std::size_t>& list)
        : bodies_(simulation.bodies()), list_(list) {}

    // True when there is none.
    template <typename Test> bool all(std::uint16_t type, const Test& test) const {
        return std::ranges::all_of(list_, [&](std::size_t index) {
            return bodies_[index].type != type || test(bodies_[index]);
        });
    }
    template <typename Test> bool any(std::uint16_t type, const Test& test) const {
        return !all(type, [&](const Body& body) { return !test(body); });
    }
    const Body* first(std::uint16_t type) const {
        const auto found = std::ranges::find_if(
            list_, [&](std::size_t index) { return bodies_[index].type == type; });
        return found == list_.end() ? nullptr : &bodies_[*found];
    }
    const Body* last(std::uint16_t type) const {
        const Body* found = nullptr;
        for (const auto index : list_) {
            if (bodies_[index].type == type) {
                found = &bodies_[index];
            }
        }
        return found;
    }
    int count(std::uint16_t type) const {
        return static_cast<int>(std::ranges::count_if(
            list_, [&](std::size_t index) { return bodies_[index].type == type; }));
    }

private:
    const std::deque<Body>& bodies_;
    const std::vector<std::size_t>& list_;
};

// Both limits are included.
bool x_within(const Body& body, int low, int high) {
    return body.position.x >= low && body.position.x <= high;
}

bool y_within(const Body& body, int low, int high) {
    return body.position.y >= low && body.position.y <= high;
}

bool is_removed(const Body& body) {
    return (body.flags2 & removed_flag) != 0;
}

bool is_broken_bowl(const Body& bowl) {
    return bowl.state > 10;
}

bool in_a_bucket(const Body& body) {
    return (body.flags3 & pushing_flag) != 0;
}

} // namespace

bool Goal::is_known(int level) noexcept {
    return level >= 1 && level <= 87;
}

bool Goal::reached(const Simulation& simulation, bool gun_in_bin) {
    const Parts fixed(simulation, simulation.fixed());
    const Parts moving(simulation, simulation.moving());
    // Conditions that must hold for some steps.
    const auto lasts = [this](bool condition, int steps) {
        delay_ = condition ? delay_ + 1 : 0;
        return delay_ >= steps;
    };
    const auto ran_for = [&simulation](unsigned long long steps) {
        return simulation.steps() > steps;
    };
    ++elapsed_;

    switch (level_) {
    case 1: { // 1000:151B
        const auto* ball = moving.first(basketball);
        return ball != nullptr && x_within(*ball, 425, 473) && y_within(*ball, 137, 151);
    }
    case 2: // 1000:1476
        return moving.all(bowling_ball, [](const Body& body) { return body.position.y == 264; });
    case 3:
    case 8:
    case 27:
    case 30:
    case 33:
    case 45:
    case 50:
    case 62: // 1000:15FA
        return moving.all(balloon, [](const Body& body) {
            return (body.flags1 & locked_flag) == 0 || is_removed(body);
        });
    case 4: // 1000:1CC4
        return moving.any(bowling_ball, [](const Body& body) { return body.position.y > 368; });
    case 5: // 1000:1CEA
        return moving.any(baseball, [](const Body& body) {
            return x_within(body, 24, 243) && body.position.y == 249;
        });
    case 6:
    case 58: // 1000:1D1D
        return lasts(fixed.all(mouse_cage, [](const Body& body) { return body.activity != 0; }), 5);
    case 7:
    case 51:
    case 65: // 1000:1D5E
        return fixed.all(fish_bowl, is_broken_bowl);
    case 9: // 1000:1D8C
        return moving.all(bucket, [](const Body& body) { return body.position.y == 248; });
    case 10:
    case 32: // 1000:1846
        return !gun_in_bin && fixed.all(gun, [](const Body& body) { return body.state >= 6; });
    case 11: // 1000:1DBB
        return fixed.count(fan) == 3 &&
               fixed.all(fan, [](const Body& body) { return body.activity != 0; });
    case 12: // 1000:1DF1
        return moving.any(tennis_ball, [](const Body& body) {
            return body.position.x > 339 && body.position.y == 313;
        });
    case 13: // 1000:1E1E: the count never goes back to zero.
        if (fixed.all(gear, [](const Body& body) { return body.state != body.older_state; })) {
            ++delay_;
        }
        return delay_ > 12;
    case 14:
    case 15:
    case 64:
    case 73: // 1000:1907
        return fixed.all(cannon, [](const Body& body) { return body.state == 11; });
    case 16:
    case 56:
    case 83: // 1000:1A49
        return moving.all(candle, [](const Body& body) { return body.state != 0; });
    case 17: { // 1000:1E59
        const auto none_left = [&](std::uint16_t type) {
            return fixed.all(type, is_removed) && moving.all(type, is_removed);
        };
        return fixed.all(detonator, [](const Body& body) { return body.state == 2; }) &&
               none_left(explosion) && none_left(dynamite);
    }
    case 18: // 1000:1EB9
        return moving.any(mouse, [](const Body& body) {
            return body.position.x > 408 && body.position.y == 269;
        });
    case 19:
    case 48: { // 1000:1B89: it is won as well when they stop.
        const bool pedalling =
            fixed.all(monkey, [](const Body& body) { return body.state >= 1 && body.state <= 4; });
        if (pedalling) {
            ++delay_;
        }
        return delay_ > 12 || (!pedalling && delay_ != 0);
    }
    case 20: { // 1000:14AD tests only the lightest part.
        if (simulation.moving().empty()) {
            return false;
        }
        const auto position = simulation.bodies()[simulation.moving().front()].position;
        return position.x > 480 && position.y == 200;
    }
    case 21: { // 1000:14CC
        const auto* body = moving.first(cat);
        return body != nullptr && body->position.y > 300;
    }
    case 22: { // 1000:14EE
        int whole = 0;
        for (const auto index : simulation.moving()) {
            const auto& body = simulation.bodies()[index];
            whole += body.type == balloon && body.state == 0 ? 1 : 0;
        }
        return whole < 2;
    }
    case 23: // 1000:16A6
        return moving.all(baseball,
                          [](const Body& body) {
                              return x_within(body, 488, 528) && body.position.y >= 272;
                          }) &&
               moving.all(tennis_ball, [](const Body& body) {
                   return body.position.x < 488 && body.position.y >= 272;
               });
    case 24: // 1000:1935
        return ran_for(20) && moving.all(balloon, [](const Body& body) {
            return body.state == 0 && body.position == body.older;
        });
    case 25: // 1000:17DB
        return moving.all(balloon, [](const Body& body) {
            return body.initial.original_pos.first <= 300 || (body.flags1 & locked_flag) == 0 || is_removed(body);
        });
    case 26: // 1000:16FB
        return moving.any(bowling_ball, [](const Body& body) {
            return body.initial.original_pos.second > 100 && body.position.y - body.initial.original_pos.second == 64;
        });
    case 28: // 1000:2065
        return std::ranges::all_of(std::array{57, 105, 153, 201, 249, 297}, [&](int height) {
            return moving.any(baseball,
                              [&](const Body& body) { return body.position.y == height; });
        });
    case 29: // 1000:2010
        return moving.all(baseball, [](const Body& body) { return body.position.y >= 368; });
    case 31: // 1000:1FA6
        return moving.all(basketball, [](const Body& body) {
            return x_within(body, 342, 442) && body.position.y >= 218;
        });
    case 34: // 1000:18D9
        return fixed.all(jack_in_the_box, [](const Body& body) { return body.state == 18; });
    case 35: // 1000:242C
        return moving.any(bowling_ball, [](const Body& body) {
            return x_within(body, 470, 508) && y_within(body, 198, 208);
        });
    case 36: // 1000:20FA: the cat must never have moved.
        if (moving.any(cat, [](const Body& body) { return body.state != 0; })) {
            seen_[0] = true;
        }
        return !seen_[0] && fixed.all(gun, [](const Body& body) { return body.state >= 6; }) &&
               !fixed.any(fish_bowl, is_broken_bowl) && moving.all(bullet, is_removed);
    case 37: // 1000:2260
        return moving.any(mouse, [](const Body& body) {
            return x_within(body, 32, 120) && body.position.y > 288;
        });
    case 38: // 1000:19AC
        return moving.any(bowling_ball, [](const Body& body) {
            return x_within(body, 328, 360) && body.position.y == 232;
        });
    case 39: // 1000:1753
        return moving.count(cannonball) > 0 && moving.all(cannonball, in_a_bucket) &&
               moving.all(bird_cage, [](const Body& body) { return body.position.y == 248; }) &&
               moving.all(cat, [](const Body& body) { return body.position.x == 425; });
    case 40: // 1000:23EF
        return moving.all(basketball, [](const Body& body) {
            return x_within(body, 246, 332) && body.position.y == 232;
        });
    case 41: // 1000:1819
        return moving.any(cat, [](const Body& body) {
            return body.position.x > 441 && body.position.y == 287;
        });
    case 42:
    case 75: // 1000:1F25
        return fixed.all(dynamite, is_removed) && moving.all(dynamite, is_removed) &&
               fixed.all(explosion, is_removed) && moving.all(explosion, is_removed);
    case 43: // 1000:172D
        return moving.any(bucket, [](const Body& body) { return body.position.y == 280; });
    case 44: // 1000:19E0
        return moving.any(tennis_ball, [](const Body& body) {
            return body.position.x > 279 && body.position.y > 90;
        });
    case 46: // 1000:1888
        return !fixed.any(fish_bowl, is_broken_bowl) &&
               moving.all(cannonball, [](const Body& body) { return body.position.y >= 368; });
    case 47: // 1000:1AB0
        return moving.any(bucket,
                          [](const Body& body) {
                              return body.position.y == 280 && body.position.x < 117;
                          }) &&
               moving.any(bucket, [](const Body& body) {
                   return body.position.y == 280 && body.position.x > 407;
               });
    case 49: // 1000:23A4
        return moving.all(baseball,
                          [](const Body& body) {
                              return body.position.x <= 74 && body.position.y >= 292;
                          }) &&
               moving.all(tennis_ball, [](const Body& body) {
                   return body.position.x >= 454 && body.position.y >= 292;
               });
    case 52: // 1000:1B63
        return moving.any(bird_cage, [](const Body& body) { return body.position.y == 264; });
    case 53:
    case 54:
    case 63:
    case 67:
    case 87: // 1000:17AD
        return moving.all(rocket, [](const Body& body) { return body.position.y <= -48; });
    case 55: // 1000:197E
        return fixed.all(glove, [](const Body& body) { return body.state == 9; });
    case 57:
    case 74: // 1000:1F77
        return moving.all(mouse, [](const Body& body) { return body.position.y >= 368; });
    case 59: // 1000:2351
        return moving.any(cannonball, in_a_bucket) && moving.all(bucket, [](const Body& body) {
            return x_within(body, 208, 238) && body.position.y == 296;
        });
    case 60: // 1000:2231
        return moving.all(cat, [](const Body& body) { return body.position.y >= 200; });
    case 61: // 1000:203F
        return moving.any(bird_cage, [](const Body& body) { return body.position.y == 248; });
    case 66: // 1000:1FE3
        return moving.any(baseball, [](const Body& body) {
            return body.initial.original_pos.first == 537 && body.position.y > 63;
        });
    case 68: { // 1000:22D8
        const auto* runner = moving.last(mouse);
        const auto* cage = moving.last(bird_cage);
        return runner != nullptr && cage != nullptr &&
               moving.all(bird_cage, [](const Body& body) { return body.position.y == 264; }) &&
               runner->position.x > cage->position.x && runner->position.x < cage->position.x + 50;
    }
    case 69: // 1000:1B2F
        return fixed.all(lamp, [](const Body& body) { return body.state != 0 && body.state != 2; });
    case 70: // 1000:1AF7: all the runs since the level was opened count.
        return elapsed_ >= 308 && !fixed.any(fish_bowl, is_broken_bowl);
    case 71: // 1000:1A0C
        return moving.all(baseball, [](const Body& body) {
            return x_within(body, 360, 378) && body.position.y >= 193;
        });
    case 72: // 1000:2322
        return moving.all(baseball, in_a_bucket);
    case 76: // 1000:1EE6
        return ran_for(130) && moving.all(balloon, [](const Body& body) {
            return (body.flags1 & locked_flag) == 0 || body.state == 0;
        });
    case 77: { // 1000:21A6
        const auto arrived = [](const Body& body) {
            return x_within(body, 24, 148) && body.position.y >= 256;
        };
        return moving.count(cannonball) > 0 && moving.all(cannonball, arrived) &&
               moving.all(basketball, arrived) && moving.all(bowling_ball, arrived);
    }
    case 78: { // 1000:1552: each cage must have turned once.
        std::size_t cage = 0;
        bool turned = true;
        for (const auto index : simulation.fixed()) {
            const auto& body = simulation.bodies()[index];
            if (body.type == mouse_cage && (body.flags1 & locked_flag) != 0 &&
                cage < seen_.size()) {
                seen_[cage] = seen_[cage] || body.activity != 0;
                turned = turned && seen_[cage];
                ++cage;
            }
        }
        return turned && !fixed.any(fish_bowl, is_broken_bowl) &&
               moving.all(cat,
                          [](const Body& body) {
                              return body.position.x > body.initial.original_pos.first && body.state == 0;
                          }) &&
               moving.all(bird_cage, [](const Body& body) {
                   return body.position.y + 8 < body.initial.original_pos.second;
               });
    }
    case 79: { // 1000:1630
        const auto* heavy = moving.last(bowling_ball);
        const auto* light = moving.last(basketball);
        return heavy != nullptr && light != nullptr && x_within(*light, 329, 407) &&
               light->position.y > 284 && x_within(*heavy, 457, 537) && heavy->position.y > 284;
    }
    case 80: // 1000:1A77
        return moving.any(basketball, [](const Body& body) {
            return x_within(body, 424, 441) && y_within(body, 104, 121);
        });
    case 81: { // 1000:1C0A
        const auto* ball = moving.last(cannonball);
        const auto* target = moving.last(bucket);
        if (ball == nullptr) {
            return false;
        }
        if (moving.all(cannonball, in_a_bucket)) {
            return true;
        }
        if (target == nullptr) {
            return false;
        }
        const int middle = ball->position.x + (s16(ball->size.width) >> 1);
        const int bottom = ball->position.y + ball->size.height;
        return target->position.x < middle + 5 &&
               middle - 5 < target->position.x + target->size.width &&
               target->position.y + 22 < bottom &&
               bottom < target->position.y + target->size.height;
    }
    case 82: // 1000:1BD9
        return moving.any(basketball, [](const Body& body) {
            return x_within(body, 8, 40) && body.position.y == 40;
        });
    case 84: // 1000:2292
        return moving.count(cannonball) == 2 && moving.all(cannonball, in_a_bucket) &&
               moving.all(bucket, [](const Body& body) { return body.position.y >= 5000; });
    case 85: // 1000:21FD
        return moving.any(bird_cage, [](const Body& body) {
            return x_within(body, 438, 448) && body.position.y == 264;
        });
    case 86: // 1000:2172
        return moving.any(mouse, [](const Body& body) {
            return x_within(body, 411, 460) && body.position.y == 301;
        });
    default:
        return false;
    }
}

} // namespace tim
