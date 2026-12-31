# TatoTerm

A cross-platform operations tool that puts **connecting to servers, transferring files, opening remote desktops, reading documentation and asking AI** into one window. Built with Qt 6 / C++, it runs as a single tray-resident process and requires **no server-side agent**.

[简体中文](README.md) | **English**

![TatoTerm main window](docs/images/overview-en.png)

## What problem it solves

Once you connect to a server, the work is usually scattered across five different tools: a terminal for commands, an FTP client for files, a remote-desktop client for Windows, a notes app for procedures, a browser for documentation, and an AI website for errors. TatoTerm puts them in one window and reuses **the SSH connection you already have** wherever possible—system detection, session monitoring and port forwarding do not require installing anything on the target host.

## Features

### Connection management

- Local SQLite storage with group tree, tags, favorites, search, and sorting by recent use or name;
- Connection types: **local terminal / SSH / RDP / VNC / SPICE**;
- Jump hosts and proxies (SOCKS5 / HTTP CONNECT); host-key TOFU, change blocking and a local audit log;
- Passwords and private-key passphrases are stored in the system keychain (Linux Secret Service / Windows Credential Manager); they are never written in plain text and are not synced;
- After an SSH connection, detect the target OS (distribution / kernel / architecture / package manager / container) and show its distribution icon in the list. RDP/VNC/SPICE show a protocol icon and remote identity (certificate CN / VNC desktop name / resolution / SPICE agent status).

### Terminal and SSH

- Custom terminal (libvterm): font / color scheme / scrollback / select-to-copy / multi-line paste confirmation / IME;
- Multiple tabs with the connection name as the title (never overwritten by the remote `PS1`); on disconnect the last frame remains and can be reconnected;
- **SFTP file panel**: upload, download, create, rename, delete and recursive directories; follows the terminal `cd`;
  drag-and-drop upload, in-panel transfer queue with progress, resumable transfers, and right-click edit-then-save remote editing;
- **Port forwarding**: local, remote and dynamic SOCKS5 with connection/traffic/status; rules can be saved in a connection and started automatically, or added temporarily during a session;
- **In-session monitoring**: the status bar shows CPU / memory / disk / throughput (sampled over SSH, no agent); click for a 10-minute chart, multiple mount points, top processes and threshold alerts;
- **Host-key change warning**: old and new fingerprints side by side, reject by default; accepting requires confirming that the fingerprint was verified through a trusted channel. Decisions are written to the local audit log;
- **Central key-passphrase management**: the SSH key page shows whether a passphrase is saved and lets you set or forget it; FIDO2/SK public keys in the agent are visible (hardware-key authentication is still limited by the libssh backend);
- **Session recording**: record terminal output from the status bar as asciinema `.cast` with user/session/target/time metadata; the recording list exports cast, audit JSON, or deletes entries;
- **SSH agent forwarding**: enabled only for interactive SSH sessions, off by default; a risk warning is shown before connecting and the remote can use keys from the local agent;
- **Terminal waiting-for-input notifications**: when the window is not active or another tab is selected, detect apt/dpkg confirmations, sudo password prompts, verification codes and press-any-key prompts and send a system notification; detection is output-heuristic and also applies to SSH sessions;
- **SSH TOTP / 2FA**: when the server uses keyboard-interactive, a code prompt is shown; supports phone TOTP (Google Authenticator, etc.) and multi-round password/SMS prompts. The “Test connection” action in the new-connection dialog also detects 2FA and validates a full login. Codes are used only for this authentication and are never stored;
- **Team snippets**: share snippets with a team (reusing knowledge-base team sharing/permissions/sync); team snippet window inserts into a terminal or copies to your own snippets; shared documents are read-only;
- **Left-side “Tools” menu**: command snippets, team snippets and session recordings in one place instead of relying only on the command palette;
- **Accessibility**: optional high-contrast theme (black background, white text, yellow accent); key navigation and terminal controls have screen-reader labels;
- **Shell integration (optional)**: local terminal and SSH; injects one line that reports the working directory (OSC 7) and each command's exit code (OSC 133), writes no files and disappears when the session ends;
- **Command snippets**: store commands/small scripts with `{{variables}}`; insert them into the terminal input line from the context menu or Ctrl+K (never auto-execute); export to the knowledge base for team sharing;
- **AI tool calls**: AI can propose reading files, checking services or running read-only diagnostics; TatoTerm validates against a read-only whitelist and asks for approval one by one, then executes on the target and feeds results back to the AI. Local terminals are excluded; AI can never execute automatically;
- **Batch execution**: select multiple SSH hosts and run the same command with configurable concurrency/timeout; collect exit codes and output per host; unknown host keys fail immediately instead of opening many dialogs;
- **Deployment**: write a JSON plan (install package / write file / manage service / run command), generate a read-only plan first, then execute; each step is idempotent and results are summarized per host, with reverse-order rollback; natural language can be converted to a plan by AI, but a human must review and confirm before execution.

