#include "pages.h"
#include "paths.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdlib.h>
#include <string.h>

struct GuiWindow {
    GtkWidget *window;
    GuiBridge *bridge;
    GuiDashboard dash;
    GuiSources srcs;
    GuiSettings settings;
    GuiSignin signin;
    GtkWidget *content;
    GtkStack *stack;
    AdwToastOverlay *toasts;
    GtkWidget *sidebar;
    GtkWidget *nav_btn[4];
    GtkWidget *nav_label[4];
    GtkWidget *bottom_nav;
    GtkWidget *nav_bottom[4];
    GtkWidget *wordmark;
    GtkWidget *connection;
    GtkWidget *conn_label;
    GtkWidget *session_label;
    int page;
    gboolean auth_prompt;
    int history[16];
    int hist_len;
    int hist_pos;
    gboolean hist_replaying;
};

static void add_history_shortcuts(GtkWindow *win, GuiWindow *w);
static gboolean on_window_close(GtkWindow *win, gpointer data);
static void host_toast(void *ctx, const char *message);
static void host_show_page(void *ctx, int page, const char *handle);

static const char *const nav_labels[4] = {"Dashboard", "Sources", "Settings", "Session"};
static const char *const nav_icons[4] = {"view-grid-symbolic", "view-list-symbolic",
                                          "preferences-system-symbolic", "avatar-default-symbolic"};

static void set_nav_active(GuiWindow *w, int page) {
    w->page = page;
    for (int i = 0; i < 4; i++) {
        GtkWidget *buttons[2] = {w->nav_btn[i], w->nav_bottom[i]};
        for (int j = 0; j < 2; j++) {
            if (!buttons[j]) continue;
            if (i == page) gtk_widget_add_css_class(buttons[j], "active");
            else gtk_widget_remove_css_class(buttons[j], "active");
        }
    }
}

static void on_nav_clicked(GtkButton *btn, gpointer user_data) {
    GuiWindow *w = (GuiWindow *)user_data;
    (void)btn;
    int page = (int)(intptr_t)g_object_get_data(G_OBJECT(btn), "page");
    gui_win_set_page(w, page, NULL);
}

static void open_sources_cb(const char *handle, gpointer user_data) {
    gui_win_set_page((GuiWindow *)user_data, 1, handle);
}

static GtkWidget *append_nav(GtkWidget *nav, int page, GuiWindow *w) {
    const char *label = nav_labels[page];
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "nav-button");
    gtk_widget_set_size_request(btn, -1, 44);
    gtk_widget_set_halign(btn, GTK_ALIGN_FILL);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(box, GTK_ALIGN_START);
    GtkWidget *icon = gtk_image_new_from_icon_name(nav_icons[page]);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 18);
    GtkWidget *text = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(text), 0);
    w->nav_label[page] = text;
    gtk_widget_set_tooltip_text(btn, label);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), text);
    gtk_button_set_child(GTK_BUTTON(btn), box);
    g_object_set_data(G_OBJECT(btn), "page", GINT_TO_POINTER(page));
    g_signal_connect(G_OBJECT(btn), "clicked", G_CALLBACK(on_nav_clicked), w);
    gtk_box_append(GTK_BOX(nav), btn);
    return btn;
}

static GtkWidget *append_bottom_nav(GtkWidget *bar, int page, GuiWindow *w) {
    const char *label = nav_labels[page];
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "bottom-nav-button");
    gtk_widget_set_hexpand(btn, TRUE);
    gtk_widget_set_size_request(btn, -1, 48);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_image_new_from_icon_name(nav_icons[page]);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 20);
    GtkWidget *text = gtk_label_new(label);
    gtk_widget_add_css_class(text, "bottom-nav-label");
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), text);
    gtk_button_set_child(GTK_BUTTON(btn), box);
    gtk_widget_set_tooltip_text(btn, label);
    g_object_set_data(G_OBJECT(btn), "page", GINT_TO_POINTER(page));
    g_signal_connect(G_OBJECT(btn), "clicked", G_CALLBACK(on_nav_clicked), w);
    gtk_box_append(GTK_BOX(bar), btn);
    return btn;
}

