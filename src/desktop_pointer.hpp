#pragma once

#include <cstdint>
#include <optional>

namespace arcway {

enum class ViewGesture { None, Tap, Hold };
enum class DesktopKey { Escape, Tab };

class ViewButton {
public:
    ViewGesture update(bool down, std::uint64_t now);

private:
    std::optional<std::uint64_t> pressedAt_;
    bool held_ = false;
};

struct PointerTouch {
    float x = 0;
    float y = 0;
};

struct PointerControls {
    int x = 0;
    int y = 0;
    int leftTrigger = 0;
    int rightTrigger = 0;
    bool scroll = false;
    bool primary = false;
    bool secondary = false;
    std::optional<PointerTouch> touch = std::nullopt;
};

struct PointerFrame {
    int dx = 0;
    int dy = 0;
    int wheel = 0;
    bool left = false;
    bool right = false;
};

class PointerMotion {
public:
    void reset(const PointerControls& controls);
    PointerFrame update(const PointerControls& controls, double seconds);

private:
    double xRemainder_ = 0;
    double yRemainder_ = 0;
    double wheelRemainder_ = 0;
    double touchXRemainder_ = 0;
    double touchYRemainder_ = 0;
    std::optional<PointerTouch> touch_;
    bool left_ = false;
    bool right_ = false;
    bool suppressLeft_ = false;
    bool suppressRight_ = false;
};

class DesktopPointer {
public:
    DesktopPointer() = default;
    ~DesktopPointer();
    DesktopPointer(const DesktopPointer&) = delete;
    DesktopPointer& operator=(const DesktopPointer&) = delete;

    bool active() const { return active_; }
    const char* start(const PointerControls& controls, std::uint64_t now);
    void update(const PointerControls& controls, std::uint64_t now);
    void tapKey(DesktopKey key);
    void stop();

private:
    void post(const PointerFrame& frame);

    PointerMotion motion_;
    std::uint64_t lastUpdate_ = 0;
    bool active_ = false;
    bool leftDown_ = false;
    bool rightDown_ = false;
#ifdef __APPLE__
    struct Click {
        double x = 0;
        double y = 0;
        std::uint64_t when = 0;
        int count = 0;
    };
    Click leftClick_, rightClick_;
    bool requestedPermission_ = false;
#elif defined(__linux__)
    void* display_ = nullptr;
#endif
};
}
