#pragma once

#include "core/font.h"
#include "core/resource.h"
#include "progress.h"
#include "puzzle.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tim {

// Parts of the screen that react to a click, in the coordinates of the original,
// edges included (1000:85C9).
struct Zone {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool contains(Point point) const noexcept {
        return point.x >= left && point.x <= right && point.y >= top && point.y <= bottom;
    }
};

// Where the cursor can move parts (1000:80B9).
constexpr bool on_board(Point cursor) noexcept {
    return cursor.x >= board_left && cursor.x <= 0x237 && cursor.y >= board_top &&
           cursor.y <= 0x167;
}

// One image of the logo, in screen coordinates.
struct LogoImage {
    std::size_t image = 0;
    int x = 0;
    int y = 0;
};

enum class Widget {
    None,
    // Board
    Run, BinPrevious, BinNext, Bin0, Bin1, Bin2, Bin3, Bin4,
    // Control panel
    Play, Preview, Quit, Freeform, Load, VolumeUp, VolumeDown, Restart, Select, Save, Gravity,
    AirPressure,
    // Puzzle selection
    PuzzleList, ListUp, ListDown, PasswordField, Accept,
    // Files of the freeform mode
    FileList, FileUp, FileDown, FileName, FileOk, FileCancel,
    // Dialogs
    Yes, No,
};

struct SessionPaths {
    std::filesystem::path machines; // Where freeform machines are saved, and read.
    std::filesystem::path progress; // The file of the unlocked puzzles.
    std::filesystem::path data;     // The original game: its machines can be read too.
};

// The game from its title to its end, with the screens and the rules of the original:
// everything except drawing, sound and devices. Advances by one tick() per step of
// the original.
class Session {
public:
    enum class Screen { Logo, Title, Panel, Puzzles, Board, Solved, Files, Finished };

    struct Dialog {
        std::string title;
        std::string text;
        std::string yes;
        std::string no; // Empty when there is nothing to choose.
        std::function<void(bool)> answer;
    };

    struct Bin {
        std::uint16_t type = 0;
        std::size_t first = 0; // Index in the parts bin of the puzzle.
        std::size_t count = 0;
    };

    static constexpr int list_lines = 21;
    static constexpr int file_lines = 12;
    static constexpr int bin_slots = 5;
    static constexpr int digit_height = 21;

    Session(const ResourceArchive& archive, SessionPaths paths);

    // Opens a puzzle directly, for the command line: on its board, or on the panel.
    void open_puzzle(int number, bool on_board);
    void show_logo();
    void show_title();

    // The cursor, in screen coordinates, and the left button.
    void point(Point cursor);
    void press();
    void release();
    void click(Point cursor);
    // The right button or Escape: the control panel, or back from where it leads.
    void menu();
    // Characters for the text fields; '\\b' erases, '\\r' accepts. The first letters
    // of the buttons of a dialog too.
    void type(char c);
    // Shortcuts for a keyboard or a game controller.
    void run_or_stop();
    void flip(bool vertically);
    void resize(int columns, int rows);
    void turn_bin(int direction);
    void put_back();
    // Two keys of the original: V solves the puzzle that is running, whatever the
    // machine does (1000:12AB), and Alt+V shows a version number (1DFF:2F13).
    void give_up();
    void show_version();
    // The next place where something can be clicked, as the Tab key.
    Point next_widget(int direction) const;
    std::vector<Point> stops() const; // All these places.

    // Shows a window over the screen, instead of the one that may be there. Without `no`,
    // there is only one button. `answer` may be empty.
    void ask(std::string title, std::string text, std::string yes, std::string no,
             std::function<void(bool)> answer);

    void tick();

    Screen screen() const noexcept { return screen_; }
    const std::optional<Dialog>& dialog() const noexcept { return dialog_; }
    Point cursor() const noexcept { return cursor_; }
    bool pressing() const noexcept { return pressing_; }
    // What the cursor is on, and what was clicked last.
    Widget hovered() const;
    Widget pressed() const noexcept { return pressed_; }
    Zone zone(Widget widget) const;

    // Logo: what is over its background, if anything.
    std::optional<std::array<LogoImage, 2>> logo_images() const;
    // Title: a machine that runs by itself. True for the credits.
    const Simulation& show() const { return *show_; }
    bool shows_credits() const noexcept { return credits_; }

