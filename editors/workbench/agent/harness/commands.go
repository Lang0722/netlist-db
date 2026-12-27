package main

import (
	"bytes"
	"errors"
	"os"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	"agenttui/backend/unifiedexec"
	"agenttui/protocol"
)

// Commands. exec_command runs one; one that takes long goes on in the
// background, and write_stdin looks after it or types into it. The work is
// unifiedexec's: here is who may run what.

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
		run: writeStdin,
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
		return name == "ANTHROPIC_API_KEY" || name == "ANTHROPIC_AUTH_TOKEN" || name == "ELECTRON_RUN_AS_NODE" || strings.HasPrefix(name, "VSCODE_")
	})
}

// The commands of one conversation.
type runs struct {
	voice
	all *unifiedexec.Manager

	mu    sync.Mutex
	told  unifiedexec.CommandSessions // as the model last heard of them
	typed map[int]bool                // the person lets the model type into these
}

func newRuns(a *agent, t *talk) *runs {
	r := &runs{voice: voice{a, t, t.id}, typed: map[int]bool{}}
	r.all = unifiedexec.New(unifiedexec.Config{Shell: "bash", Cwd: t.choice.Cwd, Env: cleanEnv(), Events: r})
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
	if a.mode() == modeRead {
		return wrong("The person lets you only look: no command can run now. Tell them what you would run. (/approvals changes this.)"), nil
	}
	folder := a.full(in.Workdir)
	id := a.nextID("command")
	if !a.mayRun(in.Cmd, folder) {
		start := prefixOf(in.Cmd)
		op, ok := a.ask(t.ctx, id, protocol.ExecApprovalRequest{CallID: id, Command: []string{"bash", "-c", in.Cmd}, Cwd: folder, Reason: in.Reason, ProposedPrefix: start})
		if !ok {
			return wrong("The person stopped you before they answered. The command did not run."), errStopped
		}
		switch decision := op.(protocol.ExecApproval).Decision; decision {
		case protocol.DecisionApproved:
		case protocol.DecisionApprovedForSession:
			a.mu.Lock()
			a.allow.commands[folder+"\x00"+in.Cmd] = true
			a.mu.Unlock()
		case protocol.DecisionApprovedForPrefix:
			if len(start) > 0 {
				a.mu.Lock()
				a.allow.prefixes = append(a.allow.prefixes, start)
				a.mu.Unlock()
			}
		case protocol.DecisionDenied:
			return wrong("The person said no to this command. It did not run."), nil
		default:
			return wrong("The person said no to this command, and will say what to do instead. It did not run."), errStopped
		}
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
	if strings.ContainsFunc(in.Chars, func(c rune) bool { return c > ' ' }) { // what is typed can be a command itself
		if refusal, err := r.mayType(t, in.ID, in.Chars); refusal != "" {
			return wrong(refusal), err
		}
	}
	began := time.Now()
	out, err := r.all.WriteStdin(t.ctx, unifiedexec.WriteRequest{CallID: a.nextID("typed"), ProcessID: in.ID, Chars: in.Chars,
		YieldTime: time.Duration(max(in.Yield, 0)) * time.Millisecond, MaxOutputTokens: max(in.Most, 0)})
	return ranOf(t, out, err, unifiedexec.ToolWriteStdin, began)
}

// mayType asks the person whether the model may type into a command.
func (r *runs) mayType(t *turn, session int, text string) (string, error) {
	r.mu.Lock()
	isAllowed := r.typed[session]
	r.mu.Unlock()
	list := r.list()
	i := slices.IndexFunc(list, func(x unifiedexec.Info) bool { return x.ProcessID == session })
	if isAllowed || i < 0 { // unknown: WriteStdin says so
		return "", nil
	}
	op, ok := t.elicit(protocol.ElicitationRequest{
		ServerName: "commands", Message: "Type this into `" + cutText(list[i].Cmd, 200) + "`?", Kind: protocol.ElicitationToolCall,
		ToolParams: []protocol.ElicitationParam{{Name: "text", Value: textOf(text)}}, Persist: []string{protocol.PersistSession},
	})
	switch {
	case !ok:
		return "The person stopped you before they answered. Nothing was typed.", errStopped
	case op.Action != protocol.ElicitationAccept:
		return "The person said no. Nothing was typed.", nil
	case op.Persist != "":
		r.mu.Lock()
		r.typed[session] = true
		r.mu.Unlock()
	}
	return "", nil
}

func (a *agent) commands() *runs {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.runs
}

// mayRun tells whether the person allowed this command already.
func (a *agent) mayRun(command, folder string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	if a.allow.commands[folder+"\x00"+command] {
		return true
	}
	words, isSimple := wordsOf(command)
	return isSimple && slices.ContainsFunc(a.allow.prefixes, func(p []string) bool {
		return len(words) >= len(p) && slices.Equal(words[:len(p)], p)
	})
}

// Programs that do what their arguments say. Who allows all of their uses
// allows everything, so this is not offered.
var doers = strings.Fields(`sh bash dash zsh ksh csh tcsh fish env sudo su doas exec eval source . command builtin ! coproc
	xargs find nohup time timeout nice ionice taskset numactl chrt stdbuf flock script screen tmux setsid setarch chroot
	unshare strace ltrace gdb busybox watch parallel ssh scp rsync docker podman singularity
	python python2 python3 perl ruby node npx php lua tclsh wish expect awk gawk mawk sed
	bsub qsub srun sbatch salloc nc rm rmdir mv cp ln dd chmod chown kill pkill killall tee truncate curl wget`)

// Programs whose first argument says what they do.
var many = strings.Fields(`git gh svn hg p4 sos go cargo npm yarn pnpm pip pip3 conda module make systemctl yum dnf apt apt-get`)

// prefixOf is the beginning of a command that is worth allowing for good.
func prefixOf(command string) []string {
	words, isSimple := wordsOf(command)
	if !isSimple || len(words) == 0 || slices.Contains(doers, words[0]) || strings.ContainsAny(words[0], "/=*?[~") {
		return nil
	}
	if slices.Contains(many, words[0]) {
		if len(words) < 2 || strings.HasPrefix(words[1], "-") {
			return nil
		}
		return words[:2]
	}
	return words[:1]
}

// wordsOf splits a command into its words. It is false for one that is more
// than words: such a command can hold others.
func wordsOf(command string) ([]string, bool) {
	var all []string
	var word strings.Builder
	quote, isWord := rune(0), false
	for _, c := range command {
		switch {
		case quote == '\'' && c != '\'':
			word.WriteRune(c)
		case strings.ContainsRune("`$\\\n\r", c):
			return nil, false
		case c == quote:
			quote = 0
		case quote != 0:
			word.WriteRune(c)
		case c == '\'' || c == '"':
			quote, isWord = c, true
		case strings.ContainsRune(";&|<>()", c):
			return nil, false
		case c == ' ' || c == '\t':
			if isWord {
				all = append(all, word.String())
			}
			word.Reset()
			isWord = false
		default:
			word.WriteRune(c)
			isWord = true
		}
	}
	if isWord {
		all = append(all, word.String())
	}
	return all, quote == 0
}

// pieces takes the output of a command: it passes it on as it comes, in whole
// characters, and keeps its beginning and its end.
type pieces struct {
	say func(string)

	mu         sync.Mutex
	rest       []byte // the beginning of a character
	head, tail bytes.Buffer
}

const mostKept = 128 << 10

func (p *pieces) Write(data []byte) (int, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	text := append(p.rest, data...)
	end := len(text)
	for back := 1; back < utf8.UTFMax && back <= len(text); back++ {
		if c := text[len(text)-back]; utf8.RuneStart(c) {
			if !utf8.FullRune(text[len(text)-back:]) {
				end = len(text) - back
			}
			break
		}
	}
	p.rest = bytes.Clone(text[end:])
	if text = bytes.ToValidUTF8(text[:end], []byte("\uFFFD")); len(text) == 0 {
		return len(data), nil
	}
	p.say(string(text))
	if room := mostKept - p.head.Len(); room > 0 {
		n := min(room, len(text))
		p.head.Write(text[:n])
		text = text[n:]
	}
	p.tail.Write(text)
	if over := p.tail.Len() - 2*mostKept; over > 0 {
		p.tail.Next(over + mostKept)
	}
	return len(data), nil
}

func (p *pieces) String() string {
	p.mu.Lock()
	defer p.mu.Unlock()
	return strings.ToValidUTF8(p.head.String()+p.tail.String(), "")
}
