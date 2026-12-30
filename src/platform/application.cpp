#include "application.h"

#include "audio_output.h"
#include "core/bitmap.h"
#include "core/file_io.h"
#include "core/palette.h"
#include "core/resource.h"
#include "game/simulation.h"
#include "game_screen.h"
#include "level_renderer.h"
#include "sdl_support.h"
#include "update/http_get.h"
#include "updates.h"

#include <SDL.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace tim {
namespace {

bool has_suffix(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           ascii_iequals(value.substr(value.size() - suffix.size()), suffix);
}

void run_smoke_test(const ApplicationOptions& options) {
    SdlGuard sdl;
    auto window = make_window(false, true);
    auto renderer = make_renderer(window.get(), true);
    for (std::size_t frame = 0; frame < options.frames; ++frame) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                return;
            }
        }
        SDL_SetRenderDrawColor(renderer.get(), 12, 18, 28, 255);
        SDL_RenderClear(renderer.get());
        SDL_SetRenderDrawColor(renderer.get(), 80, 160, 200, 255);
        const SDL_Rect rectangle{20, 20, 120, 80};
        SDL_RenderFillRect(renderer.get(), &rectangle);
        SDL_RenderPresent(renderer.get());
    }
}

void set_fullscreen(SDL_Window* window, bool fullscreen) {
    if (SDL_SetWindowFullscreen(window, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) {
        throw std::runtime_error(sdl_error("SDL_SetWindowFullscreen"));
    }
}

class Viewer {
public:
    explicit Viewer(const ApplicationOptions& options)
        : options_(options),
          window_(make_window(options.fullscreen, options.screenshot.has_value())),
          renderer_(make_renderer(window_.get(), options.screenshot.has_value())),
          controller_(options.screenshot ? ControllerPtr{} : open_controller()),
          fullscreen_(options.fullscreen) {
        if (options.level_file) {
            open_level();
        } else {
            archive_.emplace(ResourceArchive::open(options.data_directory));
            collect_resources();
            load_palette();
            load_bitmap();
        }
        if (options.screenshot) {
            return;
        }
        std::cout << "Commandes: flèches=navigation, Espace=image suivante, "
                     "F/Alt+Entrée=plein écran, Échap=quitter.\n";
    }

    void run() {
        if (options_.screenshot) {
            save_screenshot(renderer_.get(), *options_.screenshot, [this] { render(); });
            return;
        }
        bool running = true;
        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                running = handle_event(event);
                if (!running) {
                    break;
                }
            }
            render();
            SDL_RenderPresent(renderer_.get());
            SDL_Delay(16);
        }
    }

