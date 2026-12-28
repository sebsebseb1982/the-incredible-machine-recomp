#include "session.h"

#include "core/file_io.h"
#include "machine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace tim {
namespace {

// How long both machines of the title run (1DFF:04CE).
constexpr unsigned title_steps = 0x110;
constexpr unsigned credits_steps = 0x152;
constexpr std::uint16_t first_credits_music = 0x3ea;
constexpr std::uint16_t last_credits_music = 0x3f8;
constexpr std::uint16_t initial_credits_music = 0x3f6;

constexpr int list_top = 76;
constexpr int file_top = 124;
constexpr int line_height = 10;
constexpr std::size_t password_length = 25; // 1DFF:10C0
constexpr std::size_t file_name_length = 8;

struct Place {
    Widget widget;
    Zone zone;
};

constexpr Place board_places[] = {
    {Widget::Run, {576, 0, 632, 63}},           {Widget::BinPrevious, {576, 67, 603, 90}},
    {Widget::BinNext, {608, 67, 639, 90}},      {Widget::Bin0, {576, 100, 632, 144}},
    {Widget::Bin1, {576, 145, 632, 196}},       {Widget::Bin2, {576, 197, 632, 248}},
    {Widget::Bin3, {576, 249, 632, 300}},       {Widget::Bin4, {576, 301, 632, 352}},
};

constexpr Place panel_places[] = {
    {Widget::Play, {58, 91, 79, 126}},          {Widget::VolumeUp, {88, 93, 109, 109}},
    {Widget::VolumeDown, {88, 111, 109, 126}},  {Widget::Restart, {188, 92, 206, 123}},
    {Widget::Quit, {216, 96, 240, 119}},        {Widget::Freeform, {57, 134, 95, 171}},
    {Widget::Select, {109, 133, 140, 163}},     {Widget::Load, {150, 140, 191, 164}},
    {Widget::Save, {200, 140, 241, 164}},       {Widget::Gravity, {65, 200, 225, 248}},
    {Widget::AirPressure, {65, 276, 225, 324}}, {Widget::Preview, {272, 72, 528, 232}},
};

constexpr Place list_places[] = {
    {Widget::PuzzleList, {48, 76, 448, 285}},     {Widget::ListUp, {460, 66, 492, 98}},
    {Widget::ListDown, {460, 264, 492, 296}},     {Widget::PasswordField, {144, 316, 344, 332}},
    {Widget::Accept, {496, 300, 536, 340}},
};

constexpr Place file_places[] = {
    {Widget::FileList, {64, 124, 176, 243}}, {Widget::FileUp, {188, 116, 220, 148}},
    {Widget::FileDown, {188, 224, 220, 256}}, {Widget::FileName, {144, 268, 256, 284}},
    {Widget::FileOk, {64, 304, 144, 324}},   {Widget::FileCancel, {192, 304, 272, 324}},
};

// The other sides depend on the text of the buttons.
constexpr Place dialog_places[] = {
    {Widget::Yes, {200, 212, 200, 228}},
    {Widget::No, {376, 212, 376, 228}},
};

// DS:2370: the position of the letter, its image, and the position of the name.
constexpr std::int16_t logo_table[][4] = {
    {632, 14, 3, 640}, {629, 13, 0, 640}, {629, 11, 1, 640}, {620, 11, 2, 640},
    {602, 11, 3, 640}, {594, 13, 4, 640}, {593, 13, 0, 640}, {593, 11, 1, 632},
    {584, 11, 2, 626}, {566, 11, 3, 619}, {558, 13, 4, 612}, {557, 14, 0, 605},
    {557, 12, 1, 598}, {548, 12, 2, 591}, {530, 12, 3, 584}, {522, 14, 4, 577},
    {521, 14, 0, 570}, {521, 13, 1, 563}, {512, 13, 2, 557}, {495, 13, 3, 550},
    {487, 15, 4, 543}, {486, 14, 0, 536}, {486, 12, 1, 529}, {477, 12, 2, 522},
    {460, 12, 3, 515}, {451, 14, 4, 508}, {451, 14, 4, 508}, {451, 14, 5, 501},
    {451, 14, 5, 501}, {451, 14, 5, 501}, {451, 10, 6, 494}};
constexpr int logo_length = static_cast<int>(std::size(logo_table));
// The original waits for more than 126 interrupts of its timer, then for more than 6
// between two images, and draws them all. A tick of the game lasts 8 interrupts.
constexpr int logo_delay = 16;
// The whole logo then stayed there while the images of the parts were read from the disk
// (1DFF:17C6). This took a time that depended on the computer: two seconds here.
constexpr int logo_pause = 60;

std::span<const Place> places(const Session& session) {
    if (session.dialog()) {
        return std::span(dialog_places).first(session.dialog()->no.empty() ? 1 : 2);
    }
    switch (session.screen()) {
    case Session::Screen::Board: return board_places;
    case Session::Screen::Panel: return panel_places;
    case Session::Screen::Puzzles: return list_places;
    case Session::Screen::Files: return file_places;
    default: return {};
    }
}

bool shown(const Session& session, Widget widget) {
    switch (widget) {
    case Widget::Freeform: return !session.freeform();
    case Widget::Load:
    case Widget::Save: return session.freeform();
    default: return true;
    }
}

std::string level_name(int number) {
    return "L" + std::to_string(number) + ".LEV";
}

std::vector<std::uint16_t> todays_parts() {
    const std::chrono::year_month_day today{
        std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())};
    return freeform_types(static_cast<int>(static_cast<unsigned>(today.month())),
                          static_cast<int>(static_cast<unsigned>(today.day())));
}

