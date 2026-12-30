package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"iter"
	"maps"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/backend/mcpconn"
	"agenttui/protocol"
)

// The MCP servers that the person has set up give the model more tools. A
// server is asked for what it has when it starts.

type servers struct {
	a *agent

	mu       sync.Mutex
	all      []*server     // by name
	starting int           // so many are not up yet
	up       chan struct{} // closed when all are
	isClosed bool
}

type server struct {
	name   string
	set    serverConfig
	status string
	auth   string
	client *mcp.ClientSession // nil: it is not there
	way    *mcpconn.Transport // to it
	tools  []*mcp.Tool
	things []*mcp.Resource
	kinds  []*mcp.ResourceTemplate
	calls  []*serverCall // that wait for it, the latest last
}

func newServers(set map[string]serverConfig, a *agent) *servers {
	s := &servers{a: a, up: make(chan struct{})}
	for _, name := range slices.Sorted(maps.Keys(set)) {
		one := &server{name: name, set: set[name], status: protocol.McpServerNotStarted, auth: protocol.McpAuthUnsupported}
		if one.set.BearerTokenEnvVar != "" {
			one.auth = protocol.McpAuthBearerToken
		}
		if !one.set.IsEnabled() {
			one.status = protocol.McpServerDisabled
		} else {
			s.starting++
		}
		s.all = append(s.all, one)
	}
	if s.starting == 0 {
		close(s.up)
	}
	return s
}

func (s *servers) start() {
	for _, one := range s.all {
		if one.status == protocol.McpServerNotStarted {
			one.status = protocol.McpServerStarting
			s.a.say(protocol.McpStartupUpdate{Server: one.name, Status: protocol.McpStartupStarting})
		}
	}
	for _, one := range s.all {
		if one.status == protocol.McpServerStarting {
			go s.connect(one)
		}
	}
}

// ready waits until every server is up, or has failed.
func (s *servers) ready(ctx context.Context) error {
	select {
	case <-s.up:
		return nil
	case <-ctx.Done():
		return ctx.Err()
	}
}

func (s *servers) connect(one *server) {
	said := protocol.McpStartupUpdate{Server: one.name, Status: protocol.McpStartupReady}
	if _, _, err := s.open(context.Background(), one); err != nil {
		said.Status, said.Error = protocol.McpStartupFailed, err.Error()
	}
	s.mu.Lock()
	isQuiet := s.isClosed
	s.starting--
	if s.starting == 0 {
		close(s.up)
	}
	s.mu.Unlock()
	if !isQuiet {
		s.a.say(said)
	}
}

// open is the connection to a server. Where there is none, it is started: also
// one that has ended, which can be the fault of a single call.
func (s *servers) open(ctx context.Context, one *server) (*mcp.ClientSession, *mcpconn.Transport, error) {
	s.mu.Lock()
	client, way := one.client, one.way
	s.mu.Unlock()
	if client != nil {
		return client, way, nil
	}
	most := one.set.StartupTimeout()
	ctx, cancel := context.WithTimeout(ctx, most)
	defer cancel()
	way, client, err := s.dial(ctx, one)
	s.mu.Lock()
	defer s.mu.Unlock()
	switch {
	case mcpconn.IsAuthError(err):
		one.status, one.auth = protocol.McpServerAuthRequired, protocol.McpAuthNotLoggedIn
		return nil, nil, fmt.Errorf("The MCP server `%s` wants a sign-in: %w. Give it its token with `bearer_token_env_var` or `headers`.", one.name, err)
	case errors.Is(err, context.DeadlineExceeded):
		one.status = protocol.McpServerFailed
		return nil, nil, fmt.Errorf("The MCP server `%s` did not start within %s. `startup_timeout_sec` gives it more time.", one.name, most)
	case err != nil:
		one.status = protocol.McpServerFailed
		return nil, nil, fmt.Errorf("The MCP server `%s` did not start: %w", one.name, err)
	case s.isClosed:
		go client.Close()
		return nil, nil, errors.New("this program ends")
	}
	one.client, one.way, one.status = client, way, protocol.McpServerConnected
	go func() { s.drop(one, client, way.Ended(client.Wait())) }()
	return client, way, nil
}

