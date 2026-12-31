package main

import (
	"errors"
	"os"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"

	"agenttui/backend/unifiedexec"
	"agenttui/protocol"
)

// Commands. exec_command runs one; one that takes long goes on in the
// background, and write_stdin looks after it or types into it. The work is
// unifiedexec's.

var commandTools = []*tool{
	{
		name:  unifiedexec.ToolExecCommand,
		about: "Runs a command in bash and returns its output, or the ID of a session when it takes longer than `yield_time_ms`: write_stdin follows that one. The person is asked before a command runs, so prefer the other tools where they do: they need no question. Good for a simulation, a script, version control.",
		schema: []byte(`{"type":"object","properties":{
			"cmd":{"type":"string","description":"The command."},
			"workdir":{"type":"string","description":"Where it runs. Default: the folder of the conversation."},
			"tty":{"type":"boolean","description":"Runs it in a terminal, so that write_stdin can type into it."},
			"yield_time_ms":{"type":"integer","description":"How long to wait for its end: 250 to 30000. Default 10000."},
			"max_output_tokens":{"type":"integer","description":"How much of the output to return. Default 10000."},
			"reason":{"type":"string","description":"What the command is for, in one short sentence. The person reads it when they are asked."}},
			"required":["cmd"],"additionalProperties":false}`),
		run: runCommand,
	},
	{
		name:  unifiedexec.ToolWriteStdin,
		about: "Follows a command that is still running: returns what it wrote since. With `chars` it types into it first (only a command with `tty`; \\u0003 is Ctrl+C and works always).",
		schema: []byte(`{"type":"object","properties":{
			"session_id":{"type":"integer","description":"The session that exec_command gave."},
			"chars":{"type":"string","description":"What to type. Without it, this only waits for more output."},
			"yield_time_ms":{"type":"integer","description":"How long to wait: up to 30000 after typing, 5000 to 300000 without."},
			"max_output_tokens":{"type":"integer","description":"How much of the output to return. Default 10000."}},
			"required":["session_id"],"additionalProperties":false}`),
		isLook: true, run: writeStdin, // (but typing is not: see mayType)
	},
}

// The language that unifiedexec sets for commands is not there on CentOS 7,
// and bash complains about that before each command.
func init() {
	for _, folder := range []string{"/usr/lib/locale/C.utf8", "/usr/lib/locale/C.UTF-8"} {
		if _, err := os.Stat(folder); err == nil {
			return
		}
	}
	for i, one := range unifiedexec.Env {
		unifiedexec.Env[i] = strings.Replace(one, "=C.UTF-8", "=en_US.UTF-8", 1)
	}
}

// cleanEnv is the environment for commands: the key for the model is not
// theirs.
func cleanEnv() []string {
	return slices.DeleteFunc(os.Environ(), func(one string) bool {
		name, _, _ := strings.Cut(one, "=")
		return name == "OPENAI_API_KEY" || name == "ELECTRON_RUN_AS_NODE" || strings.HasPrefix(name, "VSCODE_")
	})
}

// The commands of one conversation.
type runs struct {
	voice
	all *unifiedexec.Manager

	mu   sync.Mutex
	told unifiedexec.CommandSessions // as the model last heard of them
}

func newRuns(a *agent, t *talk) *runs {
	r := &runs{voice: voice{a, t, t.id}}
	// Without a terminal, ssh and git ask for a password in a window of the
	// desktop, and nobody knows from where it comes. (CentOS 7 names a program
	// for it to everybody; without a name, ssh has one of its own.) Now they
	// fail at once and say why. What the person types is run as they have it.
	env := append(cleanEnv(), "SSH_ASKPASS=/bin/false")
	r.all = unifiedexec.New(unifiedexec.Config{Shell: "bash", Cwd: t.choice.Cwd, Env: env, Events: r})
	return r
}

func (r *runs) close()                   { r.all.Close() }
func (r *runs) list() []unifiedexec.Info { return r.all.List() }
func (r *runs) stopAll()                 { r.all.CleanAll() }
func (r *runs) stop(id int)              { r.all.Terminate(id) }
func (r *runs) moveTo(folder string)     { r.all.SetCwd(folder) }

