#include "launcher.hpp"
#include "controller_pointer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <spawn.h>
#include <stdexcept>
#include <sys/wait.h>
#include <utility>

extern char** environ;

namespace arcway {
namespace fs = std::filesystem;
namespace {
constexpr SDL_Color white{245, 249, 242, 255};
constexpr SDL_Color soft{180, 195, 188, 255};
constexpr SDL_Color mint{204, 241, 157, 255};
constexpr SDL_Color separator{140, 172, 156, 81};
constexpr int visibleRows = 5;

struct Tile {
    const char* label;
    const char* heading;
    const char* description;
    const char* button;
    Icon icon;
};

constexpr std::array<Tile, 6> tiles{{
    {"Game Library", "Game Library", "Find and launch games installed on this system.", "Open library", Icon::Games},
    {"Files", "Files", "Browse your files and connected drives.", "Open files", Icon::Files},
    {"Web", "Web Browser", "Browse the web and play browser games.", "Open browser", Icon::Web},
    {"Settings", "Settings", "Manage sound, display, Wi-Fi and Bluetooth.", "Open settings", Icon::Settings},
    {"Terminal", "Terminal", "Open a shell for Linux commands.", "Open terminal", Icon::Terminal},
    {"Power", "Power", "Suspend, restart, shut down or sign out.", "Power options", Icon::Power}
}};

constexpr SDL_Rect tileRect(int index) { return {64 + 194 * index, 154, 182, 182}; }
constexpr SDL_Rect detailPanel{64, 373, 1152, 212};
constexpr SDL_Rect heroButton{90, 518, 204, 43};
constexpr SDL_Rect backButton{64, 130, 122, 38};
constexpr SDL_Rect rowRect(int index) { return {64, 259 + index * 67, 788, 59}; }

SDL_Texture* loadBitmap(SDL_Renderer* renderer, const fs::path& path) {
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> bitmap(
        SDL_LoadBMP(path.c_str()), SDL_FreeSurface);
    SDL_Texture* texture = bitmap ? SDL_CreateTextureFromSurface(renderer, bitmap.get()) : nullptr;
    if (!texture) throw std::runtime_error(path.string() + ": " + SDL_GetError());
    return texture;
}

bool hit(const SDL_Rect& rect, int x, int y) {
    const SDL_Point point{x, y};
    return SDL_PointInRect(&point, &rect);
}

std::string clockText() {
    const auto now = std::time(nullptr);
    const auto* local = std::localtime(&now);
    char text[16]{};
    if (local) std::strftime(text, sizeof text, "%H:%M", local);
    return text;
}

std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

std::string trimCr(std::string value) {
    if (!value.empty() && value.back() == '\r') value.pop_back();
    return value;
}

std::vector<Row> gameLibrary() {
    const auto home = env("HOME");
    const auto dataHome = env("XDG_DATA_HOME");
    std::vector<fs::path> roots;
    if (!dataHome.empty()) roots.push_back(fs::path(dataHome) / "applications");
    else if (!home.empty()) roots.push_back(fs::path(home) / ".local/share/applications");
    auto dataDirs = env("XDG_DATA_DIRS");
    if (dataDirs.empty()) dataDirs = "/usr/local/share:/usr/share";
    for (std::size_t start = 0; start < dataDirs.size();) {
        auto end = dataDirs.find(':', start);
        auto directory = dataDirs.substr(start, end - start);
        if (!directory.empty()) roots.push_back(fs::path(directory) / "applications");
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::vector<Row> games;
    std::set<std::string> seen;
    for (const auto& root : roots) {
        if (!root.is_absolute()) continue;
        std::error_code error;
        fs::directory_iterator entries(root, fs::directory_options::skip_permission_denied, error);
        for (; !error && entries != fs::directory_iterator(); entries.increment(error)) {
            const auto file = entries->path();
            std::error_code typeError;
            if (file.extension() != ".desktop" || !entries->is_regular_file(typeError) ||
                !seen.insert(file.filename().string()).second) continue;
            std::ifstream entry(file);
            bool group = false, game = false, hidden = false, executable = false, webGame = false;
            std::string name, type;
            for (std::string line; std::getline(entry, line);) {
                line = trimCr(std::move(line));
                if (!line.empty() && line.front() == '[') {
                    if (group) break;
                    group = line == "[Desktop Entry]";
                }
                if (!group) continue;
                if (line.rfind("Name=", 0) == 0) name = line.substr(5);
                if (line.rfind("Type=", 0) == 0) type = line.substr(5);
                if (line.rfind("Exec=", 0) == 0) executable = line.size() > 5;
                if (line.rfind("X-Arcway-URL=", 0) == 0) webGame = true;
                if (line.rfind("Categories=", 0) == 0)
                    game = (";" + line.substr(11) + ";").find(";Game;") != std::string::npos;
                if (line == "Hidden=true" || line == "NoDisplay=true") hidden = true;
            }
            if (game && !hidden && executable && type == "Application" && !name.empty()) {
                games.push_back({name, webGame ? "Browser game" : "Installed game",
                    {"gio", "launch", file.string()}, {}, true});
                if (file == fs::path("/usr/share/applications/openarena.desktop") &&
                    fs::exists("/usr/local/bin/arcway-openarena")) {
                    games.back().command = {"/usr/local/bin/arcway-openarena"};
                    games.push_back({"OpenArena (local match)", "Start a match against bots",
                        {"/usr/local/bin/arcway-openarena", "+set", "g_gametype", "0", "+map",
                            "aggressor", "+addbot", "sarge", "2"}, {}, true});
                }
            }
        }
    }
    std::sort(games.begin(), games.end(), [](const Row& a, const Row& b) { return a.label < b.label; });
    return games;
}

Action keyAction(SDL_Keycode key) {
    switch (key) {
        case SDLK_LEFT: case SDLK_a: return Action::Left;
        case SDLK_RIGHT: case SDLK_d: return Action::Right;
        case SDLK_UP: case SDLK_w: return Action::Up;
        case SDLK_DOWN: case SDLK_s: return Action::Down;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: return Action::Accept;
        case SDLK_ESCAPE: case SDLK_BACKSPACE: return Action::Back;
        case SDLK_HOME: return Action::Home;
        default: return Action::None;
    }
}

Action buttonAction(Uint8 button) {
    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return Action::Left;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return Action::Right;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return Action::Up;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return Action::Down;
        case SDL_CONTROLLER_BUTTON_A: return Action::Accept;
        case SDL_CONTROLLER_BUTTON_B: return Action::Back;
        case SDL_CONTROLLER_BUTTON_GUIDE: return Action::Home;
        default: return Action::None;
    }
}

}

Launcher::Launcher(SDL_Renderer* renderer, const fs::path& assets,
                   bool preview)
    : renderer_(renderer), preview_(preview), clock_(clockText()) {
    if (!preview_) windowFocused_ = (SDL_GetWindowFlags(SDL_RenderGetWindow(renderer_)) & SDL_WINDOW_INPUT_FOCUS) != 0;
    for (auto name : {"mono", "small", "body", "label", "section", "hero"}) loadFont(assets, name);
    sky_ = loadBitmap(renderer_, assets / "sky.bmp");
    for (std::size_t i = 0; i < tileArt_.size(); ++i)
        tileArt_[i] = loadBitmap(renderer_, assets / ("tile-" + std::to_string(i) + ".bmp"));
    for (int i = 0; i < SDL_NumJoysticks(); ++i) connect(i);
}

Launcher::~Launcher() {
    desktopPointer_.stop();
    pointerController_.reset();
    while (!controllers_.empty()) disconnect(controllers_.begin()->first);
    for (auto& entry : fonts_) SDL_DestroyTexture(entry.second.texture);
    for (auto texture : tileArt_) SDL_DestroyTexture(texture);
    SDL_DestroyTexture(sky_);
}

void Launcher::connect(int index) {
    if (!SDL_IsGameController(index)) return;
    auto* handle = SDL_GameControllerOpen(index);
    if (!handle) return;
    const auto id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(handle));
    if (id < 0 || !controllers_.emplace(id, Controller{handle}).second) {
        SDL_GameControllerClose(handle);
        return;
    }
    if (controllers_.size() == 1) preferController(controllers_.at(id));
}

