# Handover: a cli-tui backend in the Circuit Workbench

This note is for whoever has an agent loop for
[cli-tui](https://github.com/Lang0722/cli-tui) (a Go type that implements
`protocol.Backend`, or any program that speaks its JSON lines) and wants
it to answer on the agent page of the Circuit Workbench, with the tools
for the circuit. cli-tui's demo backend and its `examples/echo_agent.py`
run there today, without a change to them. The program in step 1 starts
the demo, so you can see each step work before your own backend takes
its place.

The page is agenttui itself, in a small terminal.

There are two ways:

- **The whole backend, in place of the built-in agent.** It is a program
  of its own, and the setting `agent.command` names it. The plugin does
  not have to change. Most of this note is about this way.
- **Parts of `backend/` in the built-in agent.** It uses two of them
  already. See [the end](#parts-of-cli-tui-in-the-built-in-agent).

## Who does what

The plugin starts the backend, and every message goes through it:

```
                                 JSON lines, both ways
                                   |               |
the terminal -- agenttui -- relay --- the plugin ----- your backend
 (xterm.js)                          (talk.js)          |
                                         |              |  MCP, on stdio
                                         |  a socket    |
                                         +---- circuit-agent mcp
```

| Part | Responsibility |
|---|---|
| Your backend | The model, the turns, the tools, the approvals, the saved sessions: what cli-tui expects of every backend. It needs to know nothing about the editor. |
| agenttui | Draws the conversation, as in any other terminal. The plugin sits between it and the backend (`circuit-agent relay`), so agenttui does not start the backend here. Only edits look different: [one line for each, and all of them in one go at the end](#what-the-terminal-shows-of-edits). |
| The plugin | Starts the backend for each conversation, and ends it. Shows a proposed change in the schematic and beside the text, and at the end of a turn all that is different from before the question. Tells the history of the netlist who has changed it, why, and for which question. Sends the messages of its commands ("Explain", "Go Through the Checks", …). |
| `circuit-agent mcp` | Gives an agent the tools for the circuit, over MCP: those of this window. An agent that runs elsewhere gets the same ones from `netlist-mcp` beside it while no window is open; that program reads the files. |
| `srp-mcp` | Reads the results of simulations, a server on MCP of its own: [SPICEResultParser](https://github.com/Lang0722/SPICEResultParser), with the Python that it needs. |

## Where things are

In this folder, `editors/workbench/agent`:

| Path | What it is |
|---|---|
| `talk.js` | One conversation: `agentOf` runs the backend, and knows its turns and its open questions. `terminal` puts agenttui in front of it. |
| `conversation.js` | When a conversation begins, goes on with other settings, and ends. `event`, `asks` and `answered` have what the plugin does with a message. |
| `proposed.js`, `texts.js` | A change until the person has said yes or no: in the drawing, and side by side with the text. |
| `turns.js` | What belongs to one question: each change that is made for it, with its reason, for the history of the netlist. |
| `edits.js`, `change.js` | What the terminal shows of the edits: `editsOf` stands between the backend and agenttui. |
| `view.js`, `screen.js`, `media/page.js` | The page in the window, what its terminal shows, and the terminal itself. |
| `extension.js` | Puts the plugin together. Its first comment lists the parts. |
| `setup.js`, `connect.js` | `ownCommand` (which agent runs), `agentEnvironment`, the settings, and the way to the model of the built-in agent. |
| `answers.js` | What the backend can ask the window, and `write` (step 5). |
| `commands.js` | `run` and `say`: the messages that the commands of the menu make. |
| `../../../src/agent/` | The tools for the circuit, in netlist-db: what an agent can ask about any netlist, what it is told of each, and the answers. The engine of the window and `netlist-mcp` both have them from there. |
| `tools.js`, `changes.js`, `about.js` | What only this window adds to them: what the person has selected and sees, the history, and an earlier version. What the model has to know about the window (`aboutOf`), and the texts of the commands (`PROMPTS`). |
| `names.js`, `links.js` | What a name in an answer means, and where a click on it leads: into the drawing, to a file or a line of it, or to a picture. |
| `skills/` | The skills that come with the program: how a kind of work is done (step 3). |
| `harness/` | The built-in agent, `circuit-agent`: a complete backend in Go. |
| `harness/workbench.go` | A client for the socket of the window, to copy from. Its first comment lists the questions. |
| `harness/mcp.go` | `circuit-agent mcp`. |
| `harness/parser.go`, `harness/skills.go` | How the built-in agent starts the parser of results, and what it does with skills. |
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
- **One tool writes a file**, `circuit_save_cell`: the only one without the
  `readOnlyHint`. So ask the person before it, as before each change. It
  puts its file nowhere but where the model says, and takes the place of
  no file that it has not written itself. The built-in agent also asks where
  an argument (`netlist`, or the `file` of `circuit_compare` and
  `circuit_open`) names a file outside of the folder, as for every file that
  it reads there.
- **An agent that runs elsewhere** leaves `CIRCUIT_WORKBENCH` out. It gets the
  tools of the window that was opened last. While there is none, `netlist-mcp`
  answers, which stands beside `circuit-agent` and reads the files: then
  `circuit_open` opens a netlist for the agent alone, and there is no
  `circuit_show` and no `circuit_history`. When a window is opened or closed,
  the list of the tools changes, and the next answer says so.

| Tool | Gives |
|---|---|
| `circuit_overview` | The files, the top level, the cells with their sizes, and what is simulated: analyses, corner, options, parameters, measurements, and which operating point is shown. The one to begin with. |
| `circuit_level` | One level: its ports, each element with its nets and calculated values, its mirrors and pairs, its checks. "How does this amplifier work?" With `selected`, only the part that the person has selected, and how it is connected with the rest. |
| `circuit_net` | All that is on a net, through the whole hierarchy, with the sizes of the devices; of a supply or a clock, how many of what are on it, and in which blocks. "What loads this net?" |
| `circuit_trace` | What decides a signal, what follows it, or the way from one net to another: step by step through gates, registers and blocks. "Where does this enable come from?" |
| `circuit_find` | Devices, nets and cells by a part of their name, and where a cell is used. |
| `circuit_devices` | The devices below a level that fit a filter, also by the nets that they are on, with their operating points, and how often there is each size. "Which are not in saturation?" |
| `circuit_values` | Where a value comes from, through all definitions, and the model card of a device. "Why is this width 800n?" |
| `circuit_checks` | What looks like a mistake, in the whole netlist or in one block with all that is below it. |
| `circuit_text` | The lines of a cell, or those around a device, as they are written: comments, formulas, values of the layout. |
| `circuit_history` | The versions of the netlist: when, who, why, for which question, and what each has changed in the circuit. With `version`, one of them with its text; with `name`, what has happened to one device or block. "Who has made M5 wider, and when?" |
| `circuit_compare` | What is different from an earlier version of the netlist, or from the one in another file. |
| `circuit_save_cell` | Writes a cell, or several for one testbench, to a file of its own, with all that it needs: its cells, parameters, options, models. A testbench includes that file. The answer has the line of each instance with its parameters, the ports, and what they are on in the circuit. |
| `circuit_show` | Shows a device, a net or a block to the person, or several of one level at once, lit in the drawing. With `alone`, nothing else is drawn. |
| `circuit_open` | Opens another netlist in the window. |

`circuit_history`, `circuit_show` and `circuit_open` are those of the window.
The others are about the netlist that is open, or about another one that the
call names with `netlist`: a testbench, or the netlist of another block. The
person goes on with theirs. `docs/TOOLS.md` at the root of the repository has
more about these tools.

An answer has at most 30,000 letters, however large the netlist is. Where
there is more, it counts all, begins with what tells most, and says how to
ask for the rest (`first`, or a filter).

**The results of simulations** come from a second server. The variable
`CIRCUIT_RESULTS` names its program, which takes no arguments:

```toml
[mcp_servers.spice]
command = "/opt/circuit-workbench/resources/app/extensions/circuit-agent/bin/results/srp-mcp"
tool_timeout_sec = 1800
```

`list_traces` tells what a file of waves has in it, `extract` gives traces of
it as text, or as a file or a picture, and `read_measures` gives what
`.measure` has found. With `output` "png", "csv" or "npz", `extract` writes
a file, to `dest` or beside the result, and takes the place of one that is
there. So ask the person before that (`ready` in `harness/parser.go` does).
It writes into that file itself: ended in the middle, it leaves a table that
is cut and looks whole. Give it another name in `dest`, and rename the file
when the answer is there (`draft` in `harness/disk.go`). Look first that
`dest` is not the file with the results: under another name the parser does
not see that. Start it in a folder of its own, too: what WaveView writes for
it stays there after such an end. The socket of step 4 then shows a picture
to the person: `{"ask":"show","path":…}`. What the model has to know of
these tools is in `harness/prompts/results.md`.

**The skills** lie in the folder that `CIRCUIT_SKILLS` names, one folder each,
in the form of [agentskills.io](https://agentskills.io). Give this folder to
your agent beside its own. `verify-with-simulator` has it prove in HSPICE,
FineSim or PrimeSim what it says about a circuit, and the texts of the plugin
("Explain", "Write a Test Bench") ask for it by this name. If your agent
knows no skills, tell the model to read
`$CIRCUIT_SKILLS/verify-with-simulator/SKILL.md` before it explains a circuit.

### 4. Tell the model where the person is

"What is this for?" is a whole question here, because the agent is told
what is selected: one thing, or a part of a circuit, with its devices, what
is between them, and which nets lead out of it. That comes from the socket
of the window. It takes one JSON object per line and answers with one:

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

1. **Read.** `{"ask":"read","path":…}` gives `{"text":…}` if the file has
   edits that are not saved, else `{}`: then read it from the disk.
2. **Ask the person** with an `apply_patch_approval_request`. The drawing
   then shows the circuit as it would be, and below it each file stands
   side by side with its text before. For that the plugin puts the
   `unified_diff` into the text from 1, so the line numbers in its `@@`
   lines have to be right. A path may be relative to the `cwd` of the
   conversation. The question shows `reason`: say there what the change
   does in the circuit. "Apply" and "Don't apply" above the drawing are
   the `y` and the `n` of agenttui, so the answer has the same form.
3. **Tell that you write**, with a `patch_apply_begin` that has the
   `changes` of the question, and a `patch_apply_end` when it is done:
   the terminal then shows a line for this edit, and at the end of the
   turn what all of them together have changed. A change that nobody is
   asked about is not drawn before it is written.
4. **Write.** Ask `{"ask":"begin","path":…,"reason":…}` first: the window
   remembers what the checks say before the change, and gives
   `{"isOpen":…}`. The history of the netlist keeps the change as a
   version, with this `reason` as its title and with the question of the
   person. So give the sentence of the question (step 2) also where
   nobody is asked, and put what belongs together in one edit. If the
   file is open, `{"ask":"write","path":…,"unified_diff":…}` changes it
   there and gives `{"done":true,"note":…}`. The difference is that of the
   question. On `{"done":false}` the person has closed the file just now:
   read it again. If it is not open, write it to the disk yourself, then
   ask `{"ask":"changed","path":…}`, which gives the `note`. That is also
   the way for a new file, and for one that is not UTF-8.
5. **Give the `note` to the model** with the result of its tool. It says
   which checks are gone and which are new.

An `{"error":…}` in place of any of these answers says why nothing may be
written: the text in the editor is another one than that of the difference,
for example. Then read it again.

`edit_file` in `harness/files.go` does this (`open`, `change`, `write`).

### 6. Take the commands of the plugin

Nothing has to be done for them. "Explain" (`Ctrl+F9`), "Go Through the
Checks", "Write Here with the Agent" and "Write a Test Bench" arrive as a
`user_input` with the whole text of the task, and at its end what it is
about. The page shows only `/explain XLDO.XAMP.MPD2`. The light bulb at a
mistake sends a plain sentence.

"Ask the Agent About This" writes the full name into the message of the
person, as if they had typed it: "What does XLDO.XAMP do when XLDO.pd is
high?"

To offer the four commands after a `/`, too, announce `explain`, `checks`,
`complete` and `testbench` with `slash_commands`; agenttui then sends
`slash_command{name,args}`. Their texts are the prompts of
`circuit-agent mcp`, and `prompts` in the answer to `{"ask":"tools"}` at
the socket.

### 7. End in time

The plugin ends a conversation by closing stdin. Only when the person
leaves with `/quit`, a `shutdown` comes before that. 4 seconds later the
plugin kills the program, and only the program itself. So on both, stop
what you have started (background terminals, workflows, MCP servers):
`b.Close()` in step 1 does that for the demo.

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
3. In `setup.js`, let `ownCommand` return it when the setting is empty:

   ```js
   const ownCommand = () => (setting("command").length ? setting("command") : [path.join(__dirname, "bin/workbench-backend")]), isOwn = () => Boolean(ownCommand());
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
  `CIRCUIT_AGENT` (the program `circuit-agent`), `CIRCUIT_RESULTS` (the
  program that reads the results of simulations), `CIRCUIT_SKILLS` (the
  folder of the skills), and `HTTPS_PROXY` from the setting `http.proxy` if
  it is not set.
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
   one: what the person types goes out at once. (The commands of the
   plugin wait for the end of the turn.)
4. Name the thread of a helper agent (`thread_id`), and the session if
   there can be more than one (`session_id`). The plugin follows the main
   thread of the session on the page.

### What the plugin reads

The plugin does this with the events, before agenttui draws them:

| Event | What the plugin does |
|---|---|
| `session_configured` | Remembers the session. Its `cwd` is the folder for relative names. |
| `session_updated{cwd}` | Takes the new folder. |
| `task_started`, `task_complete`, `turn_aborted` | In the main thread: the agent is at work, and there is a button to stop it. |
| `exec_approval_request`, `apply_patch_approval_request`, `elicitation_request`; `selection_request` during a turn | A number at the tab of the page. If the page is not in sight, a notice. Helpers count, too. They are over when they are answered, when the turn of their thread ends, or at `thread_closed`. |
| `apply_patch_approval_request` | Shows the change (step 5), until it is written or the turn ends. To the `reason` it adds what the change does in the circuit: "ldo: MPASS W 50 → 60 µm". |
| `patch_apply_begin{changes}`, `patch_apply_end{success}` | One line in the terminal for the edit (see below). What is written between the two belongs to this question, also if the backend has not asked `begin` at the socket. |
| `exec_command_begin{command,parsed_cmd}`, `exec_command_end` | What a command changes in the netlist until it ends is a version of its own, with the `reason` of its `exec_approval_request` as the title. A command whose `parsed_cmd` only reads, lists or searches is left out. |
| `task_started`, until the turn ends | What the agent changes in this time belongs to one question: the text of the `user_input` or `slash_command` that came before, and of those that come during the turn. |
| `tool_call_begin{server,tool,arguments}`, `tool_call_end{result}`, `agent_message` | A short name in an answer (`mm1`) is a link to the level that the agent looked at last. That needs the calls of the circuit tools as events, with their arguments as JSON. A plain word such as `vout` is a link if the answer has it in backticks. |
| `user_message` with a text that has just come from the page | Does not show it again. |

### What the terminal shows of edits

An agent can change the netlist ten times until it is done, and the person
wants to see what has come of it, not each step. So `edits.js` takes the
`patch_apply_begin` and `patch_apply_end` out of the main thread and its
helpers, whichever backend runs, and puts this in their place:

- **For each edit one line:** `• Edited ldo.sp (+1 -1): A wider pass
  device`. Of an edit that fails agenttui shows the `stderr`, as always.
- **When the turn ends,** before its `task_complete`: one edit with the
  difference of the texts, as agenttui draws an edit, and then what is
  different in the circuit, in words. They are last, because that is where
  one looks when the agent is done. It is the difference from before the
  question to now, so what was changed and changed back is not in it, and
  what a command has written is. At most 120 lines are shown; the rest is
  counted.
- **A saved conversation** (`initial_messages`) is shown in the same way,
  without the words.

At the same moment the schematic shows the same difference at the symbols.

Nothing has to be done for this. The lines wait for the window: at most 1.5
seconds before a question about a change, and 8 seconds at the end of a
turn that has used a tool.

### What the plugin sends

agenttui sends the ops, as in any other terminal. Two come from the plugin
itself: `user_input{text}` with a command of its menu (step 6), and
`interrupt` for "Stop", above the terminal.

## What does not reach your backend

- The settings `agent.model`, `agent.effort`, `agent.approval`,
  `agent.commands`, `agent.baseUrl` and `agent.servers`. Your backend has
  its own.
- The key that the user has given to the built-in agent ("Connect a Model").
  What is in the environment does reach it, `OPENAI_BASE_URL` and
  `OPENAI_API_KEY` too.
- `Alt+\`, the completion at the cursor. It is a program of its own,
  `circuit-agent complete`, and off for a backend of your own ("Write Here
  with the Agent" works). To answer it, too: `complete.js` starts the
  program, `completer` in `setup.js` names it, and the first comment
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
| Skills | `skills.go`, of its own: `backend/mock` only plays them. |
| Helper agents, hooks (in `backend/mock`) | Not there. `list_hooks` and `list_workflows` get an empty list. |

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
  AGENTTUI=$out/agent/agenttui SRP_MCP=$out/results/srp-mcp node --test test/*.test.js
```

By hand, with the program of step 1 and the example netlist ("Try the
example" on the first page). The demo keeps its conversations in
`~/.local/share/agenttui/mock-sessions`.

| Type | What you see if it works |
|---|---|
| (nothing) | `mock-model` in the header, and no notice that there is no model |
| `mcp call circuit.circuit_overview {}` | the files and cells of the netlist that is open |
| `mcp call circuit.circuit_show {"names":["XLDO.XAMP.MPD2"]}` | the drawing glides to this device |
| `Ctrl+F9` | `/explain XLDO.XAMP.MPD2`, "Stop" above the terminal, and then an answer of the demo |
| `Ctrl+I` in the drawing | the name `XLDO.XAMP.MPD2` in your message |
| `subagents` | a 1 at the tab while a helper asks, gone after `y` |
| `edit` | the question about a change, with its lines, and after `y` one about a command. (The files of the demo are made up: so nothing is drawn, and nothing is written.) |
| `background`, then "New Conversation" | the two commands that ran are gone |
| `workflow`, then `/workflows` | the steps of its agents, and the report |
| `/model` | the models of the demo |
| "Earlier Conversations" | the list of the saved ones; `Enter` opens one |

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
  protocol than the package works, but does not show them.
- Tried on 2026-12-28 with VS Code 1.89.1, cli-tui b36b7b1 and its demo
  backend, a day before with `echo_agent.py`, too. Not tried: a backend
  with a real model in this way, and a CentOS 7 machine.
