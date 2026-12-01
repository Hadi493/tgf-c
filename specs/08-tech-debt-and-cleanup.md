# 08 — Technical Debt and Cleanup

Status: baseline register · Owner: maintainers · Depends on: 00–07

This file is both a defect register and the source of the Phase 3 plan. It
separates **structural debt** (can be paid down without changing observable
behavior) from **behavior defects** (require a spec amendment before the code
changes). The IDs are referenced from the feature specs; do not renumber them.

## 1. Priority definitions

| Priority | Meaning |
|---|---|
| **P0** | Can lose/duplicate user data, exhaust memory, or leave the service silently dead in normal use |
| **P1** | Breaks a normal workflow, hides failures from the operator, or blocks safe change |
| **P2** | Correctness/UX/documentation rough edge; low blast radius |

## 2. Register

### P0

#### TD-01 — Dedupe is recorded at enqueue, not delivery — **PARTIALLY ADDRESSED (Step 4.3)**
- **Evidence (pre-fix):** no retry; the error path dropped the job, so any
  failed `forwardMessages` lost the message permanently.
- **Spec clauses:** 02 §3.4, 03 §7.
- **Resolution:** at-least-once delivery (03 §7): one in-flight job, bounded
  retry (3 attempts), flood-wait pause, permanent-drop and timeout statuses,
  stale-response guard. Marking stays at enqueue; the un-mark-on-failure
  option was rejected (re-exposure race + probe-safe remove complexity).
- **Residual:** restart discards queue + in-flight (TD-03, Step 4.4);
  re-queue OOM drops the job (TD-19); permanent failures (400/403) are
  dropped by design with a status line.

#### TD-02 — Backfill pending buffer is RAM-only — **ADDRESSED (Step 4.4b)**
- **Evidence (pre-fix):** pending lived only in RAM; `scan_from` was persisted
  per page but collected messages were not.
- **Impact:** kill mid-backfill lost messages newer than the resume cursor;
  kill after the last page caused a full re-scan (duplicates).
- **Resolution:** append-only journal `seq_pending.txt` (05 §4.3), replayed
  into the RAM buffers at startup (sequential mode), compacted on flush.
  04 §2.4/§3.6/§4/§5 amended. Residual: no `fsync`, so a crash can lose the
  last unflushed appends (same window as `history.txt`).

#### TD-03 — Forward queue is RAM-only and dropped on shutdown — **ADDRESSED (Step 4.4a)**
- **Evidence (pre-fix):** queue lived only in RAM; shutdown dropped it while
  ids were already in `history.txt`.
- **Resolution:** queue + in-flight persisted to `fwd_queue.txt` (tmp+rename)
  after every mutation; loaded at startup (05 §5). Restart resumes delivery;
  the in-flight job is re-queued (at-least-once duplicate possible, 03 §7).
  01 §6 and 03 §5/§7 amended.

#### TD-04 — Hash deletion creates probe-chain holes — **ADDRESSED (Step 4.2)**
- **Evidence (pre-fix):** prune NULLed slots in a linear-probing table,
  breaking lookup chains for colliding survivors.
- **Impact:** after pruning, some live keys became unreachable → duplicate
  forwards.
- **Resolution:** prune rehashes survivors into a fresh same-size table via
  `history_rehash` (`src/history.c:119`); 02 §3.5/§3.6 amended; the
  characterization test now asserts survivors stay reachable. Rehash OOM
  leaves holes until the next successful prune (reported via `ui_oom`).

#### TD-05 — Failed resolution is invisible and permanent — **ADDRESSED in Step 4.1**
- **Evidence:** `src/loop.c:8-59` (no retry), `src/loop.c:79` (gate just stays
  false), `src/ui.c:59` (literal `ACTIVE`).
- **Impact:** a typo in `dest_channel` yields one ≤1 s status line and a
  process that looks healthy forever. Same for an all-failed source set.
- **Fix gate:** fail-fast with a clear exit, or a retry state with a visible
  error state in the UI; amend 01 §3/§4 and 06 §3.
- **Resolution:** Step 4.1 — destination resolution failure now fatal (exit 1); all-sources-failed and empty-sources now fatal (exit 1); failed sources summary printed. Lost in the RequestId seam rewrite; restored 2026-11-19 with clean client destroy (`transport_destroy`); verified live (SC-01-03/04/05, SC-06-05).

#### TD-25 — Forward-job representation and queue shape — **ADDRESSED**
- **Evidence (pre-fix):** fixed `ids[256]` per job ≈ 2 KiB; whole-array shift
  per pop; one job per tick.
- **Impact:** 10k queued single messages ≈ 20 MB and O(n²) shifting; 450k
  (45 sources × 10k) ≈ 0.9 GB, likely OOM before the queue drains.
- **Resolution:** ring buffer with head index and heap `ids` sized to `count`
  (`src/tgf.h:37-42`, `src/forward.c:3-20`, `130-152`); FIFO, delay gate,
  one-per-tick, and the 256-id cap preserved. 03 §5 refreshed; no observable
  pacing change.

