#include "pages.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <string.h>

static int norm_handle(const char *in, char *out, size_t len) {
    if (!in) return 0;
    while (*in == ' ' || *in == '\t') in++;
    const char *p = in;
    if (!strncmp(p, "https://t.me/", 13)) p += 13;
    else if (!strncmp(p, "http://t.me/", 12)) p += 12;
    else if (!strncmp(p, "t.me/", 5)) p += 5;
    if (*p == '@') p++;
    if (!*p) return 0;
    for (const char *q = p; *q; q++)
        if (*q == ' ' || *q == '\t' || *q == '/') return 0;
    snprintf(out, len, "%s", p);
    return 1;
}

static void refresh_sources(GuiSources *p);

static const char *state_text(int state) {
    if (state == TGF_SRC_LIVE) return "Live";
    if (state == TGF_SRC_DISABLED) return "Disabled";
    if (state == TGF_SRC_NO_ACCESS) return "No access";
    return "Scanning";
}

static gboolean reset_scroll_cb(gpointer data) {
    GtkWidget *sc = data;
    GtkAdjustment *v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sc));
    GtkAdjustment *h = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(sc));
    if (v) gtk_adjustment_set_value(v, gtk_adjustment_get_lower(v));
    if (h) gtk_adjustment_set_value(h, gtk_adjustment_get_lower(h));
    return G_SOURCE_REMOVE;
}

static void reset_page_scroll(GuiSources *p) {
    GtkWidget *sc = p && p->content
        ? gtk_widget_get_ancestor(p->content, GTK_TYPE_SCROLLED_WINDOW) : NULL;
    if (!sc) return;
    reset_scroll_cb(sc);
    g_object_ref(sc);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, reset_scroll_cb, sc, g_object_unref);
    g_object_ref(sc);
    g_timeout_add_full(G_PRIORITY_DEFAULT, 120, reset_scroll_cb, sc, g_object_unref);
    g_object_ref(sc);
    g_timeout_add_full(G_PRIORITY_DEFAULT, 350, reset_scroll_cb, sc, g_object_unref);
}

static void apply_list_scroll(GuiSources *p) {
    if (!p->list_sc || !p->source_list) return;
    if (p->mobile) {
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->list_sc),
            GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(p->list_sc), 0);
        gtk_widget_set_vexpand(p->list_sc, TRUE);
        if (p->table) gtk_widget_set_vexpand(p->table, TRUE);
    } else {
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->list_sc),
            GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(p->list_sc), 280);
        gtk_widget_set_vexpand(p->list_sc, TRUE);
        if (p->table) gtk_widget_set_vexpand(p->table, TRUE);
    }
}

static void refresh_detail(GuiSources *p) {
    GuiState *s = &p->bridge->state;
    GuiSourceRow *r = NULL;
    for (int i = 0; i < s->source_count; i++)
        if (strcmp(s->sources[i].handle, p->selected) == 0) { r = &s->sources[i]; break; }
    char buf[64], idbuf[32];
    gtk_label_set_text(p->sel_handle, r ? r->handle : "No source selected");
    gtk_label_set_text(p->sel_state, r ? state_text(r->state) : "—");
    if (r && r->last_id > 0) snprintf(idbuf, sizeof(idbuf), "%lld", r->last_id);
    else snprintf(idbuf, sizeof(idbuf), "—");
    gtk_label_set_text(p->sel_last, r ? idbuf : "—");
    snprintf(buf, sizeof(buf), "%d", r ? r->forwarded : 0);
    gtk_label_set_text(p->sel_fwd, buf);
    snprintf(buf, sizeof(buf), "%d", r ? r->skipped : 0);
    gtk_label_set_text(p->sel_skip, buf);
    if (r && r->state != TGF_SRC_DISABLED) snprintf(buf, sizeof(buf), "%d%%", (int)r->progress);
    else snprintf(buf, sizeof(buf), "—");
    gtk_label_set_text(p->sel_backfill, buf);
    if (r) {
        if (s->history_window_hours == 0) snprintf(buf, sizeof(buf), "All");
        else snprintf(buf, sizeof(buf), "%d h", s->history_window_hours);
    } else snprintf(buf, sizeof(buf), "—");
    gtk_label_set_text(p->sel_window, buf);
    gtk_label_set_text(p->sel_activity, r && r->last_activity[0] ? r->last_activity : "—");
    const char *note = r && r->state == TGF_SRC_NO_ACCESS
        ? "This account cannot read the channel. Join it in Telegram, then rescan from the window start."
        : "Rescan clears this source's backfill cursor. Already-forwarded messages stay in history and are not sent again.";
    gtk_label_set_text(p->sel_note, note);
    gtk_widget_set_sensitive(p->rescan_btn, r != NULL);
    gtk_widget_set_sensitive(p->remove_btn, r != NULL);
}

