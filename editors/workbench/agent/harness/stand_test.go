package main

import (
	"bufio"
	"cmp"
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
// the one with the model: it answers what the test tells it to.

func TestMain(m *testing.M) {
	if os.Getenv("AS_CIRCUIT_AGENT") != "" { // a test runs this program itself
		main()
		return
	}
	if version := os.Getenv("AS_LAB"); version != "" {
		lab(version)
		return
	}
	if os.Getenv("AS_PARSER") != "" {
		likeParser()
		return
	}
	if os.Getenv("AS_READER") != "" {
		likeReader()
		return
	}
	os.Setenv("OPENAI_API_KEY", "a key for tests")
	os.Unsetenv("OPENAI_BASE_URL")
	os.Setenv("TERM_PROGRAM", "test")
	os.Exit(m.Run())
}

type standIn struct {
	*httptest.Server
	t *testing.T

	mu      sync.Mutex
	asked   []received
	answers []replied
	models  string        // what it says when it is asked for them
	slow    time.Duration // before it says that
}

const twoModels = `{"object":"list","data":[{"id":"big-model","object":"model","max_model_len":100000},{"id":"other-model","object":"model"}]}`

// A question as the server gets it.
type received struct {
	raw      []byte
	Header   http.Header
	Model    string
	Effort   string `json:"reasoning_effort"`
	Choice   string `json:"tool_choice"`
	Tools    []json.RawMessage
	System   json.RawMessage   // the first of the messages
	Messages []json.RawMessage // the others
}

// news is what the question has after the last answer of the model.
func (q received) news() string {
	out := ""
	for _, raw := range slices.Backward(q.Messages) {
		if strings.Contains(string(raw), `"role":"assistant"`) {
			break
		}
		out = string(raw) + "\n" + out
	}
	return out
}

type replied struct {
	parts  []part
	reason string // why it ends. "": "stop", or "tool_calls" if there are some
	status int    // of an error; 0: none
	error  string // what it says then
	inside string // this comes in place of the rest
	hangs  bool   // it stops after the parts until the client goes away
	size   int    // the tokens of the question. 0: 1100. Below 0: it does not count
}

type part struct {
	kind, text      string // the kind is the name in the message
	id, name, input string
}

func says(text string) part   { return part{kind: "content", text: text} }
func thinks(text string) part { return part{kind: "reasoning_content", text: text} }
func uses(id, name, input string) part {
	return part{kind: "tool_calls", id: id, name: name, input: input}
}

func newStandIn(t *testing.T, answers ...replied) *standIn {
	s := &standIn{t: t, answers: answers, models: twoModels}
	s.Server = httptest.NewServer(s)
	t.Cleanup(s.Close)
	return s
}

func (s *standIn) then(answers ...replied) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.answers = append(s.answers, answers...)
}

func (s *standIn) questions() []received {
	s.mu.Lock()
	defer s.mu.Unlock()
	return append([]received(nil), s.asked...)
}

func (s *standIn) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	switch r.URL.Path {
	case "/v1/models":
		s.mu.Lock()
		models, slow := s.models, s.slow
		s.mu.Unlock()
		time.Sleep(slow)
		if models == "" {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("content-type", "application/json")
		fmt.Fprint(w, models)
		return
	case "/v1/chat/completions":
	default:
		s.t.Errorf("nobody expects %s", r.URL)
		http.NotFound(w, r)
		return
	}
	raw, _ := io.ReadAll(r.Body)
	q := received{raw: raw, Header: r.Header.Clone()}
	if err := json.Unmarshal(raw, &q); err != nil {
		s.t.Errorf("the question is not JSON: %v", err)
	}
	if len(q.Messages) > 0 && strings.HasPrefix(string(q.Messages[0]), `{"role":"system"`) {
		q.System, q.Messages = q.Messages[0], q.Messages[1:]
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
		fmt.Fprint(w, failure(a.error))
		return
	}
	w.Header().Set("content-type", "text/event-stream")
	send := func(data string) {
		fmt.Fprintf(w, "data: %s\n\n", data)
		w.(http.Flusher).Flush()
	}
	piece := func(delta string) {
		send(`{"object":"chat.completion.chunk","choices":[{"index":0,"delta":{` + delta + `},"finish_reason":null}],"usage":null}`)
	}
	quoted := func(s string) string { raw, _ := json.Marshal(s); return string(raw) }
	piece(`"role":"assistant","content":""`)
	calls := 0
	for i, one := range a.parts {
		x, y := one.text[:len(one.text)/2], one.text[len(one.text)/2:]
		if one.kind == "tool_calls" {
			x, y = one.input[:len(one.input)/2], one.input[len(one.input)/2:]
			piece(fmt.Sprintf(`"tool_calls":[{"index":%d,"id":%q,"type":"function","function":{"name":%q,"arguments":%s}}]`, calls, one.id, one.name, quoted(x)))
			piece(fmt.Sprintf(`"tool_calls":[{"index":%d,"function":{"arguments":%s}}]`, calls, quoted(y)))
			calls++
		} else {
			piece(quoted(one.kind) + ":" + quoted(x))
			piece(quoted(one.kind) + ":" + quoted(y))
		}
		if a.hangs && i == len(a.parts)-1 {
			<-r.Context().Done()
			return
		}
	}
	if a.inside != "" {
		send(a.inside)
		return
	}
	reason := a.reason
	switch {
	case reason != "":
	case calls > 0:
		reason = "tool_calls"
	default:
		reason = "stop"
	}
	send(`{"object":"chat.completion.chunk","choices":[{"index":0,"delta":{},"finish_reason":"` + reason + `"}],"usage":null}`)
	if a.size == 0 {
		a.size = 1100
	}
	if a.size > 0 {
		send(fmt.Sprintf(`{"object":"chat.completion.chunk","choices":[],"usage":{"prompt_tokens":%d,"completion_tokens":50,"total_tokens":%d}}`, a.size, a.size+50))
	}
	send("[DONE]")
}

