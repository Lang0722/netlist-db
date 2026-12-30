package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
	"time"

	"agenttui/protocol"
)

// A diary writes down what a viewer sees.
type diary struct {
	blind
	strings.Builder
}

func (d *diary) text(piece string)    { fmt.Fprintf(d, "[%s]", piece) }
func (d *diary) said(whole string)    { fmt.Fprintf(d, "said:%s ", whole) }
func (d *diary) thought(piece string) { fmt.Fprintf(d, "(%s)", piece) }

// lines is a stream with these deltas, and the end that most servers give it.
func lines(deltas ...string) string {
	var out strings.Builder
	for _, d := range deltas {
		fmt.Fprintf(&out, "data: {\"choices\":[{\"index\":0,\"delta\":{%s},\"finish_reason\":null}]}\n\n", d)
	}
	return out.String() + "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n"
}

// Servers do not agree on how an answer comes. Whatever it looks like on the
// way, the same is seen of it, and the same goes into the conversation.
func TestReadingAnswers(t *testing.T) {
	t.Parallel()
	const thought = `{"type":"thinking","thinking":`
	text := func(s string) string { return string(textBlock(s)) }
	call := func(id, name, input string) string {
		return `{"type":"tool_use","id":"` + id + `","name":"` + name + `","input":` + input + `}`
	}
	for name, c := range map[string]struct {
		stream string
		seen   string
		blocks []string
	}{
		"thoughts beside the text": {
			lines(`"role":"assistant","content":null`, `"reasoning_content":"Hm"`, `"content":"Yes"`, `"content":"."`),
			"(Hm)[Yes][.]said:Yes. ", []string{thought + `"Hm","as":"reasoning_content"}`, text("Yes.")}},
		"thoughts under two names": {
			lines(`"reasoning":"Hm","reasoning_content":"Hm"`, `"content":"Yes."`),
			"(Hm)[Yes.]said:Yes. ", []string{thought + `"Hm","as":"reasoning_content"}`, text("Yes.")}},
		"thoughts under the newer name": {
			lines(`"reasoning":"Hm"`, `"content":"Yes."`),
			"(Hm)[Yes.]said:Yes. ", []string{thought + `"Hm","as":"reasoning"}`, text("Yes.")}},
		"thoughts in the text": {
			lines(`"content":"\n<thi"`, `"content":"nk>\nHm </thi"`, `"content":"s> no</think"`, `"content":">\n\nYes"`, `"content":"."`),
			"(\nHm )(</this> no)[Yes][.]said:Yes. ", []string{thought + `"\n<think>\nHm </this> no</think>\n\n","as":"content"}`, text("Yes.")}},
		"thoughts whose beginning is not there": {
			lines(`"content":"Hm"`, `"content":"</think>\n\nYes."`),
			"[Hm][</think>\n\nYes.]said:Yes. ", []string{thought + `"Hm</think>\n\n","as":"content"}`, text("Yes.")}},
		"thoughts that never end": {
			lines(`"content":"<think>Hm"`), "(Hm)", []string{thought + `"<think>Hm","as":"content"}`}},
		"a text that looks like a mark at first": {
			lines(`"content":"<"`, `"content":"b> is a net"`), "[<b> is a net]said:<b> is a net ", []string{text("<b> is a net")}},
		"a text in a list": {
			lines(`"content":[{"type":"text","text":"Yes"},{"type":"text","text":"."}]`), "[Yes.]said:Yes. ", []string{text("Yes.")}},
		"two calls": {
			lines(`"content":"I look."`,
				`"tool_calls":[{"index":0,"id":"a","type":"function","function":{"name":"x","arguments":""}}]`,
				`"tool_calls":[{"index":0,"id":null,"function":{"name":null,"arguments":"{\"n\""}}]`,
				`"tool_calls":[{"index":0,"function":{"arguments":":1}"}},{"index":1,"id":"b","function":{"name":"y","arguments":"{}"}}]`),
			"[I look.]said:I look. ", []string{text("I look."), call("a", "x", `{"n":1}`), call("b", "y", `{}`)}},
		"calls that all have the same number": {
			lines(`"tool_calls":[{"index":0,"id":"a","function":{"name":"x","arguments":"{\"n\":1}"}}]`, `"tool_calls":[{"index":0,"id":"b","function":{"name":"x","arguments":"{\"n\":2}"}}]`),
			"", []string{call("a", "x", `{"n":1}`), call("b", "x", `{"n":2}`)}},
		"a new id for each piece": {
			lines(`"tool_calls":[{"index":0,"id":"a","function":{"name":"x","arguments":"{\"n\""}}]`, `"tool_calls":[{"index":0,"id":"b","function":{"arguments":":1}"}}]`),
			"", []string{call("a", "x", `{"n":1}`)}},
		"calls without a number, and with objects": {
			lines(`"tool_calls":[{"id":"a","function":{"name":"x","arguments":{"n":1}}},{"id":"b","function":{"name":"y","arguments":null}}]`),
			"", []string{call("a", "x", `{"n":1}`), call("b", "y", `{}`)}},
		"no stream": {
			"{\n\"choices\":[{\"message\":{\"role\":\"assistant\",\"reasoning_content\":\"Hm\",\n\"content\":\"Yes.\"},\"finish_reason\":\"stop\"}]}\n",
			"(Hm)[Yes.]said:Yes. ", []string{thought + `"Hm","as":"reasoning_content"}`, text("Yes.")}},
		"no last word": {
			strings.Replace(lines(`"content":"Yes."`), "data: [DONE]", "", 1), "[Yes.]said:Yes. ", []string{text("Yes.")}},
		"signs of life": {
			": ping\n\nevent: message\n" + strings.ReplaceAll(lines(`"content":"Yes."`), "data: ", "data:"), "[Yes.]said:Yes. ", []string{text("Yes.")}},
	} {
		var d diary
		in := newIncoming(&d, "")
		if err := in.read(strings.NewReader(c.stream), func() {}); err != nil {
			t.Errorf("%s: %v", name, err)
			continue
		}
		a, err := in.answer()
		if err != nil {
			t.Errorf("%s: %v", name, err)
			continue
		}
		if d.String() != c.seen {
			t.Errorf("%s: the person sees %q, not %q", name, d.String(), c.seen)
		}
		var blocks []string
		for _, raw := range a.blocks {
			blocks = append(blocks, string(raw))
		}
		if got, want := strings.Join(blocks, "\n"), strings.Join(c.blocks, "\n"); got != want {
			t.Errorf("%s: the conversation gets\n%s\nnot\n%s", name, got, want)
		}
	}

	for name, c := range map[string]struct{ stream, want string }{
		"it breaks off":            {"data: {\"choices\":[{\"delta\":{\"content\":\"Ye\"}}]}\n\n", errShort.Error()},
		"an error on the way":      {"data: {\"error\":{\"message\":\"no memory\",\"code\":400}}\n\ndata: [DONE]\n\n", "no memory"},
		"an error in another form": {"data: {\"object\":\"error\",\"message\":\"no memory\",\"code\":400}\n\n", "no memory"},
		"a web page":               {"<!doctype html>\n<html>", errNoAPI.Error()},
		"no JSON":                  {"data: oops\n\n", "the server sent something that is not JSON: oops"},
	} {
		if err := newIncoming(blind{}, "").read(strings.NewReader(c.stream), func() {}); err == nil || err.Error() != c.want {
			t.Errorf("%s: %v", name, err)
		}
	}

	// Some servers count in every piece. And what comes after the end does not change why it ended.
	in := newIncoming(blind{}, "")
	stream := `data: {"choices":[{"delta":{"content":"Yes"}}],"usage":{"prompt_tokens":10,"completion_tokens":1}}` + "\n\n" +
		`data: {"choices":[{"delta":{"content":" an"},"finish_reason":"length"}],"usage":{"prompt_tokens":10,"completion_tokens":2}}` + "\n\n" +
		`data: {"choices":[{"delta":{},"finish_reason":null}]}` + "\n\ndata: [DONE]\n\n"
	if err := in.read(strings.NewReader(stream), func() {}); err != nil {
		t.Fatal(err)
	}
	if a, err := in.answer(); err != nil || a.tokens != 12 || a.output != 2 || a.end != isCut {
		t.Errorf("%+v, %v", a, err)
	}
	in = newIncoming(blind{}, "")
	_ = in.read(strings.NewReader(strings.Replace(lines(`"content":"Ye"`), `"stop"`, `"abort"`, 1)), func() {})
	if _, err := in.answer(); err == nil || !passes(err) {
		t.Errorf("an answer that the server gave up: %v", err)
	}

	// A call without a name of its own, and one with the name of another, get one: the results have to find them.
	in = newIncoming(blind{}, "")
	if err := in.read(strings.NewReader(lines(`"tool_calls":[{"index":0,"function":{"name":"x"}},{"index":1,"id":"a","function":{"name":"x"}},{"index":2,"id":"a","function":{"name":"x"}}]`)), func() {}); err != nil {
		t.Fatal(err)
	}
	a, _ := in.answer()
	if len(a.calls) != 3 || a.calls[0].id == "" || a.calls[1].id != "a" || a.calls[2].id == "a" || a.calls[0].id == a.calls[2].id {
		t.Errorf("the calls are %+v", a.calls)
	}
}