private:
    void render() {
        update_scaling(renderer_.get());
        if (level_) {
            render_level();
        } else {
            render_bitmap();
        }
    }

    // A level file remains viewable without the archives, as plain outlines.
    void open_level() {
        const auto& path = *options_.level_file;
        const bool is_file = std::filesystem::is_regular_file(path);
        try {
            archive_.emplace(ResourceArchive::open(options_.data_directory));
        } catch (const std::exception& error) {
            if (!is_file) {
                throw;
            }
            std::cerr << "Sprites indisponibles, contours seulement: " << error.what() << '\n';
        }
        level_renderer_.emplace(renderer_.get(), archive_ ? &*archive_ : nullptr);
        if (is_file) {
            show_level(Level::parse(read_file_bytes(path)));
            level_name_ = path.filename().string();
        } else {
            levels_ = level_names(*archive_);
            const auto found = std::ranges::find_if(levels_, [&path](const std::string& name) {
                return ascii_iequals(name, path.string());
            });
            if (found == levels_.end()) {
                throw std::runtime_error("niveau introuvable: " + path.string());
            }
            level_index_ = static_cast<std::size_t>(found - levels_.begin());
            load_archive_level();
        }
        update_level_title();
    }

    void load_archive_level() {
        level_name_ = levels_[level_index_];
        show_level(load_level(*archive_, level_name_));
        selected_part_ = 0;
    }

    void show_level(Level level) {
        machine_.emplace(level);
        level_ = std::move(level);
    }

    void cycle_level(int direction) {
        if (levels_.empty()) {
            return;
        }
        level_index_ = step(level_index_, direction, levels_.size());
        load_archive_level();
        update_level_title();
    }

    static std::size_t step(std::size_t index, int direction, std::size_t count) {
        return (index + (direction < 0 ? count - 1 : 1)) % count;
    }

    const Part* selected_level_part() const {
        if (!level_) {
            return nullptr;
        }
        std::size_t index = selected_part_;
        if (index < level_->static_parts.size()) {
            return &level_->static_parts[index];
        }
        index -= level_->static_parts.size();
        if (index < level_->moving_parts.size()) {
            return &level_->moving_parts[index];
        }
        index -= level_->moving_parts.size();
        if (level_->bin_parts && index < level_->bin_parts->size()) {
            return &(*level_->bin_parts)[index];
        }
        return nullptr;
    }

    std::size_t level_part_count() const {
        if (!level_) {
            return 0;
        }
        return level_->static_parts.size() + level_->moving_parts.size() +
               (level_->bin_parts ? level_->bin_parts->size() : 0);
    }

    void collect_resources() {
        for (const auto& entry : archive_->entries()) {
            if (has_suffix(entry.resource_name, ".BMP") ||
                has_suffix(entry.resource_name, ".SCR")) {
                bitmaps_.push_back(&entry);
            }
        }
        if (bitmaps_.empty()) {
            throw std::runtime_error("aucune ressource .BMP ou .SCR dans RESOURCE.MAP");
        }
        collect_palettes();

        bitmap_index_ = 0;
        if (!options_.resource_name.empty()) {
            const auto found = std::find_if(bitmaps_.begin(), bitmaps_.end(),
                [this](const ResourceEntry* entry) {
                    return ascii_iequals(entry->resource_name, options_.resource_name);
                });
            if (found == bitmaps_.end()) {
                throw std::runtime_error("image introuvable: " + options_.resource_name);
            }
            bitmap_index_ = static_cast<std::size_t>(found - bitmaps_.begin());
        }
    }

    void collect_palettes() {
        for (const auto& entry : archive_->entries()) {
            if (has_suffix(entry.resource_name, ".PAL")) {
                palettes_.push_back(&entry);
            }
        }
        if (palettes_.empty()) {
            throw std::runtime_error("aucune ressource .PAL dans RESOURCE.MAP");
        }
        select_palette("TIM.PAL");
    }

    bool select_palette(std::string_view name) {
        for (std::size_t i = 0; i < palettes_.size(); ++i) {
            if (ascii_iequals(palettes_[i]->resource_name, name)) {
                palette_index_ = i;
                return true;
            }
        }
        return false;
    }

    // SIERRA.BMP and SIERRA.SCR come with SIERRA.PAL; everything else uses TIM.PAL.
    void select_palette_for(std::string_view image_name) {
        const std::string stem(image_name.substr(0, image_name.rfind('.')));
        if (!select_palette(stem + ".PAL")) {
            select_palette("TIM.PAL");
        }
        load_palette();
    }

    void load_palette() {
        std::string last_error;
        for (std::size_t attempt = 0; attempt < palettes_.size(); ++attempt) {
            const auto index = (palette_index_ + attempt) % palettes_.size();
            try {
                palette_ = parse_vga_palette(archive_->load(palettes_[index]->resource_name));
                palette_index_ = index;
                return;
            } catch (const std::exception& error) {
                last_error = error.what();
            }
        }
        throw std::runtime_error("impossible de décoder une palette VGA: " + last_error);
    }

    BitmapSet decode_image(const ResourceEntry& entry) const {
        if (has_suffix(entry.resource_name, ".SCR")) {
            BitmapSet result;
            result.images.push_back(decode_scr(archive_->load(entry.resource_name)));
            return result;
        }
        return decode_bmp(archive_->load(entry.resource_name));
    }

    // Undecodable resources are skipped in the direction of travel; always
    // skipping forward would trap "previous" in front of them.
    void load_bitmap(int direction = 1) {
        std::string last_error;
        for (std::size_t attempt = 0; attempt < bitmaps_.size(); ++attempt) {
            const auto distance = direction < 0 ? bitmaps_.size() - attempt : attempt;
            const auto index = (bitmap_index_ + distance) % bitmaps_.size();
            try {
                auto decoded = decode_image(*bitmaps_[index]);
                if (decoded.images.empty()) {
                    throw FormatError("BMP sans sous-image");
                }
                bitmaps_decoded_ = std::move(decoded);
                bitmap_index_ = index;
                image_index_ = 0;
                select_palette_for(bitmaps_[index]->resource_name);
                update_texture();
                update_bitmap_title();
                return;
            } catch (const std::exception& error) {
                last_error = bitmaps_[index]->resource_name + ": " + error.what();
                std::cerr << "Ressource ignorée: " << last_error << '\n';
            }
        }
        throw std::runtime_error("impossible de décoder une image: " + last_error);
    }

    void update_texture() {
        texture_ = make_texture(renderer_.get(), bitmaps_decoded_.images.at(image_index_), palette_);
    }

    void update_bitmap_title() {
        const auto& entry = *bitmaps_[bitmap_index_];
        const auto title = entry.resource_name + " — image " +
                           std::to_string(image_index_ + 1) + "/" +
                           std::to_string(bitmaps_decoded_.images.size()) + " — palette " +
                           palettes_[palette_index_]->resource_name;
        SDL_SetWindowTitle(window_.get(), title.c_str());
    }

    void update_level_title() {
        const auto* part = selected_level_part();
        std::string title = level_name_ + " — " +
                            std::to_string(level_part_count()) + " pièces";
        if (level_->bin_parts &&
            selected_part_ >= level_->static_parts.size() + level_->moving_parts.size()) {
            title += " — bac";
        }
        if (part) {
            title += " — type " + std::to_string(part->part_type) + " @ " +
                     std::to_string(part->original_pos.first) + "," +
                     std::to_string(part->original_pos.second);
        }
        SDL_SetWindowTitle(window_.get(), title.c_str());
    }

    void cycle_bitmap(int direction) {
        bitmap_index_ = step(bitmap_index_, direction, bitmaps_.size());
        load_bitmap(direction);
    }

    void cycle_palette(int direction) {
        palette_index_ = step(palette_index_, direction, palettes_.size());
        load_palette();
        update_texture();
        update_bitmap_title();
    }

    void cycle_image() {
        if (bitmaps_decoded_.images.empty()) {
            return;
        }
        image_index_ = (image_index_ + 1) % bitmaps_decoded_.images.size();
        update_texture();
        update_bitmap_title();
    }

    void cycle_part(int direction) {
        const auto count = level_part_count();
        if (count == 0) {
            return;
        }
        selected_part_ = step(selected_part_, direction, count);
        update_level_title();
    }

    void toggle_fullscreen() {
        fullscreen_ = !fullscreen_;
        set_fullscreen(window_.get(), fullscreen_);
    }

    bool handle_event(const SDL_Event& event) {
        if (event.type == SDL_QUIT) {
            return false;
        }
        if (event.type == SDL_KEYDOWN) {
            const auto key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) {
                return false;
            }
            if (key == SDLK_f || (key == SDLK_RETURN && (event.key.keysym.mod & KMOD_ALT))) {
                toggle_fullscreen();
                return true;
            }
            if (event.key.repeat) {
                return true;
            }
            if (level_) {
                if (key == SDLK_LEFT) cycle_part(-1);
                if (key == SDLK_RIGHT) cycle_part(1);
                if (key == SDLK_UP) cycle_level(-1);
                if (key == SDLK_DOWN) cycle_level(1);
            } else {
                if (key == SDLK_LEFT) cycle_bitmap(-1);
                if (key == SDLK_RIGHT) cycle_bitmap(1);
                if (key == SDLK_UP) cycle_palette(-1);
                if (key == SDLK_DOWN) cycle_palette(1);
                if (key == SDLK_SPACE || key == SDLK_TAB) cycle_image();
            }
        }
        if (event.type == SDL_CONTROLLERBUTTONDOWN) {
            const auto button = event.cbutton.button;
            if (button == SDL_CONTROLLER_BUTTON_START) {
                return false;
            }
            if (level_) {
                if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) cycle_part(-1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) cycle_part(1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) cycle_level(-1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) cycle_level(1);
            } else {
                if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) cycle_bitmap(-1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) cycle_bitmap(1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) cycle_palette(-1);
                if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) cycle_palette(1);
                if (button == SDL_CONTROLLER_BUTTON_A) cycle_image();
            }
        }
        if (event.type == SDL_CONTROLLERAXISMOTION &&
            event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
            const auto value = event.caxis.value;
            if (std::abs(value) < 8000) {
                axis_active_ = false;
            } else if (!axis_active_ && std::abs(value) > 16000) {
                axis_active_ = true;
                if (level_) {
                    cycle_part(value < 0 ? -1 : 1);
                } else {
                    cycle_bitmap(value < 0 ? -1 : 1);
                }
            }
        }
        return true;
    }

    void render_bitmap() {
        SDL_SetRenderDrawColor(renderer_.get(), 12, 18, 28, 255);
        SDL_RenderClear(renderer_.get());
        if (texture_) {
            const auto& image = bitmaps_decoded_.images[image_index_];
            const auto horizontal = static_cast<double>(screen_width) / image.width;
            const auto vertical = static_cast<double>(screen_height) / image.height;
            auto scale = std::min(horizontal, vertical);
            if (scale >= 1.0) {
                scale = std::floor(scale);
            }
            SDL_Rect destination{
                static_cast<int>((screen_width - image.width * scale) / 2),
                static_cast<int>((screen_height - image.height * scale) / 2),
                std::max(1, static_cast<int>(image.width * scale)),
                std::max(1, static_cast<int>(image.height * scale)),
            };
            SDL_RenderCopy(renderer_.get(), texture_.get(), nullptr, &destination);
        }
    }

    void render_level() {
        SDL_SetRenderDrawColor(renderer_.get(), 18, 24, 32, 255);
        SDL_RenderClear(renderer_.get());
        SDL_SetRenderDrawColor(renderer_.get(), 32, 42, 52, 255);
        for (int x = 0; x < screen_width; x += 32) {
            SDL_RenderDrawLine(renderer_.get(), x, 0, x, screen_height);
        }
        for (int y = 0; y < screen_height; y += 32) {
            SDL_RenderDrawLine(renderer_.get(), 0, y, screen_width, y);
        }

        level_renderer_->draw_board_background();
        level_renderer_->draw_machine(*machine_);
        // Bin parts are not on the board: their stored position is only shown
        // while they are selected.
        if (const auto* part = selected_level_part()) {
            level_renderer_->draw_outline(*part, SDL_Color{255, 220, 80, 255});
        }
        const SDL_Color text_color{235, 235, 235, 255};
        int y = screen_height - 60;
        for (const auto& text : {level_->puzzle_title, level_->puzzle_objective}) {
            if (text) {
                y = level_renderer_->draw_text(*text, 8, y, screen_width - 8, text_color) + 4;
            }
        }
    }

    const ApplicationOptions& options_;
    WindowPtr window_;
    RendererPtr renderer_;
    TexturePtr texture_;
    ControllerPtr controller_;
    std::optional<ResourceArchive> archive_;
    std::optional<LevelRenderer> level_renderer_;
    std::optional<Level> level_;
    std::optional<Simulation> machine_; // As stored in the level, never run.
    std::vector<const ResourceEntry*> bitmaps_;
    std::vector<const ResourceEntry*> palettes_;
    std::vector<std::string> levels_;
    std::string level_name_;
    BitmapSet bitmaps_decoded_;
    Palette palette_{};
    std::size_t bitmap_index_ = 0;
    std::size_t palette_index_ = 0;
    std::size_t image_index_ = 0;
    std::size_t selected_part_ = 0;
    std::size_t level_index_ = 0;
    bool fullscreen_ = false;
    bool axis_active_ = false;
};