### P1

#### TD-06 — No flood-wait / backoff / rate-limit handling — **ADDRESSED (Step 4.3)**
- **Evidence (pre-fix):** no `retry_after` or `429` inspection anywhere.
- **Impact:** Telegram rate limits turned into permanent loss via TD-01.
- **Resolution:** 429 parses `retry after N` (default 5 s, min 1 s), pauses
  all dispatch until `now + N`, re-queues without consuming retry budget;
  pause is uncapped by design (03 §7). Other errors use the bounded retry
  budget.

#### TD-07 — Source resolution failures are silent beyond one line — **ADDRESSED in Step 4.1**
- **Evidence:** `src/loop.c:43-59`; failed sources keep `chat_id = 0` and are
  skipped by `src/poll.c:9-10`.
- **Impact:** operator cannot tell which sources are dead; no retry; no summary.
- **Fix gate:** decide fail-fast vs. degrade-with-warning; amend 01 §4.
- **Resolution:** Step 4.1 — failed sources summary printed; all-failed or empty sources now fatal (exit 1); partial failures continue with warning summary. Restored 2026-11-19 (see TD-05); summary format pinned in 01 §4.

#### TD-08 — Auth failures are not handled — **ADDRESSED**
- **Evidence:** `src/auth.c:60-100` handles only four wait states; `on_error`
  (`src/loop.c:79-102`) only printed auth submission errors and never re-prompted;
  `request_id_from_extra` did not recognize `auth_params`/`auth_phone`/
  `auth_code`/`auth_pw` extras.
- **Impact:** wrong code/password left TDLib waiting and the process idle.
- **Resolution:** spec 01 §2 amended (re-prompt/abort policy). `auth_reprompt`
  (`src/auth.c`) re-emits the matching `TGF_EV_AUTH_STATE` so the frontend
  re-prompts phone/code/password; `auth_params` (`setTdlibParameters`) failure
  is fatal (exit 1). `request_id_from_extra` (`src/loop.c`) now recognizes
  auth extras so the `on_error` auth branches are reachable. QR/login/
  device-confirmation states remain unhandled (TD-15).

#### TD-09 — Fixed caps and silent truncation — **PARTIALLY ADDRESSED (Step 4.5)**
- **Evidence:** `MAX_SEQ_TRACKER 128` (`src/tgf.h:16`), `MAX_FWD_IDS 256`
  (`src/tgf.h:33`), reply/album arrays 256 (`src/forward.c`), 8 KiB request
  buffer (`src/transport.c:9`), 10k page with no pagination in live mode
  (`src/tgf.h:14`, `src/poll.c:13-14`), `num_sources` unbounded.
- **Resolution:** album grouping splits >256-member albums into multiple
  ascending jobs (stack overflow fixed, no loss); `transport_send` no longer
  sends truncated JSON (warns and returns); tracker-full and history-page-full
  warnings added (04 §2.5, 02 §1.2).
- **Residual:** >255 reply children still marked-not-forwarded (rare); live
  mode has no pagination (>10k between polls missed, warned); the 128-chat
  tracker cap and 256-id job cap remain hard limits. Pagination/dynamic
  structures are Step 5.

#### TD-10 — Global mutable state and a god header
- **Evidence:** 30 `extern` declarations in `tgf.h` before Step 1b
  (historical; the current header has no `extern`s);
  every module read and wrote them; `tgf.c` owned all behavior. Resolved for
  the config slice (Step 1a), the runtime slice (Step 1b), the remaining seams
  (Steps 1c–1f), and the Step 2 split into `src/`; the header is still one
  `src/tgf.h`.
- **Impact:** no module can be tested alone; changes have unbounded blast
  radius.
- **Structural fix:** `Config` and `Runtime` structs passed explicitly,
  module-private state, header split per module. No behavior change.

#### TD-12 — Errors are strings; reporting policy is ad hoc — **ADDRESSED**
- **Evidence:** every failure is `ui_status("…")`; exits mix `fprintf` and
  silent returns (`src/config.c:9-80`, `src/main.c:53-69`); one-slot
  `status_msg` (`src/tgf.h:173`, `src/ui.c:104-108`).
- **Impact:** no error taxonomy, no counters, no reliable operator feedback,
  lost messages between refreshes.
- **Resolution:** typed result codes (`tgf_status`, `core/tgf_core.h:27-35`)
  and one reporting sink (`ui_status`/`ui_oom`, `src/core.c:62-76`) are in
  place; `tgf_config_load`/`tgf_config_save` return `tgf_status` with
  `tgf_config_error()` (`src/core_config.c`). Per the register's own guidance,
  the exact current text/streams are preserved until a UI spec changes them:
  one-slot `status_msg` and startup `fprintf` in `main.c` remain as-is.

