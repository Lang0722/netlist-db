# Handover: a cli-tui backend in the Circuit Workbench

This note is for whoever has an agent loop for
[cli-tui](https://github.com/Lang0722/cli-tui) (a Go type that implements
`protocol.Backend`, or any program that speaks its JSON lines) and wants
it to answer on the agent page of the Circuit Workbench, with the tools
for the circuit. cli-tui's demo backend and its `examples/echo_agent.py`
run there today, without a change to them. The program in step 1 starts
the demo, so you can see each step work before your own backend takes
its place.

There are two ways:

- **The whole backend, in place of the built-in agent.** It is a program
  of its own, and the setting `agent.command` names it. The plugin does
  not have to change. Most of this note is about this way.
- **Parts of `backend/` in the built-in agent.** It uses two of them
  already. See [the end](#parts-of-cli-tui-in-the-built-in-agent).

## Who does what

The page is agenttui itself, unchanged, in a terminal. But agenttui does
not start the backend here. The plugin does, and every message goes
through it:

```
page (xterm.js) -- agenttui -- circuit-agent relay
                                      |
                                      |  JSON lines, both ways
                                      |
                               plugin (talk.js) -- your backend
                                      |                  |
                                      |  socket          |  MCP, on stdio
                                      |                  |
                                      +-------- circuit-agent mcp
```

| Part | Responsibility |
|---|---|
| Your backend | The model, the turns, the tools, the approvals, the saved sessions: what cli-tui expects of every backend. It needs to know nothing about the editor. |
| agenttui | Draws the conversation and takes what the person types, as in a terminal. |
| The plugin | Starts both for each conversation, and ends both. Passes every line on, and reads some of them: for its buttons, its notices, and to show a change side by side. Sends the messages of its commands ("Explain", "Checks", …). |
| `circuit-agent mcp` | Gives an agent the tools for the circuit, over MCP. |

## Where things are

In this folder, `editors/workbench/agent`:

| Path | What it is |
|---|---|
| `talk.js` | One conversation: its processes, their pipes, and what the plugin reads of the messages. |
| `extension.js` | `ownCommand` (which agent runs), `agentEnvironment`, `asks` and `showChange` (a question, a change), `run` and `say` (the commands). |
| `tools.js` | The tools for the circuit, the texts of the commands (`PROMPTS`), and what the model has to know about the tools (`ABOUT`). |
| `names.js` | What a name in an answer means: the links on the page. |
| `harness/` | The built-in agent, `circuit-agent`: a complete backend in Go. |
| `harness/workbench.go` | A client for the socket of the window, to copy from. Its first comment lists the questions. |
| `harness/mcp.go` | `circuit-agent mcp`. |
| `test/agent.js`, `test/talk.test.js` | An agent of 40 lines that sends the messages below, and the tests with it. |

## Wiring steps

### 1. Make it a program

A backend for the plugin reads ops from stdin and writes events to
stdout. cli-tui has the other side of that (`stdio.Start` runs such a
program); this is the side that is one. Save it as
`cmd/workbench-backend/main.go` in your clone of cli-tui, where all that
it needs is vendored:

```go
// Command workbench-backend serves a cli-tui backend to the agent page of
// the Circuit Workbench: ops come on stdin, events go to stdout.
package main

import (
	"bufio"
	"bytes"
	"context"
	"log"
	"os"
	"os/signal"
	"syscall"

	"agenttui/backend/mcpconn"
	"agenttui/backend/mock"
	"agenttui/protocol"
)

func main() {
	// Without this, a write to a page that is gone ends the program at
	// once, and the commands that it has started go on without it.
	signal.Notify(make(chan os.Signal, 1), syscall.SIGPIPE)

	seconds := 300.0
	circuit := mcpconn.ServerConfig{ // the tools for the circuit: step 3
		Command:        os.Getenv("CIRCUIT_AGENT"),
		Args:           []string{"mcp"},
		EnvVars:        []string{"CIRCUIT_WORKBENCH"},
		ToolTimeoutSec: &seconds,
	}
	// Your backend goes here. This is the demo.
	b, err := mock.NewWithOptions("", mock.Options{
		McpServers: map[string]mcpconn.ServerConfig{"circuit": circuit},
	})
	if err != nil {
		log.Fatal(err) // the page shows the last lines of stderr
	}
	serve(b)
	b.Close()
}

// serve gives the ops of the page to the backend and its events to the
// page, until the page is gone.
func serve(b protocol.Backend) {
	gone := make(chan struct{})
	go func() {
		defer close(gone)
		in := bufio.NewReader(os.Stdin)
		for {
			line, err := in.ReadBytes('\n') // of any length: people paste netlists
			if line = bytes.TrimSpace(line); len(line) > 0 {
				op, e := protocol.UnmarshalOp(line)
				if e != nil {
					log.Print(e) // an op of a newer page
				} else if _, isEnd := op.(protocol.Shutdown); isEnd {
					return
				} else if e := b.Submit(context.Background(), op); e != nil {
					log.Print(e)
				}
			}
			if err != nil {
				return // the end of stdin means the same as shutdown
			}
		}
	}()
	for {
		select {
		case <-gone:
			return
		case e, isOpen := <-b.Events():
			if !isOpen {
				return
			}
			line, err := protocol.MarshalEvent(e)
			if err != nil {
				log.Print(err)
				continue
			}
			if _, err := os.Stdout.Write(append(line, '\n')); err != nil {
				return
			}
		}
	}
}
```

```bash
CGO_ENABLED=0 go build -o workbench-backend ./cmd/workbench-backend
```

`CGO_ENABLED=0` makes a program that needs no library, so it also runs on
CentOS 7.

- **A Go module of your own** can hold this program, too. It finds cli-tui
  with a `replace`:

  ```bash
  go mod edit -replace agenttui=/path/to/cli-tui && go mod tidy
  ```

- **Another language.** Speak the JSON lines and skip this step:
  `examples/echo_agent.py` works as it is (it needs Python 3.9).
- **A harness that runs already** and listens at a Unix socket needs no
  program either: `circuit-agent relay /path/to/harness.sock` joins its
  stdin and stdout to that socket, one connection per conversation.

### 2. Name it in the settings

In the user's `settings.json` (`Ctrl+,`, then search `agent.command`):

```json
"agent.command": ["/path/to/workbench-backend"]
```

or `["python3", "/path/to/echo_agent.py"]`, or
`["/opt/circuit-workbench/resources/app/extensions/circuit-agent/bin/circuit-agent", "relay", "/path/to/harness.sock"]`.

It is a program and its arguments, not a line for a shell: `~`, `$HOME`
and quotes stay as they are. The setting is read for each new
conversation. A folder cannot set it, only the user.

### 3. Give it the tools for the circuit

Any MCP client can have them: the command is the program that the
variable `CIRCUIT_AGENT` names, with the argument `mcp`. In a config file
in the form of Codex:

```toml
[mcp_servers.circuit]
command = "/opt/circuit-workbench/resources/app/extensions/circuit-agent/bin/circuit-agent"
args = ["mcp"]
env_vars = ["CIRCUIT_WORKBENCH"]
tool_timeout_sec = 300
```

- **`CIRCUIT_WORKBENCH` has to reach it.** It names the socket of this
  window, and `mcpconn` hands on only a few variables by itself. Without
  it the tools ask the window that was opened last: the wrong one, as
  soon as there are two.
- **Give it time.** After a change, the window reads the netlist again
  before a tool answers. The built-in agent waits 5 minutes; the default
  of `mcpconn` is 60 seconds.
- **Give the model the server's instructions**
  (`InitializeResult().Instructions`). They say how paths and nets are
  written, and that the names in an answer are links.
- **No question is needed.** No tool writes a file, and all have the
  `readOnlyHint`. The built-in agent asks only where `circuit_compare` or
  `circuit_open` names a file outside of the folder, as for every file
  that it reads there.

| Tool | Gives |
|---|---|
| `circuit_overview` | The files, the top level, the cells with their sizes, what is simulated. The one to begin with. |
| `circuit_level` | One level: its ports, and each element with its nets and calculated values. |
| `circuit_net` | All that is on a net, through the whole hierarchy. |
| `circuit_find` | Devices, nets and cells by a part of their name. |
| `circuit_devices` | The devices below a level that fit a filter, with their operating points: "which are not in saturation?" |
| `circuit_uses` | Where a cell is used. |
| `circuit_checks` | What looks like a mistake. |
| `circuit_text` | The lines of a cell, or those around a device. |
| `circuit_simulation` | Analyses, measurements, parameters, and which operating point is shown. |
| `circuit_compare` | What is different from another version of the netlist. |
| `circuit_show` | Shows a device, a net or a block to the person, lit in the drawing. |
| `circuit_open` | Opens another netlist in the window. |

### 4. Tell the model where the person is

"What is this for?" is a whole question here, because the agent is told
what is selected. That comes from the socket of the window. It takes one
JSON object per line and answers with one:

```
→ {"id":1,"ask":"context"}
← {"id":1,"answer":{"text":"Netlist: /proj/ldo.sp\nLevel that is open in the schematic: XLDO.XAMP (cell error_amp)\nSelected: …"}}
← {"id":1,"error":"…"}        if it cannot answer
```

```go
// ask puts a question to the window: ask(map[string]any{"ask": "context"}, &r)
func ask(question map[string]any, answer any) error {
	link, err := net.Dial("unix", os.Getenv("CIRCUIT_WORKBENCH"))
	if err != nil {
		return err
	}
	defer link.Close()
	question["id"] = 1
	if err := json.NewEncoder(link).Encode(question); err != nil {
		return err
	}
	var r struct {
		Answer json.RawMessage
		Error  string
	}
	if err := json.NewDecoder(link).Decode(&r); err != nil {
		return err
	}
	if r.Error != "" {
		return errors.New(r.Error)
	}
	return json.Unmarshal(r.Answer, answer)
}
```

Ask before each message of the person, and put the text in front of the
message when it has changed. The built-in agent writes it as
`<workbench>…</workbench>`.

### 5. Let the editor make the changes

A file that is open in the editor can hold edits that are not saved. So
read and write such a file through the window. Then the person keeps
these edits and can undo yours, and the model hears what the change did to
the circuit. All paths at the socket are full paths.

1. **Read.** `{"ask":"read","path":…}` gives `{"text":…}` if the file is
   open, else `{}`: then read it from the disk.
2. **Ask the person** with an `apply_patch_approval_request`. The plugin
   shows each file side by side while the question is open. It takes the
   `unified_diff`, so the line numbers in its `@@` lines have to be right
   for the text from 1. A path may be relative to the `cwd` of the
   conversation.
3. **Write.** `{"ask":"write","path":…,"text":…}` with the whole new text
   gives `{"done":true,"note":…}`. On `{"done":false}` the file is not
   open: write it to the disk yourself, then ask
   `{"ask":"changed","path":…}`, which gives the `note`. Ask `write` first
   in any case: that is when the window remembers what the checks said
   before.
4. **Give the `note` to the model** with the result of its tool. It says
   which checks are gone and which are new.

`edit_file` in `harness/files.go` does this (`open`, `change`, `write`).

### 6. Take the commands of the plugin

Nothing has to be done for them. "Explain" (`Ctrl+F9`), "Checks", "Write
Here with the Agent" and "Write a Test Bench" arrive as a `user_input`
with the whole text of the task, and at its end what it is about. The page
shows only `/explain XLDO.XAMP.MPD2`. The light bulb at a mistake sends a
plain sentence.

To offer the four after a `/` on the page, too, announce `explain`,
`checks`, `complete` and `testbench` with `slash_commands`; agenttui then
sends `slash_command{name,args}`. Their texts are the prompts of
`circuit-agent mcp`, and `prompts` in the answer to `{"ask":"tools"}` at
the socket.

### 7. End in time

The plugin ends a conversation by closing stdin. Only when the person
leaves on the page (`/quit`), a `shutdown` comes before that. 4 seconds
later the plugin kills the program, and only the program itself. So on
both, stop what you have started (background terminals, workflows, MCP
servers): `b.Close()` in step 1 does that for the demo.

"New Conversation" ends the program and starts it again. "Earlier
Conversations" starts it, too, and then sends `list_sessions` and
`resume_session`. The plugin also reopens a conversation by the
`session_id` of its `session_configured`, when a setting such as
`http.proxy` changes.

### 8. Give it to everybody

If the program has the same path on all machines, make it the `default` of
`agent.command` in `package.json`, and build the package.

To put it into the package:

1. The build fetches nothing, so the source of your program has to be in
   `harness/vendor`. Its commit is in cli-tui on GitHub, or in a folder:

   ```bash
   cd harness
   go mod edit -replace agenttui=github.com/Lang0722/cli-tui@COMMIT   # or =/path/to/cli-tui
   go get -tool agenttui/cmd/workbench-backend
   go mod tidy && go mod vendor
   ```

2. In `../build.sh`, add `agenttui/cmd/workbench-backend` to the line that
   builds the agent (`go build … agenttui/cmd/agenttui`), and
   `workbench-backend` where `{circuit-agent,agenttui,LICENSES.txt}` is
   copied. `circuit-agent` stays: the page and the tools need it.
3. In `extension.js`, let `ownCommand` return it when the setting is empty:

   ```js
   const ownCommand = () => (setting("command").length ? setting("command") : [context.asAbsolutePath("bin/workbench-backend")]), isOwn = () => Boolean(ownCommand());
   ```

The settings and commands of the built-in agent that yours does not use
([below](#what-does-not-reach-your-backend)) can then go from
`package.json`.

## The contract

The README of cli-tui lists all messages ("Ops", "Events"). Here is only
what the plugin needs of them, and what it adds. `test/talk.test.js` tests
the messages.

### What it finds when it starts

- **Folder:** the one that is open in the window, else that of the
  netlist, else the home of the user.
- **Environment:** that of the editor, without `ELECTRON_*` and
  `VSCODE_*`. Added are `CIRCUIT_WORKBENCH` (the socket of this window),
  `CIRCUIT_AGENT` (the program `circuit-agent`), and `HTTPS_PROXY` from the
  setting `http.proxy` if it is not set.
- **stdout** is for events only. The page shows a warning for the first
  lines that are something else.
- **stderr** is not shown while the program runs. When it ends by itself,
  the page shows the last 600 letters. Keep a log of your own.

### What it has to do

1. Send `session_configured` first, without being asked. Until then the
   plugin holds its own messages back.
2. Frame each turn with `task_started` and `task_complete` or
   `turn_aborted`. The plugin sends its next message only after the end of
   a turn. If no turn begins within 5 seconds after its message, it takes
   the backend for idle.
3. Take a `user_input` during a turn, too, into this turn or for the next
   one: agenttui runs with `-steer`. (The plugin's own messages never come
   during a turn.)
4. Name the thread of a helper agent (`thread_id`), and the session if
   there can be more than one (`session_id`). The plugin follows the main
   thread of the session on the page.

### What the plugin reads

| Event | What the plugin does |
|---|---|
| `session_configured` | Remembers the session. Its `cwd` is the folder for relative names. |
| `session_updated{cwd}` | Takes the new folder. |
| `task_started`, `task_complete`, `turn_aborted` | In the main thread: "Stop" in place of "Explain" and "Checks". |
| `exec_approval_request`, `apply_patch_approval_request`, `elicitation_request`; `selection_request` during a turn | A number at the tab of the page. If the page is not in sight, a notice. Helpers count, too. They are over when they are answered, when the turn of their thread ends, or at `thread_closed`. |
| `apply_patch_approval_request` | Shows the files side by side (step 5). |
| `tool_call_begin{server,tool,arguments}`, `tool_call_end{result}`, `agent_message` | A short name in an answer (`mm1`) is a link to the level that the agent looked at last. That needs the calls of the circuit tools as events, with their arguments as JSON. |
| `user_message` with the text that the plugin has just sent | Does not pass it on: the page shows its short form already. All other lines go to the page as they are. |

### What the plugin sends

| Op | When |
|---|---|
| `user_input{text}` | A command (step 6). |
| `interrupt` | "Stop". |

Both without `session_id`, which means the session on the page. The
answers to questions come from agenttui, as always.

## What does not reach your backend

- The settings `agent.model`, `agent.effort`, `agent.approval`,
  `agent.commands`, `agent.baseUrl` and `agent.servers`. Your backend has
  its own.
- The key that the user has given to the built-in agent.
- `Alt+\`, the completion at the cursor. It is a program of its own,
  `circuit-agent complete`, and off for a backend of your own ("Write Here
  with the Agent" works). To answer it, too: `complete.js` starts the
  program, `Completer` in `extension.js` names it, and the first comment
  in `harness/complete.go` has the form of a question.

## Parts of cli-tui in the built-in agent

`harness/` is a Go module that takes cli-tui from GitHub, at the commit in
its `go.mod`. The page of the package is built from the same commit.
`harness/vendor` has a copy of it, so that a build needs no network.

| Of cli-tui | In `harness/` |
|---|---|
| `protocol` | Everywhere. `do` in `agent.go` answers the ops. |
| `backend/unifiedexec` | `commands.go`: `exec_command`, `write_stdin`, background terminals. |
| `backend/mcpconn` | `servers.go`: the servers in `agent.servers`. |
| `backend/workflow`, `wfproto` | Not used. |
| Helper agents, skills, hooks (in `backend/mock`) | Not there. `list_skills`, `list_hooks` and `list_workflows` get an empty list. |

To take a newer cli-tui, or your own copy, see "To work on it" in
[`../README.md`](../README.md#the-agent).

**Workflows** are the largest part that is missing. `HANDOVER-workflows.md`
in cli-tui has the steps. What they need first is helper agents: a
`Spawner` that runs a second `talk` with a `turn` of its own beside the one
on the page. Today `agent` has one of each, and `writer.send` in
`agent.go` names the session of an event, but no thread. The plugin is
ready for helpers.

## Checking

The tests of the plugin, with the programs of a first build:

```bash
cd editors/workbench/agent; out=$(realpath ../out/latest)
CIRCUIT_ENGINE=$out/engine/circuit-engine CIRCUIT_AGENT=$out/agent/circuit-agent \
  AGENTTUI=$out/agent/agenttui node --test test/*.test.js
```

By hand, with the program of step 1 and the example netlist ("Try the
example" on the first page). The demo keeps its conversations in
`~/.local/share/agenttui/mock-sessions`. Type this on the agent page:

| Type | What you see if it works |
|---|---|
| (nothing) | `mock-model` in the header, and no notice about a key for Claude |
| `mcp call circuit.circuit_overview {}` | the files and cells of the netlist that is open |
| `mcp call circuit.circuit_show {"name":"XLDO.XAMP.MPD2"}` | the drawing goes to this device |
| `Ctrl+F9` | `/explain XLDO.XAMP.MPD2`, an answer of the demo, and "Stop" until it is there |
| `subagents` | a 1 at the tab while a helper asks, gone after `y`; "Stop" stays until the main turn ends |
| `edit` | the question about a change. (The files of the demo are made up, so nothing is shown side by side.) |
| `background`, then "New Conversation" | the two commands that ran are gone |
| `workflow` | the run in `/workflows` |
| "Earlier Conversations" | the list of the saved ones; Enter opens one |

To see what goes back and forth, let a shell keep a copy. (It holds all
that was said and read, so delete it afterwards.)

```json
"agent.command": ["sh", "-c", "tee ~/ops.jsonl | /path/to/workbench-backend 2> ~/backend.log | tee ~/events.jsonl"]
```

## Limits

- A window has one conversation on its page, and one program for it. A
  backend can have more sessions behind it (`←` on an empty prompt), but
  "New Conversation" ends all of them. If work has to go on, run the
  harness as a service, and let the program be a bridge to it (step 1).
- The plugin counts no questions of sessions that are not on the page.
  agenttui does, below its prompt.
- A conversation that is opened again shows the whole text of a command,
  not `/explain …`: that is what the backend has saved.
- agenttui skips events that it does not know. A backend with a newer
  protocol than the page in the package works, but does not show them.
- Tried on 2026-12-27 with VS Code 1.89.1, cli-tui b36b7b1, its demo
  backend and `echo_agent.py`. Not tried: a backend with a real model in
  this way, and a CentOS 7 machine.