// Completion does not wait for what comes after the text that it wants.
func TestReadingUntil(t *testing.T) {
	t.Parallel()
	in := newIncoming(blind{}, "</insert>")
	stream := lines(`"content":"<think>an <insert></insert></think>"`, `"content":"<insert>b c</ins"`, `"content":"ert> I chose"`, `"content":" b because"`)
	if err := in.read(strings.NewReader(stream), func() {}); err != nil {
		t.Fatal(err)
	}
	if a, _ := in.answer(); a.text != "<insert>b c</insert> I chose" {
		t.Errorf("it reads %q", a.text)
	}
}

func TestQuestions(t *testing.T) {
	t.Parallel()
	raws := func(blocks ...string) []json.RawMessage {
		var out []json.RawMessage
		for _, one := range blocks {
			out = append(out, json.RawMessage(one))
		}
		return out
	}
	const image = `{"type":"image","source":{"type":"base64","media_type":"image/png","data":"AAAA"}}`
	call := `{"type":"tool_use","id":"a","name":"x","input":{"n":1}}`
	calls := `"tool_calls":[{"id":"a","type":"function","function":{"name":"x","arguments":"{\"n\":1}"}}]`
	thoughts := func(as string) string { return `{"type":"thinking","thinking":"Hm","as":"` + as + `"}` }
	for _, c := range []struct {
		about string
		one   item
		can   traits
		want  string
	}{
		{"thoughts go back as they came", item{"assistant", raws(thoughts("reasoning"), call)}, traits{}, `{"role":"assistant","content":null,"reasoning":"Hm",` + calls + `}`},
		{"also those in the text", item{"assistant", raws(`{"type":"thinking","thinking":"<think>Hm</think>\n\n","as":"content"}`, `{"type":"text","text":"Yes."}`)}, traits{}, `{"role":"assistant","content":"<think>Hm</think>\n\nYes."}`},
		{"those of another API do not", item{"assistant", raws(`{"type":"thinking","thinking":"Hm","signature":"x"}`, `{"type":"text","text":"Yes."}`)}, traits{}, `{"role":"assistant","content":"Yes."}`},
		{"a server that wants none", item{"assistant", raws(thoughts("reasoning"), call)}, traits{noThoughts: true}, `{"role":"assistant","content":null,` + calls + `}`},
		{"a server that wants them for each answer", item{"assistant", raws(call)}, traits{allThoughts: true}, `{"role":"assistant","content":null,"reasoning_content":" ",` + calls + `}`},
		{"thoughts alone are no answer", item{"assistant", raws(thoughts("reasoning"))}, traits{}, ``},
		{"results, and what was said since", item{"user", raws(string(resultBlock("a", raws(`{"type":"text","text":"1"}`, `{"type":"text","text":"2"}`), false)), string(resultBlock("b", raws(`{"type":"text","text":"no"}`), true)), `{"type":"text","text":"And?"}`)}, traits{},
			`{"role":"tool","content":"1\n2","tool_call_id":"a"} {"role":"tool","content":"Error: no","tool_call_id":"b"} {"role":"user","content":"And?"}`},
		{"a picture", item{"user", raws(image, `{"type":"text","text":"This?"}`)}, traits{}, `{"role":"user","content":[{"type":"image_url","image_url":{"url":"data:image/png;base64,AAAA"}},{"type":"text","text":"This?"}]}`},
		{"a picture that a tool returned", item{"user", raws(string(resultBlock("a", raws(image), false)))}, traits{},
			`{"role":"tool","content":"(a picture: it comes after the results)","tool_call_id":"a"} {"role":"user","content":[{"type":"text","text":"The picture that the call a returned:"},{"type":"image_url","image_url":{"url":"data:image/png;base64,AAAA"}}]}`},
		{"a picture for a model that sees none", item{"user", raws(image)}, traits{noPictures: true}, `{"role":"user","content":"(Here is a picture, but you cannot see pictures.)"}`},
	} {
		var got []string
		for _, m := range requestOf(question{messages: []item{c.one}}, c.can).Messages {
			raw, _ := jsonOf(m)
			got = append(got, string(raw))
		}
		if text := strings.Join(got, " "); text != c.want {
			t.Errorf("%s:\n%s\nnot\n%s", c.about, text, c.want)
		}
	}
}

