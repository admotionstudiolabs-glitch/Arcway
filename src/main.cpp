#include "launcher.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
template<class T, void (*Destroy)(T*)>
using SdlPtr = std::unique_ptr<T, decltype(Destroy)>;

void snapshot(SDL_Renderer* renderer, const std::string& path) {
    int width, height;
    if (SDL_GetRendererOutputSize(renderer, &width, &height) != 0)
        throw std::runtime_error(SDL_GetError());
    SdlPtr<SDL_Surface, SDL_FreeSurface> surface(
        SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888),
        SDL_FreeSurface);
    if (!surface ||
        SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888,
                             surface->pixels, surface->pitch) != 0 ||
        SDL_SaveBMP(surface.get(), path.c_str()) != 0)
        throw std::runtime_error(SDL_GetError());
}
}

int main(int argc, char** argv) {
#ifdef __APPLE__
    bool windowed = true;
#else
    bool windowed = false;
#endif
    bool test = false;
    std::string output;
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (flag == "--windowed") windowed = true;
        else if (flag == "--self-test") test = true;
        else if (flag == "--snapshot" && i + 1 < argc) output = argv[++i];
        else {
            std::cerr << "Usage: arcway [--windowed | --snapshot FILE | --self-test]\n";
            return 2;
        }
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    struct SdlCleanup { ~SdlCleanup() { SDL_Quit(); } } cleanup;

    try {
        const bool preview = windowed || test || !output.empty();
        const Uint32 flags = test || !output.empty() ? SDL_WINDOW_HIDDEN
            : windowed ? SDL_WINDOW_RESIZABLE
            : SDL_WINDOW_BORDERLESS | SDL_WINDOW_MAXIMIZED;
        SdlPtr<SDL_Window, SDL_DestroyWindow> window(
            SDL_CreateWindow("Arcway", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             arcway::width, arcway::height, flags), SDL_DestroyWindow);
        if (!window) throw std::runtime_error(SDL_GetError());
        SDL_SetWindowMinimumSize(window.get(), 640, 360);
#ifdef __linux__
        // The dashboard redraws on input and does not need OpenGL to show the first frame.
        SdlPtr<SDL_Renderer, SDL_DestroyRenderer> renderer(
            SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE), SDL_DestroyRenderer);
#else
        SdlPtr<SDL_Renderer, SDL_DestroyRenderer> renderer(
            SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_ACCELERATED), SDL_DestroyRenderer);
        if (!renderer) renderer.reset(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE));
#endif
        if (!renderer || SDL_RenderSetLogicalSize(renderer.get(), arcway::width, arcway::height) != 0)
            throw std::runtime_error(SDL_GetError());
        SDL_SetRenderDrawBlendMode(renderer.get(), SDL_BLENDMODE_BLEND);

        const char* overrideAssets = std::getenv("ARCWAY_ASSETS");
        auto assets = overrideAssets ? std::filesystem::path(overrideAssets)
                                    : std::filesystem::path("/usr/share/arcway/assets");
#ifdef __APPLE__
        if (preview && !overrideAssets) {
            std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
            if (base) assets = std::filesystem::path(base.get()) / "assets";
        }
#endif
        arcway::Launcher launcher(renderer.get(), assets, preview);
        if (test) return launcher.selfTest() ? 0 : 1;
        if (!output.empty()) {
            launcher.draw();
            snapshot(renderer.get(), output);
            return 0;
        }
        bool redraw = true;
        while (launcher.running()) {
            SDL_Event event;
            if (SDL_WaitEventTimeout(&event, launcher.mouseMode() ? 16 : 32)) {
                do { redraw = launcher.handle(event) || redraw; } while (SDL_PollEvent(&event));
            }
            redraw = launcher.tick() || redraw;
            if (redraw) {
                launcher.draw();
                SDL_RenderPresent(renderer.get());
                redraw = false;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "Arcway: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