static GtkWidget *page_scroller(GtkWidget *child) {
    GtkWidget *sc = gtk_scrolled_window_new();
    /* GUI-177: NEVER would propagate the page's minimum width as the window's WM
     * minimum-size hint, making the 900/600 breakpoints unreachable by dragging. */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), child);
    gtk_widget_set_vexpand(sc, TRUE);
    return sc;
}

void gui_layout_compute(GuiLayout *out, int window_width) {
    if (window_width < 600) {
        out->mode = GUI_LAYOUT_MOBILE;
        out->sidebar_width = 0;
    } else if (window_width < 900) {
        out->mode = GUI_LAYOUT_RAIL;
        out->sidebar_width = 64;
    } else {
        out->mode = GUI_LAYOUT_WIDE;
        out->sidebar_width = 232;
    }
    int content_width = window_width - out->sidebar_width;
    out->metric_cols = out->mode == GUI_LAYOUT_MOBILE ? 1 : window_width < 1040 ? 2 : 4;
    out->settings_side_by_side = window_width >= 980;
    out->work_two_col = out->mode != GUI_LAYOUT_MOBILE && content_width >= 1000;
}

static void apply_responsive(GuiWindow *w, int width, int height) {
    if (!w) return;
    (void)height; /* GUI-168: pages size themselves, the shell only measures width */
    GuiLayout layout;
    gui_layout_compute(&layout, width);
    gboolean mobile = layout.mode == GUI_LAYOUT_MOBILE;
    gboolean compact = layout.mode != GUI_LAYOUT_WIDE;
    if (w->sidebar) {
        gtk_widget_set_visible(w->sidebar, !mobile);
        gtk_widget_set_size_request(w->sidebar, layout.sidebar_width, -1);
    }
    if (w->bottom_nav) gtk_widget_set_visible(w->bottom_nav, mobile);
    for (int i = 0; i < 4; i++)
        if (w->nav_label[i]) gtk_widget_set_visible(w->nav_label[i], !compact);
    if (w->wordmark) gtk_widget_set_visible(w->wordmark, !compact);
    if (w->connection) gtk_widget_set_visible(w->connection, !compact);
    if (w->conn_label) gtk_widget_set_visible(w->conn_label, !compact);
    if (w->session_label) gtk_widget_set_visible(w->session_label, !compact);
    if (w->settings.layout)
        g_object_set(G_OBJECT(w->settings.layout), "orientation",
                     layout.settings_side_by_side ? GTK_ORIENTATION_HORIZONTAL
                                                  : GTK_ORIENTATION_VERTICAL,
                     NULL);
    gui_page_dashboard_reflow(&w->dash, layout.metric_cols);
    gui_page_dashboard_set_mobile(&w->dash, mobile);
    gui_page_dashboard_set_compact(&w->dash, compact);
    gui_page_dashboard_set_two_col(&w->dash, layout.work_two_col);
    gui_page_sources_set_mobile(&w->srcs, mobile);
    gui_page_sources_set_compact(&w->srcs, compact && !mobile);
    gui_page_settings_set_mobile(&w->settings, mobile);
    gui_page_signin_set_mobile(&w->signin, mobile);
}

static void on_surface_layout(GdkSurface *surface, int width, int height, gpointer data) {
    (void)surface;
    apply_responsive((GuiWindow *)data, width, height);
}

static void on_window_realize(GtkWidget *widget, gpointer data) {
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(widget));
    if (surface) g_signal_connect(surface, "layout", G_CALLBACK(on_surface_layout), data);
}

static void on_window_map(GtkWidget *widget, gpointer data) {
    apply_responsive((GuiWindow *)data, gtk_widget_get_width(widget),
                     gtk_widget_get_height(widget));
}

static void on_window_gone(GtkWidget *widget, gpointer data) {
    GuiWindow *w = (GuiWindow *)data;
    if (w && w->window == widget) w->window = NULL;
}