void Launcher::disconnect(SDL_JoystickID id) {
    const auto entry = controllers_.find(id);
    if (entry == controllers_.end()) return;
    if (pointerController_ == id) stopDesktopPointer(SDL_GetTicks64());
    SDL_GameControllerClose(entry->second.handle);
    controllers_.erase(entry);
    if (controllers_.empty()) controllerPrimary_ = false;
    else if (controllerPrimary_) preferController(controllers_.begin()->second);
}

void Launcher::preferController(const Controller& device) {
    controllerPrimary_ = true;
    controllerType_ = SDL_GameControllerGetType(device.handle);
    pointerTravel_ = 0;
}

void Launcher::toggleDesktopPointer(SDL_JoystickID id, const Controller& device, Uint64 now) {
    if (desktopPointer_.active()) {
        stopDesktopPointer(now);
        return;
    }
    if (const char* error = desktopPointer_.start(pointerControls(device.handle), now)) {
        status_ = error;
    } else {
        pointerController_ = id;
        for (auto& entry : controllers_) entry.second.direction = Action::None;
        status_ = "Controller mouse on. Tap Share / View again to exit.";
    }
    statusUntil_ = now + 6000;
}

void Launcher::stopDesktopPointer(Uint64 now) {
    desktopPointer_.stop();
    pointerController_.reset();
    status_ = "Controller mouse off.";
    statusUntil_ = now + 2500;
}

void Launcher::raiseDashboard() {
    action(Action::Home);
    auto* window = SDL_RenderGetWindow(renderer_);
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(window);
    SDL_RaiseWindow(window);
}

