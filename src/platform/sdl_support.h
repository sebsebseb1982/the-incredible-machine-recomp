#pragma once

#include "core/bitmap.h"
#include "core/palette.h"

#include <SDL.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace tim {

inline constexpr int screen_width = 640;
inline constexpr int screen_height = 480;

struct SdlGuard {
    SdlGuard();
    ~SdlGuard();
    SdlGuard(const SdlGuard&) = delete;
    SdlGuard& operator=(const SdlGuard&) = delete;
};

template <auto function>
struct SdlDelete {
    template <typename T>
    void operator()(T* object) const { function(object); }
};

using WindowPtr = std::unique_ptr<SDL_Window, SdlDelete<SDL_DestroyWindow>>;
using RendererPtr = std::unique_ptr<SDL_Renderer, SdlDelete<SDL_DestroyRenderer>>;
using TexturePtr = std::unique_ptr<SDL_Texture, SdlDelete<SDL_DestroyTexture>>;
using SurfacePtr = std::unique_ptr<SDL_Surface, SdlDelete<SDL_FreeSurface>>;
using ControllerPtr = std::unique_ptr<SDL_GameController, SdlDelete<SDL_GameControllerClose>>;

std::string sdl_error(const char* operation);

WindowPtr make_window(bool fullscreen, bool hidden);
// Draws on a screen_width x screen_height canvas, whatever the window size.
RendererPtr make_renderer(SDL_Window* window, bool software_only);
void update_scaling(SDL_Renderer* renderer);
TexturePtr make_texture(SDL_Renderer* renderer, const IndexedBitmap& image, const Palette& palette);
ControllerPtr open_controller();

// Draws one frame off screen and writes it in a new BMP file.
void save_screenshot(SDL_Renderer* renderer, const std::filesystem::path& path,
                     const std::function<void()>& render);

} // namespace tim
