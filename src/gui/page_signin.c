#include "pages.h"
#include "paths.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void show_session(GuiSignin *p, gboolean active) {
    gtk_widget_set_visible(p->flow_box, !active);
    gtk_widget_set_visible(p->session_box, active);
}

/* GUI-178: does session.state (05 §1) say a session is authorized? */
static gboolean session_saved(void) {
    char path[TGF_PATH_MAX];
    if (paths_state_file("session.state", path, sizeof path) != 0) return FALSE;
    FILE *f = fopen(path, "r");
    if (!f) return FALSE;
    char buf[16] = {0};
    int ok = fgets(buf, sizeof buf, f) != NULL;
    fclose(f);
    return ok && strncmp(buf, "ready", 5) == 0;
}

/* GUI-175: the wizard is only meaningful against a running core. */
static void signin_show_stopped(GuiSignin *p, gboolean stopped) {
    if (!p->stopped_lbl) return;
    gtk_widget_set_visible(p->stopped_lbl, stopped);
    if (p->start_btn) gtk_widget_set_visible(p->start_btn, stopped);
}

/* GUI-178: session card with a start CTA while stopped (saved) or the active form. */
static void signin_show_saved(GuiSignin *p, gboolean stopped) {
    show_session(p, TRUE);
    if (p->session_title)
        gtk_label_set_text(p->session_title, stopped ? "Session saved" : "Session active");
    if (p->session_note)
        gtk_label_set_text(p->session_note,
            stopped ? "Bot stopped — press Start bot to connect" : "Session saved on this machine");
    if (p->open_btn) gtk_widget_set_visible(p->open_btn, !stopped);
    if (p->logout_btn) gtk_widget_set_visible(p->logout_btn, !stopped);
    if (p->saved_start_btn) gtk_widget_set_visible(p->saved_start_btn, stopped);
}

/* GUI-175: one action — start the pipeline when it is not running yet. */
static gboolean signin_start_bot(GuiSignin *p) {
    if (p->bridge->state.metrics.started) return TRUE;
    if (!p->bridge->start_core || p->bridge->start_core(p->bridge) != 0) {
        gui_bridge_toast(p->bridge, p->bridge->start_err[0]
            ? p->bridge->start_err : "Could not start the bot");
        return FALSE;
    }
    p->bridge->state.metrics.started = 1;
    signin_show_stopped(p, FALSE);
    return TRUE;
}

static void on_start_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSignin *p = (GuiSignin *)user_data;
    if (!signin_start_bot(p)) return;
    if (p->session_box && gtk_widget_get_visible(p->session_box))
        signin_show_saved(p, FALSE);
}

void gui_page_signin_set_stopped(GuiSignin *p, int stopped) {
    if (!p || !p->stopped_lbl) return;
    if (p->bridge->state.metrics.started) stopped = 0;
    if (stopped) {
        if (session_saved()) signin_show_saved(p, TRUE);
        else {
            show_session(p, FALSE);
            signin_show_stopped(p, TRUE);
        }
    } else {
        signin_show_stopped(p, FALSE);
    }
}

static void signin_show_step(GuiSignin *p, int step) {
    p->step = step;
    gtk_stack_set_visible_child(p->stack, p->pages[step]);
    show_session(p, FALSE);
    /* GUI-180: swap both classes; a leftover segment-off would override segment-on. */
    for (int i = 0; i < 3; i++) {
        gtk_widget_remove_css_class(p->segment[i], "segment-on");
        gtk_widget_remove_css_class(p->segment[i], "segment-off");
        gtk_widget_add_css_class(p->segment[i], i <= step ? "segment-on" : "segment-off");
    }
    const char *titles[3] = {"Sign in", "Verification code", "Two-factor password"};
    const char *subs[3] = {"Enter your Telegram phone number to begin.",
                           "Check your Telegram app on another device.",
                           "Sent to Telegram only. TGF never stores it."};
    const char *labels[3] = {"Step 1 of 3 · Phone number", "Step 2 of 3 · Verification code",
                             "Step 3 of 3 · Password"};
    gtk_label_set_text(p->title_lbl, titles[step]);
    gtk_label_set_text(p->sub_lbl, subs[step]);
    gtk_label_set_text(p->step_lbl, labels[step]);
    gtk_widget_set_sensitive(GTK_WIDGET(p->back_btn), step > 0);
    gtk_button_set_label(p->next_btn, step == 2 ? "Sign in" : "Next");
    gtk_label_set_text(p->error_lbl, "");
}

static void on_back_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSignin *p = (GuiSignin *)user_data;
    if (p->step > 0) signin_show_step(p, p->step - 1);
}

