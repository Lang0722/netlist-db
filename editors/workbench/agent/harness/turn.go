package main

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
	"syscall"
	"time"

	"github.com/anthropics/anthropic-sdk-go/v2"

	"agenttui/protocol"
)

// A turn goes from what the person said to the end of the agent's work on it.
type turn struct {
	a      *agent
	ctx    context.Context
	cancel context.CancelFunc
	done   chan struct{}

	shown  strings.Builder // of the text that comes now: what the page has of it
	last   string          // what the agent said last
	status string          // the small line under "Working"
	told   time.Time
}

// errStopped ends a turn as an interrupt does: the person said no to
// something and wants to say what to do instead.
var errStopped = errors.New("the person stopped the work here")

// input takes a message of the person. A turn that runs hears it at its next
// step, else it starts one.
func (a *agent) input(p prompt) {
	a.mu.Lock()
	a.queue = append(a.queue, p)
	a.mu.Unlock()
	a.begin((*turn).converse)
}

// begin starts a turn with this work. It is false when one runs already.
func (a *agent) begin(work func(*turn) error) bool {
	ctx, cancel := context.WithCancel(context.Background())
	t := &turn{a: a, ctx: ctx, cancel: cancel, done: make(chan struct{})}
	a.mu.Lock()
	defer a.mu.Unlock()
	if a.turn != nil {
		cancel()
		return false
	}
	a.turn = t
	go t.run(work, a.brain.window(a.talk.choice.Model))
	return true
}

func (t *turn) run(work func(*turn) error, window int64) {
	a := t.a
	a.say(protocol.TaskStarted{ContextWindow: window, StartedAt: time.Now()})
	err := work(t)
	t.setStatus("")
	var end protocol.EventMsg = protocol.TaskComplete{LastAgentMessage: t.last}
	switch {
	case t.ctx.Err() != nil || errors.Is(err, errStopped):
		end = protocol.TurnAborted{Reason: "interrupted"}
		a.keep(talkLine{Events: protocol.EventList{end}})
	case err != nil:
		a.tell(protocol.Error{Message: inWords(err)})
		end = protocol.TaskComplete{}
	}
	t.cancel()
	a.mu.Lock() // the page can answer as soon as it has the end: the turn is over by then
	a.turn = nil
	isMore := slices.ContainsFunc(a.queue, func(p prompt) bool { return p.remark == "" })
	a.out.send(a.talk.id, end)
	close(t.done)
	a.mu.Unlock()
	if isMore {
		a.begin((*turn).converse)
	}
}

// converse asks the model, runs the tools it wants, and so on until it has
// said what it had to say.
func (t *turn) converse() error {
	a := t.a
	if !t.hear() {
		return nil
	}
	if err := t.prepare(); err != nil {
		return err
	}
	for {
		if news := a.commands().news(); news != "" {
			t.remark(news)
		}
		a.mu.Lock()
		q := question{model: a.talk.choice.Model, effort: a.talk.choice.Effort, system: a.talk.head.System, tools: a.talk.head.Tools, messages: a.talk.messages()}
		a.mu.Unlock()
		answer, err := a.brain.ask(t.ctx, q, t)
		if err != nil {
			t.broke(err)
			return err
		}
		if answer.stop == anthropic.BetaStopReasonRefusal { // nothing of it goes into the conversation
			a.tell(protocol.Error{Message: "An automated safety check stopped this answer" + inBrackets(answer.why) + ". Another question may get through."})
			t.remark(refused)
			return nil
		}
		if len(answer.blocks) > 0 {
			a.keep(talkLine{Item: &item{Role: "assistant", Blocks: answer.blocks}})
		}
		a.tell(protocol.TokenCount{InputTokens: answer.tokens - answer.output, OutputTokens: answer.output, TotalTokens: answer.tokens, ContextWindow: a.brain.window(q.model)})
		if answer.isShortened {
			a.tell(protocol.BackgroundEvent{Message: "The older part of this conversation was summed up, to make room."})
		}
		if answer.stop == anthropic.BetaStopReasonToolUse {
			err := t.work(answer.calls)
			if err != nil {
				return err
			}
			t.hear()
			continue
		}
		t.skip(answer.calls, "This call did not run: the answer was cut off before its end.")
		switch answer.stop {
		case anthropic.BetaStopReasonPauseTurn, anthropic.BetaStopReasonServerTimeout, anthropic.BetaStopReasonCompaction:
			continue
		case anthropic.BetaStopReasonMaxTokens:
			a.tell(protocol.Warning{Message: "This answer is cut off: it reached the most tokens of one answer. Say “go on” for the rest."})
		case anthropic.BetaStopReasonModelContextWindowExceeded:
			a.tell(protocol.Warning{Message: "This answer is cut off: the conversation is full. Begin a new one, or type /compact: then the agent sums this one up."})
		}
		if !t.hear() {
			return nil
		}
	}
}