static void apply_sources_view(GuiSources *p) {
    if (!p->mobile) {
        if (p->dest) gtk_widget_set_visible(p->dest, TRUE);
        if (p->table) gtk_widget_set_visible(p->table, TRUE);
        if (p->detail) gtk_widget_set_visible(p->detail, TRUE);
        if (p->back_btn) gtk_widget_set_visible(p->back_btn, FALSE);
        return;
    }
    gboolean detail = p->in_detail != 0;
    if (p->dest) gtk_widget_set_visible(p->dest, !detail);
    if (p->table) gtk_widget_set_visible(p->table, !detail);
    if (p->detail) gtk_widget_set_visible(p->detail, detail);
    if (p->back_btn) gtk_widget_set_visible(p->back_btn, detail);
}

static void on_selected(GtkListBox *list, GtkListBoxRow *row, gpointer user_data);

void gui_page_sources_shutdown(GuiSources *p) {
    if (!p) return;
    if (p->source_list)
        g_signal_handlers_disconnect_by_func(p->source_list, G_CALLBACK(on_selected), p);
    p->dest = NULL;
    p->table = NULL;
    p->table_head = NULL;
    p->cols = NULL;
    p->detail = NULL;
    p->back_btn = NULL;
    p->list_sc = NULL;
    p->source_list = NULL;
}

static void on_back_clicked(GtkButton *btn, gpointer user_data) {
    GuiSources *p = (GuiSources *)user_data;
    (void)btn;
    p->in_detail = 0;
    apply_sources_view(p);
    reset_page_scroll(p);
}

static void on_selected(GtkListBox *list, GtkListBoxRow *row, gpointer user_data) {
    (void)list;
    GuiSources *p = (GuiSources *)user_data;
    if (p->suppress_detail) return;
    const char *handle = row ? (const char *)g_object_get_data(G_OBJECT(row), "handle") : NULL;
    snprintf(p->selected, sizeof(p->selected), "%s", handle ? handle : "");
    if (p->mobile) {
        p->in_detail = 1;
        p->detail_since = g_get_monotonic_time();
        apply_sources_view(p);
        if (p->back_btn) gtk_widget_grab_focus(p->back_btn);
        reset_page_scroll(p);
    }
    refresh_detail(p);
}

static void on_add_clicked(GtkButton *btn, gpointer user_data) {
    GuiSources *p = (GuiSources *)user_data;
    (void)btn;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(p->add_entry));
    char want[256];
    if (!norm_handle(text, want, sizeof(want))) {
        gtk_label_set_text(p->add_error, "Enter @name or t.me/name");
        return;
    }
    for (int i = 0; i < p->bridge->state.source_count; i++) {
        char have[256];
        if (norm_handle(p->bridge->state.sources[i].handle, have, sizeof(have)) &&
            strcmp(have, want) == 0) {
            gtk_label_set_text(p->add_error, "Source already added");
            gui_bridge_toast(p->bridge, "Source already added");
            return;
        }
    }
    if (p->pending_add[0] && strcmp(p->pending_add, want) == 0) {
        gtk_label_set_text(p->add_error, "Source already added");
        return;
    }
    gtk_label_set_text(p->add_error, "");
    snprintf(p->pending_add, sizeof(p->pending_add), "%s", want);
    gui_bridge_source_add(p->bridge, text);
    gtk_editable_set_text(GTK_EDITABLE(p->add_entry), "");
    refresh_sources(p);
}

