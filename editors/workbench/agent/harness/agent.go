package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"maps"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	"agenttui/protocol"
)

// The agent as its page sees it: it takes operations and sends events, in
// the protocol of agenttui. One conversation at a time.

const agentName = "Circuit Agent"

// What the agent may do on its own.
const (
	modeRead = "read"
	modeAsk  = "ask"
	modeEdit = "edit"
)

type mode struct{ id, name, about, permissions, approval string }

var modes = []mode{
	{modeRead, "Only look", "The agent answers questions. It changes no file and runs no command.", "read-only", "never"},
	{modeAsk, "Ask before changes", "Every change of a file and every command is shown first.", "workspace-write", "on-request"},
	{modeEdit, "Change files without asking", "Changes of files are made at once. Commands are still shown first.", "workspace-write", "commands only"},
}

// What the model can tell the person when they let it only look.
const allow = "(They can allow it in the menu of your page, under “Choose What the Agent May Do”, or with /approvals.)"

func modeNamed(id string) *mode {
	for i := range modes {
		if modes[i].id == id {
			return &modes[i]
		}
	}
	return nil
}

type agent struct {
	set     settings
	brain   *brain
	bench   *workbench // nil: there is no workbench
	servers *servers
	out     *writer

	mu     sync.Mutex
	talk   *talk
	turn   *turn    // the one that runs
	queue  []prompt // what the person sent since
	asked  map[string]chan protocol.Op
	number int
	allow  allowed
	runs   *runs
	seen   map[string][32]byte // the text of each file as the model saw it: its hash

	// The numbers of messages that the page does not count when it goes
	// back to one: it has them as commands.
	uncounted map[int]bool

	stops map[string]func() // of the commands that the person typed while a turn ran

	isUnsaved bool // the last lines could not be saved, and the person knows
}

// What the person allowed for the rest of this conversation.
type allowed struct {
	files    map[string]bool
	places   []string // folders and files, to read
	commands map[string]bool
	prefixes [][]string
	tools    map[string]bool
}

// A prompt is what starts a turn, or joins the one that runs.
type prompt struct {
	text   string
	images []string
	shown  string // the command that it was typed as
	isSent bool   // the plugin sent that command: the page has it as a message
	remark string // or this alone: something the model is to know, no message
}

// A writer sends events, one line each.
type writer struct {
	mu  sync.Mutex
	out io.Writer
}

func (w *writer) send(session string, m protocol.EventMsg) {
	if protocol.Unscoped(m) {
		session = ""
	}
	raw, err := protocol.MarshalEvent(protocol.Event{Session: session, Msg: m})
	if err != nil {
		return
	}
	w.mu.Lock()
	defer w.mu.Unlock()
	_, _ = w.out.Write(append(raw, '\n'))
}

func serve(set settings, in io.Reader, out io.Writer) error { return newAgent(set, out).serve(in) }

func (a *agent) serve(in io.Reader) error {
	// (when the page is gone, a write to it shall fail, and not end this program before it has stopped its commands)
	signal.Notify(make(chan os.Signal, 1), syscall.SIGPIPE)
	a.start()
	lines := bufio.NewReaderSize(in, 1<<16)
	for {
		raw, err := lines.ReadBytes('\n')
		if raw = bytes.TrimSpace(raw); len(raw) > 0 {
			op, e := protocol.UnmarshalOp(raw)
			var unknown *protocol.UnknownTypeError
			switch {
			case errors.As(e, &unknown): // of a newer page
			case e != nil:
				a.say(protocol.Error{Message: "The page sent something that is not an operation: " + e.Error()})
			default:
				if _, isEnd := op.(protocol.Shutdown); isEnd {
					a.close()
					a.say(protocol.ShutdownComplete{})
					return nil
				}
				a.do(op)
			}
		}
		if err != nil {
			a.close()
			if err == io.EOF {
				return nil
			}
			return err
		}
	}
}

