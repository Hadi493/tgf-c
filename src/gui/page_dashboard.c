#include "pages.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    GtkAdjustment *adj;
    double value;
    double upper;
} ScrollRestore;

static gboolean restore_scroll_cb(gpointer data) {
    ScrollRestore *r = data;
    if (r->upper > 0) {
        double max = gtk_adjustment_get_upper(r->adj) - gtk_adjustment_get_page_size(r->adj);
        double target = r->value + (gtk_adjustment_get_upper(r->adj) - r->upper);
        if (target < 0) target = 0;
        if (target > max && max > 0) target = max;
        gtk_adjustment_set_value(r->adj, target);
    } else {
        gtk_adjustment_set_value(r->adj, r->value);
    }
    g_object_unref(r->adj);
    g_free(r);
    return G_SOURCE_REMOVE;
}

static double scrolled_value(GtkWidget *sc) {
    if (!sc) return 0;
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sc));
    return adj ? gtk_adjustment_get_value(adj) : 0;
}

static void restore_scroll_later(GtkWidget *sc, double value) {
    if (!sc) return;
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sc));
    if (!adj) return;
    ScrollRestore *r = g_new0(ScrollRestore, 1);
    r->adj = g_object_ref(adj);
    r->value = value;
    g_idle_add(restore_scroll_cb, r);
}

static void anchor_scroll_later(GtkWidget *sc, double value, double upper) {
    if (!sc || upper <= 0) return;
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sc));
    if (!adj) return;
    ScrollRestore *r = g_new0(ScrollRestore, 1);
    r->adj = g_object_ref(adj);
    r->value = value;
    r->upper = upper;
    g_idle_add(restore_scroll_cb, r);
}

static void refresh_stats(GuiDashboard *p);

static void on_pause_clicked(GtkButton *btn, gpointer user_data) {
    GuiDashboard *p = (GuiDashboard *)user_data;
    (void)btn;
    if (!p->bridge->state.metrics.started) {
        if (!p->bridge->start_core || p->bridge->start_core(p->bridge) != 0) {
            /* GUI-074: name the reason, e.g. the instance lock message. */
            gui_bridge_toast(p->bridge, p->bridge->start_err[0]
                ? p->bridge->start_err : "Cannot start the bot");
            return;
        }
        p->bridge->state.metrics.started = 1;
        refresh_stats(p);
        return;
    }
    if (p->paused) gui_bridge_resume(p->bridge);
    else gui_bridge_pause(p->bridge);
}

static void open_sources(GuiDashboard *p, const char *handle) {
    if (p->on_open_sources) p->on_open_sources(handle, p->on_open_data);
}

static void on_sources_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    open_sources((GuiDashboard *)user_data, NULL);
}

static void on_source_activated(GtkListBox *list, GtkListBoxRow *row, gpointer user_data) {
    (void)list;
    if (!row) return;
    const char *handle = (const char *)g_object_get_data(G_OBJECT(row), "handle");
    if (handle) open_sources((GuiDashboard *)user_data, handle);
}

static const char *log_tag_text[4] = {"INFO", "FWD", "SKIP", "WARN"};
static const char *log_tag_class[4] = {"log-info", "log-fwd", "log-skip", "log-warn"};
static const char *log_empty_text[4] = {"Waiting for messages", "No forwarded messages yet",
                                        "No skipped messages yet", "No warnings yet"};

static GtkWidget *log_row_new(const GuiLogLine *line, int mobile) {
    GtkWidget *row = gtk_list_box_row_new();
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_widget_add_css_class(row, "log-row");

    GtkWidget *time = gtk_label_new(line->time);
    gtk_widget_add_css_class(time, "log-time");
    gtk_label_set_xalign(GTK_LABEL(time), 0);

    GtkWidget *tag = gtk_label_new(log_tag_text[line->category]);
    gtk_widget_add_css_class(tag, "log-tag");
    gtk_widget_add_css_class(tag, log_tag_class[line->category]);
    gtk_widget_set_halign(tag, GTK_ALIGN_START);

    GtkWidget *msg = gtk_label_new(line->text);
    gtk_widget_add_css_class(msg, "log-msg");
    gtk_label_set_xalign(GTK_LABEL(msg), 0);
    gtk_label_set_wrap(GTK_LABEL(msg), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(msg), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(msg), TRUE);
    gtk_widget_set_hexpand(msg, TRUE);

    if (mobile) {
        GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_append(GTK_BOX(head), time);
        gtk_box_append(GTK_BOX(head), tag);
        GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_box_append(GTK_BOX(col), head);
        gtk_box_append(GTK_BOX(col), msg);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), col);
    } else {
        gtk_widget_set_size_request(time, 56, -1);
        gtk_widget_set_size_request(tag, 54, -1);
        gtk_widget_set_valign(tag, GTK_ALIGN_START);
        GtkWidget *rowbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_append(GTK_BOX(rowbox), time);
        gtk_box_append(GTK_BOX(rowbox), tag);
        gtk_box_append(GTK_BOX(rowbox), msg);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), rowbox);
    }
    return row;
}

