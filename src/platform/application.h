#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace tim {

struct ApplicationOptions {
    std::filesystem::path data_directory = std::filesystem::current_path();
    // A .TIM file, or the name of a level stored in the archives (L1.LEV).
    std::optional<std::filesystem::path> level_file;
    // Puzzle to open directly (L12.LEV or 12), instead of the title.
    std::optional<std::string> puzzle;
    // Where the progress and the machines are saved, instead of the usual place.
    std::optional<std::filesystem::path> save_directory;
    bool viewer = false; // Shows the resources instead of the game.
    // Renders one frame off screen into this new BMP file, then exits.
    std::optional<std::filesystem::path> screenshot;
    std::string resource_name;
    bool fullscreen = false;
    bool smoke_test = false;
    std::size_t frames = 60;
    std::string version;              // Of this program: only a release looks for updates.
    std::filesystem::path executable; // Its file, empty when unknown.
    bool offline = false;             // Never looks for updates.
};

// True when an update was installed: the program must start again.
bool run_application(const ApplicationOptions& options);

} // namespace tim