static gboolean on_switch_state_set(GtkSwitch *sw, gboolean state, gpointer user_data) {
    GuiSources *p = (GuiSources *)user_data;
    int idx = (int)(intptr_t)g_object_get_data(G_OBJECT(sw), "row-index");
    gui_bridge_source_toggle(p->bridge, p->handles[idx], state);
    return FALSE;
}

static void on_remove_response(AdwAlertDialog *dialog, const char *response, gpointer user_data) {
    GuiSources *p = (GuiSources *)user_data;
    if (strcmp(response, "remove") == 0 && p->pending_handle[0])
        gui_bridge_source_remove(p->bridge, p->pending_handle);
    p->pending_handle[0] = 0;
    adw_dialog_close(ADW_DIALOG(dialog));
}

static void on_remove_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSources *p = (GuiSources *)user_data;
    if (p->mobile && g_get_monotonic_time() - p->detail_since < 400000) return;
    snprintf(p->pending_handle, sizeof(p->pending_handle), "%s", p->selected);
    AdwDialog *dialog = adw_alert_dialog_new("Remove source",
        "Remove this source from sources? History entries are kept.");
    AdwAlertDialog *adialog = ADW_ALERT_DIALOG(dialog);
    adw_alert_dialog_add_response(adialog, "cancel", "Cancel");
    adw_alert_dialog_add_response(adialog, "remove", "Remove");
    adw_alert_dialog_set_default_response(adialog, "cancel");
    adw_alert_dialog_set_close_response(adialog, "cancel");
    g_signal_connect(adialog, "response", G_CALLBACK(on_remove_response), p);
    adw_dialog_present(dialog, GTK_WIDGET(p->bridge->window));
}

static void on_rescan_response(AdwAlertDialog *dialog, const char *response, gpointer user_data) {
    GuiSources *p = (GuiSources *)user_data;
    if (strcmp(response, "rescan") == 0 && p->pending_handle[0])
        gui_bridge_source_rescan(p->bridge, p->pending_handle);
    p->pending_handle[0] = 0;
    adw_dialog_close(ADW_DIALOG(dialog));
}

static void on_rescan_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSources *p = (GuiSources *)user_data;
    if (p->mobile && g_get_monotonic_time() - p->detail_since < 400000) return;
    snprintf(p->pending_handle, sizeof(p->pending_handle), "%s", p->selected);
    AdwDialog *dialog = adw_alert_dialog_new("Rescan from window start",
        "This clears the backfill cursor and can re-queue many messages. Already-forwarded messages stay in history.");
    AdwAlertDialog *adialog = ADW_ALERT_DIALOG(dialog);
    adw_alert_dialog_add_response(adialog, "cancel", "Cancel");
    adw_alert_dialog_add_response(adialog, "rescan", "Rescan");
    adw_alert_dialog_set_default_response(adialog, "cancel");
    adw_alert_dialog_set_close_response(adialog, "cancel");
    g_signal_connect(adialog, "response", G_CALLBACK(on_rescan_response), p);
    adw_dialog_present(dialog, GTK_WIDGET(p->bridge->window));
}