// What the model is told after a refusal, in the words the makers of the
// model give for it.
const refused = "Your response above was stopped by a safety classifier - this is not a tool or API error. The rest of it was withheld, and tool calls in it that had not finished did not run. Do not produce that content again, even reworded. Assume the stop was right. Tell the person that an automated safety check stopped the response and don't guess why it happened."

func inBrackets(s string) string {
	if s == "" {
		return ""
	}
	return " (" + s + ")"
}

// remark tells the model something that nobody said.
func (t *turn) remark(text string) {
	t.a.keep(talkLine{Item: &item{Role: "user", Blocks: []json.RawMessage{textBlock(text)}}})
}

// hear takes what the person said since into the conversation. It is false
// when there was nothing to answer.
func (t *turn) hear() bool {
	a := t.a
	a.mu.Lock()
	queue := a.queue
	a.queue = nil
	a.mu.Unlock()
	isAny := false
	for _, p := range queue {
		if p.remark != "" {
			t.remark(p.remark)
			continue
		}
		isAny = true
		shown := p.shown
		if shown == "" {
			shown = p.text
		}
		a.keep(talkLine{Events: protocol.EventList{protocol.UserMessage{Message: shown, Images: p.images}}})
		if p.shown != "" && !p.isSent { // the page has it as a command, which it does not count as a message
			a.mu.Lock()
			a.uncounted[len(a.talk.starts)-1] = true
			a.mu.Unlock()
		}
		blocks := t.surroundings()
		for _, path := range p.images {
			block, err := imageBlock(path)
			if err != nil {
				a.say(protocol.Warning{Message: "The picture " + path + " is left out: " + err.Error()})
				block = textBlock("(The person attached the picture " + path + ", but it could not be read: " + err.Error() + ")")
			}
			blocks = append(blocks, block)
		}
		if strings.TrimSpace(p.text) != "" {
			blocks = append(blocks, textBlock(p.text))
		}
		if len(blocks) > 0 {
			a.keep(talkLine{Item: &item{Role: "user", Blocks: blocks}})
		}
	}
	return isAny
}

// surroundings tells the model where the person is, if that is not what it
// was told last; and at first what the folder's own instructions are.
func (t *turn) surroundings() []json.RawMessage {
	a := t.a
	a.mu.Lock()
	folder, before := a.talk.choice.Cwd, a.talk.facts
	a.mu.Unlock()
	facts := "Folder: " + folder
	if a.bench != nil {
		if more := a.bench.context(t.ctx); more != "" {
			facts += "\n" + more
		}
	}
	if facts == before {
		return nil
	}
	a.keep(talkLine{Facts: &facts})
	var blocks []json.RawMessage
	if before == "" {
		for _, path := range instructions(folder) {
			if text, err := os.ReadFile(path); err == nil && len(bytes.TrimSpace(text)) > 0 {
				blocks = append(blocks, textBlock("<instructions file=\""+path+"\">\n"+cutText(string(text), 32_000)+"\n</instructions>"))
			}
		}
	}
	return append(blocks, textBlock("<workbench>\n"+facts+"\n</workbench>"))
}

// instructions are the files AGENTS.md of this folder and of those above it
// up to the top of its repository, the topmost first.
func instructions(folder string) []string {
	var all []string
	for at := folder; ; at = filepath.Dir(at) {
		all = append(all, filepath.Join(at, "AGENTS.md"))
		if _, err := os.Stat(filepath.Join(at, ".git")); err == nil {
			slices.Reverse(all)
			return all
		}
		if at == filepath.Dir(at) {
			return all[:1]
		}
	}
}

func imageBlock(path string) (json.RawMessage, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	kind := http.DetectContentType(data)
	switch kind {
	case "image/png", "image/jpeg", "image/gif", "image/webp":
	default:
		return nil, fmt.Errorf("%s is no picture the model can see", kind)
	}
	if len(data) > 5<<20 {
		return nil, errors.New("it is larger than 5 MB")
	}
	return imageData(kind, data), nil
}

func imageData(kind string, data []byte) json.RawMessage {
	raw, _ := jsonOf(map[string]any{"type": "image", "source": map[string]string{"type": "base64", "media_type": kind, "data": base64.StdEncoding.EncodeToString(data)}})
	return raw
}

