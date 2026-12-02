#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <SDL_events.h>
#include <SDL_joystick.h>

#include "../src/browser/controller.h"

#define BUTTON(name) (1u << SDL_CONTROLLER_BUTTON_##name)

static void test_menu_and_stick(void)
{
    ArcwayPad pad = {0};
    assert(arcway_pad_step(&pad, 0, 0, 0, 0, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 10, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 0, 0, 120, 1) == PAD_PLAY);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 500, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 1199, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 1200, 1) == PAD_MENU);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 2000, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 0, 0, 2010, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 2100, 0) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 3100, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 22000, 0, 3200, 1) == PAD_RIGHT);
    assert(arcway_pad_step(&pad, 0, 14000, 0, 3544, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 14000, 0, 3545, 1) == PAD_RIGHT);
    assert(arcway_pad_step(&pad, 0, 3000, 0, 3600, 1) == PAD_NONE);
}

static void test_mouse_owns_click_and_shortcuts(void)
{
    ArcwayPad pad = { .mouse_mode = 1 };
    const uint32_t shortcuts = BUTTON(A) | BUTTON(B) | BUTTON(X) | BUTTON(RIGHTSHOULDER);
    assert(arcway_pad_step(&pad, shortcuts, 0, 0, 0, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, shortcuts | BUTTON(DPAD_UP), 0, 0, 10, 1) == PAD_UP);
    pad.mouse_mode = 0;
    assert(arcway_pad_step(&pad, shortcuts, 0, 0, 20, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 0, 0, 30, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, BUTTON(A), 0, 0, 40, 1) == PAD_SELECT);
    assert(arcway_pad_step(&pad, BUTTON(START), 0, 0, 60, 1) == PAD_NONE);
    assert(arcway_pad_step(&pad, 0, 0, 0, 760, 1) == PAD_MENU);
}

static void test_controller_preference(void)
{
    BrowserPad ui = {0};
    assert(!arcway_prefer_pad_on_home(&ui, 0, 1));
    assert(arcway_prefer_pad_on_home(&ui, 1, 1));
    assert(!arcway_prefer_pad_on_home(&ui, 1, 1));
    arcway_set_panel(&ui, PANEL_KEYBOARD);
    assert(arcway_panel_after_address(&ui) == PANEL_PAGE);
    arcway_set_panel(&ui, PANEL_CLOSED);
    assert(!arcway_prefer_pad_on_home(&ui, 0, 1));
    assert(!arcway_prefer_pad_on_home(&ui, 1, 1));
    assert(!arcway_prefer_pad_on_home(&ui, 0, 0));
    assert(arcway_panel_after_address(&ui) == PANEL_CLOSED);
    ui = (BrowserPad){0};
    assert(!arcway_prefer_pad_on_home(&ui, 1, 0));
}

static void test_keyboard_layout(void)
{
    BrowserPad ui = {0};
    char letter[2];
    arcway_set_panel(&ui, PANEL_KEYBOARD);
    assert(strcmp(arcway_key_label(&ui, ui.row, ui.column, letter), "q") == 0);
    ui.shifted = 1;
    assert(strcmp(arcway_key_label(&ui, ui.row, ui.column, letter), "Q") == 0);
    ui.symbols = 1;
    assert(strcmp(arcway_key_label(&ui, 2, 0, letter), ":") == 0);
    for (int index = 0; index < 10; ++index) arcway_move_selection(&ui, PAD_RIGHT);
    for (int index = 0; index < 10; ++index) arcway_move_selection(&ui, PAD_DOWN);
    assert(ui.row == KEY_ROWS - 1 && ui.column == KEY_GO);
    assert(strcmp(arcway_key_label(&ui, ui.row, ui.column, letter), "Go") == 0);
    arcway_set_panel(&ui, PANEL_CLOSED);
    assert(!ui.shifted && !ui.symbols);
#ifndef __APPLE__
    arcway_set_panel(&ui, PANEL_CONTROLS);
    arcway_move_selection(&ui, PAD_DOWN);
    arcway_move_selection(&ui, PAD_DOWN);
    assert(ui.row * COMMAND_COLUMNS + ui.column == COMMAND_GAMES);
    arcway_move_selection(&ui, PAD_RIGHT);
    arcway_move_selection(&ui, PAD_RIGHT);
    assert(ui.row * COMMAND_COLUMNS + ui.column == COMMAND_SAVE_GAME);
#endif
}

static void test_sdl_device(void)
{
    ArcwayPad pad = {0};
    assert(arcway_pad_init(&pad));
    const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
        SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    assert(index >= 0);
    const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
    // Pin the test to its virtual device if a physical controller is also connected.
    pad.device = SDL_GameControllerOpen(index);
    assert(pad.device);
    SDL_Joystick *stick = SDL_GameControllerGetJoystick(pad.device);
    assert(SDL_JoystickInstanceID(stick) == id);
    assert(arcway_pad_poll(&pad, 1) == PAD_NONE);
    assert(SDL_JoystickSetVirtualButton(stick, SDL_CONTROLLER_BUTTON_A, SDL_PRESSED) == 0);
    assert(arcway_pad_poll(&pad, 1) == PAD_SELECT);
    assert(arcway_pad_poll(&pad, 1) == PAD_NONE);
    assert(SDL_JoystickSetVirtualButton(stick, SDL_CONTROLLER_BUTTON_A, SDL_RELEASED) == 0);
    assert(SDL_JoystickSetVirtualAxis(stick, SDL_CONTROLLER_AXIS_LEFTY, -24000) == 0);
    assert(arcway_pad_poll(&pad, 1) == PAD_UP);
    assert(SDL_JoystickDetachVirtual(index) == 0);
    assert(arcway_pad_poll(&pad, 1) == PAD_NONE);
    assert(!pad.device || SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad.device)) != id);
    arcway_pad_close(&pad);
}

int main(void)
{
    test_menu_and_stick();
    test_mouse_owns_click_and_shortcuts();
    test_controller_preference();
    test_keyboard_layout();
    test_sdl_device();
    puts("Browser controller, keyboard selection and virtual device checks passed.");
    return 0;
}