static void log_trim(GuiDashboard *p) {
    while (p->log_rows > TGF_GUI_LOG_VIEW_MAX) {
        GtkListBoxRow *row = gtk_list_box_get_row_at_index(p->log_list, p->log_rows - 1);
        if (!row) break;
        gtk_list_box_remove(p->log_list, GTK_WIDGET(row));
        p->log_rows--;
    }
}

static void log_update_empty(GuiDashboard *p) {
    gboolean empty = p->log_rows == 0;
    gtk_widget_set_visible(GTK_WIDGET(p->log_list), !empty);
    if (p->log_empty) gtk_widget_set_visible(p->log_empty, empty);
    if (!empty) return;
    int cat = p->bridge->state.log_len > 0 ? p->filter : TGF_LOG_ALL;
    gtk_label_set_text(p->log_empty_title, log_empty_text[cat]);
    if (p->log_empty_hint)
        gtk_widget_set_visible(GTK_WIDGET(p->log_empty_hint), p->bridge->state.log_len == 0);
}

static void refresh_log(GuiDashboard *p) {
    if (!p->log_list) return;
    GuiState *s = &p->bridge->state;
    int filter = p->filter;
    gboolean rebuild = p->log_filter != filter || p->log_rendered > s->log_len;
    if (rebuild) {
        gtk_list_box_remove_all(p->log_list);
        p->log_rows = 0;
        p->log_rendered = 0;
        p->log_filter = filter;
        for (int i = s->log_len - 1; i >= 0 && p->log_rows < TGF_GUI_LOG_VIEW_MAX; i--) {
            const GuiLogLine *line = &s->log[i % TGF_GUI_MAX_LOG];
            if (filter != TGF_LOG_ALL && line->category != filter) continue;
            gtk_list_box_append(p->log_list, log_row_new(line, p->mobile));
            p->log_rows++;
        }
    } else if (s->log_len > p->log_rendered) {
        GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->log_sc));
        double value = adj ? gtk_adjustment_get_value(adj) : 0;
        double upper = adj ? gtk_adjustment_get_upper(adj) : 0;
        for (int i = p->log_rendered; i < s->log_len; i++) {
            const GuiLogLine *line = &s->log[i % TGF_GUI_MAX_LOG];
            if (filter != TGF_LOG_ALL && line->category != filter) continue;
            gtk_list_box_prepend(p->log_list, log_row_new(line, p->mobile));
            p->log_rows++;
        }
        log_trim(p);
        if (adj && value > 1) anchor_scroll_later(p->log_sc, value, upper);
    }
    p->log_rendered = s->log_len;
    log_update_empty(p);
}

static void on_filter_toggled(GtkToggleButton *btn, gpointer user_data) {
    GuiDashboard *p = (GuiDashboard *)user_data;
    if (!gtk_toggle_button_get_active(btn)) return;
    p->filter = (int)(intptr_t)g_object_get_data(G_OBJECT(btn), "filter");
    for (int i = 0; i < 4; i++)
        gtk_toggle_button_set_active(p->filter_btn[i], i == p->filter);
    refresh_log(p);
}