#### TD-17 — Test coverage is partial; CI added
- **Evidence:** `tests/test_main.c` + `tests/test_e2e.c` + `./nob test` cover
  grouping/order/caps, dedupe add/has/expire/prune (including TD-04 chain
  repair and TD-29 malformed-line skip), tracker round-trip and capacity,
  dispatch tagging/pacing, the config table from 05 §2, resolution
  cursor/summary/handler behavior, history-handler filtering, backfill
  completion heuristics A/B + reset-without-done, and forward/error dispatch
  paths (flood wait 429, permanent drop 400/403, transient retry/drop,
  auth_params fatal, auth_phone/code/password re-prompt, resolve_dest fatal).
  `request_id_from_extra` now recognizes `auth_params`/`auth_phone`/
  `auth_code`/`auth_pw` extras so auth error routing in `on_error` is
  reachable and covered by `tests/test_e2e.c`. Missing: UI tests and a
  Windows test story. The test and sanitize targets are POSIX-only.
- **Impact:** UI and main-loop dispatch error paths can now be
  regression-tested automatically; UI tests and Windows test story remain.
- **Structural fix (remaining):** UI tests, and a Windows test story for the
  test target. Done: ASan/UBSan CI job (`.github/workflows/ci.yml`),
  `./nob sanitize`, backfill/handler tests, dispatch/error e2e tests.

#### TD-19 — OOM and silent-failure paths — **ADDRESSED**
- **Evidence:** `src/history.c:12` (rehash failure returns without resizing),
  `src/history.c:96-97` (drop), `src/forward.c:7` (job dropped),
  `src/tracker.c:116` (pending drop), `src/tracker.c:26` (save failure ignored),
  `src/config.c:19-22` (empty config exits silently).
- **Impact:** partial state, potential full-table probe loop, silent loss.
- **Resolution:** `ui_oom` (`src/ui.c:110-113`) routes every OOM status through
  `ui_status` with the exact prior texts; history/tracker/forward/poll use it.
  `src/config.c` keeps its `fprintf(stderr)` contract. The rehash-failure
  probe risk and silent save failures remain (behavior unchanged when memory
  is available).

#### TD-20 — Credential files and permissions — **ADDRESSED**
- **Evidence:** `config.json`, `config.bak` contain a live API hash; created
  with umask defaults; both gitignored (`.gitignore:8,10`).
- **Impact:** readable by other local users; duplicated secret on disk.
- **Resolution:** spec 05 §7 amended to require `chmod 600` on `config.json`
  and `config.bak` before first use, to delete `config.bak` if present, and to
  note `tgf_config_save` writes with mode `0600` (`src/core_config.c:213`).
  `config.bak` is not created by any source file; `.gitignore` covers `*.bak`.
  Specs use placeholders only (`YOUR_API_HASH`, `dummy`, `x`, `y`, `h`).

#### TD-27 — History rewrite is not crash-safe — **ADDRESSED (Step 4.4a)**
- **Evidence (pre-fix):** prune opened the file with `"w"` and rewrote it.
- **Impact:** crash/power loss during prune left a truncated or empty dedupe
  log → duplicates.
- **Resolution:** prune writes `<history_file>.tmp` + `rename`
  (`src/history.c:104-133`); 02 §3.5 and 05 §3.1 amended. Behavior-preserving
  for normal operation.

#### TD-29 — Uninitialized key on corrupt history lines — **ADDRESSED (Step 4.2)**
- **Evidence (pre-fix):** `sscanf` could write nothing for a whitespace-only
  line and the uninitialized `key` was hashed.
- **Impact:** undefined behavior on a corrupted or hand-edited file.
- **Resolution:** load skips lines where `sscanf` returns < 1
  (`src/history.c:42`); 02 §3.2 and 05 §3.1 amended; behavior change only for
  invalid input.

### P2

#### TD-11 — Dedupe key mismatch between read and write — **ADDRESSED**
- **Evidence:** read used the message’s `chat_id` (`src/poll.c`), write used
  `src_chat_id` (`src/forward.c:207`).
- **Impact:** none for channel posts; incorrect dedupe if TDLib ever returned a
  differing chat id.
- **Resolution:** dedupe read side normalized on `src_chat_id` (`src/poll.c`),
  matching the write side; 02 §2.2 amended; regression test
  `test_history_dedupe_uses_src_chat_id` added. Behavior unchanged for channel
  posts (message `chat_id` == `src_chat_id`).

#### TD-13 — Unreconciled boundaries — **ADDRESSED**
- **Evidence:** album grouping is per batch (`src/forward.c:124-149`); cutoff uses
  message date (`src/poll.c:138`) while dedupe expiry uses enqueue time
  (`src/history.c:69`).
- **Impact:** split albums; a message can be inside the window yet have an
  expired dedupe entry.
- **Resolution:** spec 02 §4 amended — grouping unit is batch-scoped (intentional,
  TD-13 resolved); cutoff uses message date basis and dedupe expiry uses enqueue
  time basis; both independent by design. No code change required.