// failure is an error as most servers write it.
func failure(text string) string {
	raw, _ := json.Marshal(map[string]any{"error": map[string]any{"message": cmp.Or(text, "told by the test"), "type": "test"}})
	return string(raw)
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
	return settings{Effort: asServer, BaseURL: model.URL, Key: "a key for tests", Approval: modeAsk, Cwd: folder, Sessions: filepath.Join(t.TempDir(), "sessions")}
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
	p := startPage(t, model, set)
	next[protocol.SessionConfigured](p)
	return p
}

func startPage(t *testing.T, model *standIn, set settings) *page {
	t.Helper()
	fromPage, toAgent := io.Pipe()
	fromAgent, toPage := io.Pipe()
	p := &page{t: t, model: model, set: set, in: toAgent, out: make(chan protocol.EventMsg, 10_000), end: make(chan error, 1)}
	p.a = newAgent(set, toPage)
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
	path    string
	mu      sync.Mutex
	tabs    []string          // files that are open in the editor
	unsaved map[string]string // the texts there with edits that are not saved
	closing string            // one that the person closes when it is written
	part    string            // a file of the netlist
	log     []string
	info    string
	written []string // the differences that the editor got
	reasons []string // of the files that are written
	ways    []io.Closer
}

func newFakeBench(t *testing.T) *fakeBench {
	folder, err := os.MkdirTemp("", "b") // a socket's path is short
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(folder) })
	b := &fakeBench{path: filepath.Join(folder, "1.tools.sock"), unsaved: map[string]string{}, info: "Netlist: ldo.sp"}
	b.listen(t)
	return b
}

func (b *fakeBench) listen(t *testing.T) net.Listener {
	door, err := net.Listen("unix", b.path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { door.Close() })
	b.ways = []io.Closer{door}
	go func() {
		for {
			link, err := door.Accept()
			if err != nil {
				return
			}
			b.mu.Lock()
			b.ways = append(b.ways, link)
			b.mu.Unlock()
			go b.talk(link)
		}
	}()
	return door
}

// close is what happens when the person closes the window.
func (b *fakeBench) close() {
	b.mu.Lock()
	defer b.mu.Unlock()
	for _, way := range b.ways {
		way.Close()
	}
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
			Reason          string
			UnifiedDiff     string `json:"unified_diff"`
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
					map[string]any{"name": "circuit_open", "description": "Opens a netlist.", "readOnly": true, "files": []string{"file"}, "schema": json.RawMessage(`{"type":"object","properties":{"file":{"type":"string"}},"required":["file"],"additionalProperties":false}`)},
					map[string]any{"name": "circuit_save_cell", "description": "Writes a cell to a file.", "writes": []string{"file"}, "schema": json.RawMessage(`{"type":"object","properties":{"cells":{"type":"array","items":{"type":"string"}},"file":{"type":"string"}},"required":["file"],"additionalProperties":false}`)}},
				"prompts": []any{map[string]any{"name": "explain", "description": "Explains it", "text": "Explain what this does."}},
			}
		case "call":
			answer = map[string]any{"text": "asked for " + string(q.Arguments)}
		case "context":
			answer = map[string]any{"text": b.info}
		case "read":
			answer = map[string]any{}
			if text, ok := b.unsaved[q.Path]; ok {
				answer = map[string]any{"text": text}
			}
		case "has":
			answer = map[string]any{"has": q.Path == b.part}
		case "begin":
			b.reasons = append(b.reasons, filepath.Base(q.Path)+": "+q.Reason)
			answer = map[string]any{"isOpen": slices.Contains(b.tabs, q.Path)}
		case "write":
			answer = map[string]any{"done": true, "note": "The checks find nothing new."}
			if q.Path == b.closing {
				answer = map[string]any{"done": false}
			} else {
				b.written = append(b.written, filepath.Base(q.Path)+" "+q.UnifiedDiff)
			}
		case "changed":
			answer = map[string]any{"note": "1 new warning"}
		case "show":
			answer = map[string]any{"shown": true}
		}
		b.mu.Unlock()
		out, _ := json.Marshal(map[string]any{"id": q.ID, "answer": answer})
		_, _ = link.Write(append(out, '\n'))
	}
}
