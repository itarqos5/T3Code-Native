# T3 Code Native (T3++)

A native C++ take on [T3 Code](https://github.com/pingdotgg/t3code), the GUI for coding agents. The interface is drawn with Skia and the backend is plain C++, with no Electron, browser or Node.js in the app itself. The aim is the same look and feel while staying small and quick. When idle it has used about 35 MB of memory for the window and 15 MB for the backend.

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

## Build and run

```powershell
git clone https://github.com/itarqos5/T3Code-Native.git
cd T3Code-Native
.\build.ps1 -Run
```

The build also makes `T3Setup.exe`, a preview of the installer. It only shows the screens: nothing is installed yet.

The first build downloads a prebuilt Skia into `third_party/skia` and checks its hash. The programs end up in `build\release\bin`: `T3Native.exe` is the app, and it needs `backend.exe` beside it.

| Option | Effect |
| --- | --- |
| `-Run` | Start the app after building |
| `-Config Debug` | Debug build |
| `-Out dev` | Build into `build\dev`, so the open app is left alone |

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
src/installer the installer (screens only, so far)
ref           screenshots of T3 Code used as a design reference
```

The app talks to the backend over `127.0.0.1:3091`. The backend only accepts requests that carry the app's own header, name that exact host and have no browser origin.

For a running Claude Code session, the backend finds it through the files Claude Code keeps in `~/.claude/sessions`, and reaches it through its console window: it reads the screen for the status line and questions, and types your reply. That window has to stay open, and can be minimised.

## Your data

Settings, the project list and attachments are kept in `%APPDATA%\T3Native`. Conversations stay in each agent's own files. What you send goes to the agent you chose, as it would from its terminal.

Two environment variables help while developing: `T3N_DATA_DIR` moves the data folder and `T3N_PORT` changes the port.

## Credits

The design follows [T3 Code](https://github.com/pingdotgg/t3code). The interface font is [Inter](https://rsms.me/inter/), under the [SIL Open Font License](src/desktop/Inter-OFL.txt). Rendering is by [Skia](https://skia.org/), using [Aseprite's prebuilt binaries](https://github.com/aseprite/skia).
