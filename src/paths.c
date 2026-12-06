#include "paths.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define PATH_SEP '\\'
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define PATH_SEP '/'
#define make_dir(p) mkdir((p), 0700)
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define APP_DIR "tgf"

static const char *env_nonempty(const char *name) {
    const char *v = getenv(name);
    return v && *v ? v : NULL;
}

static int set_path(char *out, size_t n, const char *value) {
    if (!out || n == 0 || !value) return -1;
    int k = snprintf(out, n, "%s", value);
    return k > 0 && (size_t)k < n ? 0 : -1;
}

static int join(char *out, size_t n, const char *dir, const char *name) {
    if (!out || n == 0 || !dir || !name) return -1;
    int k = snprintf(out, n, "%s%c%s", dir, PATH_SEP, name);
    return k > 0 && (size_t)k < n ? 0 : -1;
}

static void parent_of(const char *path, char *out, size_t n) {
    if (!path || !out || n == 0) return;
    snprintf(out, n, "%s", path);
    char *slash = strrchr(out, '/');
#ifdef _WIN32
    char *back = strrchr(out, '\\');
    if (!slash || (back && back > slash)) slash = back;
#endif
    if (!slash) {
        snprintf(out, n, ".");
        return;
    }
    if (slash == out) {
        out[1] = 0;
        return;
    }
    *slash = 0;
}

static int config_dir(char *out, size_t n) {
#ifdef _WIN32
    const char *base = env_nonempty("APPDATA");
    if (!base) return -1;
    return join(out, n, base, APP_DIR);
#else
    const char *xdg = env_nonempty("XDG_CONFIG_HOME");
    if (xdg) return join(out, n, xdg, APP_DIR);
    const char *home = env_nonempty("HOME");
    if (!home) return -1;
    char tmp[PATH_MAX];
    if (join(tmp, sizeof tmp, home, ".config") != 0) return -1;
    return join(out, n, tmp, APP_DIR);
#endif
}

static int paths_is_absolute(const char *path) {
    if (!path || !*path) return 0;
#ifdef _WIN32
    if (isalpha((unsigned char)path[0]) && path[1] == ':') return 1;
    if (path[0] == '\\' || path[0] == '/') return 1;
    return 0;
#else
    return path[0] == '/';
#endif
}

static int paths_ensure_dir(const char *path) {
    if (!path || !*path) return -1;
    size_t len = strlen(path);
    if (len >= PATH_MAX) return -1;
    char buf[PATH_MAX];
    memcpy(buf, path, len + 1);
    while (len > 1 && (buf[len - 1] == '/' || buf[len - 1] == '\\')) buf[--len] = 0;

    char *start = buf;
#ifdef _WIN32
    if (isalpha((unsigned char)buf[0]) && buf[1] == ':') start = buf + 2;
#endif
    for (char *p = start + (*start ? 1 : 0); *p; p++) {
        if (*p != '/' && *p != '\\') continue;
        char sep = *p;
        *p = 0;
        if (buf[0] && make_dir(buf) != 0 && errno != EEXIST) return -1;
        *p = sep;
    }
    if (make_dir(buf) != 0 && errno != EEXIST) return -1;
    return 0;
}

int paths_state_dir(char *out, size_t n) {
    if (!out || n == 0) return -1;
    const char *override = env_nonempty("TGF_STATE_DIR");
    if (override) return set_path(out, n, override);
#ifdef _WIN32
    const char *local = env_nonempty("LOCALAPPDATA");
    if (!local) return -1;
    return join(out, n, local, APP_DIR);
#else
    const char *xdg = env_nonempty("XDG_STATE_HOME");
    if (xdg) return join(out, n, xdg, APP_DIR);
    const char *home = env_nonempty("HOME");
    if (!home) return -1;
    char tmp[PATH_MAX];
    char local[PATH_MAX];
    if (join(tmp, sizeof tmp, home, ".local") != 0) return -1;
    if (join(local, sizeof local, tmp, "state") != 0) return -1;
    return join(out, n, local, APP_DIR);
#endif
}

int paths_config_file(char *out, size_t n) {
    if (!out || n == 0) return -1;
    const char *override = env_nonempty("TGF_CONFIG_PATH");
    if (override) {
        if (set_path(out, n, override) != 0) return -1;
    } else {
        char dir[PATH_MAX];
        if (config_dir(dir, sizeof dir) != 0) return -1;
        if (join(out, n, dir, "config.json") != 0) return -1;
    }
    char parent[PATH_MAX];
    parent_of(out, parent, sizeof parent);
    paths_ensure_dir(parent);
    return 0;
}

int paths_state_file(const char *name, char *out, size_t n) {
    if (!name || !out || n == 0) return -1;
    if (paths_is_absolute(name)) return set_path(out, n, name);
    char dir[PATH_MAX];
    if (paths_state_dir(dir, sizeof dir) != 0) return -1;
    if (join(out, n, dir, name) != 0) return -1;
    paths_ensure_dir(dir);
    return 0;
}
