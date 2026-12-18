#include "nob.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>
#include "tgf.h"
#include "tgf_core.h"
#include "bootstrap.h"
#include "paths.h"

static tgf_ctx *g_ctx = NULL;
static volatile sig_atomic_t g_stop = 0;
static int g_exit = 0;
static int pending_auth = -1; /* -1 = none, 0 = phone, 1 = code, 2 = password */
static char pending_auth_buf[128];
static void sig_handler(int sig) {
    (void)sig;
    g_stop = 1;
}

static int try_submit_pending_auth(tgf_ctx *ctx) {
    if (pending_auth < 0) return 0;
    fd_set rfds;
    struct timeval tv;
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv) <= 0 ||
        !FD_ISSET(STDIN_FILENO, &rfds))
        return 0;
    const char *label;
    switch (pending_auth) {
    case 0: label = "Phone (+xxx): "; break;
    case 1: label = "Code: "; break;
    case 2: label = "2FA password: "; break;
    default: label = ""; break;
    }
    printf("%s", label);
    fflush(stdout);
    if (fgets(pending_auth_buf, sizeof(pending_auth_buf), stdin)) {
        pending_auth_buf[strcspn(pending_auth_buf, "\r\n")] = 0;
        switch (pending_auth) {
        case 0: tgf_submit_phone(ctx, pending_auth_buf); break;
        case 1: tgf_submit_code(ctx, pending_auth_buf); break;
        case 2: tgf_submit_password(ctx, pending_auth_buf); break;
        }
        memset(pending_auth_buf, 0, sizeof(pending_auth_buf));
    }
    pending_auth = -1;
    return 1;
}

static int acquire_instance_lock(void) {
    char db_dir[TGF_PATH_MAX];
    char lock_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db", db_dir, sizeof db_dir) != 0 ||
        paths_state_file("tdlib_db/tgf.lock", lock_path, sizeof lock_path) != 0)
        return 1;
    mkdir(db_dir, 0700);
    FILE *f = fopen(lock_path, "r");
    if (f) {
        long pid = 0;
        if (fscanf(f, "%ld", &pid) == 1 && pid > 0) {
            if (kill((pid_t)pid, 0) == 0) {
                fprintf(stderr, "ERROR: instance lock held by PID %ld on tdlib_db/\n", pid);
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }
    f = fopen(lock_path, "w");
    if (!f) return 1;
    fprintf(f, "%d\n", (int)getpid());
    fclose(f);
    return 0;
}

static void release_instance_lock(void) {
    char lock_path[TGF_PATH_MAX];
    if (paths_state_file("tdlib_db/tgf.lock", lock_path, sizeof lock_path) == 0)
        remove(lock_path);
}

int main(int argc, char *argv[]) {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "-d") != 0)) {
        fprintf(stderr, "Usage: %s [-d]\n", argv[0]);
        return 1;
    }
    bool debug = (argc == 2 && strcmp(argv[1], "-d") == 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    tgf_config cfg;
    char cfg_path[TGF_PATH_MAX];
    if (paths_config_file(cfg_path, sizeof cfg_path) != 0) {
        fprintf(stderr, "Cannot resolve config path\n");
        return 1;
    }
    if (access(cfg_path, F_OK) != 0 && !bootstrap_config(cfg_path)) return 1;
    if (tgf_config_load(cfg_path, &cfg) != TGF_OK) {
        const char *err = tgf_config_error();
        fprintf(stderr, "%s\n", err ? err : "Cannot load config");
        return 1;
    }
    if (cfg.num_sources == 0) {
        fprintf(stderr, "ERROR: No source channels configured\n");
        tgf_config_free(&cfg);
        return 1;
    }
    char *dest = strdup(cfg.dest_channel ? cfg.dest_channel : "");
    int delay = cfg.forward_delay_sec;

    tgf_ctx *ctx = tgf_create(&cfg, &transport_tdlib);
    tgf_config_free(&cfg);
    if (!ctx) {
        free(dest);
        return 1;
    }
    g_ctx = ctx;
    if (acquire_instance_lock() != 0) {
        tgf_destroy(ctx);
        free(dest);
        return 1;
    }
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = sig_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0; /* no SA_RESTART: keep fgets/syscalls interruptible */
        sigaction(SIGINT, &sa, NULL);
        sigaction(SIGTERM, &sa, NULL);
    }
    if (tgf_start(ctx) != TGF_OK) {
        release_instance_lock();
        tgf_destroy(ctx);
        free(dest);
        return 1;
    }

    bool dash_begun = false;
    char fatal_msg[256] = "";
    char last_log[256] = "";
    tgf_event ev;
    while (!g_stop) {
        try_submit_pending_auth(ctx);
        bool got = false;
        while (tgf_next_event(ctx, &ev)) {
            got = true;
            switch (ev.kind) {
            case TGF_EV_AUTH_STATE:
                if (ev.auth == TGF_AUTH_PHONE) {
                    printf("Phone (+xxx): ");
                    fflush(stdout);
                    pending_auth = 0;
                } else if (ev.auth == TGF_AUTH_CODE) {
                    printf("Code: ");
                    fflush(stdout);
                    pending_auth = 1;
                } else if (ev.auth == TGF_AUTH_PASSWORD) {
                    printf("2FA password: ");
                    fflush(stdout);
                    pending_auth = 2;
                } else if (ev.auth == TGF_AUTH_READY) {
                    printf("\nAuthorized!\n");
                }
                break;
            case TGF_EV_PIPELINE_STATE:
                if (ev.pipe == TGF_PIPE_RUNNING && !debug && !dash_begun) {
                    ui_dashboard_begin(dest, delay);
                    dash_begun = true;
                }
                break;
            case TGF_EV_FORWARDED:
                if (debug)
                    printf(" FORWARDED from %s -> %s\n", ev.source ? ev.source : "?",
                           ev.dest ? ev.dest : "?");
                break;
            case TGF_EV_LOG:
                if (ev.text) {
                    snprintf(last_log, sizeof(last_log), "%s", ev.text);
                    if (debug || !dash_begun) fprintf(stderr, "%s\n", ev.text);
                }
                break;
            case TGF_EV_ERROR:
                if (ev.text) snprintf(fatal_msg, sizeof(fatal_msg), "%s", ev.text);
                g_exit = 1;
                g_stop = 1;
                break;
            default:
                break;
            }
            if (!debug && (dash_begun || ev.kind == TGF_EV_SOURCE_STATE)) ui_dashboard_event(&ev);
            tgf_event_free(&ev);
        }
        if (!debug && dash_begun) ui_dashboard_draw();
        if (!got) usleep(20000);
    }

    if (!debug && dash_begun) ui_dashboard_end();
    if (fatal_msg[0] && (debug || strcmp(fatal_msg, last_log) != 0))
        fprintf(stderr, "%s\n", fatal_msg);
    release_instance_lock();
    tgf_stop(ctx);
    tgf_destroy(ctx);
    free(dest);
    return g_exit;
}
