#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdlib.h>

#include "controller.h"
#include "../desktop_input.h"

#define BUTTON(name) (UINT32_C(1) << SDL_CONTROLLER_BUTTON_##name)

static uint32_t read_buttons(SDL_GameController *device)
{
    const SDL_GameControllerButton buttons[] = {
        SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X,
        SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
        SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
        SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN
    };
    uint32_t result = 0;
    for (unsigned int index = 0; index < sizeof buttons / sizeof buttons[0]; ++index)
        if (SDL_GameControllerGetButton(device, buttons[index]))
            result |= UINT32_C(1) << buttons[index];
    return result;
}

int arcway_pad_init(ArcwayPad *pad)
{
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    pad->initialized = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
    return pad->initialized;
}

void arcway_pad_close(ArcwayPad *pad)
{
    if (pad->device) SDL_GameControllerClose(pad->device);
    if (pad->initialized) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    *pad = (ArcwayPad){0};
}

static PadInput movement(uint32_t buttons, int x, int y, int threshold)
{
    if (buttons & BUTTON(DPAD_LEFT)) return PAD_LEFT;
    if (buttons & BUTTON(DPAD_RIGHT)) return PAD_RIGHT;
    if (buttons & BUTTON(DPAD_UP)) return PAD_UP;
    if (buttons & BUTTON(DPAD_DOWN)) return PAD_DOWN;
    if (abs(x) > abs(y) && abs(x) > threshold) return x < 0 ? PAD_LEFT : PAD_RIGHT;
    if (abs(y) > threshold) return y < 0 ? PAD_UP : PAD_DOWN;
    return PAD_NONE;
}

PadInput arcway_pad_step(ArcwayPad *pad, uint32_t buttons, int x, int y, uint64_t now, int focused)
{
    uint32_t pressed = buttons & ~pad->buttons;
    pad->buttons = buttons;
    if (pad->mouse_mode)
        pressed &= ~(BUTTON(A) | BUTTON(B) | BUTTON(X) | BUTTON(RIGHTSHOULDER));
    if (!focused) {
        pad->direction = PAD_NONE;
        pad->menu_armed = 0;
        pad->menu_started = 0;
        pad->menu_sent = 0;
        return PAD_NONE;
    }

    if (!(buttons & BUTTON(START))) {
        const int finished = pad->menu_started && !pad->menu_sent;
        pad->menu_armed = 1;
        pad->menu_started = 0;
        pad->menu_sent = 0;
        if (finished) return now - pad->menu_at >= ARCWAY_MENU_HOLD_MS ? PAD_MENU : PAD_PLAY;
    } else if (pad->menu_armed && !pad->menu_sent) {
        if (pressed & BUTTON(START)) {
            pad->menu_at = now;
            pad->menu_started = 1;
        }
        if (pad->menu_started && now - pad->menu_at >= ARCWAY_MENU_HOLD_MS) {
            pad->menu_sent = 1;
            return PAD_MENU;
        }
    }

    if (pressed & BUTTON(B)) return PAD_CANCEL;
    if (pressed & BUTTON(A)) return PAD_SELECT;
    if (pressed & BUTTON(X)) return PAD_ERASE;
    if (pressed & BUTTON(Y)) return PAD_KEYBOARD;
    if (pressed & BUTTON(LEFTSHOULDER)) return PAD_BACK;
    if (pressed & BUTTON(RIGHTSHOULDER)) return PAD_FORWARD;

    const PadInput direction = movement(buttons, x, y, pad->direction == PAD_NONE ? 17500 : 12500);
    if (direction != pad->direction) {
        pad->direction = direction;
        pad->repeat_at = now + 345;
        return direction;
    }
    if (direction != PAD_NONE && now >= pad->repeat_at) {
        pad->repeat_at = now + 115;
        return direction;
    }
    return PAD_NONE;
}

PadInput arcway_pad_poll(ArcwayPad *pad, int focused)
{
    if (!pad->initialized) return PAD_NONE;
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    const uint64_t now = SDL_GetTicks64();
    if (pad->device && !SDL_GameControllerGetAttached(pad->device)) {
        SDL_GameControllerClose(pad->device);
        pad->device = NULL;
        pad->scan_at = 0;
    }
    if (!pad->device && now >= pad->scan_at) {
        pad->scan_at = now + 400;
        for (int index = 0; index < SDL_NumJoysticks(); ++index) {
            if (!SDL_IsGameController(index)) continue;
            pad->device = SDL_GameControllerOpen(index);
            if (!pad->device) continue;
            arcway_pad_step(pad, read_buttons(pad->device), 0, 0, now, 0);
            return PAD_NONE;
        }
    }
    if (!pad->device) return PAD_NONE;
    return arcway_pad_step(pad, read_buttons(pad->device),
        SDL_GameControllerGetAxis(pad->device, SDL_CONTROLLER_AXIS_LEFTX),
        SDL_GameControllerGetAxis(pad->device, SDL_CONTROLLER_AXIS_LEFTY), now, focused);
}