    const Puzzle& puzzle() const { return *puzzle_; }
    bool freeform() const noexcept { return freeform_; }
    int number() const noexcept { return number_; }
    int puzzle_count() const noexcept { return puzzle_count_; }
    const std::string& title() const noexcept { return title_; }
    const std::string& objective() const noexcept { return objective_; }
    std::vector<Bin> bin() const; // Everything in the bin, by type.
    std::size_t first_bin() const noexcept { return first_bin_; }
    // Only watching a solution again.
    bool replaying() const noexcept { return replaying_; }

    std::uint32_t score() const noexcept { return score_; }
    int building_bonus() const noexcept { return bonuses_[0]; }
    int running_bonus() const noexcept { return bonuses_[1]; }
    // How far their last digits have turned.
    int building_roll() const noexcept { return rolls_[0]; }
    int running_roll() const noexcept { return rolls_[1]; }
    // Once a puzzle is solved: points and password of the next one.
    int points() const noexcept { return points_; }
    const std::string& password() const noexcept { return password_; }
    // Last password given, with the score; empty before that.
    const std::string& last_password() const noexcept { return last_password_; }

    const Progress& progress() const noexcept { return progress_; }
    const std::string& puzzle_title(int number) const;
    int first_listed() const noexcept { return first_listed_; }
    int selected_puzzle() const noexcept { return selected_puzzle_; }
    const std::string& field() const noexcept { return field_; } // Password or file name.
    bool typing() const noexcept { return typing_; }
    bool saving() const noexcept { return saving_; }
    const std::vector<std::string>& files() const noexcept { return files_; }
    int first_file() const noexcept { return first_file_; }

    std::uint16_t music() const noexcept { return music_; }
    // Effects started since the last call.
    std::vector<Sound> take_sounds();
    // Among lasting_sounds, those that must go on; the other ones are cut.
    std::vector<Sound> lasting_sounds() const;
    bool running() const;

private:
    void open_board();
    void enter_freeform(const Level* machine);
    void stop_machine();
    void enter_puzzle(int number);
    void show_panel();
    void start_show(bool credits);
    void tell(std::string title, std::string text);
    void answer(bool yes);
    Point center(Widget widget) const;

    void press_panel(Widget widget);
    void press_board(Widget widget);
    void press_list(Widget widget);
    void press_files(Widget widget);
    void hold(Widget widget); // While the button stays down.
    void set_slider(Widget widget);
    void change_volume(int change);

    int logo_step() const;

    void leave_list(bool accept);
    void enter_password();
    void open_files(bool saving);
    void accept_file();
    void load_machine(const std::string& name);
    void save_machine(const std::string& name);
    std::optional<std::filesystem::path> find_machine(const std::string& name) const;

    void solved();
    void ask_replay();
    void advance();
    void count_bonuses(bool running);
    void reset_counters();
    void save_progress() const;
    Level load(int number) const;

    const ResourceArchive& archive_;
    SessionPaths paths_;
    Passwords passwords_;
    Progress progress_;
    std::vector<std::string> titles_;
    int puzzle_count_ = 0;
    std::optional<Font> font_; // The width of a button depends on its text.

    Screen screen_ = Screen::Logo;
    std::optional<Dialog> dialog_;
    Point cursor_{288, 184};
    bool pressing_ = false;
    Widget pressed_ = Widget::None;
    int held_ticks_ = 0;

    std::optional<Simulation> show_;
    int logo_ticks_ = 0;
    bool credits_ = false;
    std::uint16_t credits_music_ = 0;

    std::optional<Puzzle> puzzle_;
    bool freeform_ = false;
    int number_ = 1;
    std::string title_;
    std::string objective_;
    std::size_t first_bin_ = 0;
    bool replaying_ = false;

    std::uint32_t score_ = 0;
    int bonuses_[2]{};
    int rolls_[2]{};
    int points_ = 0;
    std::string password_;
    std::string last_password_;

    int first_listed_ = 1;
    int selected_puzzle_ = 1;
    std::uint32_t score_before_list_ = 0;
    std::string field_;
    bool typing_ = false;
    bool saving_ = false;
    std::vector<std::string> files_;
    int first_file_ = 0;

    std::uint16_t music_ = 0;
    std::vector<Sound> sounds_;
};

} // namespace tim
