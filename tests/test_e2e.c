#include "tgf.h"
#include "config.h"
#include "loop.h"
#include "transport_fake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static Runtime rt;
static int checks = 0, failures = 0;

#define CHECK_LL(actual, expected) do { \
    long long a_ = (long long)(actual), e_ = (long long)(expected); \
    checks++; \
    if (a_ != e_) { failures++; fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #actual, a_, e_); } \
} while (0)

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

#define CHECK_STR_CONTAINS(haystack, needle) do { \
    checks++; \
    if (!strstr((haystack), (needle))) { \
        failures++; fprintf(stderr, "FAIL %s:%d: \"%s\" does not contain \"%s\"\n", \
                __FILE__, __LINE__, (haystack), (needle)); \
    } \
} while (0)

void ui_status(const char *msg) { snprintf(rt.status_msg, sizeof(rt.status_msg), "%s", msg); }
void ui_oom(const char *msg) { ui_status(msg); }
void ui_forwarded(const char *s, const char *d) { (void)s; (void)d; }

/* Captures events the core emits so tests can assert on them (10 §5). */
static struct { int kind; int scope; int auth; int code; char text[192]; } ev_log[16];
static int ev_n;
static void capture_emit(Runtime *r, const tgf_event *ev) {
    (void)r;
    if (ev_n >= 16) return;
    ev_log[ev_n].kind = ev->kind;
    ev_log[ev_n].scope = ev->scope;
    ev_log[ev_n].auth = ev->auth;
    ev_log[ev_n].code = ev->code;
    snprintf(ev_log[ev_n].text, sizeof ev_log[ev_n].text, "%s", ev->text ? ev->text : "");
    ev_n++;
}

static cJSON *msg_obj(long long id, long long date, long long album, long long reply, long long chat) {
    cJSON *m = cJSON_CreateObject();
    cJSON_AddNumberToObject(m, "id", (double)id);
    cJSON_AddNumberToObject(m, "date", (double)date);
    cJSON_AddNumberToObject(m, "chat_id", (double)chat);
    if (album) cJSON_AddNumberToObject(m, "media_album_id", (double)album);
    if (reply) { cJSON *r = cJSON_CreateObject(); cJSON_AddNumberToObject(r, "message_id", (double)reply); cJSON_AddItemToObject(m, "reply_to", r); }
    return m;
}

static void push_history(long long src, cJSON *arr) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddItemToObject(r, "messages", arr);
    cJSON_AddStringToObject(r, "@type", "messages");
    char ex[64]; snprintf(ex, sizeof(ex), "history_%lld", src);
    cJSON_AddStringToObject(r, "@extra", ex);
    char *s = cJSON_PrintUnformatted(r); fake_push(s); free(s); cJSON_Delete(r);
}

static void push_auth_state(const char *state_type) {
    cJSON *inner = cJSON_CreateObject();
    cJSON_AddStringToObject(inner, "@type", state_type);
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "@type", "updateAuthorizationState");
    cJSON_AddItemToObject(r, "authorization_state", inner);
    char *s = cJSON_PrintUnformatted(r); fake_push(s); free(s); cJSON_Delete(r);
}

static void push_ok(const char *extra) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "@type", "ok");
    cJSON_AddStringToObject(r, "@extra", extra);
    char *s = cJSON_PrintUnformatted(r); fake_push(s); free(s); cJSON_Delete(r);
}

static void push_error(const char *extra, int code, const char *message) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "@type", "error");
    cJSON_AddStringToObject(r, "@extra", extra);
    cJSON_AddNumberToObject(r, "code", (double)code);
    if (message) cJSON_AddStringToObject(r, "message", message);
    char *s = cJSON_PrintUnformatted(r); fake_push(s); free(s); cJSON_Delete(r);
}

