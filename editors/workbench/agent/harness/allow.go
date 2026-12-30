package main

import (
	"encoding/json"
	"fmt"
	"maps"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"syscall"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/protocol"
)

// What the agent may do is decided here, and nowhere else. Before a tool
// reads, changes or runs something, it calls one of the "may…": these ask the
// person, unless they have answered already. `refusal` is what the model is
// told if it may not, else "". An error ends the turn.

const (
	modeRead = "read"
	modeAsk  = "ask"
	modeEdit = "edit"
)

type mode struct{ id, name, about, permissions, approval string }

var modes = []mode{
	{modeRead, "Only look", "The agent answers questions. It changes no file and runs no command. Of your servers, it uses only the tools that change nothing.", "read-only", "never"},
	{modeAsk, "Ask before changes", "Every change of a file and every command is shown first.", "workspace-write", "on-request"},
	{modeEdit, "Change files without asking", "Changes of files are made at once, but for hidden ones. Commands are still shown first.", "workspace-write", "commands only"},
}

const onlyLook = "The person lets you only look, and this can change something: it was not done. Tell them what you would do. (They can allow it in the menu of your page, under “Choose What the Agent May Do”, or with /approvals.)"

func modeNamed(id string) *mode {
	for i := range modes {
		if modes[i].id == id {
			return &modes[i]
		}
	}
	return nil
}

// modeFor is the mode that a choice of the person leads to. In a folder that
// they do not trust, each change is shown first: also in a conversation of
// another day or folder, where they had chosen otherwise.
func (a *agent) modeFor(choice string) *mode {
	m := modeNamed(choice)
	if m == nil || m.id == modeEdit && !a.set.isTrusted() {
		return modeNamed(modeAsk)
	}
	return m
}

// mode is what the agent may do on its own now.
func (a *agent) mode() string {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.modeFor(a.talk.choice.Approval).id
}

// What the person allowed for the rest of this conversation.
type allowed struct {
	files    map[string]bool // to change
	places   []string        // folders and files, to read
	commands map[string]bool // with the folder where they run
	prefixes [][]string      // beginnings of commands
	running  map[int]bool    // commands to type into
	tools    map[string]bool // of servers: "server/tool"
	kinds    map[string]bool // of files that a tool writes: "/folder/*.png"
	programs map[string]bool // that a tool starts
}

func nothingAllowed() allowed {
	return allowed{files: map[string]bool{}, commands: map[string]bool{}, running: map[int]bool{}, tools: map[string]bool{}, kinds: map[string]bool{}, programs: map[string]bool{}}
}

// remember keeps an answer of the person for the rest of the conversation.
func (a *agent) remember(keep func(*allowed)) {
	a.mu.Lock()
	defer a.mu.Unlock()
	keep(&a.allow)
}

// What the person has said for good, as a list of names: the tools of servers
// that they allow, the skills that they do not want. It is in a file beside the
// conversations.
type always struct {
	path string

	mu    sync.Mutex
	names map[string]bool
}

func openAlways(path string) *always {
	w := &always{path: path, names: map[string]bool{}}
	w.read()
	return w
}

func (w *always) read() {
	raw, err := os.ReadFile(w.path)
	var list []string
	if err != nil || json.Unmarshal(raw, &list) != nil {
		return
	}
	clear(w.names)
	for _, name := range list {
		w.names[name] = true
	}
}

func (w *always) has(name string) bool {
	w.mu.Lock()
	defer w.mu.Unlock()
	return w.names[name]
}

// put adds a name to the list, or takes it out.
func (w *always) put(name string, isIn bool) error {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.read() // (another window can have changed it)
	if isIn {
		w.names[name] = true
	} else {
		delete(w.names, name)
	}
	raw, err := json.MarshalIndent(slices.Sorted(maps.Keys(w.names)), "", "  ")
	if err == nil {
		err = os.MkdirAll(filepath.Dir(w.path), 0o700)
	}
	if err == nil {
		err = os.WriteFile(w.path, append(raw, '\n'), 0o600)
	}
	return err
}

// mayUse comes before all others, for each tool: when the person lets the
// agent only look, no tool runs that does not say of itself that it changes
// nothing. A yes from before does not count then.
func (t *turn) mayUse(x *tool) (refusal string) {
	if t.a.mode() == modeRead && !x.isLook {
		return onlyLook
	}
	return ""
}

