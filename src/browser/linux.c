#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <string.h>
#include <webkit2/webkit2.h>

#include "common.h"
#include "controller.h"
#include "../desktop_input.h"

typedef struct {
    GtkWidget *window;
    GtkWidget *address;
    GtkWidget *back;
    GtkWidget *forward;
    GtkWidget *message;
    WebKitWebView *web;
    GtkWidget *controls_panel, *keyboard_panel, *pad_address, *page_hint;
    GtkWidget *keyboard_address_row;
    GtkWidget *games_panel, *game_choice, *install_game;
    GSubprocess *desktop_keyboard;
    GtkWidget *commands[COMMAND_COUNT], *keys[KEY_ROWS][KEY_COLUMNS];
    ArcwayPad pad;
    BrowserPad pad_ui;
    PadPanel field_return;
    gboolean field_keyboard;
    gboolean fullscreen;
    Atom mouse_selection;
    guint pad_timer;
} Browser;

static const struct {
    const char *package;
    const char *label;
} catalog[] = {
    {"ltris", "LTris — Falling blocks"},
    {"neverball", "Neverball — 3D puzzle"},
    {"openarena", "OpenArena — 3D arena shooter"},
};

static void start_page(WebKitURISchemeRequest *request, gpointer data)
{
    (void)data;
    if (g_strcmp0(webkit_uri_scheme_request_get_uri(request), arcway_home_url) != 0) {
        GError *error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Page not found.");
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }
    const gssize length = sizeof arcway_home - 1;
    GInputStream *stream = g_memory_input_stream_new_from_data(arcway_home, length, NULL);
    webkit_uri_scheme_request_finish(request, stream, length, "text/html; charset=utf-8");
    g_object_unref(stream);
}

static void show_error(Browser *browser, const char *message)
{
    gtk_label_set_text(GTK_LABEL(browser->message), message);
    gtk_widget_show(browser->message);
}

static void set_panel(Browser *browser, PadPanel panel);

static const char text_field_script[] =
    "(()=>{"
    "const kinds=new Set(['text','search','email','url','tel','password','number']);"
    "const edit=e=>e instanceof Element && (e.isContentEditable ||"
    "((e instanceof HTMLTextAreaElement || (e instanceof HTMLInputElement && kinds.has(e.type)))"
    "&&!e.disabled&&!e.readOnly));"
    "const open=event=>{if(edit(event.composedPath().find(e=>e instanceof Element)))"
    "window.webkit.messageHandlers.arcwayField.postMessage('open')};"
    "document.addEventListener('focusin',open,true);"
    "document.addEventListener('click',open,true);"
    "})()";

static void page_field_focused(WebKitUserContentManager *manager, WebKitJavascriptResult *result,
                               GObject *window)
{
    (void)manager;
    (void)result;
    Browser *browser = g_object_get_data(window, "arcway-browser");
    if (!browser || !browser->window || browser->field_keyboard) return;
    browser->field_return = browser->pad_ui.panel == PANEL_CLOSED ? PANEL_CLOSED : PANEL_PAGE;
    browser->field_keyboard = TRUE;
    set_panel(browser, PANEL_KEYBOARD);
}

static void close_keyboard(Browser *browser)
{
    set_panel(browser, browser->field_keyboard ? browser->field_return : PANEL_CONTROLS);
}

static gchar *saved_game_path(const char *id)
{
    g_autofree gchar *name = g_strdup_printf("arcway-web-game-%s.desktop", id);
    return g_build_filename(g_get_user_data_dir(), "applications", name, NULL);
}

static void save_web_game(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    const char *address = webkit_web_view_get_uri(browser->web);
    g_autoptr(GUri) uri = arcway_web_url(address) ?
        g_uri_parse(address, G_URI_FLAGS_PARSE_RELAXED, NULL) : NULL;
    if (!uri || !g_uri_get_host(uri) || !*g_uri_get_host(uri)) {
        show_error(browser, "Open a web game before saving it.");
        return;
    }

    const char *page_title = webkit_web_view_get_title(browser->web);
    if (!page_title || !*page_title) page_title = g_uri_get_host(uri);
    g_autofree gchar *title = g_utf8_substring(page_title, 0, MIN(g_utf8_strlen(page_title, -1), 100));
    g_strdelimit(title, "\n\r\t", ' ');
    g_autofree gchar *name = g_strconcat(title, " (Web)", NULL);
    g_autofree gchar *id = g_compute_checksum_for_string(G_CHECKSUM_SHA256, address, -1);
    g_autofree gchar *path = saved_game_path(id);
    g_autofree gchar *directory = g_path_get_dirname(path);
    g_autofree gchar *command = g_strdup_printf("/usr/local/bin/arcway-browser --saved-game=%s", id);
    g_autoptr(GKeyFile) entry = g_key_file_new();
    const char *group = G_KEY_FILE_DESKTOP_GROUP;
    g_key_file_set_string(entry, group, "Type", "Application");
    g_key_file_set_string(entry, group, "Name", name);
    g_key_file_set_string(entry, group, "Exec", command);
    g_key_file_set_string(entry, group, "Categories", "Game;");
    g_key_file_set_string(entry, group, "X-Arcway-URL", address);
    if (g_mkdir_with_parents(directory, 0755) != 0 || !g_key_file_save_to_file(entry, path, NULL)) {
        show_error(browser, "Could not save the web game.");
        return;
    }
    show_error(browser, "Web game saved. Open Game Library from the dashboard to play.");
}

