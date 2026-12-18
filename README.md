<div align="center">
  <img src="tgf-banner-logo.svg" width="640" alt="TGF - Telegram Feed" />
  <h1>TGF - Telegram Feed</h1>

  <p><strong>Open-source Telegram content forwarding bot written in C</strong></p>

  <p>
    <img src="https://img.shields.io/badge/version-1.4.0-blue" alt="version" />
    <img src="https://img.shields.io/badge/GPL-3.0%20license-blue" alt="GPL-3.0 license" />
  </p>
</div>

TGF monitors Telegram channels and automatically forwards new messages to a destination channel. Lightweight, written in C, no *bloat*. Ships two frontends over one core: a terminal dashboard (`./tgf`) and a GTK4 desktop app (`./tgf-gui`).

## Features

- **Multi-source** – Forward from many channels into one
- **Reply chains** – Forwards replies together with their parent messages
- **Media albums** – Groups album messages and forwards them as a batch
- **Deduplication** – Tracks forwarded messages so nothing is sent twice
- **Configurable delay** – Set a delay between forwards to avoid rate limits
- **History window** – Only forward messages from the last N hours
- **Sequential forwarding** – Collects all history first, then forwards messages in chronological order (asc/desc)
- **Backfill resume** – Persists scan state across restarts so no messages are missed
- **Terminal dashboard** – Live terminal UI showing status (disable with `-d`)
- **GTK4 desktop app** – Live dashboard, source management, config editor with live preview, and a first-run setup + sign-in wizard (`./tgf-gui`)
- **Vendored TDLib** – TDLib is vendored and built from source by the build script (CMake only to build TDLib)

## Requirements

- GCC or Clang
- ncurses development library (terminal app)
- GTK4 and libadwaita (desktop app only, Arch: `gtk4` `libadwaita`; `pkg-config` needed)
- A [Telegram API ID and hash](https://my.telegram.org/apps)
- CMake (only when TDLib has to be built from source; the build script does this automatically on the first build)

## Quick Start

```bash
git clone https://github.com/Hadi493/tgf-c.git
cd tgf-c

gcc -o nob nob.c
./nob          # terminal app: ./tgf
./nob gui      # desktop app:  ./tgf-gui
./nob test     # run the test suites (ASan/UBSan)
```

The desktop app opens a first-run setup window when no `config.json` exists, and
creates it on save. The terminal app asks for your API ID, API hash, source
channels, and destination channel, then writes `~/.config/TGF/config.json`
(mode `0600`). Without a terminal it writes a placeholder config instead and
asks you to edit it.

**Upgrading from an older build:** the product name is now upper case, so the
profile moved. Move the old directories once to keep your config and session:

```sh
mv ~/.config/tgf ~/.config/TGF
mv ~/.local/state/tgf ~/.local/state/TGF
```

## Configuration

The app resolves its config at `~/.config/TGF/config.json`
(`%APPDATA%\TGF\config.json` on Windows), or at `$TGF_CONFIG_PATH` if set.
State files (history, tracker, TDLib session) live in
`~/.local/state/TGF/`, or `$TGF_STATE_DIR` if set. Edit the resolved
`config.json`:

```json
{
    "api_id": 123456,
    "api_hash": "YOUR_API_HASH",
    "source_channels": ["@channel1", "@channel2"],
    "disabled_channels": [],
    "dest_channel": "@me",
    "history_file": "history.txt",
    "forward_delay_sec": 10,
    "enable_sequential_forwarding": true,
    "sequence_direction": "asc",
    "history_window_hours": 24
}
```

| Field | Description |
|---|---|
| `api_id` / `api_hash` | From [my.telegram.org](https://my.telegram.org/apps) |
| `source_channels` | Channels to monitor |
| `disabled_channels` | Optional list of channels to keep configured but skip (default: `[]`) |
| `dest_channel` | Where to forward (`@me` for Saved Messages) |
| `history_file` | Dedupe log name; relative names live in the state directory (default: `history.txt`) |
| `forward_delay_sec` | Seconds between forwards (default: 1) |
| `enable_sequential_forwarding` | Enable sequential (ordered) forwarding (default: false) |
| `sequence_direction` | Sort order: `"asc"` (old→new) or `"desc"` (new→old) (default: asc) |
| `history_window_hours` | Only forward messages newer than this (default: 24, `0` = all) |

## Usage

```bash
./tgf            # terminal app – live dashboard
./tgf -d         # debug mode – status lines on stdout, no dashboard
./tgf-gui        # desktop app (./nob run-gui builds and launches it)
```

On first run the app asks for your phone number, verification code, and 2FA password (if enabled). The session is cached in the TDLib state directory (`~/.local/state/TGF/tdlib_db/`). In the desktop app, sign-in lives on the **Session** page, and the bot only connects once you press **Start bot**.

## License

[GNU GPLv3](LICENSE)

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for setup, code style, the build and test gates, and the PR checklist. Behavior changes should come with a test and a README update where relevant.
