#include "pages.h"
#include "paths.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    GtkWindow *window;
    GtkWidget *outer;
    GtkWidget *card;
    GtkWidget *rows[6];
    int row_count;
    int mobile;
    int applied;
    GtkEntry *api_id;
    GtkEditable *api_hash;
    GtkEntry *sources;
    GtkEntry *dest;
    GtkLabel *error;
    void (*on_saved)(gpointer user_data);
    gpointer user_data;
    char path[TGF_PATH_MAX];
} GuiSetup;

static int hex_hash(const char *s) {
    if (!s || strlen(s) != 32) return 0;
    for (size_t i = 0; i < 32; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

static int split_handles(const char *text, char ***out, int *count) {
    char **list = NULL;
    int n = 0;
    const char *p = text;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',') p++;
        if (p == start) continue;
        char **grown = realloc(list, (size_t)(n + 1) * sizeof(char *));
        if (!grown) {
            for (int i = 0; i < n; i++) free(list[i]);
            free(list);
            return 0;
        }
        list = grown;
        size_t len = (size_t)(p - start);
        list[n] = malloc(len + 1);
        if (!list[n]) {
            for (int i = 0; i < n; i++) free(list[i]);
            free(list);
            return 0;
        }
        memcpy(list[n], start, len);
        list[n][len] = 0;
        n++;
    }
    *out = list;
    *count = n;
    return 1;
}

static void free_handles(char **list, int n) {
    for (int i = 0; i < n; i++) free(list[i]);
    free(list);
}

static void on_save_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSetup *s = (GuiSetup *)user_data;
    const char *id = gtk_editable_get_text(GTK_EDITABLE(s->api_id));
    const char *hash = gtk_editable_get_text(s->api_hash);
    const char *srcs = gtk_editable_get_text(GTK_EDITABLE(s->sources));
    const char *dest = gtk_editable_get_text(GTK_EDITABLE(s->dest));
    int api_id = atoi(id);
    if (api_id <= 0) { gtk_label_set_text(s->error, "API ID must be a positive integer"); return; }
    if (!hex_hash(hash)) { gtk_label_set_text(s->error, "API hash must be 32 hexadecimal characters"); return; }
    char **list = NULL;
    int n = 0;
    if (!split_handles(srcs, &list, &n)) { gtk_label_set_text(s->error, "Out of memory"); return; }
    if (n == 0) {
        free_handles(list, n);
        gtk_label_set_text(s->error, "Add at least one source channel");
        return;
    }
    tgf_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.api_id = api_id;
    cfg.api_hash = (char *)hash;
    cfg.dest_channel = (char *)(*dest ? dest : "@me");
    cfg.history_file = "history.txt";
    cfg.forward_delay_sec = 1;
    cfg.history_window_hours = 24;
    cfg.source_channels = list;
    cfg.num_sources = n;
    tgf_status st = tgf_config_save(s->path, &cfg);
    free_handles(list, n);
    if (st != TGF_OK) {
        gtk_label_set_text(s->error, st == TGF_ERR_PARSE ? "Existing config.json is not valid JSON"
                                                         : "Could not write config.json");
        return;
    }
    gtk_label_set_text(s->error, "");
    if (s->on_saved) s->on_saved(s->user_data);
}

static GtkWidget *field_row(GuiSetup *s, const char *title, const char *desc, GtkWidget *control) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
    gtk_widget_add_css_class(row, "setting-row");
    gtk_widget_set_margin_start(row, 24);
    gtk_widget_set_margin_end(row, 24);
    if (s && s->row_count < 6) s->rows[s->row_count++] = row;
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_size_request(col, 220, -1);
    GtkWidget *lbl = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_widget_add_css_class(lbl, "card-title");
    GtkWidget *sub = gtk_label_new(desc);
    gtk_label_set_xalign(GTK_LABEL(sub), 0);
    gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(sub), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(sub, "muted");
    gtk_box_append(GTK_BOX(col), lbl);
    gtk_box_append(GTK_BOX(col), sub);
    gtk_widget_set_hexpand(col, TRUE);
    gtk_widget_set_valign(col, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), col);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(control, 200, 44);
    gtk_widget_set_hexpand(control, TRUE);
    gtk_box_append(GTK_BOX(row), control);
    return row;
}

static void setup_apply_responsive(GuiSetup *s, int width) {
    if (!s) return;
    GuiLayout layout;
    gui_layout_compute(&layout, width);
    int mobile = layout.mode == GUI_LAYOUT_MOBILE;
    if (s->applied && s->mobile == mobile) return;
    s->applied = 1;
    s->mobile = mobile;
    if (s->outer) {
        gtk_widget_set_margin_start(s->outer, mobile ? 12 : 24);
        gtk_widget_set_margin_end(s->outer, mobile ? 12 : 24);
    }
    for (int i = 0; i < s->row_count; i++) {
        GtkWidget *row = s->rows[i];
        if (!row) continue;
        gtk_orientable_set_orientation(GTK_ORIENTABLE(row),
            mobile ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_widget_set_margin_start(row, mobile ? 0 : 24);
        gtk_widget_set_margin_end(row, mobile ? 0 : 24);
        GtkWidget *col = gtk_widget_get_first_child(row);
        if (col) gtk_widget_set_size_request(col, mobile ? -1 : 220, -1);
    }
}

static void on_setup_layout(GdkSurface *surface, int width, int height, gpointer data) {
    (void)surface;
    (void)height;
    setup_apply_responsive((GuiSetup *)data, width);
}

static void on_setup_realize(GtkWidget *widget, gpointer data) {
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(widget));
    if (surface) g_signal_connect(surface, "layout", G_CALLBACK(on_setup_layout), data);
}

