#pragma once

#include "game/session.h"
#include "screens.h"

#include <string>
#include <utility>
#include <vector>

namespace tim {

// Plays a Session with SDL events: a mouse, a keyboard or a game controller, all of
// them moving the same cursor.
class GameScreen {
public:
    GameScreen(SDL_Renderer* renderer, const ResourceArchive& archive, SessionPaths paths);

    void handle_event(const SDL_Event& event);
    void update(double seconds);
    void render();
    // A line under the control panel, unless the help for the game controller is there.
    void set_notice(std::string notice) { notice_ = std::move(notice); }

    std::string title() const;
    bool finished() const noexcept { return session_.screen() == Session::Screen::Finished; }

    Session& session() noexcept { return session_; }
    const Session& session() const noexcept { return session_; }

    // The original waits for 8 interrupts of a timer programmed with 65535 / 13
    // (1000:12AB, 2C25:4471).
    static constexpr double steps_per_second = 1193182.0 / 5041 / 8;

private:
    void move_cursor(double x, double y);
    void press_key(const SDL_Keysym& key, bool repeated);
    void type_key(SDL_Keycode key);
    void press_button(Uint8 button);
    void press_direction(int x, int y);
    void type_direction(int x, int y);
    void move_axis(const SDL_ControllerAxisEvent& axis);
    void resize_or_turn(int columns, int rows);
    void go_back();
    void update_text_input();
    std::string hint() const;

    Screens screens_;
    Session session_;

    double cursor_x_ = 0;
    double cursor_y_ = 0;
    double stick_x_ = 0;
    double stick_y_ = 0;
    int pad_x_ = 0; // Directional pad, while it is held.
    int pad_y_ = 0;
    double pad_delay_ = 0;
    bool left_trigger_ = false;
    bool right_trigger_ = false;
    bool uses_controller_ = false;
    bool text_input_ = false;
    double pending_steps_ = 0;
    std::string notice_;
};

} // namespace tim