static void refresh_sources(GuiSources *p) {
    GuiState *s = &p->bridge->state;
    gtk_label_set_text(p->dest_lbl, s->dest[0] ? s->dest : "@me");
    p->suppress_detail = 1;
    gtk_list_box_remove_all(p->source_list);
    p->n_handles = 0;
    for (int i = 0; i < s->source_count; i++) {
        GuiSourceRow *r = &s->sources[i];
        int idx = p->n_handles;
        if (idx >= 64) break;
        snprintf(p->handles[idx], 256, "%s", r->handle);
        p->n_handles++;
        GtkWidget *row = gtk_list_box_row_new();
        gtk_widget_set_size_request(row, -1, 56);
        g_object_set_data_full(G_OBJECT(row), "handle", g_strdup(r->handle), g_free);
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, p->compact ? 8 : 12);
        gtk_widget_set_margin_start(box, p->compact ? 12 : 16);
        gtk_widget_set_margin_end(box, p->compact ? 12 : 16);
        GtkWidget *handle = gtk_label_new(r->handle);
        gtk_widget_set_hexpand(handle, TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(handle),
            p->compact ? PANGO_ELLIPSIZE_END : PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_tooltip_text(handle, r->handle);
        gtk_label_set_xalign(GTK_LABEL(handle), 0);
        gtk_widget_add_css_class(handle, "mono");
        GtkWidget *status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        if (!p->mobile) gtk_widget_set_size_request(status, p->compact ? 90 : 110, -1);
        GtkWidget *dot = gtk_label_new("•");
        gtk_widget_add_css_class(dot, r->state == TGF_SRC_LIVE ? "dot-live" : "dot-idle");
        GtkWidget *state_lbl = gtk_label_new(state_text(r->state));
        gtk_label_set_xalign(GTK_LABEL(state_lbl), 0);
        gtk_box_append(GTK_BOX(status), dot);
        gtk_box_append(GTK_BOX(status), state_lbl);
        char counter[16];
        snprintf(counter, sizeof(counter), "%d", r->forwarded);
        GtkWidget *toggle_cell = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(toggle_cell, p->mobile ? 44 : (p->compact ? 48 : 60), -1);
        GtkWidget *toggle = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(toggle), r->state != TGF_SRC_DISABLED);
        gtk_widget_set_valign(toggle, GTK_ALIGN_CENTER);
        gtk_widget_set_halign(toggle, GTK_ALIGN_START);
        gtk_accessible_update_property(GTK_ACCESSIBLE(toggle), GTK_ACCESSIBLE_PROPERTY_LABEL, r->handle, -1);
        g_signal_connect(G_OBJECT(toggle), "state-set", G_CALLBACK(on_switch_state_set), p);
        g_object_set_data(G_OBJECT(toggle), "row-index", GINT_TO_POINTER(idx));
        gtk_box_append(GTK_BOX(toggle_cell), toggle);
        if (p->mobile) {
            GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_widget_set_hexpand(info, TRUE);
            gtk_box_append(GTK_BOX(info), handle);
            gtk_box_append(GTK_BOX(info), status);
            gtk_box_append(GTK_BOX(box), info);
        } else {
            gtk_box_append(GTK_BOX(box), handle);
            gtk_box_append(GTK_BOX(box), status);
        }
        if (!p->mobile) {
            GtkWidget *fwd_lbl = gtk_label_new(counter);
            gtk_widget_set_size_request(fwd_lbl, p->compact ? 64 : 100, -1);
            gtk_label_set_xalign(GTK_LABEL(fwd_lbl), 0);
            gtk_box_append(GTK_BOX(box), fwd_lbl);
        }
        gtk_box_append(GTK_BOX(box), toggle_cell);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        gtk_list_box_append(p->source_list, row);
    }
    if (p->pending_add[0]) {
        int known = 0;
        for (int i = 0; i < s->source_count; i++) {
            char have[256];
            if (norm_handle(s->sources[i].handle, have, sizeof(have)) &&
                strcmp(have, p->pending_add) == 0) {
                known = 1;
                break;
            }
        }
        if (!known && p->n_handles < 64) {
            GtkWidget *row = gtk_list_box_row_new();
            gtk_widget_set_size_request(row, -1, 56);
            GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, p->compact ? 8 : 12);
            gtk_widget_set_margin_start(box, p->compact ? 12 : 16);
            gtk_widget_set_margin_end(box, p->compact ? 12 : 16);
            char label[300];
            snprintf(label, sizeof(label), "@%s", p->pending_add);
            GtkWidget *handle = gtk_label_new(label);
            gtk_widget_set_hexpand(handle, TRUE);
            gtk_label_set_ellipsize(GTK_LABEL(handle), PANGO_ELLIPSIZE_MIDDLE);
            gtk_label_set_xalign(GTK_LABEL(handle), 0);
            gtk_widget_add_css_class(handle, "mono");
            GtkWidget *note = gtk_label_new(s->metrics.started ? "Resolving…"
                                                              : "Queued — start the bot");
            gtk_widget_add_css_class(note, "muted");
            gtk_label_set_xalign(GTK_LABEL(note), 0);
            gtk_box_append(GTK_BOX(box), handle);
            gtk_box_append(GTK_BOX(box), note);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
            gtk_list_box_append(p->source_list, row);
        }
    }
    p->suppress_detail = 1;
    apply_list_scroll(p);
    gui_page_sources_select(p, p->selected);
    p->suppress_detail = 0;
    refresh_detail(p);
}