// A refusal teaches something if it speaks of a part of the question that is
// not needed. An accident of the server (5xx) teaches nothing.
func TestLearning(t *testing.T) {
	t.Parallel()
	with := func(block string) question {
		return question{messages: []item{{"user", []json.RawMessage{json.RawMessage(block)}}}}
	}
	thoughts, picture := with(`{"type":"thinking","thinking":"Hm","as":"reasoning"}`), with(`{"type":"image"}`)
	for _, c := range []struct {
		q       question
		status  int
		text    string
		isAgain bool
		want    traits
	}{
		{question{}, 400, "Unknown parameter: 'stream_options'.", true, traits{noUsage: true}},
		{question{}, 500, "Unknown parameter: 'stream_options'.", false, traits{}},
		{question{noTools: true}, 422, "tool_choice: Input should be 'auto'", true, traits{noChoice: true}},
		{question{}, 422, "tool_choice: Input should be 'auto'", false, traits{}},
		{question{isQuick: true}, 400, "reasoning_effort='none' is not supported", true, traits{quick: 1}},
		{question{}, 400, "reasoning_effort='none' is not supported", false, traits{}},
		{thoughts, 400, "reasoning_effort='none' is not supported", false, traits{}},
		{thoughts, 422, "messages.2.reasoning: Extra inputs are not permitted", true, traits{noThoughts: true}},
		{question{}, 400, "The reasoning_content in the thinking mode must be passed back to the API.", true, traits{allThoughts: true}},
		{picture, 400, "This is not a multimodal model", true, traits{noPictures: true}},
		{picture, 503, "The image service is down", false, traits{}},
		{question{}, 400, "This is not a multimodal model", false, traits{}},
		{question{}, 400, "This model's maximum context length is 8192 tokens.", false, traits{window: 8192}},
	} {
		b := newBrain(settings{})
		if isAgain := b.adapts(c.q, &serverError{status: c.status, text: c.text}); isAgain != c.isAgain || b.traits("") != c.want {
			t.Errorf("%d %s: asked again: %v, known then: %+v", c.status, c.text, isAgain, b.traits(""))
		}
	}
}