static void show_game_catalog(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    set_panel(browser, PANEL_CLOSED);
    gtk_widget_show(browser->games_panel);
    gtk_widget_grab_focus(browser->game_choice);
}

static void hide_game_catalog(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    gtk_widget_hide(browser->games_panel);
    gtk_widget_grab_focus(GTK_WIDGET(browser->web));
}

static void close_desktop_keyboard(Browser *browser)
{
    if (!browser->desktop_keyboard) return;
    g_subprocess_force_exit(browser->desktop_keyboard);
    g_clear_object(&browser->desktop_keyboard);
}

static void install_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    GSubprocess *process = G_SUBPROCESS(source);
    GWeakRef *reference = data;
    GError *error = NULL;
    const gboolean ok = g_subprocess_wait_check_finish(process, result, &error);
    GtkWidget *window = g_weak_ref_get(reference);
    if (window) {
        Browser *browser = g_object_get_data(G_OBJECT(window), "arcway-browser");
        if (browser && browser->window) {
            close_desktop_keyboard(browser);
            gtk_widget_set_sensitive(browser->install_game, TRUE);
            if (ok)
                show_error(browser, "Installed. Open Game Library from the dashboard to play.");
            else if (g_subprocess_get_if_exited(process) && g_subprocess_get_exit_status(process) == 126)
                show_error(browser, "Installation cancelled.");
            else
                show_error(browser, "Installation failed. Check administrator access and your internet connection.");
        }
        g_object_unref(window);
    }
    g_clear_error(&error);
    g_weak_ref_clear(reference);
    g_free(reference);
}

static void install_catalog_game(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    if (!gtk_widget_get_sensitive(browser->install_game)) return;
    const int index = gtk_combo_box_get_active(GTK_COMBO_BOX(browser->game_choice));
    if (index < 0 || (guint)index >= G_N_ELEMENTS(catalog)) return;
    GError *error = NULL;
    GSubprocess *process = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error,
        "/usr/bin/pkexec", "--disable-internal-agent",
        "/usr/libexec/arcway-install-game", catalog[index].package, NULL);
    if (!process) {
        show_error(browser, error->message);
        g_error_free(error);
        return;
    }
    gtk_widget_set_sensitive(browser->install_game, FALSE);
    if (browser->pad.device) {
        browser->desktop_keyboard = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, NULL,
            "/usr/bin/onboard", "--layout=Compact", NULL);
    }
    show_error(browser, browser->desktop_keyboard
        ? "Approve the system prompt. Tap Share to use the pointer and on-screen keyboard."
        : "Installing from Debian. Approve the system prompt if it appears.");
    GWeakRef *reference = g_new0(GWeakRef, 1);
    g_weak_ref_init(reference, browser->window);
    g_subprocess_wait_check_async(process, NULL, install_finished, reference);
    g_object_unref(process);
}

static void browser_destroyed(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    browser->window = NULL;
    close_desktop_keyboard(browser);
    if (browser->pad_timer) {
        g_source_remove(browser->pad_timer);
        browser->pad_timer = 0;
    }
}

static void navigate_address(Browser *browser, const char *address, PadPanel panel)
{
    char target[ARCWAY_URL_CAPACITY];
    if (!arcway_address(address, target))
        return;
    GUri *uri = g_uri_parse(target, G_URI_FLAGS_PARSE_RELAXED, NULL);
    const gboolean valid = uri && g_uri_get_host(uri) && *g_uri_get_host(uri);
    if (uri)
        g_uri_unref(uri);
    if (!valid) {
        show_error(browser, "Enter a valid web address.");
        return;
    }
    set_panel(browser, panel);
    webkit_web_view_load_uri(browser->web, target);
}

static void go(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    navigate_address(browser, gtk_entry_get_text(GTK_ENTRY(browser->address)), PANEL_CLOSED);
}

static void back(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    webkit_web_view_go_back(browser->web);
}

static void forward(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    webkit_web_view_go_forward(browser->web);
}

static void reload(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    webkit_web_view_reload(browser->web);
}

static void close_browser(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    gtk_window_close(GTK_WINDOW(browser->window));
}