static void reset_state(void) {
    if (rt.history.set) for (int i = 0; i < rt.history.set_size; i++) free(rt.history.set[i]);
    free(rt.history.set); free(rt.history.time);
    rt.history.set = NULL; rt.history.time = NULL; rt.history.set_size = 0; rt.history.count = 0;
    for (int i = 0; i < rt.tracker.count; i++) free(rt.tracker.entries[i].pending);
    memset(rt.tracker.entries, 0, sizeof(rt.tracker.entries)); rt.tracker.count = 0;
    for (int i = 0; i < rt.fwd_queue_count; i++) { int idx = (rt.fwd_queue_head + i) % rt.fwd_queue_cap; free(rt.fwd_queue[idx].ids); }
    free(rt.fwd_queue); rt.fwd_queue = NULL; rt.fwd_queue_count = rt.fwd_queue_cap = rt.fwd_queue_head = 0;
    rt.fwd_last_time = 0; free(rt.fwd_inflight.ids); rt.fwd_inflight.ids = NULL; rt.fwd_inflight.retries = 0;
    rt.fwd_inflight_active = false; rt.fwd_inflight_time = 0; rt.fwd_flood_until = 0;
    free(rt.source_chat_ids); rt.source_chat_ids = NULL;
    if (rt.cfg.source_channels) { for (int i = 0; i < rt.cfg.num_sources; i++) free(rt.cfg.source_channels[i]); free(rt.cfg.source_channels); }
    free(rt.cfg.api_hash); free(rt.cfg.dest_channel); free(rt.cfg.history_file);
    memset(&rt.cfg, 0, sizeof(rt.cfg));
    rt.authorized = rt.dest_resolved = rt.source_count = rt.resolve_index = rt.resolve_active = rt.fatal = 0;
    rt.src_name = "unknown"; rt.status_msg[0] = 0; rt.fatal_msg[0] = 0;
    rt.emit = NULL; ev_n = 0;
    fake_reset();
    remove("history.txt"); remove("seq_tracker.txt"); remove("seq_pending.txt");
    remove("fwd_queue.txt"); remove("fwd_queue.txt.tmp"); remove("config.json");
    remove("session.state");
}

static void setup(int sequential, int ordering, int direction, int delay) {
    reset_state();
    rt.tp = &transport_fake;
    rt.emit = capture_emit;
    ev_n = 0;
    rt.cfg.history_window_hours = 0;
    rt.cfg.enable_sequential_forwarding = sequential;
    rt.cfg.enable_ordering = ordering;
    rt.cfg.sequence_direction = direction;
    rt.cfg.forward_delay_sec = delay;
    rt.cfg.num_sources = 1;
    rt.cfg.source_channels = calloc(1, sizeof(char *));
    rt.cfg.source_channels[0] = strdup("src");
    rt.cfg.dest_channel = strdup("@me");
    rt.cfg.history_file = strdup("history.txt");
    rt.authorized = 1; rt.dest_resolved = 1; rt.dest_chat_id = -100777;
    rt.source_chat_ids = calloc(1, sizeof(long long));
    rt.source_chat_ids[0] = -100123;
    rt.source_count = 1; rt.resolve_active = 0;
}

static void run_ticks(int n) {
    LoopState ls = {0};
    ls.last_poll = time(NULL) + 100000;
    ls.last_prune = time(NULL) + 100000;
    void *client = transport_fake.create();
    for (int i = 0; i < n; i++) loop_tick(&rt, client, &ls, NULL, NULL);
}

static int forwards(long long *out, int max) {
    int n = 0;
    for (int i = 0; i < fake_sent_count(); i++) {
        cJSON *r = cJSON_Parse(fake_sent(i));
        if (!r) continue;
        const char *t = cJSON_GetStr(r, "@type");
        if (t && !strcmp(t, "forwardMessages")) {
            cJSON *ids = cJSON_GetObjectItem(r, "message_ids");
            if (ids && cJSON_IsArray(ids) && cJSON_GetArraySize(ids) > 0 && n < max)
                out[n++] = (long long)cJSON_GetArrayItem(ids, 0)->valuedouble;
        }
        cJSON_Delete(r);
    }
    return n;
}