// What a server does not know is left out from then on.
func TestWhatAServerDoesNotKnow(t *testing.T) {
	t.Parallel()
	picture := filepath.Join(t.TempDir(), "a.png")
	write(t, picture, "\x89PNG\r\n\x1a\n and more")
	p := newPage(t, nil,
		replied{parts: []part{says("Zero.")}, inside: `{"error":{"message":"Unknown parameter: 'stream_options'.","code":400}}`},
		replied{status: 400, error: "At most 0 image(s) may be provided in one prompt."},
		replied{parts: []part{thinks("Hm"), says("One.")}},
		replied{status: 400, error: "property 'reasoning_content' is unsupported"},
		replied{parts: []part{says("Two.")}},
		replied{status: 400, error: "The `reasoning_content` in the thinking mode must be passed back to the API."})
	p.do(protocol.UserInput{Text: "This?", Images: []string{picture}})
	next[protocol.TaskComplete](p)
	if said := all[protocol.AgentMessage](p); len(said) != 2 || said[0].Message != "Zero. …" {
		t.Errorf("the page shows %+v", said)
	}
	p.says("And this?")
	next[protocol.TaskComplete](p)
	q := p.model.questions()
	has(t, string(q[0].raw), "stream_options", "image_url")
	has(t, string(q[1].raw), "image_url")
	has(t, string(q[2].raw), "you cannot see pictures")
	has(t, string(q[3].raw), "reasoning_content")
	for i, one := range q[1:] {
		if strings.Contains(string(one.raw), "stream_options") {
			t.Errorf("question %d has it again", i+1)
		}
	}
	if strings.Contains(string(q[4].raw), "reasoning_content") {
		t.Error("the thoughts go back again")
	}
	p.says("Hm?") // (what is refused both ways ends with an error, not in a circle)
	has(t, next[protocol.Error](p).Message, "must be passed back")
	next[protocol.TaskComplete](p)

	// A quick answer: the least effort that the server takes
	model := newStandIn(t, replied{status: 400, error: "reasoning_effort='none' is not supported by Harmony."}, replied{parts: []part{says("<insert>a</insert>")}}, replied{parts: []part{says("<insert>b</insert>")}})
	b := newBrain(settings{BaseURL: model.URL})
	for range 2 {
		if _, err := b.fill(context.Background(), settings{}, spot{Before: "x1 "}); err != nil {
			t.Error(err)
		}
	}
	got := ""
	for _, one := range model.questions() {
		got += one.Effort + " "
	}
	if got != "none low low " {
		t.Errorf("the efforts are %s", got)
	}

	// But one that the person has chosen stays: they hear of it.
	p = newPage(t, func(set *settings) { set.Effort = "xhigh" }, replied{status: 400, error: "reasoning_effort: Input should be 'low', 'medium' or 'high'"})
	p.says("Hi")
	has(t, next[protocol.Error](p).Message, "The server does not know this effort: ", "/model", "“Agent: Effort”")
	next[protocol.TaskComplete](p)
}

// A conversation that comes near to the window of its model is summed up, also
// in the middle of a turn. What the person asked for stays as they said it.
func TestRoom(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil,
		replied{parts: []part{says("One.")}},
		replied{parts: []part{uses("t1", "exec_command", `{"cmd":"sleep 60","yield_time_ms":250}`)}, size: 79_000},
		replied{parts: []part{uses("t2", "list_files", `{}`)}, size: 81_000},
		replied{parts: []part{says("They look at a bandgap.")}},
		replied{parts: []part{says("Three.")}})
	p.says("first message")
	next[protocol.TaskComplete](p)
	p.says("second message")
	p.do(protocol.ExecApproval{CallID: next[protocol.ExecApprovalRequest](p).CallID, Decision: protocol.DecisionApproved})
	next[protocol.TaskComplete](p)
	if said := all[protocol.BackgroundEvent](p); len(said) != 1 || !strings.Contains(said[0].Message, "summed up") {
		t.Errorf("the person hears %+v", said)
	}
	if n := all[protocol.TokenCount](p); len(n) != 3 || n[1].TotalTokens < 500 || n[1].TotalTokens > 10_000 {
		t.Errorf("the page counts %+v", n)
	}
	q := p.model.questions()
	has(t, string(q[3].Messages[len(q[3].Messages)-1]), "Write a summary of this conversation")
	if q[3].Choice != "none" || !same(q[3].Messages[:len(q[2].Messages)], q[2].Messages) {
		t.Error("the summary does not begin with the conversation as it was")
	}
	if len(q[4].Messages) != 1 || strings.Contains(string(q[4].raw), "first message") {
		t.Fatalf("it goes on with %s", q[4].Messages)
	}
	has(t, q[4].news(), "<summary>", "They look at a bandgap.", "Folder: ", "second message", "You have begun to work on this already", ": running")

	// Opened again, it goes on from the summary.
	p.model.then(replied{parts: []part{says("Four.")}})
	p.do(protocol.ResumeSession{ID: p.a.voice().id})
	next[protocol.SessionConfigured](p)
	p.says("third message")
	next[protocol.TaskComplete](p)
	if again := p.model.questions()[5]; !same(again.Messages[:1], q[4].Messages) || len(again.Messages) != 3 {
		t.Errorf("opened again, it goes on with %s", again.Messages)
	}
}

// What came since the server has counted last is counted here.
func TestCounting(t *testing.T) {
	t.Parallel()
	long := strings.Repeat("r1 a b 1k\n", 3000) // about 10,000 tokens
	p := newPage(t, nil,
		replied{parts: []part{says("One.")}, size: 72_000},
		replied{parts: []part{uses("t1", "read_file", `{"path":"a.sp"}`)}, size: 72_500},
		replied{parts: []part{says("A long file.")}},
		replied{parts: []part{says("Two.")}})
	write(t, filepath.Join(p.set.Cwd, "a.sp"), long)
	p.says("first message " + long)
	next[protocol.TaskComplete](p)
	p.says("second message")
	next[protocol.TaskComplete](p)
	if q := p.model.questions(); len(q) != 4 || q[2].Choice != "none" || !strings.Contains(q[3].news(), "A long file.") {
		t.Errorf("%d questions, and the third one asks for %q", len(q), q[2].news())
	}

	// If it cannot be summed up, it goes on as it is, and does not try at every step.
	p = newPage(t, nil,
		replied{parts: []part{uses("t1", "list_files", `{}`)}, size: 85_000},
		replied{status: 400},
		replied{parts: []part{uses("t2", "list_files", `{}`)}, size: 86_000},
		replied{parts: []part{says("Done.")}})
	p.says("first message")
	if last := next[protocol.TaskComplete](p).LastAgentMessage; last != "Done." {
		t.Errorf("the turn ends with %q", last)
	}

	// The first message has nothing before it that could be summed up.
	p = newPage(t, nil, replied{parts: []part{says("Long.")}})
	p.says(strings.Repeat(long, 10))
	if last := next[protocol.TaskComplete](p).LastAgentMessage; last != "Long." {
		t.Errorf("the turn ends with %q", last)
	}
}