func (s *servers) dial(ctx context.Context, one *server) (*mcpconn.Transport, *mcp.ClientSession, error) {
	if err := one.set.Validate(); err != nil {
		return nil, nil, err
	}
	way, err := one.set.Transport(nil)
	if err != nil {
		return nil, nil, err
	}
	client, err := mcp.NewClient(&mcp.Implementation{Name: "circuit-agent", Version: version}, &mcp.ClientOptions{
		ElicitationHandler:     s.formOf(one, way),
		ToolListChangedHandler: func(context.Context, *mcp.ToolListChangedRequest) { go s.look(one) },
		Capabilities:           &mcp.ClientCapabilities{},
	}).Connect(ctx, way, nil)
	if err != nil {
		return nil, nil, way.Explain(err)
	}
	tools, err := collect(client.Tools(ctx, nil))
	if err != nil {
		client.Close()
		return nil, nil, way.Explain(err)
	}
	var things []*mcp.Resource
	var kinds []*mcp.ResourceTemplate
	if can := client.InitializeResult().Capabilities; can != nil && can.Resources != nil { // only for the list of /mcp
		things, _ = collect(client.Resources(ctx, nil))
		kinds, _ = collect(client.ResourceTemplates(ctx, nil))
	}
	s.mu.Lock()
	one.tools, one.things, one.kinds = one.set.FilterTools(tools), things, kinds
	s.mu.Unlock()
	return way, client, nil
}

func collect[T any](all iter.Seq2[T, error]) ([]T, error) {
	var out []T
	for one, err := range all {
		if err != nil {
			return out, err
		}
		out = append(out, one)
	}
	return out, nil
}

