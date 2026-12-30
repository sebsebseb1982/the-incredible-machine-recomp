#include "sdl_support.h"

#include "exit_hotkey.h"

#include <iostream>
#include <stdexcept>
#include <vector>

namespace tim {

SdlGuard::SdlGuard() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        throw std::runtime_error(sdl_error("SDL_Init"));
    }
    // Windows.Gaming.Input crashes on its own thread when the program ends soon after it
    // started; the other back ends see the same controllers. (No constant in SDL 2.0.12.)
    SDL_SetHint("SDL_JOYSTICK_WGI", "0");
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "Manette indisponible: " << SDL_GetError() << '\n';
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    watch_exit_hotkey();
}

SdlGuard::~SdlGuard() {
    SDL_Quit();
}

std::string sdl_error(const char* operation) {
    return std::string(operation) + ": " + SDL_GetError();
}

WindowPtr make_window(bool fullscreen, bool hidden) {
    auto flags = static_cast<Uint32>(SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    if (hidden) {
        flags |= SDL_WINDOW_HIDDEN;
    }
    WindowPtr window(SDL_CreateWindow("The Incredible Machine — RECOMP", SDL_WINDOWPOS_CENTERED,
                                      SDL_WINDOWPOS_CENTERED, 2 * screen_width, 2 * screen_height,
                                      flags));
    if (!window) {
        throw std::runtime_error(sdl_error("SDL_CreateWindow"));
    }
    return window;
}

RendererPtr make_renderer(SDL_Window* window, bool software_only) {
    const auto flags = software_only ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_ACCELERATED;
    RendererPtr renderer(SDL_CreateRenderer(window, -1, flags));
    if (!renderer && !software_only) {
        renderer.reset(SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE));
    }
    if (!renderer) {
        throw std::runtime_error(sdl_error("SDL_CreateRenderer"));
    }
    SDL_RenderSetLogicalSize(renderer.get(), screen_width, screen_height);
    return renderer;
}

// Whole-number scaling keeps pixels even, but on a small screen it would crop the
// 640x480 canvas or leave most of the display unused.
void update_scaling(SDL_Renderer* renderer) {
    int width = 0;
    int height = 0;
    if (SDL_GetRendererOutputSize(renderer, &width, &height) != 0) {
        return;
    }
    const bool integer = width >= 2 * screen_width && height >= 2 * screen_height;
    if (SDL_RenderGetIntegerScale(renderer) != (integer ? SDL_TRUE : SDL_FALSE)) {
        SDL_RenderSetIntegerScale(renderer, integer ? SDL_TRUE : SDL_FALSE);
    }
}

TexturePtr make_texture(SDL_Renderer* renderer, const IndexedBitmap& image,
                        const Palette& palette) {
    std::vector<Rgba8> rgba(image.pixels.size());
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        if (image.pixels[i]) {
            rgba[i] = palette[*image.pixels[i]];
        }
    }
    static_assert(sizeof(Rgba8) == 4, "Rgba8 doit contenir quatre octets");
    TexturePtr texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888,
                                         SDL_TEXTUREACCESS_STATIC, image.width, image.height));
    if (!texture) {
        throw std::runtime_error(sdl_error("SDL_CreateTexture"));
    }
    if (SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND) != 0) {
        throw std::runtime_error(sdl_error("SDL_SetTextureBlendMode"));
    }
    if (SDL_UpdateTexture(texture.get(), nullptr, rgba.data(),
                          static_cast<int>(image.width * sizeof(Rgba8))) != 0) {
        throw std::runtime_error(sdl_error("SDL_UpdateTexture"));
    }
    return texture;
}

ControllerPtr open_controller() {
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (!SDL_IsGameController(i)) {
            continue;
        }
        ControllerPtr controller(SDL_GameControllerOpen(i));
        if (controller) {
            const char* name = SDL_GameControllerName(controller.get());
            std::cout << "Manette: " << (name ? name : "?") << std::endl;
            return controller;
        }
    }
    std::cout << "Manette: aucune (" << SDL_NumJoysticks() << " joystick)" << std::endl;
    return nullptr;
}

void save_screenshot(SDL_Renderer* renderer, const std::filesystem::path& path,
                     const std::function<void()>& render) {
    if (std::filesystem::exists(path)) {
        throw std::runtime_error("le fichier existe déjà: " + path.string());
    }
    const TexturePtr target(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                              SDL_TEXTUREACCESS_TARGET, screen_width,
                                              screen_height));
    if (!target || SDL_SetRenderTarget(renderer, target.get()) != 0) {
        throw std::runtime_error(sdl_error("SDL_SetRenderTarget"));
    }
    render();
    const SurfacePtr surface(SDL_CreateRGBSurfaceWithFormat(0, screen_width, screen_height, 32,
                                                            SDL_PIXELFORMAT_ARGB8888));
    if (!surface || SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888,
                                         surface->pixels, surface->pitch) != 0) {
        throw std::runtime_error(sdl_error("SDL_RenderReadPixels"));
    }
    SDL_SetRenderTarget(renderer, nullptr);
    if (SDL_SaveBMP(surface.get(), path.string().c_str()) != 0) {
        throw std::runtime_error(sdl_error("SDL_SaveBMP"));
    }
    std::cout << "screenshot=" << path.string() << '\n';
}

} // namespace tim
