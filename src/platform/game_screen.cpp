#include "game_screen.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>

namespace tim {
namespace {

constexpr double cursor_step = 8;
constexpr double stick_speed = 320; // Pixels per second.
constexpr int stick_dead_zone = 8000;
constexpr double first_repeat = 0.35; // Seconds.
constexpr double next_repeat = 0.04;

constexpr int picture_height = 448; // Of the original; nothing can be clicked under it.

constexpr std::string_view field_characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

Point point(double x, double y) {
    return {static_cast<std::int16_t>(std::lround(x)), static_cast<std::int16_t>(std::lround(y))};
}

} // namespace

GameScreen::GameScreen(SDL_Renderer* renderer, const ResourceArchive& archive, SessionPaths paths)
    : screens_(renderer, archive), session_(archive, std::move(paths)),
      cursor_x_(session_.cursor().x), cursor_y_(session_.cursor().y) {
    SDL_StopTextInput();
}

std::string GameScreen::title() const {
    constexpr std::string_view name = "The Incredible Machine — RECOMP";
    switch (session_.screen()) {
    case Session::Screen::Logo:
    case Session::Screen::Title:
    case Session::Screen::Finished: return std::string(name);
    default: break;
    }
    return session_.freeform() ? std::string(name) + " — " + session_.title()
                               : std::string(name) + " — " + std::to_string(session_.number()) +
                                     ": " + session_.title();
}

void GameScreen::move_cursor(double x, double y) {
    cursor_x_ = std::clamp<double>(x, 0, screen_width - 1);
    cursor_y_ = std::clamp<double>(y, 0, picture_height - 1);
    session_.point(point(cursor_x_, cursor_y_));
}

// The shoulder buttons have two uses.
void GameScreen::resize_or_turn(int columns, int rows) {
    const auto& puzzle = session_.puzzle();
    const auto held = puzzle.held_outline();
    const auto& shown = held ? *held : puzzle.selection();
    if (columns != 0 ? shown.resizes_x : shown.resizes_y) {
        session_.resize(columns, rows);
    } else {
        session_.turn_bin(columns + rows);
    }
}

void GameScreen::type_key(SDL_Keycode key) {
    switch (key) {
    case SDLK_BACKSPACE: session_.type('\b'); break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: session_.type('\r'); break;
    case SDLK_ESCAPE: session_.menu(); break;
    default: break; // The others come as text.
    }
}

void GameScreen::press_key(const SDL_Keysym& key, bool repeated) {
    const bool shift = (key.mod & KMOD_SHIFT) != 0;
    const bool dialog = session_.dialog().has_value();
    if (session_.typing() && !dialog) {
        type_key(key.sym);
        return;
    }
    const auto arrow = [&](int x, int y) {
        if (shift) {
            session_.resize(x, -y);
        } else {
            move_cursor(cursor_x_ + x * cursor_step, cursor_y_ + y * cursor_step);
        }
    };
    switch (key.sym) {
    case SDLK_LEFT: arrow(-1, 0); return;
    case SDLK_RIGHT: arrow(1, 0); return;
    case SDLK_UP: arrow(0, -1); return;
    case SDLK_DOWN: arrow(0, 1); return;
    default: break;
    }
    if (repeated) {
        return;
    }
    if (dialog && key.sym >= SDLK_a && key.sym <= SDLK_z) {
        session_.type(static_cast<char>(key.sym));
        return;
    }
    switch (key.sym) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (dialog && session_.dialog()->no.empty()) {
            session_.type('\r');
            break;
        }
        [[fallthrough]];
    case SDLK_SPACE: session_.press(); break;
    case SDLK_ESCAPE: session_.menu(); break;
    case SDLK_TAB: {
        const auto next = session_.next_widget(shift ? -1 : 1);
        move_cursor(next.x, next.y);
        break;
    }
    case SDLK_x: session_.flip(false); break;
    case SDLK_y: session_.flip(true); break;
    case SDLK_PLUS:
    case SDLK_EQUALS:
    case SDLK_KP_PLUS:
        session_.resize(1, 0);
        session_.resize(0, 1);
        break;
    case SDLK_MINUS:
    case SDLK_KP_MINUS:
        session_.resize(-1, 0);
        session_.resize(0, -1);
        break;
    case SDLK_BACKSPACE:
    case SDLK_DELETE: session_.put_back(); break;
    case SDLK_PAGEUP: session_.turn_bin(-1); break;
    case SDLK_PAGEDOWN: session_.turn_bin(1); break;
    case SDLK_v:
        if ((key.mod & KMOD_ALT) != 0) {
            session_.show_version();
        } else {
            session_.give_up();
        }
        break;
    default: break;
    }
}

