# 01 — Runtime, Auth, Resolution, Shutdown

Status: baseline · Owner: `src/main.c`, `src/auth.c`, `src/resolve.c` · Depends on: 00, 05

## 1. Startup sequence

Exact order in `main` (`src/main.c:24-51`):

1. `setvbuf(stdout/stderr, _IONBF)` — unbuffered output (`src/main.c:29-30`).
2. `ui_init` selects the stderr or ncurses sink from `argv[1]`
   (`src/main.c:31`, 06 §1).
3. `load_config("config.json")`; any failure prints to stderr and exits **1**
   (`src/main.c:33`). The path is hardcoded and CWD-relative.
4. `num_sources == 0` → `ERROR: No source channels configured` on stderr,
   exit **1** (`src/main.c:34`). No TDLib client is created.
5. `td_json_client_create()`; NULL → stderr + exit **1** (`src/main.c:36-37`).
6. `setLogVerbosityLevel 0` — TDLib logging silenced (`src/main.c:38`). TDLib's
   own creation-time log lines may reach stderr before this takes effect.
7. `calloc(num_sources, sizeof(long long))` for `source_chat_ids`; failure
   destroys the client and exits **1** (`src/main.c:40-41`).
8. `history_store_load()`; `fwd_queue_load()` resumes persisted forward jobs
   (05 §5); in sequential mode `tracker_store_load()` then `seq_pending_load()`
   replays the pending journal (05 §4.3) (`src/main.c:43-45`).
9. `signal(SIGINT)`, `signal(SIGTERM)` → set `keep_running = false`
   (`src/main.c:46-47`, `src/main.c:15-18`).
10. `getAuthorizationState` (`src/main.c:48`).
11. Enter the loop; `last_poll = 0`, `last_prune = 0` (`src/main.c:50-51`,
    `src/loop.c:100-101`).

No CLI flags affect startup beyond `-d` (06). No config path override exists.

## 2. TDLib authorization

### 2.1 Trigger and dispatch

`updateAuthorizationState` messages are handled by `on_auth_state`
(`src/auth.c:18-72`). The state is detected with substring matching on the raw
JSON (`strstr`), not by reading the state object’s `@type` (`src/auth.c:19-71`). An
`authorizationState` update with no recognized state causes no action.

The main loop routes `updateAuthorizationState` directly to `auth_handle`
(`src/loop.c:69-70`); there is no separate update path.

### 2.2 States handled

| TDLib state | Request sent | `@extra` | Prompt |
|---|---|---|---|
| `authorizationStateWaitTdlibParameters` | `setTdlibParameters` | `auth_params` | — |
| `authorizationStateWaitPhoneNumber` | `setAuthenticationPhoneNumber` | `auth_phone` | clear screen, `Phone (+xxx):` |
| `authorizationStateWaitCode` | `checkAuthenticationCode` | `auth_code` | `Code:` |
| `authorizationStateWaitPassword` | `checkAuthenticationPassword` | `auth_pw` | `2FA password:` |
| `authorizationStateWaitQrCode` | none | `auth_qr` | show QR login link (event only) |
| `authorizationStateWaitRegistration` | none | `auth_registration` | prompt for name (event only) |
| `authorizationStateWaitOtherDeviceConfirmation` | none | `auth_other_device` | confirm on other device (event only) |
| `authorizationStateReady` | see §3 | `getme` / `resolve_dest` | prints `✓ Authorized!` |

After a failed auth submission (`auth_phone`/`auth_code`/`auth_pw` error), TDLib remains
in the same waiting state; the frontend re-prompts for the same input
(`auth_reprompt`, `src/auth.c`). A `setTdlibParameters` error (`auth_params`) is
fatal — bad `api_id`/`api_hash` cannot be fixed interactively — and exits 1.

`setTdlibParameters` payload is fixed (`src/auth.c:21-34`):

```json
{"database_directory":"tdlib_db","files_directory":"tdlib_files",
 "use_message_database":true,"use_secret_chats":false,
 "api_id":<config>,"api_hash":"<config>","system_language_code":"en",
 "device_model":"Desktop","application_version":"1.0"}
```

### 2.3 States not handled