#### TD-14 — Conflated feature flag and permissive CLI — **ADDRESSED (Step 4.6)**
- **Evidence (pre-fix):** `enable_sequential_forwarding` controlled both
  backfill and sorting; any argv disabled the dashboard and only `-d` enabled
  debug, so typos silently changed UI mode.
- **Resolution:** new `enable_ordering` config key (05 §2) enables sorting
  without backfill (04 §1, 03 §2); `main` validates argv (only no-arg or `-d`)
  and prints `Usage: … [-d]` + exit 1 otherwise (06 §1).
- **Residual:** the dashboard state model is still TD-23.

#### TD-15 — Unhandled TDLib auth states — **ADDRESSED**
- **Evidence:** no branches for QR, registration, other-device confirmation,
  logout, closed (`src/auth.c:18-72`).
- **Impact:** inert process on those flows.
- **Resolution:** spec 01 §2 amended. `authorizationStateWaitQrCode`,
  `WaitRegistration`, `WaitOtherDeviceConfirmation` now emit `auth_qr`/
  `auth_registration`/`auth_other_device` events instead of being inert;
  `authorizationStateClosing` treated as `TGF_AUTH_CLOSING`. `LoggingOut` and
  `Closed` already handled. New enum values added to `tgf_auth_state`
  (`core/tgf_core.h`). E2e tests cover all four states (`tests/test_e2e.c`).

#### TD-16 — cJSON numeric precision and key casing — **ADDRESSED**
- **Evidence:** `cJSON_GetInt64` casts `valuedouble` (`src/tgf.h:110-116`);
  `cJSON_GetObjectItem` is case-insensitive (`cJSON.c:1983-1986`).
- **Impact:** `media_album_id` above 2^53 loses precision; config keys match
  unexpectedly.
- **Resolution:** spec 05 §2 amended — config keys now case-sensitive via
  `cJSON_GetObjectItemCaseSensitive` in `src/config.c` and `src/core_config.c`.
  Numeric precision note retained for `api_id` cast from `double`; parsing ids
  from raw text is Step 5 work.

#### TD-18 — Documentation and packaging drift — **ADDRESSED**
- **Evidence (pre-fix):** README said GPLv2 while `LICENSE` is GPLv3;
  “no system deps” ignored ncurses/CMake; `config.json.example` was invalid
  JSON (comment, unquoted `api_id`) and omitted `history_window_hours`.
- **Impact:** first-run failure and wrong expectations.
- **Resolution:** README license/deps/requirements/contributing corrected;
  example is valid JSON with all keys; 05 §2/§7/§8 amended. Version badge
  left at 1.3.1 — bumping/tagging is a release action (CONTRIBUTING).

#### TD-21 — Windows build probe and path assumptions — **ADDRESSED**
- **Evidence:** `nob.c:50-55` redirects to `/dev/null` under `cmd.exe`;
  `check_system_td` lists only Linux paths (`nob.c:25-30`); rpath uses
  `$ORIGIN` (`nob.c:213`).
- **Impact:** Windows/macOS builds are unverified and may fail before
  compiling.
- **Resolution:** spec 07 §4/§5/§6 amended. `cmake_available()` uses `nul` on
  Windows (`nob.c:50-55`); `check_system_td()` checks `tdjson.dll`/`tdjson.lib`;
  `build_gui()` returns an error on Windows; supported platforms documented.

#### TD-22 — Reply parent duplication — **ADDRESSED**
- **Evidence:** the parent id was injected into the child job but the parent was
  not marked grouped (`src/forward.c`).
- **Impact:** duplicate parent in the destination when the parent is in the
  same batch or was forwarded earlier.
- **Resolution:** spec 03 §3 amended. `group_batch` now marks the reply parent
  grouped when present in the same batch (`src/forward.c`), and omits the
  parent from the child's reply-chain job if already grouped. Regression tests
  `test_reply_chain_and_parent_duplicate` and
  `test_reply_parent_before_child_ascending` added to `tests/test_main.c`.
  Behavior changed: parent is no longer duplicated in the destination.

#### TD-23 — Dashboard UX — **DEFERRED (needs UI spec)**
- **Evidence:** literal `ACTIVE` (`src/ui.c:59`), last-source-only line
  (`src/ui.c:62`, `63`), one status slot (`src/ui.c:64-67`), no resize handling, full
  `clear()` every second.
- **Impact:** misleading liveness, lost errors, poor small-terminal behavior.
- **Fix gate:** UI spec (state model, log region, resize). Current behavior is
  fully documented in spec 06 §3.2. No code change without a UI spec.