bool is_machine(const std::filesystem::path& path) {
    return ascii_iequals(path.extension().string(), ".TIM");
}

} // namespace

Session::Session(const ResourceArchive& archive, SessionPaths paths)
    : archive_(archive), paths_(std::move(paths)) {
    // 1DFF:0F29: the original counts the files too.
    while (archive.find(level_name(puzzle_count_ + 1)) != nullptr) {
        ++puzzle_count_;
        titles_.push_back(load(puzzle_count_).puzzle_title.value_or(""));
    }
    if (puzzle_count_ == 0) {
        throw std::runtime_error("aucun puzzle dans les archives");
    }
    if (archive.find("PASSWORD.TXT") != nullptr) {
        passwords_ = Passwords(archive.load("PASSWORD.TXT"));
    }
    for (const auto& path : {paths_.progress, paths_.data / "TIM.CFG"}) {
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) {
            if (const auto saved = Progress::parse(read_file_bytes(path), puzzle_count_)) {
                progress_ = *saved;
                break;
            }
        }
    }
    if (archive.find("MEMOFNT8.FNT") != nullptr) {
        font_ = parse_font(archive.load("MEMOFNT8.FNT"));
    }
    show_logo();
}

Level Session::load(int number) const {
    return Level::parse(archive_.load(level_name(number)), LevelMode::Puzzle);
}

const std::string& Session::puzzle_title(int number) const {
    static const std::string none;
    return number >= 1 && number <= puzzle_count_ ? titles_[static_cast<std::size_t>(number - 1)]
                                                  : none;
}

void Session::save_progress() const {
    if (paths_.progress.empty()) {
        return;
    }
    try {
        std::filesystem::create_directories(paths_.progress.parent_path());
        write_file_bytes(paths_.progress, progress_.serialize(), true);
    } catch (const std::exception&) {
        // As the original: the game goes on, without a word.
    }
}

// ---- Title ----------------------------------------------------------------

void Session::show_logo() {
    screen_ = Screen::Logo;
    logo_ticks_ = 0;
    if (archive_.find("SIERRA.SCR") == nullptr) {
        show_title();
    }
}

// Negative before the first image; goes on after the last one.
int Session::logo_step() const {
    return logo_ticks_ - logo_delay;
}

std::optional<std::array<LogoImage, 2>> Session::logo_images() const {
    const int step = std::min(logo_step(), logo_length - 1);
    if (step < 0) {
        return std::nullopt;
    }
    constexpr int top = 0x19f;
    const auto& [x, y, image, name_x] = logo_table[step];
    return std::array{LogoImage{static_cast<std::size_t>(image), x, y + top},
                      LogoImage{7, name_x, 47 + top}};
}

void Session::show_title() {
    credits_music_ = initial_credits_music;
    start_show(false);
}

