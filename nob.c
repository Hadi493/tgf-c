#define NOB_IMPLEMENTATION
#include "nob.h"

#define TD_SOURCE "lib/td"
#define TD_BUILD  "lib/td/build"
#define TEST_BIN  "tests/tgf_tests"

static void clean(void)
{
    nob_log(NOB_INFO, "Cleaning...");
#ifdef _WIN32
    Cmd rm = {0};
    cmd_append(&rm, "rmdir", "/s", "/q", TD_BUILD);
    cmd_run(&rm);
    rm.count = 0;
    cmd_append(&rm, "del", "/f", "TGF.exe", "tgf.exe", "nob.old");
    cmd_run(&rm);
#else
    Cmd rm = {0};
    cmd_append(&rm, "rm", "-rf", TD_BUILD, "TGF", "TGF-gui", TEST_BIN, "tests/TGF_e2e", "tests/TGF_e2e_tsan", "tests/TGF_core", "tgf", "tgf-gui", "tests/tgf_tests", "tests/tgf_e2e", "tests/tgf_e2e_tsan", "tests/tgf_core", "nob.old");
    cmd_run(&rm);
#endif
}

static int check_system_td(void)
{
    return nob_file_exists("/usr/lib/libtdjson.so") ||
           nob_file_exists("/usr/local/lib/libtdjson.so") ||
           nob_file_exists("/usr/lib/x86_64-linux-gnu/libtdjson.so") ||
           nob_file_exists("tdjson.dll") ||
           nob_file_exists("tdjson.lib");
}

static int ensure_td_source(void)
{
    if (nob_file_exists(TD_SOURCE "/CMakeLists.txt")) return 1;

    if (nob_file_exists(TD_SOURCE)) {
        nob_log(NOB_INFO, "Initializing TDLib submodule...");
        Cmd init = {0};
        cmd_append(&init, "git", "submodule", "update", "--init", "--depth", "1", TD_SOURCE);
        return cmd_run(&init);
    }

    nob_log(NOB_INFO, "Downloading TDLib source to " TD_SOURCE " ...");
    Cmd clone = {0};
    cmd_append(&clone, "git", "clone", "--depth", "1",
               "https://github.com/tdlib/td.git", TD_SOURCE);
    return cmd_run(&clone);
}

static int cmake_available(void)
{
    Cmd c = {0};
    cmd_append(&c, "cmake", "--version");
#ifdef _WIN32
    return cmd_run(&c, .stdout_path = "nul", .stderr_path = "nul");
#else
    return cmd_run(&c, .stdout_path = "/dev/null", .stderr_path = "/dev/null");
#endif
}

static int build_td(void)
{
    nob_log(NOB_INFO, "Building TDLib from " TD_SOURCE " ...");
    if (!cmake_available()) {
        nob_log(NOB_ERROR, "cmake is required to build TDLib from source");
        return 0;
    }
    Cmd b = {0};
    cmd_append(&b, "cmake", "-B", TD_BUILD, "-S", TD_SOURCE,
               "-DCMAKE_BUILD_TYPE=Release");
    if (!cmd_run(&b)) return 0;
    b.count = 0;
    cmd_append(&b, "cmake", "--build", TD_BUILD, "--target", "tdjson", "--parallel", "4");
    return cmd_run(&b);
}

static int td_already_built(void)
{
    return nob_file_exists(TD_BUILD "/libtdjson.so") ||
           nob_file_exists(TD_BUILD "/libtdjson.a")  ||
           nob_file_exists(TD_BUILD "/tdjson.dll");
}

static int run_tests(void)
{
    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);
    cmd_append(&cmd, "-g", "-O1", "-fno-omit-frame-pointer");
    cmd_append(&cmd, "-fsanitize=address,undefined");
    cmd_append(&cmd, "-I.", "-Isrc", "-Icore", "-pthread");
    nob_cc_output(&cmd, TEST_BIN);
    cmd_append(&cmd, "tests/test_main.c", "src/tracker.c", "src/history.c", "src/forward.c",
               "src/config.c", "src/paths.c", "src/resolve.c", "src/poll.c", "cJSON.c");

    if (!cmd_run(&cmd)) return 0;

    cmd.count = 0;
    cmd_append(&cmd, TEST_BIN);
    return cmd_run(&cmd);
}