// elicit puts a question of a tool to the person. It is false when the turn
// was stopped first.
func (t *turn) elicit(q protocol.ElicitationRequest) (protocol.ResolveElicitation, bool) {
	q.RequestID = t.a.nextID("asked")
	op, ok := t.a.ask(t.ctx, q.ServerName+"\x00"+q.RequestID, q)
	if !ok {
		return protocol.ResolveElicitation{}, false
	}
	return op.(protocol.ResolveElicitation), true
}

// permit asks the person for a yes or a no. isKept: the yes is for the rest of
// the conversation. `nothing` tells the model what did not happen after a no.
func (t *turn) permit(q protocol.ElicitationRequest, nothing string) (isKept bool, refusal string, err error) {
	q.Kind, q.Persist = protocol.ElicitationToolCall, []string{protocol.PersistSession}
	op, ok := t.elicit(q)
	switch {
	case !ok:
		return false, "The person stopped you before they answered. " + nothing, errStopped
	case op.Action != protocol.ElicitationAccept:
		return false, "The person said no. " + nothing, nil
	}
	return op.Persist != "", "", nil
}

// mayRead asks before the model reads what isFree does not let it read. A yes
// for a file holds for all of its parts, and for what it is later.
func (t *turn) mayRead(path string) (refusal string, err error) {
	info, err := os.Stat(path)
	if err != nil || t.isFree(path) { // of what is not there the tool says so
		return "", nil
	}
	place, what := real(path), "file"
	all := place
	if info.IsDir() {
		what = "folder"
	} else if above := filepath.Dir(place); above != "/" && above != home() {
		all = above
	}
	question := "Read this " + what + "? It is not in the folder of the conversation:\n" + place
	if all != place {
		question += "\n“For this session” allows all of " + all
	}
	op, ok := t.elicit(protocol.ElicitationRequest{ServerName: "files", Message: question, Kind: protocol.ElicitationToolCall, Persist: []string{protocol.PersistSession}})
	switch {
	case !ok:
		return "The person stopped you before they answered. Nothing was read.", errStopped
	case op.Action != protocol.ElicitationAccept:
		return "The person said no: this is not in the folder of the conversation, and you may not read it. Go on without it.", nil
	case op.Persist == "" && info.IsDir():
		return "", nil
	case op.Persist == "":
		all = place
	}
	t.a.remember(func(allow *allowed) { allow.places = append(allow.places, all) })
	return "", nil
}

// isFree tells whether the model can read this without a question: it is in
// the folder of the conversation or in one that the person allowed, or it is
// of a skill, or the person has it open.
func (t *turn) isFree(path string) bool {
	a := t.a
	a.mu.Lock()
	places := append([]string{a.talk.choice.Cwd}, a.allow.places...)
	a.mu.Unlock()
	return slices.ContainsFunc(places, func(place string) bool { return covers(place, path) }) || a.isOfSkill(path) ||
		(secret(real(path)) == "" && a.bench != nil && a.bench.has(t.ctx, path))
}

// covers tells whether a yes to read a place, a folder or a file, is one for
// this path, too. A yes for the home folder is none for what is hidden in it.
func covers(place, path string) bool {
	place, path = real(place), real(path)
	hidden := secret(path)
	return within(path, place) && (hidden == "" || within(place, hidden))
}

// secret is the hidden file or folder of the home folder that a path leads
// to or into; "": none. Programs keep keys and passwords there.
func secret(path string) string {
	rest, isIn := strings.CutPrefix(path, strings.TrimSuffix(home(), "/")+"/.")
	if !isIn {
		return ""
	}
	name, _, _ := strings.Cut(rest, "/")
	return path[:len(path)-len(rest)] + name
}

// isFreeToChange tells whether the agent changes this file without a question.
// What the person lets it change so is their work, and not what is hidden in
// the folder: programs run what they find there, such as the hooks of git.
func (a *agent) isFreeToChange(place string) bool {
	a.mu.Lock()
	folder, isAllowed := a.talk.choice.Cwd, a.allow.files[place]
	a.mu.Unlock()
	folder = real(folder)
	return isAllowed || (a.mode() == modeEdit && within(place, folder) && !isHidden(place, folder))
}

