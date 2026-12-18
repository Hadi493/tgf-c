#include "tgf.h"
#include "core_priv.h"
#include "paths.h"

#include <stdio.h>
#include <string.h>

static void json_escape_build(char *buf, size_t size, const char *key, const char *val) {
    if (size == 0) return;
    int pos = snprintf(buf, size, "\"%s\":\"", key);
    if (pos < 0 || pos >= (int)size) pos = (int)size - 1;
    while (*val && pos < (int)size - 4) {
        if ((*val == '"' || *val == '\\') && pos < (int)size - 3) buf[pos++] = '\\';
        buf[pos++] = *val++;
    }
    if (pos < (int)size - 1) buf[pos++] = '"';
    buf[pos < (int)size ? pos : (int)size - 1] = 0;
}

/* 05 §1 / 09 GUI-178: record whether a session is authorized so a frontend can tell
 * 'saved session' from 'logged out' while the pipeline is stopped. */
static void session_state_mark(int ready) {
    char path[TGF_PATH_MAX];
    if (paths_state_file("session.state", path, sizeof path) != 0) return;
    if (!ready) {
        remove(path);
        return;
    }
    FILE *f = fopen(path, "w");
    if (!f) return;
    fputs("ready\n", f);
    fclose(f);
}

static void emit_auth(Runtime *rt, tgf_auth_state st) {
    rt->auth_state = (int)st; /* 10 §5: auth submits wait for the matching state */
    if (!rt->emit) return;
    tgf_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = TGF_EV_AUTH_STATE;
    ev.auth = st;
    rt->emit(rt, &ev);
}

static void emit_conn(Runtime *rt, tgf_conn_state st) {
    if (!rt->emit) return;
    tgf_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = TGF_EV_CONNECTION_STATE;
    ev.conn = st;
    rt->emit(rt, &ev);
}

/* Core command handler: the frontend submits phone/code/password; the core
 * builds the request, sends it, then wipes the payload buffer. */
void auth_submit(Runtime *rt, void *client, int kind, const char *value) {
    char payload[256] = {0};
    const char *key, *type;
    RequestId id;
    if (kind == TGF_AUTH_PHONE) {
        key = "phone_number";
        type = "setAuthenticationPhoneNumber";
        id = (RequestId){REQ_AUTH_PHONE, 0, 0};
    } else if (kind == TGF_AUTH_CODE) {
        key = "code";
        type = "checkAuthenticationCode";
        id = (RequestId){REQ_AUTH_CODE, 0, 0};
    } else {
        key = "password";
        type = "checkAuthenticationPassword";
        id = (RequestId){REQ_AUTH_PW, 0, 0};
    }
    json_escape_build(payload, sizeof(payload), key, value);
    transport_send(rt, client, type, payload, id);
    memset(payload, 0, sizeof(payload));
}

void auth_reprompt(Runtime *rt, tgf_auth_state st) {
    if (!rt->emit) return;
    tgf_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = TGF_EV_AUTH_STATE;
    ev.auth = st;
    rt->emit(rt, &ev);
}

void auth_handle(Runtime *rt, void *client, const char *json) {
    if (!strstr(json, "\"@type\":\"updateAuthorizationState\"")) return;

    if (strstr(json, "authorizationStateWaitTdlibParameters")) {
        char db[TGF_PATH_MAX], files[TGF_PATH_MAX];
        if (paths_state_file("tdlib_db", db, sizeof db) != 0 ||
            paths_state_file("tdlib_files", files, sizeof files) != 0) {
            snprintf(rt->fatal_msg, sizeof(rt->fatal_msg), "Cannot resolve state directory");
            rt->fatal = 1;
            return;
        }
        char db_json[TGF_PATH_MAX + 128], files_json[TGF_PATH_MAX + 128];
        json_escape_build(db_json, sizeof(db_json), "database_directory", db);
        json_escape_build(files_json, sizeof(files_json), "files_directory", files);
        char buf[2 * TGF_PATH_MAX + 512];
        snprintf(buf, sizeof(buf),
                 "%s,%s,"
                 "\"use_message_database\":true,"
                 "\"use_secret_chats\":false,"
                 "\"api_id\":%d,"
                 "\"api_hash\":\"%s\","
                 "\"system_language_code\":\"en\","
                 "\"device_model\":\"Desktop\","
                 "\"application_version\":\"1.0\"",
                 db_json, files_json, rt->cfg.api_id, rt->cfg.api_hash ? rt->cfg.api_hash : "");
        transport_send(rt, client, "setTdlibParameters", buf, (RequestId){REQ_AUTH_PARAMS, 0, 0});
        memset(buf, 0, sizeof(buf));
        emit_auth(rt, TGF_AUTH_PARAMS);
        emit_conn(rt, TGF_CONN_CONNECTING);
    } else if (strstr(json, "authorizationStateWaitPhoneNumber")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_PHONE);
    } else if (strstr(json, "authorizationStateWaitCode")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_CODE);
    } else if (strstr(json, "authorizationStateWaitPassword")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_PASSWORD);
    } else if (strstr(json, "authorizationStateWaitQrCode")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_QR_CODE);
    } else if (strstr(json, "authorizationStateWaitRegistration")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_REGISTRATION);
    } else if (strstr(json, "authorizationStateWaitOtherDeviceConfirmation")) {
        session_state_mark(0);
        emit_auth(rt, TGF_AUTH_OTHER_DEVICE_CONFIRMATION);
    } else if (strstr(json, "authorizationStateReady")) {
        rt->authorized = 1;
        session_state_mark(1);
        emit_auth(rt, TGF_AUTH_READY);
        emit_conn(rt, TGF_CONN_READY);
        resolve_destination(rt, client);
    } else if (strstr(json, "authorizationStateClosing")) {
        rt->authorized = 0;
        session_state_mark(0);
        emit_conn(rt, TGF_CONN_LOST);
        emit_auth(rt, TGF_AUTH_CLOSING);
    } else if (strstr(json, "authorizationStateLoggingOut")) {
        rt->authorized = 0;
        session_state_mark(0);
        emit_conn(rt, TGF_CONN_LOST);
        emit_auth(rt, TGF_AUTH_LOGGING_OUT);
    } else if (strstr(json, "authorizationStateClosed")) {
        rt->authorized = 0;
        session_state_mark(0);
        emit_conn(rt, TGF_CONN_LOST);
        emit_auth(rt, TGF_AUTH_CLOSING);
        /* 10 §8: a closed client is terminal; end the thread so the next
         * tgf_start creates a fresh client and sign-in works again. */
        rt->tdlib_closed = true;
        if (rt->core) core_request_stop(rt->core);
    }
}
