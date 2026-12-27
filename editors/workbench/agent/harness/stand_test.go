package main

import (
	"bufio"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"testing"
	"time"

	"agenttui/protocol"
)

// The tests talk to the agent as its page does. A small server stands in for
// the Claude API: it answers what the test tells it to.

func TestMain(m *testing.M) {
	if os.Getenv("AS_CIRCUIT_AGENT") != "" { // a test runs this program itself
		main()
		return
	}
	if version := os.Getenv("AS_LAB"); version != "" {
		lab(version)
		return
	}
	os.Setenv("ANTHROPIC_API_KEY", "a key for tests")
	os.Setenv("TERM_PROGRAM", "test")
	os.Exit(m.Run())
}

type standIn struct {
	*httptest.Server
	t *testing.T

	mu      sync.Mutex
	asked   []asked
	answers []replied
}

type asked struct {
	raw      []byte
	System   json.RawMessage
	Tools    []json.RawMessage
	Messages []json.RawMessage
	Model    string
	Betas    []string
	Header   http.Header
	Output   struct{ Effort string } `json:"output_config"`
	Choice   struct{ Type string }   `json:"tool_choice"`
}

type replied struct {
	blocks []block
	stop   string // "" is end_turn, or tool_use if there are calls
	status int    // of an error; 0: none
	kind   string // of the error
	inside string // an error of this kind comes in the middle of the last block
	hangs  bool   // it stops after the blocks until the client goes away
}

type block struct {
	kind, text      string
	id, name, input string
	raw             string // the whole block, for other kinds
}

func says(text string) block  { return block{kind: "text", text: text} }
func notes(text string) block { return block{kind: "thinking", text: text} }
func uses(id, name, input string) block {
	return block{kind: "tool_use", id: id, name: name, input: input}
}

func newStandIn(t *testing.T, answers ...replied) *standIn {
	s := &standIn{t: t, answers: answers}
	s.Server = httptest.NewServer(s)
	t.Cleanup(s.Close)
	return s
}

func (s *standIn) then(answers ...replied) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.answers = append(s.answers, answers...)
}

func (s *standIn) questions() []asked {
	s.mu.Lock()
	defer s.mu.Unlock()
	return append([]asked(nil), s.asked...)
}

func modelInfo(id, name string) string {
	yes := `{"supported":true}`
	return fmt.Sprintf(`{"type":"model","id":%q,"display_name":%q,"created_at":"2026-01-01T00:00:00Z","max_input_tokens":1000000,"max_tokens":128000,
		"allowed_fallback_models":["claude-opus-4-8"],
		"capabilities":{"effort":{"supported":true,"low":%[3]s,"medium":%[3]s,"high":%[3]s,"xhigh":%[3]s,"max":%[3]s},
		"thinking":{"supported":true,"types":{"adaptive":%[3]s,"enabled":{"supported":false}}},
		"context_management":{"supported":true,"compact_20260112":%[3]s}}}`, id, name, yes)
}