// mayChange asks for a change of a file. isSeen: the person was asked now.
func (t *turn) mayChange(path, reason string, changes map[string]protocol.FileChange) (isSeen bool, refusal string, err error) {
	a := t.a
	place := real(path)
	if a.isFreeToChange(place) {
		return false, "", nil
	}
	id := a.nextID("edit")
	op, ok := a.ask(t.ctx, id, protocol.ApplyPatchApprovalRequest{CallID: id, Changes: changes, Reason: reason})
	if !ok {
		return false, "The person stopped you before they answered. Nothing was changed.", errStopped
	}
	switch op.(protocol.PatchApproval).Decision {
	case protocol.DecisionApproved:
	case protocol.DecisionApprovedForSession:
		a.remember(func(allow *allowed) { allow.files[place] = true })
	case protocol.DecisionDenied:
		return true, "The person said no to this change. Nothing was changed.", nil
	default:
		return true, "The person said no to this change, and will say what to do instead. Nothing was changed.", errStopped
	}
	return true, "", nil
}

// mayWrite asks before a tool writes a file whose content the person cannot see
// first, such as a plot. A yes for the session is one for all files of this
// kind in the folder.
func (t *turn) mayWrite(path string) (refusal string, err error) {
	a, place := t.a, real(path)
	if a.mode() == modeRead {
		return onlyLook, nil
	}
	kind := filepath.Join(filepath.Dir(place), "*"+filepath.Ext(place))
	a.mu.Lock()
	isAllowed := a.allow.kinds[kind]
	a.mu.Unlock()
	if isAllowed || a.isFreeToChange(place) {
		return "", nil
	}
	question := "Write this file?\n" + place
	if _, err := os.Stat(place); err == nil {
		question += "\nIt takes the place of the one that is there."
	}
	isKept, refusal, err := t.permit(protocol.ElicitationRequest{ServerName: "files", Message: question + "\n“For this session” allows all of " + kind}, "Nothing was written.")
	if isKept {
		a.remember(func(allow *allowed) { allow.kinds[kind] = true })
	}
	return refusal, err
}

// mayStart asks before a tool starts another program that the person has.
func (t *turn) mayStart(program, about string) (refusal string, err error) {
	a := t.a
	if a.mode() == modeRead {
		return onlyLook, nil
	}
	a.mu.Lock()
	isAllowed := a.allow.programs[program]
	a.mu.Unlock()
	if isAllowed {
		return "", nil
	}
	isKept, refusal, err := t.permit(protocol.ElicitationRequest{ServerName: "commands", Message: "Start " + program + "? " + about}, "It was not started.")
	if isKept {
		a.remember(func(allow *allowed) { allow.programs[program] = true })
	}
	return refusal, err
}

// mayRun asks before a command runs. By the id, the page joins the question
// and the command.
func (t *turn) mayRun(id, command, folder, reason string) (refusal string, err error) {
	a := t.a
	if a.isAllowed(command, folder) {
		return "", nil
	}
	start := prefixOf(command, isWritable)
	op, ok := a.ask(t.ctx, id, protocol.ExecApprovalRequest{CallID: id, Command: []string{"bash", "-c", command}, Cwd: folder, Reason: reason, ProposedPrefix: start})
	if !ok {
		return "The person stopped you before they answered. The command did not run.", errStopped
	}
	switch op.(protocol.ExecApproval).Decision {
	case protocol.DecisionApproved:
	case protocol.DecisionApprovedForSession:
		a.remember(func(allow *allowed) { allow.commands[folder+"\x00"+command] = true })
	case protocol.DecisionApprovedForPrefix:
		if len(start) > 0 {
			a.remember(func(allow *allowed) { allow.prefixes = append(allow.prefixes, start) })
		}
	case protocol.DecisionDenied:
		return "The person said no to this command. It did not run.", nil
	default:
		return "The person said no to this command, and will say what to do instead. It did not run.", errStopped
	}
	return "", nil
}