void Session::start_show(bool credits) {
    const auto name = credits ? "CREDITS.GKC" : "TITLE.GKC";
    if (archive_.find(name) == nullptr) {
        enter_puzzle(1);
        return;
    }
    screen_ = Screen::Title;
    credits_ = credits;
    if (show_) {
        sounds_.push_back(Sound::silence);
    }
    show_.emplace(Level::parse(archive_.load(name)));
    show_->reset();
    if (credits) {
        music_ = credits_music_;
        credits_music_ = credits_music_ == last_credits_music
                             ? first_credits_music
                             : static_cast<std::uint16_t>(credits_music_ + 1);
    } else {
        music_ = first_music;
    }
}

// ---- Opening --------------------------------------------------------------

void Session::reset_counters() { // 1000:24FA
    rolls_[0] = -4;
    rolls_[1] = 0;
}

void Session::enter_puzzle(int number) {
    const auto level = load(number);
    number_ = number;
    freeform_ = false;
    puzzle_.emplace(level, number);
    title_ = level.puzzle_title.value_or("");
    objective_ = level.puzzle_objective.value_or("");
    const auto bonus = level.bonus.value_or(Level::IndexPair{});
    bonuses_[0] = bonus.first;
    bonuses_[1] = bonus.second;
    music_ = level.music_track;
    first_bin_ = 0;
    replaying_ = false;
    reset_counters();
    show_panel();
}

void Session::enter_freeform(const Level* machine) {
    Level empty;
    empty.gravity = static_cast<std::uint16_t>(earth_gravity);
    empty.air_pressure = static_cast<std::uint16_t>(earth_air_pressure);
    empty.music_track = first_music;
    const auto& level = machine != nullptr ? *machine : empty;
    Puzzle opened(level, todays_parts());
    puzzle_.emplace(std::move(opened));
    freeform_ = true;
    title_ = "FREEFORM MODE";
    objective_ = "You can create any type of machine that you wish to in freeform mode.";
    score_ = 0;
    bonuses_[0] = bonuses_[1] = 0;
    music_ = level.music_track;
    first_bin_ = 0;
    replaying_ = false;
    reset_counters();
    show_panel();
}

void Session::open_puzzle(int number, bool on_board) {
    if (number < 1 || number > puzzle_count_) {
        throw std::runtime_error("puzzle introuvable: " + std::to_string(number));
    }
    enter_puzzle(number);
    if (on_board) {
        open_board();
    }
}

void Session::stop_machine() {
    if (puzzle_->status() == Puzzle::Status::Running) {
        sounds_.push_back(Sound::silence); // The tune of the victory, itself, ends.
    }
    puzzle_->stop();
}

void Session::show_panel() {
    screen_ = Screen::Panel;
    if (show_) {
        show_.reset();
        sounds_.push_back(Sound::silence);
    }
    puzzle_->return_to_bin();
    puzzle_->deselect();
    if (puzzle_->status() != Puzzle::Status::Editing) {
        stop_machine();
    }
}

void Session::open_board() {
    screen_ = Screen::Board;
}

void Session::ask(std::string title, std::string text, std::string yes, std::string no,
                  std::function<void(bool)> answer) {
    dialog_ = Dialog{std::move(title), std::move(text), std::move(yes), std::move(no),
                     std::move(answer)};
}

void Session::tell(std::string title, std::string text) {
    ask(std::move(title), std::move(text), "CONTINUE", "", {});
}

// ---- Cursor ---------------------------------------------------------------

Zone Session::zone(Widget widget) const {
    if (dialog_ && (widget == Widget::Yes || widget == Widget::No)) { // 24DE:08B8
        const auto width = [this](const std::string& text) {
            return font_ ? static_cast<int>(font_->text_width(text)) : 48;
        };
        if (widget == Widget::Yes) {
            return {200, 212, 216 + width(dialog_->yes), 228};
        }
        return {360 - ((width(dialog_->no) + 7) & ~7), 212, 376, 228};
    }
    for (const auto list : {std::span<const Place>(board_places), std::span<const Place>(panel_places),
                            std::span<const Place>(list_places), std::span<const Place>(file_places),
                            std::span<const Place>(dialog_places)}) {
        const auto found = std::ranges::find(list, widget, &Place::widget);
        if (found != list.end()) {
            return found->zone;
        }
    }
    return {0, 0, -1, -1};
}

Widget Session::hovered() const {
    for (const auto& place : places(*this)) {
        if (zone(place.widget).contains(cursor_) && shown(*this, place.widget)) {
            return place.widget;
        }
    }
    return Widget::None;
}