static int run_e2e(void)
{
    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);
    cmd_append(&cmd, "-g", "-O1", "-fno-omit-frame-pointer");
    cmd_append(&cmd, "-fsanitize=address,undefined");
    cmd_append(&cmd, "-DTGF_NOGUI");
    cmd_append(&cmd, "-I.", "-Isrc", "-Itests");
    nob_cc_output(&cmd, "tests/tgf_e2e");
    cmd_append(&cmd, "tests/test_e2e.c", "tests/transport_fake.c", "src/loop.c", "src/transport.c",
               "src/auth.c", "src/resolve.c", "src/poll.c", "src/tracker.c", "src/history.c",
               "src/forward.c", "src/config.c", "src/paths.c", "cJSON.c");

    if (!cmd_run(&cmd)) return 0;

    cmd.count = 0;
    cmd_append(&cmd, "tests/tgf_e2e");
    return cmd_run(&cmd);
}

static int run_core(void)
{
    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);
    cmd_append(&cmd, "-g", "-O1", "-fno-omit-frame-pointer");
    cmd_append(&cmd, "-fsanitize=address,undefined");
    cmd_append(&cmd, "-DTGF_NOGUI");
    cmd_append(&cmd, "-pthread");
    cmd_append(&cmd, "-I.", "-Isrc", "-Icore", "-Itests");
    nob_cc_output(&cmd, "tests/tgf_core");
    cmd_append(&cmd, "tests/test_core.c", "tests/transport_fake.c", "src/core.c", "src/core_cmd.c", "src/core_config.c", "src/loop.c",
               "src/transport.c", "src/auth.c", "src/resolve.c", "src/poll.c", "src/tracker.c",
               "src/history.c", "src/forward.c", "src/config.c", "src/paths.c", "src/ui.c", "cJSON.c");

    if (!cmd_run(&cmd)) return 0;

    cmd.count = 0;
    cmd_append(&cmd, "tests/tgf_core");
    return cmd_run(&cmd);
}

static int run_tsan(void)
{
    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);
    cmd_append(&cmd, "-g", "-O1", "-fno-omit-frame-pointer");
    cmd_append(&cmd, "-fsanitize=thread");
    cmd_append(&cmd, "-DTGF_NOGUI");
    cmd_append(&cmd, "-I.", "-Isrc", "-Itests");
    nob_cc_output(&cmd, "tests/tgf_e2e_tsan");
    cmd_append(&cmd, "tests/test_e2e.c", "tests/transport_fake.c", "src/loop.c", "src/transport.c",
               "src/auth.c", "src/resolve.c", "src/poll.c", "src/tracker.c", "src/history.c",
               "src/forward.c", "src/config.c", "src/paths.c", "cJSON.c");

    if (!cmd_run(&cmd)) return 0;

    cmd.count = 0;
    cmd_append(&cmd, "tests/tgf_e2e_tsan");
    return cmd_run(&cmd);
}

static int run_sanitize(void)
{
    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);
    cmd_append(&cmd, "-g", "-O1", "-fno-omit-frame-pointer");
    cmd_append(&cmd, "-fsanitize=address,undefined");
    cmd_append(&cmd, "-I.", "-Isrc", "-Icore", "-pthread");

#ifdef _WIN32
    cmd_append(&cmd, "-DTGF_NOGUI");

    if (!nob_file_exists("tdjson.dll") && !nob_file_exists("tdjson.lib")) {
        if (!td_already_built()) {
            if (!ensure_td_source()) return 1;
            if (!build_td()) return 1;
        }
        cmd_append(&cmd, "-I" TD_SOURCE);
        cmd_append(&cmd, "-I" TD_BUILD);
        cmd_append(&cmd, "-L" TD_BUILD);
        cmd_append(&cmd, "-ltdjson");
    } else {
        cmd_append(&cmd, "-ltdjson");
    }
