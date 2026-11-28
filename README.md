# Switchyard

Switchyard is a native Nocturne ABI 2 workspace for interactive CLI agents and Git branch review. The terminal and linked GTK window share a component tree, selection, and composer.

![A local Git observer streaming its colored patch and tool events through Switchyard](media/live.webp)

This terminal recording follows a local Git observer through its patch, tool call, and plan. Switchyard preserves the foreground and background colors emitted by interactive CLIs, including ANSI, 256-color, and RGB output.

## The agent desk

![Two local agents exchange a chief’s instruction and a worker acknowledgment inside Switchyard](media/coordination.webp)

This recording uses two scripted local agents. The writer reports a file edit, the coordinator reads the operator’s mandate and sends the writer a request, and the writer acknowledges it on the Party Line.

Every agent has a row in the score. Select a row, then choose **Prose**, **Tools**, **Edits**, or **Policy** to follow that part of its work. An edit lists the path or page when the provider supplies it. **Diff** shows the staged and unstaged changes in the whole project. **Live** returns to the provider’s own terminal. The animated Nocturne prompt and caret take their color from the selected agent. Press **m** to hold motion.

| View | Shortcut | What you can do |
| --- | --- | --- |
| Prose | **l** | Read the agent’s reported messages and your submitted messages |
| Tools | **o** | Inspect calls and their associated results |
| Edits | **w** | Follow reported write, edit and patch operations |
| Policy | **y** | Inspect reported permission needs and the current provider menu. Press **s** to interact |
| Diff | **d** | Inspect the actual Git working tree |
| Party | **h** | Read the shared project conversation. **i** posts a message and **Invite** drafts joining instructions in the selected agent’s terminal |
| Chief | **c** | Appoint the selected agent, edit its mandate, read its dispatches, and prepare a briefing |

### Put an agent on watch

Launch a worker and a second agent. Use **Party → Invite** on the worker, review the invitation in its terminal and press **Enter**. Select the second agent with **j/k**, open **Chief**, and choose **Appoint**. Choose **Mandate** and write a priority, for example “Tell me when the API changes, group documentation edits, and ask me before publishing.” Choose **Brief**, review the prepared prompt, and press **Enter** in the chief’s terminal.

While the desk is connected, it collects recent observations across the project. The chief reads them with its own model and shell tools, posts reports to the line and addresses guidance to workers. **Chief** shows its dispatches alongside recent worker activity. Workers read addressed guidance between tasks. **x** in Chief pauses the watch. Appointments, priorities and messages survive closing and reopening the desk. Starting a briefing uses the appointed provider’s usual account and permissions.

From any agent launched in the project, these commands use its session identity:

```sh
switchyard-party who
switchyard-party say 'The recovery path is ready for review.'
switchyard-party say '@writer-a1b2c3d4 Check the heading hierarchy.'
switchyard-party inbox
switchyard-party read
switchyard-party brief
switchyard-party watch --timeout 25
```

Use the exact worker name from `who`. Messages share the fleet’s project-specific `partyline.md` and are visible to local `party say/read` users. Names identify local processes and carry no signed provenance. A watch returns when the brief changes or the timeout elapses. A chief can request the next update while its provider session is active.

## Live agents

Run `switchyard` in your project directory. The live desk also works outside Git. To start with a particular CLI or model:

```sh
switchyard live --agent codex .
switchyard live --agent claude --model sonnet .
switchyard live --agent agy .
switchyard live --agent /path/to/another-interactive-cli .
```

Use **1** for Claude, **2** for Codex, **3** for Agy, or **4** for Gemini. Each launch creates an independent interactive terminal. **j/k** selects the agent, **i** opens its message line, and **Enter** submits. **t** attaches to the original terminal for menus, approvals, and model selection. **F12** detaches. **q** closes the desk. Reopening Switchyard in the same directory reconnects to its tmux session. To finish a provider session, use that CLI’s own exit action.

Each row in the score records observations for one agent, with the newest at the right. A dot is a change to the terminal screen. ◆ is a tool call, ◇ a result, ╫ a plan, ▥ a usage report, and › operator input. The right edge names the latest observation. Click a mark or use **[ / ]** to hold that event and inspect its payload while the agents continue. Click a row label to change agents within the current view. Press **s** to follow the selected terminal again. Use **Tab** to cycle views, or jump directly:

| Key | View |
| --- | --- |
| **s** | Live terminal and recent scrollback |
| **e** | Timestamped calls, results, messages and usage |
| **p** | Plan and task tool calls, including step status when reported |
| **u** | Input and output counts with output growth between provider reports |
| **d** | Current directory’s Git status, staged and unstaged patches, and new paths |

In the live terminal, arrows and Enter go directly to the selected agent. Click a folder-trust choice to highlight it, then press Enter or click the Enter control to confirm. Page Up/Down scroll, and Home returns to live input. Git changes belong to the shared working tree. Claude and Gemini records are matched by the session UUID. Codex reads a rollout when its session process exposes one. Agy and other CLIs always have the native terminal stream. Custom adapters can append JSON lines to their session’s `SWITCHYARD_EVENT_FILE`. Each line contains `kind` (tool, result, edit, policy, plan, text, or usage), `title`, and `detail`. Link a tool call and result by giving both the same `id`. A usage line accepts a stable `id`, `input_tokens`, and `output_tokens`. Repeated counts for the same ID update that measurement. Provider usage arrives in batches.

## Build

Linux builds use GTK 4, JSON-GLib development files, CMake and an installed [Nocturne SDK 2](https://github.com/arf-io/nocturne-sdk) with the POSIX host. The live runtime uses Python 3 and tmux. Git powers the file and review views.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/nocturne-sdk
cmake --build build
git clone -b main night-shell.bundle night-shell
./build/switchyard review --tui night-shell
cmake --install build --prefix "$HOME/.local"
```

Run `python3 -m unittest discover` for adapter and input tests. On Linux, `python3 tests/live_desk.py build` also drives the compiled TUI with two local fixture processes and checks that a chief’s request reaches its worker.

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