#### TD-24 — Dead and vestigial code — **PARTIALLY ADDRESSED**
- **Evidence (remaining):** `last_date` written but never read (`src/tracker.c`; part of `seq_tracker.txt` storage format per 05 §4.1 — removing it requires a spec amendment); `config_free` (`src/config.c:82-92`) used only by tests while production frees the same fields by hand (`src/main.c:63-67`); `last_msg_id` IS read by `backfill_progress` (`src/core.c:169-172`) so it is not dead.
- **Removed:** `pending_req`, the `on_update` auth path, the unreachable handler error branches, the normal-path `batch_oldest_id` write, and the vestigial `(void)msg_id; (void)date;` casts in `tracker_store_set` (`src/tracker.c:36-37`).
- **Impact:** misleading readers, dead state, harder refactor.
- **Structural fix (remaining):** remove the rest after confirming routing; no behavior change.

#### TD-26 — Blocking auth input and signal handling quality — **ADDRESSED**
- **Evidence:** `fgets` inside handlers (`src/auth.c:35-58`); `signal()` not
  `sigaction` (`src/main.c:54-55`); up to 1 s shutdown latency.
- **Impact:** no cancellation, slow shutdown, prompt can outlive SIGINT.
- **Resolution:** spec 01 §2.4 amended. `src/main.c` now uses `sigaction`
  (no `SA_RESTART`, so `fgets`/syscalls stay interruptible) instead of `signal`;
  auth input is decoupled from the receive loop via `pending_auth` state and
  non-blocking `select()` on stdin (`try_submit_pending_auth`, `src/main.c:23-54`).
  Same user-visible prompts. The loop keeps ticking while waiting for input.

#### TD-28 — CWD-relative, hardcoded paths — **DEFERRED (needs path-resolution spec)**
- **Evidence:** `config.json` (`src/main.c:33`), `tdlib_db`/`tdlib_files`
  (`src/auth.c:24-25`), `seq_tracker.txt` (`src/tracker.c:4`), default
  `history.txt` (`src/config.c:46`).
- **Impact:** running from another directory creates a second profile; no
  service-friendly layout.
- **Fix gate:** path resolution/`--config` feature spec. Current behavior
  (CWD-relative) is documented in spec 05 §1. No code change without a spec.

#### TD-30 — GUI: source/queue lists rebuilt instead of updated in place — **PARTIALLY ADDRESSED**
- **Spec clauses:** 09 §4 (GUI-020).
- **Evidence:** `src/gui/page_dashboard.c`, `src/gui/page_sources.c` clear and
  re-append `GtkListBox` rows on `SOURCE_STATE`; the dashboard queue list is
  also rebuilt on `QUEUE`. `GtkListBox` is used instead of `GListStore` +
  `GtkListView` + `GtkSignalListItemFactory`. The log is rendered into a
  `GtkLabel` from the ring (GUI-098), not a list.
- **Impact:** widget churn; no correctness impact at v1 scale (64 sources,
  200 log lines rendered).
- **Resolution:** added `prev_source_count`/`prev_queue_len` dirty tracking
  (`src/gui/pages.h:28-29`, `src/gui/page_dashboard.c:88-90`, `148-150`)
  to skip list-box rebuilds when source count or queue length is unchanged.
  Full `GListStore` + `GtkListView` + `GtkSignalListItemFactory` migration
  remains for a later GUI pass.

#### TD-31 — GUI: log ring cap is 256, not the specified 2000 — **ADDRESSED**
- **Spec clauses:** 09 §4 (GUI-021).
- **Evidence:** `TGF_GUI_MAX_LOG` in `src/gui/gui.h`.
- **Impact:** fewer retained lines under heavy traffic; memory stays bounded
  either way.
- **Resolution:** raised `TGF_GUI_MAX_LOG` from 256 to 2000
  (`src/gui/gui.h:10`).

#### TD-32 — GUI: no instance lock on `tdlib_db/` — **ADDRESSED**
- **Spec clauses:** 09 §14, GUI-074.
- **Evidence:** no lockfile/PID check; a second GUI (or GUI + CLI) against the
  same `tdlib_db/` is only stopped by TDLib's own DB lock.
- **Impact:** two frontends can fight over one session; not silent data loss.
- **Resolution:** spec 10 §8 amended with PID/lockfile mechanism
  (`tdlib_db/tgf.lock`, stale-lock detection via `kill(pid, 0)`, clear error
  message on contention). `src/main.c` acquires the lock before `tgf_start`
  and releases it on shutdown (`acquire_instance_lock`/`release_instance_lock`).

#### TD-33 — GUI: `AdwEntryRow` not usable for text input on this libadwaita
- **Spec clauses:** 09 §2, §5.3 (GUI-120..124).
- **Evidence:** the installed libadwaita 1.10 header has no text accessors on
  `AdwEntryRow`; `src/gui/page_settings.c` and `src/gui/page_signin.c` use
  `GtkEntry` (with `gtk_editable_get_text/set_text`).
- **Impact:** look-and-feel differs from the canvas for the settings/sign-in
  text fields.
- **Resolution:** when a libadwaita with text accessors is required, swap the
  rows and keep the same validation/preview logic.

## 3. Structural refactor plan (Phase 3)