static void update_navigation(Browser *browser)
{
    gtk_widget_set_sensitive(browser->back, webkit_web_view_can_go_back(browser->web));
    gtk_widget_set_sensitive(browser->forward, webkit_web_view_can_go_forward(browser->web));
    if (!gtk_widget_has_focus(browser->address)) {
        const char *uri = webkit_web_view_get_uri(browser->web);
        gtk_entry_set_text(GTK_ENTRY(browser->address), arcway_web_url(uri) ? uri : "");
    }
}

static void uri_changed(WebKitWebView *view, GParamSpec *property, Browser *browser)
{
    (void)view;
    (void)property;
    update_navigation(browser);
}

static void load_changed(WebKitWebView *view, WebKitLoadEvent event, Browser *browser)
{
    (void)view;
    if (event == WEBKIT_LOAD_STARTED) {
        if (browser->field_keyboard) close_keyboard(browser);
        gtk_widget_hide(browser->message);
    }
    if (event == WEBKIT_LOAD_COMMITTED || event == WEBKIT_LOAD_FINISHED)
        update_navigation(browser);
    if (event == WEBKIT_LOAD_FINISHED && browser->pad_ui.panel == PANEL_PAGE)
        webkit_web_view_evaluate_javascript(view, arcway_page_action(PAD_DOWN),
            -1, NULL, NULL, NULL, NULL, NULL);
}

static gboolean load_failed(WebKitWebView *view, WebKitLoadEvent event,
                            const char *uri, GError *error, Browser *browser)
{
    (void)view;
    (void)event;
    (void)uri;
    if (!g_error_matches(error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED))
        show_error(browser, error->message);
    return TRUE;
}

static void process_terminated(WebKitWebView *view, WebKitWebProcessTerminationReason reason,
                               Browser *browser)
{
    (void)view;
    (void)reason;
    show_error(browser, "The page stopped responding. Reload to try again.");
}