static void refresh_stats(GuiDashboard *p) {
    GuiState *s = &p->bridge->state;
    char buf[64];
    snprintf(buf, sizeof(buf), "%d", s->metrics.forwarded);
    gtk_label_set_text(p->fwd_lbl, buf);
    snprintf(buf, sizeof(buf), "%d", s->metrics.queued);
    gtk_label_set_text(p->queued_lbl, buf);
    if (p->queued_title)
        gtk_label_set_text(p->queued_title, s->sequential ? "In queue (sequential)" : "In queue");
    snprintf(buf, sizeof(buf), "%d", s->metrics.skipped);
    gtk_label_set_text(p->skipped_lbl, buf);
    if (!s->metrics.started) snprintf(buf, sizeof(buf), "—");
    else if (s->metrics.paused) snprintf(buf, sizeof(buf), "paused");
    else snprintf(buf, sizeof(buf), "%ds", s->metrics.next_in_ms / 1000);
    gtk_label_set_text(p->next_lbl, buf);
    const char *status = !s->metrics.started ? "Stopped"
        : s->metrics.paused ? "Paused"
        : (s->metrics.running ? "Forwarding" : "Idle");
    gtk_label_set_text(p->status_lbl, status);
    if (s->metrics.started && s->metrics.paused)
        gtk_widget_add_css_class(GTK_WIDGET(p->status_lbl), "paused");
    else gtk_widget_remove_css_class(GTK_WIDGET(p->status_lbl), "paused");
    if (!s->metrics.started || (!s->metrics.paused && !s->metrics.running))
        gtk_widget_add_css_class(GTK_WIDGET(p->status_lbl), "idle");
    else gtk_widget_remove_css_class(GTK_WIDGET(p->status_lbl), "idle");
    gtk_button_set_label(p->pause_btn, !s->metrics.started ? "Start bot"
        : s->metrics.paused ? "Resume" : "Pause");
    snprintf(buf, sizeof(buf), "%d sources →", s->source_count);
    gtk_label_set_text(p->sources_lbl, buf);
    gtk_label_set_text(p->dest_lbl, s->dest[0] ? s->dest : "@me");
    gtk_label_set_text(p->order_lbl, s->sequence_direction == 1 ? "new → old" : "old → new");
}

static const char *dashboard_state_text(int state) {
    if (state == TGF_SRC_LIVE) return "Live";
    if (state == TGF_SRC_DISABLED) return "Disabled";
    if (state == TGF_SRC_NO_ACCESS) return "No access";
    return "Scanning";
}

static void set_dot_state(GtkWidget *dot, int state) {
    gtk_widget_remove_css_class(dot, "dot-live");
    gtk_widget_remove_css_class(dot, "dot-idle");
    gtk_widget_add_css_class(dot, state == TGF_SRC_LIVE ? "dot-live" : "dot-idle");
}

static void update_source_row(GtkWidget *row, const GuiSourceRow *r, const GuiDashboard *p) {
    GtkWidget *handle = g_object_get_data(G_OBJECT(row), "row-handle");
    GtkWidget *dot = g_object_get_data(G_OBJECT(row), "row-dot");
    GtkWidget *state = g_object_get_data(G_OBJECT(row), "row-state");
    if (handle) {
        gtk_label_set_text(GTK_LABEL(handle), r->handle);
        gtk_widget_set_size_request(handle, p->mobile ? -1 : p->columns ? 100 : 140, -1);
    }
    if (dot) set_dot_state(dot, r->state);
    if (state) gtk_label_set_text(GTK_LABEL(state), dashboard_state_text(r->state));
    if (p->mobile) return;
    GtkWidget *bar = g_object_get_data(G_OBJECT(row), "row-bar");
    GtkWidget *pct = g_object_get_data(G_OBJECT(row), "row-pct");
    GtkWidget *last = g_object_get_data(G_OBJECT(row), "row-last");
    if (bar)
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),
            r->state == TGF_SRC_DISABLED ? 0.0 : (r->progress > 100 ? 100.0 : r->progress) / 100.0);
    if (pct) {
        char pct_text[16];
        snprintf(pct_text, sizeof(pct_text), "%d%%", (int)r->progress);
        gtk_label_set_text(GTK_LABEL(pct), r->state == TGF_SRC_DISABLED ? "—" : pct_text);
    }
    if (last) {
        char last_text[32];
        snprintf(last_text, sizeof(last_text), "%lld", r->last_id);
        gtk_label_set_text(GTK_LABEL(last), last_text);
    }
}

