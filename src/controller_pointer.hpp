#pragma once

#include <SDL_gamecontroller.h>

#include "desktop_pointer.hpp"

namespace arcway {

inline PointerControls pointerControls(SDL_GameController* device) {
    const auto down = [device](SDL_GameControllerButton button) {
        return SDL_GameControllerGetButton(device, button) != 0;
    };
    PointerControls controls{
        SDL_GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_RIGHTX),
        SDL_GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_RIGHTY),
        SDL_GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_TRIGGERLEFT),
        SDL_GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_TRIGGERRIGHT),
        down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER),
        down(SDL_CONTROLLER_BUTTON_A) || down(SDL_CONTROLLER_BUTTON_LEFTSTICK),
        down(SDL_CONTROLLER_BUTTON_TOUCHPAD) || down(SDL_CONTROLLER_BUTTON_RIGHTSTICK)
    };
    Uint8 touching = 0;
    PointerTouch touch;
    if (SDL_GameControllerGetNumTouchpads(device) > 0 &&
        SDL_GameControllerGetTouchpadFinger(device, 0, 0, &touching, &touch.x, &touch.y, nullptr) == 0 &&
        touching) {
        controls.touch = touch;
    }
    return controls;
}

}