Rules: each step compiles, passes the lint gate, and preserves every scenario
in 00–07. No behavior fixes ride along. Any spec edit in this phase is a sign
the step is too large.

### Step 0 — Freeze (done)
- `./nob test` added (`tests/test_main.c`, ASan/UBSan, temp CWD, no TDLib).
- Covered behavior, locked in as assertions:
  - `process_msgs`: wire order, sequential asc/desc, reply chains and parent
    duplication, album grouping/ordering/split, child and queue caps, enqueue
    marking;
  - `history.c`: add/has, window expiry, prune with probe-chain repair
    (TD-04 fixed), malformed-line skip at load (TD-29 fixed);
  - `tracker.c`: 3/4/5-field load, save round-trip, 128-entry cap, pending
    append/flush;
  - dispatch: `forwardMessages` payload, single/batch tags, delay gate;
  - resolution: `resolve_next` cursor/requests, `resolve_source_handle`,
    partial-failure WARNING summary, `resolve_dest_handle`, `getme_handle`
    (fatal exit paths are manual-only, SC-01-03/04/05);
  - history handler: normal-path filters (id-zero/dedupe/cutoff), wire order,
    empty no-op, sequential status; backfill collection/paging, echo skip,
    no-dedupe collection, completion A/B, reset-without-done, total-zero,
    straddle.
- Done (2026-11-19): backfill completion heuristics (04 §3.4–3.5) and the
  history handler are locked in by the characterization suite (`src/poll.c`
  is linked into `tests/tgf_tests`).
- `specs/acceptance.md` added: 60-scenario manual checklist for TDLib, UI,
  file, and restart behavior that unit tests cannot cover.
- Changing any existing assertion is a behavior change: amend the owning spec
  in the same change.

### Step 1 — Seams (no file moves yet)
1. **Done:** `Config` + `config_load(path, out)` in `config.c`/`config.h`;
   `tgf.c` keeps a thin `load_config` adapter that copies the values into the
   `Runtime` config. Messages, defaults, alloc/free rules, and exit behavior
   are unchanged; 12 config tests follow 05 §2.
2. **Done (Step 1b):** `Runtime` struct holding the current globals; `tgf.c`
   holds the single static `Runtime`, history/tracker/forward take
   `Runtime *`, and `set_status`/`transport_send` keep their signatures reading the
   static `Runtime`. No behavior change; tests hold a static `Runtime`.
3. **Done:** storage interfaces `history_store_*` (`load/add/has/prune`) and
   `tracker_store_*` (`load/save/get/set/pending`) with today’s formats.
4. **Done:** transport `transport_send(rt, client, type, payload, RequestId)`
   plus a handler registry (`handler_for`, `src/loop.c:24-33`); `request_extra`
   translates `RequestId` back into the exact `@extra` strings on the wire
   (`src/tgf.h:93-108`). `transport_destroy` wraps client shutdown.
5. **Done:** pure grouping `group_batch(msgs, count, order) -> GroupResult`,
   reproducing qsort behavior, ascending intra-job ids, caps, and parent
   duplication.
6. **Done:** output sink `Ui` vtable (`ui_init`, `ui_status`, `ui_oom`,
   `ui_forwarded`, `ui_refresh`) with stderr and ncurses implementations.

### Step 2 — Split translation units
```
src/main.c        startup, loop, scheduling, shutdown
src/config.c      load/validate
src/auth.c        auth state machine + prompts
src/resolve.c     destination/source resolution
src/poll.c        poll request + history response
src/forward.c     grouping + queue (no globals)
src/history.c     dedupe store
src/tracker.c     sequential store
src/transport.c   TDLib JSON client wrapper
src/ui.c          status + dashboard
src/tgf.h         shared types only (Config, Runtime, ids)
```
Update `nob.c` source list; keep the same binary name and CLI.

**Done:** all ten modules plus `src/tgf.h` exist; `nob.c` compiles them with
`-I.`/`-Isrc`; `tests/test_main.c` stubs `transport_send`/`transport_destroy`/
`ui_status`/`ui_oom`/`ui_forwarded`. No behavior change; 308 checks pass.

### Step 3 — Structural cleanups (behavior-preserving) — **mostly done**
- Done: dead code removed (TD-24, partial — see register).
- Done: each response parsed once; handlers receive `cJSON *root` (auth still
  uses the raw string).
- Done: ring-buffer queue with head index and heap id payloads (TD-25),
  preserving FIFO order, pacing, and 256-id semantics.
- Done: `ui_oom` single failure path with the same status texts (TD-19).
- Done: `./nob sanitize` (ASan/UBSan) and `.github/workflows/ci.yml` (TD-17).
- Remaining: optional const-correctness/style cleanup of the cppcheck findings
  (07 §8); dispatch/UI tests and a Windows test story (TD-17).

### Step 4 — Behavior changes, one spec at a time
Order chosen by user risk:

