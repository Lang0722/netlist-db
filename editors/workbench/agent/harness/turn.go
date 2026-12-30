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
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"time"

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

	// For a summary, if the conversation gets too long (see room.go)
	words       []json.RawMessage // what the person has said in this turn
	hasAnswered bool              // the model has worked on that already
	hasOld      bool              // there is more in the conversation than these words
	isCramped   bool              // it did not get shorter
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
	a.mu.Lock()
	t.hasOld = len(a.talk.items) > 0
	a.mu.Unlock()
	if !t.hear() {
		return nil
	}
	if err := t.prepare(); err != nil {
		return err
	}
	for {
		answer, err := t.ask()
		if err != nil {
			t.broke(err)
			return err
		}
		if answer.end == isFiltered { // nothing of it goes into the conversation
			a.tell(protocol.Error{Message: "A filter of the server stopped this answer. Another question may get through."})
			t.remark("<note>A filter of the server stopped your answer here, and no tool ran. Do not try the same again: tell the person about it.</note>")
			return nil
		}
		isSilent := answer.text == "" && len(answer.calls) == 0
		if !isSilent {
			a.keep(talkLine{Item: &item{Role: "assistant", Blocks: answer.blocks}})
			t.hasAnswered, t.hasOld = true, true
		}
		if answer.tokens > 0 {
			a.tell(protocol.TokenCount{InputTokens: answer.tokens - answer.output, OutputTokens: answer.output, TotalTokens: answer.tokens, ContextWindow: a.brain.window(a.choice().Model)})
		}
		switch {
		case answer.end == isCut:
			t.skip(answer.calls, "This call did not run: the answer was cut off before its end.")
			a.tell(protocol.Warning{Message: "This answer is cut off: it got as long as the server allows. Say “go on” for the rest."})
		case len(answer.calls) > 0:
			if err := t.work(answer.calls); err != nil {
				return err
			}
			t.hear()
			continue
		case isSilent:
			a.tell(protocol.Warning{Message: "The model answered nothing. Ask again, or choose another one with /model."})
		case callInText.MatchString(answer.text):
			a.tell(protocol.Warning{Message: "The model wanted to use a tool, but the server took that for text: it does not know how this model writes such calls. vLLM and SGLang are told with --tool-call-parser."})
		}
		if !t.hear() {
			return nil
		}
	}
}

// How some models write a tool call. The server should have read it.
var callInText = regexp.MustCompile(`[<:]tool_call>|<function=|<\|tool_call|<｜(tool▁call|DSML)|\[TOOL_CALLS\]`)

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
		for _, text := range a.named(a.folder(), p.skills) {
			blocks = append(blocks, textBlock(text))
		}
		around := len(blocks)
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
		t.words = append(t.words, blocks[around:]...)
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

// instructions are the files AGENTS.md for this folder, the topmost first.
func instructions(folder string) []string {
	var all []string
	for _, at := range slices.Backward(upward(folder)) {
		all = append(all, filepath.Join(at, "AGENTS.md"))
	}
	return all
}

// upward is this folder and those above it, up to the top of its repository. A
// folder that is in no repository is alone.
func upward(folder string) []string {
	var all []string
	for at := folder; ; at = filepath.Dir(at) {
		all = append(all, at)
		if _, err := os.Stat(filepath.Join(at, ".git")); err == nil {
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

// prepare settles what an answer needs: the tools, and a model. A conversation
// begins without a model, too. So it is saved, and can go on when there is one.
func (t *turn) prepare() error {
	a := t.a
	if err := a.servers.ready(t.ctx); err != nil {
		return err
	}
	if a.head() == nil {
		if err := t.open(); err != nil {
			return err
		}
	}
	return t.settle()
}

// open settles at the first message what holds for the whole conversation: the
// system prompt and the tools.
func (t *turn) open() error {
	a := t.a
	var raws []json.RawMessage
	for _, x := range a.toolbox() {
		raws = append(raws, x.raw())
	}
	system := systemPrompt
	if a.bench != nil && a.bench.about != "" {
		system += "\n\n" + strings.TrimSpace(a.bench.about)
	}
	if a.parser != nil {
		system += "\n\n" + strings.TrimSpace(resultsPrompt)
	}
	if more := a.aboutSkills(a.folder()); more != "" {
		system += "\n\n" + more
	}
	a.mu.Lock()
	err := a.talk.begin(system, raws, messageOf(a.talk.events))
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
	box := t.a.toolbox() // (a server can end or change its tools at any time)
	i := slices.IndexFunc(box, func(x *tool) bool { return x.name == c.name })
	if i < 0 {
		return failed("There is no tool %q now.", c.name), nil
	}
	x := box[i]
	if refusal := t.mayUse(x); refusal != "" {
		return wrong(refusal), nil
	}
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