Point Session::center(Widget widget) const {
    const auto area = zone(widget);
    return {static_cast<std::int16_t>((area.left + area.right) / 2),
            static_cast<std::int16_t>((area.top + area.bottom) / 2)};
}

std::vector<Point> Session::stops() const {
    std::vector<Point> result;
    for (const auto& place : places(*this)) {
        if (shown(*this, place.widget) && place.widget != Widget::Preview) {
            result.push_back(center(place.widget));
        }
    }
    return result;
}

Point Session::next_widget(int direction) const {
    const auto all = stops();
    if (all.empty()) {
        return cursor_;
    }
    const auto count = all.size();
    const auto here = hovered();
    const auto found = here == Widget::None ? all.end() : std::ranges::find(all, center(here));
    if (found == all.end()) {
        return all[direction < 0 ? count - 1 : 0];
    }
    const auto index = static_cast<std::size_t>(found - all.begin());
    return all[(index + (direction < 0 ? count - 1 : 1)) % count];
}

void Session::point(Point cursor) {
    cursor_ = cursor;
    if (screen_ == Screen::Board && !dialog_ && puzzle_->status() == Puzzle::Status::Editing) {
        if (puzzle_->held()) {
            puzzle_->move_held(cursor);
        } else if (on_board(cursor)) {
            puzzle_->point_at(cursor);
        }
    }
    if (pressing_ && !dialog_ && (pressed_ == Widget::Gravity || pressed_ == Widget::AirPressure)) {
        set_slider(pressed_);
    }
}

void Session::click(Point cursor) {
    point(cursor);
    press();
    release();
}

void Session::release() {
    pressing_ = false;
    pressed_ = Widget::None;
}

void Session::press() {
    const auto widget = hovered();
    pressing_ = true;
    pressed_ = widget;
    held_ticks_ = 0;
    if (dialog_) {
        if (widget == Widget::Yes || widget == Widget::No) {
            pressing_ = false;
            answer(widget == Widget::Yes);
        }
        return;
    }
    if (typing_ && widget != Widget::PasswordField && widget != Widget::FileName) {
        // Leaving a field accepts it.
        typing_ = false;
        if (screen_ == Screen::Puzzles && !field_.empty()) {
            enter_password();
            return;
        }
    }
    switch (screen_) {
    case Screen::Logo:
    case Screen::Title: enter_puzzle(1); break;
    case Screen::Panel: press_panel(widget); break;
    case Screen::Puzzles: press_list(widget); break;
    case Screen::Board: press_board(widget); break;
    case Screen::Solved: ask_replay(); break;
    case Screen::Files: press_files(widget); break;
    case Screen::Finished: break;
    }
}

void Session::answer(bool yes) {
    const auto dialog = *std::exchange(dialog_, std::nullopt);
    if (dialog.answer) {
        dialog.answer(yes);
    }
}

void Session::menu() {
    if (dialog_) {
        answer(false);
        return;
    }
    switch (screen_) {
    case Screen::Logo:
    case Screen::Title: enter_puzzle(1); break;
    case Screen::Panel: open_board(); break;
    case Screen::Puzzles: leave_list(false); break;
    case Screen::Files:
        typing_ = false;
        show_panel();
        break;
    case Screen::Board:
        if (replaying_) {
            stop_machine();
            ask_replay();
        } else {
            show_panel();
        }
        break;
    case Screen::Solved: ask_replay(); break;
    case Screen::Finished: break;
    }
}

void Session::hold(Widget widget) {
    switch (widget) {
    case Widget::VolumeUp:
    case Widget::VolumeDown:
        if (held_ticks_ % 8 == 0) {
            change_volume(widget == Widget::VolumeUp ? 1 : -1);
        }
        break;
    case Widget::BinPrevious:
    case Widget::BinNext:
        if (held_ticks_ % 3 == 0) {
            turn_bin(widget == Widget::BinNext ? 1 : -1);
        }
        break;
    case Widget::ListUp:
        if (held_ticks_ % 4 == 0) {
            first_listed_ = std::max(first_listed_ - list_lines, 1);
        }
        break;
    case Widget::ListDown:
        if (held_ticks_ % 4 == 0 && first_listed_ + list_lines <= puzzle_count_) {
            first_listed_ += list_lines;
        }
        break;
    case Widget::FileUp:
        first_file_ = std::max(first_file_ - 1, 0);
        break;
    case Widget::FileDown:
        first_file_ = std::min(first_file_ + 1,
                               std::max(static_cast<int>(files_.size()) - file_lines, 0));
        break;
    default:
        break;
    }
}

