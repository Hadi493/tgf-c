#include "pages.h"
#include "paths.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hex_hash(const char *s) {
    if (!s || strlen(s) != 32) return 0;
    for (size_t i = 0; i < 32; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

static void refresh_preview(GuiSettings *p) {
    if (!p->preview_lbl) return;
    const char *hash = gtk_editable_get_text(GTK_EDITABLE(p->api_hash_entry));
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "api_id", atoi(gtk_editable_get_text(GTK_EDITABLE(p->api_id_entry))));
    char masked[64] = {0};
    size_t len = hash ? strlen(hash) : 0;
    if (len > sizeof(masked) - 1) len = sizeof(masked) - 1;
    memset(masked, '*', len);
    cJSON_AddStringToObject(root, "api_hash", masked);
    if (p->cfg.dest_channel) cJSON_AddStringToObject(root, "dest_channel", p->cfg.dest_channel);
    cJSON *sources = cJSON_CreateArray();
    for (int i = 0; i < p->cfg.num_sources; i++) cJSON_AddItemToArray(sources, cJSON_CreateString(p->cfg.source_channels[i]));
    cJSON_AddItemToObject(root, "source_channels", sources);
    if (p->cfg.num_disabled > 0) {
        cJSON *disabled = cJSON_CreateArray();
        for (int i = 0; i < p->cfg.num_disabled; i++) cJSON_AddItemToArray(disabled, cJSON_CreateString(p->cfg.disabled_channels[i]));
        cJSON_AddItemToObject(root, "disabled_channels", disabled);
    }
    cJSON_AddStringToObject(root, "history_file", p->cfg.history_file ? p->cfg.history_file : "history.txt");
    cJSON_AddNumberToObject(root, "forward_delay_sec", p->delay);
    cJSON_AddNumberToObject(root, "history_window_hours", p->window_hours);
    cJSON_AddBoolToObject(root, "enable_sequential_forwarding", gtk_switch_get_active(p->seq_switch));
    cJSON_AddBoolToObject(root, "enable_ordering", p->cfg.enable_ordering);
    cJSON_AddStringToObject(root, "sequence_direction",
        gtk_toggle_button_get_active(p->order_btn[1]) ? "desc" : "asc");
    char *text = cJSON_Print(root);
    gtk_label_set_text(p->preview_lbl, text ? text : "{}");
    free(text);
    cJSON_Delete(root);
}

static void sync_order_sensitivity(GuiSettings *p) {
    gboolean seq = gtk_switch_get_active(p->seq_switch);
    for (int i = 0; i < 2; i++) gtk_widget_set_sensitive(GTK_WIDGET(p->order_btn[i]), seq);
}

static void refresh_from_config(GuiSettings *p) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%d", p->cfg.api_id);
    gtk_editable_set_text(GTK_EDITABLE(p->api_id_entry), buf);
    gtk_editable_set_text(GTK_EDITABLE(p->api_hash_entry), p->cfg.api_hash ? p->cfg.api_hash : "");
    p->delay = p->cfg.forward_delay_sec;
    p->window_hours = p->cfg.history_window_hours;
    snprintf(buf, sizeof(buf), "%d s", p->delay);
    gtk_label_set_text(p->delay_value, buf);
    gtk_switch_set_active(p->seq_switch, p->cfg.enable_sequential_forwarding);
    sync_order_sensitivity(p);
    gtk_toggle_button_set_active(p->order_btn[p->cfg.sequence_direction == 1 ? 1 : 0], TRUE);
    int window_idx = 3;
    if (p->window_hours == 6) window_idx = 0;
    else if (p->window_hours == 24) window_idx = 1;
    else if (p->window_hours == 72) window_idx = 2;
    gtk_toggle_button_set_active(p->window_btn[window_idx], TRUE);
    refresh_preview(p);
}

static void load_config(GuiSettings *p) {
    tgf_config_free(&p->cfg);
    char path[TGF_PATH_MAX];
    if (paths_config_file(path, sizeof path) == 0 &&
        tgf_config_load(path, &p->cfg) == TGF_OK)
        return;
    memset(&p->cfg, 0, sizeof(p->cfg));
    p->cfg.forward_delay_sec = 1;
    p->cfg.history_window_hours = 24;
}

static void set_status(GuiSettings *p, const char *msg, int is_error);