// prepare waits for the servers, and at the first message settles what holds
// for the whole conversation: the system prompt and the tools.
func (t *turn) prepare() error {
	a := t.a
	if err := a.servers.ready(t.ctx); err != nil {
		return err
	}
	a.mu.Lock()
	isNew := a.talk.head == nil
	first := ""
	if n := len(a.talk.starts); n > 0 {
		first = messageOf(a.talk.events)
	}
	a.mu.Unlock()
	if !isNew {
		return nil
	}
	var raws []json.RawMessage
	for _, x := range a.toolbox() {
		raws = append(raws, x.raw(!a.brain.plain))
	}
	system := systemPrompt
	if a.bench != nil && a.bench.about != "" {
		system += "\n\n" + strings.TrimSpace(a.bench.about)
	}
	a.mu.Lock()
	err := a.talk.begin(system, raws, first)
	title := a.talk.title
	a.mu.Unlock()
	if err != nil {
		if a.head() == nil {
			return err
		}
		a.say(protocol.Warning{Message: "The conversation could not be saved: " + err.Error()})
	}
	a.say(protocol.SessionTitle{Title: title})
	return nil
}

func (a *agent) head() *headLine {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.talk.head
}

func messageOf(events protocol.EventList) string {
	for _, e := range events {
		if e, ok := e.(protocol.UserMessage); ok {
			return e.Message
		}
	}
	return ""
}

// broke keeps what the person has seen of an answer that did not get to its
// end: the answer itself is not in the conversation.
func (t *turn) broke(err error) {
	text := strings.TrimSpace(t.shown.String())
	t.shown.Reset()
	if text != "" {
		t.a.tell(protocol.AgentMessage{Message: text})
	}
	why := "The person stopped you here."
	if t.ctx.Err() == nil {
		if text == "" {
			return
		}
		why = "Your answer broke off here: " + err.Error()
	}
	if text != "" {
		why += " They saw this much of an answer that is not in the conversation:\n\n" + text
	}
	t.remark("<note>" + why + "</note>")
}

// work runs the tools the model wants, one after the other. Each call gets a
// result, whatever happens.
func (t *turn) work(calls []call) error {
	var blocks []json.RawMessage
	var stop error
	for _, c := range calls {
		r := wrong("Not run: the person stopped the work here.")
		if stop == nil && t.ctx.Err() == nil {
			r, stop = t.use(c)
		}
		blocks = append(blocks, resultBlock(c.id, r.content, r.isError))
	}
	t.a.keep(talkLine{Item: &item{Role: "user", Blocks: blocks}})
	if stop == nil {
		stop = t.ctx.Err()
	}
	return stop
}

// skip answers calls that are not run.
func (t *turn) skip(calls []call, why string) {
	var blocks []json.RawMessage
	for _, c := range calls {
		blocks = append(blocks, resultBlock(c.id, wrong(why).content, true))
	}
	if len(blocks) > 0 {
		t.a.keep(talkLine{Item: &item{Role: "user", Blocks: blocks}})
	}
}

// use runs one tool. An error ends the turn; what goes wrong in the tool is
// a result that says so.
func (t *turn) use(c call) (result, error) {
	if c.broken != "" {
		raw, _ := jsonOf(map[string]string{"INVALID_JSON": c.broken})
		return wrong(string(raw)), nil
	}
	i := slices.IndexFunc(t.a.toolbox(), func(x *tool) bool { return x.name == c.name })
	if i < 0 {
		return failed("There is no tool %q now.", c.name), nil
	}
	x := t.a.toolbox()[i]
	if err := x.check(c.input); err != nil {
		return failed("The input does not fit the tool: %v", err), nil
	}
	return x.run(t, c)
}

// The turn sees the answer come.

func (t *turn) text(piece string) {
	t.setStatus("")
	t.shown.WriteString(piece)
	t.a.say(protocol.AgentMessageDelta{Delta: piece})
}

func (t *turn) said(whole string) {
	t.setStatus("")
	t.shown.Reset()
	if strings.TrimSpace(whole) != "" {
		t.last = whole
		t.a.tell(protocol.AgentMessage{Message: whole})
	}
}

func (t *turn) thought(piece string) {
	t.setStatus("")
	t.a.say(protocol.AgentReasoningDelta{Delta: piece})
}

func (t *turn) writes(tool string, size int) {
	if size > 1000 && time.Since(t.told) > 400*time.Millisecond {
		t.told = time.Now()
		what := map[string]string{"edit_file": "the change", "write_file": "the file", "exec_command": "a command"}[tool]
		if what == "" {
			what = "a question for " + tool
		}
		t.setStatus(fmt.Sprintf("Writing %s: %.1f kB", what, float64(size)/1000))
	}
}

func (t *turn) waits(why string) { t.setStatus(why) }

func (t *turn) again() {
	if t.shown.Len() > 0 {
		t.a.say(protocol.AgentMessage{Message: t.shown.String() + " …"})
		t.shown.Reset()
	}
}

func (t *turn) setStatus(text string) {
	if text != t.status {
		t.status = text
		t.a.say(protocol.StreamError{Message: text})
	}
}