// 12 for L12.LEV or for 12.
int puzzle_number(std::string_view name) {
    if (!name.empty() && ascii_upper(name.front()) == 'L') {
        name.remove_prefix(1);
    }
    int number = 0;
    const auto end = name.data() + name.size();
    const auto [stop, error] = std::from_chars(name.data(), end, number);
    if (error != std::errc{} ||
        (stop != end && !ascii_iequals(std::string_view(stop, end), ".LEV"))) {
        throw std::runtime_error("puzzle introuvable: " + std::string(name));
    }
    return number;
}

SessionPaths session_paths(const ApplicationOptions& options) {
    SessionPaths paths;
    paths.data = options.data_directory;
    if (options.screenshot) {
        return paths; // Nothing is read nor written elsewhere.
    }
    if (options.save_directory) {
        paths.machines = *options.save_directory;
    } else if (char* directory = SDL_GetPrefPath("", "tim-recomp")) {
        paths.machines = std::filesystem::path(reinterpret_cast<const char8_t*>(directory));
        SDL_free(directory);
    } else {
        std::cerr << sdl_error("SDL_GetPrefPath") << "; la progression ne sera pas conservée.\n";
        return paths;
    }
    paths.progress = paths.machines / "TIM.CFG";
    return paths;
}

// On a handheld, this log is all there is to understand a problem.
void log_display(SDL_Renderer* renderer) {
    SDL_version version{};
    SDL_GetVersion(&version);
    SDL_RendererInfo info{};
    SDL_GetRendererInfo(renderer, &info);
    int width = 0;
    int height = 0;
    SDL_GetRendererOutputSize(renderer, &width, &height);
    const char* driver = SDL_GetCurrentVideoDriver();
    std::cout << "Affichage: SDL " << int{version.major} << '.' << int{version.minor} << '.'
              << int{version.patch} << ", " << (driver ? driver : "?") << ", "
              << (info.name ? info.name : "?") << ", " << width << 'x' << height << std::endl;
}

