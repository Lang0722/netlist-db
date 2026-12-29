package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"slices"
	"strings"
	"sync"
	"time"
)

// The questions to the model. One question is a whole conversation, one
// answer comes as a stream. The server speaks "chat completions", the API that
// OpenAI began and nearly every server has by now: vLLM, SGLang, Ollama, the
// gateways of companies. wire.go writes a question for it, stream.go reads an
// answer, failures.go says what went wrong.

const (
	asServer = "default"        // an effort: the question says nothing of it, and the server decides
	quiet    = 10 * time.Minute // without a sign of life: the connection is dead. (A busy server lets a question wait long)
	goodbye  = 5 * time.Second  // after the last word of an answer: the server only counts yet
	tries    = 6
)

// The levels of effort. No server knows them all.
var efforts = []string{asServer, "none", "minimal", "low", "medium", "high", "xhigh", "max"}

// What a quick question asks for: the first of these that the server takes.
var quickest = []string{"none", "low", asServer}

// A brain asks the model.
type brain struct {
	base string // the address of the server; empty: nobody has said where it is
	key  string

	mu    sync.Mutex
	names []string           // of the models that the server has
	known map[string]*traits // what is known of a model
}

// What is known of a model: what its server tells, and what it has refused.
type traits struct {
	window      int64 // tokens of a conversation; 0: nobody has said
	noUsage     bool  // the server does not take `stream_options`,
	noChoice    bool  // … `tool_choice`,
	noPictures  bool  // … pictures,
	noThoughts  bool  // … what the model thought before its earlier answers;
	allThoughts bool  // or it insists on that for each of them
	quick       int   // so far down in `quickest` it is by now
}

// The way out. Where a firewall swallows everything, the usual half a minute
// for a connection is long.
var way = func() *http.Client {
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.DialContext = (&net.Dialer{Timeout: 10 * time.Second}).DialContext
	return &http.Client{Transport: transport, CheckRedirect: func(next *http.Request, before []*http.Request) error {
		if next.Method != before[0].Method { // the question would get lost on this way
			return http.ErrUseLastResponse
		}
		if len(before) == 10 {
			return errors.New("the server sends us in circles")
		}
		return nil
	}}
}()

func newBrain(set settings) *brain {
	return &brain{base: addressOf(set.BaseURL), key: set.Key, known: map[string]*traits{}}
}

// addressOf is the address before "/models" and "/chat/completions". People
// write it in many ways: without "http://", without "/v1", or as they have
// tried it in a browser, with the path of a question.
func addressOf(text string) string {
	text = strings.TrimSpace(text)
	if text == "" {
		return ""
	}
	if !strings.Contains(text, "://") {
		server, _, _ := strings.Cut(text, "/")
		if strings.Contains(server, ":") || !strings.Contains(server, ".") { // a port, or a name of the own network
			text = "http://" + text
		} else {
			text = "https://" + text
		}
	}
	to, err := url.Parse(text)
	if err != nil || to.Host == "" {
		return text // the first question fails, and says why
	}
	path := strings.TrimRight(to.Path, "/")
	if before, isWhole := strings.CutSuffix(path, "/chat/completions"); isWhole {
		path = before
	} else if before, isWhole := strings.CutSuffix(path, "/v1/models"); isWhole {
		path = before + "/v1"
	} else if path == "" {
		path = "/v1"
	}
	to.Path, to.RawPath, to.RawQuery, to.Fragment = path, "", "", ""
	return to.String()
}

// send asks the server. A status that is no success is an error.
func (b *brain) send(ctx context.Context, method, path string, body []byte) (*http.Response, error) {
	if b.base == "" {
		return nil, errNoServer
	}
	request, err := http.NewRequestWithContext(ctx, method, b.base+path, bytes.NewReader(body))
	if err != nil {
		return nil, err
	}
	request.Header.Set("Content-Type", "application/json")
	request.Header.Set("User-Agent", "circuit-agent/"+version)
	if b.key != "" {
		request.Header.Set("Authorization", "Bearer "+b.key)
	}
	response, err := way.Do(request)
	if err != nil {
		return nil, err
	}
	if response.StatusCode < 300 {
		return response, nil
	}
	defer response.Body.Close()
	raw, _ := io.ReadAll(io.LimitReader(response.Body, 1<<16))
	return nil, refusalOf(response, raw, b.key != "")
}