// look asks a server again for its tools: they changed.
func (s *servers) look(one *server) {
	s.mu.Lock()
	client := one.client
	s.mu.Unlock()
	if client == nil {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	if tools, err := collect(client.Tools(ctx, nil)); err == nil {
		s.mu.Lock()
		one.tools = one.set.FilterTools(tools)
		s.mu.Unlock()
	}
}

// drop gives a connection up: the next call makes another one. Where the
// server ended on its own, the person hears why.
func (s *servers) drop(one *server, client *mcp.ClientSession, why error) {
	s.mu.Lock()
	isNews := !s.isClosed && one.client == client
	if isNews {
		one.client, one.status = nil, protocol.McpServerNotStarted
		go client.Close()
	}
	s.mu.Unlock()
	if isNews && why != nil {
		s.a.say(protocol.Warning{Message: fmt.Sprintf("The MCP server `%s` ended: %v", one.name, why)})
	}
}

func (s *servers) close() {
	s.mu.Lock()
	s.isClosed = true
	var clients []*mcp.ClientSession
	for _, one := range s.all {
		if one.client != nil {
			clients = append(clients, one.client)
			one.client = nil
		}
	}
	s.mu.Unlock()
	var all sync.WaitGroup
	for _, client := range clients {
		all.Go(func() { client.Close() })
	}
	all.Wait()
}

func (s *servers) list() protocol.McpServerList {
	s.mu.Lock()
	defer s.mu.Unlock()
	var out protocol.McpServerList
	for _, one := range s.all {
		status := protocol.McpServerStatus{Name: one.name, Status: one.status, Auth: one.auth}
		if one.client != nil {
			for _, x := range one.tools {
				status.Tools = append(status.Tools, protocol.McpTool{Name: x.Name, Title: titled(x), Description: x.Description})
			}
			for _, x := range one.things {
				status.Resources = append(status.Resources, protocol.McpResource{Name: x.Name, Title: x.Title, URI: x.URI})
			}
			for _, x := range one.kinds {
				status.ResourceTemplates = append(status.ResourceTemplates, protocol.McpResourceTemplate{Name: x.Name, Title: x.Title, URITemplate: x.URITemplate})
			}
		}
		out.Servers = append(out.Servers, status)
	}
	return out
}

func titled(x *mcp.Tool) string {
	if x.Title == "" && x.Annotations != nil {
		return x.Annotations.Title
	}
	return x.Title
}

var notInNames = regexp.MustCompile(`[^a-zA-Z0-9_-]+`)

// toolName is the name by which the model calls the tool of a server. It may
// have 64 characters: a longer one ends with a few that tell it from others.
func toolName(server, tool string) string {
	name := notInNames.ReplaceAllString("mcp__"+server+"__"+tool, "_")
	if len(name) > 64 {
		sum := sha256.Sum256([]byte(name))
		name = name[:55] + "_" + hex.EncodeToString(sum[:4])
	}
	return name
}

// tools are those of all servers that are there or were there, by name.
func (s *servers) tools() []*tool {
	s.mu.Lock()
	defer s.mu.Unlock()
	var out []*tool
	names := map[string]bool{}
	for _, one := range s.all {
		for _, x := range one.tools {
			name := toolName(one.name, x.Name)
			schema, err := json.Marshal(x.InputSchema)
			if err != nil || names[name] {
				continue
			}
			names[name] = true
			about := x.Description
			if about == "" {
				about = titled(x)
			}
			out = append(out, &tool{name: name, about: about, schema: schema, isLook: onlyReads(x), run: func(t *turn, c call) (result, error) { return s.call(t, one, x, c) }})
		}
	}
	slices.SortStableFunc(out, func(a, b *tool) int { return strings.Compare(a.name, b.name) })
	return out
}

// onlyReads is what a server says of its tool. Most say nothing.
func onlyReads(x *mcp.Tool) bool { return x.Annotations != nil && x.Annotations.ReadOnlyHint }

// call runs a tool of a server, if the person lets it.
func (s *servers) call(t *turn, one *server, x *mcp.Tool, c call) (result, error) {
	if refusal, err := t.mayCall(one.name, x, c.input); refusal != "" {
		return wrong(refusal), err
	}
	return t.show(one.name, x.Name, c.input, func() (result, string) {
		client, way, err := s.open(t.ctx, one)
		if t.ctx.Err() != nil {
			err = errors.New("The person stopped you before this ran.")
		}
		if err != nil {
			return wrong(err.Error()), err.Error()
		}
		now := &serverCall{t: t, most: one.set.ToolTimeout()}
		ctx, end := context.WithCancelCause(context.WithValue(t.ctx, callKey{}, now))
		now.end = time.AfterFunc(now.most, func() { end(context.DeadlineExceeded) })
		s.mu.Lock()
		one.calls = append(one.calls, now)
		s.mu.Unlock()
		defer func() {
			now.end.Stop()
			end(nil)
			s.mu.Lock()
			one.calls = slices.DeleteFunc(one.calls, func(x *serverCall) bool { return x == now })
			s.mu.Unlock()
		}()
		out, err := client.CallTool(ctx, &mcp.CallToolParams{Name: x.Name, Arguments: c.input})
		switch {
		case t.ctx.Err() != nil:
			err = errors.New("The person stopped you while this ran.")
		case errors.Is(context.Cause(ctx), context.DeadlineExceeded):
			err = fmt.Errorf("no answer within %s (`tool_timeout_sec` gives it more time)", now.most)
		case errors.Is(err, io.EOF): // it ended: the next call must not go to it any more
			err = way.Explain(err)
			s.drop(one, client, err)
		case err != nil && strings.Contains(err.Error(), "maximum line length"): // that is the end of the connection
			s.drop(one, client, nil)
			err = fmt.Errorf("the answer is larger than %s, which is too much: ask for less", sizeOf(mcp.DefaultMaxLineLength))
		}
		if err != nil {
			return wrong(err.Error()), err.Error()
		}
		r, text := resultOf(out)
		return r, text
	})
}

// A call that a server works on, for so long at most. While the server asks the
// person something, its time stands still: they may take as long as they like.
type serverCall struct {
	t    *turn
	most time.Duration
	end  *time.Timer

	mu   sync.Mutex
	open int // questions
}

type callKey struct{}

func (x *serverCall) elicit(q protocol.ElicitationRequest) (protocol.ResolveElicitation, bool) {
	x.asks(1)
	defer x.asks(-1)
	return x.t.elicit(q)
}

func (x *serverCall) asks(more int) {
	x.mu.Lock()
	defer x.mu.Unlock()
	if x.open += more; x.open > 0 {
		x.end.Stop()
	} else {
		x.end.Reset(x.most)
	}
}

// resultOf is what a server returned, for the model and for the page.
func resultOf(out *mcp.CallToolResult) (result, string) {
	r := result{isError: out.IsError}
	var shown []string
	say := func(text string) {
		shown = append(shown, text)
		r.content = append(r.content, textBlock(strings.ToValidUTF8(cutText(text, mostText), "\uFFFD")))
	}
	for _, one := range out.Content {
		switch one := one.(type) {
		case *mcp.TextContent:
			if one.Text != "" {
				say(one.Text)
			}
		case *mcp.ImageContent:
			switch one.MIMEType {
			case "image/png", "image/jpeg", "image/gif", "image/webp":
				shown = append(shown, fmt.Sprintf("(a picture, %s)", sizeOf(int64(len(one.Data)))))
				r.content = append(r.content, imageData(one.MIMEType, one.Data))
			default:
				say(fmt.Sprintf("(a picture that cannot be shown: %s)", one.MIMEType))
			}
		case *mcp.ResourceLink:
			say(strings.TrimSpace(one.Name + " " + one.URI))
		case *mcp.EmbeddedResource:
			if one.Resource != nil && one.Resource.Text != "" {
				say(one.Resource.Text)
			} else if one.Resource != nil {
				say(fmt.Sprintf("(%s, %s)", one.Resource.URI, sizeOf(int64(len(one.Resource.Blob)))))
			}
		default:
			say(fmt.Sprintf("(%T)", one))
		}
	}
	if len(r.content) == 0 && out.StructuredContent != nil {
		raw, _ := json.Marshal(out.StructuredContent)
		say(string(raw))
	}
	if len(r.content) == 0 {
		say("(nothing)")
	}
	return r, strings.Join(shown, "\n")
}

// formOf lets a server ask the person something while one of its tools runs.
func (s *servers) formOf(one *server, way *mcpconn.Transport) func(context.Context, *mcp.ElicitRequest) (*mcp.ElicitResult, error) {
	return func(ctx context.Context, q *mcp.ElicitRequest) (*mcp.ElicitResult, error) {
		now, _ := ctx.Value(callKey{}).(*serverCall)
		if now == nil { // an older server does not say which call it is for: the latest
			s.mu.Lock()
			if n := len(one.calls); n > 0 {
				now = one.calls[n-1]
			}
			s.mu.Unlock()
		}
		if now == nil || q.Params.Mode == "url" {
			return &mcp.ElicitResult{Action: "cancel"}, nil
		}
		answer, ok := now.elicit(protocol.ElicitationRequest{ServerName: one.name, Message: q.Params.Message, RequestedSchema: way.OrderedSchema(q.Params.RequestedSchema)})
		if !ok {
			return &mcp.ElicitResult{Action: "cancel"}, nil
		}
		switch answer.Action {
		case protocol.ElicitationAccept:
			content := map[string]any{}
			if len(answer.Content) > 0 {
				if err := json.Unmarshal(answer.Content, &content); err != nil {
					return nil, err
				}
			}
			return &mcp.ElicitResult{Action: "accept", Content: content}, nil
		case protocol.ElicitationDecline:
			return &mcp.ElicitResult{Action: "decline"}, nil
		}
		return &mcp.ElicitResult{Action: "cancel"}, nil
	}
}