1. **Done (Step 4.1, restored 2026-11-19):** resolution fail-fast/visible errors (TD-05, TD-07).
2. **Done (Step 4.2):** prune rehash + malformed-line rejection (TD-04,
   TD-29) — fixes duplicate forwards.
3. **Done (Step 4.3):** at-least-once delivery — in-flight slot, bounded
   retry, flood-wait pause (TD-01 partial, TD-06). Marking stays at enqueue;
   durability completes the guarantee in Step 4.4.
4. **Done (Step 4.4a/b):** durable queue + crash-safe history rewrite +
   durable pending journal (TD-03, TD-27, TD-02).
5. **Partially done (Step 4.5):** album split + truncation guard + cap
   warnings (TD-09). Reply-child excess and live pagination remain (Step 5).
6. **Partially done (Step 4.6):** flag/CLI split (TD-14 addressed).
   Dashboard states (TD-23) remain.

### Step 5 — Feature work
Only after the above: real-time updates, config paths, multi-destination,
filters — each with its own spec.

## 4. Behavior we must preserve until a spec says otherwise

These look like bugs but are the current contract. Removing them during the
structural refactor would violate Phase 2:

1. Dedupe at enqueue (TD-01).
2. Backfill bypasses dedupe (04 §3.2).
3. Reply parent included without marking/deduping it (TD-22).
4. Batch ordering `asc`/`desc`, but ascending inside reply/album jobs (03 §2).
5. Silent config defaults (05 §2).
6. One-job-per-tick pacing and integer-second delay (03 §5).
7. One-slot status line overwritten on the next refresh (06 §2.1).
8. CWD-relative paths (TD-28).
9. Backfill completion heuristics A/B and the "reset cursor without done"
   branch (04 §3.5).
10. ~~Literal `ACTIVE` and last-source-only dashboard (TD-23)~~ — amended in Step 4.1: dashboard doesn't start on resolution failure.
11. ~~Exit codes 0/1 and the exact status strings (06 §5)~~ — amended in Step 4.1: new exit-1 paths for resolution failures.

## 5. Definition of done for any debt item

- Owning spec amended first (or a new spec added).
- Build (`./nob`) and the narrow lint command pass.
- New/updated tests cover the changed clause, including the failure path.
- The relevant acceptance scenarios were run and their output recorded in the
  change description.
- If behavior changed, the before/after is visible in the spec diff.

## 6. Amendment log

