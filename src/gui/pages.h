#ifndef TGF_GUI_PAGES_H
#define TGF_GUI_PAGES_H

#include "gui.h"

typedef void (*GuiOpenSourcesFn)(const char *handle, gpointer user_data);

typedef struct {
    GuiBridge *bridge;
    GtkWidget *content;
    GtkButton *pause_btn;
    GtkLabel *status_lbl;
    GtkLabel *sources_lbl;
    GtkLabel *dest_lbl;
    GtkLabel *fwd_lbl;
    GtkLabel *queued_lbl;
    GtkLabel *queued_title;
    GtkLabel *skipped_lbl;
    GtkLabel *next_lbl;
    GtkListBox *source_list;
    GtkListBox *queue_list;
    GtkLabel *order_lbl;
    GtkToggleButton *filter_btn[4];
    GuiOpenSourcesFn on_open_sources;
    gpointer on_open_data;
    GtkGrid *metric_grid;
    GtkWidget *metrics[4];
    GtkWidget *header;
    GtkWidget *title_lbl;
    GtkWidget *dest_widget;
    GtkWidget *body;
    GtkWidget *src_head;
    GtkWidget *col_status_head;
    GtkWidget *col_backfill;
    GtkWidget *col_last;
    GtkWidget *src_sc;
    GtkWidget *log_sc;
    GtkWidget *log_box;
    GtkWidget *log_head;
    GtkListBox *log_list;
    GtkWidget *log_empty;
    GtkLabel *log_empty_title;
    GtkLabel *log_empty_hint;
    GtkWidget *filter_wrap;
    GtkWidget *filter_group;
    GtkWidget *work;
    GtkWidget *left_col;
    GtkWidget *right_col;
    int metric_cols;
    int columns;
    int two_col;
    int filter;
    int log_filter;
    int log_rendered;
    int log_rows;
    int paused;
    int mobile;
    int compact;
    int prev_source_count;
    int prev_queue_len;
} GuiDashboard;

void gui_page_dashboard_init(GuiDashboard *p, GuiBridge *b);
void gui_page_dashboard_event(GuiDashboard *p, const tgf_event *ev);
void gui_page_dashboard_reflow(GuiDashboard *p, int cols);
void gui_page_dashboard_set_mobile(GuiDashboard *p, int mobile);
void gui_page_dashboard_set_compact(GuiDashboard *p, int compact);
/* The shell decides the two-column work area (GUI-167/169); the page never
 * measures its own width. */
void gui_page_dashboard_set_two_col(GuiDashboard *p, int two_col);
void gui_page_dashboard_set_paused(GuiDashboard *p, int paused);

/* The single breakpoint table (GUI-169): one computation from the surface
 * width that the shell and the first-run setup window both use. */
enum {
    GUI_LAYOUT_MOBILE = 0, /* below 600 px: bottom bar, stacked pages */
    GUI_LAYOUT_RAIL,       /* 600..899 px: 64 px icon rail */
    GUI_LAYOUT_WIDE        /* 900 px and above: full sidebar */
};

typedef struct {
    int mode;                  /* GUI_LAYOUT_* */
    int sidebar_width;         /* 0, 64 or 232 */
    int metric_cols;           /* 1, 2 or 4 stat cards per row */
    int settings_side_by_side; /* form beside the config preview */
    int work_two_col;          /* Dashboard work area in two columns */
} GuiLayout;

void gui_layout_compute(GuiLayout *out, int window_width);

typedef struct {
    GuiBridge *bridge;
    GtkWidget *content;
    GtkWidget *header;
    GtkWidget *header_sub;
    GtkWidget *header_note;
    GtkWidget *body;
    GtkWidget *dest;
    GtkWidget *dest_label_col;
    GtkWidget *dest_desc;
    GtkWidget *dest_hint;
    GtkWidget *table;
    GtkWidget *table_head;
    GtkWidget *table_heading;
    GtkWidget *cols;
    GtkWidget *forwarded_head;
    GtkWidget *status_head;
    GtkWidget *toggle_head;
    GtkWidget *list_sc;
    GtkWidget *detail;
    GtkWidget *back_btn;
    GtkLabel *dest_lbl;
    GtkEntry *add_entry;
    GtkLabel *add_error;
    GtkListBox *source_list;
    GtkLabel *sel_handle;
    GtkLabel *sel_state;
    GtkLabel *sel_last;
    GtkLabel *sel_fwd;
    GtkLabel *sel_skip;
    GtkLabel *sel_backfill;
    GtkLabel *sel_window;
    GtkLabel *sel_activity;
    GtkLabel *sel_note;
    GtkWidget *rescan_btn;
    GtkWidget *remove_btn;
    char handles[64][256];
    int n_handles;
    char pending_handle[256];
    char pending_add[256];
    char selected[256];
    int mobile;
    int compact;
    int in_detail;
    int suppress_detail;
    gint64 detail_since;
} GuiSources;

