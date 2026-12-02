#pragma once

#include <SDL_gamecontroller.h>
#include <stdint.h>

typedef enum {
    PAD_NONE, PAD_LEFT, PAD_RIGHT, PAD_UP, PAD_DOWN, PAD_SELECT, PAD_CANCEL,
    PAD_ERASE, PAD_KEYBOARD, PAD_BACK, PAD_FORWARD, PAD_MENU, PAD_PLAY
} PadInput;

typedef struct {
    SDL_GameController *device;
    uint32_t buttons;
    PadInput direction;
    uint64_t repeat_at, menu_at, scan_at;
    int initialized, menu_armed, menu_started, menu_sent, mouse_mode;
} ArcwayPad;

int arcway_pad_init(ArcwayPad *pad);
void arcway_pad_close(ArcwayPad *pad);
PadInput arcway_pad_poll(ArcwayPad *pad, int focused);
PadInput arcway_pad_step(ArcwayPad *pad, uint32_t buttons, int x, int y, uint64_t now, int focused);

typedef enum { PANEL_CLOSED, PANEL_CONTROLS, PANEL_KEYBOARD, PANEL_PAGE } PadPanel;
typedef enum {
    COMMAND_ADDRESS, COMMAND_BACK, COMMAND_FORWARD, COMMAND_RELOAD,
    COMMAND_PAGE, COMMAND_HOME, COMMAND_PLAY, COMMAND_DASHBOARD,
#ifndef __APPLE__
    COMMAND_GAMES, COMMAND_SAVE_GAME,
#endif
    COMMAND_COUNT
} BrowserCommand;
enum { COMMAND_COLUMNS = 4, KEY_ROWS = 5, KEY_COLUMNS = 10, KEY_ACTIONS = 6 };
enum { KEY_SHIFT, KEY_SYMBOLS, KEY_SPACE, KEY_ERASE, KEY_CLEAR, KEY_GO };

typedef struct {
    PadPanel panel;
    int row, column, shifted, symbols;
    int connected, play;
} BrowserPad;

extern const char *const arcway_commands[COMMAND_COUNT];
const char *arcway_page_action(PadInput input);
int arcway_key_count(int row);
int arcway_prefer_pad_on_home(BrowserPad *ui, int connected, int at_home);
PadPanel arcway_panel_after_address(const BrowserPad *ui);
void arcway_set_panel(BrowserPad *ui, PadPanel panel);
void arcway_move_selection(BrowserPad *ui, PadInput input);
const char *arcway_key_label(const BrowserPad *ui, int row, int col, char letter[2]);
