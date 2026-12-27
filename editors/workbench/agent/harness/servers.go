package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"iter"
	"maps"
	"os"
	"path/filepath"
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
	all      []*server       // by name
	starting int             // so many are not up yet
	up       chan struct{}   // closed when all are
	always   map[string]bool // tools that the person allowed for good: "server/tool"
	isClosed bool
}

type server struct {
	name   string
	set    serverConfig
	status string
	auth   string
	client *mcp.ClientSession // nil: it is not there
	tools  []*mcp.Tool
	things []*mcp.Resource
	kinds  []*mcp.ResourceTemplate
	calls  []*turn // that wait for it, the latest last
}

func newServers(set map[string]serverConfig, a *agent) *servers {
	s := &servers{a: a, up: make(chan struct{}), always: map[string]bool{}}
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
	if raw, err := os.ReadFile(s.allowedFile()); err == nil {
		var list []string
		if json.Unmarshal(raw, &list) == nil {
			for _, key := range list {
				s.always[key] = true
			}
		}
	}
	return s
}

func (s *servers) allowedFile() string {
	return filepath.Join(filepath.Dir(s.a.set.Sessions), "allowed-tools.json")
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
	ctx, cancel := context.WithTimeout(context.Background(), one.set.StartupTimeout())
	defer cancel()
	way, client, err := s.dial(ctx, one)
	said := protocol.McpStartupUpdate{Server: one.name, Status: protocol.McpStartupReady}
	s.mu.Lock()
	switch {
	case s.isClosed:
		if client != nil {
			defer client.Close()
		}
	case err != nil:
		one.status, said.Status = protocol.McpServerFailed, protocol.McpStartupFailed
		said.Error = fmt.Sprintf("The MCP server `%s` did not start: %v", one.name, err)
		if errors.Is(err, context.DeadlineExceeded) {
			said.Error = fmt.Sprintf("The MCP server `%s` did not start within %s. `startup_timeout_sec` gives it more time.", one.name, one.set.StartupTimeout())
		}
		if mcpconn.IsAuthError(err) {
			one.status, one.auth = protocol.McpServerAuthRequired, protocol.McpAuthNotLoggedIn
			said.Error = fmt.Sprintf("The MCP server `%s` wants a sign-in: %v. Give it its token with `bearer_token_env_var` or `headers`.", one.name, err)
		}
	default:
		one.client, one.status = client, protocol.McpServerConnected
		go s.watch(one, client, way)
	}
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

// watch says so when a server ends on its own.
func (s *servers) watch(one *server, client *mcp.ClientSession, way *mcpconn.Transport) {
	err := client.Wait()
	s.mu.Lock()
	isNews := !s.isClosed && one.client == client
	if isNews {
		one.client, one.status = nil, protocol.McpServerFailed
	}
	s.mu.Unlock()
	if isNews {
		s.a.say(protocol.Warning{Message: fmt.Sprintf("The MCP server `%s` ended: %v", one.name, way.Ended(err))})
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

// tools are those of all servers that are there, by name.
func (s *servers) tools() []*tool {
	s.mu.Lock()
	defer s.mu.Unlock()
	var out []*tool
	names := map[string]bool{}
	for _, one := range s.all {
		if one.client == nil {
			continue
		}
		for _, x := range one.tools {
			name := notInNames.ReplaceAllString("mcp__"+one.name+"__"+x.Name, "_")
			name = name[:min(len(name), 128)]
			schema, err := json.Marshal(x.InputSchema)
			if err != nil || names[name] {
				continue
			}
			names[name] = true
			about := x.Description
			if about == "" {
				about = titled(x)
			}
			out = append(out, &tool{name: name, about: about, schema: schema, run: func(t *turn, c call) (result, error) { return s.call(t, one, x, c) }})
		}
	}
	slices.SortStableFunc(out, func(a, b *tool) int { return strings.Compare(a.name, b.name) })
	return out
}

// elicit asks the person on behalf of a server.
func (t *turn) elicit(q protocol.ElicitationRequest) (protocol.ResolveElicitation, bool) {
	q.RequestID = t.a.nextID("asked")
	op, ok := t.a.ask(t.ctx, q.ServerName+"\x00"+q.RequestID, q)
	if !ok {
		return protocol.ResolveElicitation{}, false
	}
	return op.(protocol.ResolveElicitation), true
}

// call runs a tool of a server. The person is asked first, but for one that
// only reads, as its server says.
func (s *servers) call(t *turn, one *server, x *mcp.Tool, c call) (result, error) {
	key := one.name + "/" + x.Name
	s.mu.Lock()
	client, isAllowed := one.client, s.always[key]
	s.mu.Unlock()
	if client == nil {
		return failed("The server %s is not there any more.", one.name), nil
	}
	s.a.mu.Lock()
	isAllowed = isAllowed || s.a.allow.tools[key] || (x.Annotations != nil && x.Annotations.ReadOnlyHint)
	s.a.mu.Unlock()
	if !isAllowed {
		answer, ok := t.elicit(protocol.ElicitationRequest{
			ServerName: one.name, Message: fmt.Sprintf("Allow %q of the MCP server %s?", x.Name, one.name), Kind: protocol.ElicitationToolCall,
			ToolParams: paramsOf(x, c.input), Persist: []string{protocol.PersistSession, protocol.PersistAlways},
		})
		switch {
		case !ok:
			return wrong("The person stopped you before they answered. The tool did not run."), errStopped
		case answer.Action != protocol.ElicitationAccept:
			return wrong("The person said no to this call. The tool did not run."), nil
		case answer.Persist == protocol.PersistSession:
			s.a.mu.Lock()
			s.a.allow.tools[key] = true
			s.a.mu.Unlock()
		case answer.Persist == protocol.PersistAlways:
			s.allowAlways(key)
		}
	}
	return t.show(one.name, x.Name, c.input, func() (result, string) {
		s.mu.Lock()
		one.calls = append(one.calls, t)
		s.mu.Unlock()
		defer func() {
			s.mu.Lock()
			if i := slices.Index(one.calls, t); i >= 0 {
				one.calls = slices.Delete(one.calls, i, i+1)
			}
			s.mu.Unlock()
		}()
		ctx, cancel := context.WithTimeout(context.WithValue(t.ctx, turnKey{}, t), one.set.ToolTimeout())
		defer cancel()
		out, err := client.CallTool(ctx, &mcp.CallToolParams{Name: x.Name, Arguments: c.input})
		switch {
		case t.ctx.Err() != nil:
			err = errors.New("The person stopped you while this ran.")
		case errors.Is(ctx.Err(), context.DeadlineExceeded):
			err = fmt.Errorf("no answer within %s (`tool_timeout_sec` gives it more time)", one.set.ToolTimeout())
		}
		if err != nil {
			return wrong(err.Error()), err.Error()
		}
		r, text := resultOf(out)
		return r, text
	})
}

type turnKey struct{}

// show runs a tool that the page shows as a call, with what comes of it.
func (t *turn) show(server, name string, input json.RawMessage, work func() (result, string)) (result, error) {
	id := t.a.nextID("tool")
	t.setStatus("")
	var short bytes.Buffer
	if json.Compact(&short, input) != nil || short.String() == "{}" {
		short.Reset()
	}
	t.a.tell(protocol.ToolCallBegin{CallID: id, Server: server, Tool: name, Arguments: short.String()})
	began := time.Now()
	r, text := work()
	t.a.tell(protocol.ToolCallEnd{CallID: id, Result: cutText(text, 16_000), IsError: r.isError, DurationMs: time.Since(began).Milliseconds()})
	return r, nil
}

func (s *servers) allowAlways(key string) {
	s.mu.Lock()
	s.always[key] = true
	raw, _ := json.MarshalIndent(slices.Sorted(maps.Keys(s.always)), "", "  ")
	s.mu.Unlock()
	path := s.allowedFile()
	err := os.MkdirAll(filepath.Dir(path), 0o700)
	if err == nil {
		err = os.WriteFile(path, append(raw, '\n'), 0o600)
	}
	if err != nil {
		s.a.say(protocol.Warning{Message: "“Always” holds only until the end of this program: " + err.Error()})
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

// paramsOf shows the input of a call, in its order.
func paramsOf(x *mcp.Tool, input json.RawMessage) []protocol.ElicitationParam {
	var schema struct {
		Properties map[string]struct{ Title string }
	}
	if raw, err := json.Marshal(x.InputSchema); err == nil {
		_ = json.Unmarshal(raw, &schema)
	}
	in := json.NewDecoder(bytes.NewReader(input))
	if start, err := in.Token(); err != nil || start != json.Delim('{') {
		return nil
	}
	var out []protocol.ElicitationParam
	for in.More() {
		name, err := in.Token()
		if err != nil {
			return out
		}
		key, _ := name.(string)
		var value json.RawMessage
		if in.Decode(&value) != nil {
			return out
		}
		out = append(out, protocol.ElicitationParam{Name: key, DisplayName: schema.Properties[key].Title, Value: value})
	}
	return out
}

func textOf(text string) json.RawMessage {
	raw, _ := json.Marshal(text)
	return raw
}

// formOf lets a server ask the person something while one of its tools runs.
func (s *servers) formOf(one *server, way *mcpconn.Transport) func(context.Context, *mcp.ElicitRequest) (*mcp.ElicitResult, error) {
	return func(ctx context.Context, q *mcp.ElicitRequest) (*mcp.ElicitResult, error) {
		t, _ := ctx.Value(turnKey{}).(*turn)
		if t == nil { // an older server does not say which call it is for: the latest
			s.mu.Lock()
			if n := len(one.calls); n > 0 {
				t = one.calls[n-1]
			}
			s.mu.Unlock()
		}
		if t == nil || q.Params.Mode == "url" {
			return &mcp.ElicitResult{Action: "cancel"}, nil
		}
		answer, ok := t.elicit(protocol.ElicitationRequest{ServerName: one.name, Message: q.Params.Message, RequestedSchema: way.OrderedSchema(q.Params.RequestedSchema)})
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
