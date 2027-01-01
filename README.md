<div align="center">

<img src="docs/icon.png" width="88" alt="">

# T3 Code Native (T3++)

**Claude Code, Codex, OpenCode and Antigravity in a native Windows app.**<br>
C++ and Skia. No Electron, no Node.js inside.

[Download](https://github.com/itarqos5/T3Code-Native/releases) · [Website](https://t3native.vercel.app) · [Build it](#build-and-run) · [T3 Connect](#t3-connect-in-progress) · [How it fits together](#how-it-fits-together)

<img src="docs/chat.png" width="900" alt="A list of chats beside a conversation with Claude Code about adding a dark mode">

</div>

> [!NOTE]
> A personal project, **not affiliated with T3 Code or its authors**. It is a native take on [T3 Code](https://github.com/pingdotgg/t3code), for **Windows 10 and 11**, in **English**, with **Claude Code**, **Codex**, **OpenCode** and **Antigravity**.

## Why

The aim is the look and feel of T3 Code in something small and quick: one `T3Native.exe` of about 25 MB.

| Idle, with a few chats open | Private memory |
| --- | ---: |
| The window | ≈ 12 MB |
| The backend | ≈ 12 MB |
| T3 Connect, only while on | ≈ 8 MB |

Measured on one PC. The agents are programs of their own and use their own memory on top. So does the built-in browser while it is open: it runs on Edge's WebView2, which took about 110 MB with one plain page. Closing it gives that back.

## What it does

| | |
| --- | --- |
| **Chat** | Streaming replies in any project folder, with model, effort and access settings, follow-ups and a message queue |
| **`@`, `$` and `/`** | Menus as you type: the project's files, the agent's skills, and its commands and the app's |
| **Several chats at once** | Each chat gets its own reply, so one agent can work while you write to another. Chats in the same project share its files |
| **Plan mode** | Switch **Build** to **Plan** under the message box: the agent proposes, and starts only when you press **Build it** |
| **Approvals** | Claude asks in the app before a command (and, with access on Restricted, before an edit): allow, always allow here, or deny |
| **Rewind** | Put the files, and the conversation, back to before any message you sent from the app |
| **Turn diffs** | See just what one reply changed |
| **Running sessions** | Claude Code open in a terminal shows up: read along, send it messages, answer its permission prompts, stop it |
| **Your history** | Conversations from Claude Code, Codex, T3 Code, OpenCode and Kilo, listed by project |
| **Diffs and Git** | Changed files with colored diffs; stage, commit, pull, push, switch or make branches |
| **Terminal** | A real PowerShell in the project folder, under the chat (Ctrl+J) |
| **Browser** | A preview beside the chat; links in replies open in it, Ctrl+click for your own browser |
| **Agents in the browser** | Claude Code and Codex can open pages in it, read them, click, type, take screenshots and run scripts while you watch. Settings > Chat turns this off |
| **Pull requests and issues** | The ones on GitHub for your projects, and check out a pull request. Needs the [GitHub CLI](https://cli.github.com) |
| **Usage** | What each agent has used (requests and tokens by day and model), what it would have cost at API list prices, and how much of each plan's limit is left |
| **Attachments** | Images and files by paperclip, Ctrl+V or drag and drop |
| **Reading** | Markdown, tables, highlighted code with copy buttons, clickable links, folded steps, text selection, middle-click scrolling |
| **Notifications** | A Windows notification when a reply finishes or needs you and the window is elsewhere. Closing the window leaves the app in the tray; Settings > General turns both off |
| **Updates** | A newer release installs with one click, and the app opens again by itself |
| **Speed** | Long chats show the newest messages first and load the rest behind them |
| **Extras** | Command palette, cards for Claude Code's subagents, resizable sidebar, one agent's chats at a time, voice input, themes |

Not there yet: importing Antigravity's older chats. Voice input works with Claude only.

## Make it yours

Seven themes, each light and dark.

<img src="docs/themes.png" width="900" alt="The Appearance settings, with light and dark color schemes and seven themes">

And one of them snows.

<img src="docs/christmas.png" width="900" alt="The Christmas theme: falling snow, a string of lights and snow resting on the message box">

## T3 Connect (in progress)

Reach your PC from your phone and your other PCs, without touching the router.

<img src="docs/connect.png" width="900" alt="The T3 Connect page: this PC linked to a laptop and to a friend's PC">

Turn it on from the **T3 Connect** page and sign in with Tailscale (by way of [t3native.vercel.app](https://t3native.vercel.app), whose source is in `website/`). Your other PCs running T3 Code Native appear there; press **Connect** on one and **Allow** on the other. Allowed PCs are listed with a **Remove** button. **Sign out** takes this PC off your Tailscale account and forgets who was allowed; to use another account, copy the sign-in link and open it in a private window. Seeing another PC's chats from a PC is not built yet; from a phone it is.

`src/t3net` puts the app on your Tailscale network using Tailscale's `tsnet` library, so there is nothing else to install. It is carried inside `T3Native.exe` and only runs while T3 Connect is on. Other PCs are answered on a listener separate from the app's own port. Tailscale's log upload is off.

### T3 Native Connect, for Android

The phone app runs no agents. It is a window onto the PC: your chats, what is open in a terminal, new chats, replies as they stream, **Allow** or **Deny** when an agent asks, and **Stop**. Send photos and screenshots, and pick the model, reasoning effort, plan mode and access for each message. It notifies you when a reply finishes or needs you. Android 10 or newer.

1. On the PC, turn **T3 Connect** on and sign in.
2. Install the APK on the phone, open it and sign in with the same Tailscale account.
3. Tap your PC, then press **Allow** on the PC.

The PC has to be on and awake, with T3 Code Native running (closed to the tray is fine). An allowed phone can run agents on the PC, so remove it on the T3 Connect page if you lose it. Messages from the phone start as **Restricted**, which asks before commands and edits.

The app carries the same `t3net` helper as the PC, so no Tailscale app or VPN slot is needed on the phone. For notifications it stays connected in the background, with a small notice saying so; the bell on the chats screen turns that off. Some phones stop background apps to save battery, so allow this one to run if notifications arrive late.

`.\android\build.ps1` builds it into `build\android`, without Gradle. It needs the Android SDK (platform, build tools and NDK), a JDK and Go. The first build makes a signing key in `%USERPROFILE%\.t3native`; keep it, since an update only installs over an app signed with the same one. `-Emulator` makes a debuggable build that also runs on the x86_64 emulator.

`go test` in `src/t3net` runs two nodes on a private test network and needs no account.

## Requirements

- Windows 10 or 11, 64-bit
- At least one of [Claude Code](https://docs.claude.com/en/docs/claude-code), [Codex CLI](https://github.com/openai/codex), [OpenCode](https://opencode.ai) or [Antigravity CLI](https://antigravity.google) (`agy`), installed and signed in
- For the built-in browser, the WebView2 runtime (part of Windows 11 and of an up-to-date Windows 10)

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

The first build downloads a prebuilt Skia into `third_party/skia` and checks its hash. The programs end up in `build\release\bin`: `T3Native.exe` is the whole app and runs its backend as a second process of itself.

| Option | Effect |
| --- | --- |
| `-Run` | Start the app after building |
| `-Config Debug` | Debug build |
| `-Out dev` | Build into `build\dev`, so the open app is left alone |

## Installing and releasing

Downloads are on the [releases page](https://github.com/itarqos5/T3Code-Native/releases). To publish one, commit `VERSION`, then push a tag named after it (`git tag v1.0.0-nightly-0.4; git push origin v1.0.0-nightly-0.4`); [release.yml](.github/workflows/release.yml) builds it and attaches the setup. Every push to `main` is built by [build.yml](.github/workflows/build.yml).

`T3Setup-<version>.exe` installs for the current user, without admin rights, into `%LOCALAPPDATA%\Programs\T3 Code Native`, and adds it to Windows' list of apps. Running a newer setup updates it in place: the app is closed, files are swapped with a rollback if anything fails, and settings and chats are kept. The setup is not code-signed, so Windows SmartScreen may warn about it.

Every `.\build.ps1` is a new nightly: `VERSION` goes from `1.0.0-nightly-0.1` to `0.2`, and after `0.9` to `1.0`. Test builds (`-Out`, `-Config Debug`) keep the number. The `1.0.0` in front only changes when you edit `VERSION`.

The installed app asks GitHub for a newer release when it starts and every six hours. **Update** downloads that setup, checks it against the SHA-256 GitHub lists for it, installs it and opens the app again. Settings > About turns the check off. A copy run from a build folder opens the releases page instead.

Setup compares its version with the installed one. A newer setup offers to update; an older one leaves the install as it is and says you have the latest version. A plain `1.0.0` counts as older than its nightlies.

| Command | Effect |
| --- | --- |
| `T3Setup-<version>.exe --silent` | Install or update with no window, keeping earlier choices |
| `T3Setup-<version>.exe --silent --relaunch` | The same, then open the app |
| `Uninstall.exe --uninstall --silent` | Remove with no window |

Setting `T3N_SETUP_TEST` to a folder keeps a test install's files, shortcuts and registry entries away from the real ones.

## Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+K | Command palette |
| Ctrl+B | Show or hide the sidebar |
| Ctrl+J | Show or hide the terminal |
| Ctrl+, | Settings |
| Ctrl+Shift+L | Light or dark |
| Ctrl+A | Select the message, or the whole chat |
| Ctrl+Backspace | Delete the previous word |

## How it fits together

```mermaid
flowchart LR
    W["T3Native.exe<br>the window"] -- "127.0.0.1:3091" --> B["T3Native.exe --backend"]
    B --> A["Claude Code, Codex,<br>OpenCode, Antigravity"]
    B -. "while T3 Connect is on" .-> N["t3net<br>Tailscale"]
    N <--> P["Your phone and other PCs"]
```

```
src/desktop   the window and everything drawn in it (Skia on the CPU, Win32)
src/backend   a small HTTP server that runs the agents and reads their history
docs          the pictures in this file
src/common    the JSON reader and writer both use
src/t3net     the Tailscale helper, in Go
android       T3 Native Connect, the phone app
website       the site at t3native.vercel.app (Next.js): `npm install`, `npm run dev`
src/installer setup: the screens, and install.cpp which installs, updates and removes
ref           screenshots of T3 Code used as a design reference
```

The app talks to the backend over `127.0.0.1:3091`. The backend only accepts requests that carry the app's own header, name that exact host and have no browser origin. Agents reach the built-in browser through a named pipe that web pages and other PCs cannot open.

For a running Claude Code session, the backend finds it through the files Claude Code keeps in `~/.claude/sessions`, and reaches it through its console window: it reads the screen for the status line and questions, and types your reply. That window has to stay open, and can be minimised.

## Usage

The chart button at the bottom of the sidebar opens it, and it asks which agents to read before it reads any.

- **Cost and tokens** come from the history each agent keeps on this PC, including chats started outside the app. The first read goes through all of it, so it can take a while; after that only what is new is read.
- **Limits** are what each agent's own program reports: `claude -p /usage`, `codex app-server` and `agy -p /usage`. The app never reads a sign-in. OpenCode reports no limit.
- **Prices** are the Anthropic, OpenAI and Google list prices of 31 December 2026, written into [usage.cpp](src/backend/usage.cpp). A model with no public price (a proxy, or a free one) is counted in tokens and left out of the total.

## Your data

Settings, the project list and attachments are kept in `%APPDATA%\T3Native`. Conversations stay in each agent's own files.

For turn diffs and rewind, each reply sent from the app takes a snapshot of the project before and after, in a Git store under `%APPDATA%\T3Native\checkpoints`. Your repository is not touched. It needs Git, and skips what the project ignores. Rewinding restores the whole folder, including later changes by you or another chat; what it replaces stays in that store, and a cut conversation is copied to `%APPDATA%\T3Native\rewound`. What you send goes to the agent you chose, as it would from its terminal.

These environment variables help while developing: `T3N_DATA_DIR` moves the data folder, `T3N_PORT` changes the port and `T3N_UPDATE_AS` makes the app check for updates as if it were another version.

## Credits

This is an unofficial fan project, not affiliated with or endorsed by T3 Tools. The design follows [T3 Code](https://github.com/pingdotgg/t3code). The interface font is [Inter](https://rsms.me/inter/), under the [SIL Open Font License](src/desktop/Inter-OFL.txt). T3 Connect uses [Tailscale](https://github.com/tailscale/tailscale)'s `tsnet` (BSD 3-Clause). Rendering is by [Skia](https://skia.org/), using [Aseprite's prebuilt binaries](https://github.com/aseprite/skia).