// Where nobody has said how large the window is, the server's refusal says it.
// The conversation as it is does not fit then: it is summed up as a text, which
// is cut until the server takes it.
func TestTooLong(t *testing.T) {
	t.Parallel()
	const refusal = "This model's maximum context length is 20,000 tokens. However, your prompt contains at least 20,001 input tokens."
	p := newPage(t, func(set *settings) { set.Model = "other-model" },
		replied{parts: []part{says("One.")}},
		replied{status: 400, error: refusal},
		replied{status: 400, error: refusal},
		replied{parts: []part{says("They pasted a netlist.")}},
		replied{parts: []part{says("Two.")}})
	p.says("first message " + strings.Repeat("r1 a b 1k\n", 10_000))
	next[protocol.TaskComplete](p)
	p.says("second message")
	next[protocol.TaskComplete](p)
	q := p.model.questions()
	if len(q) != 5 {
		t.Fatalf("%d questions", len(q))
	}
	for i, most := range map[int]int{2: 40_000, 3: 20_000} {
		text := string(q[i].Messages[0])
		has(t, text, "<conversation>", "User: ", "first message", "Assistant: One.", "second message", "characters left out", "Write a summary")
		if len(text) > most*5/4+2000 || len(q[i].Tools) != 0 || q[i].Choice != "" {
			t.Errorf("the text for number %d has %d characters, with %d tools and the choice %q", i, len(text), len(q[i].Tools), q[i].Choice)
		}
	}
	has(t, q[4].news(), "They pasted a netlist.", "second message")
	if window := p.a.brain.window("other-model"); window != 20_000 {
		t.Errorf("the window is %d", window)
	}

	// If it does not fit even then, that is the end of it.
	p.model.then(replied{status: 400, error: refusal}, replied{parts: []part{says("Still long.")}}, replied{status: 400, error: refusal})
	p.says("third message")
	has(t, next[protocol.Error](p).Message, "This is more than the server takes at once: ")
	next[protocol.TaskComplete](p)

	// With nothing before it there is nothing to sum up.
	p = newPage(t, nil, replied{status: 413}, replied{status: 413}, replied{parts: []part{says("It was long.")}}, replied{parts: []part{says("Yes.")}})
	p.says("too long a message")
	has(t, next[protocol.Error](p).Message, "This is more than the server takes at once: ")
	next[protocol.TaskComplete](p)
	p.says("Hi")
	next[protocol.TaskComplete](p)
	if said := all[protocol.Error](p); len(said) != 0 {
		t.Errorf("a message that was too long is in the way of the next one: %+v", said)
	}
}

// Half of a character is no text: servers, and the parser of results, end at it
// or never answer. So it does not get into the conversation.
func TestHalfOfACharacter(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil)
	got := use(t, p, "search", `{"pattern":"a\ud83d", "names":"\uDE00\ud83d\ude00","ignore_case":true}`, "read_file", `{"path":"ldo \\udead.sp","first":12345678901234567}`)
	has(t, got[0], "Nothing fits.")
	q := p.model.questions()[1]
	has(t, string(q.raw), `{\"ignore_case\":true,\"names\":\"�😀\",\"pattern\":\"a�\"}`, `ldo \\\\udead.sp`, `12345678901234567`)
}

// The model writes nothing, or a call that its server does not understand.
func TestOddAnswers(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{thinks("Hm")}}, replied{parts: []part{says("<tool_call>\n{\"name\": \"list_files\"}\n</tool_call>")}})
	p.says("Hi")
	has(t, next[protocol.Warning](p).Message, "The model answered nothing")
	next[protocol.TaskComplete](p)
	p.says("Look")
	has(t, next[protocol.Warning](p).Message, "--tool-call-parser")
	next[protocol.TaskComplete](p)
	if q := p.model.questions()[1]; len(q.Messages) != 1 {
		t.Errorf("an empty answer is in the conversation: %s", q.Messages)
	}
}

