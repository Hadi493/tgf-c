#include "tgf.h"
#include "loop.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int request_id_from_extra(const char *extra, RequestId *id) {
    if (!extra || !*extra) return 0;
    if (!strcmp(extra, "resolve_dest")) {
        id->kind = REQ_RESOLVE_DEST;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    if (!strncmp(extra, "resolve_", 8)) {
        id->kind = REQ_RESOLVE_SOURCE;
        id->chat_id = atoll(extra + 8);
        id->msg_id = 0;
        return 1;
    }
    if (!strncmp(extra, "history_", 8)) {
        id->kind = REQ_HISTORY;
        id->chat_id = atoll(extra + 8);
        id->msg_id = 0;
        return 1;
    }
    if (!strncmp(extra, "fwd_", 4)) {
        if (!strncmp(extra + 4, "batch", 5) || strstr(extra + 4, "_batch")) {
            id->kind = REQ_FORWARD_BATCH;
            id->chat_id = atoll(extra + 4);
            id->msg_id = 0;
            return 1;
        }
        const char *p = strchr(extra + 4, '_');
        if (p) {
            id->kind = REQ_FORWARD_ONE;
            id->chat_id = atoll(extra + 4);
            id->msg_id = atoll(p + 1);
            return 1;
        }
    }
    if (!strcmp(extra, "getme")) {
        id->kind = REQ_GETME;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    if (!strcmp(extra, "auth_params")) {
        id->kind = REQ_AUTH_PARAMS;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    if (!strcmp(extra, "auth_phone")) {
        id->kind = REQ_AUTH_PHONE;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    if (!strcmp(extra, "auth_code")) {
        id->kind = REQ_AUTH_CODE;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    if (!strcmp(extra, "auth_pw")) {
        id->kind = REQ_AUTH_PW;
        id->chat_id = 0;
        id->msg_id = 0;
        return 1;
    }
    return 0;
}

typedef void (*ResponseHandler)(Runtime *rt, void *client, cJSON *root, RequestId id, char *argv[]);

static ResponseHandler handler_for(RequestKind kind) {
    switch (kind) {
    case REQ_GETME:
        return getme_handle;
    case REQ_RESOLVE_DEST:
        return resolve_dest_handle;
    case REQ_RESOLVE_SOURCE:
        return resolve_source_handle;
    case REQ_HISTORY:
        return history_handle;
    case REQ_FORWARD_ONE:
    case REQ_FORWARD_BATCH:
        return forward_handle;
    default:
        return NULL;
    }
}

static void on_response(Runtime *r, void *client, cJSON *root, const char *extra, char *argv[]) {
    RequestId id;
    if (!request_id_from_extra(extra, &id)) return;
    ResponseHandler handler = handler_for(id.kind);
    if (handler) handler(r, client, root, id, argv);
}

/* 10 §5 / GUI-176: user-facing sentence for known TDLib auth rejections. Unknown codes
 * pass through verbatim; the raw code stays in the status line and the log. */
static const char *auth_error_human(const char *code, char *buf, size_t n) {
    if (!code) return "Sign-in was rejected. Try again.";
    if (!strcmp(code, "PHONE_NUMBER_INVALID"))
        return "That phone number looks wrong. Check the country code, e.g. +15550100.";
    if (!strcmp(code, "PHONE_NUMBER_FLOOD"))
        return "Too many sign-in attempts. Wait a while, then try again.";
    if (!strcmp(code, "PHONE_CODE_INVALID"))
        return "Wrong code. Check the digits and try again.";
    if (!strcmp(code, "PHONE_CODE_EXPIRED"))
        return "The code has expired. Go back and request a new one.";
    if (!strcmp(code, "PASSWORD_HASH_INVALID"))
        return "Wrong password. Try again.";
    if (!strcmp(code, "API_ID_INVALID") || !strcmp(code, "API_ID_PUBLISHED_FLOOD"))
        return "Telegram rejects the API ID or API hash in config.json. Fix them in Settings, then restart the bot.";
    if (!strncmp(code, "FLOOD_WAIT_", 11)) {
        long secs = atol(code + 11);
        snprintf(buf, n, "Telegram asks to wait %ld seconds before trying again.", secs);
        return buf;
    }
    return code;
}

static void on_error(Runtime *r, void *client, cJSON *root) {
    const char *extra = cJSON_GetStr(root, "@extra");
    const char *msg = cJSON_GetStr(root, "message");
    int code = (int)cJSON_GetInt64(root, "code");
    {
        char b[192];
        snprintf(b, sizeof(b), "ERROR [%s] code=%d: %s", extra ? extra : "?", code,
                 msg ? msg : "?");
        ui_status(b);
    }
    RequestId id;
    if (extra && request_id_from_extra(extra, &id)) {
        if (id.kind == REQ_RESOLVE_DEST || id.kind == REQ_GETME) {
            snprintf(r->fatal_msg, sizeof(r->fatal_msg),
                     "ERROR: Failed to resolve destination '%s'",
                     r->cfg.dest_channel ? r->cfg.dest_channel : "");
            r->fatal = 1;
            return;
        }
        if (id.kind == REQ_AUTH_PARAMS) {
            snprintf(r->fatal_msg, sizeof(r->fatal_msg),
                     "ERROR: Failed to set TDLib parameters: %s", msg ? msg : "?");
            r->fatal = 1;
            return;
        }
        if (id.kind == REQ_AUTH_PHONE || id.kind == REQ_AUTH_CODE || id.kind == REQ_AUTH_PW) {
            /* 10 §5: auth rejections surface as a scope-auth ERROR event before the
             * re-prompt, so a frontend can show why the submission failed. */
            if (r->emit) {
                tgf_event ev;
                memset(&ev, 0, sizeof(ev));
                char friendly[192];
                ev.kind = TGF_EV_ERROR;
                ev.scope = TGF_ERR_SCOPE_AUTH;
                ev.code = code;
                ev.text = (char *)auth_error_human(msg, friendly, sizeof friendly);
                r->emit(r, &ev);
            }
            auth_reprompt(r, id.kind == REQ_AUTH_PHONE ? TGF_AUTH_PHONE
                         : id.kind == REQ_AUTH_CODE    ? TGF_AUTH_CODE
                                                       : TGF_AUTH_PASSWORD);
            return;
        }
        if (id.kind == REQ_RESOLVE_SOURCE) resolve_source_failed(r, client, (int)id.chat_id, code);
        if (id.kind == REQ_FORWARD_ONE || id.kind == REQ_FORWARD_BATCH)
            forward_error_handle(r, id, code, msg);
    }
}

void loop_tick(Runtime *rt, void *client, LoopState *ls, tgf_tick_cb cb, void *ud) {
    if (rt->fatal) return;
    const char *result = rt->tp->receive(client, 1.0);
    if (result) {
        cJSON *root = cJSON_Parse(result);
        if (root) {
            const char *type = cJSON_GetStr(root, "@type");
            const char *extra = cJSON_GetStr(root, "@extra");
            if (!type) type = "";
            if (strcmp(type, "updateAuthorizationState") == 0)
                auth_handle(rt, client, result);
            else if (strcmp(type, "error") == 0)
                on_error(rt, client, root);
            else if (extra)
                on_response(rt, client, root, extra, NULL);
            cJSON_Delete(root);
        }
    }

    if (rt->authorized && rt->dest_resolved && rt->source_count >= 1 && !rt->resolve_active) {
        time_t now = time(NULL);
        if (now - ls->last_poll >= POLL_INTERVAL) {
            ls->last_poll = now;
            poll_channels(rt, client);
        }
    }
    if (cb) cb(rt, ud);
    if (!ls->paused) process_fwd_queue(rt, client);
    {
        time_t now = time(NULL);
        if (now - ls->last_prune >= 1200) {
            history_store_prune(&rt->history, &rt->cfg);
            ls->last_prune = now;
        }
    }
}