func newAgent(set settings, out io.Writer) *agent {
	a := &agent{set: set, brain: newBrain(set), out: &writer{out: out}, asked: map[string]chan protocol.Op{}, stops: map[string]func(){}}
	a.fresh(newTalk(set.Sessions, choiceLine{Model: set.Model, Effort: set.Effort, Approval: set.Approval, Cwd: set.Cwd}))
	a.servers = newServers(set.Servers, a)
	return a
}

// fresh makes t the conversation; what was allowed and running in the last
// one ends with it.
func (a *agent) fresh(t *talk) {
	if a.runs != nil {
		go a.runs.close()
	}
	a.talk = t
	a.allow = allowed{files: map[string]bool{}, commands: map[string]bool{}, tools: map[string]bool{}}
	a.runs = newRuns(a, t)
	a.seen = map[string][32]byte{}
	a.uncounted = map[int]bool{}
}

func (a *agent) start() {
	if a.set.Workbench != "" {
		bench, err := openWorkbench(a.set.Workbench)
		if err != nil {
			a.say(protocol.Warning{Message: "The workbench does not answer (" + err.Error() + "): only the tools for files are there."})
		}
		a.bench = bench
	}
	a.attach(false)
	a.advertise()
	a.servers.start()
}

func (a *agent) close() {
	a.mu.Lock()
	t := a.turn
	a.mu.Unlock()
	a.stopShells()
	if t != nil {
		t.cancel()
		select {
		case <-t.done:
		case <-time.After(2 * time.Second):
		}
	}
	a.runs.close()
	a.servers.close()
	if a.bench != nil {
		a.bench.close()
	}
}

// A voice speaks in one conversation, also when the page has another one by
// now.
type voice struct {
	a    *agent
	talk *talk
	id   string
}

func (a *agent) voice() voice {
	a.mu.Lock()
	defer a.mu.Unlock()
	return voice{a, a.talk, a.talk.id}
}

// say sends an event.
func (v voice) say(m protocol.EventMsg) { v.a.out.send(v.id, m) }

// tell sends an event and keeps it with the conversation.
func (v voice) tell(m protocol.EventMsg) {
	v.keep(talkLine{Events: protocol.EventList{m}})
	v.say(m)
}

func (a *agent) say(m protocol.EventMsg)  { a.voice().say(m) }
func (a *agent) tell(m protocol.EventMsg) { a.voice().tell(m) }
func (a *agent) keep(lines ...talkLine)   { a.voice().keep(lines...) }

// keep adds lines to the conversation.
func (v voice) keep(lines ...talkLine) {
	a := v.a
	a.mu.Lock()
	var err error
	for _, l := range lines {
		if e := v.talk.add(l); e != nil {
			err = e
		}
	}
	a.mu.Unlock()
	a.tellSaved(err)
}

// tellSaved tells the person when saving begins to fail, not each time.
func (a *agent) tellSaved(err error) {
	a.mu.Lock()
	isNews := err != nil && !a.isUnsaved
	a.isUnsaved = err != nil
	a.mu.Unlock()
	if isNews {
		a.say(protocol.Warning{Message: "The conversation could not be saved: " + err.Error()})
	}
}

func (a *agent) nextID(what string) string {
	a.mu.Lock()
	defer a.mu.Unlock()
	a.number++
	return what + strconv.Itoa(a.number)
}

// attach shows the conversation on the page, from its beginning.
func (a *agent) attach(isResumed bool) {
	a.mu.Lock()
	t := a.talk
	a.uncounted = map[int]bool{} // the page gets them all as messages now
	m := modeNamed(t.choice.Approval)
	if m == nil {
		m = modeNamed(modeAsk)
	}
	c := protocol.SessionConfigured{
		SessionID: t.id, Title: t.title, AgentName: agentName, Version: version, Resumed: isResumed,
		Model: t.choice.Model, ReasoningEffort: t.choice.Effort, Cwd: t.choice.Cwd,
		Permissions: m.permissions, ApprovalMode: m.approval,
		InitialMessages: append(protocol.EventList(nil), t.events...),
	}
	if t.head != nil {
		c.ForkedFrom, c.ForkedFromTitle = t.head.Parent, t.head.Origin
	}
	a.mu.Unlock()
	for _, p := range a.commands().list() {
		c.BackgroundTerminals = append(c.BackgroundTerminals, protocol.BackgroundTerminal{
			ProcessID: strconv.Itoa(p.ProcessID), CallID: p.CallID, Command: p.Command, Cwd: p.Cwd, OSPid: p.PID, RecentOutput: p.Output})
	}
	a.out.send(c.SessionID, c)
}

