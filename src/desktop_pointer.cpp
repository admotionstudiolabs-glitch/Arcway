#include "desktop_pointer.hpp"
#include "desktop_input.h"

#include <algorithm>
#include <cmath>

#ifdef __APPLE__
#include <ApplicationServices/ApplicationServices.h>
#elif defined(__linux__)
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#undef None
#endif

namespace arcway {
namespace {
constexpr int triggerEngage = 15000;
constexpr int triggerRelease = 8000;
constexpr double deadZone = 0.23;
constexpr double stickMax = 32767.0;

double stickInput(double magnitude) {
    return std::clamp((magnitude / stickMax - deadZone) / (1 - deadZone), 0.0, 1.0);
}

bool triggerDown(int value, bool wasDown, bool& suppressed) {
    if (suppressed && value <= triggerRelease) suppressed = false;
    return !suppressed && value > (wasDown ? triggerRelease : triggerEngage);
}

int consumeWhole(double& remainder) {
    const int whole = static_cast<int>(remainder);
    remainder -= whole;
    return whole;
}

#ifdef __APPLE__
void postEvent(CGEventRef event) {
    if (!event) return;
    CGEventPost(kCGHIDEventTap, event);
    CFRelease(event);
}
#endif
}

ViewGesture ViewButton::update(bool down, std::uint64_t now) {
    if (down) {
        if (!pressedAt_) pressedAt_ = now;
        if (!held_ && now - *pressedAt_ >= ARCWAY_MENU_HOLD_MS) {
            held_ = true;
            return ViewGesture::Hold;
        }
        return ViewGesture::None;
    }
    ViewGesture gesture = ViewGesture::None;
    if (pressedAt_ && !held_)
        gesture = now - *pressedAt_ >= ARCWAY_MENU_HOLD_MS ? ViewGesture::Hold : ViewGesture::Tap;
    pressedAt_.reset();
    held_ = false;
    return gesture;
}

void PointerMotion::reset(const PointerControls& controls) {
    *this = {};
    suppressLeft_ = controls.primary || controls.rightTrigger > triggerRelease;
    suppressRight_ = controls.secondary || controls.leftTrigger > triggerRelease;
    touch_ = controls.touch;
}

PointerFrame PointerMotion::update(const PointerControls& controls, double seconds) {
    const double elapsed = std::clamp(seconds, 0.0, 0.05);
    PointerFrame frame;
    left_ = triggerDown(controls.primary ? 32767 : controls.rightTrigger, left_, suppressLeft_);
    right_ = triggerDown(controls.secondary ? 32767 : controls.leftTrigger, right_, suppressRight_);
    frame.left = left_;
    frame.right = right_;

    if (controls.touch && touch_ && !controls.scroll) {
        touchXRemainder_ += (controls.touch->x - touch_->x) * 1000;
        touchYRemainder_ += (controls.touch->y - touch_->y) * 650;
        frame.dx = consumeWhole(touchXRemainder_);
        frame.dy = consumeWhole(touchYRemainder_);
    } else {
        touchXRemainder_ = touchYRemainder_ = 0;
    }
    touch_ = controls.touch;

    if (controls.scroll) {
        xRemainder_ = yRemainder_ = 0;
        const double scroll = stickInput(std::abs(controls.y));
        if (scroll == 0) wheelRemainder_ = 0;
        else wheelRemainder_ += (controls.y > 0 ? -1 : 1) * scroll * 20 * elapsed;
        frame.wheel = consumeWhole(wheelRemainder_);
        return frame;
    }

    wheelRemainder_ = 0;
    const double magnitude = std::hypot(controls.x, controls.y);
    const double movement = stickInput(magnitude);
    if (movement == 0) {
        xRemainder_ = yRemainder_ = 0;
        return frame;
    }
    const double distance = (150 + 1150 * movement) * movement * elapsed;
    xRemainder_ += distance * controls.x / magnitude;
    yRemainder_ += distance * controls.y / magnitude;
    frame.dx += consumeWhole(xRemainder_);
    frame.dy += consumeWhole(yRemainder_);
    return frame;
}

DesktopPointer::~DesktopPointer() {
    stop();
}

const char* DesktopPointer::start(const PointerControls& controls, std::uint64_t now) {
    if (active_) return nullptr;
#ifdef __APPLE__
    if (!CGPreflightPostEventAccess()) {
        if (!requestedPermission_) {
            requestedPermission_ = true;
            CGRequestPostEventAccess();
        }
        return "Allow Arcway in macOS Accessibility settings, then tap Share / View.";
    }
    leftClick_ = {};
    rightClick_ = {};
#elif defined(__linux__)
    auto* display = XOpenDisplay(nullptr);
    if (!display) return "Controller mouse needs an active X11 desktop.";
    int eventBase, errorBase, major, minor;
    if (!XTestQueryExtension(display, &eventBase, &errorBase, &major, &minor)) {
        XCloseDisplay(display);
        return "This X11 desktop does not provide the XTEST mouse extension.";
    }
    display_ = display;
    // The X server releases the selection if the launcher exits or loses its connection.
    const auto owner = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
    XSetSelectionOwner(display, XInternAtom(display, ARCWAY_PAD_MOUSE_SELECTION, False), owner, CurrentTime);
    XSync(display, False);
#else
    return "Controller mouse is available in Arcway on Linux and macOS.";
#endif
    motion_.reset(controls);
    lastUpdate_ = now;
    active_ = true;
    return nullptr;
}

void DesktopPointer::update(const PointerControls& controls, std::uint64_t now) {
    if (!active_) return;
    const double elapsed = now >= lastUpdate_ ? (now - lastUpdate_) / 1000.0 : 0;
    lastUpdate_ = now;
    post(motion_.update(controls, elapsed));
}

void DesktopPointer::stop() {
    if (!active_) return;
    post({});
#ifdef __linux__
    XCloseDisplay(static_cast<Display*>(display_));
    display_ = nullptr;
#endif
    active_ = false;
}

void DesktopPointer::tapKey(DesktopKey key) {
#ifdef __linux__
    auto* display = static_cast<Display*>(display_);
    const bool temporary = !display;
    if (temporary) display = XOpenDisplay(nullptr);
    if (!display) return;
    int eventBase, errorBase, major, minor;
    if (!temporary || XTestQueryExtension(display, &eventBase, &errorBase, &major, &minor)) {
        const auto code = XKeysymToKeycode(display, key == DesktopKey::Escape ? XK_Escape : XK_Tab);
        if (code) {
            XTestFakeKeyEvent(display, code, True, CurrentTime);
            XTestFakeKeyEvent(display, code, False, CurrentTime);
            XFlush(display);
        }
    }
    if (temporary) XCloseDisplay(display);
#else
    (void)key;
#endif
}

void DesktopPointer::post(const PointerFrame& frame) {
    const bool moving = frame.dx || frame.dy;
    const bool leftChanged = frame.left != leftDown_;
    const bool rightChanged = frame.right != rightDown_;
    if (!moving && !leftChanged && !rightChanged && !frame.wheel) return;

#ifdef __APPLE__
    CGEventRef sample = CGEventCreate(nullptr);
    if (!sample) return;
    CGPoint location = CGEventGetLocation(sample);
    CFRelease(sample);

    const auto button = [&](bool changed, bool down, Click& click, CGMouseButton which,
                            CGEventType press, CGEventType release) {
        if (!changed) return;
        auto event = CGEventCreateMouseEvent(nullptr, down ? press : release, location, which);
        if (event && down) {
            const bool doubleClick = click.count == 1 && lastUpdate_ - click.when <= 500 &&
                std::hypot(location.x - click.x, location.y - click.y) <= 5;
            click = {location.x, location.y, lastUpdate_, doubleClick ? 2 : 1};
        }
        if (event) CGEventSetIntegerValueField(event, kCGMouseEventClickState, click.count);
        postEvent(event);
    };
    button(leftChanged, frame.left, leftClick_, kCGMouseButtonLeft, kCGEventLeftMouseDown, kCGEventLeftMouseUp);
    button(rightChanged, frame.right, rightClick_, kCGMouseButtonRight, kCGEventRightMouseDown, kCGEventRightMouseUp);
    if (moving) {
        location.x += frame.dx;
        location.y += frame.dy;
        const CGEventType kind = frame.left ? kCGEventLeftMouseDragged
            : frame.right ? kCGEventRightMouseDragged : kCGEventMouseMoved;
        auto event = CGEventCreateMouseEvent(nullptr, kind, location,
            frame.right && !frame.left ? kCGMouseButtonRight : kCGMouseButtonLeft);
        if (event) {
            CGEventSetIntegerValueField(event, kCGMouseEventDeltaX, frame.dx);
            CGEventSetIntegerValueField(event, kCGMouseEventDeltaY, frame.dy);
        }
        postEvent(event);
    }
    if (frame.wheel)
        postEvent(CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, frame.wheel));
#elif defined(__linux__)
    auto* display = static_cast<Display*>(display_);
    if (leftChanged) XTestFakeButtonEvent(display, 1, frame.left, CurrentTime);
    if (rightChanged) XTestFakeButtonEvent(display, 3, frame.right, CurrentTime);
    if (moving) XTestFakeRelativeMotionEvent(display, frame.dx, frame.dy, CurrentTime);
    const unsigned int wheelButton = frame.wheel > 0 ? 4 : 5;
    for (int index = 0; index < std::abs(frame.wheel); ++index) {
        XTestFakeButtonEvent(display, wheelButton, True, CurrentTime);
        XTestFakeButtonEvent(display, wheelButton, False, CurrentTime);
    }
    XFlush(display);
#endif
    leftDown_ = frame.left;
    rightDown_ = frame.right;
}
}