// isAllowed tells whether the person allowed this command already.
func (a *agent) isAllowed(command, folder string) bool {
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

// mayType asks before the model types into a command that runs: what it types
// can be a command itself.
func (t *turn) mayType(session int, command, text string) (refusal string, err error) {
	a := t.a
	if a.mode() == modeRead {
		return onlyLook, nil
	}
	a.mu.Lock()
	isAllowed := a.allow.running[session]
	a.mu.Unlock()
	if isAllowed {
		return "", nil
	}
	isKept, refusal, err := t.permit(protocol.ElicitationRequest{ServerName: "commands", Message: "Type this into `" + cutText(command, 200) + "`?",
		ToolParams: []protocol.ElicitationParam{{Name: "text", Value: textOf(text)}}}, "Nothing was typed.")
	if isKept {
		a.remember(func(allow *allowed) { allow.running[session] = true })
	}
	return refusal, err
}

// mayCall asks before a tool of a server runs, but for one that only reads,
// as its server says.
func (t *turn) mayCall(server string, x *mcp.Tool, input json.RawMessage) (refusal string, err error) {
	a, key := t.a, server+"/"+x.Name
	a.mu.Lock()
	isAllowed := a.allow.tools[key]
	a.mu.Unlock()
	if isAllowed || a.always.has(key) || onlyReads(x) {
		return "", nil
	}
	answer, ok := t.elicit(protocol.ElicitationRequest{
		ServerName: server, Message: fmt.Sprintf("Allow %q of the MCP server %s?", x.Name, server), Kind: protocol.ElicitationToolCall,
		ToolParams: paramsOf(x, input), Persist: []string{protocol.PersistSession, protocol.PersistAlways},
	})
	switch {
	case !ok:
		return "The person stopped you before they answered. The tool did not run.", errStopped
	case answer.Action != protocol.ElicitationAccept:
		return "The person said no to this call. The tool did not run.", nil
	case answer.Persist == protocol.PersistSession:
		a.remember(func(allow *allowed) { allow.tools[key] = true })
	case answer.Persist == protocol.PersistAlways:
		if err := a.always.put(key, true); err != nil {
			a.say(protocol.Warning{Message: "“Always” holds only until the end of this program: " + err.Error()})
		}
	}
	return "", nil
}

// Programs that do what their arguments say. Who allows all of their uses
// allows everything, so this is not offered.
var doers = strings.Fields(`sh bash dash zsh ksh csh tcsh fish env sudo su doas exec eval source . command builtin ! coproc
	xargs find nohup time timeout nice ionice taskset numactl chrt stdbuf flock script screen tmux setsid setarch chroot
	unshare strace ltrace gdb busybox watch parallel at batch crontab ssh scp rsync docker podman singularity
	python perl ruby node npx php lua tclsh wish expect awk gawk mawk sed octave matlab julia R Rscript virtuoso ocean skill
	vi vim nvim view ex ed emacs bsub qsub srun sbatch salloc nc rm rmdir mv cp ln install dd tar unzip patch
	chmod chown kill pkill killall tee truncate curl wget`)

// Programs whose first argument says what they do.
var many = strings.Fields(`git gh svn hg p4 sos go cargo npm yarn pnpm pip conda module make systemctl yum dnf apt apt-get`)

// isOneOf tells whether a program is in the list, also as python3.11.
func isOneOf(list []string, program string) bool {
	return slices.Contains(list, program) || slices.Contains(list, strings.TrimRight(program, "0123456789.-"))
}

// prefixOf is the beginning of a command that is worth allowing for good. One
// that names its program with a path has none, unless it is a full path where
// nothing is writable, as that of a simulator is: any other program can be
// another one the next time.
func prefixOf(command string, isWritable func(string) bool) []string {
	words, isSimple := wordsOf(command)
	if !isSimple || len(words) == 0 || strings.ContainsAny(words[0], "=*?[~") {
		return nil
	}
	program := filepath.Base(words[0])
	if program != words[0] && (!filepath.IsAbs(words[0]) || slices.ContainsFunc(partsOf(words[0]), isWritable)) || isOneOf(doers, program) {
		return nil
	}
	if isOneOf(many, program) {
		if len(words) < 2 || strings.HasPrefix(words[1], "-") {
			return nil
		}
		return words[:2]
	}
	return words[:1]
}

// partsOf is a full path and the folders that it leads through, with those
// that its links lead through: who can write into one of them can put another
// file there.
func partsOf(path string) []string {
	at, all := "/", []string{"/"}
	for left := strings.Split(path, "/"); len(left) > 0 && len(all) < 1000; { // (a link can lead to itself)
		next := filepath.Join(at, left[0])
		left, all = left[1:], append(all, next)
		to, err := os.Readlink(next)
		if err != nil {
			at = next
			continue
		}
		if filepath.IsAbs(to) {
			at = "/"
		}
		left = append(strings.Split(to, "/"), left...)
	}
	return all
}

func isWritable(path string) bool { return syscall.Access(path, 2) == nil } // (2: W_OK)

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