static void refresh_sources(GuiDashboard *p) {
    const GuiState *s = &p->bridge->state;
    if (s->source_count == p->prev_source_count && p->prev_source_count >= 0) {
        for (int i = 0; i < s->source_count; i++) {
            GtkListBoxRow *row = gtk_list_box_get_row_at_index(p->source_list, i);
            if (row) update_source_row(GTK_WIDGET(row), &s->sources[i], p);
        }
        return;
    }
    double scroll = scrolled_value(p->src_sc);
    p->prev_source_count = s->source_count;
    gtk_list_box_remove_all(p->source_list);
    for (int i = 0; i < s->source_count; i++) {
        const GuiSourceRow *r = &s->sources[i];
        GtkWidget *row = gtk_list_box_row_new();
        gtk_widget_set_size_request(row, -1, 38);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        g_object_set_data_full(G_OBJECT(row), "handle", g_strdup(r->handle), g_free);
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        GtkWidget *handle = gtk_label_new(r->handle);
        gtk_label_set_xalign(GTK_LABEL(handle), 0);
        gtk_label_set_ellipsize(GTK_LABEL(handle), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(handle, TRUE);
        gtk_widget_set_size_request(handle, p->mobile ? -1 : p->columns ? 100 : 140, -1);
        gtk_widget_add_css_class(handle, "mono");

        GtkWidget *status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_size_request(status, 118, -1);
        GtkWidget *dot = gtk_label_new("•");
        set_dot_state(dot, r->state);
        GtkWidget *state_lbl = gtk_label_new(dashboard_state_text(r->state));
        gtk_label_set_xalign(GTK_LABEL(state_lbl), 0);
        gtk_box_append(GTK_BOX(status), dot);
        gtk_box_append(GTK_BOX(status), state_lbl);

        gtk_box_append(GTK_BOX(box), handle);
        gtk_box_append(GTK_BOX(box), status);
        GtkWidget *bar = NULL;
        GtkWidget *pct_lbl = NULL;
        GtkWidget *last_lbl = NULL;
        if (!p->mobile) {
            GtkWidget *backfill = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_widget_set_hexpand(backfill, TRUE);
            bar = gtk_progress_bar_new();
            gtk_widget_add_css_class(bar, "backfill-bar");
            gtk_widget_set_size_request(bar, -1, 6);
            gtk_widget_set_valign(bar, GTK_ALIGN_CENTER);
            gtk_widget_set_hexpand(bar, TRUE);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),
                r->state == TGF_SRC_DISABLED ? 0.0 : (r->progress > 100 ? 100.0 : r->progress) / 100.0);
            char pct[16];
            snprintf(pct, sizeof(pct), "%d%%", (int)r->progress);
            pct_lbl = gtk_label_new(r->state == TGF_SRC_DISABLED ? "—" : pct);
            gtk_widget_add_css_class(pct_lbl, "backfill-pct");
            gtk_widget_set_size_request(pct_lbl, 34, -1);
            gtk_label_set_xalign(GTK_LABEL(pct_lbl), 1);
            gtk_box_append(GTK_BOX(backfill), bar);
            gtk_box_append(GTK_BOX(backfill), pct_lbl);

            char last[32];
            snprintf(last, sizeof(last), "%lld", r->last_id);
            last_lbl = gtk_label_new(last);
            gtk_widget_set_size_request(last_lbl, 120, -1);
            gtk_label_set_xalign(GTK_LABEL(last_lbl), 0);
            gtk_widget_add_css_class(last_lbl, "muted");

            gtk_box_append(GTK_BOX(box), backfill);
            gtk_box_append(GTK_BOX(box), last_lbl);
        }
        g_object_set_data(G_OBJECT(row), "row-handle", handle);
        g_object_set_data(G_OBJECT(row), "row-dot", dot);
        g_object_set_data(G_OBJECT(row), "row-state", state_lbl);
        if (bar) g_object_set_data(G_OBJECT(row), "row-bar", bar);
        if (pct_lbl) g_object_set_data(G_OBJECT(row), "row-pct", pct_lbl);
        if (last_lbl) g_object_set_data(G_OBJECT(row), "row-last", last_lbl);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        gtk_list_box_append(p->source_list, row);
    }
    restore_scroll_later(p->src_sc, scroll);
}

static void refresh_queue(GuiDashboard *p) {
    const GuiState *s = &p->bridge->state;
    p->prev_queue_len = s->queue_len;
    gtk_list_box_remove_all(p->queue_list);
    if (s->queue_len == 0) {
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *lbl = gtk_label_new("Nothing queued");
        gtk_widget_add_css_class(lbl, "muted");
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lbl);
        gtk_list_box_append(p->queue_list, row);
        return;
    }
    for (int i = 0; i < s->queue_len; i++) {
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        char idx[16], id[32], ref[320];
        snprintf(idx, sizeof(idx), "#%d", i + 1);
        snprintf(id, sizeof(id), "#%lld", s->queue_ids[i]);
        snprintf(ref, sizeof(ref), "%s", s->queue_src[i][0] ? s->queue_src[i] : "source");
        GtkWidget *idx_lbl = gtk_label_new(idx);
        GtkWidget *ref_lbl = gtk_label_new(ref);
        GtkWidget *id_lbl = gtk_label_new(id);
        GtkWidget *kind = gtk_label_new("msg");
        gtk_widget_add_css_class(idx_lbl, "mono");
        gtk_widget_add_css_class(ref_lbl, "mono");
        gtk_widget_add_css_class(id_lbl, "mono");
        gtk_widget_add_css_class(kind, "kind-chip");
        gtk_widget_set_size_request(kind, -1, 22);
        gtk_label_set_xalign(GTK_LABEL(ref_lbl), 0);
        gtk_label_set_ellipsize(GTK_LABEL(ref_lbl), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(ref_lbl), 20);
        gtk_widget_set_hexpand(ref_lbl, TRUE);
        gtk_box_append(GTK_BOX(box), idx_lbl);
        gtk_box_append(GTK_BOX(box), ref_lbl);
        gtk_box_append(GTK_BOX(box), id_lbl);
        gtk_box_append(GTK_BOX(box), kind);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        gtk_list_box_append(p->queue_list, row);
    }
}