// Without a keyboard: up and down change the last character, right adds one, left
// erases it.
void GameScreen::type_direction(int x, int y) {
    const auto& field = session_.field();
    if (x > 0 || (y != 0 && field.empty())) {
        session_.type(field_characters.front());
    } else if (x < 0) {
        session_.type('\b');
    } else if (y != 0) {
        const auto count = field_characters.size();
        const auto place = field_characters.find(field.back());
        const auto next = place == field_characters.npos ? 0
                          : (place + (y > 0 ? 1 : count - 1)) % count;
        session_.type('\b');
        session_.type(field_characters[next]);
    }
}

// On the board the cursor moves step by step; elsewhere it jumps to the nearest
// button in that direction, and through the lines of the lists.
void GameScreen::press_direction(int x, int y) {
    if (session_.typing() && !session_.dialog()) {
        type_direction(x, y);
        return;
    }
    if (session_.screen() == Session::Screen::Board && !session_.dialog()) {
        move_cursor(cursor_x_ + x * cursor_step, cursor_y_ + y * cursor_step);
        return;
    }
    const auto here = session_.hovered();
    if (!session_.dialog() && (here == Widget::Gravity || here == Widget::AirPressure) && x != 0 &&
        session_.pressing()) {
        move_cursor(cursor_x_ + x * cursor_step, cursor_y_);
        return;
    }
    if ((here == Widget::PuzzleList || here == Widget::FileList) && y != 0) {
        const auto zone = session_.zone(here);
        const double next = cursor_y_ + y * 10;
        if (next >= zone.top && next <= zone.bottom) {
            move_cursor(cursor_x_, next);
            return;
        }
    }
    std::optional<Point> best;
    double best_distance = 0;
    for (const auto& stop : session_.stops()) {
        const double along = (stop.x - cursor_x_) * x + (stop.y - cursor_y_) * y;
        const double across = std::abs((stop.x - cursor_x_) * y) + std::abs((stop.y - cursor_y_) * x);
        const double distance = along + 2 * across;
        if (along > 4 && (!best || distance < best_distance)) {
            best = stop;
            best_distance = distance;
        }
    }
    if (best) {
        move_cursor(best->x, best->y);
    }
}

void GameScreen::go_back() {
    const bool building = session_.screen() == Session::Screen::Board && !session_.dialog();
    if (building && session_.puzzle().held()) {
        session_.put_back();
    } else if (building && !session_.replaying() &&
               session_.puzzle().status() == Puzzle::Status::Running) {
        session_.run_or_stop();
    } else {
        session_.menu();
    }
}

