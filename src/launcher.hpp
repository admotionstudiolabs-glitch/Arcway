#pragma once
#include "desktop_pointer.hpp"
#include <SDL.h>
#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace arcway {
constexpr int width = 1280;
constexpr int height = 720;

enum class Icon { Games, Files, Web, Settings, Terminal, Power, Pad };
enum class Page { Home, Games, Settings, Power, Confirm };
enum class Action { None, Left, Right, Up, Down, Accept, Back, Home };

using Command = std::vector<std::string>;

struct Row {
    std::string label;
    std::string detail;
    Command command;
    Command decrease;
    bool opensWindow = false;
};

class Launcher {
public:
    Launcher(SDL_Renderer* renderer, const std::filesystem::path& assets,
             bool preview);
    ~Launcher();
    Launcher(const Launcher&) = delete;
    Launcher& operator=(const Launcher&) = delete;

    bool handle(const SDL_Event& event);
    bool tick();
    void draw() const;
    bool running() const { return running_; }
    bool mouseMode() const { return desktopPointer_.active(); }

    bool selfTest();
private:
    struct Font {
        SDL_Texture* texture = nullptr;
        int cell = 0;
        std::array<int, 95> advances{};
    };
    struct Controller {
        SDL_GameController* handle;
        Action direction = Action::None;
        Uint64 repeatAt = 0;
        ViewButton view{};
        ViewButton options{};
        bool optionsBlocked = false;
    };
    struct Job {
        int pid;
        std::string failure;
    };

    SDL_Renderer* renderer_;
    bool preview_;
    std::map<std::string, Font> fonts_;
    SDL_Texture* sky_ = nullptr;
    std::array<SDL_Texture*, 6> tileArt_{};
    std::map<SDL_JoystickID, Controller> controllers_;
    std::vector<Job> jobs_;
    std::vector<Row> rows_;
    Command pending_;
    std::string pendingLabel_;
    std::string status_;
    Uint64 statusUntil_ = 0;
    Uint64 clockCheckAt_ = 0;
    std::string clock_;
    int selected_ = 0;
    int row_ = 0;
    int firstRow_ = 0;
    Page page_ = Page::Home;
    bool running_ = true;
    bool windowFocused_ = true;
    bool controllerPrimary_ = false;
    SDL_GameControllerType controllerType_ = SDL_CONTROLLER_TYPE_UNKNOWN;
    int pointerTravel_ = 0;
    DesktopPointer desktopPointer_;
    std::optional<SDL_JoystickID> pointerController_;

    void connect(int index);
    void disconnect(SDL_JoystickID id);
    void preferController(const Controller& device);
    void toggleDesktopPointer(SDL_JoystickID id, const Controller& device, Uint64 now);
    void stopDesktopPointer(Uint64 now);
    void raiseDashboard();
    void action(Action input);
    void pointer(int x, int y, bool activate);
    void open(Page page);
    void launch(const Command& command, bool opensWindow = false);
    void launchBrowser();
    void startProcess(const Command& command, bool opensWindow);
    void loadFont(const std::filesystem::path& assets, const std::string& name);
    void text(std::string_view value, const char* face, int x, int y, SDL_Color color,
              int tracking = 0, int maxWidth = 0) const;
    void fill(SDL_Rect rect, SDL_Color color) const;
    void outline(SDL_Rect rect, SDL_Color color) const;
    void line(int x1, int y1, int x2, int y2, SDL_Color color) const;
    void icon(Icon symbol, int x, int y, SDL_Color color, int scale = 1) const;
    void drawHome() const;
    void drawPage() const;
    void drawFooter() const;
};
}