static void on_setup_map(GtkWidget *widget, gpointer data) {
    setup_apply_responsive((GuiSetup *)data, gtk_widget_get_width(widget));
}

GtkWidget *gui_setup_new(GtkApplication *app, const char *cfg_path,
                         void (*on_saved)(gpointer user_data), gpointer user_data) {
    GuiSetup *s = g_new0(GuiSetup, 1);
    s->on_saved = on_saved;
    s->user_data = user_data;
    snprintf(s->path, sizeof(s->path), "%s", cfg_path ? cfg_path : "config.json");

    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "Set up TGF");
    gtk_window_set_default_size(GTK_WINDOW(win), 960, 640);
    gtk_widget_set_size_request(win, 360, 480);
    s->window = GTK_WINDOW(win);

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_valign(outer, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(outer, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(outer, 24);
    gtk_widget_set_margin_end(outer, 24);
    s->outer = outer;

    GtkWidget *brand = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(brand, GTK_ALIGN_START);
    GtkWidget *logo = g_file_test("TGF.png", G_FILE_TEST_EXISTS)
        ? gtk_image_new_from_file("TGF.png")
        : gtk_image_new_from_icon_name("image-missing-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(logo), 48);
    gtk_widget_add_css_class(logo, "brand-logo");
    GtkWidget *wordmark = gtk_label_new("TGF");
    gtk_widget_add_css_class(wordmark, "brand");
    gtk_box_append(GTK_BOX(brand), logo);
    gtk_box_append(GTK_BOX(brand), wordmark);
    gtk_box_append(GTK_BOX(outer), brand);

    GtkWidget *title = gtk_label_new("Set up TGF");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_widget_add_css_class(title, "page-title");
    gtk_box_append(GTK_BOX(outer), title);

    char sub_text[TGF_PATH_MAX + 80];
    snprintf(sub_text, sizeof(sub_text),
             "Enter your Telegram API credentials and channels once. The config is written to %s",
             s->path);
    GtkWidget *sub = gtk_label_new(sub_text);
    gtk_label_set_xalign(GTK_LABEL(sub), 0);
    gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(sub), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(sub), 96);
    gtk_widget_add_css_class(sub, "muted");
    gtk_box_append(GTK_BOX(outer), sub);

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "card");
    gtk_widget_set_size_request(card, 320, -1);
    s->card = card;

    GtkWidget *api_id = gtk_entry_new();
    gtk_widget_add_css_class(api_id, "mono");
    gtk_entry_set_placeholder_text(GTK_ENTRY(api_id), "123456");
    s->api_id = GTK_ENTRY(api_id);
    gtk_box_append(GTK_BOX(card),
                   field_row(s, "API ID", "From my.telegram.org/apps", api_id));

    GtkWidget *hash = gtk_password_entry_new();
    gtk_widget_add_css_class(hash, "mono");
    s->api_hash = GTK_EDITABLE(hash);
    gtk_box_append(GTK_BOX(card),
                   field_row(s, "API hash", "32 hexadecimal characters", hash));

    GtkWidget *srcs = gtk_entry_new();
    gtk_widget_add_css_class(srcs, "mono");
    gtk_entry_set_placeholder_text(GTK_ENTRY(srcs), "@channel1, @channel2");
    s->sources = GTK_ENTRY(srcs);
    gtk_box_append(GTK_BOX(card),
                   field_row(s, "Source channels", "Comma separated, @name or t.me/name", srcs));

    GtkWidget *dest = gtk_entry_new();
    gtk_widget_add_css_class(dest, "mono");
    gtk_editable_set_text(GTK_EDITABLE(dest), "@me");
    s->dest = GTK_ENTRY(dest);
    gtk_box_append(GTK_BOX(card),
                   field_row(s, "Destination channel", "Where forwarded messages land", dest));

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(actions, "form-actions");
    gtk_widget_set_margin_start(actions, 24);
    gtk_widget_set_margin_end(actions, 24);
    gtk_widget_set_margin_top(actions, 12);
    gtk_widget_set_margin_bottom(actions, 12);
    s->error = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(s->error), "error");
    gtk_widget_set_hexpand(GTK_WIDGET(s->error), TRUE);
    gtk_label_set_xalign(s->error, 0);
    GtkWidget *save = gtk_button_new_with_label("Save and start");
    gtk_widget_add_css_class(save, "suggested-action");
    gtk_widget_add_css_class(save, "btn-primary");
    gtk_widget_set_size_request(save, -1, 44);
    g_signal_connect(G_OBJECT(save), "clicked", G_CALLBACK(on_save_clicked), s);
    gtk_box_append(GTK_BOX(actions), GTK_WIDGET(s->error));
    gtk_box_append(GTK_BOX(actions), save);
    gtk_box_append(GTK_BOX(card), actions);
    gtk_box_append(GTK_BOX(outer), card);

    GtkWidget *hint = gtk_label_new("API hash stays in config.json (mode 0600) and is never shown again in the UI.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(hint), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(hint, "hint");
    gtk_box_append(GTK_BOX(outer), hint);

    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), outer);
    adw_application_window_set_content((AdwApplicationWindow *)win, sc);
    g_object_set_data_full(G_OBJECT(win), "tgf-setup", s, g_free);
    g_signal_connect(G_OBJECT(win), "realize", G_CALLBACK(on_setup_realize), s);
    g_signal_connect(G_OBJECT(win), "map", G_CALLBACK(on_setup_map), s);
    gtk_window_present(GTK_WINDOW(win));
    return win;
}