func TestWhichModel(t *testing.T) {
	t.Parallel()
	open := func(change func(*settings, *standIn), answers ...replied) (*page, protocol.SessionConfigured) {
		model := newStandIn(t, answers...)
		set := testSettings(t, model)
		change(&set, model)
		p := startPage(t, model, set)
		return p, next[protocol.SessionConfigured](p)
	}
	hears := func(p *page, parts ...string) {
		t.Helper()
		has(t, next[protocol.Warning](p).Message, parts...)
	}

	// The one of the settings, whether the server names it or not, or has no list at all
	for _, models := range []string{"", twoModels} {
		p, c := open(func(set *settings, model *standIn) { set.Model = "a-model"; model.models = models }, replied{parts: []part{says("Yes.")}})
		if c.Model != "a-model" || c.ReasoningEffort != asServer || len(c.InitialMessages) != 0 {
			t.Errorf("the page shows %s %s, and says %+v", c.Model, c.ReasoningEffort, c.InitialMessages)
		}
		p.says("Hi")
		next[protocol.TaskComplete](p)
		if said := all[protocol.Warning](p); len(said) != 0 || p.model.questions()[0].Model != "a-model" {
			t.Errorf("%s is asked, and the page hears %+v", p.model.questions()[0].Model, said)
		}
		// A conversation that has a model keeps it, if nobody says that it is gone.
		if models == "" {
			set := p.set
			set.Model = "b-model"
			q := startPage(t, p.model, set)
			next[protocol.SessionConfigured](q)
			q.do(protocol.ResumeSession{ID: p.a.voice().id})
			next[protocol.SessionConfigured](q)
			p.model.then(replied{parts: []part{says("Yes.")}})
			q.says("Hi")
			next[protocol.TaskComplete](q)
			if asked := p.model.questions()[1].Model; asked != "a-model" {
				t.Errorf("it goes on with %s", asked)
			}
		}
	}
	// Else the first one that the server names
	p, c := open(func(*settings, *standIn) {}, replied{parts: []part{says("Yes.")}})
	if c.Model != "big-model" {
		t.Errorf("the page shows %s", c.Model)
	}
	p.says("Hi")
	next[protocol.TaskComplete](p)
	if q := p.model.questions()[0]; q.Model != "big-model" || q.Effort != "" {
		t.Errorf("%s is asked, with effort %q", q.Model, q.Effort)
	}

	// The conversation goes on elsewhere, where this model is not there.
	set := p.set
	model := newStandIn(t, replied{parts: []part{says("Yes.")}})
	model.models = `[{"id":"new-model","context_length":5000}]`
	set.BaseURL = model.URL
	q := startPage(t, model, set)
	next[protocol.SessionConfigured](q)
	q.do(protocol.ResumeSession{ID: p.a.voice().id})
	c = next[protocol.SessionConfigured](q)
	if last, _ := c.InitialMessages[len(c.InitialMessages)-1].(protocol.BackgroundEvent); c.Model != "new-model" || !strings.HasPrefix(last.Message, "The model big-model is not there any more: new-model goes on") {
		t.Errorf("the page shows %s, and says %+v", c.Model, last)
	}
	q.says("Hi")
	if window := next[protocol.TaskStarted](q).ContextWindow; window != 5000 {
		t.Errorf("its window is %d", window)
	}
	next[protocol.TaskComplete](q)

	// A server that needs long is not waited for. The first question settles it.
	p, c = open(func(_ *settings, model *standIn) { model.slow = 2500 * time.Millisecond }, replied{parts: []part{says("Yes.")}})
	if c.Model != "" {
		t.Errorf("the page shows %s", c.Model)
	}
	p.says("Hi")
	if u := next[protocol.SessionUpdated](p); u.Model != "big-model" {
		t.Errorf("then it shows %s", u.Model)
	}
	next[protocol.TaskComplete](p)

	// What is missing is said before the person writes anything.
	p, _ = open(func(set *settings, _ *standIn) { set.BaseURL = "" })
	hears(p, "The agent does not know yet where its model is.", "“Agent: Connect a Model”")
	p.says("Hi")
	has(t, next[protocol.Error](p).Message, "“Agent: Connect a Model”")
	next[protocol.TaskComplete](p)

	// What they have written all the same is there when there is a model.
	set = p.set
	model = newStandIn(t, replied{parts: []part{says("Yes?")}})
	set.BaseURL = model.URL
	q = startPage(t, model, set)
	next[protocol.SessionConfigured](q)
	q.do(protocol.ResumeSession{ID: p.a.voice().id})
	if c := next[protocol.SessionConfigured](q); c.Model != "big-model" || messageOf(c.InitialMessages) != "Hi" {
		t.Errorf("the page shows %s, and %+v", c.Model, c.InitialMessages)
	}
	q.says("Are you there now?")
	next[protocol.TaskComplete](q)
	has(t, string(model.questions()[0].raw), `"content":"`, "Hi", "Are you there now?")
	p, _ = open(func(set *settings, _ *standIn) { set.BaseURL = "http://127.0.0.1:1"; set.Model = "a-model" })
	hears(p, "127.0.0.1:1 cannot be reached: ", "“Agent: Base Url”")
	p, _ = open(func(_ *settings, model *standIn) { model.models = `{"data":[]}` })
	hears(p, "The server does not tell which models it has.", "“Agent: Model”")

	// With the name of one, there is nothing to choose.
	p, _ = open(func(*settings, *standIn) {})
	p.do(protocol.SlashCommand{Name: "model", Args: " other-model "})
	if u := next[protocol.SessionUpdated](p); u.Model != "other-model" || u.ReasoningEffort != asServer {
		t.Errorf("taken: %+v", u)
	}
	p.do(protocol.SlashCommand{Name: "model", Args: "third-model"})
	has(t, next[protocol.Error](p).Message, "The server has no model third-model.")
	if now := p.a.choice().Model; now != "other-model" {
		t.Errorf("%s answers now", now)
	}

	// Without a list there is still the effort to choose.
	p, _ = open(func(set *settings, model *standIn) { set.Model = "a-model"; model.models = "" })
	p.do(protocol.SlashCommand{Name: "model"})
	menu := next[protocol.SelectionRequest](p)
	if len(menu.Items) != 1 || menu.Items[0].Name != "a-model" {
		t.Errorf("the menu is %+v", menu)
	}
	p.do(protocol.SelectionResponse{ID: menu.ID, Index: 0})
	menu = next[protocol.SelectionRequest](p)
	p.do(protocol.SelectionResponse{ID: menu.ID, Index: 3})
	if u := next[protocol.SessionUpdated](p); u.Model != "a-model" || u.ReasoningEffort != "low" {
		t.Errorf("chosen: %+v", u)
	}
}