static GtkWidget *card_title_label(const char *title, GtkLabel **out) {
    GtkWidget *lbl = gtk_label_new(title);
    if (out) *out = GTK_LABEL(lbl);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lbl), 14);
    gtk_widget_add_css_class(lbl, "card-title");
    return lbl;
}

static GtkWidget *card(const char *title) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(box, "card");
    gtk_box_append(GTK_BOX(box), card_title_label(title, NULL));
    return box;
}

static GtkWidget *metric_card(const char *title, GtkLabel **value, GtkLabel **title_out) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(box, "card");
    gtk_box_append(GTK_BOX(box), card_title_label(title, title_out));
    *value = GTK_LABEL(gtk_label_new("0"));
    gtk_label_set_xalign(*value, 0);
    gtk_widget_add_css_class(GTK_WIDGET(*value), "metric-value");
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(*value));
    return box;
}

static void refresh_sources(GuiDashboard *p);

static void dashboard_set_columns(GuiDashboard *p, int columns) {
    if (!p->work || p->columns == columns) return;
    p->columns = columns;
    gtk_orientable_set_orientation(GTK_ORIENTABLE(p->work),
                                   columns ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_hexpand(p->left_col, TRUE);
    gtk_widget_set_hexpand(p->right_col, FALSE);
    gtk_widget_set_size_request(p->right_col, columns ? 420 : -1, -1);
    gtk_widget_set_size_request(p->log_sc, -1, columns ? 180 : (p->mobile ? 260 : 180));
    if (p->src_head) {
        gtk_widget_set_size_request(p->col_status_head, columns ? 90 : 118, -1);
        gtk_widget_set_size_request(p->col_last, columns ? 96 : 120, -1);
    }
    p->prev_source_count = -1;
    refresh_sources(p);
}

static void dashboard_refresh_columns(GuiDashboard *p) {
    dashboard_set_columns(p, !p->mobile && p->two_col);
}

static GtkWidget *head_label(const char *text, int width) {
    GtkWidget *lbl = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_label_set_width_chars(GTK_LABEL(lbl), width);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(lbl, "muted");
    return lbl;
}

void gui_page_dashboard_init(GuiDashboard *p, GuiBridge *b) {
    memset(p, 0, sizeof(*p));
    p->bridge = b;
    p->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_size_request(header, -1, 64);
    gtk_widget_set_margin_start(header, 24);
    gtk_widget_set_margin_end(header, 24);
    p->header = header;
    GtkWidget *title = gtk_label_new("Dashboard");
    gtk_widget_add_css_class(title, "window-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    p->title_lbl = title;
    GtkWidget *sources_btn = gtk_button_new_with_label("0 sources →");
    gtk_widget_add_css_class(sources_btn, "flat");
    p->sources_lbl = GTK_LABEL(gtk_button_get_child(GTK_BUTTON(sources_btn)));
    gtk_label_set_ellipsize(p->sources_lbl, PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(p->sources_lbl, 16);
    g_signal_connect(G_OBJECT(sources_btn), "clicked", G_CALLBACK(on_sources_clicked), p);
    p->dest_lbl = GTK_LABEL(gtk_label_new("@me"));
    gtk_widget_add_css_class(GTK_WIDGET(p->dest_lbl), "mono");
    gtk_label_set_ellipsize(p->dest_lbl, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(p->dest_lbl, 20);
    p->dest_widget = GTK_WIDGET(p->dest_lbl);
    p->status_lbl = GTK_LABEL(gtk_label_new("Idle"));
    gtk_widget_add_css_class(GTK_WIDGET(p->status_lbl), "status-pill");
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    p->pause_btn = GTK_BUTTON(gtk_button_new_with_label("Pause"));
    gtk_widget_add_css_class(GTK_WIDGET(p->pause_btn), "suggested-action");
    gtk_widget_add_css_class(GTK_WIDGET(p->pause_btn), "btn-action");
    gtk_widget_set_size_request(GTK_WIDGET(p->pause_btn), -1, 40);
    g_signal_connect(G_OBJECT(p->pause_btn), "clicked", G_CALLBACK(on_pause_clicked), p);
    /* GUI-173: header children default to fill and would stretch the pill and the
     * Pause/Resume button to the 64 px band height; centre every child instead. */
    gtk_widget_set_valign(title, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(sources_btn, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(GTK_WIDGET(p->dest_lbl), GTK_ALIGN_CENTER);
    gtk_widget_set_valign(GTK_WIDGET(p->status_lbl), GTK_ALIGN_CENTER);
    gtk_widget_set_valign(GTK_WIDGET(p->pause_btn), GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(header), sources_btn);
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(p->dest_lbl));
    gtk_box_append(GTK_BOX(header), spacer);
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(p->status_lbl));
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(p->pause_btn));
    gtk_box_append(GTK_BOX(p->content), header);

    GtkWidget *main = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_set_margin_start(main, 24);
    gtk_widget_set_margin_end(main, 24);
    gtk_widget_set_margin_bottom(main, 24);
    gtk_widget_set_vexpand(main, TRUE);
    p->body = main;
    gtk_box_append(GTK_BOX(p->content), main);

    p->metric_grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_column_spacing(p->metric_grid, 16);
    gtk_grid_set_row_spacing(p->metric_grid, 16);
    gtk_grid_set_column_homogeneous(p->metric_grid, TRUE);
    p->metrics[0] = metric_card("Forwarded today", &p->fwd_lbl, NULL);
    p->metrics[1] = metric_card("In queue", &p->queued_lbl, &p->queued_title);
    p->metrics[2] = metric_card("Skipped as duplicates", &p->skipped_lbl, NULL);
    p->metrics[3] = metric_card("Next forward in", &p->next_lbl, NULL);
    p->metric_cols = 0;
    gui_page_dashboard_reflow(p, 4);
    gtk_box_append(GTK_BOX(main), GTK_WIDGET(p->metric_grid));

    GtkWidget *src_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(src_box, "card");
    GtkWidget *card_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_size_request(card_head, -1, 46);
    GtkWidget *card_title = gtk_label_new("Sources");
    gtk_widget_add_css_class(card_title, "card-title");
    gtk_label_set_xalign(GTK_LABEL(card_title), 0);
    gtk_widget_set_hexpand(card_title, TRUE);
    GtkWidget *manage = gtk_button_new_with_label("Manage");
    gtk_button_set_has_frame(GTK_BUTTON(manage), FALSE);
    gtk_widget_add_css_class(manage, "link-button");
    g_signal_connect(G_OBJECT(manage), "clicked", G_CALLBACK(on_sources_clicked), p);
    gtk_box_append(GTK_BOX(card_head), card_title);
    gtk_box_append(GTK_BOX(card_head), manage);
    gtk_box_append(GTK_BOX(src_box), card_head);
    GtkWidget *src_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_size_request(src_head, -1, 28);
    gtk_widget_add_css_class(src_head, "table-head");
    p->src_head = src_head;
    p->col_status_head = head_label("Status", 0);
    GtkWidget *col_channel = head_label("Channel", 0);
    gtk_widget_set_hexpand(col_channel, TRUE);
    GtkWidget *col_status = p->col_status_head;
    gtk_widget_set_size_request(col_status, 118, -1);
    GtkWidget *col_backfill = head_label("Backfill", 0);
    gtk_widget_set_hexpand(col_backfill, TRUE);
    GtkWidget *col_last = head_label("Last message", 0);
    gtk_widget_set_size_request(col_last, 120, -1);
    p->col_backfill = col_backfill;
    p->col_last = col_last;
    gtk_box_append(GTK_BOX(src_head), col_channel);
    gtk_box_append(GTK_BOX(src_head), col_status);
    gtk_box_append(GTK_BOX(src_head), col_backfill);
    gtk_box_append(GTK_BOX(src_head), col_last);
    gtk_box_append(GTK_BOX(src_box), src_head);
    GtkWidget *src_sc = gtk_scrolled_window_new();
    p->src_sc = src_sc;
    p->source_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(p->source_list, GTK_SELECTION_NONE);
    g_signal_connect(G_OBJECT(p->source_list), "row-activated", G_CALLBACK(on_source_activated), p);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(src_sc), GTK_WIDGET(p->source_list));
    gtk_widget_set_vexpand(GTK_WIDGET(src_sc), TRUE);
    gtk_widget_set_size_request(src_sc, -1, 220);
    gtk_box_append(GTK_BOX(src_box), src_sc);
    gtk_widget_set_vexpand(src_box, TRUE);

    p->work = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
    gtk_widget_set_vexpand(p->work, TRUE);
    p->left_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    p->right_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(p->left_col), src_box);

    GtkWidget *queue_box = card("Up next");
    p->order_lbl = GTK_LABEL(gtk_label_new(b->state.sequence_direction == 1 ? "new → old" : "old → new"));
    gtk_widget_add_css_class(GTK_WIDGET(p->order_lbl), "muted");
    GtkWidget *queue_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(GTK_WIDGET(p->order_lbl), TRUE);
    gtk_box_append(GTK_BOX(queue_head), GTK_WIDGET(p->order_lbl));
    gtk_box_append(GTK_BOX(queue_box), queue_head);
    p->queue_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(p->queue_list, GTK_SELECTION_NONE);
    gtk_widget_set_size_request(GTK_WIDGET(p->queue_list), -1, 150);
    gtk_box_append(GTK_BOX(queue_box), GTK_WIDGET(p->queue_list));
    gtk_box_append(GTK_BOX(p->left_col), queue_box);

    p->log_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(p->log_box, "card");
    gtk_widget_add_css_class(p->log_box, "log-card");
    p->log_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *log_title = card_title_label("Live log", NULL);
    gtk_widget_set_hexpand(log_title, TRUE);
    gtk_box_append(GTK_BOX(p->log_head), log_title);

    p->filter_wrap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    p->filter_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(p->filter_group, "log-filters");
    static const char *names[4] = {"All", "Forwarded", "Skipped", "Warnings"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(names[i]);
        gtk_widget_add_css_class(btn, "log-filter");
        gtk_widget_set_size_request(btn, -1, 34);
        g_object_set_data(G_OBJECT(btn), "filter", GINT_TO_POINTER(i));
        g_signal_connect(G_OBJECT(btn), "toggled", G_CALLBACK(on_filter_toggled), p);
        if (i > 0) gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(btn), p->filter_btn[0]);
        p->filter_btn[i] = GTK_TOGGLE_BUTTON(btn);
        gtk_box_append(GTK_BOX(p->filter_group), btn);
    }
    gtk_toggle_button_set_active(p->filter_btn[0], TRUE);
    gtk_widget_set_halign(p->filter_group, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(p->filter_wrap), p->filter_group);
    gtk_widget_set_halign(p->filter_wrap, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(p->log_head), p->filter_wrap);
    gtk_widget_set_margin_bottom(p->log_head, 12);
    gtk_box_append(GTK_BOX(p->log_box), p->log_head);

    p->log_sc = gtk_scrolled_window_new();
    p->log_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(p->log_list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(p->log_list), "log-list");
    p->log_empty = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_halign(p->log_empty, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(p->log_empty, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(p->log_empty, TRUE);
    p->log_empty_title = GTK_LABEL(gtk_label_new("Waiting for messages"));
    gtk_widget_add_css_class(GTK_WIDGET(p->log_empty_title), "log-empty-title");
    p->log_empty_hint = GTK_LABEL(gtk_label_new("Forwarded and skipped messages appear here."));
    gtk_widget_add_css_class(GTK_WIDGET(p->log_empty_hint), "log-empty-hint");
    gtk_box_append(GTK_BOX(p->log_empty), GTK_WIDGET(p->log_empty_title));
    gtk_box_append(GTK_BOX(p->log_empty), GTK_WIDGET(p->log_empty_hint));
    GtkWidget *log_body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(log_body), p->log_empty);
    gtk_box_append(GTK_BOX(log_body), GTK_WIDGET(p->log_list));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(p->log_sc), log_body);
    gtk_widget_set_vexpand(p->log_sc, TRUE);
    gtk_widget_set_size_request(p->log_sc, -1, 180);
    gtk_box_append(GTK_BOX(p->log_box), p->log_sc);
    gtk_widget_set_vexpand(p->log_box, TRUE);
    gtk_box_append(GTK_BOX(p->right_col), p->log_box);

    gtk_widget_set_hexpand(p->left_col, TRUE);
    gtk_widget_set_hexpand(p->right_col, FALSE);
    gtk_widget_set_size_request(p->right_col, 420, -1);
    gtk_box_append(GTK_BOX(p->work), p->left_col);
    gtk_box_append(GTK_BOX(p->work), p->right_col);
    gtk_box_append(GTK_BOX(main), p->work);
    p->columns = -1;
    dashboard_set_columns(p, 0);

    refresh_stats(p);
    refresh_sources(p);
    refresh_queue(p);
    refresh_log(p);
}