void gui_page_sources_select(GuiSources *p, const char *handle) {
    for (int i = 0; ; i++) {
        GtkListBoxRow *row = gtk_list_box_get_row_at_index(p->source_list, i);
        if (!row) break;
        const char *h = (const char *)g_object_get_data(G_OBJECT(row), "handle");
        if (h && strcmp(h, handle) == 0) {
            gtk_list_box_select_row(p->source_list, row);
            return;
        }
    }
}

void gui_page_sources_event(GuiSources *p, const tgf_event *ev) {
    if (ev->kind == TGF_EV_SOURCE_STATE) {
        if (p->pending_add[0] && ev->source) {
            char have[256];
            if (norm_handle(ev->source, have, sizeof(have)) &&
                strcmp(have, p->pending_add) == 0)
                p->pending_add[0] = 0;
        }
        refresh_sources(p);
        return;
    }
    if (ev->kind == TGF_EV_FORWARDED || ev->kind == TGF_EV_SKIPPED) {
        refresh_sources(p);
        return;
    }
    if (ev->kind == TGF_EV_LOG && ev->level != TGF_LOG_INFO && ev->text &&
        strstr(ev->text, "failed to resolve")) {
        const char *after = strstr(ev->text, "resolve:");
        char msg[512];
        snprintf(msg, sizeof(msg), "Could not resolve%s", after ? after + 8 : " a source — see the live log");
        if (p->add_error) gtk_label_set_text(p->add_error, msg);
        p->pending_add[0] = 0;
        refresh_sources(p);
        return;
    }
    if (ev->kind == TGF_EV_PIPELINE_STATE && p->pending_add[0])
        refresh_sources(p);
}

static GtkWidget *field_row(const char *label, const char *value, GtkLabel **out) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    GtkWidget *lbl = gtk_label_new(label);
    gtk_widget_add_css_class(lbl, "muted");
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_label_set_width_chars(GTK_LABEL(lbl), 24);
    *out = GTK_LABEL(gtk_label_new(value));
    gtk_label_set_xalign(*out, 0);
    gtk_widget_add_css_class(GTK_WIDGET(*out), "mono");
    gtk_box_append(GTK_BOX(row), lbl);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(*out));
    return row;
}