// The plugin asks with a command of its own whether a server is there.
func TestModels(t *testing.T) {
	t.Parallel()
	ask := func(address, key string) string {
		cmd := exec.Command(os.Args[0], "models")
		cmd.Env = append(os.Environ(), "AS_CIRCUIT_AGENT=1", "OPENAI_BASE_URL="+address, "OPENAI_API_KEY="+key)
		out, err := cmd.Output()
		if err != nil {
			t.Error(err)
		}
		return strings.TrimSpace(string(out))
	}
	model := newStandIn(t)
	if got, want := ask(model.URL+"/v1/chat/completions", ""), `{"address":"`+model.URL+`/v1","models":["big-model","other-model"]}`; got != want {
		t.Errorf("%s\nnot\n%s", got, want)
	}
	door := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("Authorization") != "Bearer right" {
			http.Error(w, `{"error":"Unauthorized"}`, http.StatusUnauthorized)
			return
		}
		fmt.Fprint(w, `{"data":[{"id":"m"}]}`)
	}))
	defer door.Close()
	has(t, ask(door.URL, ""), `"models":[]`, `"error":"The server wants a key: Unauthorized.`, `"wantsKey":true`)
	has(t, ask(door.URL, "wrong"), `"error":"The server does not accept the key: Unauthorized.`, `"wantsKey":true`)
	has(t, ask(door.URL, "right"), `"models":["m"]}`)
	has(t, ask("", ""), `"address":""`, "does not know yet where its model is")
}

func TestAddresses(t *testing.T) {
	t.Parallel()
	for text, want := range map[string]string{
		"":                                 "",
		"http://server:8000/v1":            "http://server:8000/v1",
		"http://server:8000/v1/":           "http://server:8000/v1",
		" http://server:8000 ":             "http://server:8000/v1",
		"server:8000":                      "http://server:8000/v1",
		"server":                           "http://server/v1",
		"10.1.2.3:8000/v1":                 "http://10.1.2.3:8000/v1",
		"api.example.com":                  "https://api.example.com/v1",
		"https://api.example.com/api/v3":   "https://api.example.com/api/v3",
		"https://x.y/v1/chat/completions":  "https://x.y/v1",
		"https://x.y/v1/chat/completions/": "https://x.y/v1",
		"https://x.y/api/v1/models":        "https://x.y/api/v1",
		"https://x.y/models":               "https://x.y/models", // (some have this in their address)
	} {
		if got := addressOf(text); got != want {
			t.Errorf("%q becomes %q, not %q", text, got, want)
		}
	}
}

// Each kind of server says in its own way what went wrong.
func TestRefusals(t *testing.T) {
	t.Parallel()
	for _, c := range []struct {
		status    int
		body      string
		isTooLong bool
		window    int64
		says      string // the beginning of what the person hears
	}{
		// too long: vLLM, its older form, SGLang, llama.cpp, OpenAI, a gateway's limit in bytes
		{400, `{"error":{"message":"This model's maximum context length is 8192 tokens. However, your prompt contains 9000 input tokens, which exceeds this limit.","type":"BadRequestError","param":"input_tokens","code":400}}`, true, 8192, "This is more than the server takes at once: This model's"},
		{400, `{"object":"error","message":"Input length (9000) exceeds model's maximum context length (8192).","type":"BadRequestError","code":400}`, true, 8192, "This is more"},
		{400, `{"object":"error","message":"Requested token count exceeds the model's maximum context length of 32768 tokens. You requested 40000 tokens","code":400}`, true, 32768, "This is more"},
		{400, `{"error":{"code":400,"message":"the request exceeds the available context size, try increasing it","type":"exceed_context_size_error"}}`, true, 0, "This is more"},
		{400, `{"error":{"message":"Your input is too much.","type":"invalid_request_error","param":"messages","code":"context_length_exceeded"}}`, true, 0, "This is more"},
		{413, `<html><body>Request Entity Too Large</body></html>`, true, 0, "This is more than the server takes at once: Request Entity Too Large."},
		{413, `{"message":"The limit is 1048576 bytes"}`, true, 0, "This is more than the server takes at once: The limit"},
		{500, `{"error":{"code":500,"message":"the request exceeds the available context size"}}`, true, 0, "This is more"},
		// anything else
		{400, `{"detail":[{"type":"missing","loc":["body","messages",0,"content"],"msg":"Field required"},{"msg":"More"}]}`, false, 0, "body.messages.0.content: Field required; More."},
		{400, `{"error":{"message":"\"auto\" tool choice requires --enable-auto-tool-choice and --tool-call-parser to be set","type":"BadRequestError","code":400}}`, false, 0, "The server does not let its model use tools"},
		{400, `{"error":{"message":"registry.ollama.ai/library/x does not support tools","type":"api_error"}}`, false, 0, "This model cannot use tools"},
		{404, `{"error":{"message":"The model x does not exist.","type":"NotFoundError","code":404}}`, false, 0, "The server does not have this model: The model x does not exist. Choose"},
		{404, `404 page not found`, false, 0, "There is no model at http://server/v1/chat/completions. Look"},
		{403, `{"message":"no access"}`, false, 0, "The server wants a key: no access. Set it"},
		{429, `{"error":{"message":"Slow down","type":"rate_limit"}}`, false, 0, "The server takes no more questions now: Slow down."},
		{502, `<html>Bad Gateway</html>`, false, 0, "The server has a problem: Bad Gateway."},
		{301, ``, false, 0, "The server has moved to https://other/v1. "},
	} {
		request, _ := http.NewRequest(http.MethodPost, "http://server/v1/chat/completions", nil)
		err := refusalOf(&http.Response{StatusCode: c.status, Request: request, Header: http.Header{"Location": {"https://other/v1/chat/completions"}}}, []byte(c.body), false)
		if isTooLong(err) != c.isTooLong || windowIn(err) != c.window {
			t.Errorf("%s: too long is %v, and the window %d", c.body, isTooLong(err), windowIn(err))
		}
		if got := inWords(err); !strings.HasPrefix(got, c.says) {
			t.Errorf("%s:\n%s\nnot\n%s", c.body, got, c.says)
		}
		if want := c.status == 429 || c.status == 502; passes(err) != want {
			t.Errorf("%s: it passes: %v", c.body, !want)
		}
	}
	for _, c := range []struct {
		err    error
		passes bool
	}{
		{errQuiet, true}, {errShort, true}, {errors.New("read: connection reset by peer"), true},
		{errNoServer, false}, {errNoModels, false}, {errNoAPI, false},
		{refusalIn([]byte(`{"error":{"message":"out of memory","type":"x","code":null}}`)), true},
		{refusalIn([]byte(`{"error":{"message":"bad","code":"400"}}`)), false},
		{&serverError{status: 429, kind: "insufficient_quota "}, false},
	} {
		if passes(c.err) != c.passes {
			t.Errorf("%v: it passes: %v", c.err, !c.passes)
		}
	}
	// What stops the connection, in plain words
	noName := &net.DNSError{Err: "no such host", Name: "server", Server: "10.0.0.1:53", IsNotFound: true}
	for want, err := range map[string]error{
		"no such host":           &net.OpError{Op: "dial", Net: "tcp", Err: noName},
		"connection refused":     &net.OpError{Op: "proxyconnect", Net: "tcp", Err: &net.OpError{Op: "dial", Net: "tcp", Err: os.NewSyscallError("connect", syscall.ECONNREFUSED)}},
		"it ends the connection": &net.OpError{Op: "read", Net: "tcp", Err: io.EOF},
		"it does not answer":     &net.OpError{Op: "dial", Net: "tcp", Err: os.ErrDeadlineExceeded},
		"something else":         errors.New("something else"),
	} {
		has(t, inWords(&url.Error{Op: "Get", URL: "http://server:8000/v1/models", Err: err}), "server:8000 cannot be reached: "+want+". Is this the right address?")
	}
	// The password of an address is not for the page.
	request, _ := http.NewRequest(http.MethodGet, "http://me:secret@server/v1/models", nil)
	if got := inWords(refusalOf(&http.Response{StatusCode: 404, Request: request}, nil, false)); !strings.Contains(got, "@server/v1/models") || strings.Contains(got, "secret") {
		t.Error(got)
	}
	// So long a server wants to be left alone
	for header, want := range map[string]time.Duration{"3": 3 * time.Second, "0.5": 500 * time.Millisecond, "100000": 0, "Wed, 21 Oct 2026 07:28:00 GMT": 0} {
		request, _ := http.NewRequest(http.MethodPost, "http://server/v1", nil)
		err := refusalOf(&http.Response{StatusCode: 429, Request: request, Header: http.Header{"Retry-After": {header}}}, nil, false)
		if got := pauseAfter(err, 1); want != 0 && got != want || want == 0 && (got < time.Second || got > 2*time.Second) {
			t.Errorf("after %q it waits %s", header, got)
		}
	}
}

