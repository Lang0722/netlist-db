package main

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"math/rand/v2"
	"net"
	"net/http"
	"net/url"
	"os"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/anthropics/anthropic-sdk-go/v2"
	"github.com/anthropics/anthropic-sdk-go/v2/option"
	"github.com/anthropics/anthropic-sdk-go/v2/packages/param"
)

// The questions to the model. One question is a whole conversation, one
// answer comes as a stream.

const (
	defaultModel  = "claude-opus-5-6"
	defaultEffort = "medium"
	mostTokens    = 128_000         // of one answer, its thinking included
	quiet         = 3 * time.Minute // without a sign of life: the connection is dead
	tries         = 6
)

var efforts = []string{"low", "medium", "high", "xhigh", "max"}

// A brain asks the model.
type brain struct {
	client anthropic.Client
	// plain: it does not talk to the Claude API itself but to a gateway,
	// which may not know the newer parts of the API: they are left out.
	plain bool

	mu    sync.Mutex
	known map[string]traits
}

// What a model can do.
type traits struct {
	id, name string
	window   int64    // tokens of a conversation
	output   int64    // tokens of an answer
	efforts  []string // the levels it knows; none: it has no such setting
	adaptive bool     // it takes "adaptive" thinking
	notes    bool     // it can show what it writes between two tool calls
	shorten  bool     // the API can shorten a long conversation for it
	fallback bool     // another model can answer what it declines
}

// The way out. Where a firewall swallows everything, the usual half a minute
// for a connection is long.
var way = func() *http.Client {
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.DialContext = (&net.Dialer{Timeout: 10 * time.Second}).DialContext
	return &http.Client{Transport: transport}
}()

func newBrain(set settings) *brain {
	options := []option.RequestOption{option.WithHTTPClient(way), option.WithMaxRetries(0)} // ask tries again itself, and says so
	if set.BaseURL != "" {
		options = append(options, option.WithBaseURL(set.BaseURL))
	}
	return &brain{
		client: anthropic.NewClient(options...),
		plain:  set.BaseURL != "" || os.Getenv("ANTHROPIC_BASE_URL") != "",
		known:  map[string]traits{},
	}
}

// Models from before the notes between tool calls.
var silent = regexp.MustCompile(`claude-(haiku|3|opus-4|sonnet-4|opus-5$|sonnet-5$)`)

// Models from before "adaptive" thinking.
var old = regexp.MustCompile(`claude-(3|haiku-4|(opus|sonnet)-4-?([0-5]|2025))`)

// guess is what a model can do when nobody can be asked: a name that says
// nothing is taken for one of today's models.
func guess(id string) traits {
	t := traits{id: id, name: id, window: 1_000_000, output: mostTokens, efforts: efforts, adaptive: true, notes: !silent.MatchString(id)}
	if old.MatchString(id) {
		t.window, t.output, t.efforts, t.adaptive = 200_000, 32_000, nil, false
	}
	return t
}

func traitsOf(m anthropic.BetaModelInfo) traits {
	t := guess(m.ID)
	can := m.Capabilities
	if m.DisplayName != "" {
		t.name = m.DisplayName
	}
	if m.MaxInputTokens > 0 {
		t.window = m.MaxInputTokens
	}
	if m.MaxTokens > 0 {
		t.output = min(m.MaxTokens, mostTokens)
	}
	t.efforts = nil
	for i, has := range []bool{can.Effort.Low.Supported, can.Effort.Medium.Supported, can.Effort.High.Supported, can.Effort.Xhigh.Supported, can.Effort.Max.Supported} {
		if has {
			t.efforts = append(t.efforts, efforts[i])
		}
	}
	t.adaptive = can.Thinking.Types.Adaptive.Supported
	t.shorten = can.ContextManagement.Compact20260112.Supported
	t.fallback = len(m.AllowedFallbackModels) > 0
	return t
}