/* Keep digits and a leading '+', drop spaces, dashes and parentheses (GUI-148). */
static char *normalize_phone(const char *typed) {
    size_t n = strlen(typed);
    char *out = malloc(n + 2);
    if (!out) return NULL;
    size_t k = 0;
    int digits = 0;
    for (size_t i = 0; i < n; i++) {
        char c = typed[i];
        if (c >= '0' && c <= '9') { out[k++] = c; digits++; }
        else if (c == '+' && k == 0) out[k++] = '+';
    }
    out[k] = 0;
    if (out[0] != '+' || digits < 8) { free(out); return NULL; }
    return out;
}

static void on_next_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSignin *p = (GuiSignin *)user_data;
    GtkWidget *field = p->field[p->step];
    /* Copy before clearing: gtk_editable_get_text() is invalidated by set_text(). */
    char *text = g_strdup(gtk_editable_get_text(GTK_EDITABLE(field)));
    if (!text || !text[0]) {
        g_free(text);
        gtk_label_set_text(p->error_lbl, "Enter a value to continue");
        return;
    }
    if (p->step == 0) {
        char *phone = normalize_phone(text);
        g_free(text);
        text = phone;
        if (!text) {
            gtk_label_set_text(p->error_lbl, "Include the country code, e.g. +15550100");
            return;
        }
    }
    /* GUI-175: validating passed — start the bot if needed, then submit. */
    if (!signin_start_bot(p)) {
        g_free(text);
        return;
    }
    gui_bridge_clear_auth_error(p->bridge);
    gtk_label_set_text(p->error_lbl, "");
    gtk_editable_set_text(GTK_EDITABLE(field), "");
    tgf_status st;
    if (p->step == 0) st = tgf_submit_phone(p->bridge->ctx, text);
    else if (p->step == 1) st = tgf_submit_code(p->bridge->ctx, text);
    else st = tgf_submit_password(p->bridge->ctx, text);
    if (st != TGF_OK) gui_bridge_toast(p->bridge, "Could not send the sign-in request");
    g_free(text);
}

static void on_logout_response(AdwAlertDialog *dialog, const char *response, gpointer user_data) {
    GuiSignin *p = (GuiSignin *)user_data;
    if (strcmp(response, "logout") == 0 && p->bridge->ctx) tgf_logout(p->bridge->ctx);
    adw_dialog_close(ADW_DIALOG(dialog));
}

static void on_logout_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSignin *p = (GuiSignin *)user_data;
    AdwDialog *dialog = adw_alert_dialog_new("Log out of Telegram?",
        "This clears the cached session in tdlib_db/. You will need your phone number to sign in again.");
    AdwAlertDialog *adialog = ADW_ALERT_DIALOG(dialog);
    adw_alert_dialog_add_response(adialog, "cancel", "Cancel");
    adw_alert_dialog_add_response(adialog, "logout", "Log out");
    adw_alert_dialog_set_default_response(adialog, "cancel");
    adw_alert_dialog_set_close_response(adialog, "cancel");
    g_signal_connect(adialog, "response", G_CALLBACK(on_logout_response), p);
    adw_dialog_present(dialog, GTK_WIDGET(p->bridge->window));
}

static void on_open_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    GuiSignin *p = (GuiSignin *)user_data;
    gui_bridge_show_page(p->bridge, 0, NULL);
}