GuiWindow *gui_win_new(GtkApplication *app, GuiBridge *b, int initial_page) {
    GuiWindow *w = calloc(1, sizeof(*w));
    w->bridge = b;
    w->hist_pos = -1;
    b->host.ctx = w;
    b->host.toast = host_toast;
    b->host.show_page = host_show_page;
    w->content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(sidebar, "sidebar");
    gtk_widget_set_size_request(sidebar, 232, -1);
    w->sidebar = sidebar;
    GtkWidget *identity = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *logo = g_file_test("TGF.png", G_FILE_TEST_EXISTS)
        ? gtk_image_new_from_file("TGF.png")
        : gtk_image_new_from_icon_name("image-missing-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(logo), 48);
    gtk_widget_add_css_class(logo, "brand-logo");
    gtk_widget_set_halign(logo, GTK_ALIGN_START);
    GtkWidget *wordmark = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *brand = gtk_label_new("TGF");
    gtk_label_set_xalign(GTK_LABEL(brand), 0);
    gtk_widget_add_css_class(brand, "brand");
    gtk_box_append(GTK_BOX(wordmark), brand);
    GtkWidget *version = gtk_label_new("v1.3.1");
    gtk_label_set_xalign(GTK_LABEL(version), 0);
    gtk_widget_add_css_class(version, "version");
    gtk_box_append(GTK_BOX(wordmark), version);
    w->wordmark = wordmark;
    gtk_box_append(GTK_BOX(identity), logo);
    gtk_box_append(GTK_BOX(identity), wordmark);
    gtk_box_append(GTK_BOX(sidebar), identity);
    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_vexpand(nav, TRUE);
    gtk_box_append(GTK_BOX(sidebar), nav);
    GtkWidget *connection = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(connection, "connection-card");
    w->connection = connection;
    GtkWidget *connected = gtk_label_new(b->state.metrics.started
        ? "Connecting…" : "Bot stopped");
    gtk_label_set_xalign(GTK_LABEL(connected), 0);
    char db_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db", db_path, sizeof db_path) != 0)
        snprintf(db_path, sizeof db_path, "tdlib_db");
    char session_text[TGF_PATH_MAX + 16];
    snprintf(session_text, sizeof session_text, "session: %s", db_path);
    GtkWidget *session = gtk_label_new(session_text);
    gtk_label_set_ellipsize(GTK_LABEL(session), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_tooltip_text(session, db_path);
    gtk_label_set_xalign(GTK_LABEL(session), 0);
    gtk_widget_add_css_class(session, "muted");
    w->conn_label = connected;
    w->session_label = session;
    gtk_box_append(GTK_BOX(connection), connected);
    gtk_box_append(GTK_BOX(connection), session);
    gtk_box_append(GTK_BOX(sidebar), connection);
    gtk_box_append(GTK_BOX(w->content), sidebar);
    GtkWidget *main = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(main, TRUE);
    gtk_box_append(GTK_BOX(w->content), main);
    w->stack = GTK_STACK(gtk_stack_new());
    gtk_widget_set_vexpand(GTK_WIDGET(w->stack), TRUE);
    w->toasts = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_toast_overlay_set_child(w->toasts, GTK_WIDGET(w->stack));
    gtk_widget_set_vexpand(GTK_WIDGET(w->toasts), TRUE);
    gtk_box_append(GTK_BOX(main), GTK_WIDGET(w->toasts));
    gboolean animations = TRUE;
    GtkSettings *gtk_settings = gtk_settings_get_default();
    if (gtk_settings) g_object_get(gtk_settings, "gtk-enable-animations", &animations, NULL);
    gtk_stack_set_transition_type(w->stack, animations
        ? GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT : GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_stack_set_transition_duration(w->stack, 200);
    gui_page_dashboard_init(&w->dash, b);
    w->dash.on_open_sources = open_sources_cb;
    w->dash.on_open_data = w;
    gui_page_sources_init(&w->srcs, b);
    gui_page_settings_init(&w->settings, b);
    gui_page_signin_init(&w->signin, b);
    gtk_stack_add_named(w->stack, page_scroller(w->dash.content), "Dashboard");
    gtk_stack_add_named(w->stack, page_scroller(w->srcs.content), "Sources");
    gtk_stack_add_named(w->stack, page_scroller(w->settings.content), "Settings");
    gtk_stack_add_named(w->stack, page_scroller(w->signin.content), "Session");
    for (int i = 0; i < 4; i++)
        w->nav_btn[i] = append_nav(nav, i, w);

    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(bottom, "bottom-nav");
    w->bottom_nav = bottom;
    for (int i = 0; i < 4; i++)
        w->nav_bottom[i] = append_bottom_nav(bottom, i, w);
    gtk_widget_set_visible(bottom, FALSE);
    gtk_box_append(GTK_BOX(main), bottom);

    gui_win_set_page(w, initial_page, NULL);
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content((AdwApplicationWindow *)win, w->content);
    gtk_window_set_default_size(GTK_WINDOW(win), 1280, 800);
    gtk_widget_set_size_request(win, 360, 480);
    g_signal_connect(G_OBJECT(win), "realize", G_CALLBACK(on_window_realize), w);
    g_signal_connect(G_OBJECT(win), "map", G_CALLBACK(on_window_map), w);
    g_signal_connect(G_OBJECT(win), "close-request", G_CALLBACK(on_window_close), w);
    g_signal_connect(G_OBJECT(win), "destroy", G_CALLBACK(on_window_gone), w);
    add_history_shortcuts(GTK_WINDOW(win), w);
    apply_responsive(w, 1280, 800);
    gtk_window_present(GTK_WINDOW(win));
    w->window = win;
    return w;
}

GuiWindow *gui_win_new_error(GtkApplication *app, GuiBridge *b, const char *message) {
    GuiWindow *w = calloc(1, sizeof(*w));
    w->bridge = b;
    w->hist_pos = -1;
    b->host.ctx = w;
    b->host.toast = host_toast;
    b->host.show_page = host_show_page;
    w->content = gtk_label_new(message ? message : "Cannot load config.json");
    gtk_label_set_wrap(GTK_LABEL(w->content), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(w->content), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_margin_start(w->content, 24);
    gtk_widget_set_margin_end(w->content, 24);
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content((AdwApplicationWindow *)win, w->content);
    gtk_window_set_default_size(GTK_WINDOW(win), 960, 640);
    gtk_widget_set_size_request(win, 360, 480);
    g_signal_connect(G_OBJECT(win), "close-request", G_CALLBACK(on_window_close), w);
    g_signal_connect(G_OBJECT(win), "destroy", G_CALLBACK(on_window_gone), w);
    gtk_window_present(GTK_WINDOW(win));
    w->window = win;
    return w;
}

void gui_win_free(GuiWindow *w) {
    if (!w) return;
    tgf_config_free(&w->settings.cfg);
    if (w->window) {
        gui_page_sources_shutdown(&w->srcs);
        gtk_window_destroy(GTK_WINDOW(w->window));
    }
    free(w);
}

void gui_win_set_page(GuiWindow *w, int page, const char *source_handle) {
    if (!w || page < 0 || page > 3) return;
    /* Pages live inside the per-page scrollers, so address them by stack name. */
    if (!w->hist_replaying) {
        if (w->hist_pos < 0 || w->history[w->hist_pos] != page) {
            w->hist_pos++;
            if (w->hist_pos >= 16) {
                for (int i = 1; i < 16; i++) w->history[i - 1] = w->history[i];
                w->hist_pos = 15;
            }
            w->history[w->hist_pos] = page;
            w->hist_len = w->hist_pos + 1;
        }
    }
    gtk_stack_set_visible_child_name(w->stack, nav_labels[page]);
    set_nav_active(w, page);
    if (page == 3)
        gui_page_signin_set_stopped(&w->signin, !w->bridge->state.metrics.started);
    if (page == 1 && source_handle) gui_page_sources_select(&w->srcs, source_handle);
}

GtkWidget *gui_win_get_content(GuiWindow *w) { return w ? w->content : NULL; }

GtkWidget *gui_win_get_window(GuiWindow *w) { return w ? w->window : NULL; }

static void hist_step(GuiWindow *w, int delta) {
    if (!w) return;
    int target = w->hist_pos + delta;
    if (target < 0 || target >= w->hist_len) return;
    w->hist_pos = target;
    w->hist_replaying = TRUE;
    gui_win_set_page(w, w->history[target], NULL);
    w->hist_replaying = FALSE;
}

static gboolean on_window_key(GtkEventControllerKey *ctl, guint keyval, guint keycode,
                              GdkModifierType state, gpointer data) {
    (void)ctl; (void)keycode;
    GuiWindow *w = (GuiWindow *)data;
    if (!(state & GDK_ALT_MASK)) return FALSE;
    if (keyval == GDK_KEY_Left) { hist_step(w, -1); return TRUE; }
    if (keyval == GDK_KEY_Right) { hist_step(w, 1); return TRUE; }
    return FALSE;
}

static void add_history_shortcuts(GtkWindow *win, GuiWindow *w) {
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_window_key), w);
    gtk_widget_add_controller(GTK_WIDGET(win), keys);
}

void gui_win_toast(GuiWindow *w, const char *message) {
    if (!w || !w->toasts || !message || !message[0]) return;
    AdwToast *toast = adw_toast_new(message);
    adw_toast_set_timeout(toast, 3);
    adw_toast_overlay_add_toast(w->toasts, toast);
}

static int auth_needs_input(int state) {
    return state == TGF_AUTH_PHONE || state == TGF_AUTH_CODE || state == TGF_AUTH_PASSWORD ||
           state == TGF_AUTH_QR_CODE || state == TGF_AUTH_REGISTRATION ||
           state == TGF_AUTH_OTHER_DEVICE_CONFIRMATION;
}

static gboolean on_window_close(GtkWindow *win, gpointer data) {
    (void)win;
    GuiWindow *w = (GuiWindow *)data;
    if (w) gui_page_sources_shutdown(&w->srcs);
    return FALSE;
}

static void host_toast(void *ctx, const char *message) {
    gui_win_toast((GuiWindow *)ctx, message);
}

static void host_show_page(void *ctx, int page, const char *handle) {
    gui_win_set_page((GuiWindow *)ctx, page, handle);
}

void gui_win_page_event(GuiBridge *b, const tgf_event *ev) {
    GuiWindow *w = (GuiWindow *)b->host.ctx;
    if (!w) return;
    switch (ev->kind) {
    case TGF_EV_AUTH_STATE:
        if (ev->auth == TGF_AUTH_CLOSING && w->bridge->state.metrics.started) {
            /* GUI-179: the TDLib client is closed (logout); go back to stopped so
             * Start bot spawns a fresh client and sign-in works again. */
            if (w->bridge->stop_core) w->bridge->stop_core(w->bridge);
            w->bridge->state.metrics.started = 0;
            if (w->conn_label) gtk_label_set_text(GTK_LABEL(w->conn_label), "Bot stopped");
        }
        gui_page_signin_event(&w->signin, ev);
        if (ev->auth == TGF_AUTH_CLOSING && !w->bridge->state.metrics.started)
            gui_page_signin_set_stopped(&w->signin, 1);
        gui_page_dashboard_event(&w->dash, ev);
        if (auth_needs_input(ev->auth)) {
            if (w->page != 3) {
                w->auth_prompt = TRUE;
                gui_win_set_page(w, 3, NULL);
            }
        } else if (ev->auth == TGF_AUTH_READY && w->auth_prompt) {
            w->auth_prompt = FALSE;
            gui_win_set_page(w, 0, NULL);
        }
        break;
    case TGF_EV_ERROR:
        gui_page_signin_event(&w->signin, ev);
        gui_page_dashboard_event(&w->dash, ev);
        gui_win_toast(w, ev->text);
        break;
    case TGF_EV_SOURCE_STATE:
    case TGF_EV_FORWARDED:
    case TGF_EV_SKIPPED:
        gui_page_sources_event(&w->srcs, ev);
        gui_page_dashboard_event(&w->dash, ev);
        break;
    case TGF_EV_CONNECTION_STATE:
        if (w->conn_label)
            gtk_label_set_text(GTK_LABEL(w->conn_label),
                ev->conn == TGF_CONN_READY ? "TDLib connected"
                : ev->conn == TGF_CONN_LOST ? "Connection lost" : "Connecting…");
        gui_page_dashboard_event(&w->dash, ev);
        break;
    case TGF_EV_LOG:
        gui_page_sources_event(&w->srcs, ev);
        gui_page_dashboard_event(&w->dash, ev);
        break;
    case TGF_EV_QUEUE:
    case TGF_EV_NEXT_FORWARD_IN:
        gui_page_dashboard_event(&w->dash, ev);
        break;
    case TGF_EV_PIPELINE_STATE:
        gui_page_sources_event(&w->srcs, ev);
        gui_page_dashboard_event(&w->dash, ev);
        gui_page_signin_set_stopped(&w->signin, ev->pipe != TGF_PIPE_RUNNING);
        break;
    default:
        break;
    }
}
