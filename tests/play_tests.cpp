// Plays original puzzles through the SDL event queue, with the mouse, a game
// controller and the keyboard. Needs the data of the game:
// tim-play-tests DATA_DIRECTORY [SCREENSHOT_DIRECTORY]

#define SDL_MAIN_HANDLED
#include "../src/platform/audio_output.h"
#include "../src/platform/game_screen.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using tim::Puzzle;

void require(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

class Player {
public:
    Player(const tim::ResourceArchive& archive, const std::string& level,
           std::optional<std::filesystem::path> screenshots)
        : level_(level), screenshots_(std::move(screenshots)), window_(tim::make_window(false, true)),
          renderer_(tim::make_renderer(window_.get(), true)),
          game_(renderer_.get(), archive, {}) {
        game_.session().open_puzzle(std::stoi(level.substr(1)), true);
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    }

    const Puzzle& puzzle() const { return game_.session().puzzle(); }

    // Window coordinates are twice those of the canvas.
    void click(int x, int y, Uint8 button = SDL_BUTTON_LEFT) {
        SDL_Event event{};
        event.type = SDL_MOUSEBUTTONDOWN;
        event.button.windowID = SDL_GetWindowID(window_.get());
        event.button.button = button;
        event.button.x = 2 * x;
        event.button.y = 2 * y;
        send(event);
        event.type = SDL_MOUSEBUTTONUP;
        send(event);
    }

    void press(Uint8 button) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.button = button;
        send(event);
        event.type = SDL_CONTROLLERBUTTONUP;
        send(event);
    }

    void axis(Uint8 number, int value) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERAXISMOTION;
        event.caxis.axis = number;
        event.caxis.value = static_cast<Sint16>(value);
        send(event);
    }

    void key(SDL_Keycode code, Uint16 modifiers = 0) {
        SDL_Event event{};
        event.type = SDL_KEYDOWN;
        event.key.keysym.sym = code;
        event.key.keysym.mod = modifiers;
        send(event);
        event.type = SDL_KEYUP;
        send(event);
    }

    // From the centre of the board, where the cursor starts, in steps of 8.
    template <typename Move>
    void go(int x, int y, Move move) {
        for (; x_ < x; x_ += 8) move(1, 0);
        for (; x_ > x; x_ -= 8) move(-1, 0);
        for (; y_ < y; y_ += 8) move(0, 1);
        for (; y_ > y; y_ -= 8) move(0, -1);
    }
    void pad_to(int x, int y) {
        go(x, y, [this](int dx, int dy) {
            press(static_cast<Uint8>(dx > 0   ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT
                                     : dx < 0 ? SDL_CONTROLLER_BUTTON_DPAD_LEFT
                                     : dy > 0 ? SDL_CONTROLLER_BUTTON_DPAD_DOWN
                                              : SDL_CONTROLLER_BUTTON_DPAD_UP));
        });
    }
    void keys_to(int x, int y) {
        go(x, y, [this](int dx, int dy) {
            key(dx > 0 ? SDLK_RIGHT : dx < 0 ? SDLK_LEFT : dy > 0 ? SDLK_DOWN : SDLK_UP);
        });
    }

    // Where the bin shows this type, on its first page.
    static constexpr int bin_x = 608;
    static constexpr int run_x = 604;
    static constexpr int run_y = 30;
    int slot(std::uint16_t type) const {
        int result = 120;
        for (const auto& group : game_.session().bin()) {
            if (group.type == type) {
                return result;
            }
            result += 52;
        }
        throw std::runtime_error("part not in the bin");
    }

    void screenshot(const std::string& name) {
        if (screenshots_) {
            tim::save_screenshot(renderer_.get(), *screenshots_ / (level_ + "-" + name + ".bmp"),
                                 [this] { game_.render(); });
        }
    }

    void play_until_solved() {
        require(puzzle().status() == Puzzle::Status::Running, level_ + ": not started");
        double seconds = 0;
        bool half = false;
        for (; seconds < 30 && puzzle().status() == Puzzle::Status::Running; seconds += 0.016) {
            game_.update(0.016);
            game_.render();
            if (!half && puzzle().simulation().steps() == 50) {
                half = true;
                screenshot("running");
            }
        }
        require(puzzle().status() == Puzzle::Status::Solved, level_ + ": not solved");
        // 29.6 steps per second, as the original.
        const auto expected = static_cast<double>(puzzle().simulation().steps()) / 29.587;
        require(std::abs(seconds - expected) < 0.1, level_ + ": wrong speed");
        const auto& session = game_.session();
        require(session.screen() == tim::Session::Screen::Solved, level_ + ": no reward");
        require(session.score() > 0 && session.score() == static_cast<unsigned>(session.points()),
                level_ + ": no points");
        screenshot("solved");
        std::cout << level_ << " solved after " << seconds << " s\n";
    }

    tim::GameScreen& game() { return game_; }

private:
    void send(SDL_Event& event) {
        require(SDL_PushEvent(&event) == 1, "event refused");
        SDL_Event received;
        while (SDL_PollEvent(&received)) {
            game_.handle_event(received);
        }
    }

    std::string level_;
    std::optional<std::filesystem::path> screenshots_;
    tim::WindowPtr window_;
    tim::RendererPtr renderer_;
    tim::GameScreen game_;
    int x_ = 288;
    int y_ = 184;
};