static GtkWidget *flow_page(const char *caption, const char *placeholder,
                            const char *hint, gboolean password, GtkWidget **out) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *lbl = gtk_label_new(caption);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0);
    gtk_widget_add_css_class(lbl, "card-title");
    GtkWidget *entry = password ? gtk_password_entry_new() : gtk_entry_new();
    gtk_widget_set_size_request(entry, -1, 48);
    gtk_widget_add_css_class(entry, "mono");
    gtk_widget_add_css_class(entry, "signin-entry");
    if (!password) gtk_entry_set_placeholder_text(GTK_ENTRY(entry), placeholder);
    GtkWidget *hint_lbl = gtk_label_new(hint);
    gtk_label_set_xalign(GTK_LABEL(hint_lbl), 0);
    gtk_label_set_wrap(GTK_LABEL(hint_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(hint_lbl), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(hint_lbl, "muted");
    gtk_box_append(GTK_BOX(page), lbl);
    gtk_box_append(GTK_BOX(page), entry);
    gtk_box_append(GTK_BOX(page), hint_lbl);
    *out = entry;
    return page;
}

void gui_page_signin_init(GuiSignin *p, GuiBridge *b) {
    memset(p, 0, sizeof(*p));
    p->bridge = b;
    p->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_add_css_class(card, "card");
    gtk_widget_set_size_request(card, 460, -1);
    gtk_widget_set_halign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(card, 36);
    gtk_widget_set_margin_bottom(card, 36);
    p->card = card;

    p->flow_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(p->flow_box, 20);
    gtk_widget_set_margin_end(p->flow_box, 20);
    gtk_widget_set_margin_top(p->flow_box, 20);
    gtk_widget_set_margin_bottom(p->flow_box, 20);
    p->title_lbl = GTK_LABEL(gtk_label_new("Sign in"));
    gtk_widget_add_css_class(GTK_WIDGET(p->title_lbl), "window-title");
    gtk_widget_add_css_class(GTK_WIDGET(p->title_lbl), "signin-title");
    gtk_label_set_xalign(GTK_LABEL(p->title_lbl), 0);
    p->sub_lbl = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(p->sub_lbl), "muted");
    gtk_label_set_xalign(GTK_LABEL(p->sub_lbl), 0);
    gtk_label_set_wrap(GTK_LABEL(p->sub_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(p->sub_lbl), PANGO_WRAP_WORD_CHAR);

    GtkWidget *progress = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    for (int i = 0; i < 3; i++) {
        p->segment[i] = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(p->segment[i], -1, 4);
        gtk_widget_set_hexpand(p->segment[i], TRUE);
        gtk_box_append(GTK_BOX(progress), p->segment[i]);
    }
    p->step_lbl = GTK_LABEL(gtk_label_new("Step 1 of 3 · Phone number"));
    gtk_label_set_xalign(GTK_LABEL(p->step_lbl), 0);
    gtk_widget_add_css_class(GTK_WIDGET(p->step_lbl), "muted");

    p->stack = GTK_STACK(gtk_stack_new());
    p->pages[0] = flow_page("Phone number", "+1 555 0100", "Include your country code, e.g. +15550100.", FALSE, &p->field[0]);
    p->pages[1] = flow_page("Verification code", "00000", "Check your Telegram app on another device.", FALSE, &p->field[1]);
    p->pages[2] = flow_page("Password", "", "Sent to Telegram only. TGF never stores it.", TRUE, &p->field[2]);
    /* GUI-174: Enter submits the current step exactly like Next. */
    for (int i = 0; i < 3; i++)
        g_signal_connect(G_OBJECT(p->field[i]), "activate", G_CALLBACK(on_next_clicked), p);
    gtk_stack_add_named(p->stack, p->pages[0], "phone");
    gtk_stack_add_named(p->stack, p->pages[1], "code");
    gtk_stack_add_named(p->stack, p->pages[2], "password");

    p->error_lbl = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(p->error_lbl), "error");
    gtk_label_set_xalign(GTK_LABEL(p->error_lbl), 0);
    p->stopped_lbl = gtk_label_new("Bot stopped — sign in to start it.");
    gtk_label_set_wrap(GTK_LABEL(p->stopped_lbl), TRUE);
    gtk_label_set_xalign(GTK_LABEL(p->stopped_lbl), 0);
    gtk_widget_add_css_class(p->stopped_lbl, "muted");
    p->start_btn = gtk_button_new_with_label("Start bot");
    gtk_widget_add_css_class(p->start_btn, "suggested-action");
    gtk_widget_add_css_class(p->start_btn, "btn-action");
    gtk_widget_set_size_request(p->start_btn, -1, 44);
    g_signal_connect(G_OBJECT(p->start_btn), "clicked", G_CALLBACK(on_start_clicked), p);
    signin_show_stopped(p, !b->state.metrics.started);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    p->back_btn = GTK_BUTTON(gtk_button_new_with_label("Back"));
    gtk_widget_add_css_class(GTK_WIDGET(p->back_btn), "btn-action");
    gtk_widget_set_size_request(GTK_WIDGET(p->back_btn), -1, 48);
    g_signal_connect(G_OBJECT(p->back_btn), "clicked", G_CALLBACK(on_back_clicked), p);
    p->next_btn = GTK_BUTTON(gtk_button_new_with_label("Next"));
    gtk_widget_add_css_class(GTK_WIDGET(p->next_btn), "suggested-action");
    gtk_widget_add_css_class(GTK_WIDGET(p->next_btn), "btn-action");
    gtk_widget_set_size_request(GTK_WIDGET(p->next_btn), -1, 48);
    gtk_widget_set_hexpand(GTK_WIDGET(p->next_btn), TRUE);
    g_signal_connect(G_OBJECT(p->next_btn), "clicked", G_CALLBACK(on_next_clicked), p);
    gtk_box_append(GTK_BOX(buttons), GTK_WIDGET(p->back_btn));
    gtk_box_append(GTK_BOX(buttons), GTK_WIDGET(p->next_btn));

    gtk_box_append(GTK_BOX(p->flow_box), GTK_WIDGET(p->title_lbl));
    gtk_box_append(GTK_BOX(p->flow_box), GTK_WIDGET(p->sub_lbl));
    gtk_box_append(GTK_BOX(p->flow_box), progress);
    gtk_box_append(GTK_BOX(p->flow_box), GTK_WIDGET(p->step_lbl));
    gtk_box_append(GTK_BOX(p->flow_box), GTK_WIDGET(p->stack));
    gtk_box_append(GTK_BOX(p->flow_box), p->stopped_lbl);
    gtk_box_append(GTK_BOX(p->flow_box), p->start_btn);
    gtk_box_append(GTK_BOX(p->flow_box), GTK_WIDGET(p->error_lbl));
    gtk_box_append(GTK_BOX(p->flow_box), buttons);
    GtkWidget *flow_privacy = gtk_label_new(
        "TGF talks to Telegram through TDLib, bundled in the binary. Your number and codes go straight to Telegram.");
    gtk_label_set_wrap(GTK_LABEL(flow_privacy), TRUE);
    gtk_label_set_xalign(GTK_LABEL(flow_privacy), 0);
    gtk_widget_add_css_class(flow_privacy, "muted");
    gtk_widget_add_css_class(flow_privacy, "privacy-note");
    gtk_box_append(GTK_BOX(p->flow_box), flow_privacy);

    p->session_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(p->session_box, 20);
    gtk_widget_set_margin_end(p->session_box, 20);
    gtk_widget_set_margin_top(p->session_box, 20);
    gtk_widget_set_margin_bottom(p->session_box, 20);
    GtkWidget *check = gtk_label_new("✓");
    gtk_widget_add_css_class(check, "success-mark");
    p->session_title = GTK_LABEL(gtk_label_new("Session active"));
    gtk_widget_add_css_class(GTK_WIDGET(p->session_title), "window-title");
    gtk_label_set_xalign(p->session_title, 0);
    char db_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db", db_path, sizeof db_path) != 0)
        snprintf(db_path, sizeof db_path, "tdlib_db");
    GtkWidget *db = gtk_label_new(db_path);
    gtk_label_set_ellipsize(GTK_LABEL(db), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_tooltip_text(db, db_path);
    gtk_widget_add_css_class(db, "mono");
    gtk_label_set_xalign(GTK_LABEL(db), 0);
    p->session_note = GTK_LABEL(gtk_label_new("Session saved on this machine"));
    gtk_widget_add_css_class(GTK_WIDGET(p->session_note), "muted");
    gtk_label_set_xalign(p->session_note, 0);
    GtkWidget *session_actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    p->saved_start_btn = gtk_button_new_with_label("Start bot");
    gtk_widget_add_css_class(p->saved_start_btn, "suggested-action");
    gtk_widget_add_css_class(p->saved_start_btn, "btn-full");
    gtk_widget_set_hexpand(p->saved_start_btn, TRUE);
    gtk_widget_set_size_request(p->saved_start_btn, -1, 48);
    g_signal_connect(G_OBJECT(p->saved_start_btn), "clicked", G_CALLBACK(on_start_clicked), p);
    p->open_btn = gtk_button_new_with_label("Open dashboard");
    gtk_widget_add_css_class(p->open_btn, "suggested-action");
    gtk_widget_add_css_class(p->open_btn, "btn-full");
    gtk_widget_set_hexpand(p->open_btn, TRUE);
    gtk_widget_set_size_request(p->open_btn, -1, 48);
    g_signal_connect(G_OBJECT(p->open_btn), "clicked", G_CALLBACK(on_open_clicked), p);
    p->logout_btn = gtk_button_new_with_label("Log out");
    gtk_widget_add_css_class(p->logout_btn, "destructive-action");
    gtk_widget_add_css_class(p->logout_btn, "btn-action");
    gtk_widget_set_size_request(p->logout_btn, -1, 48);
    g_signal_connect(G_OBJECT(p->logout_btn), "clicked", G_CALLBACK(on_logout_clicked), p);
    gtk_box_append(GTK_BOX(session_actions), p->saved_start_btn);
    gtk_box_append(GTK_BOX(session_actions), p->open_btn);
    gtk_box_append(GTK_BOX(session_actions), p->logout_btn);
    GtkWidget *privacy = gtk_label_new(
        "TGF talks to Telegram through TDLib, bundled in the binary. Your number and codes go straight to Telegram.");
    gtk_label_set_wrap(GTK_LABEL(privacy), TRUE);
    gtk_label_set_xalign(GTK_LABEL(privacy), 0);
    gtk_widget_add_css_class(privacy, "muted");
    gtk_widget_add_css_class(privacy, "privacy-note");
    gtk_box_append(GTK_BOX(p->session_box), check);
    gtk_box_append(GTK_BOX(p->session_box), GTK_WIDGET(p->session_title));
    gtk_box_append(GTK_BOX(p->session_box), db);
    gtk_box_append(GTK_BOX(p->session_box), GTK_WIDGET(p->session_note));
    gtk_box_append(GTK_BOX(p->session_box), session_actions);
    gtk_box_append(GTK_BOX(p->session_box), privacy);

    gtk_box_append(GTK_BOX(card), p->flow_box);
    gtk_box_append(GTK_BOX(card), p->session_box);
    gtk_box_append(GTK_BOX(p->content), card);
    signin_show_step(p, 0);
    /* GUI-178: a saved session is never shown as logged out while stopped. */
    if (!b->state.metrics.started && session_saved()) signin_show_saved(p, TRUE);
}

void gui_page_signin_event(GuiSignin *p, const tgf_event *ev) {
    const char *error = p->bridge->state.metrics.auth_error;
    if (ev->kind == TGF_EV_ERROR) {
        if (ev->scope == TGF_ERR_SCOPE_AUTH && error[0]) {
            gtk_label_set_text(p->error_lbl, error);
            gtk_editable_set_text(GTK_EDITABLE(p->field[p->step]), "");
        }
        return;
    }
    if (ev->kind != TGF_EV_AUTH_STATE) return;
    /* Auth events only arrive from a running core (GUI-175). */
    signin_show_stopped(p, FALSE);
    if (error[0] && (ev->auth == TGF_AUTH_CODE || ev->auth == TGF_AUTH_PASSWORD || ev->auth == TGF_AUTH_PHONE)) {
        gtk_label_set_text(p->error_lbl, error);
        gtk_editable_set_text(GTK_EDITABLE(p->field[p->step]), "");
        return;
    }
    switch (ev->auth) {
    case TGF_AUTH_PHONE: signin_show_step(p, 0); break;
    case TGF_AUTH_CODE: signin_show_step(p, 1); break;
    case TGF_AUTH_PASSWORD: signin_show_step(p, 2); break;
    case TGF_AUTH_READY: signin_show_saved(p, FALSE); break;
    case TGF_AUTH_CLOSING:
    case TGF_AUTH_LOGGING_OUT: signin_show_step(p, 0); break;
    case TGF_AUTH_REGISTRATION:
        gtk_label_set_text(p->sub_lbl,
            "This account is not registered on Telegram yet. Register it in an official client, then reload.");
        break;
    case TGF_AUTH_QR_CODE:
    case TGF_AUTH_OTHER_DEVICE_CONFIRMATION:
        gtk_label_set_text(p->sub_lbl,
            "Confirm this login on another signed-in device, or use the phone number below.");
        break;
    default: break;
    }
}

void gui_page_signin_set_step(GuiSignin *p, int step) {
    signin_show_step(p, step);
}

void gui_page_signin_set_mobile(GuiSignin *p, int mobile) {
    if (!p || p->mobile == mobile) return;
    p->mobile = mobile;
    if (!p->card) return;
    gtk_widget_set_size_request(p->card, mobile ? -1 : 460, -1);
    gtk_widget_set_halign(p->card, mobile ? GTK_ALIGN_FILL : GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(p->card, mobile ? 12 : 0);
    gtk_widget_set_margin_end(p->card, mobile ? 12 : 0);
    gtk_widget_set_margin_top(p->card, mobile ? 12 : 36);
    gtk_widget_set_margin_bottom(p->card, mobile ? 12 : 36);
    gtk_widget_set_valign(p->card, mobile ? GTK_ALIGN_START : GTK_ALIGN_CENTER);
    if (p->flow_box) {
        gtk_widget_set_margin_start(p->flow_box, mobile ? 12 : 20);
        gtk_widget_set_margin_end(p->flow_box, mobile ? 12 : 20);
    }
    if (p->session_box) {
        gtk_widget_set_margin_start(p->session_box, mobile ? 12 : 20);
        gtk_widget_set_margin_end(p->session_box, mobile ? 12 : 20);
    }
}
