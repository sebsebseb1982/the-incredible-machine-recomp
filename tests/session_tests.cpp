// Goes through the screens of the original with real clicks. Needs the data of the
// game: tim-session-tests DATA_DIRECTORY

#include "core/file_io.h"
#include "game/session.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using tim::Point;
using tim::Session;
using tim::Widget;
using Screen = tim::Session::Screen;

void require(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

// A directory of its own, removed at the end.
class Folder {
public:
    Folder() : path_(std::filesystem::temp_directory_path() / "tim-session-tests") {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

Point point(int x, int y) {
    return {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
}

void click(Session& session, Widget widget) {
    const auto zone = session.zone(widget);
    session.click(point((zone.left + zone.right) / 2, (zone.top + zone.bottom) / 2));
}

void type(Session& session, const std::string& text) {
    for (const char c : text) {
        session.type(c);
    }
}

void answer(Session& session, const std::string& title, Widget button) {
    require(session.dialog() && session.dialog()->title == title, "expected: " + title);
    click(session, button);
}

void take(Session& session, std::uint16_t type) {
    const auto bin = session.bin();
    const auto found = std::ranges::find(bin, type, &Session::Bin::type);
    require(found != bin.end(), "part not in the bin");
    const auto place = static_cast<std::size_t>(found - bin.begin());
    while (session.first_bin() / Session::bin_slots != place / Session::bin_slots) {
        click(session, Widget::BinNext);
    }
    const auto slot = static_cast<int>(place - session.first_bin());
    click(session, static_cast<Widget>(static_cast<int>(Widget::Bin0) + slot));
    require(session.puzzle().held() && session.puzzle().held()->part_type == type, "wrong part");
}

void check_opening(Session& session) {
    require(session.screen() == Screen::Logo, "no logo");
    // Every image is shown, and the last one stays for a while.
    std::vector<int> places;
    int last_ticks = 0;
    for (int i = 0; i < 200; ++i) {
        session.tick();
        if (session.screen() != Screen::Logo) {
            break;
        }
        if (const auto images = session.logo_images()) {
            const int place = images->back().x;
            if (places.empty() || places.back() != place) {
                places.push_back(place);
            }
            last_ticks += place == 494 ? 1 : 0;
        }
    }
    require(places.size() == 22 && places.front() == 640 && places.back() == 494,
            "images of the logo skipped");
    require(last_ticks >= 30, "logo cut short");
    require(session.screen() == Screen::Title && !session.shows_credits(), "no title");
    const auto music = session.music();
    for (int i = 0; i < 0x120; ++i) {
        session.tick();
    }
    require(session.shows_credits() && session.music() != music, "no credits");
    for (int i = 0; i < 0x160; ++i) {
        session.tick();
    }
    require(session.screen() == Screen::Title && !session.shows_credits(), "no title again");
    require(!session.take_sounds().empty(), "silent title");
    session.click(point(300, 200));
    require(session.screen() == Screen::Panel && session.number() == 1, "no first puzzle");
}

void check_panel(Session& session) {
    // Both sliders are locked in the puzzles.
    click(session, Widget::Gravity);
    answer(session, "CAN'T CHANGE GRAVITY", Widget::Yes);
    click(session, Widget::AirPressure);
    answer(session, "CAN'T CHANGE AIR PRESSURE", Widget::Yes);
    require(!session.dialog(), "dialog still there");

    const int volume = session.progress().volume;
    click(session, Widget::VolumeDown);
    require(session.progress().volume == volume - 1, "same volume");
    click(session, Widget::VolumeUp);
    require(session.progress().volume == volume, "volume not back");

    click(session, Widget::Quit);
    answer(session, "QUIT GAME", Widget::No);
    require(session.screen() == Screen::Panel, "panel closed");
    session.show_version();
    answer(session, "VERSION NUMBER", Widget::Yes);
    // Every button can be reached without a mouse.
    for (std::size_t i = 0; i < session.stops().size(); ++i) {
        session.point(session.next_widget(1));
        require(session.hovered() != Widget::None, "nothing under the cursor");
    }
}

void check_passwords(Session& session) {
    click(session, Widget::Select);
    require(session.screen() == Screen::Puzzles, "no list");
    session.click(point(100, 0x4c + 10 * 4 + 2)); // Puzzle 5.
    answer(session, "NEED PASSWORD", Widget::Yes);

    click(session, Widget::PasswordField);
    type(session, "nothing\r");
    answer(session, "BAD PASSWORD", Widget::Yes);
    for (int i = 0; i < 30; ++i) {
        click(session, Widget::PasswordField);
        session.type('\b');
    }
    // Leaves with the first puzzle still there.
    session.menu();
    require(session.screen() == Screen::Panel && session.number() == 1, "puzzle changed");
}

// Builds in the first puzzle with the handles, then solves it.
void check_board(Session& session, const std::filesystem::path& progress) {
    click(session, Widget::Play);
    require(session.screen() == Screen::Board, "no board");
    const int bonus = session.building_bonus();
    for (int i = 0; i < 200; ++i) {
        session.tick();
    }
    require(session.building_bonus() < bonus, "the first bonus does not melt");

    constexpr std::uint16_t ramp = 2;
    const auto ramps = [&] {
        std::size_t count = 0;
        for (const auto& group : session.bin()) {
            count += group.type == ramp ? group.count : 0;
        }
        return count;
    };
    const auto before = ramps();
    take(session, ramp);
    session.click(point(300, 200));
    require(!session.puzzle().held(), "part refused");
    if (before > 0) {
        session.point(point(300, 200));
        const auto selection = session.puzzle().selection();
        require(selection.body != tim::no_body, "nothing selected");
        // The dustbin, at the top left.
        session.click(point(selection.position.x - 4, selection.position.y - 4));
        require(ramps() == before, "part not recycled");
    }
    // A belt that is tied to nothing goes back into the bin.
    take(session, 8);
    session.click(point(80, 296));
    require(session.puzzle().path().size() == 1, "belt refused");
    session.click(point(400, 250));
    require(!session.puzzle().held(), "belt still in hand");

    // The second bonus loses a point each time the machine starts.
    const int running = session.running_bonus();
    click(session, Widget::Run);
    require(session.running(), "not running");
    for (int i = 0; i < 30; ++i) {
        session.tick();
    }
    session.click(point(300, 200));
    require(!session.running(), "still running");
    for (int i = 0; i < 30; ++i) {
        session.tick();
    }
    require(session.running_bonus() == running - 1, "wrong second bonus");

    const auto points = session.building_bonus() + session.running_bonus();
    click(session, Widget::Run);
    session.give_up();
    require(session.screen() == Screen::Solved && std::abs(session.points() - points) <= 1,
            "wrong points");
    const auto password = session.password();
    session.click(point(300, 200));
    answer(session, "REPLAY SOLUTION", Widget::Yes);
    require(session.replaying() && session.running(), "no replay");
    session.menu();
    answer(session, "REPLAY SOLUTION", Widget::No);
    require(session.number() == 2 && session.progress().unlocked == 2, "same puzzle");
    require(std::filesystem::exists(progress), "progress not saved");

    // The password brings back both the puzzle and the score.
    const auto score = session.score();
    click(session, Widget::Select);
    click(session, Widget::PuzzleList);
    if (session.dialog()) {
        click(session, Widget::Yes);
    }
    session.click(point(100, 0x4c + 2)); // Puzzle 1: the score is lost.
    require(session.score() == 0, "score kept");
    click(session, Widget::PasswordField);
    type(session, password + "\r");
    require(!session.dialog() && session.selected_puzzle() == 2 && session.score() == score,
            "password refused");
    click(session, Widget::Accept);
    require(session.number() == 2 && session.screen() == Screen::Panel, "wrong puzzle");
}

void check_freeform(Session& session, const std::filesystem::path& machines) {
    click(session, Widget::Freeform);
    answer(session, "FREEFORM MODE", Widget::Yes);
    require(session.freeform() && session.screen() == Screen::Panel, "no freeform mode");
    const auto zone = session.zone(Widget::Gravity);
    session.click(point(zone.right, zone.top + 4));
    require(session.puzzle().simulation().gravity() > 0x1f0, "gravity not changed");

    click(session, Widget::Play);
    const auto types = session.bin().size();
    int x = 60;
    for (const std::uint16_t type : {2, 11, 13}) {
        take(session, type);
        session.click(point(x, 150));
        x += 150;
        require(!session.puzzle().held(), "part refused");
    }
    require(session.bin().size() == types, "the bin got empty");
    session.menu();

    // Saved, then found again as it was.
    const auto count = session.puzzle().simulation().bodies().size();
    click(session, Widget::Save);
    click(session, Widget::FileName);
    for (int i = 0; i < 8; ++i) {
        session.type('\b');
    }
    type(session, "My_Test1");
    click(session, Widget::FileOk);
    require(session.screen() == Screen::Panel && !session.dialog(), "machine not saved");
    const auto file = machines / "MY_TEST1.TIM";
    require(std::filesystem::exists(file), "no file");
    click(session, Widget::Restart);
    answer(session, "RESTART LEVEL", Widget::Yes);
    require(session.puzzle().simulation().fixed().empty() &&
                session.puzzle().simulation().moving().empty(),
            "board not cleared");
    session.menu();
    click(session, Widget::Load);
    const auto line = std::ranges::find(session.files(), "MY_TEST1.TIM") - session.files().begin();
    require(line < Session::file_lines, "file not listed");
    session.click(point(100, 0x7c + 10 * static_cast<int>(line) + 2));
    click(session, Widget::FileOk);
    require(!session.dialog() && session.puzzle().simulation().bodies().size() == count,
            "machine not loaded");

    // Saving over it needs a confirmation.
    click(session, Widget::Save);
    session.click(point(100, 0x7c + 2));
    click(session, Widget::FileOk);
    answer(session, "OVERWRITE FILE", Widget::No);
    click(session, Widget::FileCancel);

    // Something else than a machine.
    const std::string text = "not a machine";
    tim::write_file_bytes(machines / "AAA.TIM", tim::Bytes(text.begin(), text.end()));
    click(session, Widget::Load);
    session.click(point(100, 0x7c + 2));
    click(session, Widget::FileOk);
    answer(session, "WRONG FORMAT", Widget::Yes);
    session.menu();

    click(session, Widget::Select);
    answer(session, "LEAVE FREEFORM MODE", Widget::Yes);
    require(session.screen() == Screen::Puzzles && !session.freeform(), "still in freeform mode");
    click(session, Widget::Accept);
    click(session, Widget::Quit);
    answer(session, "QUIT GAME", Widget::Yes);
    require(session.screen() == Screen::Finished, "still there");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: tim-session-tests DATA_DIRECTORY\n";
        return 2;
    }
    try {
        const auto archive = tim::ResourceArchive::open(argv[1]);
        const Folder folder;
        // Not the data directory: it would add the machines and the progress of its owner.
        const tim::SessionPaths paths{folder.path() / "machines", folder.path() / "TIM.CFG",
                                      folder.path() / "data"};
        {
            Session session(archive, paths);
            check_opening(session);
            check_panel(session);
            check_passwords(session);
            check_board(session, paths.progress);
            check_freeform(session, paths.machines);
        }
        const Session again(archive, paths);
        require(again.progress().unlocked == 2, "progress not read");
        // The progress of a DOS copy is taken over, but never written there. Its
        // RESOURCE.CFG is about sound cards.
        const auto dos = folder.path() / "dos";
        std::filesystem::create_directories(dos);
        tim::write_file_bytes(dos / "TIM.CFG", tim::Bytes{0x2f, 0, 2, 0});
        tim::write_file_bytes(dos / "RESOURCE.CFG", tim::Bytes{2, 2, 0});
        const Session taken(archive, {folder.path() / "new", folder.path() / "new" / "TIM.CFG", dos});
        require(taken.progress() == tim::Progress{47, 2}, "DOS progress not taken over");
        // The last puzzle leads to the freeform mode.
        Session last(archive, {});
        last.open_puzzle(last.puzzle_count(), true);
        last.run_or_stop();
        last.give_up();
        require(last.password().empty(), "password after the last puzzle");
        last.click(point(300, 200));
        answer(last, "SOLVED ALL PUZZLES", Widget::No);
        require(last.freeform(), "no freeform mode at the end");
        std::cout << "session tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "session test failed: " << error.what() << '\n';
        return 1;
    }
}
