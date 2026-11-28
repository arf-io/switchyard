# Switchyard

Switchyard is a native Nocturne ABI 2 workspace for interactive CLI agents and Git branch review. The terminal and linked GTK window share a component tree, selection, and composer.

![A local Git observer streaming its colored patch and tool events through Switchyard](media/live.webp)

This terminal recording follows a local Git observer through its patch, tool call, and plan. Switchyard preserves the foreground and background colors emitted by interactive CLIs, including ANSI, 256-color, and RGB output.

## Live agents

Run `switchyard` in your project directory. The live desk also works outside Git. To start with a particular CLI or model:

```sh
switchyard live --agent codex .
switchyard live --agent claude --model sonnet .
switchyard live --agent agy .
switchyard live --agent /path/to/another-interactive-cli .
```

Use **1** for Claude, **2** for Codex, **3** for Agy, or **4** for Gemini. Each launch creates an independent interactive terminal. **j/k** selects the agent, **i** opens its message line, and **Enter** submits. **t** attaches to the original terminal for menus, approvals, and model selection. **F12** detaches. **q** closes the desk. Reopening Switchyard in the same directory reconnects to its tmux session. To finish a provider session, use that CLI’s own exit action.

Each row in the score records observations for one agent, with the newest at the right. A dot is a change to the terminal screen. ◆ is a tool call, ◇ a result, ╫ a plan, ▥ a usage report, and › operator input. The right edge names the latest observation. Click a mark or use **[ / ]** to hold that event and inspect its payload while the agents continue. Click a row label or press **s** to follow the terminal again. Use **Tab** to cycle views, or jump directly:

| Key | View |
| --- | --- |
| **s** | Live terminal and recent scrollback |
| **e** | Timestamped calls, results, messages and usage |
| **p** | Plan and task tool calls, including step status when reported |
| **u** | Input and output counts with output growth between provider reports |
| **d** | Current directory’s Git status, staged and unstaged patches, and new paths |

In the live terminal, arrows and Enter go directly to the selected agent. Click a folder-trust choice to highlight it, then press Enter or click the Enter control to confirm. Page Up/Down scroll, and Home returns to live input. Git changes belong to the shared working tree. Claude and Gemini records are matched by the session UUID. Codex reads a rollout when its session process exposes one. Agy and other CLIs always have the native terminal stream. Custom adapters can append JSON lines to their session’s `SWITCHYARD_EVENT_FILE`. Each line contains `kind` (tool, result, plan, text, or usage), `title`, and `detail`. A usage line accepts a stable `id`, `input_tokens`, and `output_tokens`. Repeated counts for the same ID update that measurement. Provider usage arrives in batches.

## Build

Linux builds use GTK 4, JSON-GLib development files, CMake and an installed [Nocturne SDK 2](https://github.com/arf-io/nocturne-sdk) with the POSIX host. The live runtime uses Python 3 and tmux. Git powers the file and review views.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/nocturne-sdk
cmake --build build
git clone -b main night-shell.bundle night-shell
./build/switchyard review --tui night-shell
cmake --install build --prefix "$HOME/.local"
```

Use **g** from a terminal to open or hide a linked graphical window. The executable also accepts **--gui** and **--both**. The default repository is the current directory.

## Fleet review

![Handing a branch to another reviewer and inspecting the Git diff](media/fleet-review.webp)

The desk opens on the agent branch tips found in the loaded history. The bundled session contains Echo, Spool and Quill. The startup checks run Git concurrently and compare each proposal to its merge base with HEAD. The activity pane records file and line totals and operator decisions. The inspector lists changed files and paths shared with another proposal. A shared path warrants review and can contain independent edits.

- Select an agent in the roster or press **j/k**.
- **Patch** opens the selected commit. **Compare** (c) opens the difference from the first agent sharing a path. When the proposal has no such peer, Compare uses its merge base.
- **Hand off** (e) sends a review request naming the revision and shared paths to the peer. For an independent proposal it chooses the next agent in roster order. The recipient's inbox opens. **Ack** acknowledges that request.
- **Hold** (h) or **Approve** (a) records a review decision. Press the action again to reopen it. **Check all** (x) reruns the local Git checks.
- **Rails** shows the commit graph. **Files** (f) lists files in the selected tree. **v** returns to the fleet. Arrow keys scroll the inspector and **q** closes the session.

This is a branch-backed prototype. Git checks execute locally. The inbox and approvals are local to the running session. Use the live desk to launch a model process and send it a message. Repositories without agent branches open in Git history. The history window holds up to 120 commits.

The night field moves in two depths behind translucent roster, activity, and proposal panes. The selected agent’s ink follows its cursor, and the proposal stays legible as the field moves underneath. On wider displays the upper-right rail shows the two agents sharing a path. Sending a review request moves a light from sender to recipient. Opening a diff or returning to Fleet slides the body while the masthead stays in place.

Press **m** to hold the field, settle the cursor, and switch screens instantly. Press **m** again to resume. Both hosts follow the same motion setting. The terminal batches each frame and brackets it for terminals with synchronized output support.
