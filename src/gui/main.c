#include "gui.h"
#include "pages.h"
#include "paths.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>

static AdwApplication *g_app = NULL;
static GuiWindow *g_win = NULL;
static GtkWidget *g_setup = NULL;
static void start_app(GtkApplication *app, int autostart);
static GuiBridge g_bridge;
static tgf_ctx *g_core_ctx = NULL;
static guint g_idle_id = 0;

static void on_color_scheme_changed(AdwStyleManager *manager, GParamSpec *pspec,
                                    gpointer user_data) {
    (void)manager;
    (void)pspec;
    gboolean dark = TRUE;
    g_object_get(adw_style_manager_get_default(), "dark", &dark, NULL);
    gui_theme_load(GTK_CSS_PROVIDER(user_data), dark);
}

static void install_css(void) {
    GtkCssProvider *provider = gtk_css_provider_new();
    gboolean dark = TRUE;
    g_object_get(adw_style_manager_get_default(), "dark", &dark, NULL);
    gui_theme_load(provider, dark);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_signal_connect_object(adw_style_manager_get_default(), "notify::dark",
                            G_CALLBACK(on_color_scheme_changed), provider, 0);
    g_object_unref(provider);
}

static void gui_release_instance_lock(void);

static gboolean dispatch_cb(gpointer user_data) {
    GuiBridge *b = (GuiBridge *)user_data;
    tgf_event ev;
    while (tgf_next_event(b->ctx, &ev)) gui_bridge_event(b, &ev);
    return G_SOURCE_CONTINUE;
}

static void stop_bot(GuiBridge *b) {
    (void)b;
    if (g_core_ctx) tgf_stop(g_core_ctx);
    gui_release_instance_lock(); /* 10 §8: release on tgf_stop so Start bot can re-lock */
}

static void stop_core(void) {
    if (g_idle_id) { g_source_remove(g_idle_id); g_idle_id = 0; }
    if (g_core_ctx) { tgf_stop(g_core_ctx); tgf_destroy(g_core_ctx); g_core_ctx = NULL; }
    g_bridge.ctx = NULL;
    gui_release_instance_lock();
}

/* Instance lock on tdlib_db/ (10 §8, GUI-074): one frontend per session directory.
 * Returns 0 on success, -1 with a message for the user on contention. */
static int gui_acquire_instance_lock(char *msg, size_t msglen) {
    char db_dir[TGF_PATH_MAX];
    char lock_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db", db_dir, sizeof db_dir) != 0 ||
        paths_state_file("tdlib_db/tgf.lock", lock_path, sizeof lock_path) != 0) {
        snprintf(msg, msglen, "Cannot resolve the state directory");
        return -1;
    }
    mkdir(db_dir, 0700);
    FILE *f = fopen(lock_path, "r");
    if (f) {
        long pid = 0;
        int have = fscanf(f, "%ld", &pid) == 1 && pid > 0;
        fclose(f);
        if (have && pid == (long)getpid()) return 0; /* already ours (e.g. after logout) */
        if (have && kill((pid_t)pid, 0) == 0) {
            snprintf(msg, msglen, "Instance lock held by PID %ld on tdlib_db/", pid);
            return -1;
        }
    }
    f = fopen(lock_path, "w");
    if (!f) {
        snprintf(msg, msglen, "Cannot write the instance lock");
        return -1;
    }
    fprintf(f, "%d\n", (int)getpid());
    fclose(f);
    return 0;
}

static void gui_release_instance_lock(void) {
    char lock_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db/tgf.lock", lock_path, sizeof lock_path) != 0) return;
    /* Only remove our own lock: stop_core() also runs on activate before we ever
     * acquired it, and deleting another instance's lock would defeat GUI-074. */
    FILE *f = fopen(lock_path, "r");
    if (!f) return;
    long pid = 0;
    int ours = fscanf(f, "%ld", &pid) == 1 && pid == (long)getpid();
    fclose(f);
    if (ours) remove(lock_path);
}

static int start_bot(GuiBridge *b) {
    (void)b;
    if (!g_core_ctx) return -1;
    b->start_err[0] = 0;
    char lock_msg[192];
    if (gui_acquire_instance_lock(lock_msg, sizeof lock_msg) != 0) {
        snprintf(b->start_err, sizeof b->start_err, "%s", lock_msg);
        return -1;
    }
    /* 10 §8 / GUI-179: after a logout the previous thread ended; join it so
     * tgf_start spawns a fresh thread and TDLib client. */
    tgf_stop(g_core_ctx);
    if (tgf_start(g_core_ctx) != TGF_OK) {
        gui_release_instance_lock();
        return -1;
    }
    if (!g_idle_id)
        g_idle_id = g_timeout_add(50, (GSourceFunc)dispatch_cb, &g_bridge);
    return 0;
}

static void on_window_destroy(GtkWindow *win, gpointer user_data) {
    (void)win;
    (void)user_data;
    stop_core();
    g_application_quit(G_APPLICATION(g_app));
}