static gboolean decide_policy(WebKitWebView *view, WebKitPolicyDecision *decision,
                              WebKitPolicyDecisionType type, Browser *browser)
{
    (void)browser;
    if (type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
        return FALSE;
    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(
        WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    WebKitURIRequest *request = webkit_navigation_action_get_request(action);
    if (webkit_navigation_action_is_user_gesture(action) &&
        arcway_web_url(webkit_uri_request_get_uri(request)))
        webkit_web_view_load_request(view, request);
    webkit_policy_decision_ignore(decision);
    return TRUE;
}

static gboolean key_pressed(GtkWidget *widget, GdkEventKey *event, Browser *browser)
{
    // The default Linux XKB layout maps evdev F13 (X11 keycode 191) to Tools.
    if (event->keyval == GDK_KEY_F13 ||
        (event->keyval == GDK_KEY_Tools && event->hardware_keycode == 191)) {
        if (browser->pad_ui.panel == PANEL_CLOSED) {
            const char *uri = webkit_web_view_get_uri(browser->web);
            set_panel(browser, g_strcmp0(uri, arcway_home_url) == 0 ? PANEL_CONTROLS : PANEL_PAGE);
        }
        return TRUE;
    }
    if (event->keyval == GDK_KEY_Escape && gtk_widget_get_visible(browser->games_panel)) {
        hide_game_catalog(NULL, browser);
        return TRUE;
    }
    if (event->keyval == GDK_KEY_Escape && browser->pad_ui.panel != PANEL_CLOSED) {
        if (browser->pad_ui.panel == PANEL_KEYBOARD) close_keyboard(browser);
        else set_panel(browser, browser->pad_ui.panel == PANEL_CONTROLS ? PANEL_CLOSED : PANEL_CONTROLS);
        return TRUE;
    }
    if (!(event->state & GDK_CONTROL_MASK))
        return FALSE;
    switch (event->keyval) {
    case GDK_KEY_l:
        gtk_widget_grab_focus(browser->address);
        gtk_editable_select_region(GTK_EDITABLE(browser->address), 0, -1);
        return TRUE;
    case GDK_KEY_k:
        browser->field_keyboard = FALSE;
        set_panel(browser, PANEL_KEYBOARD);
        return TRUE;
    case GDK_KEY_g:
        show_game_catalog(NULL, browser);
        return TRUE;
    case GDK_KEY_d:
        save_web_game(NULL, browser);
        return TRUE;
    case GDK_KEY_r:
        reload(widget, browser);
        return TRUE;
    case GDK_KEY_w:
        close_browser(widget, browser);
        return TRUE;
    default:
        return FALSE;
    }
}

static GtkWidget *button(GtkWidget *toolbar, const char *title, const char *label,
                         GCallback action, Browser *browser)
{
    GtkWidget *widget = gtk_button_new_with_label(title);
    gtk_widget_set_tooltip_text(widget, label);
    atk_object_set_name(gtk_widget_get_accessible(widget), label);
    gtk_box_pack_start(GTK_BOX(toolbar), widget, FALSE, FALSE, 0);
    g_signal_connect(widget, "clicked", action, browser);
    return widget;
}

static void refresh_panel(Browser *browser)
{
    if (browser->pad_ui.panel == PANEL_CONTROLS) {
        const int selected = browser->pad_ui.row * COMMAND_COLUMNS + browser->pad_ui.column;
        for (int index = 0; index < COMMAND_COUNT; ++index) {
            GtkStyleContext *style = gtk_widget_get_style_context(browser->commands[index]);
            if (index == selected) gtk_style_context_add_class(style, "suggested-action");
            else gtk_style_context_remove_class(style, "suggested-action");
        }
    } else if (browser->pad_ui.panel == PANEL_KEYBOARD) {
        for (int row = 0; row < KEY_ROWS; ++row) {
            for (int col = 0; col < arcway_key_count(row); ++col) {
                GtkWidget *key = browser->keys[row][col];
                char letter[2];
                const char *label = browser->field_keyboard && row == KEY_ROWS - 1 && col == KEY_GO ?
                    "Done" : arcway_key_label(&browser->pad_ui, row, col, letter);
                gtk_button_set_label(GTK_BUTTON(key), label);
                GtkStyleContext *style = gtk_widget_get_style_context(key);
                if (row == browser->pad_ui.row && col == browser->pad_ui.column)
                    gtk_style_context_add_class(style, "suggested-action");
                else gtk_style_context_remove_class(style, "suggested-action");
            }
        }
    }
}

static void set_panel(Browser *browser, PadPanel panel)
{
    if (panel != PANEL_KEYBOARD) browser->field_keyboard = FALSE;
    if (panel != PANEL_CLOSED && browser->games_panel)
        gtk_widget_hide(browser->games_panel);
    arcway_set_panel(&browser->pad_ui, panel);
    gtk_widget_hide(browser->controls_panel);
    gtk_widget_hide(browser->keyboard_panel);
    gtk_widget_hide(browser->page_hint);
    refresh_panel(browser);
    if (panel == PANEL_CLOSED || panel == PANEL_PAGE) {
        if (panel == PANEL_PAGE) gtk_widget_show(browser->page_hint);
        gtk_widget_grab_focus(GTK_WIDGET(browser->web));
    } else if (panel == PANEL_CONTROLS) {
        gtk_widget_show(browser->controls_panel);
        gtk_widget_grab_focus(browser->controls_panel);
    } else if (browser->field_keyboard) {
        gtk_widget_hide(browser->keyboard_address_row);
        gtk_widget_show(browser->keyboard_panel);
        gtk_widget_grab_focus(GTK_WIDGET(browser->web));
    } else {
        gtk_widget_show(browser->keyboard_address_row);
        gtk_entry_set_text(GTK_ENTRY(browser->pad_address), gtk_entry_get_text(GTK_ENTRY(browser->address)));
        gtk_widget_show(browser->keyboard_panel);
        gtk_widget_grab_focus(browser->pad_address);
        gtk_editable_select_region(GTK_EDITABLE(browser->pad_address), 0, -1);
    }
}

static void toggle_controls(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    set_panel(browser, browser->pad_ui.panel == PANEL_CLOSED ? PANEL_CONTROLS : PANEL_CLOSED);
}

static void open_pad_address(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    browser->field_keyboard = FALSE;
    set_panel(browser, PANEL_KEYBOARD);
}

static void cancel_pad_address(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    close_keyboard(browser);
}

static void submit_pad_address(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    navigate_address(browser, gtk_entry_get_text(GTK_ENTRY(browser->pad_address)),
        arcway_panel_after_address(&browser->pad_ui));
}

static void edit_pad_address(Browser *browser, const char *value, gboolean erase)
{
    if (browser->field_keyboard) {
        if (erase)
            webkit_web_view_execute_editing_command(browser->web, "DeleteBackward");
        else
            webkit_web_view_execute_editing_command_with_argument(browser->web, "InsertText", value);
        return;
    }
    GtkEditable *entry = GTK_EDITABLE(browser->pad_address);
    int start, end;
    if (gtk_editable_get_selection_bounds(entry, &start, &end)) {
        gtk_editable_delete_text(entry, start, end);
    } else {
        start = gtk_editable_get_position(entry);
        if (erase && start > 0) {
            gtk_editable_delete_text(entry, start - 1, start);
            --start;
        }
    }
    if (!erase) gtk_editable_insert_text(entry, value, -1, &start);
    gtk_editable_set_position(entry, start);
}

static void press_key(Browser *browser, int row, int column)
{
    if (row < KEY_ROWS - 1) {
        char letter[2];
        edit_pad_address(browser, arcway_key_label(&browser->pad_ui, row, column, letter), FALSE);
        browser->pad_ui.shifted = 0;
    } else {
        switch (column) {
        case KEY_SHIFT: browser->pad_ui.shifted = !browser->pad_ui.shifted; browser->pad_ui.symbols = 0; break;
        case KEY_SYMBOLS: browser->pad_ui.symbols = !browser->pad_ui.symbols; browser->pad_ui.shifted = 0; break;
        case KEY_SPACE: edit_pad_address(browser, " ", FALSE); break;
        case KEY_ERASE: edit_pad_address(browser, "", TRUE); break;
        case KEY_CLEAR:
            if (browser->field_keyboard) {
                webkit_web_view_execute_editing_command(browser->web, "SelectAll");
                edit_pad_address(browser, "", TRUE);
            } else {
                gtk_entry_set_text(GTK_ENTRY(browser->pad_address), "");
            }
            break;
        case KEY_GO:
            if (browser->field_keyboard) close_keyboard(browser);
            else submit_pad_address(NULL, browser);
            break;
        }
    }
    refresh_panel(browser);
}

static void key_clicked(GtkWidget *widget, Browser *browser)
{
    const int index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "arcway-index"));
    browser->pad_ui.row = index / KEY_COLUMNS;
    browser->pad_ui.column = index % KEY_COLUMNS;
    press_key(browser, browser->pad_ui.row, browser->pad_ui.column);
}