bool Launcher::handle(const SDL_Event& event) {
    switch (event.type) {
        case SDL_QUIT:
            running_ = false;
            return true;
        case SDL_KEYDOWN: {
            if (desktopPointer_.active() && event.key.keysym.sym == SDLK_ESCAPE) {
                stopDesktopPointer(SDL_GetTicks64());
                return true;
            }
            const auto input = keyAction(event.key.keysym.sym);
            if (input == Action::None) return false;
            if (!desktopPointer_.active()) controllerPrimary_ = false;
            if (!event.key.repeat || (input != Action::Accept && input != Action::Back))
                action(input);
            return true;
        }
        case SDL_MOUSEMOTION: {
            const bool changedInput = controllerPrimary_ && !desktopPointer_.active();
            if (changedInput) {
                pointerTravel_ += std::abs(event.motion.xrel) + std::abs(event.motion.yrel);
                if (pointerTravel_ < 12) return false;
                controllerPrimary_ = false;
            }
            const int selected = selected_;
            const int row = row_;
            pointer(event.motion.x, event.motion.y, false);
            return changedInput || selected != selected_ || row != row_;
        }
        case SDL_MOUSEBUTTONDOWN:
            if (!desktopPointer_.active()) controllerPrimary_ = false;
            if (event.button.button == SDL_BUTTON_LEFT) pointer(event.button.x, event.button.y, true);
            if (event.button.button == SDL_BUTTON_RIGHT && (!desktopPointer_.active() || page_ != Page::Home))
                action(Action::Back);
            return true;
        case SDL_MOUSEWHEEL: {
            if (!desktopPointer_.active()) controllerPrimary_ = false;
            const int direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
            if (event.wheel.y != 0 && page_ != Page::Home)
                action(event.wheel.y * direction > 0 ? Action::Up : Action::Down);
            return true;
        }
        case SDL_CONTROLLERDEVICEADDED:
            connect(event.cdevice.which);
            return true;
        case SDL_CONTROLLERDEVICEREMOVED:
            disconnect(event.cdevice.which);
            return true;
        case SDL_CONTROLLERBUTTONDOWN: {
#ifdef __linux__
            if (pointerController_ == event.cbutton.which) {
                if (event.cbutton.button == SDL_CONTROLLER_BUTTON_B) {
                    if (windowFocused_) action(Action::Back);
                    else desktopPointer_.tapKey(DesktopKey::Escape);
                    return true;
                }
                if (event.cbutton.button == SDL_CONTROLLER_BUTTON_X) {
                    desktopPointer_.tapKey(DesktopKey::Tab);
                    return true;
                }
            }
#endif
            const auto device = controllers_.find(event.cbutton.which);
            const auto input = buttonAction(event.cbutton.button);
            if (desktopPointer_.active() || !windowFocused_ || device == controllers_.end() ||
                input == Action::None) return false;
            preferController(device->second);
            action(input);
            return true;
        }
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) windowFocused_ = true;
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                windowFocused_ = false;
                for (auto& entry : controllers_) entry.second.direction = Action::None;
            }
            return true;
        case SDL_CONTROLLERAXISMOTION:
            break;
        default:
            return false;
    }

    const auto entry = controllers_.find(event.caxis.which);
    if (desktopPointer_.active() || !windowFocused_ || entry == controllers_.end() ||
        (event.caxis.axis != SDL_CONTROLLER_AXIS_LEFTX &&
        event.caxis.axis != SDL_CONTROLLER_AXIS_LEFTY)) return false;
    auto& device = entry->second;
    const int x = SDL_GameControllerGetAxis(device.handle, SDL_CONTROLLER_AXIS_LEFTX);
    const int y = SDL_GameControllerGetAxis(device.handle, SDL_CONTROLLER_AXIS_LEFTY);
    const int threshold = device.direction == Action::None ? 17000 : 11500;
    Action direction = Action::None;
    if (std::max(std::abs(x), std::abs(y)) > threshold) {
        if (std::abs(x) >= std::abs(y)) direction = x > 0 ? Action::Right : Action::Left;
        else direction = y > 0 ? Action::Down : Action::Up;
    }
    if (direction != device.direction) {
        device.direction = direction;
        device.repeatAt = SDL_GetTicks64() + 345;
        if (direction != Action::None) preferController(device);
        action(direction);
        return true;
    }
    return false;
}

bool Launcher::tick() {
    const auto now = SDL_GetTicks64();
    bool redraw = false;
    if (now >= clockCheckAt_) {
        const auto current = clockText();
        redraw = current != clock_;
        clock_ = current;
        clockCheckAt_ = now + 1000;
    }
    if (statusUntil_ && now >= statusUntil_) {
        statusUntil_ = 0;
        redraw = true;
    }
    for (auto& entry : controllers_) {
        auto& device = entry.second;
        const bool viewDown = SDL_GameControllerGetButton(device.handle, SDL_CONTROLLER_BUTTON_BACK);
        switch (device.view.update(viewDown, now)) {
        case ViewGesture::Tap:
            preferController(device);
            toggleDesktopPointer(entry.first, device, now);
            redraw = true;
            break;
        case ViewGesture::Hold:
            preferController(device);
            if (desktopPointer_.active()) stopDesktopPointer(now);
            raiseDashboard();
            redraw = true;
            break;
        case ViewGesture::None:
            break;
        }
#ifdef __linux__
        const bool optionsDown = SDL_GameControllerGetButton(device.handle, SDL_CONTROLLER_BUTTON_START);
        if (desktopPointer_.active() || device.optionsBlocked) {
            device.options = {};
            device.optionsBlocked = optionsDown;
        } else if (device.options.update(optionsDown, now) == ViewGesture::Tap) {
            preferController(device);
            if (windowFocused_) action(Action::Back);
            else desktopPointer_.tapKey(DesktopKey::Escape);
            redraw = true;
        }
#endif
        if (pointerController_ == entry.first)
            desktopPointer_.update(pointerControls(device.handle), now);
        if (!desktopPointer_.active() && windowFocused_ && device.direction != Action::None &&
            now >= device.repeatAt) {
            action(device.direction);
            redraw = true;
            device.repeatAt = now + 140;
        }
    }
    jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [&](const Job& job) {
        int status = 0;
        const auto result = waitpid(job.pid, &status, WNOHANG);
        if (result == 0) return false;
        if (result > 0 && (!WIFEXITED(status) || WEXITSTATUS(status) != 0)) {
            status_ = job.failure;
            statusUntil_ = now + 4500;
            redraw = true;
        }
        return true;
    }), jobs_.end());
    return redraw;
}