`authorizationStateLoggingOut`, `Closing`, `Closed` terminate the session:
`LoggingOut` and `Closed` already emit `TGF_AUTH_LOGGING_OUT` /
`TGF_AUTH_CLOSING` and set `authorized = 0` (`src/auth.c:91-98`). `Closing` is
now treated as `TGF_AUTH_CLOSING` as well. No frontend action is possible; the
loop stops on the next tick via `rt->fatal` if the frontend chooses, or stays
inert otherwise (TD-15 remains informational — these states are not
recoverable by this CLI). Auth submission errors for `auth_phone`/`auth_code`/
`auth_pw` are handled by re-prompting (§2.2); `auth_params` errors are fatal
(§2.2).

### 2.4 Prompt behavior

- Prompts use non-blocking `select()` on stdin with a 0 timeout (`src/main.c:23-54`).
  When an auth state event arrives, the prompt label is printed immediately and
  `pending_auth` is set; the loop continues ticking. On each iteration,
  `try_submit_pending_auth()` checks stdin with `select()` — if data is
  available, `fgets` reads it (non-blocking) and the value is submitted. If no
  data is available, the loop proceeds without waiting.
- Input is truncated to 31 chars (phone/code) or 127 chars (password) and
  trailing `\r`/`\n` stripped.