// advertise tells the page the commands that this agent has besides its own.
func (a *agent) advertise() {
	if a.bench == nil {
		return
	}
	var list protocol.SlashCommands
	for _, p := range a.bench.prompts {
		list.Commands = append(list.Commands, protocol.CommandInfo{Name: p.Name, Description: p.Description})
	}
	a.say(list)
}

// ask puts a question to the person and waits for the answer. It is false
// when the turn was stopped first.
func (a *agent) ask(ctx context.Context, key string, m protocol.EventMsg) (protocol.Op, bool) {
	answer := make(chan protocol.Op, 1)
	a.mu.Lock()
	a.asked[key] = answer
	a.mu.Unlock()
	a.say(m)
	select {
	case op := <-answer:
		return op, true
	case <-ctx.Done():
		a.mu.Lock()
		delete(a.asked, key)
		a.mu.Unlock()
		return nil, false
	}
}

func (a *agent) answer(key string, op protocol.Op) {
	a.mu.Lock()
	to := a.asked[key]
	delete(a.asked, key)
	a.mu.Unlock()
	if to != nil {
		to <- op
	}
}

// isOther tells whether an operation is for a conversation that is no longer
// on the page.
func (a *agent) isOther(op protocol.Op) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	id := protocol.OpSession(op)
	return id != "" && id != a.talk.id
}

func (a *agent) isBusy() bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.turn != nil
}

func (a *agent) do(op protocol.Op) {
	if a.isOther(op) {
		return
	}
	switch op := op.(type) {
	case protocol.UserInput:
		p := prompt{text: op.Text, images: op.Images}
		if name, args, _ := strings.Cut(strings.TrimPrefix(op.Text, "/"), " "); name != op.Text {
			if text := a.promptOf(name, args); text != "" {
				p.text, p.shown, p.isSent = text, op.Text, true
			}
		}
		a.input(p)
	case protocol.Interrupt:
		a.mu.Lock()
		t := a.turn
		a.mu.Unlock()
		if t != nil {
			t.cancel()
		}
		a.stopShells()
	case protocol.ShellCommand:
		a.shell(op.Command)
	case protocol.ExecApproval:
		a.answer(op.CallID, op)
	case protocol.PatchApproval:
		a.answer(op.CallID, op)
	case protocol.SelectionResponse:
		a.answer(op.ID, op)
	case protocol.ResolveElicitation:
		a.answer(op.ServerName+"\x00"+op.RequestID, op)
	case protocol.SlashCommand:
		a.command(op.Name, strings.TrimSpace(op.Args))
	case protocol.ListSessions:
		list, err := saved(a.set.Sessions)
		if err != nil {
			a.say(protocol.Error{Message: "The saved conversations cannot be read: " + err.Error()})
		}
		a.say(protocol.SessionList{Sessions: list})
	case protocol.ResumeSession:
		a.resume(op.ID)
	case protocol.ForkSession:
		a.fork(op.Name)
	case protocol.ChangeDirectory:
		a.moveTo(op.Cwd)
	case protocol.Rewind:
		a.back(op.UserMessageIndex)
	case protocol.ListMcpServers:
		a.say(a.servers.list())
	case protocol.ListTasks:
		a.tasks(op.Limit)
	case protocol.ListSkills:
		a.say(protocol.SkillsList{})
	case protocol.ListHooks:
		a.say(protocol.HooksList{})
	case protocol.ListWorkflows:
		a.say(protocol.WorkflowList{})
	case protocol.CleanBackgroundTerminals:
		a.commands().stopAll()
	case protocol.TerminateBackgroundTerminal:
		if id, err := strconv.Atoi(op.ProcessID); err == nil {
			a.commands().stop(id)
		}
	default:
		a.say(protocol.Error{Message: fmt.Sprintf("%s has no %q.", agentName, strings.ReplaceAll(protocol.OpType(op), "_", " "))})
	}
}