void gui_page_sources_init(GuiSources *p, GuiBridge *b) {
    memset(p, 0, sizeof(*p));
    p->bridge = b;
    p->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_size_request(header, -1, 64);
    gtk_widget_set_margin_start(header, 24);
    gtk_widget_set_margin_end(header, 24);
    p->header = header;
    GtkWidget *title = gtk_label_new("Sources");
    gtk_widget_add_css_class(title, "page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    GtkWidget *sub = gtk_label_new("Many channels in, one channel out");
    gtk_widget_add_css_class(sub, "muted");
    gtk_label_set_ellipsize(GTK_LABEL(sub), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(sub), 48);
    p->header_sub = sub;
    GtkWidget *note = gtk_label_new("edits are written to config.json");
    gtk_widget_add_css_class(note, "mono");
    gtk_widget_add_css_class(note, "muted");
    p->header_note = note;
    gtk_widget_set_hexpand(sub, TRUE);
    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(header), sub);
    gtk_box_append(GTK_BOX(header), note);
    gtk_box_append(GTK_BOX(p->content), header);

    GtkWidget *main = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_set_margin_start(main, 24);
    gtk_widget_set_margin_end(main, 24);
    gtk_widget_set_margin_bottom(main, 24);
    gtk_widget_set_vexpand(main, TRUE);
    p->body = main;
    gtk_box_append(GTK_BOX(p->content), main);

    GtkWidget *dest = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
    gtk_widget_add_css_class(dest, "card");
    gtk_widget_set_size_request(dest, -1, 84);
    gtk_widget_set_margin_start(dest, 2);
    gtk_widget_set_margin_end(dest, 2);
    p->dest = dest;
    GtkWidget *dest_lbl_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_size_request(dest_lbl_col, 120, -1);
    p->dest_label_col = dest_lbl_col;
    GtkWidget *dest_title = gtk_label_new("Destination");
    gtk_label_set_xalign(GTK_LABEL(dest_title), 0);
    gtk_widget_add_css_class(dest_title, "card-title");
    GtkWidget *dest_desc = gtk_label_new("Where messages are forwarded");
    gtk_widget_add_css_class(dest_desc, "muted");
    gtk_label_set_xalign(GTK_LABEL(dest_desc), 0);
    gtk_label_set_wrap(GTK_LABEL(dest_desc), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(dest_desc), PANGO_WRAP_WORD_CHAR);
    p->dest_desc = dest_desc;
    gtk_box_append(GTK_BOX(dest_lbl_col), dest_title);
    gtk_box_append(GTK_BOX(dest_lbl_col), dest_desc);
    p->dest_lbl = GTK_LABEL(gtk_label_new("@me"));
    gtk_widget_add_css_class(GTK_WIDGET(p->dest_lbl), "mono");
    gtk_widget_set_size_request(GTK_WIDGET(p->dest_lbl), -1, 44);
    gtk_widget_set_halign(GTK_WIDGET(p->dest_lbl), GTK_ALIGN_START);
    gtk_label_set_ellipsize(p->dest_lbl, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(p->dest_lbl, 20);
    gtk_label_set_width_chars(p->dest_lbl, 16);
    GtkWidget *hint = gtk_label_new("@me is your Saved Messages. Use @name for a channel you own.");
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_widget_add_css_class(hint, "muted");
    gtk_widget_set_hexpand(hint, TRUE);
    p->dest_hint = hint;
    gtk_box_append(GTK_BOX(dest), dest_lbl_col);
    gtk_box_append(GTK_BOX(dest), GTK_WIDGET(p->dest_lbl));
    gtk_box_append(GTK_BOX(dest), hint);
    gtk_box_append(GTK_BOX(main), dest);

    GtkWidget *table = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(table, "card");
    gtk_widget_set_vexpand(table, TRUE);
    p->table = table;
    GtkWidget *table_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_size_request(table_head, -1, 44);
    p->table_head = table_head;
    GtkWidget *heading = gtk_label_new("Sources");
    gtk_widget_add_css_class(heading, "card-title");
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    p->table_heading = heading;
    GtkWidget *add_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_hexpand(add_row, TRUE);
    p->add_entry = GTK_ENTRY(gtk_entry_new());
    gtk_widget_set_size_request(GTK_WIDGET(p->add_entry), 160, 44);
    gtk_widget_set_hexpand(GTK_WIDGET(p->add_entry), TRUE);
    gtk_entry_set_placeholder_text(p->add_entry, "@name or t.me/name");
    GtkWidget *add_btn = gtk_button_new_with_label("Add source");
    gtk_widget_add_css_class(add_btn, "suggested-action");
    gtk_widget_add_css_class(add_btn, "btn-action");
    gtk_widget_set_size_request(add_btn, -1, 44);
    g_signal_connect(G_OBJECT(add_btn), "clicked", G_CALLBACK(on_add_clicked), p);
    p->add_error = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(p->add_error), "error");
    gtk_widget_set_hexpand(GTK_WIDGET(p->add_error), TRUE);
    gtk_box_append(GTK_BOX(add_row), GTK_WIDGET(p->add_entry));
    gtk_box_append(GTK_BOX(add_row), add_btn);
    gtk_box_append(GTK_BOX(table_head), heading);
    gtk_box_append(GTK_BOX(table_head), add_row);
    gtk_box_append(GTK_BOX(table_head), GTK_WIDGET(p->add_error));
    gtk_box_append(GTK_BOX(table), table_head);

    GtkWidget *cols = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_size_request(cols, -1, 32);
    gtk_widget_add_css_class(cols, "table-head");
    p->cols = cols;
    gtk_widget_set_margin_start(cols, 16);
    gtk_widget_set_margin_end(cols, 16);
    p->cols = cols;
    const char *names[4] = {"Channel", "Status", "Forwarded", "On"};
    int widths[4] = {0, 110, 100, 60};
    for (int i = 0; i < 4; i++) {
        GtkWidget *lbl = gtk_label_new(names[i]);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        if (widths[i] > 0) gtk_widget_set_size_request(lbl, widths[i], -1);
        else gtk_widget_set_hexpand(lbl, TRUE);
        if (i == 1) p->status_head = lbl;
        if (i == 2) p->forwarded_head = lbl;
        if (i == 3) p->toggle_head = lbl;
        gtk_box_append(GTK_BOX(cols), lbl);
    }
    gtk_box_append(GTK_BOX(table), cols);
    p->list_sc = gtk_scrolled_window_new();
    p->source_list = GTK_LIST_BOX(gtk_list_box_new());
    g_signal_connect(G_OBJECT(p->source_list), "row-selected", G_CALLBACK(on_selected), p);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(p->list_sc), GTK_WIDGET(p->source_list));
    gtk_widget_set_vexpand(p->list_sc, TRUE);
    gtk_box_append(GTK_BOX(table), p->list_sc);
    gtk_box_append(GTK_BOX(main), table);

    GtkWidget *detail = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_add_css_class(detail, "card");
    gtk_widget_set_margin_start(detail, 4);
    gtk_widget_set_margin_end(detail, 4);
    p->detail = detail;
    p->back_btn = gtk_button_new_with_label("← Back to sources");
    gtk_widget_add_css_class(p->back_btn, "btn-action");
    gtk_widget_set_size_request(p->back_btn, -1, 44);
    g_signal_connect(G_OBJECT(p->back_btn), "clicked", G_CALLBACK(on_back_clicked), p);
    gtk_widget_set_visible(p->back_btn, FALSE);
    gtk_box_append(GTK_BOX(detail), p->back_btn);
    GtkWidget *sel_tag = gtk_label_new("Selected source");
    gtk_widget_add_css_class(sel_tag, "muted");
    gtk_label_set_xalign(GTK_LABEL(sel_tag), 0);
    p->sel_handle = GTK_LABEL(gtk_label_new("No source selected"));
    gtk_widget_add_css_class(GTK_WIDGET(p->sel_handle), "detail-handle");
    gtk_label_set_xalign(GTK_LABEL(p->sel_handle), 0);
    p->sel_state = GTK_LABEL(gtk_label_new("—"));
    gtk_label_set_xalign(GTK_LABEL(p->sel_state), 0);
    gtk_box_append(GTK_BOX(detail), sel_tag);
    gtk_box_append(GTK_BOX(detail), GTK_WIDGET(p->sel_handle));
    gtk_box_append(GTK_BOX(detail), GTK_WIDGET(p->sel_state));

    GtkWidget *stats = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(stats), field_row("Last seen message", "—", &p->sel_last));
    gtk_box_append(GTK_BOX(stats), field_row("Forwarded", "0", &p->sel_fwd));
    gtk_box_append(GTK_BOX(stats), field_row("Skipped as duplicates", "0", &p->sel_skip));
    gtk_box_append(GTK_BOX(stats), field_row("Backfill", "0%", &p->sel_backfill));
    gtk_box_append(GTK_BOX(stats), field_row("History window", "24 h", &p->sel_window));
    gtk_box_append(GTK_BOX(stats), field_row("Last activity", "—", &p->sel_activity));
    gtk_box_append(GTK_BOX(detail), stats);

    p->sel_note = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_wrap(GTK_LABEL(p->sel_note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(p->sel_note), 0);
    gtk_widget_add_css_class(GTK_WIDGET(p->sel_note), "hint");
    gtk_box_append(GTK_BOX(detail), GTK_WIDGET(p->sel_note));

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    p->rescan_btn = gtk_button_new_with_label("Rescan from window start");
    gtk_widget_add_css_class(p->rescan_btn, "btn-full");
    gtk_widget_set_hexpand(p->rescan_btn, TRUE);
    gtk_widget_set_size_request(p->rescan_btn, -1, 44);
    g_signal_connect(G_OBJECT(p->rescan_btn), "clicked", G_CALLBACK(on_rescan_clicked), p);
    p->remove_btn = gtk_button_new_with_label("Remove source");
    gtk_widget_add_css_class(p->remove_btn, "destructive-action");
    gtk_widget_add_css_class(p->remove_btn, "btn-full");
    gtk_widget_set_hexpand(p->remove_btn, TRUE);
    gtk_widget_set_size_request(p->remove_btn, -1, 44);
    g_signal_connect(G_OBJECT(p->remove_btn), "clicked", G_CALLBACK(on_remove_clicked), p);
    gtk_box_append(GTK_BOX(actions), p->rescan_btn);
    gtk_box_append(GTK_BOX(actions), p->remove_btn);
    gtk_box_append(GTK_BOX(detail), actions);
    gtk_box_append(GTK_BOX(main), detail);

    refresh_sources(p);
}

