#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#include "common.h"
#include "controller.h"

typedef struct {
    GtkWidget *window;
    GtkWidget *address;
    GtkWidget *back;
    GtkWidget *forward;
    GtkWidget *message;
    WebKitWebView *web;
    GtkWidget *controls_panel, *keyboard_panel, *pad_address, *page_hint;
    GtkWidget *commands[COMMAND_COUNT], *keys[KEY_ROWS][KEY_COLUMNS];
    ArcwayPad pad;
    BrowserPad pad_ui;
    gboolean fullscreen;
    guint pad_timer;
} Browser;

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
    if (event == WEBKIT_LOAD_STARTED)
        gtk_widget_hide(browser->message);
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
    if (event->keyval == GDK_KEY_Escape && browser->pad_ui.panel != PANEL_CLOSED) {
        set_panel(browser, browser->pad_ui.panel == PANEL_CONTROLS ? PANEL_CLOSED : PANEL_CONTROLS);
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
        set_panel(browser, PANEL_KEYBOARD);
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
                gtk_button_set_label(GTK_BUTTON(key), arcway_key_label(&browser->pad_ui, row, col, letter));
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
    } else {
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
    set_panel(browser, PANEL_KEYBOARD);
}

static void cancel_pad_address(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    set_panel(browser, PANEL_CONTROLS);
}

static void submit_pad_address(GtkWidget *widget, Browser *browser)
{
    (void)widget;
    navigate_address(browser, gtk_entry_get_text(GTK_ENTRY(browser->pad_address)),
        arcway_panel_after_address(&browser->pad_ui));
}

static void edit_pad_address(Browser *browser, const char *value, gboolean erase)
{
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
        case KEY_CLEAR: gtk_entry_set_text(GTK_ENTRY(browser->pad_address), ""); break;
        case KEY_GO: submit_pad_address(NULL, browser); break;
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
    const PadInput input = arcway_pad_poll(&browser->pad, active);
    if (active) {
        const char *uri = webkit_web_view_get_uri(browser->web);
        const gboolean home = !uri || g_strcmp0(uri, arcway_home_url) == 0;
        if (arcway_prefer_pad_on_home(&browser->pad_ui, browser->pad.device != NULL, home))
            set_panel(browser, PANEL_CONTROLS);
    }
    if (input == PAD_NONE) return G_SOURCE_CONTINUE;
    if (input == PAD_PLAY) {
        if (browser->pad_ui.panel != PANEL_CLOSED) set_panel(browser, PANEL_CLOSED);
        return G_SOURCE_CONTINUE;
    }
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
    case PAD_CANCEL: set_panel(browser, browser->pad_ui.panel == PANEL_KEYBOARD ? PANEL_CONTROLS : PANEL_CLOSED); break;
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
        "Browser controls    D-pad or stick Move · A Select · Y Keyboard · Menu Play");
    for (int index = 0; index < COMMAND_COUNT;) {
        GtkWidget *row = panel_row(browser->controls_panel);
        for (int col = 0; col < COMMAND_COLUMNS; ++col, ++index)
            browser->commands[index] = panel_button(row, arcway_commands[index],
                G_CALLBACK(command_clicked), index, browser);
    }

    browser->keyboard_panel = new_panel(layout,
        "On-screen keyboard    D-pad Move · A Type · X Delete · B Cancel");
    GtkWidget *edit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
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
    GtkWindow *existing = gtk_application_get_active_window(app);
    if (existing) {
        gtk_window_present(existing);
        return;
    }

    Browser *browser = g_new0(Browser, 1);
    browser->window = gtk_application_window_new(app);
    g_object_set_data_full(G_OBJECT(browser->window), "arcway-browser", browser, release_browser);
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

    browser->web = WEBKIT_WEB_VIEW(webkit_web_view_new());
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
    if (arcway_pad_init(&browser->pad))
        browser->pad_timer = g_timeout_add(25, poll_pad, browser);
}

int main(int argc, char **argv)
{
    GtkApplication *app = gtk_application_new("org.arcway.Web", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "startup", G_CALLBACK(startup), NULL);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    const int result = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return result;
}