// news is what the model has to know about the commands before it goes on.
func (r *runs) news() string {
	now := r.all.Snapshot()
	r.mu.Lock()
	defer r.mu.Unlock()
	if now.Equal(r.told) || len(now.Sessions)+len(r.told.Sessions) == 0 {
		return ""
	}
	r.told = now
	return now.Fragment()
}

func (r *runs) forget() {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.told = unifiedexec.CommandSessions{}
}

// The page follows them, also after the turn that started them.

func (r *runs) Begin(x unifiedexec.Begin) {
	r.tell(protocol.ExecCommandBegin{CallID: x.CallID, Command: x.Command, Cwd: x.Cwd, Source: protocol.SourceUnifiedExecStartup, ProcessID: strconv.Itoa(x.ProcessID)})
}

func (r *runs) Output(x unifiedexec.Output) {
	r.say(protocol.ExecCommandOutputDelta{CallID: x.CallID, Stream: "stdout", Chunk: string(x.Chunk)})
}

func (r *runs) End(x unifiedexec.End) {
	r.tell(protocol.ExecCommandEnd{CallID: x.CallID, Command: x.Command, ExitCode: x.ExitCode, AggregatedOutput: cutText(x.Output, 64_000),
		DurationMs: x.Duration.Milliseconds(), Source: protocol.SourceUnifiedExecStartup, ProcessID: strconv.Itoa(x.ProcessID)})
}

func (r *runs) Interaction(x unifiedexec.Interaction) {
	r.say(protocol.TerminalInteraction{CallID: x.CallID, ProcessID: strconv.Itoa(x.ProcessID), Stdin: x.Stdin})
}

func runCommand(t *turn, c call) (result, error) {
	a := t.a
	var in struct {
		Cmd, Workdir, Reason string
		TTY                  bool
		Yield                int64 `json:"yield_time_ms"`
		Most                 int   `json:"max_output_tokens"`
	}
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	if strings.TrimSpace(in.Cmd) == "" {
		return wrong("There is no command."), nil
	}
	folder, id := a.full(in.Workdir), a.nextID("command")
	if refusal, err := t.mayRun(id, in.Cmd, folder, in.Reason); refusal != "" {
		return wrong(refusal), err
	}
	login := false // the environment is there already: the workbench has it from the person's own shell
	began := time.Now()
	r, err := a.commands().all.Exec(t.ctx, unifiedexec.ExecRequest{CallID: id, Cmd: in.Cmd, Workdir: folder, TTY: in.TTY,
		YieldTime: time.Duration(max(in.Yield, 0)) * time.Millisecond, MaxOutputTokens: max(in.Most, 0), Login: &login})
	return ranOf(t, r, err, unifiedexec.ToolExecCommand, began)
}

func ranOf(t *turn, r unifiedexec.Result, err error, tool string, began time.Time) (result, error) {
	switch {
	case errors.Is(err, unifiedexec.ErrAborted):
		return wrong("The person stopped you while this ran. It goes on in the background."), t.ctx.Err()
	case err != nil:
		return wrong(unifiedexec.ToolError(tool, err, time.Since(began))), nil
	}
	return done(r.Text()), nil
}

func writeStdin(t *turn, c call) (result, error) {
	a := t.a
	var in struct {
		ID    int `json:"session_id"`
		Chars string
		Yield int64 `json:"yield_time_ms"`
		Most  int   `json:"max_output_tokens"`
	}
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	r := a.commands()
	list := r.list()
	i := slices.IndexFunc(list, func(x unifiedexec.Info) bool { return x.ProcessID == in.ID }) // (of one that is not there, WriteStdin says so)
	if i >= 0 && strings.Trim(in.Chars, "\x03") != "" {
		if refusal, err := t.mayType(in.ID, list[i].Cmd, in.Chars); refusal != "" {
			return wrong(refusal), err
		}
	}
	began := time.Now()
	out, err := r.all.WriteStdin(t.ctx, unifiedexec.WriteRequest{CallID: a.nextID("typed"), ProcessID: in.ID, Chars: in.Chars,
		YieldTime: time.Duration(max(in.Yield, 0)) * time.Millisecond, MaxOutputTokens: max(in.Most, 0)})
	return ranOf(t, out, err, unifiedexec.ToolWriteStdin, began)
}

func (a *agent) commands() *runs {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.runs
}