// look says what a model can do: the API knows it.
func (b *brain) look(ctx context.Context, id string) (traits, error) {
	b.mu.Lock()
	t, ok := b.known[id]
	b.mu.Unlock()
	if ok {
		return t, nil
	}
	if b.plain {
		return guess(id), nil
	}
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	m, err := b.client.Beta.Models.Get(ctx, id, anthropic.BetaModelGetParams{Betas: []anthropic.AnthropicBeta{anthropic.AnthropicBetaServerSideFallback2026_07_01}})
	var api *anthropic.Error
	switch {
	case err == nil:
		t = traitsOf(*m)
		b.mu.Lock()
		b.known[id] = t
		b.mu.Unlock()
		return t, nil
	case errors.As(err, &api) && (api.StatusCode == http.StatusNotFound || api.StatusCode == http.StatusUnauthorized), hasNoKey(err):
		return t, err // the question itself would say the same
	}
	return guess(id), nil // the question itself may get through
}

// window is how many tokens a conversation can have.
func (b *brain) window(id string) int64 {
	b.mu.Lock()
	defer b.mu.Unlock()
	if t, ok := b.known[id]; ok {
		return t.window
	}
	return guess(id).window
}

// list is what there is to choose from.
func (b *brain) list(ctx context.Context) ([]traits, error) {
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	var out []traits
	pages := b.client.Beta.Models.ListAutoPaging(ctx, anthropic.BetaModelListParams{Betas: []anthropic.AnthropicBeta{anthropic.AnthropicBetaServerSideFallback2026_07_01}})
	for pages.Next() {
		m := pages.Current()
		if m.Lifecycle != anthropic.BetaModelInfoLifecycleRetired {
			out = append(out, traitsOf(m))
		}
	}
	return out, pages.Err()
}

// A question: the conversation so far, and how to answer it.
type question struct {
	model    string
	effort   string
	system   string
	tools    []json.RawMessage
	messages []json.RawMessage
	output   int64         // at most so many tokens; 0: what the model can
	noTools  bool          // answer in words
	patience time.Duration // for so long it is tried again; 0: for all tries
}