| Date | Change |
|---|---|
| 2026-11-17 | Baseline register created |
| 2026-11-17 | Refreshed `tgf.c` citations to the working-tree `Runtime` refactor; added `config_free` to TD-24; corrected the test count in TD-17 |
| 2026-11-17 | Step 2: split into `src/`; refreshed citations; marked Step 2 done |
| 2026-11-18 | TD-19 design: add `ui_oom(const char *msg)` in `src/ui.c` (declared in `src/tgf.h`) that calls `ui_status(msg)`; replace all `ui_status("OOM: ...")` calls in `src/forward.c`, `src/history.c`, `src/tracker.c`, `src/poll.c` with `ui_oom("OOM: ...")` preserving exact status text. `src/config.c` keeps its own `fprintf(stderr)` contract (tested separately). |
| 2026-11-19 | Step 3 marked mostly done (TD-19/TD-25 addressed, TD-24 partial, TD-17 CI + sanitize + resolve tests); Step 4.1 restored after loss in the seam rewrite (fatal resolution + clean client destroy + dashboard gate); fixed `resolve_dest` misrouting in `request_id_from_extra`; 42 tests / 175 checks; refreshed citations |
| 2026-11-19 | Step 4.2 done (TD-04 prune rehash, TD-29 load guard); TD-18 docs fixed; 02/05 amended first; tombstone-hole test assertion flipped to the fixed contract |
| 2026-11-19 | Step 3 leftover done: backfill completion + history-handler characterization tests (src/poll.c linked into the suite); 68 tests / 275 checks; no behavior change |
| 2026-11-19 | Step 4.3 done: at-least-once delivery (03 §5-§10, 02 §3.4, 00 §8/§9, 01 §6 amended first); TD-01 partial, TD-06 addressed; restart loss remains TD-03 |
| 2026-11-19 | Step 4.4a done: durable forward queue (05 §5) + crash-safe history prune (TD-03, TD-27 addressed); 05 sections renumbered; TD-02 remains (4.4b) |
| 2026-11-19 | Step 4.4b done: durable pending journal seq_pending.txt (05 §4.3, 04 amended); TD-02 addressed; Step 4.4 complete |
| 2026-11-19 | Step 4.5 done (partial): album split fixes stack overflow, truncation guard, tracker/page-full warnings (TD-09 partial); reply excess + pagination remain |
| 2026-11-19 | Step 4.6 done (partial): enable_ordering flag split + argv validation (TD-14 addressed); TD-23 dashboard states remain |
| 2026-11-21 | GUI implemented: `./nob gui` / `./nob run-gui` build `tgf-gui` (09 §11, GUI-040..043); verified headless with Xvfb against a scratch config; debt TD-30..TD-33 registered |
| 2026-11-22 | Dashboard artboard port (09 GUI-098/GUI-099): TD-30 evidence updated for the queue list and the label-rendered log; no new debt, TD-31..TD-33 unchanged. |
| 2026-11-30 | TD-11 addressed: dedupe read key normalized on `src_chat_id` (spec 02 §2.2); regression test `test_history_dedupe_uses_src_chat_id` added; `src/poll.c` no longer reads the message `chat_id` field for dedupe. |
| 2026-11-30 | TD-20 addressed: spec 05 §7 now requires `chmod 600` on `config.json`/`config.bak`, directs deletion of `config.bak` if present, notes `tgf_config_save` writes with mode `0600`. |
| 2026-11-30 | TD-08 addressed: auth phone/code/password submission errors re-prompt the same input via `auth_reprompt`; `setTdlibParameters` failure is fatal (exit 1); spec 01 §2 amended. |
| 2026-11-30 | TD-08 completed: `request_id_from_extra` (`src/loop.c`) now recognizes `auth_params`/`auth_phone`/`auth_code`/`auth_pw` extras, making the `on_error` auth re-prompt/fatal branches reachable. |
| 2026-11-30 | TD-17 advanced: `tests/test_e2e.c` gains 7 error-path tests (forward flood wait 429, permanent drop 400/403, transient retry/drop, auth_params fatal, auth_phone re-prompt, resolve_dest fatal); `request_id_from_extra` auth extras covered. |
| 2026-11-30 | TD-15 addressed: `authorizationStateWaitQrCode`/`WaitRegistration`/`WaitOtherDeviceConfirmation` emit `auth_qr`/`auth_registration`/`auth_other_device` events; `authorizationStateClosing` treated as `TGF_AUTH_CLOSING`; new `tgf_auth_state` enum values; e2e tests cover all four states. |
| 2026-11-30 | TD-17 advanced further: `tests/test_e2e.c` gains 5 auth-state tests (qr code, registration, other device, closing); `push_auth_state` helper added. |
| 2026-11-30 | TD-12 addressed: typed result codes (`tgf_status`, `core/tgf_core.h:27-35`) and single reporting sink (`ui_status`/`ui_oom`, `src/core.c:62-76`) are in place; `tgf_config_load`/`save` return `tgf_status` with `tgf_config_error()` (`src/core_config.c`). One-slot `status_msg` and startup `fprintf` preserved per register guidance until a UI spec changes them. |
| 2026-11-30 | TD-24 partial cleanup: removed vestigial `(void)msg_id; (void)date;` casts from `tracker_store_set` (`src/tracker.c`); `last_msg_id` confirmed read by `backfill_progress` (`src/core.c:169-172`); `last_date` dead write retained as part of `seq_tracker.txt` storage format (05 §4.1). |
| 2026-11-30 | TD-22 addressed: reply parent marked grouped when present in the same batch; parent omitted from child's reply-chain job if already grouped; no parent duplication. Spec 03 §3 amended; regression tests added to `tests/test_main.c`. |
| 2026-12-01 | TD-13 resolved: grouping unit defined as batch-scoped; cutoff uses message date basis and dedupe expiry uses enqueue time basis; both independent by design. Spec 02 §4 amended; preserve-list item 4 removed. |
| 2026-12-01 | TD-16 addressed: config keys now case-sensitive via `cJSON_GetObjectItemCaseSensitive` in `src/config.c` and `src/core_config.c`; spec 05 §2 amended. Numeric precision note retained for `api_id` cast from `double`. |
| 2026-12-01 | TD-21 addressed: `cmake_available()` uses `nul` on Windows (`nob.c:50-55`); `check_system_td()` checks `tdjson.dll`/`tdjson.lib`; `build_gui()` returns error on Windows; spec 07 §4/§5/§6 amended. |
| 2026-12-01 | TD-26 addressed: auth input decoupled from receive loop via `pending_auth` state and non-blocking `select()` on stdin (`try_submit_pending_auth`, `src/main.c:23-54`); `sigaction` replaces `signal` (`src/main.c:92-100`); spec 01 §2.4 amended. |
| 2026-12-01 | TD-31 addressed: `TGF_GUI_MAX_LOG` raised from 256 to 2000 (`src/gui/gui.h:10`). |
| 2026-12-01 | TD-30 partially addressed: added dirty tracking (`prev_source_count`/`prev_queue_len`) to skip list-box rebuilds when unchanged; full `GListStore`+`GtkListView` migration remains. |
| 2026-12-01 | TD-32 addressed: instance lock on `tdlib_db/` implemented — `tdlib_db/tgf.lock` PID/lockfile acquired before `tgf_start`, released on shutdown; stale locks detected via `kill(pid, 0)`; clear error message on contention. Spec 10 §8 amended; `src/main.c` implements `acquire_instance_lock`/`release_instance_lock`. |