static void on_delay_clicked(GtkButton *btn, gpointer user_data) {
    GuiSettings *p = (GuiSettings *)user_data;
    int delta = (int)(intptr_t)g_object_get_data(G_OBJECT(btn), "delta");
    set_status(p, "", 0);
    p->delay += delta;
    if (p->delay < 1) p->delay = 1;
    if (p->delay > 3600) p->delay = 3600;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d s", p->delay);
    gtk_label_set_text(p->delay_value, buf);
    refresh_preview(p);
}

static void on_seq_toggled(GtkSwitch *sw, GParamSpec *pspec, gpointer user_data) {
    (void)sw;
    (void)pspec;
    GuiSettings *p = (GuiSettings *)user_data;
    set_status(p, "", 0);
    sync_order_sensitivity(p);
    refresh_preview(p);
}

static void on_order_toggled(GtkToggleButton *btn, gpointer user_data) {
    (void)btn;
    GuiSettings *p = (GuiSettings *)user_data;
    set_status(p, "", 0);
    refresh_preview(p);
}

static void on_window_toggled(GtkToggleButton *btn, gpointer user_data) {
    GuiSettings *p = (GuiSettings *)user_data;
    if (!gtk_toggle_button_get_active(btn)) return;
    int idx = (int)(intptr_t)g_object_get_data(G_OBJECT(btn), "window-index");
    p->window_hours = idx == 0 ? 6 : idx == 1 ? 24 : idx == 2 ? 72 : 0;
    set_status(p, "", 0);
    refresh_preview(p);
}

static void set_status(GuiSettings *p, const char *msg, int is_error) {
    if (!p->error_lbl) return;
    gtk_label_set_text(p->error_lbl, msg);
    if (is_error) {
        gtk_widget_remove_css_class(GTK_WIDGET(p->error_lbl), "muted");
        gtk_widget_add_css_class(GTK_WIDGET(p->error_lbl), "error");
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(p->error_lbl), "error");
        gtk_widget_add_css_class(GTK_WIDGET(p->error_lbl), "muted");
    }
}

static void on_entry_changed(GtkEditable *editable, gpointer user_data) {
    (void)editable;
    GuiSettings *p = (GuiSettings *)user_data;
    set_status(p, "", 0);
    refresh_preview(p);
}

static void on_save_clicked(GtkButton *btn, gpointer user_data) {
    GuiSettings *p = (GuiSettings *)user_data;
    (void)btn;
    const char *id = gtk_editable_get_text(GTK_EDITABLE(p->api_id_entry));
    const char *hash = gtk_editable_get_text(GTK_EDITABLE(p->api_hash_entry));
    if (atoi(id) <= 0) {
        set_status(p, "api_id must be a positive integer", 1);
        gui_bridge_toast(p->bridge, "api_id must be a positive integer");
        return;
    }
    if (!hex_hash(hash)) {
        set_status(p, "api_hash must be 32 hexadecimal characters", 1);
        gui_bridge_toast(p->bridge, "api_hash must be 32 hexadecimal characters");
        return;
    }
    free(p->cfg.api_hash);
    p->cfg.api_hash = strdup(hash);
    p->cfg.api_id = atoi(id);
    p->cfg.forward_delay_sec = p->delay;
    p->cfg.history_window_hours = p->window_hours;
    p->cfg.enable_sequential_forwarding = gtk_switch_get_active(p->seq_switch);
    p->cfg.sequence_direction = gtk_toggle_button_get_active(p->order_btn[1]) ? 1 : 0;
    char path[TGF_PATH_MAX];
    if (paths_config_file(path, sizeof path) != 0 ||
        tgf_config_save(path, &p->cfg) != TGF_OK) {
        set_status(p, "Could not save config", 1);
        gui_bridge_toast(p->bridge, "Could not save config");
        return;
    }
    if (tgf_apply_config(p->bridge->ctx, &p->cfg) != TGF_OK) {
        set_status(p, "Config was saved but could not be applied", 1);
        gui_bridge_toast(p->bridge, "Config saved, but could not be applied");
        return;
    }
    snprintf(p->bridge->state.dest, sizeof(p->bridge->state.dest), "%s",
             p->cfg.dest_channel ? p->cfg.dest_channel : "@me");
    p->bridge->state.sequence_direction = p->cfg.sequence_direction;
    p->bridge->state.history_window_hours = p->cfg.history_window_hours;
    p->bridge->state.sequential = p->cfg.enable_sequential_forwarding;
    set_status(p, "Saved", 0);
    gui_bridge_toast(p->bridge, "Saved to config.json");
    refresh_preview(p);
}