// ---- Control panel (1DFF:2F13) --------------------------------------------

void Session::press_panel(Widget widget) {
    switch (widget) {
    case Widget::Play:
    case Widget::Preview:
        open_board();
        break;
    case Widget::VolumeUp:
    case Widget::VolumeDown:
        hold(widget);
        break;
    case Widget::Quit:
        ask("QUIT GAME", "Are you sure you want to quit the game?", "YES", "NO", [this](bool yes) {
            if (yes) {
                screen_ = Screen::Finished;
            }
        });
        break;
    case Widget::Restart:
        ask("RESTART LEVEL", "Are you sure you want to clear all parts and restart this level?",
            "YES", "NO", [this](bool yes) {
                if (yes) {
                    puzzle_->clear();
                    first_bin_ = 0;
                    open_board();
                }
            });
        break;
    case Widget::Freeform:
        ask("FREEFORM MODE", "Are you sure you want to enter freeform mode?", "YES", "NO",
            [this](bool yes) {
                if (yes) {
                    enter_freeform(nullptr);
                }
            });
        break;
    case Widget::Select: {
        const auto open_list = [this] {
            selected_puzzle_ = number_;
            first_listed_ = (number_ - 1) / list_lines * list_lines + 1;
            progress_.unlocked = std::max(progress_.unlocked, number_);
            score_before_list_ = score_;
            field_.clear();
            typing_ = false;
            screen_ = Screen::Puzzles;
        };
        if (!freeform_) {
            open_list();
            break;
        }
        ask("LEAVE FREEFORM MODE", "Are you sure you want to leave freeform mode?", "YES", "NO",
            [this, open_list](bool yes) {
                if (yes) {
                    enter_puzzle(number_);
                    open_list();
                }
            });
        break;
    }
    case Widget::Load:
    case Widget::Save:
        open_files(widget == Widget::Save);
        break;
    case Widget::Gravity:
        if (!freeform_) {
            tell("CAN'T CHANGE GRAVITY",
                 "You are only allowed to change the gravitational force in freeform mode.");
        } else {
            set_slider(widget);
        }
        break;
    case Widget::AirPressure:
        if (!freeform_) {
            tell("CAN'T CHANGE AIR PRESSURE",
                 "You are only allowed to change the air pressure in freeform mode.");
        } else {
            set_slider(widget);
        }
        break;
    default:
        break;
    }
}

void Session::set_slider(Widget widget) {
    const int range = widget == Widget::Gravity ? maximum_gravity : maximum_air_pressure;
    const auto value =
        static_cast<std::int16_t>(std::clamp((cursor_.x - 0x43) * range / 0xa0, 0, range));
    if (widget == Widget::Gravity) {
        puzzle_->set_gravity(value);
    } else {
        puzzle_->set_air_pressure(value);
    }
}

void Session::change_volume(int change) {
    const int volume = std::clamp(progress_.volume + change, 0, Progress::maximum_volume);
    if (volume != progress_.volume) {
        progress_.volume = volume;
        save_progress();
    }
}

// ---- Puzzle selection (1DFF:10C0) -----------------------------------------

void Session::press_list(Widget widget) {
    switch (widget) {
    case Widget::PuzzleList: {
        const int number = first_listed_ + (cursor_.y - list_top) / line_height;
        if (number > puzzle_count_) {
            break;
        }
        if (number > progress_.unlocked) {
            tell("NEED PASSWORD",
                 "You need to enter the correct password in order to try this puzzle.");
        } else if (number != selected_puzzle_) {
            selected_puzzle_ = number;
            if (number < number_) {
                score_ = 0;
            }
        }
        break;
    }
    case Widget::ListUp:
    case Widget::ListDown:
        hold(widget);
        break;
    case Widget::PasswordField:
        typing_ = true;
        break;
    case Widget::Accept:
        leave_list(true);
        break;
    default:
        break;
    }
}

