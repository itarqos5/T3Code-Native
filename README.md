# T3 Code Native (T3++)

A native C++ take on [T3 Code](https://github.com/pingdotgg/t3code), the GUI for coding agents. The interface is drawn with Skia and the backend is plain C++, with no Electron, browser or Node.js in the app itself. The aim is the same look and feel while staying small and quick. With a few chats open and idle it has used about 12 MB of private memory for the window and 12 MB for the backend, plus about 8 MB for T3 Connect when that is on.

This is a personal project and is not affiliated with T3 Code or its authors. It targets **Windows 10 and 11**, **English only**, with **Claude Code** and **Codex** as the agents.

## What it does

- **Chat with Claude Code or Codex** in any project folder, with streaming replies, model, effort and access settings, and follow-ups in the same thread.
- **See sessions already running in your terminals.** Open one to read along, send it messages, answer its permission prompts and stop it.
- **Bring your history with you.** Conversations from Claude Code, Codex, T3 Code, OpenCode and Kilo are listed by project.
- **Attach images and files** with the paperclip, Ctrl+V or drag and drop.
- **Queue messages** while the agent is busy; they send when it finishes.
- **Add projects** by typing a path and browsing folders, or through Explorer.
- **Long chats open at once:** the newest messages show first and the rest loads behind them.
- **A chat view like T3 Code's:** Markdown, tables, code blocks with copy buttons, steps folded away, text selection, middle-click scrolling.
- **The extras:** command palette, light and dark themes, a resizable sidebar, voice input, and a snowy Christmas theme.

Not there yet: a diff viewer, a built-in terminal, pull requests and issues, usage pages, syntax highlighting and clickable links.

## Requirements

- Windows 10 or 11, 64-bit
- [Claude Code](https://docs.claude.com/en/docs/claude-code) and/or [Codex CLI](https://github.com/openai/codex), installed and signed in

To build it you also need:

- Visual Studio 2022 or its Build Tools, with the C++ workload
- CMake 3.24 or newer, and Ninja
- Go 1.21 or newer (it fetches the newer toolchain `t3net` asks for)

## Build and run

```powershell
git clone https://github.com/itarqos5/T3Code-Native.git
cd T3Code-Native
.\build.ps1 -Run
```

The build also makes `T3Setup-<version>.exe`, a single file with the app inside, ready to send to someone.

The first build downloads a prebuilt Skia into `third_party/skia` and checks its hash. The programs end up in `build\release\bin`: `T3Native.exe` is the whole app: it runs its backend as a second process of itself.

| Option | Effect |
| --- | --- |
| `-Run` | Start the app after building |
| `-Config Debug` | Debug build |
| `-Out dev` | Build into `build\dev`, so the open app is left alone |

## Installing and releasing

`T3Setup-<version>.exe` installs for the current user, without admin rights, into `%LOCALAPPDATA%\Programs\T3 Code Native`, and adds it to Windows' list of apps. Running a newer setup updates it in place: the app is closed, files are swapped with a rollback if anything fails, and settings and chats are kept. The setup is not code-signed, so Windows SmartScreen may warn about it.

To release a new version, change the number in `VERSION` (for example to `1.1.0`) and run `.\build.ps1`.

| Command | Effect |
| --- | --- |
| `T3Setup-1.1.0.exe --silent` | Install or update with no window, keeping earlier choices |
| `Uninstall.exe --uninstall --silent` | Remove with no window |

Setting `T3N_SETUP_TEST` to a folder keeps a test install's files, shortcuts and registry entries away from the real ones.

## T3 Connect (in progress)

Turn it on from the **T3 Connect** page and sign in with Tailscale (by way of [t3native.vercel.app](https://t3native.vercel.app), whose source is in `website/`). Your other PCs running T3 Code Native appear there; press **Connect** on one and **Allow** on the other. Allowed PCs are listed with a **Remove** button. **Sign out** takes this PC off your Tailscale account and forgets who was allowed; to use another account, copy the sign-in link and open it in a private window. Seeing each other's chats is not built yet.

`src/t3net` puts the app on your Tailscale network using Tailscale's `tsnet` library, so there is nothing else to install. It is carried inside `T3Native.exe` and only runs while T3 Connect is on. Other PCs are answered on a listener separate from the app's own port. Tailscale's log upload is off.

`go test` in `src/t3net` runs two nodes on a private test network and needs no account.

## Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+K | Command palette |
| Ctrl+B | Show or hide the sidebar |
| Ctrl+, | Settings |
| Ctrl+Shift+L | Light or dark |
| Ctrl+A | Select the message, or the whole chat |
| Ctrl+Backspace | Delete the previous word |

## How it fits together

```
src/desktop   the window and everything drawn in it (Skia on the CPU, Win32)
src/backend   a small HTTP server that runs the agents and reads their history
src/common    the JSON reader and writer both use
src/t3net     the Tailscale helper, in Go
website       the site at t3native.vercel.app (Next.js): `npm install`, `npm run dev`
src/installer setup: the screens, and install.cpp which installs, updates and removes
ref           screenshots of T3 Code used as a design reference
```

The app talks to the backend over `127.0.0.1:3091`. The backend only accepts requests that carry the app's own header, name that exact host and have no browser origin.

For a running Claude Code session, the backend finds it through the files Claude Code keeps in `~/.claude/sessions`, and reaches it through its console window: it reads the screen for the status line and questions, and types your reply. That window has to stay open, and can be minimised.

## Your data

Settings, the project list and attachments are kept in `%APPDATA%\T3Native`. Conversations stay in each agent's own files. What you send goes to the agent you chose, as it would from its terminal.

Two environment variables help while developing: `T3N_DATA_DIR` moves the data folder and `T3N_PORT` changes the port.

## Credits

The design follows [T3 Code](https://github.com/pingdotgg/t3code). The interface font is [Inter](https://rsms.me/inter/), under the [SIL Open Font License](src/desktop/Inter-OFL.txt). T3 Connect uses [Tailscale](https://github.com/tailscale/tailscale)'s `tsnet` (BSD 3-Clause). Rendering is by [Skia](https://skia.org/), using [Aseprite's prebuilt binaries](https://github.com/aseprite/skia).