// Time spent on each picture, without the waiting time.
class FrameTimes {
public:
    void add(double seconds) {
        ++count_;
        total_ += seconds;
        longest_ = std::max(longest_, seconds);
        slow_ += seconds > 1.0 / 30 ? 1 : 0;
    }

    void log() const {
        if (count_ != 0) {
            std::cout << "Images: " << count_ << ", moyenne " << 1000 * total_ / count_
                      << " ms, maximum " << 1000 * longest_ << " ms, plus de 33 ms: " << slow_
                      << '\n';
        }
    }

private:
    std::size_t count_ = 0;
    std::size_t slow_ = 0;
    double total_ = 0;
    double longest_ = 0;
};

void open_page(const std::string& url) {
#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (SDL_OpenURL(url.c_str()) == 0) {
        return;
    }
#endif
    std::cerr << "Page à ouvrir: " << url << '\n';
}

// Removes what the last update left, then gets ready for the next one. Nothing is asked to
// the network here.
void prepare_updates(std::optional<Updates>& updates, const ApplicationOptions& options,
                     const std::filesystem::path& settings_directory) {
    const char* const suffix = platform_archive_suffix();
    if (suffix == nullptr) {
        return; // The releases have no archive for this system.
    }
    if (!options.executable.empty() &&
        clean_after_update(options.executable.parent_path()) != 0) {
        std::cerr << "Fichiers de la version précédente encore utilisés.\n";
    }
    if (options.offline || !parse_version(options.version)) {
        return;
    }
    Updates::Setup setup;
    setup.hooks.fetch = [](const std::string& url) { return http_get(url); };
    setup.hooks.download = [](const auto& url, const auto& file, auto size, const auto& progress) {
        return http_download(url, file, size, progress);
    };
    setup.version = options.version;
    setup.executable = options.executable;
    setup.suffix = suffix;
    if (!settings_directory.empty()) {
        setup.settings = settings_directory / "tim-recomp.cfg";
    }
    setup.open_page = open_page;
    updates.emplace(std::move(setup));
}