// look asks the server which models it has.
func (b *brain) look(ctx context.Context, limit time.Duration) error {
	ctx, cancel := context.WithTimeout(ctx, limit)
	defer cancel()
	list, err := b.models(ctx)
	if err != nil {
		return err
	}
	if len(list) == 0 {
		return errNoModels
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	b.names = nil
	for _, m := range list {
		b.names = append(b.names, m.ID)
		if window := max(m.MaxModelLen, m.ContextLength, m.ContextWindow, m.MaxContextLength); window > 0 {
			b.of(m.ID).window = window
		}
	}
	return nil
}

// A model in the list of a server. Each kind of server has its own word for
// the most tokens of a conversation, and some have none.
type listed struct {
	ID               string
	MaxModelLen      int64 `json:"max_model_len"`
	ContextLength    int64 `json:"context_length"`
	ContextWindow    int64 `json:"context_window"`
	MaxContextLength int64 `json:"max_context_length"`
}

func (b *brain) models(ctx context.Context) ([]listed, error) {
	response, err := b.send(ctx, http.MethodGet, "/models", nil)
	if err != nil {
		return nil, err
	}
	defer response.Body.Close()
	raw, err := io.ReadAll(response.Body)
	if err != nil {
		return nil, err
	}
	var whole struct{ Data []listed }
	to := any(&whole)
	if bytes.HasPrefix(bytes.TrimSpace(raw), []byte("[")) { // (a server may leave out what is around the list)
		to = &whole.Data
	}
	if err := json.Unmarshal(raw, to); isNoJSON(err) {
		return nil, errNoModels
	}
	whole.Data = slices.DeleteFunc(whole.Data, func(m listed) bool { return m.ID == "" })
	return whole.Data, nil
}

// list has the names of the models, as far as the server has told them.
func (b *brain) list() []string {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.names
}

// first is the model that answers when nobody has chosen one: the first one
// that the server names.
func (b *brain) first(ctx context.Context) (string, error) {
	if list := b.list(); len(list) > 0 {
		return list[0], nil
	}
	if err := b.look(ctx, 15*time.Second); err != nil {
		return "", err
	}
	return b.list()[0], nil
}

// of is what is known of a model. The caller has the lock.
func (b *brain) of(model string) *traits {
	if b.known[model] == nil {
		b.known[model] = &traits{}
	}
	return b.known[model]
}

func (b *brain) traits(model string) traits {
	b.mu.Lock()
	defer b.mu.Unlock()
	return *b.of(model)
}

// window is how many tokens a conversation can have; 0: nobody has said.
func (b *brain) window(model string) int64 { return b.traits(model).window }

// A question: the conversation so far, and how to answer it.
type question struct {
	model    string
	effort   string
	system   string
	tools    []json.RawMessage
	messages []item
	noTools  bool          // answer in words
	isQuick  bool          // answer soon: the least effort that the server knows
	until    string        // what comes after these words is not wanted
	patience time.Duration // for so long it is tried again; 0: for all tries
}

// Why an answer ended.
type ending int

const (
	isWhole    ending = iota // the model has said what it wanted, or it wants tools
	isCut                    // it reached the most tokens that it may write
	isFiltered               // a filter of the server stopped it
)

// An answer of the model.
type answer struct {
	blocks []json.RawMessage // what it goes into the conversation as
	calls  []call            // the tools to run
	text   string            // what it says
	end    ending
	tokens int64 // of the conversation with this answer; 0: the server does not count
	output int64 // of this answer
}

// A tool call.
type call struct {
	id, name string
	input    json.RawMessage
	broken   string // the input when it is not JSON
}

// A viewer sees an answer come.
type viewer interface {
	text(piece string)            // of what the model says
	said(whole string)            // that is all of it, or all before a tool call
	thought(piece string)         // of its thinking
	writes(tool string, size int) // the input of a tool call grows
	waits(why string)             // nothing comes, and why
	again()                       // what came so far is void: the answer starts again
}

// blind is the viewer that looks away.
type blind struct{}

func (blind) text(string)        {}
func (blind) said(string)        {}
func (blind) thought(string)     {}
func (blind) writes(string, int) {}
func (blind) waits(string)       {}
func (blind) again()             {}

// ask gets an answer. What passes by itself (a busy server, a lost
// connection) is tried again for a while.
func (b *brain) ask(ctx context.Context, q question, see viewer) (*answer, error) {
	began := time.Now()
	for try := 1; ; try++ {
		a, err := b.stream(ctx, q, see)
		for err != nil && ctx.Err() == nil && b.adapts(q, err) {
			see.again()
			a, err = b.stream(ctx, q, see)
		}
		if err == nil {
			return a, nil
		}
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		pause := pauseAfter(err, try)
		if try == tries || !passes(err) || (q.patience > 0 && time.Since(began)+pause > q.patience) {
			return nil, err
		}
		what, _, _ := strings.Cut(strings.TrimSuffix(inWords(err), "."), ". ") // (what can help comes when nothing is tried any more)
		see.again()
		see.waits(fmt.Sprintf("%s. Trying again in %.0f s (%d of %d)", what, pause.Seconds(), try, tries-1))
		select {
		case <-ctx.Done():
			return nil, ctx.Err()
		case <-time.After(pause):
		}
	}
}

func (b *brain) stream(ctx context.Context, q question, see viewer) (*answer, error) {
	ctx, cancel := context.WithCancelCause(ctx)
	defer cancel(nil)
	alarm := time.AfterFunc(quiet, func() { cancel(errQuiet) })
	defer alarm.Stop()
	body, err := jsonOf(requestOf(q, b.traits(q.model)))
	if err != nil {
		return nil, err
	}
	in := newIncoming(see, q.until)
	response, err := b.send(ctx, http.MethodPost, "/chat/completions", body)
	if err == nil {
		defer response.Body.Close()
		err = in.read(response.Body, func() {
			if in.reason == "" {
				alarm.Reset(quiet)
			} else {
				alarm.Reset(goodbye)
			}
		})
	}
	if cause := context.Cause(ctx); err != nil && cause != nil {
		return nil, cause
	}
	if err != nil {
		return nil, err
	}
	return in.answer()
}

// adapts learns from a refusal. It tells whether the server refused only a part
// of the question that is not needed: that part is left out from then on, and
// the question can be asked again.
func (b *brain) adapts(q question, err error) bool {
	var refusal *serverError
	if !errors.As(err, &refusal) {
		return false
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	can := b.of(q.model)
	if window := windowIn(err); window > 0 {
		can.window = window
	}
	isAboutEffort := refusal.names("reasoning_effort", "reasoning effort")
	switch {
	case refusal.status < 400 || refusal.status >= 500:
		return false
	case !can.noUsage && refusal.names("stream_options", "include_usage"):
		can.noUsage = true
	case !can.noChoice && q.noTools && refusal.names("tool_choice"):
		can.noChoice = true
	case q.isQuick && can.quick < len(quickest)-1 && isAboutEffort:
		can.quick++
	case !can.allThoughts && !can.noThoughts && refusal.names("reasoning_content") && refusal.names("must be passed", "required", "missing"):
		can.allThoughts = true
	case !can.allThoughts && !can.noThoughts && refusal.names("reasoning") && !isAboutEffort && q.has("thinking"):
		can.noThoughts = true
	case !can.noPictures && refusal.names("image", "multimodal", "vision") && q.has("image"):
		can.noPictures = true
	default:
		return false
	}
	return true
}

// has tells whether the conversation has blocks of this kind.
func (q question) has(kind string) bool {
	return slices.ContainsFunc(q.messages, func(one item) bool {
		return slices.ContainsFunc(one.Blocks, func(raw json.RawMessage) bool { return bytes.Contains(raw, []byte(`"type":"`+kind+`"`)) })
	})
}