void Session::enter_password() {
    typing_ = false;
    const auto number = passwords_.puzzle(field_);
    if (!number) {
        tell("BAD PASSWORD", "That is not a valid password.");
        return;
    }
    const auto score = score_of(field_);
    if (!score) {
        tell("SCORE CODE INVALID", "That score code is invalid.  Your score will be set to zero.");
    }
    score_ = score.value_or(0);
    selected_puzzle_ = std::min(*number, puzzle_count_);
    first_listed_ = (selected_puzzle_ - 1) / list_lines * list_lines + 1;
    if (progress_.unlocked < selected_puzzle_) {
        progress_.unlocked = selected_puzzle_;
        save_progress();
    }
}

void Session::leave_list(bool accept) {
    typing_ = false;
    if (accept && selected_puzzle_ != number_) {
        enter_puzzle(selected_puzzle_);
        return;
    }
    if (!accept) {
        score_ = score_before_list_;
    }
    show_panel();
}

void Session::type(char c) {
    if (dialog_) {
        // The first letter of a button, or Enter when there is only one.
        const char upper = ascii_upper(c);
        if (upper == dialog_->yes.front() || (c == '\r' && dialog_->no.empty())) {
            answer(true);
        } else if (!dialog_->no.empty() && upper == dialog_->no.front()) {
            answer(false);
        }
        return;
    }
    if (!typing_) {
        return;
    }
    const bool password = screen_ == Screen::Puzzles;
    if (c == '\b') {
        if (!field_.empty()) {
            field_.pop_back();
        }
    } else if (c == '\r') {
        typing_ = false;
        if (!password) {
            accept_file();
        } else if (!field_.empty()) {
            enter_password();
        }
    } else if (field_.size() < (password ? password_length : file_name_length)) {
        const char upper = ascii_upper(c);
        const bool letter = (upper >= 'A' && upper <= 'Z') || (upper >= '0' && upper <= '9');
        if (letter || upper == '-' || (!password && upper == '_')) {
            field_.push_back(upper);
        }
    }
}

// ---- Files of the freeform mode (1DFF:4C36) -------------------------------

void Session::open_files(bool saving) {
    saving_ = saving;
    files_.clear();
    std::vector<std::filesystem::path> directories{paths_.machines};
    if (!saving) {
        directories.push_back(paths_.data);
    }
    for (const auto& directory : directories) {
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
            const auto name = ascii_upper(entry.path().filename().string());
            if (is_machine(entry.path()) && entry.is_regular_file(error) &&
                std::ranges::find(files_, name) == files_.end()) {
                files_.push_back(name);
            }
        }
    }
    std::ranges::sort(files_);
    first_file_ = 0;
    field_.clear();
    typing_ = false;
    if (saving) {
        // Without a keyboard, a name must be ready.
        for (int i = 1; field_.empty() || std::ranges::find(files_, field_ + ".TIM") != files_.end();
             ++i) {
            field_ = "MACH" + std::to_string(i);
        }
    }
    screen_ = Screen::Files;
}

void Session::press_files(Widget widget) {
    switch (widget) {
    case Widget::FileList: {
        const auto line = static_cast<std::size_t>(first_file_ + (cursor_.y - file_top) / line_height);
        if (line < files_.size()) {
            field_ = files_[line].substr(0, files_[line].size() - 4);
        }
        break;
    }
    case Widget::FileUp:
    case Widget::FileDown:
        hold(widget);
        break;
    case Widget::FileName:
        typing_ = true;
        break;
    case Widget::FileOk:
        accept_file();
        break;
    case Widget::FileCancel:
        show_panel();
        break;
    default:
        break;
    }
}

std::optional<std::filesystem::path> Session::find_machine(const std::string& name) const {
    for (const auto& directory : {paths_.machines, paths_.data}) {
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
            if (ascii_iequals(entry.path().filename().string(), name)) {
                return entry.path();
            }
        }
    }
    return std::nullopt;
}

void Session::accept_file() {
    if (field_.empty()) {
        show_panel();
        return;
    }
    const auto name = field_ + ".TIM";
    if (!saving_) {
        load_machine(name);
        return;
    }
    if (std::ranges::find(files_, name) == files_.end()) {
        save_machine(name);
        return;
    }
    ask("OVERWRITE FILE", "File already exists.  Do you want to overwrite it?", "YES", "NO",
        [this, name](bool yes) {
            if (yes) {
                save_machine(name);
            }
        });
}