// shorten is /compact: the model sums the conversation up, and goes on with
// the summary in its place. The page keeps everything.
func (t *turn) shorten() error {
	a := t.a
	a.mu.Lock()
	head := a.talk.head
	q := question{model: a.talk.choice.Model, effort: a.talk.choice.Effort, noTools: true, output: 32_000}
	messages := a.talk.messages()
	a.mu.Unlock()
	if head == nil || len(messages) == 0 {
		a.say(protocol.BackgroundEvent{Message: "There is nothing to sum up yet."})
		return nil
	}
	ask, _ := jsonOf(map[string]any{"role": "user", "content": []json.RawMessage{textBlock(shortenPrompt)}})
	q.system, q.tools, q.messages = head.System, head.Tools, append(messages, ask)
	t.setStatus("Summing up the conversation")
	answer, err := a.brain.ask(t.ctx, q, blind{})
	if err != nil {
		return err
	}
	if answer.stop != anthropic.BetaStopReasonEndTurn || strings.TrimSpace(answer.text) == "" {
		return errors.New("the conversation could not be summed up; it stays as it is")
	}
	a.commands().forget()
	a.keep(talkLine{Compact: true},
		talkLine{Item: &item{Role: "user", Blocks: []json.RawMessage{textBlock("<summary>\nThe conversation so far, summed up by you:\n\n" + strings.TrimSpace(answer.text) + "\n</summary>")}}},
		talkLine{Events: protocol.EventList{protocol.TokenCount{InputTokens: answer.output, TotalTokens: answer.output, ContextWindow: a.brain.window(q.model)}, protocol.BackgroundEvent{Message: "The model goes on with a summary of the conversation."}}})
	a.say(protocol.TokenCount{InputTokens: answer.output, TotalTokens: answer.output, ContextWindow: a.brain.window(q.model)})
	a.say(protocol.BackgroundEvent{Message: "The model goes on with a summary of the conversation."})
	return nil
}

// shell runs a command that the person typed after "!". The model hears of it
// with their next message.
func (a *agent) shell(command string) {
	if a.begin(func(t *turn) error {
		t.remark(a.typed(t.ctx, a.voice(), command))
		return nil
	}) {
		return
	}
	ctx, stop := context.WithCancel(context.Background()) // it can last longer than the turn
	id, v := a.nextID("typed"), a.voice()
	a.mu.Lock()
	a.stops[id] = stop
	a.mu.Unlock()
	go func() {
		defer stop()
		remark := a.typed(ctx, v, command)
		a.mu.Lock()
		defer a.mu.Unlock()
		delete(a.stops, id)
		if a.talk == v.talk {
			a.queue = append(a.queue, prompt{remark: remark})
		}
	}()
}

func (a *agent) typed(ctx context.Context, v voice, command string) string {
	a.mu.Lock()
	folder := v.talk.choice.Cwd
	a.mu.Unlock()
	id, line := a.nextID("shell"), []string{"bash", "-c", command}
	v.tell(protocol.ExecCommandBegin{CallID: id, Command: line, Cwd: folder, Source: protocol.SourceUserShell})
	began := time.Now()
	cmd := exec.Command(line[0], line[1:]...)
	cmd.Dir, cmd.Env = folder, cleanEnv()
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true} // away from the keys of the page
	cmd.WaitDelay = time.Second
	out := &pieces{say: func(text string) {
		v.say(protocol.ExecCommandOutputDelta{CallID: id, Stream: "stdout", Chunk: text})
	}}
	cmd.Stdout, cmd.Stderr = out, out
	code := 0
	err := cmd.Start()
	if err == nil {
		kill := func() { _ = syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL) }
		stop := context.AfterFunc(ctx, kill)
		err = cmd.Wait()
		stop()
		kill() // what it left running in the background
	}
	output := cutText(out.String(), 64_000)
	var exit *exec.ExitError
	switch {
	case ctx.Err() != nil:
		code, output = -1, "command aborted by user"
	case errors.As(err, &exit):
		code = exit.ExitCode()
	case err != nil && !errors.Is(err, exec.ErrWaitDelay):
		code, output = 127, output+err.Error()
	}
	took := time.Since(began)
	v.tell(protocol.ExecCommandEnd{CallID: id, Command: line, ExitCode: code, AggregatedOutput: output, DurationMs: took.Milliseconds(), Source: protocol.SourceUserShell})
	return fmt.Sprintf("<user_shell_command>\n<command>\n%s\n</command>\n<result>\nExit code: %d\nDuration: %.1f seconds\nOutput:\n%s\n</result>\n</user_shell_command>", command, code, took.Seconds(), cutText(output, 32_000))
}

// cutText takes the middle out of a long text.
func cutText(text string, most int) string {
	if len(text) <= most {
		return text
	}
	head, tail := text[:most/2], text[len(text)-most/2:]
	return strings.ToValidUTF8(head, "") + fmt.Sprintf("\n… %d characters left out …\n", len(text)-most) + strings.ToValidUTF8(tail, "")
}