static void run_command(Browser *browser, BrowserCommand command)
{
    switch (command) {
    case COMMAND_ADDRESS: set_panel(browser, PANEL_KEYBOARD); break;
    case COMMAND_BACK: back(NULL, browser); break;
    case COMMAND_FORWARD: forward(NULL, browser); break;
    case COMMAND_RELOAD: reload(NULL, browser); break;
    case COMMAND_PAGE:
        set_panel(browser, PANEL_PAGE);
        webkit_web_view_evaluate_javascript(browser->web, arcway_page_action(PAD_DOWN), -1, NULL, NULL, NULL, NULL, NULL);
        break;
    case COMMAND_HOME: webkit_web_view_load_uri(browser->web, arcway_home_url); break;
    case COMMAND_PLAY: set_panel(browser, PANEL_CLOSED); break;
    case COMMAND_DASHBOARD: close_browser(NULL, browser); break;
    case COMMAND_GAMES: show_game_catalog(NULL, browser); break;
    case COMMAND_SAVE_GAME: save_web_game(NULL, browser); break;
    case COMMAND_COUNT: break;
    }
}

static void command_clicked(GtkWidget *widget, Browser *browser)
{
    run_command(browser, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "arcway-index")));
}

static gboolean poll_pad(gpointer data)
{
    Browser *browser = data;
    const gboolean active = gtk_window_is_active(GTK_WINDOW(browser->window));
    const int was_mouse = browser->pad.mouse_mode;
    if (browser->mouse_selection) {
        Display *display = GDK_DISPLAY_XDISPLAY(gtk_widget_get_display(browser->window));
        browser->pad.mouse_mode = XGetSelectionOwner(display, browser->mouse_selection) != None;
    }
    const PadInput input = arcway_pad_poll(&browser->pad, active);
    if (gtk_widget_get_visible(browser->games_panel)) {
        const int index = gtk_combo_box_get_active(GTK_COMBO_BOX(browser->game_choice));
        if (input == PAD_UP || input == PAD_DOWN)
            gtk_combo_box_set_active(GTK_COMBO_BOX(browser->game_choice),
                CLAMP(index + (input == PAD_DOWN ? 1 : -1), 0, (int)G_N_ELEMENTS(catalog) - 1));
        else if (input == PAD_SELECT)
            install_catalog_game(NULL, browser);
        else if (input == PAD_CANCEL || input == PAD_MENU)
            hide_game_catalog(NULL, browser);
        return G_SOURCE_CONTINUE;
    }
    if (active) {
        const char *uri = webkit_web_view_get_uri(browser->web);
        const gboolean home = !uri || g_strcmp0(uri, arcway_home_url) == 0;
        if (arcway_prefer_pad_on_home(&browser->pad_ui, browser->pad.device != NULL, home))
            set_panel(browser, PANEL_CONTROLS);
        if (was_mouse && !browser->pad.mouse_mode && browser->pad_ui.panel == PANEL_CLOSED && !browser->fullscreen)
            set_panel(browser, home ? PANEL_CONTROLS : PANEL_PAGE);
    }
    if (input == PAD_NONE || input == PAD_PLAY) return G_SOURCE_CONTINUE;
    if (input == PAD_MENU) {
        if (browser->pad_ui.panel == PANEL_CLOSED) {
            if (browser->fullscreen) {
                webkit_web_view_evaluate_javascript(browser->web,
                    "if(document.fullscreenElement)document.exitFullscreen()", -1, NULL, NULL, NULL, NULL, NULL);
            }
            set_panel(browser, PANEL_CONTROLS);
        } else {
            set_panel(browser, PANEL_CLOSED);
        }
        return G_SOURCE_CONTINUE;
    }
    if (browser->pad_ui.panel == PANEL_CLOSED) {
        if (input == PAD_KEYBOARD && g_strcmp0(webkit_web_view_get_uri(browser->web), arcway_home_url) == 0)
            set_panel(browser, PANEL_KEYBOARD);
        return G_SOURCE_CONTINUE;
    }
    if (browser->pad_ui.panel == PANEL_PAGE) {
        if (input == PAD_CANCEL) set_panel(browser, PANEL_CONTROLS);
        else if (input == PAD_KEYBOARD) set_panel(browser, PANEL_KEYBOARD);
        else {
            const char *script = arcway_page_action(input);
            if (script)
                webkit_web_view_evaluate_javascript(browser->web, script, -1, NULL, NULL, NULL, NULL, NULL);
        }
        return G_SOURCE_CONTINUE;
    }
    switch (input) {
    case PAD_UP: case PAD_DOWN: case PAD_LEFT: case PAD_RIGHT:
        arcway_move_selection(&browser->pad_ui, input);
        refresh_panel(browser);
        break;
    case PAD_SELECT:
        if (browser->pad_ui.panel == PANEL_KEYBOARD)
            press_key(browser, browser->pad_ui.row, browser->pad_ui.column);
        else
            run_command(browser, browser->pad_ui.row * COMMAND_COLUMNS + browser->pad_ui.column);
        break;
    case PAD_CANCEL:
        if (browser->pad_ui.panel == PANEL_KEYBOARD) close_keyboard(browser);
        else set_panel(browser, PANEL_CLOSED);
        break;
    case PAD_ERASE:
        if (browser->pad_ui.panel == PANEL_KEYBOARD) edit_pad_address(browser, "", TRUE);
        break;
    case PAD_KEYBOARD:
        if (browser->pad_ui.panel == PANEL_CONTROLS) set_panel(browser, PANEL_KEYBOARD);
        break;
    case PAD_BACK:
        if (browser->pad_ui.panel == PANEL_CONTROLS) back(NULL, browser);
        break;
    case PAD_FORWARD:
        if (browser->pad_ui.panel == PANEL_CONTROLS) forward(NULL, browser);
        break;
    default: break;
    }
    return G_SOURCE_CONTINUE;
}