void GameScreen::press_button(Uint8 button) {
    const auto direction = [this](int x, int y) {
        pad_x_ = x;
        pad_y_ = y;
        pad_delay_ = first_repeat;
        press_direction(x, y);
    };
    const bool typing = session_.typing() && !session_.dialog();
    switch (button) {
    case SDL_CONTROLLER_BUTTON_A:
        if (typing) {
            session_.type('\r');
        } else {
            session_.press();
        }
        break;
    case SDL_CONTROLLER_BUTTON_B: go_back(); break;
    case SDL_CONTROLLER_BUTTON_X: session_.flip(false); break;
    case SDL_CONTROLLER_BUTTON_Y: session_.flip(true); break;
    case SDL_CONTROLLER_BUTTON_START:
        if (typing) {
            session_.type('\r');
        } else if (session_.screen() == Session::Screen::Board ||
                   session_.screen() == Session::Screen::Panel) {
            session_.run_or_stop();
        } else {
            session_.press();
            session_.release();
        }
        break;
    case SDL_CONTROLLER_BUTTON_BACK: session_.menu(); break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: resize_or_turn(-1, 0); break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: resize_or_turn(1, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: direction(-1, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: direction(1, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: direction(0, -1); break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: direction(0, 1); break;
    default: break;
    }
}

void GameScreen::move_axis(const SDL_ControllerAxisEvent& axis) {
    const auto stick = std::abs(static_cast<int>(axis.value)) < stick_dead_zone
                           ? 0.0
                           : axis.value / 32768.0;
    const auto trigger = [&](bool& pressed, int rows) {
        if (axis.value > 16000 && !pressed) {
            pressed = true;
            resize_or_turn(0, rows);
        } else if (axis.value < stick_dead_zone) {
            pressed = false;
        }
    };
    switch (axis.axis) {
    case SDL_CONTROLLER_AXIS_LEFTX: stick_x_ = stick; break;
    case SDL_CONTROLLER_AXIS_LEFTY: stick_y_ = stick; break;
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT: trigger(left_trigger_, -1); break;
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: trigger(right_trigger_, 1); break;
    default: break;
    }
}

void GameScreen::update_text_input() {
    const bool typing = session_.typing();
    if (typing != text_input_) {
        text_input_ = typing;
        if (typing) {
            SDL_StartTextInput();
        } else {
            SDL_StopTextInput();
        }
    }
}

void GameScreen::handle_event(const SDL_Event& event) {
    switch (event.type) {
    case SDL_MOUSEMOTION:
        uses_controller_ = false;
        move_cursor(event.motion.x, event.motion.y);
        break;
    case SDL_MOUSEBUTTONDOWN:
        uses_controller_ = false;
        move_cursor(event.button.x, event.button.y);
        if (event.button.button == SDL_BUTTON_LEFT) {
            session_.press();
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
            session_.menu();
        }
        break;
    case SDL_MOUSEBUTTONUP:
        if (event.button.button == SDL_BUTTON_LEFT) {
            session_.release();
        }
        break;
    case SDL_MOUSEWHEEL:
        session_.turn_bin(event.wheel.y < 0 ? 1 : event.wheel.y > 0 ? -1 : 0);
        break;
    case SDL_KEYDOWN:
        uses_controller_ = false;
        press_key(event.key.keysym, event.key.repeat != 0);
        break;
    case SDL_KEYUP:
        if (event.key.keysym.sym == SDLK_SPACE || event.key.keysym.sym == SDLK_RETURN ||
            event.key.keysym.sym == SDLK_KP_ENTER) {
            session_.release();
        }
        break;
    case SDL_TEXTINPUT:
        for (const char* c = event.text.text; *c != '\0'; ++c) {
            if (session_.typing() && *c > ' ' && *c < 127) {
                session_.type(*c);
            }
        }
        break;
    case SDL_CONTROLLERBUTTONDOWN:
        uses_controller_ = true;
        press_button(event.cbutton.button);
        break;
    case SDL_CONTROLLERBUTTONUP:
        if (event.cbutton.button == SDL_CONTROLLER_BUTTON_A) {
            session_.release();
        } else if (event.cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP &&
                   event.cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            pad_x_ = pad_y_ = 0;
        }
        break;
    case SDL_CONTROLLERAXISMOTION:
        if (std::abs(static_cast<int>(event.caxis.value)) >= stick_dead_zone) {
            uses_controller_ = true;
        }
        move_axis(event.caxis);
        break;
    default:
        break;
    }
    update_text_input();
}

void GameScreen::update(double seconds) {
    if (stick_x_ != 0 || stick_y_ != 0) {
        move_cursor(cursor_x_ + stick_x_ * stick_speed * seconds,
                    cursor_y_ + stick_y_ * stick_speed * seconds);
    }
    if (pad_x_ != 0 || pad_y_ != 0) {
        pad_delay_ -= seconds;
        for (int i = 0; i < 4 && pad_delay_ <= 0; ++i) {
            pad_delay_ += next_repeat;
            press_direction(pad_x_, pad_y_);
        }
    }
    // After a long pause of the system, the machine must not jump ahead.
    pending_steps_ = std::min(pending_steps_ + seconds * steps_per_second, 4.0);
    for (; pending_steps_ >= 1; pending_steps_ -= 1) {
        session_.tick();
    }
}

std::string GameScreen::hint() const {
    if (session_.dialog()) {
        return "A : choisir   B : non";
    }
    if (session_.typing()) {
        return "Haut/Bas : lettre   Droite : ajouter   Gauche : effacer   A : valider";
    }
    switch (session_.screen()) {
    case Session::Screen::Panel: return "A : choisir   Start : jouer   B : plateau";
    case Session::Screen::Puzzles:
    case Session::Screen::Files: return "A : choisir   B : retour";
    case Session::Screen::Board: break;
    default: return {};
    }
    const auto& puzzle = session_.puzzle();
    if (puzzle.status() != Puzzle::Status::Editing) {
        return "Start : arreter   Select : panneau";
    }
    return puzzle.held() ? "A : poser   B : ranger   X/Y : retourner   L1/R1/L2/R2 : taille"
                         : "A : prendre   X/Y : retourner   L1/R1 : bac   Start : lancer   "
                           "Select : panneau";
}

void GameScreen::render() {
    screens_.draw(session_);
    if (uses_controller_) {
        screens_.draw_hint(hint());
    } else if (session_.screen() == Session::Screen::Panel && !session_.dialog()) {
        screens_.draw_hint(notice_);
    }
}

} // namespace tim