### Remote desktop

- **RDP** (FreeRDP 3), **VNC** (libvncclient), **SPICE** (spice-gtk);
- Scaling modes, keyboard/mouse grab, fullscreen, resolution adaptation; RDP initial resolution and all later window resizes/fullscreen follow the RDP display area (the in-window view area in windowed mode, the screen in fullscreen; extended displays supported): Windows 8.1+ resizes dynamically via Display Control with DPI scaling, while Windows 7/2008 R2 (no such channel) automatically reconnects once the display area size settles to apply the new resolution; the RDP floating toolbar can switch between “Original aspect” (keep aspect ratio, letterbox if needed) and “Stretch” (fill the window, possibly distorting); RDP font smoothing is on by default and can be disabled in Settings (remote Windows must also enable ClearType/font smoothing);
- RDP clipboard (cliprdr): text, images (CF_DIB) and file lists (FileGroupDescriptorW); Wayland/older servers still have the manual “Paste local text” fallback; HTML, directory trees and very large files are not supported yet;
- SPICE additionally supports clipboard, USB redirection and directory mapping;
- Connection failures/disconnects are shown inside the session instead of a global dialog.

### AI assistant

- Uses your own OpenAI-compatible endpoint (DeepSeek / Alibaba Qwen / Zhipu / Ollama, etc.); no key is bundled;
- Shares the right-hand drawer with “Remote files”, so you can ask while watching the terminal;
- Markdown rendering (headings, lists, code blocks, inline code, bold), streamed token by token;
- Automatically includes context: selected text + last 60 lines of output + target system information (can be disabled);
- Commands in answers are **inserted into the input line, never executed automatically**;
- With shell integration (local and SSH): a non-zero exit adds a “Command failed · Ask AI” action to the status bar, sending the exit code and recent output in one click.

### Knowledge base / teams / account sync

- Markdown dual-mode editing (WYSIWYG / source), categories, tags, attachments, search;
- Sharing scopes: private / team read-only or editable / public read-only; in-document discussions and comments;
- Teams, members, invitations and requests, in-app messages and direct messages;
- Account sync: connections, knowledge base and teams across devices (LWW + deletion tombstones), with device management and revocation;
- Selected terminal text can be saved to the knowledge base in one click.

### Remote assistance

- Share your terminal session with a teammate; the helper can view (or, with permission, operate); the owner sees a persistent status-bar notice.

## Installation

- **Linux**: deb package / AppImage (build scripts under `packaging/`);
- **macOS**: x86_64 / arm64 dmg from Releases (GitHub Actions build; menu bar, ⌘ shortcuts and launch-at-login have been verified on a real Mac; unsigned, so first launch requires right-click → Open);
- **Windows**: x64 installer (produced on the Windows build machine; installed builds support in-app download followed by running the installer).

System dependencies (Linux): Qt 6, libssh, FreeRDP 3, libvncclient, spice-client-glib, qtkeychain, libsecret, etc.; packaging scripts are under `packaging/`.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build.sh          # create deb (requires cpack)
```

Unit tests live in `tools/unit-tests/`; they are pure functions/UI tests and require neither a server nor real hardware:

```bash
tools/build_against_app.sh tools/unit-tests/host_facts.cpp /tmp/host_facts
/tmp/host_facts
```

## Repository layout

```
src/
  app/            main window, tabs, settings, tray
  terminal/       terminal widget (libvterm + ptyqt) and session base
  ssh/            libssh worker, SFTP, port forwarding, system detection
  rdp/ vnc/ spice/ remote desktop protocols
  connectionmanager/ connection list, groups, details
  knowledgebase/  knowledge base
  team/ messages/ teams and in-app messages
  ai/             AI assistant (OpenAI-compatible streaming client + panel)
  core/           profile store, credentials, sync, host facts, monitoring parsers