static void apply_columns(GuiSources *p) {
    if (p->cols) gtk_widget_set_visible(p->cols, !p->mobile);
    if (p->forwarded_head) {
        gtk_widget_set_visible(p->forwarded_head, !p->mobile);
        gtk_widget_set_size_request(p->forwarded_head, p->compact ? 64 : 100, -1);
    }
    if (p->status_head) {
        gtk_widget_set_visible(p->status_head, !p->mobile);
        gtk_widget_set_size_request(p->status_head, p->compact ? 90 : 110, -1);
    }
    if (p->cols) gtk_box_set_spacing(GTK_BOX(p->cols), p->compact ? 8 : 12);
}

void gui_page_sources_set_compact(GuiSources *p, int compact) {
    if (!p || p->compact == compact) return;
    p->compact = compact;
    apply_columns(p);
    refresh_sources(p);
}

void gui_page_sources_set_mobile(GuiSources *p, int mobile) {
    if (!p || p->mobile == mobile) return;
    p->mobile = mobile;
    if (!mobile) p->in_detail = 0;
    if (p->header) {
        gtk_widget_set_margin_start(p->header, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->header, mobile ? 16 : 24);
    }
    if (p->header_note) gtk_widget_set_visible(p->header_note, !mobile);
    if (p->body) {
        gtk_widget_set_margin_start(p->body, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->body, mobile ? 16 : 24);
        gtk_widget_set_margin_bottom(p->body, mobile ? 16 : 24);
    }
    if (p->dest)
        gtk_orientable_set_orientation(GTK_ORIENTABLE(p->dest),
            mobile ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    if (p->dest) gtk_box_set_spacing(GTK_BOX(p->dest), mobile ? 8 : 20);
    if (p->dest_desc) gtk_widget_set_visible(p->dest_desc, !mobile);
    if (p->dest_hint) gtk_widget_set_visible(p->dest_hint, !mobile);
    if (p->dest_label_col) gtk_widget_set_size_request(p->dest_label_col, mobile ? -1 : 120, -1);
    if (p->dest_lbl) gtk_widget_set_size_request(GTK_WIDGET(p->dest_lbl), -1, 44);
    apply_columns(p);
    if (p->toggle_head) gtk_widget_set_size_request(p->toggle_head, mobile ? 44 : 60, -1);
    if (p->table_head)
        gtk_orientable_set_orientation(GTK_ORIENTABLE(p->table_head),
            mobile ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    if (p->table_heading) gtk_widget_set_visible(p->table_heading, !mobile);
    if (p->add_entry) gtk_widget_set_size_request(GTK_WIDGET(p->add_entry), mobile ? -1 : 160, 44);
    apply_list_scroll(p);
    refresh_sources(p);
    apply_sources_view(p);
    reset_page_scroll(p);
}