bool run_game(const ApplicationOptions& options) {
    const auto archive = ResourceArchive::open(options.data_directory);
    const bool hidden = options.screenshot.has_value();
    const auto window = make_window(options.fullscreen, hidden);
    const auto renderer = make_renderer(window.get(), hidden);
    const auto controller = hidden ? ControllerPtr{} : open_controller();
    const auto paths = session_paths(options);
    GameScreen game(renderer.get(), archive, paths);
    if (options.puzzle) {
        game.session().open_puzzle(puzzle_number(*options.puzzle), hidden);
    }
    if (options.screenshot) {
        save_screenshot(renderer.get(), *options.screenshot, [&game] { game.render(); });
        return false;
    }
    log_display(renderer.get());
    AudioOutput audio(archive);
    std::optional<Updates> updates;
    prepare_updates(updates, options, paths.machines);
    FrameTimes times;
    SDL_ShowCursor(SDL_DISABLE); // The game draws its own.
    bool fullscreen = options.fullscreen;
    bool running = true;
    std::string title;
    auto last = std::chrono::steady_clock::now();
    while (running && !game.finished() && !(updates && updates->restarts())) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            const bool key = event.type == SDL_KEYDOWN;
            const auto symbol = key ? event.key.keysym.sym : SDLK_UNKNOWN;
            if (event.type == SDL_QUIT) {
                running = false;
            } else if (symbol == SDLK_F11 ||
                       (symbol == SDLK_RETURN && (event.key.keysym.mod & KMOD_ALT) != 0)) {
                if (event.key.repeat == 0) {
                    fullscreen = !fullscreen;
                    set_fullscreen(window.get(), fullscreen);
                }
            } else if (updates && symbol == SDLK_u && !game.session().dialog() &&
                       game.session().screen() == Session::Screen::Panel) {
                updates->show(game.session());
            } else {
                game.handle_event(event);
            }
        }
        const auto now = std::chrono::steady_clock::now();
        game.update(std::chrono::duration<double>(now - last).count());
        last = now;
        if (updates) {
            updates->update(game.session());
            game.set_notice(updates->notice());
        }
        audio.update(game.session());
        if (title != game.title()) {
            title = game.title();
            SDL_SetWindowTitle(window.get(), title.c_str());
        }
        update_scaling(renderer.get());
        game.render();
        SDL_RenderPresent(renderer.get());
        times.add(std::chrono::duration<double>(std::chrono::steady_clock::now() - now).count());
        SDL_Delay(8);
    }
    times.log();
    if (updates && updates->restarts()) {
        return true;
    }
    // As the original when it goes back to DOS.
    std::cout << "\nThanks for playing 'The Incredible Machine'.\n";
    if (const auto& password = game.session().last_password(); !password.empty()) {
        std::cout << "The last password given to you was:  " << password << '\n';
    }
    return false;
}

} // namespace

bool run_application(const ApplicationOptions& options) {
    if (options.smoke_test) {
        run_smoke_test(options);
        return false;
    }
    const SdlGuard sdl;
    if (options.viewer || options.level_file || !options.resource_name.empty()) {
        Viewer viewer(options);
        viewer.run();
        return false;
    }
    return run_game(options);
}

} // namespace tim