void gui_page_sources_init(GuiSources *p, GuiBridge *b);
void gui_page_sources_event(GuiSources *p, const tgf_event *ev);
void gui_page_sources_select(GuiSources *p, const char *handle);
void gui_page_sources_set_mobile(GuiSources *p, int mobile);
void gui_page_sources_set_compact(GuiSources *p, int compact);
/* Disconnect the list handler before window teardown (GUI-073). */
void gui_page_sources_shutdown(GuiSources *p);

typedef struct {
    GuiBridge *bridge;
    GtkWidget *content;
    tgf_config cfg;
    GtkWidget *header;
    GtkWidget *header_sub;
    GtkWidget *rows[8];
    GtkWidget *actions;
    GtkWidget *seq_row;
    int row_count;
    int mobile;
    GtkEntry *api_id_entry;
    GtkEntry *api_hash_entry;
    GtkWidget *delay_box;
    GtkWidget *delay_minus;
    GtkWidget *delay_plus;
    GtkLabel *delay_value;
    GtkSwitch *seq_switch;
    GtkToggleButton *order_btn[2];
    GtkToggleButton *window_btn[4];
    GtkWidget *preview_sc;
    GtkWidget *preview;
    GtkLabel *preview_lbl;
    GtkLabel *error_lbl;
    GtkWidget *layout;
    int delay;
    int window_hours;
} GuiSettings;

void gui_page_settings_init(GuiSettings *p, GuiBridge *b);
void gui_page_settings_event(GuiSettings *p, const tgf_event *ev);
void gui_page_settings_set_mobile(GuiSettings *p, int mobile);

typedef struct {
    GuiBridge *bridge;
    GtkWidget *content;
    GtkWidget *card;
    GtkWidget *flow_box;
    GtkWidget *session_box;
    GtkStack *stack;
    GtkWidget *pages[3];
    GtkWidget *segment[3];
    GtkLabel *title_lbl;
    GtkLabel *sub_lbl;
    GtkLabel *step_lbl;
    GtkWidget *field[3];
    GtkLabel *error_lbl;
    GtkWidget *stopped_lbl; /* GUI-175: shown while the pipeline is stopped */
    GtkWidget *start_btn;   /* GUI-175: starts the pipeline from the wizard */
    GtkLabel *session_title; /* GUI-178: "Session saved" while stopped */
    GtkLabel *session_note;
    GtkWidget *saved_start_btn; /* GUI-178: start CTA on the saved-session card */
    GtkButton *back_btn;
    GtkButton *next_btn;
    GtkWidget *open_btn;
    GtkWidget *logout_btn;
    int step;
    int mobile;
} GuiSignin;

void gui_page_signin_init(GuiSignin *p, GuiBridge *b);
void gui_page_signin_event(GuiSignin *p, const tgf_event *ev);
void gui_page_signin_set_step(GuiSignin *p, int step);
void gui_page_signin_set_mobile(GuiSignin *p, int mobile);
void gui_page_signin_set_stopped(GuiSignin *p, int stopped);

/* Palette and widget rules for every surface (09 §10). The provider is loaded
 * with the token set matching `dark` (GUI-172). */
void gui_theme_load(GtkCssProvider *provider, gboolean dark);

/* First-run setup window (09 §5.0): writes config.json, then calls on_saved. */
GtkWidget *gui_setup_new(GtkApplication *app, const char *cfg_path,
                         void (*on_saved)(gpointer user_data), gpointer user_data);

#endif