void Session::load_machine(const std::string& name) {
    const auto path = find_machine(name);
    if (!path) {
        tell("FILE ERROR", "Unable to open that file for loading.");
        return;
    }
    try {
        const auto level = Level::parse(read_file_bytes(*path));
        enter_freeform(&level);
    } catch (const std::exception&) {
        tell("WRONG FORMAT", "That file has not been saved in 'The Incredible Machine' format.");
    }
}

void Session::save_machine(const std::string& name) {
    try {
        std::filesystem::create_directories(paths_.machines);
        write_file_bytes(paths_.machines / name,
                         serialize_level(to_level(puzzle_->simulation(), music_)), true);
        show_panel();
    } catch (const std::exception&) {
        tell("FILE ERROR", "Unable to open that file for saving.");
    }
}

// ---- Board (1DFF:18D2 and 1000:12AB) --------------------------------------

std::vector<Session::Bin> Session::bin() const {
    std::vector<Bin> result;
    const auto& parts = puzzle_->bin();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (result.empty() || result.back().type != parts[i].part_type) {
            result.push_back({parts[i].part_type, i, 0});
        }
        ++result.back().count;
    }
    return result;
}

void Session::press_board(Widget widget) {
    if (puzzle_->status() == Puzzle::Status::Running) {
        run_or_stop();
        return;
    }
    switch (widget) {
    case Widget::Run:
        if (!puzzle_->held()) {
            run_or_stop();
        }
        return;
    case Widget::BinPrevious:
    case Widget::BinNext:
        hold(widget);
        return;
    case Widget::Bin0:
    case Widget::Bin1:
    case Widget::Bin2:
    case Widget::Bin3:
    case Widget::Bin4: {
        if (puzzle_->held()) {
            put_back();
            return;
        }
        const auto groups = bin();
        const auto index =
            first_bin_ + static_cast<std::size_t>(widget) - static_cast<std::size_t>(Widget::Bin0);
        if (index < groups.size()) {
            puzzle_->take_from_bin(groups[index].first);
            puzzle_->move_held(cursor_);
            turn_bin(0);
        }
        return;
    }
    default:
        break;
    }
    if (!on_board(cursor_)) {
        return;
    }
    if (puzzle_->held()) {
        if (!puzzle_->drop(cursor_) && !puzzle_->path().empty()) {
            put_back(); // 1DFF:1F90: a belt or a rope that is tied to nothing.
        }
        puzzle_->point_at(cursor_);
    } else {
        puzzle_->use_handle(cursor_);
    }
}

void Session::turn_bin(int direction) {
    if (screen_ != Screen::Board) {
        return;
    }
    const auto count = bin().size();
    if (direction > 0) { // 1DFF:2D47: after the last page, the first one.
        first_bin_ += bin_slots;
        if (first_bin_ >= count) {
            first_bin_ = 0;
        }
    } else if (direction < 0) { // 1DFF:2CD8
        if (first_bin_ > 0) {
            first_bin_ -= std::min<std::size_t>(first_bin_, bin_slots);
        } else if (count > 0) {
            first_bin_ = (count - 1) / bin_slots * bin_slots;
        }
    }
    if (first_bin_ >= count && count > 0) {
        first_bin_ = count - 1;
    }
}

void Session::put_back() {
    if (screen_ == Screen::Board && puzzle_->held()) {
        puzzle_->return_to_bin();
        turn_bin(0);
    }
}

void Session::run_or_stop() {
    if (dialog_) {
        return;
    }
    if (screen_ == Screen::Panel) {
        open_board();
    }
    if (screen_ != Screen::Board) {
        return;
    }
    if (puzzle_->status() == Puzzle::Status::Editing) {
        put_back();
        if (puzzle_->run()) {
            count_bonuses(true);
        }
    } else {
        stop_machine();
        if (replaying_) {
            ask_replay();
        }
    }
}

void Session::flip(bool vertically) {
    if (screen_ == Screen::Board && !dialog_) {
        puzzle_->flip(vertically);
        point(cursor_);
    }
}

void Session::resize(int columns, int rows) {
    if (screen_ == Screen::Board && !dialog_) {
        puzzle_->resize(columns, rows);
        point(cursor_);
    }
}

void Session::give_up() {
    if (screen_ == Screen::Board && !dialog_ && !freeform_ && !replaying_ &&
        puzzle_->status() == Puzzle::Status::Running) {
        stop_machine();
        solved();
    }
}