static void e2e_asc(void) {
    setup(0, 1, 0, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(30, 300, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(20, 200, 0, 0, -100123));
    push_history(-100123, arr);
    push_ok("fwd_-100123_10"); push_ok("fwd_-100123_20"); push_ok("fwd_-100123_30");
    run_ticks(5);
    long long f[8]; int n = forwards(f, 8);
    CHECK_LL(n, 3); CHECK_LL(f[0], 10); CHECK_LL(f[1], 20); CHECK_LL(f[2], 30);
}

static void e2e_desc(void) {
    setup(0, 1, 1, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(30, 300, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(20, 200, 0, 0, -100123));
    push_history(-100123, arr);
    push_ok("fwd_-100123_30"); push_ok("fwd_-100123_20"); push_ok("fwd_-100123_10");
    run_ticks(5);
    long long f[8]; int n = forwards(f, 8);
    CHECK_LL(n, 3); CHECK_LL(f[0], 30); CHECK_LL(f[1], 20); CHECK_LL(f[2], 10);
}

static void e2e_dedupe_across_polls(void) {
    setup(0, 1, 0, 0);
    cJSON *a1 = cJSON_CreateArray();
    cJSON_AddItemToArray(a1, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(a1, msg_obj(20, 200, 0, 0, -100123));
    push_history(-100123, a1);
    push_ok("fwd_-100123_10"); push_ok("fwd_-100123_20");
    cJSON *a2 = cJSON_CreateArray();
    cJSON_AddItemToArray(a2, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(a2, msg_obj(20, 200, 0, 0, -100123));
    push_history(-100123, a2);
    run_ticks(6);
    long long f[8]; int n = forwards(f, 8);
    CHECK_LL(n, 2); CHECK_LL(f[0], 10); CHECK_LL(f[1], 20);
}

static void e2e_delay_gate(void) {
    setup(0, 1, 0, 3600);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(20, 200, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(30, 300, 0, 0, -100123));
    push_history(-100123, arr);
    push_ok("fwd_-100123_10"); push_ok("fwd_-100123_20"); push_ok("fwd_-100123_30");
    run_ticks(5);
    long long f[8]; int n = forwards(f, 8);
    CHECK_LL(n, 1); CHECK_LL(f[0], 10);
}

static void e2e_backfill_asc(void) {
    setup(1, 0, 0, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(30, 300, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    cJSON_AddItemToArray(arr, msg_obj(20, 200, 0, 0, -100123));
    push_history(-100123, arr);
    push_history(-100123, cJSON_CreateArray());
    push_ok("fwd_-100123_10"); push_ok("fwd_-100123_20"); push_ok("fwd_-100123_30");
    run_ticks(7);
    long long f[8]; int n = forwards(f, 8);
    CHECK_LL(n, 3); CHECK_LL(f[0], 10); CHECK_LL(f[1], 20); CHECK_LL(f[2], 30);
}

static void e2e_forward_flood_wait(void) {
    setup(0, 1, 0, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    push_history(-100123, arr);
    push_error("fwd_-100123_10", 429, "Too Many Requests: retry after 30");
    run_ticks(3);
    CHECK(rt.fwd_flood_until > (double)time(NULL) + 25);
    CHECK_STR_CONTAINS(rt.status_msg, "Flood wait: pausing 30s");
    CHECK_LL(rt.fwd_inflight_active, false);
    CHECK_LL(rt.fwd_queue_count, 1);
}

static void e2e_forward_permanent_drop(void) {
    setup(0, 1, 0, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    push_history(-100123, arr);
    push_error("fwd_-100123_10", 403, "Forbidden");
    run_ticks(3);
    CHECK_LL(rt.fwd_inflight_active, false);
    CHECK_LL(rt.fwd_queue_count, 0);
    CHECK_STR_CONTAINS(rt.status_msg, "Forward dropped (permanent error 403)");
}

static void e2e_forward_transient_drop(void) {
    setup(0, 1, 0, 0);
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToArray(arr, msg_obj(10, 100, 0, 0, -100123));
    push_history(-100123, arr);
    push_error("fwd_-100123_10", 500, "Internal server error");
    push_error("fwd_-100123_10", 500, "Internal server error");
    push_error("fwd_-100123_10", 500, "Internal server error");
    run_ticks(6);
    CHECK_LL(rt.fwd_inflight_active, false);
    CHECK_LL(rt.fwd_queue_count, 0);
    CHECK_STR_CONTAINS(rt.status_msg, "Forward dropped after 3 attempts");
}

static void e2e_auth_params_fatal(void) {
    setup(0, 1, 0, 0);
    push_error("auth_params", 400, "Invalid api_id");
    run_ticks(2);
    CHECK_LL(rt.fatal, 1);
    CHECK_STR_CONTAINS(rt.fatal_msg, "Failed to set TDLib parameters");
}

static void e2e_auth_error_mapping(void) {
    setup(0, 1, 0, 0);
    push_error("auth_phone", 400, "PHONE_NUMBER_INVALID");
    run_ticks(2);
    CHECK_LL(ev_n, 2);
    CHECK_LL(ev_log[0].kind, TGF_EV_ERROR);
    CHECK_LL(ev_log[0].scope, TGF_ERR_SCOPE_AUTH);
    CHECK_STR_CONTAINS(ev_log[0].text, "looks wrong");
    CHECK_STR_CONTAINS(rt.status_msg, "PHONE_NUMBER_INVALID");
    ev_n = 0;
    push_error("auth_code", 420, "FLOOD_WAIT_42");
    run_ticks(2);
    CHECK_STR_CONTAINS(ev_log[0].text, "42 seconds");
    ev_n = 0;
    push_error("auth_pw", 400, "SOMETHING_NEW");
    run_ticks(2);
    CHECK_STR_CONTAINS(ev_log[0].text, "SOMETHING_NEW");
}

static void e2e_auth_phone_reprompt(void) {
    setup(0, 1, 0, 0);
    push_error("auth_phone", 400, "Invalid phone");
    run_ticks(2);
    CHECK_LL(rt.fatal, 0);
    CHECK_STR_CONTAINS(rt.status_msg, "ERROR [auth_phone]");
    /* 10 §5: the rejection surfaces as a scope-auth ERROR event, then the re-prompt. */
    CHECK_LL(ev_n, 2);
    CHECK_LL(ev_log[0].kind, TGF_EV_ERROR);
    CHECK_LL(ev_log[0].scope, TGF_ERR_SCOPE_AUTH);
    CHECK_LL(ev_log[0].code, 400);
    CHECK_STR_CONTAINS(ev_log[0].text, "Invalid phone");
    CHECK_LL(ev_log[1].kind, TGF_EV_AUTH_STATE);
    CHECK_LL(ev_log[1].auth, TGF_AUTH_PHONE);
}

static void e2e_resolve_dest_fatal(void) {
    setup(0, 1, 0, 0);
    push_error("resolve_dest", 400, "chat not found");
    run_ticks(2);
    CHECK_LL(rt.fatal, 1);
    CHECK_STR_CONTAINS(rt.fatal_msg, "Failed to resolve destination");
}

static void e2e_auth_session_marker(void) {
    setup(0, 1, 0, 0);
    FILE *f = fopen("session.state", "r");
    CHECK(f == NULL);
    if (f) fclose(f);
    push_auth_state("authorizationStateReady");
    run_ticks(2);
    char buf[16] = {0};
    f = fopen("session.state", "r");
    CHECK(f != NULL);
    if (f) {
        if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
        fclose(f);
    }
    CHECK_STR_CONTAINS(buf, "ready");
    push_auth_state("authorizationStateWaitPhoneNumber");
    run_ticks(2);
    f = fopen("session.state", "r");
    CHECK(f == NULL);
    if (f) fclose(f);
}

static void e2e_auth_qr_code(void) {
    setup(0, 1, 0, 0);
    push_auth_state("authorizationStateWaitQrCode");
    run_ticks(2);
    CHECK_LL(rt.fatal, 0);
}

static void e2e_auth_registration(void) {
    setup(0, 1, 0, 0);
    push_auth_state("authorizationStateWaitRegistration");
    run_ticks(2);
    CHECK_LL(rt.fatal, 0);
}

static void e2e_auth_other_device(void) {
    setup(0, 1, 0, 0);
    push_auth_state("authorizationStateWaitOtherDeviceConfirmation");
    run_ticks(2);
    CHECK_LL(rt.fatal, 0);
}

static void e2e_auth_closing(void) {
    setup(0, 1, 0, 0);
    push_auth_state("authorizationStateClosing");
    run_ticks(2);
    CHECK_LL(rt.fatal, 0);
}

typedef void (*test_fn)(void);
static void run_test(const char *name, test_fn fn) {
    int before = failures;
    fn();
    printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
}

int main(void) {
    char tmpl[] = "/tmp/tgf-e2e-XXXXXX";
    char dir[256];
    if (!mkdtemp(tmpl)) { perror("mkdtemp"); return 1; }
    snprintf(dir, sizeof(dir), "%s", tmpl);
    if (chdir(dir) != 0) { perror("chdir"); return 1; }
    setenv("TGF_CONFIG_PATH", "./config.json", 1);
    setenv("TGF_STATE_DIR", ".", 1);

    run_test("e2e_asc", e2e_asc);
    run_test("e2e_desc", e2e_desc);
    run_test("e2e_dedupe_across_polls", e2e_dedupe_across_polls);
    run_test("e2e_delay_gate", e2e_delay_gate);
    run_test("e2e_backfill_asc", e2e_backfill_asc);
    run_test("e2e_forward_flood_wait", e2e_forward_flood_wait);
    run_test("e2e_forward_permanent_drop", e2e_forward_permanent_drop);
    run_test("e2e_forward_transient_drop", e2e_forward_transient_drop);
    run_test("e2e_auth_params_fatal", e2e_auth_params_fatal);
    run_test("e2e_auth_phone_reprompt", e2e_auth_phone_reprompt);
    run_test("e2e_auth_error_mapping", e2e_auth_error_mapping);
    run_test("e2e_auth_session_marker", e2e_auth_session_marker);
    run_test("e2e_resolve_dest_fatal", e2e_resolve_dest_fatal);
    run_test("e2e_auth_qr_code", e2e_auth_qr_code);
    run_test("e2e_auth_registration", e2e_auth_registration);
    run_test("e2e_auth_other_device", e2e_auth_other_device);
    run_test("e2e_auth_closing", e2e_auth_closing);
    reset_state();
    chdir("/");
    rmdir(dir);
    printf("\n%d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