void gui_page_dashboard_reflow(GuiDashboard *p, int cols) {
    if (!p->metric_grid || cols < 1 || cols > 4) return;
    if (p->metric_cols == cols) return;
    p->metric_cols = cols;
    gboolean held[4] = {FALSE, FALSE, FALSE, FALSE};
    for (int i = 0; i < 4; i++) {
        if (!p->metrics[i]) continue;
        if (gtk_widget_get_parent(p->metrics[i]) != GTK_WIDGET(p->metric_grid)) continue;
        g_object_ref(p->metrics[i]);
        gtk_grid_remove(p->metric_grid, p->metrics[i]);
        held[i] = TRUE;
    }
    for (int i = 0; i < 4; i++) {
        if (!p->metrics[i]) continue;
        gtk_grid_attach(p->metric_grid, p->metrics[i], i % cols, i / cols, 1, 1);
        if (held[i]) g_object_unref(p->metrics[i]);
    }
}

void gui_page_dashboard_set_mobile(GuiDashboard *p, int mobile) {
    if (!p || p->mobile == mobile) return;
    p->mobile = mobile;
    if (p->title_lbl) gtk_widget_set_visible(p->title_lbl, !mobile);
    if (p->dest_widget) gtk_widget_set_visible(p->dest_widget, !mobile);
    if (p->header) {
        gtk_widget_set_margin_start(p->header, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->header, mobile ? 16 : 24);
    }
    if (p->body) {
        gtk_widget_set_margin_start(p->body, mobile ? 16 : 24);
        gtk_widget_set_margin_end(p->body, mobile ? 16 : 24);
        gtk_widget_set_margin_bottom(p->body, mobile ? 16 : 24);
    }
    if (p->src_head) {
        gtk_widget_set_visible(p->col_backfill, !mobile);
        gtk_widget_set_visible(p->col_last, !mobile);
    }
    if (p->src_sc) gtk_widget_set_size_request(p->src_sc, -1, 220);
    if (p->log_sc)
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->log_sc),
            mobile ? GTK_POLICY_NEVER : GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    dashboard_refresh_columns(p);
    if (p->log_head) {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(p->log_head),
            mobile ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_box_set_spacing(GTK_BOX(p->log_head), mobile ? 10 : 12);
        gtk_widget_set_margin_bottom(p->log_head, 12);
    }
    if (p->filter_wrap) {
        gtk_widget_set_halign(p->filter_wrap, mobile ? GTK_ALIGN_START : GTK_ALIGN_END);
        gtk_widget_set_margin_top(p->filter_wrap, 0);
    }
    for (int i = 0; i < 4; i++) {
        if (!p->filter_btn[i]) continue;
        gtk_widget_set_size_request(GTK_WIDGET(p->filter_btn[i]), -1, mobile ? 44 : 34);
    }
    if (p->pause_btn)
        gtk_widget_set_size_request(GTK_WIDGET(p->pause_btn), -1, mobile ? 44 : 40);
    p->prev_source_count = -1;
    p->log_filter = -1;
    refresh_sources(p);
    refresh_log(p);
}