func (a *agent) command(name, args string) {
	switch name {
	case "model":
		go a.chooseModel()
	case "approvals", "permissions":
		go a.chooseMode()
	case "new", "clear":
		a.stopTurn()
		a.mu.Lock()
		a.fresh(newTalk(a.set.Sessions, a.talk.choice))
		a.mu.Unlock()
		a.attach(false)
	case "compact":
		if !a.begin((*turn).shorten) {
			a.say(protocol.Error{Message: "Wait for the end of this turn first."})
		}
	case "init":
		a.input(prompt{text: initPrompt, shown: "/init"})
	case "mcp":
		a.say(protocol.Error{Message: "There is no sign-in for MCP servers here. Give the server its token in the setting “Agent: Servers”."})
	default:
		if text := a.promptOf(name, args); text != "" {
			a.input(prompt{text: text, shown: strings.TrimSpace("/" + name + " " + args)})
			return
		}
		a.say(protocol.Error{Message: agentName + " has no command /" + name + "."})
	}
}

// promptOf is what a command says to the model; empty: there is no such
// command, or it says nothing.
func (a *agent) promptOf(name, args string) string {
	text := ""
	if name == "review" {
		text = reviewPrompt
	}
	if a.bench != nil {
		for _, p := range a.bench.prompts {
			if p.Name == name {
				text = p.Text
			}
		}
	}
	if text == "" {
		return ""
	}
	return strings.TrimSpace(text + "\n\n" + args)
}

// stopTurn ends the turn that runs and waits for its end.
func (a *agent) stopTurn() {
	a.mu.Lock()
	t := a.turn
	a.queue = nil
	a.mu.Unlock()
	if t != nil {
		t.cancel()
		<-t.done
	}
	a.stopShells()
}

func (a *agent) stopShells() {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, stop := range a.stops {
		stop()
	}
}

func (a *agent) resume(id string) {
	path, err := find(a.set.Sessions, id)
	if err != nil {
		a.say(protocol.Error{Message: "It cannot be opened: " + err.Error()})
		return
	}
	a.stopTurn() // before the file is read: it may be this conversation's
	t, err := openTalk(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			err = errors.New("it is no longer there")
		}
		a.say(protocol.Error{Message: "The conversation cannot be opened: " + err.Error()})
		return
	}
	a.mu.Lock()
	if _, err := os.Stat(t.choice.Cwd); err != nil {
		t.choice.Cwd = a.talk.choice.Cwd
	}
	a.fresh(t)
	a.mu.Unlock()
	a.mend()
	a.attach(true)
}

// mend answers the tool calls that were open when the program ended.
func (a *agent) mend() {
	a.mu.Lock()
	var blocks []json.RawMessage
	for _, id := range a.talk.unanswered() {
		blocks = append(blocks, resultBlock(id, []json.RawMessage{textBlock("The program ended before this was done.")}, true))
	}
	a.mu.Unlock()
	if len(blocks) > 0 {
		a.keep(talkLine{Item: &item{Role: "user", Blocks: blocks}})
	}
}

func (a *agent) fork(name string) {
	if a.isBusy() {
		a.say(protocol.Error{Message: "Wait for the end of this turn first."})
		return
	}
	a.mu.Lock()
	c, err := a.talk.copy(name)
	if err == nil {
		a.fresh(c)
	}
	a.mu.Unlock()
	if err != nil {
		a.say(protocol.Error{Message: "The conversation cannot be copied: " + err.Error()})
		return
	}
	a.attach(true)
}

func (a *agent) moveTo(folder string) {
	if info, err := os.Stat(folder); err != nil || !info.IsDir() {
		a.say(protocol.Error{Message: folder + " is no folder."})
		return
	}
	a.keep(talkLine{Choice: &choiceLine{Cwd: folder}})
	a.commands().moveTo(folder)
	a.attach(true)
}