void Session::show_version() {
    if (screen_ == Screen::Panel && !dialog_) {
        tell("VERSION NUMBER", "This is version 1.00 of 'The Incredible Machine.'");
    }
}

// 1000:2510. The first bonus melts while the machine is being built, faster when it is
// high; the second one loses a point each time the machine is started again.
void Session::count_bonuses(bool running) {
    if ((!running || rolls_[0] != 0) && bonuses_[0] != 0) {
        rolls_[0] += bonuses_[0] > 4000 ? 4 : bonuses_[0] > 3000 ? 3 : bonuses_[0] > 1800 ? 2 : 1;
        if (rolls_[0] > digit_height) {
            rolls_[0] = 0;
            --bonuses_[0];
        }
    }
    if ((running || rolls_[1] != 0) && bonuses_[1] != 0) {
        if (++rolls_[1] > digit_height) {
            rolls_[1] = 0;
            --bonuses_[1];
        }
    }
}

// ---- Victory (1000:2710) --------------------------------------------------

void Session::solved() {
    if (replaying_) {
        ask_replay();
        return;
    }
    points_ = bonuses_[0] + bonuses_[1];
    score_ += static_cast<std::uint32_t>(points_);
    bonuses_[0] = bonuses_[1] = 0;
    rolls_[0] = -4;
    rolls_[1] = -9;
    password_.clear();
    if (number_ < puzzle_count_) {
        password_ = with_score(passwords_.after(number_), score_);
        last_password_ = password_;
    }
    sounds_.push_back(Sound::silence);
    sounds_.push_back(Sound::solved);
    screen_ = Screen::Solved;
}

void Session::ask_replay() {
    screen_ = Screen::Board;
    const bool last = number_ >= puzzle_count_;
    ask(last ? "SOLVED ALL PUZZLES" : "REPLAY SOLUTION",
        last ? "Wow!!  INCREDIBLE Job!!!  You have solved all of the puzzles!!  Advance will take "
               "you to freeform mode."
             : "Do you want to advance to the next puzzle or replay your solution to this puzzle?",
        "REPLAY", "ADVANCE", [this](bool replay) {
            stop_machine();
            replaying_ = replay;
            if (replay) {
                puzzle_->run();
            } else {
                advance();
            }
        });
}

void Session::advance() {
    if (number_ >= puzzle_count_) {
        enter_freeform(nullptr);
        return;
    }
    if (progress_.unlocked <= number_) {
        progress_.unlocked = number_ + 1;
        save_progress();
    }
    enter_puzzle(number_ + 1);
}

// ---------------------------------------------------------------------------

void Session::tick() {
    if (screen_ == Screen::Logo) {
        ++logo_ticks_;
        const int step = logo_step();
        if (step >= 0 && step < logo_length && logo_table[step][2] == 0) {
            sounds_.push_back(Sound::bounce);
        }
        if (step == logo_length - 1) {
            sounds_.push_back(Sound::solved);
        } else if (step >= logo_length - 1 + logo_pause) {
            show_title();
        }
        return;
    }
    if (screen_ == Screen::Title) {
        show_->step();
        std::ranges::copy(show_->sounds(), std::back_inserter(sounds_));
        if (show_->steps() > (credits_ ? credits_steps : title_steps)) {
            start_show(!credits_);
        }
        return;
    }
    if (pressing_ && !dialog_ && pressed_ != Widget::None) {
        ++held_ticks_;
        if (hovered() == pressed_) {
            hold(pressed_);
        }
    }
    if (screen_ != Screen::Board || dialog_) {
        return;
    }
    if (puzzle_->status() == Puzzle::Status::Running) {
        puzzle_->step();
        std::ranges::copy(puzzle_->simulation().sounds(), std::back_inserter(sounds_));
        if (puzzle_->status() == Puzzle::Status::Solved) {
            solved();
        }
    } else if (!replaying_) {
        count_bonuses(false);
    }
}

std::vector<Sound> Session::take_sounds() {
    return std::exchange(sounds_, {});
}

bool Session::running() const {
    return screen_ == Screen::Title ||
           (screen_ == Screen::Board && !dialog_ && puzzle_->status() == Puzzle::Status::Running);
}

std::vector<Sound> Session::lasting_sounds() const {
    if (!running()) {
        return {};
    }
    return screen_ == Screen::Title ? show_->lasting() : puzzle_->simulation().lasting();
}

} // namespace tim
