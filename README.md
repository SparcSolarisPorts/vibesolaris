# VibeSolaris 0.12.0

VibeSolaris is a lightweight local AI coding client intended to run on old and new Unix systems without requiring Electron, Qt, GTK, Java, Node.js, or a browser engine.

It ships two programs over the same agent core:

- `vibesolaris` — terminal interface with ANSI/VT100 colour coding.
- `vibesolaris-gui` — lightweight pure-Xlib chat interface with file/image attachments, clipboard support, text selection, and X11 drag-and-drop.

The shared agent core can inspect files, edit files, run local commands, use `AGENT.MD`, call MCP servers, maintain conversation context, and expose an activity trace showing every observable model/tool/MCP step it takes.

Supported targets include Solaris 8 through Solaris 11.4, illumos, Linux (including SPARC/SPARC64), FreeBSD, OpenBSD, NetBSD, DragonFly BSD, and Darwin/XNU/macOS on Intel (x86_64), Apple Silicon/ARM64 (aarch64 — the `darwin-aarch64` target), and historical PowerPC where the required libraries and a working compiler are available.

Project documentation and user-facing text use **British English** (`colour`, `behaviour`, `authorisation`, `licence`). Standard protocol names, HTTP headers such as `Authorization`, environment conventions such as `NO_COLOR`, and old command-line aliases are left unchanged where compatibility requires them.

## Contents