static void on_revert_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSettings *p = (GuiSettings *)user_data;
    load_config(p);
    refresh_from_config(p);
    set_status(p, "", 0);
}

static GtkWidget *setting_row(GuiSettings *p, const char *title, const char *desc, GtkWidget *control) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
    gtk_widget_add_css_class(row, "setting-row");
    if (p && p->row_count < 8) p->rows[p->row_count++] = row;
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_size_request(col, 120, -1);
    GtkWidget *lbl = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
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
    gtk_box_append(GTK_BOX(row), control);
    return row;
}

static GtkWidget *toggle_pairs(GtkToggleButton **out, const char **names, int count,
                               GCallback callback, GuiSettings *p, int window_mode) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, window_mode ? 8 : 3);
    if (!window_mode) {
        gtk_widget_add_css_class(box, "segment-group");
        gtk_widget_set_size_request(box, -1, 44);
    }
    for (int i = 0; i < count; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(names[i]);
        if (window_mode) {
            gtk_widget_add_css_class(btn, "choice");
            gtk_widget_set_size_request(btn, 48, 44);
        } else {
            gtk_widget_add_css_class(btn, "segment");
            gtk_widget_set_size_request(btn, -1, 38);
            gtk_widget_set_hexpand(btn, TRUE);
        }
        g_object_set_data(G_OBJECT(btn), window_mode ? "window-index" : "order-index", GINT_TO_POINTER(i));
        g_signal_connect(G_OBJECT(btn), "clicked", callback, p);
        out[i] = GTK_TOGGLE_BUTTON(btn);
        if (i > 0) gtk_toggle_button_set_group(out[i], out[0]);
        gtk_box_append(GTK_BOX(box), btn);
    }
    return box;
}

static GtkWidget *settings_section(GtkWidget *form, const char *title) {
    GtkWidget *sec = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(sec, "settings-section");
    GtkWidget *head = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(head), 0);
    gtk_widget_add_css_class(head, "section-title");
    gtk_box_append(GTK_BOX(sec), head);
    gtk_box_append(GTK_BOX(form), sec);
    return sec;
}

static void finish_section(GtkWidget *sec) {
    GtkWidget *last = gtk_widget_get_last_child(sec);
    if (last) gtk_widget_add_css_class(last, "last-row");
}