func (s *standIn) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path == "/v1/models" {
		w.Header().Set("content-type", "application/json")
		fmt.Fprintf(w, `{"data":[%s,%s],"has_more":false,"first_id":"a","last_id":"b"}`, modelInfo("claude-opus-5-6", "Claude Opus 5.6"), modelInfo("claude-sonnet-5-6", "Claude Sonnet 5.6"))
		return
	}
	if id, ok := strings.CutPrefix(r.URL.Path, "/v1/models/"); ok {
		w.Header().Set("content-type", "application/json")
		fmt.Fprint(w, modelInfo(id, "Name of "+id))
		return
	}
	raw, _ := io.ReadAll(r.Body)
	raw = []byte(strings.NewReplacer(`\u003c`, "<", `\u003e`, ">", `\u0026`, "&").Replace(string(raw))) // the SDK writes them so
	q := asked{raw: raw, Header: r.Header.Clone()}
	if err := json.Unmarshal(raw, &q); err != nil {
		s.t.Errorf("the question is not JSON: %v", err)
	}
	s.mu.Lock()
	s.asked = append(s.asked, q)
	if len(s.answers) == 0 {
		s.mu.Unlock()
		s.t.Errorf("a question that the test did not expect: %s", cutText(string(raw), 2000))
		http.Error(w, "{}", http.StatusBadRequest)
		return
	}
	a := s.answers[0]
	s.answers = s.answers[1:]
	s.mu.Unlock()
	if a.status != 0 {
		w.Header().Set("content-type", "application/json")
		w.Header().Set("retry-after", "0.05")
		w.WriteHeader(a.status)
		fmt.Fprintf(w, `{"type":"error","error":{"type":%q,"message":"told by the test"}}`, a.kind)
		return
	}
	w.Header().Set("content-type", "text/event-stream")
	send := func(kind, data string) {
		fmt.Fprintf(w, "event: %s\ndata: {\"type\":%q,%s}\n\n", kind, kind, data)
		w.(http.Flusher).Flush()
	}
	text := func(s string) string { raw, _ := json.Marshal(s); return string(raw) }
	send("message_start", `"message":{"id":"msg_1","type":"message","role":"assistant","model":"claude-opus-5-6","content":[],"stop_reason":null,"stop_sequence":null,"usage":{"input_tokens":100,"output_tokens":1,"cache_read_input_tokens":1000}}`)
	stop := a.stop
	for i, b := range a.blocks {
		start := b.raw
		var pieces []string
		halves := func(s string) (string, string) { return s[:len(s)/2], s[len(s)/2:] }
		switch b.kind {
		case "text":
			start = `{"type":"text","text":""}`
			x, y := halves(b.text)
			pieces = []string{`{"type":"text_delta","text":` + text(x) + `}`, `{"type":"text_delta","text":` + text(y) + `}`}
		case "thinking":
			start = `{"type":"thinking","thinking":"","signature":""}`
			pieces = []string{`{"type":"thinking_delta","thinking":` + text(b.text) + `}`, `{"type":"signature_delta","signature":"c2lnbmVk"}`}
		case "tool_use":
			if stop == "" {
				stop = "tool_use"
			}
			start = fmt.Sprintf(`{"type":"tool_use","id":%q,"name":%q,"input":{}}`, b.id, b.name)
			x, y := halves(b.input)
			pieces = []string{`{"type":"input_json_delta","partial_json":` + text(x) + `}`, `{"type":"input_json_delta","partial_json":` + text(y) + `}`}
		}
		send("content_block_start", fmt.Sprintf(`"index":%d,"content_block":%s`, i, start))
		for _, piece := range pieces {
			send("content_block_delta", fmt.Sprintf(`"index":%d,"delta":%s`, i, piece))
		}
		if a.hangs && i == len(a.blocks)-1 {
			<-r.Context().Done()
			return
		}
		if a.inside != "" && i == len(a.blocks)-1 {
			send("error", fmt.Sprintf(`"error":{"type":%q,"message":"told by the test"}`, a.inside))
			return
		}
		send("content_block_stop", fmt.Sprintf(`"index":%d`, i))
	}
	if stop == "" {
		stop = "end_turn"
	}
	send("message_delta", fmt.Sprintf(`"delta":{"stop_reason":%q,"stop_sequence":null},"usage":{"output_tokens":50}`, stop))
	send("message_stop", `"x":0`)
}

// A page drives the agent and hears its events.
type page struct {
	t     *testing.T
	a     *agent
	model *standIn
	set   settings
	in    *io.PipeWriter
	out   chan protocol.EventMsg
	heard []protocol.EventMsg
	end   chan error
}

func testSettings(t *testing.T, model *standIn) settings {
	folder := t.TempDir()
	return settings{Model: defaultModel, Effort: defaultEffort, BaseURL: model.URL, Approval: modeAsk, Cwd: folder, Sessions: filepath.Join(t.TempDir(), "sessions")}
}

func newPage(t *testing.T, change func(*settings), answers ...replied) *page {
	t.Helper()
	model := newStandIn(t, answers...)
	set := testSettings(t, model)
	if change != nil {
		change(&set)
	}
	return openPage(t, model, set)
}

func openPage(t *testing.T, model *standIn, set settings) *page {
	t.Helper()
	fromPage, toAgent := io.Pipe()
	fromAgent, toPage := io.Pipe()
	p := &page{t: t, model: model, set: set, in: toAgent, out: make(chan protocol.EventMsg, 10_000), end: make(chan error, 1)}
	p.a = newAgent(set, toPage)
	p.a.brain.plain = false
	go func() {
		lines := bufio.NewReader(fromAgent)
		for {
			raw, err := lines.ReadBytes('\n')
			if err != nil {
				close(p.out)
				return
			}
			e, err := protocol.UnmarshalEvent(raw)
			if err != nil {
				t.Errorf("an event that agenttui does not know: %v\n%s", err, raw)
				continue
			}
			p.out <- e.Msg
		}
	}()
	go func() {
		p.end <- p.a.serve(fromPage)
		toPage.Close()
	}()
	t.Cleanup(func() {
		toAgent.Close()
		select {
		case <-p.end:
		case <-time.After(10 * time.Second):
			t.Error("the agent does not end")
		}
	})
	next[protocol.SessionConfigured](p)
	return p
}

func (p *page) do(op protocol.Op) {
	p.t.Helper()
	raw, err := protocol.MarshalOp(op)
	if err != nil {
		p.t.Fatal(err)
	}
	if _, err := p.in.Write(append(raw, '\n')); err != nil {
		p.t.Fatal(err)
	}
}

func (p *page) says(text string) { p.t.Helper(); p.do(protocol.UserInput{Text: text}) }