void Launcher::launch(const Command& command, bool opensWindow) {
    if (command.empty()) return;
    if (preview_) {
        status_ = "Available in the Linux session.";
        statusUntil_ = SDL_GetTicks64() + 4000;
        return;
    }
    startProcess(command, opensWindow);
}

void Launcher::launchBrowser() {
    const std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
    const fs::path directory = base ? fs::path(base.get()) : fs::path();
#ifdef __APPLE__
    const auto app = directory / "../Helpers/Arcway Web.app";
    if (fs::exists(app)) {
        startProcess({"/usr/bin/open", "-a", app.lexically_normal().string()}, true);
        return;
    }
#endif
    const auto executable = directory / "arcway-browser";
    startProcess({executable.string()}, true);
}

void Launcher::startProcess(const Command& command, bool opensWindow) {
    std::vector<char*> arguments;
    for (const auto& argument : command) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    pid_t pid;
    const auto error = posix_spawnp(&pid, arguments.front(), nullptr, nullptr, arguments.data(), environ);
    if (error == 0) {
        jobs_.push_back({pid, "The system could not run " + command.front() + "."});
        if (!opensWindow) return;
        status_ = "Opening...";
    } else {
        status_ = "Could not start " + command.front() + ".";
    }
    statusUntil_ = SDL_GetTicks64() + 4000;
}

