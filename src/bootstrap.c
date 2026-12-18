#include "bootstrap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tgf_core.h"

static int read_line(const char *label, char *out, size_t n) {
    printf("%s", label);
    fflush(stdout);
    if (!fgets(out, (int)n, stdin)) return 0;
    out[strcspn(out, "\r\n")] = 0;
    return 1;
}

static int is_hex_hash(const char *s) {
    if (!s) return 0;
    size_t n = strlen(s);
    if (n != 32) return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

static int ask_api_id(int *out) {
    char buf[64];
    for (;;) {
        if (!read_line("API ID: ", buf, sizeof buf)) return 0;
        char *end = buf;
        long v = strtol(buf, &end, 10);
        while (isspace((unsigned char)*end)) end++;
        if (end != buf && *end == 0 && v > 0 && v <= 2147483647L) {
            *out = (int)v;
            return 1;
        }
        printf("Enter a positive integer.\n");
    }
}

static int ask_api_hash(char **out) {
    char buf[128];
    for (;;) {
        if (!read_line("API hash: ", buf, sizeof buf)) return 0;
        if (is_hex_hash(buf)) break;
        printf("Enter the 32-character hexadecimal API hash.\n");
    }
    *out = strdup(buf);
    return *out != NULL;
}

static int push_handle(char ***list, int *count, const char *start, size_t len) {
    char **grown = realloc(*list, (size_t)(*count + 1) * sizeof(char *));
    if (!grown) return 0;
    *list = grown;
    char *h = malloc(len + 1);
    if (!h) return 0;
    memcpy(h, start, len);
    h[len] = 0;
    (*list)[(*count)++] = h;
    return 1;
}

static int split_handles(const char *text, char ***list, int *count) {
    const char *p = text;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',') p++;
        if (p > start && !push_handle(list, count, start, (size_t)(p - start))) return 0;
    }
    return 1;
}

static int ask_sources(char ***out, int *num) {
    char buf[4096];
    for (;;) {
        if (!read_line("Source channels (comma separated): ", buf, sizeof buf)) return 0;
        char **list = NULL;
        int n = 0;
        if (!split_handles(buf, &list, &n)) return 0;
        if (n > 0) {
            *out = list;
            *num = n;
            return 1;
        }
        printf("Enter at least one channel.\n");
    }
}

static int ask_dest(char **out) {
    char buf[512];
    if (!read_line("Destination channel [@me]: ", buf, sizeof buf)) return 0;
    *out = strdup(*buf ? buf : "@me");
    return *out != NULL;
}

static void free_cfg(tgf_config *cfg) {
    free(cfg->api_hash);
    free(cfg->dest_channel);
    for (int i = 0; i < cfg->num_sources; i++) free(cfg->source_channels[i]);
    free(cfg->source_channels);
    memset(cfg, 0, sizeof(*cfg));
}

static int write_template(const char *cfg_path) {
    if (tgf_config_write_template(cfg_path) != TGF_OK) {
        fprintf(stderr, "Cannot open %s\n", cfg_path);
        return 0;
    }
    fprintf(stderr, "Created %s with placeholder values; edit it and re-run.\n", cfg_path);
    return 0;
}

int bootstrap_config(const char *cfg_path) {
    if (!cfg_path) return 0;
    if (!isatty(STDIN_FILENO)) return write_template(cfg_path);

    tgf_config cfg;
    memset(&cfg, 0, sizeof cfg);
    if (!ask_api_id(&cfg.api_id) || !ask_api_hash(&cfg.api_hash) ||
        !ask_sources(&cfg.source_channels, &cfg.num_sources) ||
        !ask_dest(&cfg.dest_channel)) {
        free_cfg(&cfg);
        return write_template(cfg_path);
    }
    cfg.history_file = "history.txt";
    cfg.forward_delay_sec = 1;
    cfg.history_window_hours = 24;
    cfg.sequence_direction = 0;
    tgf_status st = tgf_config_save(cfg_path, &cfg);
    free_cfg(&cfg);
    if (st != TGF_OK) {
        fprintf(stderr, "Cannot open %s\n", cfg_path);
        return 0;
    }
    printf("✓ Wrote %s\n", cfg_path);
    return 1;
}