#else
    if (!check_system_td()) {
        if (!td_already_built()) {
            if (!ensure_td_source()) return 1;
            if (!build_td()) return 1;
        }
        cmd_append(&cmd, "-I" TD_SOURCE);
        cmd_append(&cmd, "-I" TD_BUILD);
        cmd_append(&cmd, "-L" TD_BUILD);
        cmd_append(&cmd, "-ltdjson");
        cmd_append(&cmd, "-Wl,-rpath,$ORIGIN/" TD_BUILD);
    } else {
        cmd_append(&cmd, "-ltdjson");
    }
    cmd_append(&cmd, "-lncurses");
#endif

    cmd_append(&cmd, "-I.", "-Isrc", "-Icore", "-pthread");
    cmd_append(&cmd, "cJSON.c");
    nob_cc_output(&cmd, "tgf");
    cmd_append(&cmd, "src/tracker.c");
    cmd_append(&cmd, "src/history.c");
    cmd_append(&cmd, "src/forward.c");
    cmd_append(&cmd, "src/config.c");
    cmd_append(&cmd, "src/paths.c");
    cmd_append(&cmd, "src/main.c");
    cmd_append(&cmd, "src/bootstrap.c");
    cmd_append(&cmd, "src/core.c");
    cmd_append(&cmd, "src/core_cmd.c");
    cmd_append(&cmd, "src/core_config.c");
    cmd_append(&cmd, "src/loop.c");
    cmd_append(&cmd, "src/auth.c");
    cmd_append(&cmd, "src/resolve.c");
    cmd_append(&cmd, "src/poll.c");
    cmd_append(&cmd, "src/transport.c");
    cmd_append(&cmd, "src/transport_tdlib.c");
    cmd_append(&cmd, "src/ui.c");

    return cmd_run(&cmd);
}

static int build_libtgf(void)
{
    Cmd m = {0};
    cmd_append(&m, "mkdir", "-p", "build/core");
    if (!cmd_run(&m)) return 0;
    nob_log(NOB_INFO, "Building libtgf.a ...");
    const char *srcs[] = {"cJSON.c", "src/tracker.c", "src/history.c", "src/forward.c",
        "src/config.c", "src/paths.c", "src/resolve.c", "src/poll.c", "src/loop.c", "src/transport.c",
        "src/transport_tdlib.c", "src/auth.c", "src/core.c", "src/core_cmd.c", "src/core_config.c"};
    int n = (int)(sizeof(srcs) / sizeof(srcs[0]));
    char objs[8192]; objs[0] = 0;
    for (int i = 0; i < n; i++) {
        Cmd c = {0};
        nob_cc(&c);
        nob_cc_flags(&c);
        cmd_append(&c, "-I.", "-Isrc", "-Icore", "-pthread", "-O2", "-c");
        if (!check_system_td()) {
            if (!td_already_built()) { if (!ensure_td_source()) return 0; if (!build_td()) return 0; }
            cmd_append(&c, "-I" TD_SOURCE, "-I" TD_BUILD);
        }
        char out[256];
        snprintf(out, sizeof(out), "build/core/%d.o", i);
        nob_cc_output(&c, out);
        cmd_append(&c, srcs[i]);
        if (!cmd_run(&c)) return 0;
        strncat(objs, out, sizeof(objs) - strlen(objs) - 1);
        strncat(objs, " ", sizeof(objs) - strlen(objs) - 1);
    }
    Cmd a = {0};
    cmd_append(&a, "ar", "rcs", "libtgf.a");
    for (char *tok = strtok(objs, " "); tok; tok = strtok(NULL, " ")) cmd_append(&a, tok);
    return cmd_run(&a);
}