func (a *agent) back(n int) {
	a.stopTurn()
	a.mu.Lock()
	for i := range a.talk.starts {
		if i <= n && a.uncounted[i] {
			n++
		}
	}
	err := a.talk.back(n)
	maps.DeleteFunc(a.uncounted, func(i int, _ bool) bool { return i >= n })
	title := a.talk.title
	a.mu.Unlock()
	if err == errNoMessage {
		a.say(protocol.Error{Message: "It cannot go back: " + err.Error()})
		return
	}
	a.tellSaved(err)
	a.mend()
	a.say(protocol.SessionTitle{Title: title})
}

// tasks lists the conversations as tasks: only this one can run.
func (a *agent) tasks(limit int) {
	list, _ := saved(a.set.Sessions)
	out := protocol.TaskList{HasMore: limit > 0 && len(list) > limit}
	if out.HasMore {
		list = list[:limit]
	}
	a.mu.Lock()
	id, isBusy := a.talk.id, a.turn != nil
	a.mu.Unlock()
	for _, s := range list {
		status := protocol.TaskInactive
		if s.ID == id {
			status = protocol.TaskReady
			if isBusy {
				status = protocol.TaskWorking
			}
		}
		out.Tasks = append(out.Tasks, protocol.TaskSummary{ID: s.ID, Title: s.Title, Cwd: s.Cwd, Status: status, UpdatedAt: s.UpdatedAt})
	}
	a.say(out)
}

// choose lets the person pick one of the items; -1: none.
func (a *agent) choose(title, subtitle string, items []protocol.SelectionItem) int {
	id := a.nextID("choice")
	op, _ := a.ask(context.Background(), id, protocol.SelectionRequest{ID: id, Title: title, Subtitle: subtitle, Items: items})
	if op, ok := op.(protocol.SelectionResponse); ok && op.Index < len(items) {
		return op.Index
	}
	return -1
}

func (a *agent) chooseModel() {
	list, err := a.brain.list(context.Background())
	if err != nil {
		a.say(protocol.Error{Message: "The models cannot be listed: " + inWords(err)})
		return
	}
	a.mu.Lock()
	now := a.talk.choice
	a.mu.Unlock()
	var items []protocol.SelectionItem
	for _, m := range list {
		items = append(items, protocol.SelectionItem{Name: m.id, Description: m.name, Current: m.id == now.Model})
	}
	i := a.choose("Choose a model", "It holds for this conversation. The setting “Agent: Model” holds for new ones.", items)
	if i < 0 {
		return
	}
	next := choiceLine{Model: list[i].id, Effort: effortFor(now.Effort, list[i].efforts)}
	if levels := list[i].efforts; len(levels) > 0 {
		items = nil
		for _, level := range levels {
			items = append(items, protocol.SelectionItem{Name: level, Description: effortAbout[level], Current: level == next.Effort})
		}
		j := a.choose("Choose the effort", "How long "+list[i].name+" thinks before it answers.", items)
		if j < 0 {
			return
		}
		next.Effort = levels[j]
	}
	a.keep(talkLine{Choice: &next})
	a.say(protocol.SessionUpdated{Model: next.Model, ReasoningEffort: next.Effort})
}

var effortAbout = map[string]string{
	"low":    "Quick answers to simple questions",
	"medium": "For most work",
	"high":   "For harder questions",
	"xhigh":  "Slow and thorough",
	"max":    "As long as it takes",
}

func (a *agent) chooseMode() {
	a.mu.Lock()
	now := a.talk.choice.Approval
	a.mu.Unlock()
	var items []protocol.SelectionItem
	for _, m := range modes {
		items = append(items, protocol.SelectionItem{Name: m.name, Description: m.about, Current: m.id == now})
	}
	i := a.choose("What may the agent do?", "", items)
	if i < 0 {
		return
	}
	a.keep(talkLine{Choice: &choiceLine{Approval: modes[i].id}})
	a.say(protocol.SessionUpdated{Permissions: modes[i].permissions, ApprovalMode: modes[i].approval})
}