static void on_setup_destroy(GtkWindow *win, gpointer user_data) {
    (void)user_data;
    if (g_setup != GTK_WIDGET(win)) return;
    g_setup = NULL;
    g_application_quit(G_APPLICATION(g_app));
}

static void on_setup_saved(gpointer user_data) {
    (void)user_data;
    GtkWidget *setup = g_setup;
    g_setup = NULL;
    start_app(GTK_APPLICATION(g_app), 1);
    if (setup) gtk_window_destroy(GTK_WINDOW(setup));
}

static void on_activate(GtkApplication *app, gpointer user_data) {
    (void)user_data;
    if (g_win) { gui_win_free(g_win); g_win = NULL; }
    stop_core();
    install_css();
    start_app(app, 0);
}

static void start_app(GtkApplication *app, int autostart) {
    tgf_config cfg;
    char cfg_path[TGF_PATH_MAX];
    bool have_path = paths_config_file(cfg_path, sizeof cfg_path) == 0;
    if (have_path && tgf_config_load(cfg_path, &cfg) == TGF_OK) {
        snprintf(g_bridge.state.dest, sizeof(g_bridge.state.dest), "%s",
                 cfg.dest_channel ? cfg.dest_channel : "@me");
        g_bridge.state.sequence_direction = cfg.sequence_direction;
        g_bridge.state.history_window_hours = cfg.history_window_hours;
        g_bridge.state.sequential = cfg.enable_sequential_forwarding;
        gui_state_seed_sources(&g_bridge.state, cfg.source_channels, cfg.num_sources,
                               cfg.disabled_channels, cfg.num_disabled);
        g_core_ctx = tgf_create(&cfg, &transport_tdlib);
        tgf_config_free(&cfg);
    }
    if (!g_core_ctx) {
        const char *err = tgf_config_error();
        char text[TGF_PATH_MAX + 64];
        if (have_path && access(cfg_path, F_OK) != 0) {
            g_setup = gui_setup_new(app, cfg_path, on_setup_saved, NULL);
            g_signal_connect(G_OBJECT(g_setup), "destroy", G_CALLBACK(on_setup_destroy), NULL);
            return;
        }
        snprintf(text, sizeof(text), "%s",
                 have_path ? (err ? err : "Cannot load config") : "Cannot resolve config path");
        g_win = gui_win_new_error(app, &g_bridge, text);
        g_signal_connect(G_OBJECT(gui_win_get_window(g_win)), "destroy", G_CALLBACK(on_window_destroy), NULL);
        return;
    }
    g_bridge.ctx = g_core_ctx;
    g_bridge.start_core = start_bot;
    g_bridge.stop_core = stop_bot;
    g_bridge.state.metrics.started = 0;
    if (autostart) {
        char lock_msg[192];
        if (gui_acquire_instance_lock(lock_msg, sizeof lock_msg) != 0) {
            tgf_destroy(g_core_ctx);
            g_core_ctx = NULL;
            g_bridge.ctx = NULL;
            g_win = gui_win_new_error(app, &g_bridge, lock_msg);
            g_signal_connect(G_OBJECT(gui_win_get_window(g_win)), "destroy", G_CALLBACK(on_window_destroy), NULL);
            return;
        }
        if (tgf_start(g_core_ctx) != TGF_OK) {
            tgf_destroy(g_core_ctx);
            g_core_ctx = NULL;
            g_bridge.ctx = NULL;
            g_win = gui_win_new_error(app, &g_bridge, "Cannot start the TDLib pipeline");
            g_signal_connect(G_OBJECT(gui_win_get_window(g_win)), "destroy", G_CALLBACK(on_window_destroy), NULL);
            return;
        }
        g_bridge.state.metrics.started = 1;
    }
    g_bridge.window = NULL;
    g_bridge.page_event = NULL;
    g_win = gui_win_new(app, &g_bridge, 0);
    g_bridge.window = GTK_WINDOW(gui_win_get_window(g_win));
    g_signal_connect(G_OBJECT(g_bridge.window), "destroy", G_CALLBACK(on_window_destroy), NULL);
    gui_bridge_set_page_event(&g_bridge, gui_win_page_event);
    gtk_window_present(GTK_WINDOW(g_bridge.window));
    if (g_bridge.state.metrics.started)
        g_idle_id = g_timeout_add(50, (GSourceFunc)dispatch_cb, &g_bridge);
}

int main(int argc, char **argv) {
    g_setenv("GSK_RENDERER", "cairo", FALSE);
    AdwApplication *app = adw_application_new("io.github.hadi493.tgf", G_APPLICATION_DEFAULT_FLAGS);
    g_app = app;
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    g_application_run(G_APPLICATION(app), argc, argv);
    if (g_win) gui_win_free(g_win);
    stop_core();
    g_object_unref(app);
    return 0;
}