static GtkWidget *panel_row(GtkWidget *panel)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
    gtk_box_pack_start(GTK_BOX(panel), row, FALSE, FALSE, 0);
    return row;
}

static GtkWidget *new_panel(GtkWidget *layout, const char *hint)
{
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_set_can_focus(panel, TRUE);
    gtk_container_set_border_width(GTK_CONTAINER(panel), 10);
    GtkWidget *label = gtk_label_new(hint);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_pack_start(GTK_BOX(panel), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layout), panel, FALSE, FALSE, 0);
    return panel;
}

static GtkWidget *panel_button(GtkWidget *row, const char *title, GCallback action, int index, Browser *browser)
{
    GtkWidget *widget = gtk_button_new_with_label(title);
    gtk_widget_set_focus_on_click(widget, FALSE);
    gtk_widget_set_size_request(widget, -1, 34);
    gtk_box_pack_start(GTK_BOX(row), widget, TRUE, TRUE, 0);
    g_object_set_data(G_OBJECT(widget), "arcway-index", GINT_TO_POINTER(index));
    g_signal_connect(widget, "clicked", action, browser);
    return widget;
}

static void setup_pad_panels(GtkWidget *layout, Browser *browser)
{
    browser->controls_panel = new_panel(layout,
        "Browser controls    D-pad Move · A Select · Y Keyboard · Hold Menu for controls");
    for (int index = 0; index < COMMAND_COUNT;) {
        GtkWidget *row = panel_row(browser->controls_panel);
        for (int col = 0; col < COMMAND_COLUMNS && index < COMMAND_COUNT; ++col, ++index)
            browser->commands[index] = panel_button(row, arcway_commands[index],
                G_CALLBACK(command_clicked), index, browser);
    }

    browser->keyboard_panel = new_panel(layout,
        "On-screen keyboard    D-pad Move · A Type · X Delete · B Cancel");
    GtkWidget *edit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    browser->keyboard_address_row = edit;
    gtk_box_pack_start(GTK_BOX(browser->keyboard_panel), edit, FALSE, FALSE, 0);
    browser->pad_address = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(browser->pad_address), "Address or search");
    gtk_entry_set_max_length(GTK_ENTRY(browser->pad_address), ARCWAY_ADDRESS_LIMIT);
    gtk_box_pack_start(GTK_BOX(edit), browser->pad_address, TRUE, TRUE, 0);
    g_signal_connect(browser->pad_address, "activate", G_CALLBACK(submit_pad_address), browser);
    button(edit, "Cancel", "Close the on-screen keyboard", G_CALLBACK(cancel_pad_address), browser);

    for (int row = 0; row < KEY_ROWS; ++row) {
        GtkWidget *keys = panel_row(browser->keyboard_panel);
        for (int col = 0; col < arcway_key_count(row); ++col)
            browser->keys[row][col] = panel_button(keys, "", G_CALLBACK(key_clicked), row * KEY_COLUMNS + col, browser);
    }
    gtk_widget_show_all(browser->controls_panel);
    gtk_widget_show_all(browser->keyboard_panel);
    gtk_widget_set_no_show_all(browser->controls_panel, TRUE);
    gtk_widget_set_no_show_all(browser->keyboard_panel, TRUE);
    gtk_widget_hide(browser->controls_panel);
    gtk_widget_hide(browser->keyboard_panel);
}