void Launcher::open(Page page) {
    page_ = page;
    row_ = 0;
    firstRow_ = 0;
    rows_.clear();
    switch (page) {
        case Page::Home:
            return;
        case Page::Games:
            rows_ = gameLibrary();
            return;
        case Page::Settings:
            rows_ = {
                {"Volume", "Left or right to adjust", {"wpctl", "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", "5%+"},
                    {"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", "5%-"}},
                {"Mute", "Toggle speaker or headphone audio", {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"}, {}},
                {"Brightness", "Left or right to adjust", {"brightnessctl", "--class=backlight", "-m", "s", "5%+"},
                    {"brightnessctl", "--class=backlight", "-m", "--min-value=1", "s", "5%-"}},
                {"Wi-Fi and Ethernet", "Connect to a network", {"x-terminal-emulator", "-e", "nmtui"}, {}, true},
                {"Bluetooth", "Pair a wireless device", {"blueman-manager"}, {}, true}
            };
            return;
        case Page::Power:
            rows_ = {
                {"Suspend", "Put the computer to sleep", {"systemctl", "suspend"}, {}},
                {"Restart", "Reboot the computer", {"systemctl", "reboot"}, {}},
                {"Shut down", "Turn off the computer", {"systemctl", "poweroff"}, {}},
                {"Sign out", "Return to the login screen", {"openbox", "--exit"}, {}}
            };
            return;
        case Page::Confirm:
            rows_ = {
                {"Cancel", "Return to power options", {}, {}},
                {"Confirm", "Run the selected power action", pending_, {}}
            };
            return;
    }
}

void Launcher::action(Action input) {
    if (input == Action::None) return;
    if (input == Action::Home) {
        open(Page::Home);
        return;
    }
    if (input == Action::Back) {
        if (page_ == Page::Confirm) open(Page::Power);
        else if (page_ != Page::Home) open(Page::Home);
        else if (preview_) running_ = false;
        return;
    }
    if (page_ == Page::Home) {
        if (input == Action::Left) selected_ = std::max(0, selected_ - 1);
        if (input == Action::Right) selected_ = std::min(static_cast<int>(tiles.size()) - 1, selected_ + 1);
        if (input != Action::Accept) return;
        switch (tiles[selected_].icon) {
            case Icon::Games: open(Page::Games); break;
            case Icon::Files: launch({"pcmanfm"}, true); break;
            case Icon::Web: launchBrowser(); break;
            case Icon::Settings: open(Page::Settings); break;
            case Icon::Terminal: launch({"x-terminal-emulator"}, true); break;
            case Icon::Power: open(Page::Power); break;
            case Icon::Pad: break;
        }
        return;
    }
    if (rows_.empty()) return;
    if (input == Action::Up) row_ = std::max(0, row_ - 1);
    if (input == Action::Down) row_ = std::min(static_cast<int>(rows_.size()) - 1, row_ + 1);
    firstRow_ = std::clamp(firstRow_, std::max(0, row_ - visibleRows + 1), row_);
    if (input == Action::Left) launch(rows_[row_].decrease);
    if (input == Action::Right && !rows_[row_].decrease.empty()) launch(rows_[row_].command);
    if (input != Action::Accept) return;
    if (page_ == Page::Power) {
        pending_ = rows_[row_].command;
        pendingLabel_ = rows_[row_].label;
        open(Page::Confirm);
    } else if (page_ == Page::Confirm && row_ == 0) {
        open(Page::Power);
    } else {
        launch(rows_[row_].command, rows_[row_].opensWindow);
        if (page_ == Page::Confirm) open(Page::Power);
    }
}

void Launcher::pointer(int x, int y, bool activate) {
    if (page_ == Page::Home) {
        for (int i = 0; i < static_cast<int>(tiles.size()); ++i) {
            if (!hit(tileRect(i), x, y)) continue;
            selected_ = i;
            if (activate) action(Action::Accept);
            return;
        }
        if (activate && hit(heroButton, x, y)) action(Action::Accept);
        return;
    }
    if (activate && hit(backButton, x, y)) {
        action(Action::Back);
        return;
    }
    const auto end = std::min(static_cast<int>(rows_.size()), firstRow_ + visibleRows);
    for (int i = firstRow_; i < end; ++i) {
        if (!hit(rowRect(i - firstRow_), x, y)) continue;
        row_ = i;
        if (activate) {
            if (!rows_[row_].decrease.empty() && x >= 742) {
                const int top = rowRect(i - firstRow_).y + 12;
                if (hit({742, top, 43, 35}, x, y)) action(Action::Left);
                if (hit({792, top, 43, 35}, x, y)) action(Action::Right);
            } else {
                action(Action::Accept);
            }
        }
        return;
    }
}

void Launcher::loadFont(const fs::path& assets, const std::string& name) {
    Font font;
    std::ifstream metrics(assets / (name + ".txt"));
    metrics >> font.cell;
    for (auto& advance : font.advances) metrics >> advance;
    if (!metrics || font.cell <= 0) throw std::runtime_error("Invalid font metrics for " + name);

    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
    Surface bmp(SDL_LoadBMP((assets / (name + ".bmp")).c_str()), SDL_FreeSurface);
    if (!bmp) throw std::runtime_error(SDL_GetError());
    Surface atlas(SDL_CreateRGBSurfaceWithFormat(0, bmp->w, bmp->h, 32, SDL_PIXELFORMAT_RGBA32),
                  SDL_FreeSurface);
    if (!atlas || bmp->format->BytesPerPixel != 1 || bmp->w != 16 * font.cell ||
        bmp->h != 6 * font.cell) throw std::runtime_error("Invalid font atlas for " + name);
    for (int y = 0; y < bmp->h; ++y) {
        const auto* source = static_cast<const Uint8*>(bmp->pixels) + y * bmp->pitch;
        auto* destination = static_cast<Uint8*>(atlas->pixels) + y * atlas->pitch;
        for (int x = 0; x < bmp->w; ++x) {
            destination[4 * x] = destination[4 * x + 1] = destination[4 * x + 2] = 255;
            destination[4 * x + 3] = bmp->format->palette->colors[source[x]].r;
        }
    }
    font.texture = SDL_CreateTextureFromSurface(renderer_, atlas.get());
    if (!font.texture) throw std::runtime_error(SDL_GetError());
    SDL_SetTextureBlendMode(font.texture, SDL_BLENDMODE_BLEND);
    fonts_.emplace(name, font);
}

void Launcher::text(std::string_view value, const char* face, int x, int y,
                    SDL_Color color, int tracking, int maxWidth) const {
    const auto& font = fonts_.at(face);
    SDL_SetTextureColorMod(font.texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(font.texture, color.a);
    const int start = x;
    for (const auto byte : value) {
        const auto character = static_cast<unsigned char>(byte);
        if ((character & 0xc0) == 0x80) continue;
        const int index = character < 32 || character > 126 ? '?' - 32 : character - 32;
        if (maxWidth && x - start + font.advances[index] > maxWidth) break;
        const SDL_Rect clip{(index % 16) * font.cell, (index / 16) * font.cell, font.cell, font.cell};
        const SDL_Rect destination{x - 2, y, font.cell, font.cell};
        SDL_RenderCopy(renderer_, font.texture, &clip, &destination);
        x += font.advances[index] + tracking;
    }
}

void Launcher::fill(SDL_Rect rect, SDL_Color color) const {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer_, &rect);
}

void Launcher::outline(SDL_Rect rect, SDL_Color color) const {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawRect(renderer_, &rect);
}

void Launcher::line(int x1, int y1, int x2, int y2, SDL_Color color) const {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
}

void Launcher::icon(Icon symbol, int x, int y, SDL_Color color, int scale) const {
    const auto stroke = [&](std::vector<SDL_Point>& points) {
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
        const auto render = [&] {
            SDL_RenderDrawLines(renderer_, points.data(), static_cast<int>(points.size()));
        };
        render();
        if (scale < 3) return;
        for (auto& point : points) ++point.x;
        render();
        for (auto& point : points) {
            --point.x;
            ++point.y;
        }
        render();
    };
    const auto path = [&](std::initializer_list<SDL_Point> points) {
        std::vector<SDL_Point> scaled;
        for (const auto& point : points) scaled.push_back({x + point.x * scale, y + point.y * scale});
        stroke(scaled);
    };
    const auto circle = [&](int cx, int cy, int radius, int start, int end) {
        std::vector<SDL_Point> points;
        for (int degree = start; degree <= end; degree += 5) {
            const double angle = degree * 3.14159265358979323846 / 180.0;
            points.push_back({x + cx * scale + static_cast<int>(std::lround(std::cos(angle) * radius * scale)),
                              y + cy * scale + static_cast<int>(std::lround(std::sin(angle) * radius * scale))});
        }
        stroke(points);
    };
    switch (symbol) {
        case Icon::Games:
        case Icon::Pad:
            path({{8,10},{24,10},{28,13},{31,23},{29,27},{25,27},{21,23},{11,23},{7,27},{3,27},{1,23},{4,13},{8,10}});
            path({{7,17},{13,17}});
            path({{10,14},{10,20}});
            path({{22,18},{23,18}});
            path({{26,15},{27,15}});
            break;
        case Icon::Files:
            path({{2,9},{12,9},{15,13},{30,13},{30,27},{2,27},{2,9}});
            path({{2,16},{30,16}});
            break;
        case Icon::Web:
            circle(16, 17, 13, 0, 360);
            path({{3,17},{29,17}});
            path({{16,4},{11,10},{9,17},{11,24},{16,30},{21,24},{23,17},{21,10},{16,4}});
            break;
        case Icon::Settings:
            path({{4,8},{28,8}});
            path({{4,17},{28,17}});
            path({{4,26},{28,26}});
            path({{10,4},{10,12}});
            path({{22,13},{22,21}});
            path({{13,22},{13,30}});
            break;
        case Icon::Terminal:
            path({{2,6},{30,6},{30,28},{2,28},{2,6}});
            path({{8,12},{13,17},{8,22}});
            path({{17,22},{23,22}});
            break;
        case Icon::Power:
            circle(16, 17, 12, -50, 230);
            path({{16,3},{16,16}});
            break;
    }
}

void Launcher::drawHome() const {
    const auto& tile = tiles[selected_];
    text("APPS", "mono", 64, 117, soft, 3);

    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const auto rect = tileRect(static_cast<int>(i));
        SDL_RenderCopy(renderer_, tileArt_[i], nullptr, &rect);
        const bool focused = static_cast<int>(i) == selected_;
        if (!focused) fill(rect, {6, 16, 14, 51});
        fill({rect.x, rect.y + 135, rect.w, 47}, {8, 18, 16, 216});
        line(rect.x + 1, rect.y + 135, rect.x + rect.w - 2, rect.y + 135, separator);
        outline(rect, focused ? mint : separator);
        if (focused) {
            outline({rect.x + 1, rect.y + 1, rect.w - 2, rect.h - 2}, mint);
            fill({rect.x + 68, rect.y + rect.h + 8, 46, 4}, mint);
        }
        icon(tiles[i].icon, rect.x + 43, rect.y + 18, focused ? mint : white, 3);
        text(tiles[i].label, "label", rect.x + 15, rect.y + 148, white);
    }

    fill(detailPanel, {11, 24, 21, 247});
    const SDL_Rect art{842, 374, 373, 210};
    auto* texture = tileArt_[selected_];
    int artWidth, artHeight;
    SDL_QueryTexture(texture, nullptr, nullptr, &artWidth, &artHeight);
    const int cropHeight = std::min(artHeight, artWidth * art.h / art.w);
    const SDL_Rect crop{0, (artHeight - cropHeight) / 2, artWidth, cropHeight};
    SDL_RenderCopy(renderer_, texture, &crop, &art);
    fill(art, {7, 18, 16, 64});
    icon(tile.icon, 932, 377, mint, 6);
    outline(detailPanel, separator);

    text(tile.heading, "hero", 88, 392, white);
    text(tile.description, "body", 90, 479, soft);
    fill(heroButton, mint);
    constexpr SDL_Color ink{12, 28, 20, 255};
    text(tile.button, "label", 106, 529, ink);
    line(271, 535, 276, 540, ink);
    line(276, 540, 271, 545, ink);
}

void Launcher::drawPage() const {
    fill({0, 94, width, 546}, {8, 17, 14, 155});
    outline(backButton, separator);
    text(page_ == Page::Confirm ? "<  Back" : "<  Home", "label", 76, 138, soft);

    switch (page_) {
        case Page::Games:
            text("Game Library", "section", 64, 185, white);
            if (rows_.empty()) {
                text("No installed games yet", "body", 64, 270, white);
                text("Games with a Linux desktop entry appear here.", "small", 64, 305, soft);
            }
            break;
        case Page::Settings: text("Settings", "section", 64, 185, white); break;
        case Page::Power: text("Power", "section", 64, 185, white); break;
        case Page::Confirm: {
            std::string heading = "Confirm ";
            if (!pending_.empty()) heading += pending_.back() == "poweroff" ? "shutdown" : pending_.back();
            text(heading, "section", 64, 185, white);
            break;
        }
        case Page::Home: break;
    }

    const int end = std::min(static_cast<int>(rows_.size()), firstRow_ + visibleRows);
    for (int i = firstRow_; i < end; ++i) {
        const auto rect = rowRect(i - firstRow_);
        const bool focused = i == row_;
        fill(rect, focused ? SDL_Color{36, 65, 51, 245} : SDL_Color{14, 28, 23, 235});
        outline(rect, focused ? mint : separator);
        text(rows_[i].label, "label", rect.x + 16, rect.y + 7, white, 0, 620);
        text(rows_[i].detail, "small", rect.x + 16, rect.y + 31, soft);
        if (rows_[i].decrease.empty()) {
            text(">", "body", 815, rect.y + 15, soft);
        } else {
            outline({742, rect.y + 12, 43, 35}, separator);
            outline({792, rect.y + 12, 43, 35}, separator);
            text("-", "body", 759, rect.y + 15, white);
            text("+", "body", 806, rect.y + 15, white);
        }
    }
    if (rows_.size() > visibleRows)
        text(std::to_string(row_ + 1) + " / " + std::to_string(rows_.size()),
             "mono", 877, 263, mint);
}

void Launcher::drawFooter() const {
    const auto hint = [&](const char* key, const char* label, int x, int size) {
        outline({x, 663, size, 25}, separator);
        text(key, "mono", x + 7, 665, mint);
        text(label, "small", x + size + 10, 666, soft);
    };
    line(64, 639, 1216, 639, separator);
    const bool playStation = controllerType_ == SDL_CONTROLLER_TYPE_PS3 ||
        controllerType_ == SDL_CONTROLLER_TYPE_PS4 || controllerType_ == SDL_CONTROLLER_TYPE_PS5;
    const bool xbox = controllerType_ == SDL_CONTROLLER_TYPE_XBOX360 ||
        controllerType_ == SDL_CONTROLLER_TYPE_XBOXONE;
    const char* help = preview_ ? "" : "SUPER + SPACE  HOME";
    if (desktopPointer_.active()) {
        hint(playStation ? "PAD / STICK" : "RIGHT STICK", "Move", 64, 111);
        hint(playStation ? "CROSS / L3" : "A / L3", "Click / drag", 231, 91);
        hint(playStation ? "PAD / R3" : "R3", "Right-click", 432, 81);
        hint(playStation ? "HOLD R1" : "HOLD RB", "Scroll", 620, 77);
        help = playStation ? "TAP SHARE / CREATE  EXIT" : "TAP VIEW / BACK  EXIT";
    } else if (!controllers_.empty()) {
        hint("D-PAD / STICK", "Move", 64, 122);
        hint(playStation ? "CROSS" : xbox ? "A" : "BOTTOM", "Select", 271, 76);
        hint(playStation ? "CIRCLE" : xbox ? "B" : "RIGHT", "Back", 451, 76);
        help = playStation ? "TAP SHARE / CREATE  MOUSE" : "TAP VIEW / BACK  MOUSE";
    } else {
        hint("ARROW KEYS", "Move", 64, 99);
        hint("ENTER", "Select", 271, 65);
        hint("ESC", "Back", 451, 50);
    }
    text(help, "mono", 1216 - 8 * static_cast<int>(std::char_traits<char>::length(help)),
         667, soft);
}

void Launcher::draw() const {
    SDL_RenderCopy(renderer_, sky_, nullptr, nullptr);
    line(64, 91, 1216, 91, separator);
    line(65, 58, 77, 36, mint);
    line(66, 58, 78, 36, mint);
    line(77, 36, 90, 58, mint);
    line(78, 36, 91, 58, mint);
    line(71, 51, 85, 51, mint);
    line(71, 52, 85, 52, mint);
    text("ARCWAY", "label", 104, 35, white, 4);
    icon(Icon::Pad, 1001, 33, controllers_.empty() ? soft : mint);
    const char* controllerStatus = desktopPointer_.active() ? "PAD MOUSE"
        : controllers_.empty() ? "NO GAMEPAD" : "GAMEPAD ON";
    text(controllerStatus, "mono", 1043, 42,
         controllers_.empty() ? soft : mint, 1);
    line(1151, 35, 1151, 59, separator);
    text(clock_, "body", 1161, 34, white);

    if (page_ == Page::Home) drawHome();
    else drawPage();
    drawFooter();

    if (SDL_GetTicks64() < statusUntil_) {
        fill({64, 597, 640, 32}, {12, 29, 23, 245});
        text(status_, "small", 76, 602, white, 0, 600);
    }
}

bool Launcher::selfTest() {
    const auto require = [](bool condition, const char* reason) {
        if (!condition) std::cerr << "FAIL: " << reason << '\n';
        return condition;
    };
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.keysym.sym = SDLK_RIGHT;
    handle(event);
    if (!require(selected_ == 1, "keyboard moves across tiles")) return false;

    event = {};
    event.type = SDL_MOUSEBUTTONDOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = tileRect(3).x + 20;
    event.button.y = tileRect(3).y + 20;
    handle(event);
    if (!require(page_ == Page::Settings && rows_.size() == 5, "mouse opens settings")) return false;
    action(Action::Back);
    pointer(heroButton.x + 10, heroButton.y + 10, true);
    if (!require(page_ == Page::Settings, "mouse opens selected app from details")) return false;
    pointer(759, rowRect(0).y + 20, true);
    if (!require(statusUntil_ > SDL_GetTicks64(), "mouse can decrease volume")) return false;

    const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
        SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    if (!require(index >= 0, "create SDL virtual gamepad")) return false;
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    event = {};
    event.type = SDL_CONTROLLERDEVICEADDED;
    event.cdevice.which = index;
    handle(event);
    const auto id = SDL_JoystickGetDeviceInstanceID(index);
    if (!require(controllers_.count(id) == 1 && controllerPrimary_, "controller is preferred on hotplug")) return false;
    auto* joystick = SDL_GameControllerGetJoystick(controllers_.at(id).handle);
    const auto dispatch = [&](int button) {
        SDL_JoystickSetVirtualButton(joystick, button, SDL_PRESSED);
        SDL_PumpEvents();
        while (SDL_PollEvent(&event)) handle(event);
        SDL_JoystickSetVirtualButton(joystick, button, SDL_RELEASED);
        SDL_PumpEvents();
        while (SDL_PollEvent(&event)) handle(event);
    };
    dispatch(SDL_CONTROLLER_BUTTON_B);
    if (!require(page_ == Page::Home, "controller Back")) return false;
    event = {};
    event.type = SDL_MOUSEMOTION;
    event.motion.x = tileRect(0).x + 20;
    event.motion.y = tileRect(0).y + 20;
    event.motion.xrel = 1;
    handle(event);
    if (!require(selected_ == 3 && controllerPrimary_, "small mouse motion preserves gamepad selection")) return false;
    event.type = SDL_WINDOWEVENT;
    event.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    handle(event);
    dispatch(SDL_CONTROLLER_BUTTON_A);
    if (!require(page_ == Page::Home, "background controller presses do not activate the dashboard")) return false;
    auto& device = controllers_.at(id);
    SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_BACK, SDL_PRESSED);
    SDL_PumpEvents();
    const auto sampleView = [&](Uint64 now) {
        return device.view.update(SDL_GameControllerGetButton(device.handle, SDL_CONTROLLER_BUTTON_BACK), now);
    };
    if (!require(sampleView(100) == ViewGesture::None && sampleView(799) == ViewGesture::None &&
        sampleView(800) == ViewGesture::Hold && sampleView(1500) == ViewGesture::None,
        "holding View or Share triggers the dashboard shortcut once")) return false;
    SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_BACK, SDL_RELEASED);
    SDL_PumpEvents();
    if (!require(sampleView(1510) == ViewGesture::None, "releasing a hold does not toggle the mouse")) return false;
    SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_BACK, SDL_PRESSED);
    SDL_PumpEvents();
    if (!require(sampleView(1600) == ViewGesture::None, "a press waits for a tap or hold")) return false;
    SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_BACK, SDL_RELEASED);
    SDL_PumpEvents();
    if (!require(sampleView(1700) == ViewGesture::Tap && sampleView(1720) == ViewGesture::None,
        "tapping View or Share toggles the mouse once")) return false;

    PointerMotion motion;
    PointerControls sample{3000, -3000, 0, 24000, false};
    motion.reset(sample);
    const auto initial = motion.update(sample, 0.02);
    if (!require(initial.dx == 0 && initial.dy == 0 && !initial.left,
        "mouse ignores stick drift and a trigger already held on entry")) return false;
    sample.rightTrigger = 0;
    motion.update(sample, 0.02);
    sample = {25000, 0, 0, 22000, false};
    const auto drag = motion.update(sample, 0.02);
    if (!require(drag.dx > 0 && drag.dy == 0 && drag.left && !drag.right,
        "right stick moves the cursor while the right trigger holds a drag")) return false;
    sample = {0, -32767, 24000, 0, true};
    const auto scroll = motion.update(sample, 0.05);
    if (!require(scroll.dx == 0 && scroll.dy == 0 && scroll.wheel > 0 && !scroll.left && scroll.right,
        "shoulder hold scrolls and releasing the right trigger drops a drag")) return false;
    sample = {};
    sample.primary = true;
    motion.reset(sample);
    if (!require(!motion.update(sample, 0.02).left, "a held click cannot fire on entry")) return false;
    sample.primary = false;
    sample.touch = PointerTouch{0.3f, 0.4f};
    if (!require(motion.update(sample, 0.02).dx == 0, "first touch does not jump")) return false;
    sample.touch = PointerTouch{0.34f, 0.45f};
    sample.primary = sample.secondary = true;
    const auto touch = motion.update(sample, 0.02);
    if (!require(touch.dx > 0 && touch.dy > 0 && touch.left && touch.right,
        "touchpad moves the pointer and both mapped buttons click")) return false;
    sample = {};
    motion.update(sample, 0.02);
    sample.touch = PointerTouch{0.85f, 0.2f};
    if (!require(motion.update(sample, 0.02).dx == 0, "touch after lifting does not jump")) return false;
    event = {};
    event.type = SDL_WINDOWEVENT;
    event.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    handle(event);
    dispatch(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    if (!require(selected_ == 4, "controller D-pad")) return false;
    SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_LEFTX, 24000);
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) handle(event);
    if (!require(selected_ == 5, "controller left stick")) return false;
    dispatch(SDL_CONTROLLER_BUTTON_A);
    if (!require(page_ == Page::Power, "controller selects Power")) return false;
    dispatch(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    dispatch(SDL_CONTROLLER_BUTTON_A);
    if (!require(page_ == Page::Confirm && pending_.back() == "reboot" && row_ == 0,
                 "restart defaults to Cancel")) return false;
    dispatch(SDL_CONTROLLER_BUTTON_A);
    if (!require(page_ == Page::Power, "controller cancels power action")) return false;

    SDL_JoystickDetachVirtual(index);
    SDL_PumpEvents();
    while (SDL_PollEvent(&event)) handle(event);
    if (!require(controllers_.count(id) == 0, "controller removal")) return false;
    draw();
    SDL_RenderPresent(renderer_);
    std::cout << "Keyboard, mouse and virtual controller checks passed.\n";
    return true;
}
}