func TestConnections(t *testing.T) {
	t.Parallel()
	serve := func(answer http.HandlerFunc) *brain {
		s := httptest.NewServer(answer)
		t.Cleanup(s.Close)
		return newBrain(settings{BaseURL: s.URL})
	}
	model := newStandIn(t, replied{parts: []part{says("Yes.")}})
	// A question can follow its server to another place, but not if it would get lost on the way.
	moved := func(status int) *brain {
		return serve(func(w http.ResponseWriter, r *http.Request) {
			http.Redirect(w, r, model.URL+"/v1/chat/completions", status)
		})
	}
	if a, err := moved(http.StatusTemporaryRedirect).ask(context.Background(), question{model: "m"}, blind{}); err != nil || a.text != "Yes." {
		t.Errorf("%+v, %v", a, err)
	}
	_, err := moved(http.StatusMovedPermanently).ask(context.Background(), question{model: "m"}, blind{})
	has(t, inWords(err), "The server has moved to "+model.URL+"/v1. ", "“Agent: Base Url”")

	// One server says nothing at all, another stops in the middle of its list.
	for want, begins := range map[string]bool{"cannot be reached: it does not answer. Is this the right address?": false, "The server does not answer.": true} {
		err := serve(func(w http.ResponseWriter, r *http.Request) {
			if begins {
				fmt.Fprint(w, `{"data":[`)
				w.(http.Flusher).Flush()
			}
			<-r.Context().Done()
		}).look(context.Background(), 300*time.Millisecond)
		has(t, inWords(err), want)
	}

	// A server may keep the connection open after its last word.
	began := time.Now()
	a, err := serve(func(w http.ResponseWriter, r *http.Request) {
		text, _, _ := strings.Cut(lines(`"content":"Yes."`), "data: [DONE]")
		fmt.Fprint(w, text)
		w.(http.Flusher).Flush()
		<-r.Context().Done()
	}).ask(context.Background(), question{model: "m"}, blind{})
	if err != nil || a.text != "Yes." || time.Since(began) > goodbye+3*time.Second {
		t.Errorf("%+v, %v, after %s", a, err, time.Since(began))
	}
}

func TestNamesOfTools(t *testing.T) {
	t.Parallel()
	if got := toolName("my lab", "measure.all"); got != "mcp__my_lab__measure_all" {
		t.Errorf("the name is %s", got)
	}
	one, other := toolName("lab", strings.Repeat("x", 80)+"1"), toolName("lab", strings.Repeat("x", 80)+"2")
	if len(one) != 64 || len(other) != 64 || one == other {
		t.Errorf("the names are %s and %s", one, other)
	}
}