- Phone/code/password values are JSON-escaped by a local helper for `"` and
  `\` only (`src/auth.c:6-16`). Empty input is still sent.
- Phone prompt clears the screen with ANSI `ESC[2J ESC[H` before printing.
- Auth request errors are reported through `ui_status`; because the dashboard
  starts only after `authorized`, they go to **stderr** as `ERROR [extra]
  code=N: message` (`src/loop.c:43-59`, `src/ui.c:104-108`).
- A failed phone/code/password submission re-prompts the same input
  (`auth_reprompt`, `src/auth.c`); TDLib stays in the waiting state, so the
  user can correct the value. A `setTdlibParameters` error (`auth_params`) is
  fatal: prints `ERROR: Failed to set TDLib parameters: <message>` to stderr
  and exits 1 (bad `api_id`/`api_hash` cannot be fixed interactively).
- A SIGINT during a prompt sets `keep_running` but `fgets` usually restarts;
  the prompt must be answered before shutdown proceeds.

### 2.5 Session reuse

The TDLib session lives in `tdlib_db/` and `tdlib_files/`, both CWD-relative.
With a valid session, TDLib goes straight to `authorizationStateReady` on the
next run; no prompts appear.

## 3. Destination resolution

On `authorizationStateReady` (`src/auth.c:59-71`):

1. `authorized = 1`; prints `\n✓ Authorized!\n` to stdout.
2. Strip one leading `@` from `dest_channel`.
3. If the remainder is exactly `me` or `Me` (case-sensitive pair):
   `getMe` with extra `getme`.
   Otherwise: `searchPublicChat{"username":<remainder>}` with extra
   `resolve_dest`.
4. `getme` response: parse numeric `id`, send
   `createPrivateChat{"user_id":<id>,"force":true}` with extra `resolve_dest`
   (`src/resolve.c:32-38`).
5. `resolve_dest` success: set `dest_chat_id`, `dest_resolved = 1`, reset
   `resolve_index = 0`, call `resolve_next` (`src/resolve.c:40-47`).

Destination forms supported: `@username`, bare `username`, `@me`, `me`, `Me`.
Anything else (`t.me/...` links, numeric ids, invite links) is sent as a
username and fails. `@ME` fails (TD-14).

A destination resolution failure is **fatal**: the process prints
`ERROR: Failed to resolve destination '<dest_channel>'` to stderr and
exits with code 1 (`src/loop.c:50-54`). `dest_resolved` is never set, polling
never starts, and no dashboard is initialized. A `getMe` error (the `me`/`Me`
destination form) is treated as a destination failure. The fatal path calls
`transport_destroy(client)` before `exit(1)` so the TDLib session database is
closed cleanly.

## 4. Source resolution

`resolve_next` (`src/resolve.c:6-30`) resolves sources strictly one at a time:

- Take `source_channels[resolve_index]`, strip one leading `@`.
- Send `searchPublicChat{"username":...}` with extra `resolve_<index>`.
- Increment `resolve_index`, set `resolve_active = 1`, return.
- If `resolve_index >= num_sources`, clear `resolve_active`.

Success (`src/resolve.c:49-59`): if the response is an object with a numeric `id`,
store `source_chat_ids[index]`, increment `source_count`, optionally print
`Resolving channels... n/total` in debug mode, then resolve the next source.

Failure: `on_error` sees an extra beginning with `resolve_` and not equal to
`resolve_dest`, records the failure, and calls `resolve_next` (`src/loop.c:55`).
The failed source is left at `chat_id = 0` and is skipped by polling forever.
After all sources are attempted, if `source_count == 0` (all failed), the
process prints `ERROR: No source channels resolved` to stderr, destroys the
TDLib client, and exits with code 1 (`src/resolve.c:18-22`). An empty
`source_channels` array is rejected earlier, at startup (§1). If at least one
source resolved, a summary of failed sources is printed to stderr and the
process continues with the resolved subset. The completion check runs in
`resolve_next` when the cursor passes the last source (`src/resolve.c:17-29`);
the summary format is
`WARNING: <k> of <n> source channels failed to resolve: <name>…` (raw
configured names, space-separated, failed entries only).

## 5. Main loop

Pseudo-code (`src/loop.c:61-102`):

```
while (keep_running):
    result = td_json_client_receive(client, 1.0)
    if result:
        root = parse(result)
        type  = root["@type"]  (default "")
        extra = root["@extra"]
        if type == updateAuthorizationState: auth_handle(raw)
        else if type == error:               on_error(root)
        else if extra:                       on_response(root, extra, argv)
                                               # RequestId -> handler_for
        free root

    if authorized && dest_resolved && source_count >= 1 && !resolve_active:
        if now - last_poll >= 5: poll_channels(); last_poll = now

    if argv[1] == NULL && authorized && dest_resolved
       && source_count >= 1 && !resolve_active:
        init ncurses once; refresh dashboard at most 1 Hz

    process_fwd_queue(client)          # at most one job

    if now - last_prune >= 1200: history_store_prune(); last_prune = now
```

Consequences:

- The receive timeout sets the floor for every task: ~1 s.
- Errors are routed by `@type == "error"` **before** `@extra`; all request
  errors are handled by `on_error` (`src/loop.c:43-59`). The response handlers
  contain no error branches (the unreachable ones were removed, TD-24).
- `argv` is passed into the response handlers solely to decide whether to print debug
  lines (`src/resolve.c:54-56`); `forward_handle` ignores it (the UI sink owns
  debug printing).
- Dashboard initialization is gated on the same full condition as polling
  (`authorized && dest_resolved && source_count >= 1 && !resolve_active`), so
  no dashboard starts on any fatal resolution path (Step 4.1).

## 6. Shutdown

SIGINT/SIGTERM only clear `keep_running` (`src/main.c:15-18`). The loop exits after the
current `receive` returns (≤1 s) and cleanup runs (`src/main.c:53-69`):

- free every non-NULL `history_set` entry, the table, and `history_time`;
- free each queued job's heap `ids`, then the `fwd_queue` ring array;
- free the in-flight job's heap `ids` if present;
- free `source_chat_ids`, each `source_channels[i]`, `source_channels`,
  `api_hash`, `dest_channel`, `history_file`;
- `td_json_client_destroy`.

The forward queue (05 §5) and backfill pending journal (05 §4.3) are already
persisted and resume on the next run (TD-03, TD-02 addressed). It does **not**
free `seq_tracker[i].pending`, save the tracker, or close/checkpoint anything
else; the RAM buffers are rebuilt from the journal on the next run. The
ncurses terminal is restored by `atexit(ncurses_cleanup)`.

Exit codes: `0` on normal loop exit; `1` for config load failure, empty
`source_channels`, client creation failure, `source_chat_ids` allocation
failure, destination resolution failure, or all-sources-failed (Step 4.1).
The fatal resolution paths call `transport_destroy(client)` before `exit(1)`;
other process state is left to the OS. No other exit path.

## 7. Edge cases

| Case | Behavior |
|---|---|
| Missing `config.json` | `Cannot open config.json`, exit 1 |
| Invalid JSON | `Invalid JSON in config.json`, exit 1 |
| `dest_channel` unresolvable | `ERROR: Failed to resolve destination '<dest>'`, exit 1 |
| Some sources unresolvable | `ERROR` lines for failed; summary printed; resolved subset polled |
| All sources unresolvable | `ERROR: No source channels resolved`, exit 1 |
| Empty source array | `ERROR: No source channels configured`, exit 1 |
| Wrong code / password | Re-prompt for the same input (`auth_reprompt`) |
| Invalid `api_id`/`api_hash` | `ERROR: Failed to set TDLib parameters: ...`, exit 1 |
| Cached session | Straight to resolution |
| SIGINT while idle | Exit within ~1 s |
| SIGINT while prompting | Waits for the prompt to be answered |
| Run from another CWD | New profile + new files; old state ignored |

## 8. Acceptance scenarios

| ID | Scenario | Expected |
|---|---|---|
| SC-01-01 | Delete `tdlib_db/`, run `./tgf -d` | Phone prompt, then code, then optional 2FA; `✓ Authorized!`; resolution lines |
| SC-01-02 | Run again without deleting the session | No auth prompts |
| SC-01-03 | Set `dest_channel` to a nonexistent public name | `ERROR: Failed to resolve destination ...`, exit 1 |
| SC-01-04 | Configure one valid and one nonexistent source | Valid source polled; error line + summary for failed; exit 0 |
| SC-01-05 | Configure `"source_channels": []` | `ERROR: No source channels configured`, exit 1 |
| SC-01-06 | Press Ctrl+C during steady state | Prompt returns within ~1 s, exit code 0 |
| SC-01-07 | Press Ctrl+C at the phone prompt | Prompt remains until answered; then shutdown proceeds |
| SC-01-08 | Submit a wrong code, then the correct code | `ERROR [auth_code] ...` line, re-prompt `Code:`, then `✓ Authorized!` |
| SC-01-09 | Set an invalid `api_id`/`api_hash` | `ERROR: Failed to set TDLib parameters: ...`, exit 1 |
| SC-01-10 | TDLib returns `authorizationStateWaitQrCode` | `auth_qr` event emitted; process not inert; `authorized` stays 0 |
| SC-01-11 | TDLib returns `authorizationStateWaitRegistration` | `auth_registration` event emitted; process not inert; `authorized` stays 0 |
| SC-01-12 | TDLib returns `authorizationStateWaitOtherDeviceConfirmation` | `auth_other_device` event emitted; process not inert; `authorized` stays 0 |

## Amendment log

| Date | Change |
|---|---|
| 2026-11-17 | Baseline created |
| 2026-11-17 | Corrected `tgf.c` citations to the working-tree `Runtime` refactor |
| 2026-11-17 | Step 2: moved auth/resolve/dispatch into `src/`; refreshed citations |
| 2026-11-17 | Step 4.1: Destination resolution failure now fatal (exit 1); all-sources-failed and empty-sources now fatal (exit 1); failed sources summary printed |
| 2026-11-19 | Step 4.1 restored after loss in the RequestId seam rewrite: fatal destination/source resolution re-implemented with clean client destroy, empty-sources startup check, failed-source WARNING summary format pinned, dashboard gated on full resolution; fixed resolve_dest misrouting in request_id_from_extra; verified SC-01-03/04/05/06 and SC-06-05 against a live cached session; refreshed citations |
| 2026-11-19 | Step 4.3: shutdown frees the in-flight job; queued and in-flight work is still dropped on exit (TD-03, Step 4.4) |
| 2026-11-19 | Step 4.4a: startup loads fwd_queue.txt; queued work survives restart (TD-03 addressed); pending backfill still lost (TD-02) |
| 2026-11-19 | Step 4.4b: startup replays seq_pending.txt in sequential mode; pending backfill survives restart (TD-02 addressed) |
| 2026-11-30 | TD-08: auth submission errors (phone/code/password) re-prompt the same input via `auth_reprompt`; `setTdlibParameters` error is fatal (exit 1); §2.2/§2.4/§7/§8 amended. |
| 2026-11-30 | TD-08: `request_id_from_extra` (`src/loop.c`) now recognizes `auth_params`/`auth_phone`/`auth_code`/`auth_pw` extras so `on_error` auth re-prompt/fatal branches are reachable. |
| 2026-11-30 | TD-15: `authorizationStateWaitQrCode`, `WaitRegistration`, `WaitOtherDeviceConfirmation` now emit `auth_qr`/`auth_registration`/`auth_other_device` events instead of being inert; `authorizationStateClosing` treated as `TGF_AUTH_CLOSING`; §2.2/§2.3/§8 amended. |