docs/             architecture, server protocol, remote assistance, Windows port
tools/            unit tests and end-to-end tests
design/           UI design files and design system
```

For detailed technology choices, directory conventions and implementation notes, see [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Server

Account sync, teams, knowledge-base sharing and client upgrades depend on a server. **The server code is in a separate private repository**:
<https://github.com/potatofamilyli1979/tatoterm-server> (this repository does not contain `server/`).
See [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md) for the protocol and data model.

## Documentation

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — technology choices, directory layout, implementation notes
- [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md) — sync protocol and data model
- [`docs/REMOTE_ASSIST.md`](docs/REMOTE_ASSIST.md) — remote assistance
- [`docs/PORTING_MACOS.md`](docs/PORTING_MACOS.md) — macOS port
- [`docs/PORTING_WINDOWS.md`](docs/PORTING_WINDOWS.md) — Windows port
- [`tools/unit-tests/README.md`](tools/unit-tests/README.md) — unit-test inventory

## Known limitations

- macOS builds are unsigned/not notarized, so first launch requires right-click → Open; in-app auto-update is not implemented, and the macOS build does not include SPICE yet;
- The Windows installer is not Authenticode-signed and may show “Unknown publisher”; UsbDk is available as an optional installer component (not selected by default), and SPICE audio is wired up (real-server listening test still pending);
- The AI assistant requires your own API key;
- RDP clipboard supports text, images and files (directory trees and HTML are not supported yet); normal text Ctrl+V may not work on Windows Server 2008/Wayland—use “Paste local text” in the floating toolbar;
- FIDO2/SK hardware-key authentication is still limited by the libssh agent backend; SSH agent forwarding is supported for interactive sessions (requires a local `SSH_AUTH_SOCK`, off by default, with a risk warning before connecting).

## TODO / roadmap

Work is organized P0 → P1 → P2; see [`docs/ROADMAP.md`](docs/ROADMAP.md) for details and completion status.

- [x] P0 Terminal search: search scrollback, highlight, previous/next
- [x] P0 Clickable links: URL, file:line, IP:port
- [x] P0 SSH config import: ~/.ssh/config (known_hosts is used directly by libssh)
- [x] P0 Key management: generate/import/copy public key/passphrase memory
- [x] P0 Long-command completion notification: success/failure/exit code
- [x] P0 Session restore: tab order/current tab/window position + crash recovery
- [x] P0 SFTP experience: drag-and-drop, queue, resume, remote editing
- [x] P1 Deployment engine: plan/apply, idempotent, rollback
- [x] P1 AI-generated deployment plans: schema-constrained + human confirmation
- [x] P1 AI tool calls + approvals
- [x] P1 Multi-host batch execution
- [x] P1 Persistent port-forwarding rules
- [x] P1 Monitoring: history charts, thresholds, multiple mounts, top processes
- [x] P1 Command snippets / runbooks
- [x] P1 Global command palette
- [x] P2 Session recording and audit export
- [x] P2 Team-shared runbooks/snippets
- [x] P2 Host-key change warnings and centralized key-passphrase management
- [x] P2 Phone TOTP authenticator (Bluetooth touch confirmation is still not implemented)
- [ ] P2 macOS completion: signing/notarization and auto-update (deferred); Cmd shortcuts/menu bar/launch-at-login verified on real hardware; SPICE still missing
- [ ] P2 Windows completion: Authenticode (deferred), WSL/Terminal integration; installer/online upgrade verified on real hardware
- [x] P2 Accessibility: screen-reader labels, high-contrast theme

### Next 10 TODOs

Listed in discussion order; detailed background and acceptance criteria are in [`docs/ROADMAP.md`](docs/ROADMAP.md). Update this list as items complete.

1. [ ] **macOS signing/notarization + auto-update**: deferred until an Apple certificate and a formal distribution plan are available.
2. [ ] **Windows Authenticode + clean-VM upgrade validation**: the clean-VM upgrade flow has been verified on Windows (in-app download → quit → run installer); the certificate is deferred, so releases remain unsigned for now.
3. [x] **Phone authentication instead of FIDO2**: phone TOTP is integrated through SSH keyboard-interactive (Google Authenticator, etc.), with a code prompt when the server asks for it, and has been verified against a real 2FA server. **Phone Bluetooth touch confirmation is still not implemented** and needs a companion mobile app and a BLE protocol, so it remains a separate item.
4. [x] **SSH agent forwarding**: `ssh_channel_request_auth_agent()` and the local `SSH_AUTH_SOCK` bridge are wired up; off by default and enabled only for interactive sessions; a risk warning is shown before connecting, defaulting to cancel. E2E test against a private sshd verifies that remote `ssh-add -l` sees the local agent key.
5. [ ] **SPICE on macOS**: enable the build option, add dependencies, packaging and real-machine verification.
6. [x] **RDP file/image clipboard**: images (CF_DIB) and files (FileGroupDescriptorW + FileContents streaming) work in both directions; 0.9.8 fixed the capability negotiation for remote-copy-to-local files (CB_TEMP_DIRECTORY, NO_FILE_PATHS/HUGE_FILE capabilities, dual file-list name matching). Directory trees, HTML and very large files are not supported yet.
7. [x] **Linux VNC CapsLock**: stopped forwarding CapsLock; letter case now comes entirely from the local X11 keysym, matching the Windows strategy.
8. [ ] **macOS in-app auto-update**: mount the dmg, replace `.app`, verify the signature and roll back on failure; implement in a later release.
9. [x] **Bundle UsbDk**: the installer offers UsbDk 1.0.22 as an optional component (not selected by default); the MSI is always placed under `usbdk/` for later manual installation, and driver installation has its own elevation and does not fail the main install.
10. [x] **Windows SPICE audio**: GStreamer playback/recording plugins are bundled (autodetect/directsound/audioconvert/audioresample/app/volume), and bundled plugins alone are sufficient for playback/recording; real SPICE server listening test still pending.