1. [Quick start](#quick-start)
2. [Dependencies](#dependencies)
3. [Building](#building)
4. [First-time configuration](#first-time-configuration)
5. [Providers and models](#providers-and-models)
6. [Using the GUI](#using-the-gui)
7. [Using the TUI](#using-the-tui)
8. [Files, commands, and AGENT.MD](#files-commands-and-agentmd)
9. [Project memory and plan history](#project-memory-and-plan-history)
10. [MCP](#mcp)
11. [Skills](#skills)
12. [Activity trace](#activity-trace)
13. [Caching](#caching)
14. [Encrypted configuration](#encrypted-configuration)
15. [OAuth](#oauth)
16. [Build/package output](#buildpackage-output)
17. [Troubleshooting](#troubleshooting)
18. [Security](#security)
19. [Licence](#licence)

## Quick start

VibeSolaris is easiest to use if you treat the directory you launch it from as the project workspace. The agent can read and edit files and run commands from that working directory, so start it from the repository or folder you actually want it to work on.

A first session normally looks like this:

1. Install the development dependencies for your operating system.
2. Build VibeSolaris with `./build.sh`.
3. `cd` into the project you want the agent to work on, or launch VibeSolaris from the VibeSolaris directory while testing it.
4. Choose a provider, model, protocol, API URL, and credential.
5. Add an `AGENT.MD` to the project if you want permanent project-specific instructions.
6. Ask a normal-language coding question. VibeSolaris will show an activity trace whenever it reads files, runs commands, or calls MCP tools.

On a Linux desktop with the development dependencies installed:

```sh
./build.sh
./vibesolaris-gui
```

For the terminal version:

```sh
./vibesolaris
```

The first time you configure a provider, VibeSolaris automatically saves the selected provider, model, protocol, API URL, credentials, cache settings, OAuth data, and MCP definitions into an encrypted configuration store.

For an ordinary user this normally becomes:

```text
~/.vibesolaris/config.enc
~/.vibesolaris/master.key
```

You do **not** normally need root access or `setup-system-config.sh`.

A basic TUI session looks like this:

```text
/provider qwen
/model YOUR_MODEL_ID
/key YOUR_API_KEY

Explain this project and tell me what file I should inspect first.
```

The GUI exposes the same settings in the left sidebar.

## Dependencies

Required for both front ends:

- C compiler: GCC preferred; Clang is supported on Linux/BSD/Darwin; Sun/Oracle Studio `cc` remains a portability target.
- `make`.
- libcurl development headers and library.
- OpenSSL/LibreSSL-compatible libcrypto development headers and library.

Additional GUI dependency:

- X11 development headers and `libX11`.

`pkg-config`/`pkgconf` is optional but used automatically when present.

### Fedora / RHEL / Rocky / Alma

```sh
sudo dnf install gcc make pkgconf-pkg-config libcurl-devel libX11-devel openssl-devel
```

### Debian / Ubuntu

```sh
sudo apt-get install build-essential pkg-config libcurl4-openssl-dev libx11-dev libssl-dev
```

### openSUSE / SLES

```sh
sudo zypper install gcc make pkg-config libcurl-devel libX11-devel libopenssl-devel
```

### Arch Linux

```sh
sudo pacman -S --needed base-devel pkgconf curl libx11 openssl
```

### FreeBSD / DragonFly

Typical third-party dependencies are:

```sh
pkg install curl libX11 pkgconf
```

The base system normally provides a compiler, `make`, and an OpenSSL-compatible crypto library, depending on the release.

### OpenBSD

Install curl and ensure the X11 development files from the xbase sets are present if you want the GUI:

```sh
pkg_add curl
```

### NetBSD

With pkgsrc/pkgin, a typical setup is:

```sh
pkgin install curl libX11 pkg-config
```

### Darwin / macOS / XNU

The TUI is a normal POSIX terminal program. The GUI remains pure Xlib, so macOS uses XQuartz rather than Cocoa. Current Intel and Apple Silicon systems can use Xcode Command Line Tools plus Homebrew/MacPorts dependencies; historical PowerPC Darwin/macOS can use a matching GCC/Clang-era compiler and third-party curl/OpenSSL/X11 libraries.

A current Homebrew setup is typically:

```sh
xcode-select --install
brew install pkg-config curl openssl@3
```

Install XQuartz if you want `vibesolaris-gui`, or use:

```sh
VS_NO_GUI=1 ./build.sh
```

The build script recognises `arm64`/`aarch64`, `x86_64`/`amd64`, 32-bit Intel, `ppc`/`powerpc`, and `ppc64`/`powerpc64` Darwin machine names.

### Solaris / illumos

You need:

- GCC or Sun/Oracle Studio C compiler.
- a sufficiently modern libcurl and TLS stack for current HTTPS AI endpoints.
- OpenSSL-compatible libcrypto.
- X11 headers/libraries for `vibesolaris-gui`.

On very old Solaris installations, obtaining a modern TLS-capable libcurl is usually the larger compatibility problem than compiling the C source itself.

## Building

The normal build is:

```sh
./build.sh
```

To force a compiler:

```sh
VS_CC=gcc ./build.sh
```

To build only the terminal client and avoid the X11 dependency:

```sh
VS_NO_GUI=1 ./build.sh
```

You can also invoke `make` directly after dependencies are available:

```sh
make clean
make
```

`build.sh` is recommended because it performs dependency probes, identifies the host OS/architecture, and creates the appropriate package/archive output.

### Solaris cross-ISA builds

A Solaris x86 machine cannot create a usable SPARC binary merely by changing an architecture name, and vice versa. Building the opposite ISA requires a real cross compiler plus the matching target headers/libraries/sysroot.

Example:

```sh
VS_SPARC_CC=/opt/cross/bin/sparc-sun-solaris2.11-gcc \
VS_SPARC_CFLAGS='--sysroot=/opt/sysroots/solaris-sparc' \
VS_SPARC_LDFLAGS='--sysroot=/opt/sysroots/solaris-sparc' \
./build.sh
```

See `PORTABILITY.md` for more detail.

## First-time configuration

There are five settings that matter for most providers:

1. **Provider** — OpenAI, Claude, Qwen, GLM, Kimi, ERNIE, Gemini, DeepSeek, or Custom.
2. **Protocol** — OpenAI-compatible, Anthropic-compatible, or Gemini native, depending on provider.
3. **Model** — the provider model ID you want to use.
4. **API URL** — provider endpoint/base URL.
5. **Credential** — API key/plan credential, or configured OAuth where applicable.

VibeSolaris remembers these **per provider**. Qwen can therefore have its own model/key/URLs, Claude another key/model, DeepSeek another model/key, and so on. Providers supporting both OpenAI and Anthropic compatibility retain a separate URL for each protocol.

### GUI setup

1. Start `./vibesolaris-gui`.
2. Choose a provider in the sidebar.
3. Choose or type the model ID.
4. Choose the protocol if that provider supports more than one.
5. Check/edit the API URL.
6. Open the authentication/API-key control and enter the credential for that provider.
7. Start a new chat message.

Changes are autosaved to the encrypted configuration store when possible.

#
### Per-prompt activity trace in the GUI

Every GUI prompt has its own **Activity** disclosure row between the prompt and the final answer. It is collapsed by default so normal chat stays compact. The row summarises the number of recorded steps, model calls, local tools, MCP calls, and errors. Click the row to expand the complete execution trace; click it again to collapse it. Expanded trace text can be selected and copied like other conversation text.

The trace is an execution log (model requests, local tools, commands, file operations, MCP discovery/calls/results), not private model chain-of-thought. The TUI streams each observable activity event immediately while the agent is working and retains the completed trace for `/trace`. OpenAI-compatible and Anthropic-compatible provider responses are also requested and rendered as SSE streams; tool and plan markers are acted on only after the complete response is assembled. Gemini remains buffered.

## TUI setup

Example:

```text
/provider deepseek
/protocol openai
/model YOUR_MODEL_ID
/base https://your-provider-endpoint.example/v1
/key YOUR_API_KEY
```

Check the encrypted storage location with:

```text
/globalconfig status
```

### Saved TUI preferences

`~/.vibesolaris/tui.conf` stores user-level TUI preferences (file mode `0600`) that apply to new TUI sessions across projects:

- `/mouse auto|on|off` — mouse click reporting (`mouse=...`); `VS_TUI_MOUSE` environment variable overrides per session.
- `/colour auto|on|off` (or `/color`) — ANSI colour mode (`colour=...`); `--colour` / `--no-colour` CLI flags override for one session.
- `/mode auto|plan|manual` — default execution mode (`mode=...`). Explicit `/mode` choices are saved; cycling with Shift+Tab stays session-only.
- `/effort default|low|medium|high|xhigh|max|ultracode` — default reasoning effort (`effort=...`), sent as `reasoning_effort` when the model advertises support.

Each command shows its saved value with `/mode status`, `/colour status`, `/effort status`, and `/mouse status`. Status commands, unrelated keys, and comments in `tui.conf` are preserved when any one setting changes.

### Mouse clicks and expanding long messages

- In `auto` mode (default), mouse clicks work inside the `/` command dropdown, recent-message picker (`Ctrl+O`), option menus, and the plan-approval buttons (`[ Accept ]`, `[ Reject ]`, `[ Defer ]`). Mouse reporting is enabled only while a menu is open, so normal terminal selection still works at the prompt.
- `/mouse on` also enables clicking at the idle prompt (left click opens the recent-message picker); `/mouse off` disables mouse reporting entirely; `/mouse auto` restores menu-only mode. The choice is saved to `~/.vibesolaris/tui.conf` and restored on the next start. Set `VS_TUI_MOUSE=auto|on|off` in the environment to override the saved value temporarily (for example, per SSH session). Shift+drag or Option+drag still selects terminal text when mouse reporting is on.
- Long submitted messages are echoed in full above the composer. Use `/expand-paste` (or `/expand`) to reprint the latest message, `/expand-paste list` to list the last 32 retained messages, `/expand-paste N` to reprint message `N`, or `/expand-paste pick` (or `Ctrl+O`) to open the clickable picker.

## Providers and models

Built-in provider names are:

```text
openai
claude
gemini
glm
glm-coding
kimi
qwen
ernie
deepseek
custom
```

Model IDs and provider URLs are editable deliberately. Providers change catalogues, regional endpoints, plan-specific endpoints, and model names over time, so VibeSolaris does not require recompilation merely to use a new model ID.

### OpenAI

```text
/provider openai
/model MODEL_ID
/key API_KEY
```

The URL is editable with `/base URL` or through the GUI.

VibeSolaris also contains a generic OAuth 2.0 Authorisation Code + PKCE client. It does **not** invent or reverse-engineer ChatGPT OAuth credentials. Use it only if legitimate OAuth application credentials/endpoints have been issued for your application. See `OAUTH.md`.

### Claude

Claude uses the Anthropic Messages adapter:

```text
/provider claude
/model MODEL_ID
/key API_KEY
```

The API URL remains editable for supported gateways or provider endpoints.

### Qwen

Qwen supports both adapters in VibeSolaris:

```text
/provider qwen
/protocol openai
```

or:

```text
/provider qwen
/protocol anthropic
```

Each protocol has its own remembered URL. This is useful when Coding Plan, Token Plan, regional, or compatible endpoints differ.

### GLM / GLM Coding

```text
/provider glm
```

or:

```text
/provider glm-coding
```

Both can use OpenAI-compatible or Anthropic-compatible routing in VibeSolaris:

```text
/protocol openai
/protocol anthropic
```

### DeepSeek

```text
/provider deepseek
/protocol openai
/model MODEL_ID
/key API_KEY
```

DeepSeek can also be switched to the Anthropic-compatible adapter when the selected endpoint supports it.

### Gemini

```text
/provider gemini
/model MODEL_ID
/key API_KEY
```

Gemini uses its native adapter rather than pretending to be OpenAI-compatible.

### Custom endpoint

Use this for an OpenAI-compatible or Anthropic-compatible server not represented by a preset. Custom providers use one shared URL and API key across both protocols; use a gateway base URL that supports both request formats:

```text
/provider custom
/protocol openai
/base https://server.example/v1
/model my-model
/key my-key
```

or:

```text
/provider custom
/protocol anthropic
/base https://server.example
/model my-model
/key my-key
```

See `PROVIDERS.md` for the provider/protocol behaviour in more detail.

## Using the GUI

Start it with:

```sh
./vibesolaris-gui
```

The GUI is intentionally pure Xlib. It does not load a web browser engine and does not require GTK/Qt/Electron.

### Chat composer

- Enter — send.
- Shift+Enter — insert a newline.
- Ctrl/Meta+A — select all in the active text field/composer.
- Ctrl/Meta+C — copy selected text to the X11 clipboard.
- Ctrl/Meta+V — paste text, PNG images, or local file URI lists from the X11 clipboard. Images and files appear as square, removable attachment cards above the message text; they are local pending attachments, not upload-progress indicators. Native macOS clipboard contents must be exposed by XQuartz for this shortcut to receive them.
- Long composer text supports mouse-wheel scrolling and shows a scrollbar when it exceeds the visible text area. Editing or moving the caret restores caret-follow scrolling.
- Ctrl/Meta+X — cut selected editable text.
- Middle mouse button — paste the X11 PRIMARY selection.
- Ctrl/Meta+L — clear composer.
- Ctrl/Meta+N — new chat.

Mouse dragging selects text in the composer and chat messages. Selection can be copied into other X11 applications.

### Markdown rendering

Assistant answers are rendered as Markdown in both UIs. Headings are bolded (and tinted in the TUI), fenced code blocks get a soft background with a language-tagged first line, inline `code`, **bold**, and *italic* spans are styled, links keep their URL visible, and bullet/numbered lists, block quotes, and thematic breaks are drawn properly. Text selection in the GUI still operates on the raw message, markers included. The TUI applies the same rendering to the completed answer (streaming chunks stay raw); `/output full` keeps the raw text view.

### Project graph and online research

VibeSolaris 0.12.0 adds an Obsidian-style project graph directly to the Xlib GUI. Click **Graph** in the top bar, press `Ctrl/Meta+G`, or type `/graph files` to open a force-directed file dependency view. `Ctrl/Meta+Shift+G` or `/graph fields` switches to a C/C++ structure-field view. The graph understands quoted C/C++ includes, common quoted import/require forms, Markdown links and `[[wiki links]]`. Click a node to see its source path. Large repositories are deliberately bounded; point the agent or TUI graph command at a narrower subtree when you want a denser local view.

The agent also has native web tools:

```text
[[VS_TOOL web_search query="Solaris 11.4 libthread documentation" count="5"]]
[[VS_TOOL web_fetch url="https://example.invalid/relevant-page"]]
```

`web_search` finds current pages without requiring a GNU command-line browser. `web_fetch` retrieves a selected page and converts it to bounded readable text. In the GUI, `/web QUERY` asks the agent to search first and fetch only useful result pages. This is intended for current documentation, APIs, release notes and obscure platform details where guessing is wasteful.

### Slash completion and GUI shortcuts

When either composer begins with `/`, a live dropdown filters matching commands as you type. Use `Up`/`Down` to highlight an entry, `Enter` to insert it without sending, `Tab` for common-prefix completion, and `Escape` to close the menu while keeping the draft. Press `Enter` again to submit. The lightweight local commands `/graph files`, `/graph fields`, `/usage`, `/trace`, `/help`, and `/clear` do not consume a model round.

### File and image attachments

You can attach files in three ways:

1. Click the `+` attachment button.
2. Use Ctrl/Meta+O.
3. Drag files from an XDND-capable X11/XWayland file manager and drop them onto the VibeSolaris window.

Attachment chips appear in the composer area. Click a chip to remove it before sending.

The current build supports up to 16 attachments per request. During an autonomous
agent turn, the original attachments are sent only on the first provider round;
later rounds send only images newly loaded with `VS_TOOL image`. This avoids paying
for the same large source archive, log, or screenshot on every tool cycle. The model
can still reread an attached local file explicitly with `VS_TOOL read` when it needs
the exact content again.

### Native repository inspection tools

VibeSolaris 0.11.0 adds host-native file inspection so the model does not need to
construct a GNU-specific `find | grep | sed` pipeline for ordinary source browsing:

```text
[[VS_TOOL list path="src" depth="2" limit="300"]]
[[VS_TOOL search path="src" query="ForeignGlobals" limit="100"]]
[[VS_TOOL read path="src/agent.c" start_line="120" max_lines="160"]]
```

`list` and `search` use the C/POSIX filesystem APIs directly, skip version-control
metadata directories during recursive walks, and return bounded output. `search`
is a literal text search and supports `case_insensitive="1"`. Ranged `read` avoids
sending an entire large source file merely to inspect a small function.

The model may also place up to eight independent `VS_TOOL`/`VS_MCP` directives in
one response. They are executed in order and returned as one batch result. This is
intended for independent inspections; work that depends on seeing an earlier result
should still be split across rounds.

### Vision, screenshots, GUI debugging and CAD renders

Image attachments are sent as **native visual input**, not converted into a textual dump of pixels. With a vision-capable model, VibeSolaris can therefore reason about a screenshot, photograph, diagram, plot or CAD render together with your prompt. The OpenAI-compatible path uses image content/data URLs, the Anthropic-compatible path uses image content blocks, and Gemini uses inline image data. Whether a particular model accepts image input is still determined by that model/provider.

Typical GUI workflow:

1. Attach or drag in a screenshot.
2. Ask the agent to identify visual defects and inspect the relevant source.
3. The agent can edit source and run/build the application with its normal tools.
4. If it creates a new screenshot or render, it can issue `[[VS_TOOL image path="FILE.png"]]` to load that local image into its **next model round**.
5. It can compare the new visual result with the original and continue iterating.

The same mechanism is useful for CAD and engineering work. A model can inspect a viewport/render, drawing or marked-up screenshot and then operate whatever CAD scripting/command tools are available on the host. For example, it can generate/edit OpenSCAD, use FreeCAD's Python interface, invoke a CAD journal/script, or inspect exported geometry through an MCP tool. A screenshot alone is **not exact CAD geometry**: perspective hides dimensions and depth, so precise work should also provide dimensions, orthographic views, drawings or STEP/STL/native CAD data whenever possible.

VibeSolaris deliberately distinguishes image **understanding** from image **generation/editing**. A vision-capable coding/language model is normally the better choice for reading a GUI screenshot and changing source code. Specialised models such as GPT Image are intended primarily to generate or edit image pixels. If a provider exposes an image-generation model through a different endpoint than its chat/vision model, that requires the matching provider endpoint rather than pretending it is an ordinary text-chat model.

For automated visual iteration, the agent can use the ordinary `run` tool to call whatever screenshot utility exists on that host and then use the `image` tool to inspect the resulting PNG/JPEG/WebP/GIF. Examples of possible host utilities include `gnome-screenshot`, ImageMagick `import`, macOS `screencapture`, or a CAD application's own render/export command. VibeSolaris does not hard-code one screenshot program because the target range includes Solaris, illumos, Linux, BSD and Darwin.

### GUI connection controls

The sidebar lets you change:

- provider
- model
- protocol where applicable
- API/base URL
- authentication/API key
- cache state
- encrypted configuration
- MCP servers

The authentication controls change with provider/protocol instead of showing one unrelated login method for everything.

### Activity trace in the GUI

Every GUI agent turn includes a collapsed **Activity** disclosure row before the final model answer. Click it to expand events such as:

```text
[agent] starting agent turn
[model-request] provider=qwen protocol=openai model=...
[mcp-request] filesystem -> tools/list
[mcp-call] filesystem.read_file ...
[tool] run command: make
[command] command exited 0
[model] model round 2
[agent] completed without further tool calls
```

This is an observable execution trace. It is not hidden chain-of-thought.

## Using the TUI

Start it with:

```sh
./vibesolaris
```

The TUI now uses ANSI/VT100 colour automatically when stdout is a terminal and `TERM` is usable.

Typical colours are:

- cyan — prompt/model requests and important interface labels
- blue — connection/status sections
- green — successful actions/results and answer headings
- yellow — local tools/commands/warnings
- magenta — MCP and activity-trace sections
- red — errors/failures
- dim text — secondary information

When output is redirected or piped, colours are disabled automatically.

Disable colours explicitly:

```sh
./vibesolaris --no-colour
```

Force colours:

```sh
./vibesolaris --colour
```

The conventional `NO_COLOR` environment variable is honoured in automatic mode:

```sh
NO_COLOR=1 ./vibesolaris
```

You can also change it while running:

```text
/colour auto
/colour on
/colour off
/colour status
```

For compatibility with older VibeSolaris releases, `/color`, `--color`, `--no-color`, and `VIBESOLARIS_COLOR` are still accepted as aliases. New documentation and examples use the British spellings `/colour`, `--colour`, `--no-colour`, and `VIBESOLARIS_COLOUR`.

### Core TUI commands

Show help:

```text
/help
```

Provider/model setup:

```text
/provider NAME
/protocol openai|anthropic
/model MODEL
/base URL
/key KEY
```

Attachments, local tools, web and graphs:

```text
/attach PATH
/clearattach
/read PATH
/run COMMAND
/web QUERY
/fetch URL
/graph files [PATH]
/graph fields [PATH]
/graph dot files PATH OUTPUT.dot
```

The TUI has a portable interactive composer: `Enter` submits, `Ctrl+J` inserts a newline, `Tab` completes `/` commands (when ambiguous, use Up/Down and Enter to insert a choice), and `Shift+Tab` cycles the visible `Auto`/`Plan` mode while idle. Up/Down recalls history while restoring the current draft after the newest entry. Left/Right move the cursor, `Ctrl+A`/`Ctrl+E` go to the start/end, Backspace/Delete edit at the cursor, `Ctrl+U` clears input, and `Ctrl+L` clears/redraws the screen. UTF-8 byte sequences are kept intact. The status line shows the working directory, provider/model, execution mode and pending attachment count. Use `/mode auto|plan|manual` or `/mode status` to inspect/change policy. Use `/attachments` to inspect pending file/image paths and sizes, `/attach-remove INDEX` to remove one, and `/clearattach` to remove all. Images are sent as native visual input to the selected provider; the dependency-free TUI does not render thumbnails.

For TUI attachments:

- On a local macOS desktop, press `Ctrl+V` or run `/paste-image` to attach a PNG image from the system clipboard. Terminal `Cmd+V` does not send image data to the TUI.
- In a terminal supporting bracketed paste, paste absolute local file paths or local `file://` URIs, one per line, to attach existing readable files. Paste only the paths/URIs, without shell quotes or escapes; mixed prose, invalid paths and remote URLs remain text.
- If clipboard access or bracketed paste is unavailable, save the image/file locally and use `/attach PATH`. Use `/attachments` to confirm the pending attachments before sending.

`/subagent TASK` delegates a focused task synchronously. `/subagents` shows the current turn's bounded task list, nesting and outcome; activity is still visible in `/trace`. This view does not imply parallel worker scheduling or independent pause/resume. The interface is Claude Code-inspired, not full feature parity; redirected/non-TTY sessions remain plain text.

Long compiler output, huge file listings, model-input traces and other noisy activity are **not painted in full by default**. Compact mode shows a short bounded preview and byte/line counts while the useful bounded result remains available to the agent. Use `/output normal` for more detail or `/output full` when you explicitly need every stored line; `/trace full` does the same temporarily for the activity trace. This avoids making a terminal crawl merely because a compiler emitted thousands of warnings.

Cache/history:

```text
/cache status
/cache on
/cache off
/cache clear
/history status
/history clear
```

### Continuing a conversation

Conversation history is saved automatically at the end of every agent turn — one file per project, under `~/.vibesolaris/conversations/<id>.jsonl`, where `<id>` is derived from the working-directory name plus a hash of its full path. Closing the program loses nothing: start from the same directory and continue where you left off.

```sh
./vibesolaris --resume       # or -c / --continue: restore this project's conversation
```

Inside the TUI:

```text
/resume            restore this project's saved conversation
/resume ID         restore a specific saved conversation
/conversations     list all saved conversations (IDs are shown without .jsonl)
```

`/resume` restores the message history, the ephemeral agent-turn context, and the last checkpoint, so long autonomous tasks picked up with `--resume` keep their working state. Messages, checkpoints and agent context round-trip through properly escaped JSON — quotes, newlines, tabs, backslashes and non-ASCII text survive the save/load cycle.

Encrypted config:

```text
/globalconfig status
/globalconfig load
/globalconfig save
```

Activity and token usage:

```text
/trace
/usage
```

Exit:

```text
/quit
```

### Advanced TUI commands

Phase 4 adds advanced features for power users:

```text
/auto-mode on|off|status|rules   Action classifier (safe/risky/blocked)
/team create NAME                Create agent team
/team add TEAM ROLE              Add agent to team
/team list                       List active teams
/team shutdown TEAM              Shutdown team
/plugin install URL              Install plugin bundle
/plugin list                     List installed plugins
/plugin uninstall NAME           Remove plugin
/review [path] [scope] [focus]   Start code review
/goal set TEXT                   Set persistent goal
/goal show                       Show current goal
/goal clear                      Clear goal
/init [path]                     Auto-onboard repo
/pause                           Pause session
/style compact|verbose|default   Output style
/keybindings                     Show custom keybindings
/worktree [path]                 Enter worktree directory
/worktree-exit                   Exit worktree
/dream                           Run memory consolidation
/dream off                       Disable auto-dream
/checkpoint create               Create git snapshot
/checkpoint rollback             Rollback to checkpoint
/checkpoint list                 List checkpoints
```

**Shell passthrough**: Prefix any command with `!` to execute it directly in the shell:

```text
! ls -la
! git status
```

**CLI flags**:

```sh
./vibesolaris --json                        # JSON output mode
./vibesolaris --disable-slash-commands      # Pass / commands to agent
./vibesolaris --resume                      # Resume previous conversation
./vibesolaris --worktree /path/to/repo      # Enter worktree at startup
```


## Autonomous continuation

For execution requests such as fixing code, editing files, building, testing, debugging, or modifying a project, VibeSolaris does not treat a planning-only model response as completion. If a model says that it *will* inspect, edit, build, or test something without actually issuing a local/MCP tool directive, the host automatically sends a continuation instruction and the agent keeps working. Read-only discovery (`read`, `list`, `search`, `graph`, `web_search`, and `web_fetch`) does not require plan approval. Side-effecting work uses a structured plan: `Plan` mode pauses for Yes/No review, while `Auto` accepts the valid plan and continues immediately. Accepting a paused plan also resumes the original task automatically; the task is not submitted a second time.

The portable text-agent protocol also recognises two lifecycle markers:

```text
[[VS_FINAL]]
```

means the requested work is actually complete.

```text
[[VS_NEED_USER question="Which environment should I target?" option1="Development" option2="Production"]]
```

Options are optional; existing question-only markers remain valid. A bounded set of up to eight `optionN` labels can be shown as selectable choices. Escape quotes and backslashes with a backslash. Selecting an option submits its label as the user's answer and does not grant plan or action approval. When no options are supplied, the user can reply freely.

means execution cannot safely continue without user input. Models are instructed to use this only for real blockers such as missing credentials, destructive-action permission, missing information, or an unavoidable user decision—not merely to ask whether they should proceed.

VibeSolaris still has a finite autonomous-round safety limit so a badly behaved model cannot loop forever. Planning-only retries are separately bounded and are visible in the activity trace as `auto-continue` events.

## Files, commands, and AGENT.MD

VibeSolaris is an agent, not only a chat client.

At startup it detects the operating system, OS release, CPU architecture, current working directory, and available project instructions. That information is added to the model context so an agent can distinguish, for example, Solaris/SPARC from Linux/x86-64.

### AGENT.MD

Place an `AGENT.MD` file in the project where you launch VibeSolaris. It can contain instructions such as:

```markdown
# Project instructions

- This project targets Solaris 11.4 SPARC and x86-64.
- Use portable C89/C90-style constructs where practical.
- Do not introduce GTK, Qt, Electron, Node, or Java dependencies.
- Run `make` after modifying C sources.
- Keep command execution visible in the activity trace.
```

An example is provided at:

```text
examples/AGENT.MD
```

### Local tools

The agent can request host operations including:

- reading a file
- writing/editing a file
- running a shell command

VibeSolaris returns the operation result to the model and can continue for a bounded number of tool rounds.

Run the program as an ordinary user in the project directory you intend it to modify.

## Project memory and plan history

Each project keeps durable state in a `.vibesolaris/` directory inside the working copy, so the agent remembers across sessions what it would otherwise lose when the program closes:

- `.vibesolaris/memory.md` — durable project memory, loaded into the system prompt every turn (capped at 4 KB). The agent is taught to append lasting facts here itself — build/test steps, platform quirks, design decisions, pending issues — using its regular file tools. Review or prune the file any time; the agent never deletes entries on its own.
- `.vibesolaris/plan.md` — live mirror of the currently accepted plan with per-task status, rewritten at the end of every turn. On the first turn of a new session an incomplete stored plan is restored into the workflow automatically, so multi-session tasks resume where they stopped. Completed plans are not restored.
- `.vibesolaris/plans/` — history of past plans, Claude Code-style. When the last task of a plan completes, the finished plan (with its final task progress) is archived here as `<timestamp>_<plan-slug>.md` marked `status: completed`. When a new, differently-titled plan replaces one that was still in progress, the abandoned plan is archived the same way marked `status: superseded`. Every archive is a self-contained Markdown file with a small front-matter header (`status`, `archived_at`, `title`) followed by the familiar plan body, so the full record of what was planned and what happened stays in the project.
- `.vibesolaris/sessions/` — per-day log of turn outcomes (request, rounds, token counts, a bounded answer excerpt).

Use `/plans` in the TUI to see the history: archived plans with their status, plus the current plan and whether it is in progress or completed. Use `/plan` to inspect the live plan itself.

Everything degrades to a no-op when the directory cannot be created, so read-only working copies are never polluted by force.

## MCP

VibeSolaris supports MCP servers over:

- local `stdio` (`stdin` is accepted as an alias in the UI)
- remote Streamable HTTP

### Local MCP server

```text
/mcp add-stdio files python3 /opt/mcp/files_server.py
```

or:

```text
/mcp add-stdin files python3 /opt/mcp/files_server.py
```

### Remote MCP server

Without authentication:

```text
/mcp add-http search https://mcp.example.com/mcp
```

With a bearer token:

```text
/mcp add-http search https://mcp.example.com/mcp YOUR_TOKEN
```

Inspect servers/tools:

```text
/mcp list
/mcp refresh
/mcp tools
```

Remove one:

```text
/mcp remove search
```

MCP definitions and remote bearer tokens are included in the encrypted autosaved configuration.

### Adding MCP servers via the config file

Servers can also be declared directly in the autosaved configuration (`~/.vibesolaris/config.enc`, managed with `/globalconfig save|load`) instead of the TUI commands. Use one `mcp_count` line followed by one block of fields per server, indexed from 0:

```text
mcp_count=2
mcp_0_name=files
mcp_0_transport=stdio
mcp_0_target=python3 /opt/mcp/files_server.py
mcp_0_enabled=1
mcp_1_name=search
mcp_1_transport=http
mcp_1_target=https://mcp.example.com/mcp
mcp_1_auth=YOUR_TOKEN
mcp_1_enabled=1
```

- `transport` is `stdio` for local commands (anything else is treated as `stdio`) or `http` for remote Streamable HTTP servers.
- `target` is the full command line for `stdio` servers, or the URL for `http` servers.
- `auth` is the bearer token for `http` servers; omit it for unauthenticated endpoints.
- `enabled` is `1` or `0`; disabled servers stay configured but are not connected.

After editing, load the file with `/globalconfig load` or restart; `/mcp list` should show the new servers.

See `MCP.md` for transport/protocol details.

## Skills

Skills are reusable prompt-procedure files the agent can load mid-task — the same pattern as Claude Code's `SKILL.md`. A skill is a directory under `~/.vibesolaris/skills/<name>/` containing a `SKILL.md` file whose body is the procedure text (Markdown, plain instructions, anything prompt-shaped):

```text
~/.vibesolaris/skills/pdf-report/SKILL.md
```

The skill's name is the directory (or file) name — `~/.vibesolaris/skills/pdf-report/SKILL.md` becomes `pdf-report`. An optional YAML front-matter block at the top of the file is skipped on load and is only scanned for one hint: `mode: fork` marks the skill as invoke-on-demand instead of the default. In the default mode the skill body is injected inline into the system prompt at startup; in `fork` mode it is loaded only when the agent invokes it. In both cases the agent calls one with the `skill` tool (`[[VS_TOOL skill name="pdf-report" input="..."]]`) and receives the skill body as the tool result. Manage them from the TUI:

```text
/skills            list loaded skills and their descriptions
/skills list       same, explicitly
```

To add a skill, create the directory and `SKILL.md`, then restart or run `/skills list` to confirm it was picked up.

## Activity trace

VibeSolaris records an execution trace for each agent turn. It includes observable actions such as:

- agent turn start/completion
- full continuation/model input sent by the agent loop
- model round number and provider/model/protocol used
- full model output returned to the agent loop
- provider-returned reasoning/thinking text when the API deliberately exposes it
- local file read/write requests
- shell commands, exit status, and captured output
- MCP discovery, server/tool calls, and results

The TUI prints each trace event live as it occurs, so model inputs/outputs, public reasoning, local tools, commands, and MCP calls are visible while the turn is still running. `/trace` shows the completed trace again afterwards.

The GUI displays a collapsed per-prompt Activity disclosure row; clicking it reveals the full selectable/copyable trace text. The model is also instructed to include a short **public rationale** before tool actions and to say when it changes approach, so strategy changes remain understandable without relying on hidden internals.

`[reasoning]` is shown only when a provider deliberately returns a reasoning/thinking field (for example an OpenAI-compatible `reasoning_content`, Anthropic-style `thinking`, a reasoning summary field, or explicit `<think>...</think>` content). VibeSolaris does **not** invent, reconstruct, or bypass a provider's hidden/private chain-of-thought.

### Conversation token usage

Both front ends keep a running total of **provider-reported token usage for the current conversation**. The TUI prints the total after every answer and exposes it with `/usage`; the GUI shows total, input, and output tokens in the sidebar. Starting a new chat or using `/history clear` resets the conversation counters.

OpenAI-compatible providers normally report `prompt_tokens`, `completion_tokens`, and `total_tokens`; Anthropic-compatible providers report input/output usage with cache fields; Gemini reports its usage metadata. VibeSolaris normalises those values into input/output/total counters. If a provider does not return usage metadata, the interfaces say that token usage has not been reported rather than estimating it.

## Caching

Caching is enabled by default.

VibeSolaris has three related mechanisms:

1. provider prompt/context caching where supported by the selected adapter/provider
2. local unchanged-file/image caching
3. bounded append-only conversation history with compaction

Check TUI statistics with:

```text
/cache status
```

Clear local cache/statistics:

```text
/cache clear
```

See `CACHING.md` for details.

## Encrypted configuration

VibeSolaris automatically chooses a configuration directory in this order:

1. `VIBESOLARIS_GLOBAL_CONFIG_DIR` if explicitly set.
2. `/etc/vibesolaris` if the current user can write it.
3. `~/.vibesolaris` otherwise.

For normal desktop use the third case is expected, which means every Unix account receives separate encrypted settings.

Typical files:

```text
~/.vibesolaris/config.enc
~/.vibesolaris/master.key
```

Default permissions are:

```text
~/.vibesolaris             0700
config.enc                  0600
master.key                  0600
```

The encrypted config includes provider selection, per-provider model/API key, per-protocol URL, cache settings, OAuth configuration/session values, and MCP server definitions/authentication.

Encryption uses AES-256-CBC plus encrypt-then-MAC HMAC-SHA256 with independently derived keys and a random IV for each save. This protects the configuration from casual disclosure and detects ciphertext modification, but a user/root attacker who can read both `config.enc` and `master.key` can still decrypt it.

For externally managed key material, set a 64-hex-character key:

```sh
export VIBESOLARIS_MASTER_KEY=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
```

Check the active location:

```text
/globalconfig status
```

The optional `setup-system-config.sh` exists only for administrators who intentionally want an account to use `/etc/vibesolaris`; it is not required for normal per-user operation.

See `SECURITY.md`.

## Subagents

The agent can delegate a focused task to an isolated subagent, and you can start one with `/subagent TASK` in the TUI or GUI. Subagent activity appears in the activity trace with a `[sub#N dK]` prefix. See `SUBAGENTS.md`.

## OAuth

VibeSolaris contains a generic native-app OAuth 2.0 Authorisation Code + PKCE implementation with:

- S256 PKCE
- random state
- state validation
- loopback callback listener
- token exchange
- refresh-token handling
- logout

It does **not** rely on the Codex command/package and it does not collect a ChatGPT password or scrape browser cookies.

The OAuth settings are configurable because VibeSolaris must not invent private or undocumented provider credentials/endpoints. Configure Client ID, authorisation URL, token URL, scopes, and redirect URI only when legitimate application values are available.

TUI commands:

```text
/oauth status
/oauth client CLIENT_ID
/oauth authorize URL
/oauth token URL
/oauth scopes SCOPE_LIST
/oauth redirect http://127.0.0.1:14555/callback
/oauth save
/oauth login
/oauth logout
```

`/login` is an alias for `/oauth login`.

See `OAUTH.md`.

## Build/package output

`build.sh` writes output under `dist/`.

Linux examples:

```text
dist/vibesolaris-0.9.7-linux-x86_64.tar.gz
dist/vibesolaris-0.9.7-linux-sparc64.tar.gz
```

BSD and Darwin builds produce OS-labelled tar bundles, for example:

```text
dist/vibesolaris-0.9.7-freebsd-x86_64.tar.gz
dist/vibesolaris-0.9.7-darwin-arm64.tar.gz
dist/vibesolaris-0.9.7-darwin-ppc.tar.gz
```

On Solaris, `build.sh` uses SVR4 `pkgmk`/`pkgtrans` when available and otherwise creates a tar archive.

The installation tree uses `/usr/local/bin` for the binaries and `/usr/local/share/vibesolaris` for documentation/examples.


## Stability on large operations

VibeSolaris 0.10.5 hardens both front ends for long model/tool runs and large data.

The X11 GUI runs the agent on a background POSIX worker thread.  Xlib remains on the
main thread, with live activity delivered over a pipe, so a slow API request, MCP
call, build, or other command does not freeze ordinary window events.  While a turn
is running you can continue to scroll, select/copy text, resize the window, and type
the next message into the composer.  Provider/configuration and attachment changes
are temporarily locked until that turn finishes so that the worker sees a stable
configuration.

While an agent turn is running, the GUI send button becomes a square **Stop** button;
click it or press **Esc** to request cancellation. In the TUI, press **Ctrl+C** during
agent work. Cancellation aborts an in-flight libcurl provider/MCP HTTP transfer,
terminates a running shell command process group, stops stdio MCP waiting promptly,
and prevents the agent from starting another tool/model round. The program itself
stays open and the completed trace records the stop.

Large data is bounded deliberately instead of allowing accidental unlimited RAM
growth:

- HTTP responses are capped at 64 MiB.
- Constructed provider request bodies are capped at 96 MiB.
- Command output is captured in a bounded 1 MiB head/tail buffer; excess output is
  drained so the child process cannot block merely because VibeSolaris stopped
  reading it.
- Raw command capture remains bounded at 1 MiB, but command output sent back to the
  model is compacted to about 256 KiB. A combined tool/MCP batch is bounded to about
  192 KiB. Large-file reads should use `start_line`/`max_lines` rather than relying
  on head/tail truncation.
- Large text attachments are compacted to 4 MiB for model context while preserving
  both their beginning and end.
- Activity trace storage is capped at 8 MiB, and any individual trace event is compacted to about 128 KiB before retention. Front ends compact the live rendering separately, so a huge prompt or warning dump cannot consume terminal paint time or tens of MiB of trace memory.
- Multi-megabyte files/images are not duplicated in the in-memory file cache.
- Image base64 encoding is streamed from a fixed-size input buffer rather than
  loading both the complete binary image and its expanded base64 form at once.

These limits are safety rails for an interactive coding agent.  They do not limit
files that a command edits on disk; they limit how much command/API/attachment data
VibeSolaris keeps or sends in one in-memory operation.  When a limit is reached the
Activity trace records a `limit` event instead of silently exhausting memory.

Long autonomous turns now use a separate bounded working context instead of adding
every tool cycle to permanent conversation history. The original task remains
anchored in each continuation prompt. By default, every eight autonomous rounds (or
earlier when the working-context budget is becoming full), VibeSolaris asks the
selected model for a dense internal working-state checkpoint and then discards the
older raw intermediate exchanges. The checkpoint preserves important files, errors,
tests, decisions and remaining work while dropping repeated protocol text and bulky
logs. The checkpoint itself is bounded to 24 KiB and the recent un-compacted working
set is bounded to roughly 256 KiB.

Set `VIBESOLARIS_AGENT_COMPACT_ROUNDS=4..64` to change the interval, or `0` to
disable semantic compaction. Compaction is an extra provider request at each
checkpoint, but for long jobs it prevents the prompt from growing every round and
usually saves substantially more repeated input than the checkpoint request costs.

When an autonomous turn finishes, only the original user request and final assistant
answer are added to normal conversation history. Tool transcripts remain visible in
Activity for the current turn but do not permanently consume future model context.

The command runner now captures **both stdout and stderr**, always returns the
command exit status to the model, and explicitly tells the model that the command
tool remains available after a failed command. Commands run with stdin connected to
`/dev/null` so an unexpected interactive prompt cannot silently consume GUI/TUI
input. A portable watchdog terminates a stuck command (including a child that leaves
the output pipe open) after 30 minutes by default.
Override that timeout (10 to 86400 seconds) with, for example:

```sh
VIBESOLARIS_COMMAND_TIMEOUT=7200 ./vibesolaris-gui
```


The default autonomous ceiling is 64 model rounds. Extremely large jobs can raise
it without recompiling, up to 256 rounds:

```sh
VIBESOLARIS_MAX_AGENT_ROUNDS=128 ./vibesolaris-gui
```

The ceiling remains finite to prevent a broken model/tool loop from spending tokens
or running commands indefinitely.

A timeout uses exit status `124`; it does **not** disable future command execution.
The completed trace buffer is large enough to retain up to 512 recent activity
entries, while the TUI still streams activity live as it occurs.

## Troubleshooting

### `curl/curl.h: No such file or directory`

The curl command may be installed while the development headers are not.

Fedora/RHEL-family:

```sh
sudo dnf install libcurl-devel
```

Debian/Ubuntu:

```sh
sudo apt-get install libcurl4-openssl-dev
```

### `X11/Xlib.h` missing

Install X11 development headers, or build TUI-only:

```sh
VS_NO_GUI=1 ./build.sh
```

### OpenSSL headers/libcrypto missing

Install the OpenSSL development package (`openssl-devel`, `libssl-dev`, or the platform equivalent).

### Solaris `make` behaves differently from GNU make

The supplied Makefile uses explicit object targets and avoids GNU-only `?=`/pattern-rule assumptions specifically for classic Solaris `make` compatibility. Prefer the bundled Makefile rather than replacing it with a GNU-specific one.

### Source files are reported as being “in the future”

That means the system clock and archive timestamps differ. It is normally harmless, but correcting VM/NTP time will remove the warning.

### Colours appear as escape sequences

Use:

```sh
./vibesolaris --no-colour
```

or:

```sh
NO_COLOR=1 ./vibesolaris
```

### Settings are not remembered

Run:

```text
/globalconfig status
```

For a normal user the path should usually be under `~/.vibesolaris`. Confirm that the home directory is writable and that the process has permission to create that directory.

### GUI clipboard paste does not work

VibeSolaris uses standard X11 `CLIPBOARD` and PRIMARY selections. On Wayland, run it through an XWayland-capable session. Ctrl/Meta+V uses CLIPBOARD; middle-click uses PRIMARY.

### Drag-and-drop does not work

The file manager must expose X11/XWayland XDND `text/uri-list`. You can always use the `+` attachment button or Ctrl/Meta+O instead.

## Security

VibeSolaris is deliberately capable of modifying your computer. It can run shell commands and write files when the selected model requests those tools.

Recommended practice:

- run it as an unprivileged user
- launch it inside the project directory you intend the agent to access
- inspect the activity trace
- avoid storing unrelated secrets in files accessible to the agent
- use narrowly scoped provider/MCP credentials where possible
- review `SECURITY.md`

The encrypted config protects data at rest from casual reading but does not protect it from root, the same logged-in user, process compromise, or malware with equivalent permissions.

## Licence

VibeSolaris is released under **The Unlicense**.

The project is dedicated to the public domain to the extent permitted by law. You may copy, modify, publish, use, compile, sell, or distribute it for any purpose, subject to the warranty disclaimer in `LICENSE`.

See the full text in [`LICENSE`](LICENSE).

### Shared last-used provider and model

The GUI and TUI use the **same encrypted configuration**. The active provider and the last model used for every provider are saved automatically. If you select `qwen` and `qwen3.8-max` in the GUI, close it, and then start the TUI, the TUI starts on that same provider/model. Changing it in the TUI works the same way in reverse.

The normal per-user location is `~/.vibesolaris/config.enc` when `/etc/vibesolaris` is not writable. Use `/globalconfig status` in the TUI to see the exact file in use. The active provider/model are restored **after** all per-provider settings are loaded, so older configuration-file ordering cannot reset the model to a built-in default.

## Live GUI activity

The GUI shows an **Activity** disclosure row for every prompt. The row is collapsed by default, but its summary is updated **while the turn is still running**. Model requests, local tools, commands, file operations and MCP calls are appended to that prompt's trace as they happen; you do not need to wait for the final assistant response before seeing progress.

Click the disclosure row to expand or collapse the full numbered trace. Full model input/output is retained there, along with provider-returned reasoning/thinking when the API exposes it. Hidden/private chain-of-thought is not fabricated or bypassed.

While the agent is working, the send control changes into a square **Stop** button. Click it or press **Esc** to cancel the current turn without closing VibeSolaris.

## UTF-8, Spanish, Chinese and other languages

VibeSolaris keeps conversation text as UTF-8. The GUI now uses the X11 international input method/font-set APIs (`XIM`, `XIC`, `Xutf8LookupString`/`XmbLookupString`, and `Xutf8DrawString`/`XmbDrawString`) rather than treating keyboard input and display text as single-byte characters. Cursor movement, deletion, wrapping, selection and truncation also stay on UTF-8 code-point boundaries. JSON `\\uXXXX` escapes, including UTF-16 surrogate pairs, are decoded into UTF-8 before display.

This permits text such as `¡Hola! ¿Cómo estás?`, `中文`, `日本語`, and other Unicode text to pass through the editor and provider layer correctly. Because the GUI deliberately remains **pure Xlib** for old Solaris portability, the X server must still have fonts containing the glyphs you want to display. A minimal X server with only Latin core fonts cannot draw Chinese glyphs even though VibeSolaris has the correct UTF-8 bytes.

The GUI honours these optional font-set environment variables when a legacy X11 installation needs an explicit multilingual font set:

```sh
VIBESOLARIS_FONTSET='-*-fixed-medium-r-normal--*-*-*-*-*-*-iso10646-1,*' \
VIBESOLARIS_FONTSET_BOLD='-*-fixed-bold-r-normal--*-*-*-*-*-*-iso10646-1,*' \
./vibesolaris-gui
```

The exact XLFD/font-set pattern depends on the fonts installed on that X server. Modern Linux/XQuartz/Solaris desktops with a suitable Unicode/CJK X11 font normally need no override. Input methods configured through the user's locale/XIM environment are used when available.

### Chinese/CJK fonts for the pure-Xlib GUI

For VibeSolaris's current `XFontSet` renderer, an actual X11 bitmap/core font is the most predictable option on older servers. Modern Noto CJK outline fonts are also excellent, but a legacy X server may need the font directory added to its X font path before `XCreateFontSet` can use them. After installing fonts, restarting X is the simplest option; alternatively inspect available X fonts with `xlsfonts` and the current font path with `xset q`.

Recommended starting points:

- **Debian / Ubuntu:** `sudo apt install xfonts-wqy xfonts-unifont`. `xfonts-wqy` is WenQuanYi Bitmap Song specifically packaged as a Chinese X font; `xfonts-unifont` is a broad Unicode bitmap fallback. Modern desktops may additionally use `fonts-noto-cjk`.
- **Fedora:** `sudo dnf install wqy-bitmap-fonts wqy-unibit-fonts`. WenQuanYi Bitmap has extensive Simplified/Traditional Chinese coverage and Unibit is a broad Unicode bitmap fallback. `google-noto-sans-cjk-fonts` is a good modern outline-font addition. On RHEL-family systems, exact availability can depend on the enabled repositories/EPEL.
- **Arch Linux:** `sudo pacman -S noto-fonts-cjk` provides the maintained Noto CJK family. Because this is an outline-font package rather than a classic PCF/BDF X font, verify that XQuartz/Xorg exposes it to the Xlib font set; if not, use an X11 bitmap CJK package from the repository/AUR or add a generated X font directory to the server font path.
- **FreeBSD:** `pkg install wqy` is a useful X11-oriented WenQuanYi choice; current ports also provide Noto CJK families such as `noto-sans-sc`/`noto-sans-tc`.
- **OpenBSD:** `pkg_add noto-cjk`. Current OpenBSD package sets provide `noto-cjk` on architectures including SPARC64 and PowerPC64.
- **NetBSD/pkgsrc:** `pkgin install noto-cjk-fonts`.
- **Oracle Solaris 11:** `pkg install system/font/truetype/wqy-zenhei system/font/truetype/arphic-ukai system/font/truetype/arphic-uming`. Solaris 11 ships these Chinese font families; older Solaris releases may instead rely on locale-specific bitmap fonts under `/usr/openwin/lib/locale/.../X11/fonts`.
- **macOS/XQuartz:** `brew install --cask font-noto-sans-cjk` (or the SC/TC-specific Noto cask). Restart XQuartz after installing. If the font is visible to macOS but not to Xlib, add an X11-visible font directory or use an explicit `VIBESOLARIS_FONTSET` pattern.

For Simplified Chinese specifically, a good test string is:

```text
VibeSolaris 中文测试：你好，世界。
```

If the bytes copy/paste correctly but boxes appear on screen, the UTF-8 path is working and the problem is **glyph/font availability**, not model output corruption.

## Compact GUI for lower-resolution displays

The GUI automatically switches to a compact sidebar when the window is approximately 1100 pixels wide or less, or 800 pixels tall or less. At 1024×768 this reduces the sidebar width, button heights, vertical spacing and secondary sidebar information while retaining provider/model/authentication controls and token usage. The initial window size is also clamped to the current X11 display so it does not start larger than the screen.

## Recovering from failed commands without asking the user

VibeSolaris 0.10.5 distinguishes a **command failure** from a **command-runner failure**. A shell syntax error, compiler diagnostic, non-zero exit status, or timeout is returned to the model as a normal tool result with `COMMAND_RUNNER_STATUS: operational`. The model is expected to inspect the error, correct the command, and continue the active task automatically.

Some models occasionally hallucinate that `VS_TOOL` or `TOOL_RESULT` has disappeared after seeing a failed shell command. There is no separate hidden result channel: VibeSolaris places the tool result directly into the next continuation message. If a model nevertheless asks the user to “restore VS_TOOL”, says that no `TOOL_RESULT` arrived, or claims that commands are unavailable immediately after an operational result, the host now runs a tiny local health probe. When that probe succeeds, the false blocker is ignored, a `tool-health` event appears in Activity, the previous tool result is re-anchored, and the model is told to correct the command and continue.

A genuine host-level failure to `fork`, create the command pipe, or communicate with the child is still reported as `COMMAND_RUNNER_STATUS: host_error`; VibeSolaris does not conceal a real local execution failure.


### False tool-bridge claims before any tool call

VibeSolaris 0.10.5 also handles a model that claims the tool bridge is broken **without actually issuing a `VS_TOOL` directive**. For an execution task, statements such as “VS_TOOL is not returning `TOOL_RESULT`”, “re-enable the workspace tool bridge”, or “I cannot run commands” cause the host to run an independent command-runner health probe before any `VS_NEED_USER` request is honoured. If the probe succeeds, the blocker is suppressed, Activity records the recovery, and the model is reminded of the exact directive syntax, for example:

```text
[[VS_TOOL run cmd="pwd && uname -a"]]
```

This prevents a model from confusing *describing a command* with *actually asking VibeSolaris to execute it*. A user prompt is required only when the host probe itself fails or the task truly needs missing information, credentials, destructive-action permission, or an unsafe-to-infer decision.



## 0.12.0 — project graphs, web research, and quieter interactive UIs

The GUI now includes an interactive force-directed project graph with file-dependency and C/C++ structure-field modes. Graph construction is implemented with native filesystem parsing rather than an external indexing service, and the same graph data is available to the coding agent and TUI. The TUI can print a compact graph summary or export Graphviz DOT.

The agent now has native `web_search` and `web_fetch` tools. Search uses **Tavily by default**, with DuckDuckGo HTML as a fallback if Tavily is unavailable. Page fetches are converted to bounded text before entering model context. This lets Solaris hosts research current documentation without assuming a GNU/Linux browser or shell utility stack.

Tavily works in rate-limited keyless mode without configuration. For authenticated access, set `TAVILY_API_KEY` in the environment before launching VibeSolaris (for example, `export TAVILY_API_KEY='your-key'`). Keep the key out of source control. The application calls Tavily's REST API directly; no Tavily CLI or additional runtime is required.

A nonempty `VIBESOLARIS_SEARCH_URL` explicitly overrides Tavily and selects a compatible HTML search endpoint instead. The first literal `%s` in that URL is replaced with the URL-encoded query; otherwise the encoded query is appended. Tavily credentials are never sent to this override or to the DuckDuckGo fallback.

Terminal rendering is deliberately decoupled from retained agent/tool data. Large model prompts, command output, file dumps and traces are collapsed to short previews in compact mode instead of repainting thousands of lines. `/output compact|normal|full` controls the policy. The TUI also adds portable command history and `/` autocomplete, while the GUI adds slash suggestions, graph/web top-bar actions, bounded live activity previews, and local instant slash commands.

## 0.11.0 — bounded agent context, batching, and Solaris-native inspection

Long coding turns no longer append every intermediate tool prompt and model response
to permanent conversation history. VibeSolaris keeps a bounded ephemeral working
history, semantically compacts it into a dense checkpoint every eight rounds by
default, and stores only the original request plus final result when the turn ends.
Original attachments are one-shot within the autonomous turn, so a large file or
image is not retransmitted on every model/tool cycle.

The agent protocol now supports up to eight independent tool/MCP directives in one
model response. New native `list`, literal `search`, and ranged `read` tools replace
many source-navigation shell pipelines and make repository inspection independent of
whether the host utilities are GNU, BSD, or Solaris variants. Command results sent
to the model are also much more tightly bounded so a compiler dump cannot dominate
subsequent reasoning.

On SunOS/Solaris, the system prompt now explicitly treats utilities as Solaris/POSIX
unless GNU behavior was verified, prefers the native repository tools, names the
XPG4 shell/grep/awk choices, and points the model toward Solaris administration tools
instead of Linux-only commands. If a failed command looks like an unsupported option
or missing Linux/GNU utility, the host appends a Solaris-specific correction hint so
the model does not waste rounds retrying the same syntax.

## 0.10.7 — strict execution lifecycle and Solaris shell hardening

Execution turns no longer end merely because a model returns prose without a tool directive. Once any real tool has been used, this strict execution state remains active for the rest of the turn even when the original user acknowledgement was short or ambiguous. Once the original request is an execution request, or once a tool/MCP call has occurred in the current turn, VibeSolaris requires one of three explicit outcomes on subsequent model rounds: another `VS_TOOL`/`VS_MCP` action, `VS_NEED_USER` for a genuine blocker, or `VS_FINAL` for actual completion. Prose-only status and unsupported claims that the tool bridge stopped returning results are automatically continued instead of being shown as the final answer. Phrases such as `do all that`, `go ahead`, `proceed`, `continue`, `keep going`, and `carry on` are recognised as execution intent.

On Solaris, command execution now prefers `/usr/xpg4/bin/sh` when available because the historical `/bin/sh` is an older Bourne shell. The actual shell path is reported back to the model with every command result. Set `VIBESOLARIS_SHELL=/path/to/sh` to override the shell explicitly. Other systems continue to use `/bin/sh` unless an override is supplied.

## 0.10.6 — executable directives take precedence over final markers

Some models occasionally emit a real `[[VS_TOOL ...]]` or `[[VS_MCP ...]]` directive inside explanatory prose and then append `[[VS_FINAL]]` in the same response. Earlier releases could honour the final marker first, leaving the literal tool directive visible in the answer without executing it.

VibeSolaris 0.10.6 parses executable directives before lifecycle markers. If a response contains a tool/MCP directive, that directive is executed even when `VS_FINAL` or `VS_NEED_USER` also appears in the response. A premature `VS_FINAL` is removed and Activity records `deferred premature VS_FINAL because an executable directive is pending`. Final completion is accepted only on a subsequent response containing no pending executable directive. This applies equally to directives on their own line, embedded in prose, or surrounded by Markdown text.