static gboolean enter_fullscreen(WebKitWebView *view, Browser *browser)
{
    (void)view;
    browser->fullscreen = TRUE;
    return FALSE;
}

static gboolean leave_fullscreen(WebKitWebView *view, Browser *browser)
{
    (void)view;
    browser->fullscreen = FALSE;
    return FALSE;
}

static void release_browser(gpointer data)
{
    Browser *browser = data;
    if (browser->pad_timer) g_source_remove(browser->pad_timer);
    arcway_pad_close(&browser->pad);
    g_free(browser);
}

static void startup(GApplication *app, gpointer data)
{
    (void)app;
    (void)data;
    g_set_application_name("Arcway Web");
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    webkit_web_context_register_uri_scheme(webkit_web_context_get_default(), "arcway", start_page, NULL, NULL);
}

static void activate(GtkApplication *app, gpointer data)
{
    (void)data;
    GList *windows = gtk_application_get_windows(app);
    if (windows) {
        gtk_window_present(GTK_WINDOW(windows->data));
        return;
    }

    Browser *browser = g_new0(Browser, 1);
    browser->window = gtk_application_window_new(app);
    g_object_set_data_full(G_OBJECT(browser->window), "arcway-browser", browser, release_browser);
    g_signal_connect(browser->window, "destroy", G_CALLBACK(browser_destroyed), browser);
    gtk_window_set_title(GTK_WINDOW(browser->window), "Arcway Web");
    gtk_window_set_default_size(GTK_WINDOW(browser->window), 1080, 680);
    gtk_widget_set_size_request(browser->window, 660, 490);
    g_signal_connect(browser->window, "key-press-event", G_CALLBACK(key_pressed), browser);

    GtkWidget *layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_container_set_border_width(GTK_CONTAINER(toolbar), 8);
    gtk_container_add(GTK_CONTAINER(browser->window), layout);
    gtk_box_pack_start(GTK_BOX(layout), toolbar, FALSE, FALSE, 0);

    button(toolbar, "Dashboard", "Return to dashboard", G_CALLBACK(close_browser), browser);
    browser->back = button(toolbar, "‹", "Back", G_CALLBACK(back), browser);
    browser->forward = button(toolbar, "›", "Forward", G_CALLBACK(forward), browser);
    button(toolbar, "↻", "Reload", G_CALLBACK(reload), browser);
    browser->address = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(browser->address), "Enter an address or search");
    gtk_entry_set_max_length(GTK_ENTRY(browser->address), ARCWAY_ADDRESS_LIMIT);
    atk_object_set_name(gtk_widget_get_accessible(browser->address), "Address or search");
    gtk_box_pack_start(GTK_BOX(toolbar), browser->address, TRUE, TRUE, 0);
    g_signal_connect(browser->address, "activate", G_CALLBACK(go), browser);
    button(toolbar, "Go", "Go to address", G_CALLBACK(go), browser);
    button(toolbar, "⌨", "On-screen keyboard", G_CALLBACK(open_pad_address), browser);
    button(toolbar, "Controller", "Controller controls", G_CALLBACK(toggle_controls), browser);
    button(toolbar, "Games", "Install Debian games", G_CALLBACK(show_game_catalog), browser);

    browser->games_panel = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(browser->games_panel), 8);
    gtk_box_pack_start(GTK_BOX(layout), browser->games_panel, FALSE, FALSE, 0);
    browser->game_choice = gtk_combo_box_text_new();
    for (guint index = 0; index < G_N_ELEMENTS(catalog); ++index)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(browser->game_choice), catalog[index].label);
    gtk_combo_box_set_active(GTK_COMBO_BOX(browser->game_choice), 0);
    atk_object_set_name(gtk_widget_get_accessible(browser->game_choice), "Debian game");
    gtk_box_pack_start(GTK_BOX(browser->games_panel), browser->game_choice, TRUE, TRUE, 0);
    browser->install_game = button(browser->games_panel, "Install", "Install selected game",
        G_CALLBACK(install_catalog_game), browser);
    button(browser->games_panel, "Save web game", "Save this page to Game Library",
        G_CALLBACK(save_web_game), browser);
    button(browser->games_panel, "Close", "Close game catalog", G_CALLBACK(hide_game_catalog), browser);
    gtk_widget_show_all(browser->games_panel);
    gtk_widget_set_no_show_all(browser->games_panel, TRUE);
    gtk_widget_hide(browser->games_panel);

    g_autoptr(WebKitUserContentManager) content = webkit_user_content_manager_new();
    g_signal_connect_object(content, "script-message-received::arcwayField",
        G_CALLBACK(page_field_focused), G_OBJECT(browser->window), 0);
    webkit_user_content_manager_register_script_message_handler_in_world(content, "arcwayField", "ArcwayInput");
    WebKitUserScript *input_script = webkit_user_script_new_for_world(text_field_script,
        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
        "ArcwayInput", NULL, NULL);
    webkit_user_content_manager_add_script(content, input_script);
    webkit_user_script_unref(input_script);
    browser->web = WEBKIT_WEB_VIEW(webkit_web_view_new_with_user_content_manager(content));
    webkit_settings_set_enable_fullscreen(webkit_web_view_get_settings(browser->web), TRUE);
    browser->message = gtk_label_new("");
    gtk_widget_set_no_show_all(browser->message, TRUE);
    gtk_label_set_xalign(GTK_LABEL(browser->message), 0);
    gtk_label_set_ellipsize(GTK_LABEL(browser->message), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(browser->message, 10);
    gtk_widget_set_margin_end(browser->message, 10);
    gtk_box_pack_start(GTK_BOX(layout), GTK_WIDGET(browser->web), TRUE, TRUE, 0);
    setup_pad_panels(layout, browser);
    browser->page_hint = gtk_label_new("Page links    ↑ ↓ Focus · ← → Scroll · A Open · B Controls · Menu Play");
    gtk_label_set_xalign(GTK_LABEL(browser->page_hint), 0);
    gtk_widget_set_margin_start(browser->page_hint, 10);
    gtk_widget_set_margin_end(browser->page_hint, 10);
    gtk_widget_set_no_show_all(browser->page_hint, TRUE);
    gtk_box_pack_start(GTK_BOX(layout), browser->page_hint, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(layout), browser->message, FALSE, FALSE, 4);
    g_signal_connect(browser->web, "load-changed", G_CALLBACK(load_changed), browser);
    g_signal_connect(browser->web, "notify::uri", G_CALLBACK(uri_changed), browser);
    g_signal_connect(browser->web, "load-failed", G_CALLBACK(load_failed), browser);
    g_signal_connect(browser->web, "decide-policy", G_CALLBACK(decide_policy), browser);
    g_signal_connect(browser->web, "web-process-terminated", G_CALLBACK(process_terminated), browser);

    g_signal_connect(browser->web, "enter-fullscreen", G_CALLBACK(enter_fullscreen), browser);
    g_signal_connect(browser->web, "leave-fullscreen", G_CALLBACK(leave_fullscreen), browser);
    update_navigation(browser);
    webkit_web_view_load_uri(browser->web, arcway_home_url);
    gtk_widget_show_all(browser->window);
    gtk_widget_grab_focus(browser->address);
    gtk_window_present(GTK_WINDOW(browser->window));
    GdkDisplay *display = gtk_widget_get_display(browser->window);
    if (GDK_IS_X11_DISPLAY(display))
        browser->mouse_selection = XInternAtom(GDK_DISPLAY_XDISPLAY(display), ARCWAY_PAD_MOUSE_SELECTION, False);
    if (arcway_pad_init(&browser->pad))
        browser->pad_timer = g_timeout_add(25, poll_pad, browser);
}