// lets chooses what the agent may do, in the menu of the page.
func (p *page) lets(mode string) {
	p.t.Helper()
	p.do(protocol.SlashCommand{Name: "approvals"})
	q := next[protocol.SelectionRequest](p)
	i := slices.IndexFunc(q.Items, func(x protocol.SelectionItem) bool { return x.Name == modeNamed(mode).name })
	if i < 0 {
		p.t.Fatalf("%q is not in the menu %+v", mode, q.Items)
	}
	p.do(protocol.SelectionResponse{ID: q.ID, Index: i})
	next[protocol.SessionUpdated](p)
}

// next waits for an event of this type. What came before it is in p.heard.
func next[T protocol.EventMsg](p *page) T {
	p.t.Helper()
	p.heard = nil
	limit := time.After(10 * time.Second)
	for {
		select {
		case m, ok := <-p.out:
			if !ok {
				p.t.Fatalf("the agent ended before a %T", *new(T))
			}
			if m, ok := m.(T); ok {
				return m
			}
			p.heard = append(p.heard, m)
		case <-limit:
			p.t.Fatalf("no %T; there were: %s", *new(T), p.story())
		}
	}
}

func (p *page) story() string {
	var out strings.Builder
	for _, m := range p.heard {
		raw, _ := json.Marshal(m)
		fmt.Fprintf(&out, "\n  %T %s", m, cutText(string(raw), 400))
	}
	return out.String()
}

// all are the heard events of one type.
func all[T protocol.EventMsg](p *page) []T {
	var out []T
	for _, m := range p.heard {
		if m, ok := m.(T); ok {
			out = append(out, m)
		}
	}
	return out
}

func write(t *testing.T, path, text string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(text), 0o644); err != nil {
		t.Fatal(err)
	}
}

func read(t *testing.T, path string) string {
	t.Helper()
	text, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return string(text)
}

func has(t *testing.T, text string, parts ...string) {
	t.Helper()
	for _, part := range parts {
		if !strings.Contains(text, part) {
			t.Errorf("%q is not in:\n%s", part, cutText(text, 4000))
		}
	}
}

// A bench stands in for the window with the netlist.
type fakeBench struct {
	path string
	mu   sync.Mutex
	open map[string]string // files in the editor
	part string            // a file of the netlist
	log  []string
	info string
}

func newFakeBench(t *testing.T) *fakeBench {
	folder, err := os.MkdirTemp("", "b") // a socket's path is short
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(folder) })
	b := &fakeBench{path: filepath.Join(folder, "1.tools.sock"), open: map[string]string{}, info: "Netlist: ldo.sp"}
	b.listen(t)
	return b
}

func (b *fakeBench) listen(t *testing.T) net.Listener {
	door, err := net.Listen("unix", b.path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { door.Close() })
	go func() {
		for {
			link, err := door.Accept()
			if err != nil {
				return
			}
			go b.talk(link)
		}
	}()
	return door
}

func (b *fakeBench) talk(link net.Conn) {
	defer link.Close()
	lines := bufio.NewReader(link)
	for {
		raw, err := lines.ReadBytes('\n')
		if err != nil {
			return
		}
		var q struct {
			ID              int
			Ask, Name, Path string
			Text            string
			Arguments       json.RawMessage
		}
		if json.Unmarshal(raw, &q) != nil {
			return
		}
		b.mu.Lock()
		b.log = append(b.log, q.Ask+" "+q.Name+q.Path)
		var answer any
		switch q.Ask {
		case "tools":
			answer = map[string]any{
				"about": "The tools circuit_… know the circuit.",
				"tools": []any{map[string]any{"name": "circuit_net", "description": "A net.", "readOnly": true, "schema": json.RawMessage(`{"type":"object","properties":{"net":{"type":"string"}},"required":["net"],"additionalProperties":false}`)},
					map[string]any{"name": "circuit_open", "description": "Opens a netlist.", "readOnly": true, "files": []string{"file"}, "schema": json.RawMessage(`{"type":"object","properties":{"file":{"type":"string"}},"required":["file"],"additionalProperties":false}`)}},
				"prompts": []any{map[string]any{"name": "explain", "description": "Explains it", "text": "Explain what this does."}},
			}
		case "call":
			answer = map[string]any{"text": "asked for " + string(q.Arguments)}
		case "context":
			answer = map[string]any{"text": b.info}
		case "read":
			answer = map[string]any{}
			if text, ok := b.open[q.Path]; ok {
				answer = map[string]any{"text": text}
			}
		case "has":
			answer = map[string]any{"has": q.Path == b.part}
		case "write":
			_, isOpen := b.open[q.Path]
			if isOpen {
				b.open[q.Path] = q.Text
			}
			answer = map[string]any{"done": isOpen, "note": map[bool]string{true: "The checks find nothing new."}[isOpen]}
		case "changed":
			answer = map[string]any{"note": "1 new warning"}
		}
		b.mu.Unlock()
		out, _ := json.Marshal(map[string]any{"id": q.ID, "answer": answer})
		_, _ = link.Write(append(out, '\n'))
	}
}