void play_with_mouse(Player& player) {
    const auto place = [&](std::uint16_t type, int x, int y) {
        player.click(Player::bin_x, player.slot(type));
        require(player.puzzle().held().has_value(), "nothing in hand");
        player.click(x, y);
        require(!player.puzzle().held(), "part refused");
    };
    place(6, 40, 320);
    place(6, 184, 320);
    place(6, 312, 208);
    place(2, 368, 96);
    place(2, 400, 112);
    const auto connect = [&](int x1, int y1, int x2, int y2) {
        player.click(Player::bin_x, player.slot(8));
        player.click(x1, y1);
        require(!player.puzzle().path().empty(), "belt refused");
        player.click(x2, y2);
        require(!player.puzzle().held(), "belt refused");
    };
    connect(30, 320, 80, 296);
    connect(180, 320, 190, 216);
    connect(300, 208, 280, 88);
    // Taken back, then put back in the bin and on the board again.
    player.click(368, 96);
    require(player.puzzle().held().has_value(), "part not picked up");
    player.click(Player::bin_x, 120);
    require(!player.puzzle().held(), "part not returned");
    player.screenshot("placing");
    place(2, 368, 96);
    player.click(Player::run_x, Player::run_y);
}

// A rope through two pulleys, taken off once and tied again.
void tie_with_mouse(Player& player) {
    player.click(Player::bin_x, player.slot(3));
    player.key(SDLK_x);
    player.click(200, 184);
    player.click(Player::bin_x, player.slot(2));
    player.key(SDLK_LEFT, KMOD_SHIFT);
    player.click(296, 208);
    require(!player.puzzle().held(), "part refused");
    player.click(Player::bin_x, player.slot(10));
    for (const auto& [x, y] : {std::pair{170, 190}, {248, 312}, {360, 312}}) {
        player.click(x, y);
    }
    require(player.puzzle().path().size() == 3, "rope refused");
    player.screenshot("rope");
    player.click(376, 200);
    require(!player.puzzle().held(), "rope not tied");
    player.click(374, 195); // The knot.
    require(player.puzzle().path().size() == 3, "rope not detached");
    player.click(376, 200);
    require(!player.puzzle().held(), "rope not tied again");
    player.click(Player::run_x, Player::run_y);
}

void play_with_controller(Player& player) {
    player.pad_to(Player::bin_x, player.slot(6));
    player.press(SDL_CONTROLLER_BUTTON_A);
    player.press(SDL_CONTROLLER_BUTTON_X);
    player.pad_to(488, 128);
    player.press(SDL_CONTROLLER_BUTTON_A);
    require(!player.puzzle().held(), "cage refused");
    player.pad_to(Player::bin_x, player.slot(9));
    player.press(SDL_CONTROLLER_BUTTON_A);
    player.pad_to(488, 80);
    player.press(SDL_CONTROLLER_BUTTON_A);
    require(!player.puzzle().held(), "ball refused");
    player.pad_to(Player::bin_x, player.slot(8));
    player.press(SDL_CONTROLLER_BUTTON_A);
    player.pad_to(488, 128);
    player.press(SDL_CONTROLLER_BUTTON_A);
    // The stick, for a quarter of a second.
    player.axis(SDL_CONTROLLER_AXIS_LEFTY, 32767);
    for (int i = 0; i < 25; ++i) {
        player.game().update(0.0108);
    }
    player.axis(SDL_CONTROLLER_AXIS_LEFTY, 0);
    player.screenshot("belt");
    player.press(SDL_CONTROLLER_BUTTON_A);
    require(!player.puzzle().held(), "belt refused");
    player.press(SDL_CONTROLLER_BUTTON_START);
}

void play_with_keyboard(Player& player) {
    for (const auto& [x, y] : {std::pair{392, 272}, {280, 288}, {200, 304}}) {
        player.keys_to(Player::bin_x, player.slot(39));
        player.key(SDLK_SPACE);
        player.keys_to(x, y);
        player.key(SDLK_SPACE);
        require(!player.puzzle().held(), "trampoline refused");
    }
    player.keys_to(Player::run_x - 4, Player::run_y + 2);
    player.key(SDLK_RETURN);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr << "usage: tim-play-tests DATA_DIRECTORY [SCREENSHOT_DIRECTORY]\n";
        return 2;
    }
    try {
        SDL_SetMainReady();
        const tim::SdlGuard sdl;
        const auto archive = tim::ResourceArchive::open(argv[1]);
        std::optional<std::filesystem::path> screenshots;
        if (argc == 3) {
            screenshots = argv[2];
        }
        const auto play = [&](const std::string& level, void (*solve)(Player&)) {
            Player player(archive, level, screenshots);
            solve(player);
            player.play_until_solved();
            // The solution can be watched again, then the next puzzle comes.
            const auto& session = player.game().session();
            const int number = session.number();
            player.click(300, 200);
            require(session.dialog().has_value(), "no question");
            player.key(SDLK_r);
            require(session.replaying(), "no replay");
            player.key(SDLK_ESCAPE);
            require(session.dialog().has_value(), "no question after the replay");
            player.screenshot("question");
            player.key(SDLK_a);
            require(session.number() == number + 1 && !session.last_password().empty(),
                    "same puzzle");
            require(session.screen() == tim::Session::Screen::Panel, "no control panel");
            player.screenshot("next");
        };
        // The sound follows the game: title, running machine, silence.
        {
            tim::AudioOutput audio(archive);
            require(audio.available(), "no dummy sound card");
            Player player(archive, "L1.LEV", screenshots);
            play_with_mouse(player);
            for (int i = 0; i < 100; ++i) {
                player.game().update(0.02);
                audio.update(player.game().session());
            }
            require(player.game().session().take_sounds().empty(), "effects left aside");
        }
        play("L1.LEV", play_with_mouse);
        play("L2.LEV", play_with_controller);
        play("L6.LEV", play_with_keyboard);
        play("L20.LEV", tie_with_mouse);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "play test failed: " << error.what() << '\n';
        return 1;
    }
}