void gui_page_dashboard_set_two_col(GuiDashboard *p, int two_col) {
    if (!p || p->two_col == two_col) return;
    p->two_col = two_col;
    dashboard_refresh_columns(p);
}

void gui_page_dashboard_set_compact(GuiDashboard *p, int compact) {
    if (!p || !p->dest_widget) return;
    p->compact = compact;
    gtk_widget_set_visible(p->dest_widget, !compact && !p->mobile);
    dashboard_refresh_columns(p);
}

void gui_page_dashboard_set_paused(GuiDashboard *p, int paused) {
    p->paused = paused;
    gtk_button_set_label(p->pause_btn, paused ? "Resume" : "Pause");
}

void gui_page_dashboard_event(GuiDashboard *p, const tgf_event *ev) {
    switch (ev->kind) {
    case TGF_EV_PIPELINE_STATE:
        p->paused = ev->pipe == TGF_PIPE_PAUSED;
        refresh_stats(p);
        break;
    case TGF_EV_SOURCE_STATE:
        refresh_sources(p);
        refresh_stats(p);
        break;
    case TGF_EV_QUEUE:
        refresh_queue(p);
        refresh_stats(p);
        break;
    case TGF_EV_LOG:
    case TGF_EV_FORWARDED:
    case TGF_EV_SKIPPED:
    case TGF_EV_ERROR:
        refresh_log(p);
        refresh_stats(p);
        break;
    default:
        refresh_stats(p);
        break;
    }
}