void gui_page_settings_init(GuiSettings *p, GuiBridge *b) {
    memset(p, 0, sizeof(*p));
    p->bridge = b;
    load_config(p);
    p->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(header, 20);
    gtk_widget_set_margin_bottom(header, 14);
    gtk_widget_set_margin_start(header, 24);
    gtk_widget_set_margin_end(header, 24);
    p->header = header;
    GtkWidget *title = gtk_label_new("Settings");
    gtk_widget_add_css_class(title, "page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    GtkWidget *sub = gtk_label_new("Telegram credentials and forwarding options");
    gtk_widget_add_css_class(sub, "muted");
    gtk_label_set_xalign(GTK_LABEL(sub), 0);
    gtk_label_set_ellipsize(GTK_LABEL(sub), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(sub, TRUE);
    p->header_sub = sub;
    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(header), sub);
    gtk_box_append(GTK_BOX(p->content), header);

    GtkWidget *main = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    p->layout = main;
    gtk_widget_set_margin_start(main, 24);
    gtk_widget_set_margin_end(main, 24);
    gtk_widget_set_margin_bottom(main, 24);
    gtk_widget_set_vexpand(main, TRUE);
    gtk_box_append(GTK_BOX(p->content), main);

    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_hexpand(form, TRUE);
    GtkWidget *account = settings_section(form, "Account");
    GtkWidget *api_id = gtk_entry_new();
    gtk_widget_set_size_request(api_id, 160, 44);
    gtk_widget_add_css_class(api_id, "mono");
    p->api_id_entry = GTK_ENTRY(api_id);
    g_signal_connect(G_OBJECT(api_id), "changed", G_CALLBACK(on_entry_changed), p);
    gtk_box_append(GTK_BOX(account), setting_row(p, "API ID", "Telegram application ID from my.telegram.org/apps", api_id));

    GtkWidget *hash = gtk_password_entry_new();
    gtk_widget_set_size_request(hash, 160, 44);
    gtk_widget_add_css_class(hash, "mono");
    p->api_hash_entry = GTK_ENTRY(hash);
    g_signal_connect(G_OBJECT(hash), "changed", G_CALLBACK(on_entry_changed), p);
    gtk_box_append(GTK_BOX(account), setting_row(p, "API hash", "Stays on this machine, never shown in the preview", hash));
    finish_section(account);
    GtkWidget *forwarding = settings_section(form, "Forwarding");

    GtkWidget *delay = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    p->delay_box = delay;
    p->delay_minus = gtk_button_new_with_label("−");
    p->delay_plus = gtk_button_new_with_label("+");
    gtk_widget_set_size_request(p->delay_minus, 44, 44);
    gtk_widget_set_size_request(p->delay_plus, 44, 44);
    g_object_set_data(G_OBJECT(p->delay_minus), "delta", GINT_TO_POINTER(-1));
    g_object_set_data(G_OBJECT(p->delay_plus), "delta", GINT_TO_POINTER(1));
    g_signal_connect(G_OBJECT(p->delay_minus), "clicked", G_CALLBACK(on_delay_clicked), p);
    g_signal_connect(G_OBJECT(p->delay_plus), "clicked", G_CALLBACK(on_delay_clicked), p);
    p->delay_value = GTK_LABEL(gtk_label_new("1 s"));
    gtk_widget_set_size_request(GTK_WIDGET(p->delay_value), 72, 44);
    gtk_widget_add_css_class(GTK_WIDGET(p->delay_value), "mono");
    gtk_widget_add_css_class(GTK_WIDGET(p->delay_value), "delay-value");
    gtk_box_append(GTK_BOX(delay), p->delay_minus);
    gtk_box_append(GTK_BOX(delay), GTK_WIDGET(p->delay_value));
    gtk_box_append(GTK_BOX(delay), p->delay_plus);
    gtk_box_append(GTK_BOX(forwarding), setting_row(p, "Delay between forwards", "Keeps you under Telegram rate limits. Default 1 s.", delay));

    GtkWidget *seq = gtk_switch_new();
    gtk_widget_set_halign(seq, GTK_ALIGN_START);
    gtk_accessible_update_property(GTK_ACCESSIBLE(seq), GTK_ACCESSIBLE_PROPERTY_LABEL, "Sequential forwarding", -1);
    p->seq_switch = GTK_SWITCH(seq);
    g_signal_connect(G_OBJECT(seq), "notify::active", G_CALLBACK(on_seq_toggled), p);
    p->seq_row = setting_row(p, "Sequential forwarding", "Collect all history first, then forward in order", seq);
    gtk_box_append(GTK_BOX(forwarding), p->seq_row);

    const char *orders[2] = {"Oldest first", "Newest first"};
    GtkWidget *order = toggle_pairs(p->order_btn, orders, 2, G_CALLBACK(on_order_toggled), p, 0);
    gtk_box_append(GTK_BOX(forwarding), setting_row(p, "Order", "Only applies when sequential forwarding is on", order));
    finish_section(forwarding);
    GtkWidget *history = settings_section(form, "History");

    const char *windows[4] = {"6 h", "24 h", "72 h", "All"};
    GtkWidget *window = toggle_pairs(p->window_btn, windows, 4, G_CALLBACK(on_window_toggled), p, 1);
    gtk_box_append(GTK_BOX(history), setting_row(p, "History window", "Only forward messages newer than this", window));
    finish_section(history);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    p->actions = actions;
    GtkWidget *revert = gtk_button_new_with_label("Revert");
    gtk_widget_add_css_class(revert, "btn-action");
    gtk_widget_set_size_request(revert, -1, 44);
    g_signal_connect(G_OBJECT(revert), "clicked", G_CALLBACK(on_revert_clicked), p);
    GtkWidget *save = gtk_button_new_with_label("Save to config.json");
    gtk_widget_add_css_class(save, "suggested-action");
    gtk_widget_add_css_class(save, "btn-primary");
    gtk_widget_set_size_request(save, -1, 44);
    g_signal_connect(G_OBJECT(save), "clicked", G_CALLBACK(on_save_clicked), p);
    gtk_box_append(GTK_BOX(actions), revert);
    gtk_box_append(GTK_BOX(actions), save);
    p->error_lbl = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(p->error_lbl, 0);
    gtk_widget_add_css_class(GTK_WIDGET(p->error_lbl), "muted");
    gtk_widget_set_hexpand(GTK_WIDGET(p->error_lbl), TRUE);
    gtk_box_append(GTK_BOX(actions), GTK_WIDGET(p->error_lbl));
    gtk_box_append(GTK_BOX(form), actions);
    gtk_box_append(GTK_BOX(main), form);

    GtkWidget *preview = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(preview, "card");
    gtk_widget_add_css_class(preview, "preview-card");
    gtk_widget_set_size_request(preview, 210, -1);
    gtk_widget_set_hexpand(preview, TRUE);
    GtkWidget *ph = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_size_request(ph, -1, 46);
    char cfg_path[TGF_PATH_MAX];
    if (paths_config_file(cfg_path, sizeof cfg_path) != 0)
        snprintf(cfg_path, sizeof cfg_path, "config.json");
    GtkWidget *pname = gtk_label_new(cfg_path);
    gtk_label_set_ellipsize(GTK_LABEL(pname), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_tooltip_text(pname, cfg_path);
    gtk_widget_add_css_class(pname, "mono");
    gtk_widget_add_css_class(pname, "card-title");
    GtkWidget *plive = gtk_label_new("live preview");
    gtk_widget_add_css_class(plive, "muted");
    gtk_widget_set_hexpand(pname, TRUE);
    gtk_box_append(GTK_BOX(ph), pname);
    gtk_box_append(GTK_BOX(ph), plive);
    p->preview_lbl = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(GTK_LABEL(p->preview_lbl), 0);
    gtk_label_set_wrap(GTK_LABEL(p->preview_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(p->preview_lbl), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_halign(GTK_WIDGET(p->preview_lbl), GTK_ALIGN_START);
    gtk_widget_add_css_class(GTK_WIDGET(p->preview_lbl), "mono");
    gtk_box_append(GTK_BOX(preview), ph);
    p->preview_sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->preview_sc),
        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(p->preview_sc),
        GTK_WIDGET(p->preview_lbl));
    gtk_widget_set_vexpand(p->preview_sc, TRUE);
    gtk_box_append(GTK_BOX(preview), p->preview_sc);
    gtk_box_append(GTK_BOX(main), preview);
    p->preview = preview;

    refresh_from_config(p);
}

void gui_page_settings_event(GuiSettings *p, const tgf_event *ev) { (void)p; (void)ev; }

void gui_page_settings_set_mobile(GuiSettings *p, int mobile) {
    if (!p || p->mobile == mobile) return;
    p->mobile = mobile;
    if (p->header) {
        gtk_widget_set_margin_top(p->header, mobile ? 16 : 20);
        gtk_widget_set_margin_bottom(p->header, mobile ? 12 : 14);
        gtk_widget_set_margin_start(p->header, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->header, mobile ? 16 : 24);
    }
    if (p->header_sub) {
        gtk_label_set_wrap(GTK_LABEL(p->header_sub), mobile);
        gtk_label_set_ellipsize(GTK_LABEL(p->header_sub),
            mobile ? PANGO_ELLIPSIZE_NONE : PANGO_ELLIPSIZE_END);
    }
    if (p->layout) {
        gtk_box_set_spacing(GTK_BOX(p->layout), mobile ? 12 : 20);
        gtk_widget_set_margin_start(p->layout, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->layout, mobile ? 16 : 24);
        gtk_widget_set_margin_bottom(p->layout, mobile ? 16 : 24);
    }
    for (int i = 0; i < p->row_count; i++) {
        GtkWidget *row = p->rows[i];
        if (!row) continue;
        gboolean stacked = mobile && row != p->seq_row;
        gtk_orientable_set_orientation(GTK_ORIENTABLE(row),
            stacked ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_box_set_spacing(GTK_BOX(row), mobile ? 12 : 20);
        gtk_widget_set_margin_start(row, 0);
        gtk_widget_set_margin_end(row, 0);
        GtkWidget *col = gtk_widget_get_first_child(row);
        if (col) {
            gtk_widget_set_size_request(col, mobile ? -1 : 120, -1);
            gtk_widget_set_valign(col, GTK_ALIGN_CENTER);
        }
        GtkWidget *control = col ? gtk_widget_get_next_sibling(col) : NULL;
        if (control)
            gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    }
    if (p->delay_value) {
        gtk_widget_set_hexpand(GTK_WIDGET(p->delay_value), mobile);
        gtk_widget_set_size_request(GTK_WIDGET(p->delay_value), mobile ? -1 : 72, 44);
    }
    if (p->preview) gtk_widget_set_visible(p->preview, !mobile);
    if (p->actions) {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(p->actions),
            mobile ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_box_set_spacing(GTK_BOX(p->actions), mobile ? 8 : 12);
    }
}