// An answer of the model.
type answer struct {
	blocks      []json.RawMessage // what it goes into the conversation as
	calls       []call            // the tools to run
	text        string            // what it says, without the remarks between tool calls
	stop        anthropic.BetaStopReason
	why         string // the kind of a refusal, if the API tells
	tokens      int64  // of the conversation with this answer
	output      int64  // of this answer
	isShortened bool   // the API summed up the older part of the conversation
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
	said(whole string)            // that is all of it; a remark between two tool calls comes only as a whole
	thought(piece string)         // of the summary of its thinking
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

// The API puts this in place of a remark that was cut off.
const cutOff = "This part of the response was interrupted before it finished."

var (
	errQuiet = errors.New("the connection to the model went silent")
	errShort = errors.New("the connection to the model broke off")
)

// ask gets an answer. What passes by itself (a busy API, a lost connection)
// is tried again for a while.
func (b *brain) ask(ctx context.Context, q question, see viewer) (*answer, error) {
	can, err := b.look(ctx, q.model)
	if err != nil {
		return nil, err
	}
	began := time.Now()
	for try := 1; ; try++ {
		a, err := b.stream(ctx, q, can, see)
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

func (b *brain) params(q question, can traits) anthropic.BetaMessageNewParams {
	p := anthropic.BetaMessageNewParams{
		Model:        anthropic.Model(q.model),
		MaxTokens:    can.output,
		CacheControl: anthropic.NewBetaCacheControlEphemeralParam(),
	}
	if q.output > 0 {
		p.MaxTokens = min(q.output, can.output)
	}
	if q.system != "" {
		p.System = []anthropic.BetaTextBlockParam{{Text: q.system, CacheControl: anthropic.NewBetaCacheControlEphemeralParam()}}
	}
	for _, raw := range q.messages {
		p.Messages = append(p.Messages, param.Override[anthropic.BetaMessageParam](raw))
	}
	for _, raw := range q.tools {
		p.Tools = append(p.Tools, param.Override[anthropic.BetaToolUnionParam](raw))
	}
	if q.noTools && len(q.tools) > 0 {
		p.ToolChoice = anthropic.BetaToolChoiceUnionParam{OfNone: &anthropic.BetaToolChoiceNoneParam{}}
	}
	if level := effortFor(q.effort, can.efforts); level != "" {
		p.OutputConfig = anthropic.BetaOutputConfigParam{Effort: anthropic.BetaOutputConfigEffort(level)}
	}
	if can.adaptive {
		p.Thinking = anthropic.BetaThinkingConfigParamUnion{OfAdaptive: &anthropic.BetaThinkingConfigAdaptiveParam{}}
	}
	if b.plain {
		return p
	}
	// The history of a conversation can hold blocks of these two, whichever
	// model it goes to now.
	p.Betas = []anthropic.AnthropicBeta{anthropic.AnthropicBetaServerSideFallback2026_07_01, anthropic.AnthropicBetaCompact2026_01_12}
	if can.fallback {
		p.Fallbacks = anthropic.BetaFallbacksParamOfDefault()
	}
	if can.shorten && !q.noTools && p.MaxTokens >= 16_000 {
		p.ContextManagement = anthropic.BetaContextManagementConfigParam{Edits: []anthropic.BetaContextManagementConfigEditUnionParam{{OfCompact20260112: &anthropic.BetaCompact20260112EditParam{}}}}
	}
	if can.adaptive && can.notes {
		p.Betas = append(p.Betas, anthropic.AnthropicBetaThinkingDisplayUpdates2026_08_18)
		p.Thinking.OfAdaptive.Display = anthropic.BetaThinkingConfigAdaptiveDisplayUpdates
	} else if can.adaptive {
		p.Thinking.OfAdaptive.Display = anthropic.BetaThinkingConfigAdaptiveDisplaySummarized
	}
	return p
}

// effortFor is the level itself, or the next one below that the model has.
func effortFor(level string, has []string) string {
	for i := slices.Index(efforts, level); i >= 0; i-- {
		if slices.Contains(has, efforts[i]) {
			return efforts[i]
		}
	}
	if len(has) > 0 {
		return has[0]
	}
	return ""
}

func (b *brain) stream(ctx context.Context, q question, can traits, see viewer) (*answer, error) {
	ctx, cancel := context.WithCancelCause(ctx)
	defer cancel(nil)
	alarm := time.AfterFunc(quiet, func() { cancel(errQuiet) })
	defer alarm.Stop()
	p := b.params(q, can)
	hasNotes := can.notes && !b.plain
	stream := b.client.Beta.Messages.NewStreaming(ctx, p)
	defer stream.Close()

	var message anthropic.BetaMessage
	inputs := map[int64]*strings.Builder{} // of the tool calls, as they came
	var remark strings.Builder
	isOver := false
	for stream.Next() {
		alarm.Reset(quiet)
		event := stream.Current()
		if err := message.Accumulate(event); err != nil {
			return nil, err
		}
		switch event.Type {
		case "content_block_start":
			remark.Reset()
		case "content_block_delta":
			switch event.Delta.Type {
			case "text_delta":
				see.text(event.Delta.Text)
			case "thinking_delta":
				if hasNotes {
					remark.WriteString(event.Delta.Thinking)
				} else if event.Delta.Thinking != "" {
					see.thought(event.Delta.Thinking)
				}
			case "input_json_delta":
				input := inputs[event.Index]
				if input == nil {
					input = &strings.Builder{}
					inputs[event.Index] = input
				}
				input.WriteString(event.Delta.PartialJSON)
				if int(event.Index) < len(message.Content) {
					see.writes(message.Content[event.Index].Name, input.Len())
				}
			}
		case "content_block_stop":
			if text := strings.TrimSpace(remark.String()); text != "" && text != cutOff {
				see.said(text)
			}
			remark.Reset()
			if i := int(event.Index); i < len(message.Content) && message.Content[i].Type == "text" {
				see.said(message.Content[i].Text)
			}
		case "message_stop":
			isOver = true
		}
	}
	if err := stream.Err(); err != nil {
		if cause := context.Cause(ctx); cause != nil {
			return nil, cause
		}
		return nil, err
	}
	if !isOver {
		return nil, errShort
	}
	return answerOf(message, inputs)
}

func answerOf(m anthropic.BetaMessage, inputs map[int64]*strings.Builder) (*answer, error) {
	a := &answer{stop: m.StopReason, why: string(m.StopDetails.Category), output: m.Usage.OutputTokens}
	a.tokens = m.Usage.InputTokens + m.Usage.CacheCreationInputTokens + m.Usage.CacheReadInputTokens + m.Usage.OutputTokens
	// When another model took over in the middle, what the first one thought
	// and called before that is not sent back; its text and the mark are.
	taken := -1
	for i, c := range m.Content {
		if c.Type == "fallback" {
			taken = i
		}
	}
	for i, c := range m.Content {
		switch c.Type {
		case "compaction":
			a.isShortened = true
		case "thinking", "redacted_thinking":
			if i < taken {
				continue
			}
		case "text":
			if c.Text == "" {
				continue
			}
			a.text += c.Text
		case "tool_use":
			if i < taken {
				continue
			}
			one := call{id: c.ID, name: c.Name, input: slices.Clone(c.Input)}
			if raw := inputs[int64(i)]; raw != nil && raw.Len() > 0 && !json.Valid([]byte(raw.String())) {
				one.broken = raw.String()
			}
			a.calls = append(a.calls, one)
		}
		raw, err := jsonOf(c.ToParam())
		if err != nil {
			return nil, err
		}
		a.blocks = append(a.blocks, raw)
	}
	return a, nil
}

// passes tells whether an error may be over a little later.
func passes(err error) bool {
	var api *anthropic.Error
	if errors.As(err, &api) {
		switch api.StatusCode {
		case http.StatusRequestTimeout, http.StatusConflict, http.StatusTooManyRequests:
			return true
		}
		switch string(api.Type()) { // an error in the middle of an answer comes with status 200
		case "overloaded_error", "api_error", "rate_limit_error", "timeout_error":
			return true
		}
		return api.StatusCode >= 500
	}
	var certificate *tls.CertificateVerificationError
	return !hasNoKey(err) && !errors.As(err, &certificate)
}

func pauseAfter(err error, try int) time.Duration {
	var api *anthropic.Error
	if errors.As(err, &api) && api.Response != nil {
		if s, e := strconv.ParseFloat(api.Response.Header.Get("retry-after"), 64); e == nil && s > 0 && s <= 120 {
			return time.Duration(s * float64(time.Second))
		}
	}
	pause := time.Second << (try - 1) // 1, 2, 4, 8, 16 s
	return pause + time.Duration(rand.Int64N(int64(pause)/4+1))
}

func hasNoKey(err error) bool {
	return err != nil && strings.Contains(err.Error(), "no Anthropic credentials found")
}

const noKey = "There is no key for Claude yet. Set one with the command “Agent: Set the Key for Claude”, sign in with `ant auth login`, or start with ANTHROPIC_API_KEY set."

// inWords says to a person what went wrong.
func inWords(err error) string {
	var api *anthropic.Error
	var certificate *tls.CertificateVerificationError
	var away *url.Error
	switch {
	case hasNoKey(err):
		return noKey
	case errors.As(err, &certificate):
		return "The certificate of the server is not known here (" + certificate.Error() + "). A company's proxy needs its certificate in SSL_CERT_FILE."
	case errors.As(err, &away):
		where := away.URL
		if to, e := url.Parse(where); e == nil {
			where = to.Host
		}
		return where + " cannot be reached: " + away.Err.Error() + ". If this network has a proxy, name it in the setting http.proxy or in HTTPS_PROXY. The address of a gateway goes into agent.baseUrl."
	case !errors.As(err, &api):
		return err.Error()
	}
	text := api.Message
	if text == "" {
		text = http.StatusText(api.StatusCode)
	}
	switch {
	case api.StatusCode == http.StatusUnauthorized && strings.Contains(text, "header is required"):
		return noKey // (with ANTHROPIC_BASE_URL set the SDK asks without one)
	case api.StatusCode == http.StatusUnauthorized:
		return "The key for Claude is not accepted: " + text + ". Set another one with the command “Agent: Set the Key for Claude”."
	case string(api.Type()) == "overloaded_error":
		return "The model is overloaded"
	case api.StatusCode == http.StatusTooManyRequests:
		return "Too many requests: " + text
	}
	if api.RequestID != "" {
		text += " (request " + api.RequestID + ")"
	}
	return text
}