static int command_line(GApplication *app, GApplicationCommandLine *command, gpointer data)
{
    (void)data;
    const char *id = NULL;
    GVariantDict *options = g_application_command_line_get_options_dict(command);
    if (!g_variant_dict_lookup(options, "saved-game", "&s", &id)) {
        g_application_activate(app);
        return 0;
    }
    if (strlen(id) != 64 || strspn(id, "0123456789abcdef") != 64)
        return 2;
    g_autofree gchar *path = saved_game_path(id);
    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (!g_key_file_load_from_file(entry, path, G_KEY_FILE_NONE, NULL))
        return 1;
    g_autofree gchar *address = g_key_file_get_string(entry, G_KEY_FILE_DESKTOP_GROUP,
        "X-Arcway-URL", NULL);
    if (!arcway_web_url(address)) return 2;
    g_application_activate(app);
    GList *windows = gtk_application_get_windows(GTK_APPLICATION(app));
    if (!windows) return 1;
    Browser *browser = g_object_get_data(G_OBJECT(windows->data), "arcway-browser");
    navigate_address(browser, address, PANEL_CLOSED);
    return 0;
}

int main(int argc, char **argv)
{
    GtkApplication *app = gtk_application_new("org.arcway.Web", G_APPLICATION_HANDLES_COMMAND_LINE);
    g_application_add_main_option(G_APPLICATION(app), "saved-game", 0, G_OPTION_FLAG_NONE,
        G_OPTION_ARG_STRING, "Open a saved web game", "ID");
    g_signal_connect(app, "startup", G_CALLBACK(startup), NULL);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    g_signal_connect(app, "command-line", G_CALLBACK(command_line), NULL);
    const int result = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return result;
}