const char *const arcway_commands[COMMAND_COUNT] = {
    "Address", "Back", "Forward", "Reload", "Page links", "Browser home", "Play / browse", "Dashboard",
#ifndef __APPLE__
    "Install games", "Save web game",
#endif
};

static const char arcway_scroll_up[] = "window.scrollBy({top:-0.75*innerHeight,behavior:'smooth'})";
static const char arcway_scroll_down[] = "window.scrollBy({top:0.75*innerHeight,behavior:'smooth'})";
#define PAGE_CONTROLS "a[href],button:not(:disabled),[role=button][tabindex]," \
    "input:not([type=hidden]):not(:disabled),textarea:not(:disabled),select:not(:disabled)," \
    "[contenteditable]:not([contenteditable=false])"
static const char arcway_open_link[] =
    "(()=>{const e=document.activeElement;"
    "if(e?.matches('" PAGE_CONTROLS "'))e.click()})()";

#define LINK_NAVIGATION(direction) \
    "(()=>{const links=[...document.querySelectorAll('" PAGE_CONTROLS "')]" \
    ".filter(e=>e.tabIndex>=0&&e.getClientRects().length&&getComputedStyle(e).visibility==='visible');" \
    "if(!links.length)return;" \
    "const at=links.indexOf(document.activeElement);" \
    "const next=at<0?(" direction ">0?0:links.length-1):Math.max(0,Math.min(links.length-1,at+" direction "));" \
    "links[next].focus();links[next].scrollIntoView({block:'nearest'})})()"
static const char arcway_previous_link[] = LINK_NAVIGATION("-1");
static const char arcway_next_link[] = LINK_NAVIGATION("1");
#undef LINK_NAVIGATION
#undef PAGE_CONTROLS

const char *arcway_page_action(PadInput input)
{
    switch (input) {
    case PAD_UP: return arcway_previous_link;
    case PAD_DOWN: return arcway_next_link;
    case PAD_LEFT: return arcway_scroll_up;
    case PAD_RIGHT: return arcway_scroll_down;
    case PAD_SELECT: return arcway_open_link;
    default: return NULL;
    }
}

int arcway_key_count(int row)
{
    return row == KEY_ROWS - 1 ? KEY_ACTIONS : KEY_COLUMNS;
}

int arcway_prefer_pad_on_home(BrowserPad *ui, int connected, int at_home)
{
    const int new_controller = connected && !ui->connected;
    ui->connected = connected;
    return new_controller && at_home && ui->panel == PANEL_CLOSED && !ui->play;
}

PadPanel arcway_panel_after_address(const BrowserPad *ui)
{
    return ui->connected ? PANEL_PAGE : PANEL_CLOSED;
}

void arcway_set_panel(BrowserPad *ui, PadPanel panel)
{
    ui->panel = panel;
    ui->play = panel == PANEL_CLOSED;
    ui->row = panel == PANEL_KEYBOARD ? 1 : 0;
    ui->column = 0;
    ui->shifted = 0;
    ui->symbols = 0;
}

void arcway_move_selection(BrowserPad *ui, PadInput input)
{
    if (ui->panel == PANEL_CLOSED) return;
    const int rows = ui->panel == PANEL_KEYBOARD ? KEY_ROWS :
        (COMMAND_COUNT + COMMAND_COLUMNS - 1) / COMMAND_COLUMNS;
    const int last_row = ui->row;
    if (input == PAD_UP && ui->row > 0) --ui->row;
    if (input == PAD_DOWN && ui->row < rows - 1) ++ui->row;
    const int remaining = COMMAND_COUNT - ui->row * COMMAND_COLUMNS;
    const int previous_remaining = COMMAND_COUNT - last_row * COMMAND_COLUMNS;
    const int count = ui->panel == PANEL_KEYBOARD ? arcway_key_count(ui->row) :
        (remaining < COMMAND_COLUMNS ? remaining : COMMAND_COLUMNS);
    const int previous = ui->panel == PANEL_KEYBOARD ? arcway_key_count(last_row) :
        (previous_remaining < COMMAND_COLUMNS ? previous_remaining : COMMAND_COLUMNS);

    if (ui->row != last_row && previous != count)
        ui->column = ((ui->column * 2 + 1) * count) / (previous * 2);
    if (input == PAD_LEFT && ui->column > 0) --ui->column;
    if (input == PAD_RIGHT && ui->column < count - 1) ++ui->column;
}

const char *arcway_key_label(const BrowserPad *ui, int row, int col, char letter[2])
{
    static const char *const lower[] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm./?"};
    static const char *const upper[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM./?"};
    static const char *const symbols[] = {"!@#$%^&*()", "-_+=[]{}|~", ":;'\"<>,./?", "0123456789"};
    static const char *const actions[] = {"Shift", "Symbols", "Space", "Delete", "Clear", "Go"};

    if (row == KEY_ROWS - 1) {
        if (col == KEY_SHIFT && ui->shifted) return "Shift on";
        if (col == KEY_SYMBOLS && ui->symbols) return "Letters";
        return actions[col];
    }
    const char *keys = ui->symbols ? symbols[row] : ui->shifted ? upper[row] : lower[row];
    letter[0] = keys[col];
    letter[1] = '\0';
    return letter;
}