static int build_gui(void) {
#ifdef _WIN32
    nob_log(NOB_ERROR, "GUI build is not supported on Windows yet");
    return 0;
#endif
    Cmd chk = {0};
    cmd_append(&chk, "pkg-config", "--exists", "gtk4", "libadwaita-1");
    if (!cmd_run(&chk, .stdout_path = "/dev/null", .stderr_path = "/dev/null")) {
        nob_log(NOB_ERROR, "gtk4 and libadwaita-1 are required for ./nob gui "
                           "(Arch packages: gtk4, libadwaita)");
        return 0;
    }
    Cmd cmd = {0};
    nob_log(NOB_INFO, "Building tgf-gui ...");
    cmd_append(&cmd, "sh", "-c",
        "cc -Wall -Wextra -O2 -Isrc -Icore -I. -pthread "
        "$(pkg-config --cflags gtk4 libadwaita-1) -o tgf-gui "
        "src/gui/main.c src/gui/bridge.c src/gui/win_main.c src/gui/page_dashboard.c src/gui/page_sources.c src/gui/page_settings.c src/gui/page_signin.c src/gui/page_setup.c src/gui/theme.c "
        "src/core.c src/core_cmd.c src/core_config.c src/loop.c src/transport.c src/transport_tdlib.c src/auth.c src/resolve.c src/poll.c src/tracker.c src/history.c src/forward.c src/config.c src/paths.c cJSON.c "
        "-Ilib/td -Ilib/td/build "
        "$(pkg-config --libs gtk4 libadwaita-1) -Llib/td/build -ltdjson -Wl,-rpath,\\$ORIGIN/lib/td/build");
    return cmd_run(&cmd);
}

int main(int argc, char **argv)
{
    GO_REBUILD_URSELF(argc, argv);

    if (argc > 1 && strcmp(argv[1], "clean") == 0) {
        clean();
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "test") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "test target is not supported on Windows yet");
        return 1;
#else
        if (!run_tests()) return 1;
        if (!run_e2e()) return 1;
        return run_core() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "e2e") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "e2e target is not supported on Windows yet");
        return 1;
#else
        return run_e2e() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "sanitize") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "sanitize target is not supported on Windows yet");
        return 1;
#else
        return run_sanitize() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "asan") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "asan target is not supported on Windows yet");
        return 1;
#else
        return run_sanitize() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "tsan") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "tsan target is not supported on Windows yet");
        return 1;
#else
        return run_tsan() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "libtgf") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "libtgf target is not supported on Windows yet");
        return 1;
#else
        return build_libtgf() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "gui") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "gui target is not supported on Windows yet");
        return 1;
#else
        return build_gui() ? 0 : 1;
#endif
    }

    if (argc > 1 && strcmp(argv[1], "run-gui") == 0) {
#ifdef _WIN32
        nob_log(NOB_ERROR, "run-gui target is not supported on Windows yet");
        return 1;
#else
        if (!build_gui()) return 1;
        Cmd run = {0};
        cmd_append(&run, "./tgf-gui");
        return cmd_run(&run) ? 0 : 1;
#endif
    }

    Cmd cmd = {0};
    nob_cc(&cmd);
    nob_cc_flags(&cmd);

#ifdef _WIN32
    cmd_append(&cmd, "-DTGF_NOGUI");

    if (!nob_file_exists("tdjson.dll") && !nob_file_exists("tdjson.lib")) {
        if (!td_already_built()) {
            if (!ensure_td_source()) return 1;
            if (!build_td()) return 1;
        }
        cmd_append(&cmd, "-I" TD_SOURCE);
        cmd_append(&cmd, "-I" TD_BUILD);
        cmd_append(&cmd, "-L" TD_BUILD);
        cmd_append(&cmd, "-ltdjson");
    } else {
        cmd_append(&cmd, "-ltdjson");
    }
#else
    if (!check_system_td()) {
        if (!td_already_built()) {
            if (!ensure_td_source()) return 1;
            if (!build_td()) return 1;
        }
        cmd_append(&cmd, "-I" TD_SOURCE);
        cmd_append(&cmd, "-I" TD_BUILD);
        cmd_append(&cmd, "-L" TD_BUILD);
        cmd_append(&cmd, "-ltdjson");
        cmd_append(&cmd, "-Wl,-rpath,$ORIGIN/" TD_BUILD);
    } else {
        cmd_append(&cmd, "-ltdjson");
    }
    cmd_append(&cmd, "-lncurses");
#endif

    if (!build_libtgf()) return 1;
    cmd_append(&cmd, "-I.", "-Isrc", "-Icore", "-pthread");
    cmd_append(&cmd, "-O3");
    nob_cc_output(&cmd, "tgf");
    cmd_append(&cmd, "src/main.c", "src/ui.c", "src/bootstrap.c", "libtgf.a");
    /* Keep static archive dependencies after the archive for linkers using --as-needed. */
    cmd_append(&cmd, "-ltdjson", "-lncurses");

    if (!cmd_run(&cmd)) return 1;
    return 0;
}
