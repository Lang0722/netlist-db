package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/backend/mcpconn"
	"agenttui/protocol"
)

// The parser of simulation results comes with this program: an MCP server in
// Python (third_party/spice_result_parser). What tools it has is in a file
// beside it. So the model knows them from the start, and the server runs only
// from the first call on: most conversations need no result of a simulation.

const (
	resultServer = "spice"          // its name, for the model and on the page
	mostParse    = 30 * time.Minute // for one call: a result can have many GB
)

type parser struct {
	a     *agent
	set   mcpconn.ServerConfig
	tools []*mcp.Tool
	start time.Duration // for Python to start at most, from a slow disk

	mu       sync.Mutex
	client   *mcp.ClientSession // nil: it does not run
	way      *mcpconn.Transport
	isClosed bool
	ending   sync.WaitGroup
}

// openParser finds the parser in its folder. nil: there is none, or the
// person has a server of this name: theirs takes its place, and with
// `"enabled": false` nothing does.
func openParser(a *agent) (*parser, error) {
	folder := a.set.Results
	if _, isTheirs := a.set.Servers[resultServer]; folder == "" || isTheirs {
		return nil, nil
	}
	raw, err := os.ReadFile(filepath.Join(folder, "tools.json"))
	if err != nil {
		return nil, plain(err)
	}
	p := &parser{a: a, set: mcpconn.ServerConfig{Command: filepath.Join(folder, "srp-mcp")}, start: time.Minute}
	if err := json.Unmarshal(raw, &p.tools); err != nil {
		return nil, fmt.Errorf("tools.json: %w", err)
	}
	for _, one := range cleanEnv() { // all of it: WaveView, which it can start, may need any
		name, _, _ := strings.Cut(one, "=")
		p.set.EnvVars = append(p.set.EnvVars, name)
	}
	return p, nil
}

// toolbox are its tools. extract does not say that it only reads, because it
// can write a file. It asks for that itself (see ready).
func (p *parser) toolbox() []*tool {
	var out []*tool
	for _, x := range p.tools {
		schema, _ := json.Marshal(x.InputSchema)
		out = append(out, &tool{name: toolName(resultServer, x.Name), about: x.Description, schema: schema, isLook: onlyReads(x) || x.Name == "extract",
			run: func(t *turn, c call) (result, error) { return p.call(t, x, c) }})
	}
	return out
}

func (p *parser) status() protocol.McpServerStatus {
	p.mu.Lock()
	defer p.mu.Unlock()
	out := protocol.McpServerStatus{Name: resultServer, Status: protocol.McpServerNotStarted, Auth: protocol.McpAuthUnsupported}
	if p.client != nil {
		out.Status = protocol.McpServerConnected
	}
	for _, x := range p.tools {
		out.Tools = append(out.Tools, protocol.McpTool{Name: x.Name, Title: titled(x), Description: x.Description})
	}
	return out
}

func (p *parser) call(t *turn, x *mcp.Tool, c call) (result, error) {
	input, file, refusal, err := p.ready(t, x, c.input)
	if refusal != "" {
		return wrong(refusal), err
	}
	return t.show(resultServer, x.Name, c.input, func() (result, string) {
		out, err := p.run(t, x.Name, input, file)
		if err != nil {
			return wrong(err.Error()), err.Error()
		}
		for _, one := range out.Content { // (its JSON comes with a line for each number)
			if one, ok := one.(*mcp.TextContent); ok {
				one.Text = file.told(dense(one.Text))
			}
		}
		if filepath.Ext(file.target) == ".png" && !out.IsError && p.a.bench != nil && p.a.bench.show(t.ctx, file.target) {
			out.Content = append(out.Content, &mcp.TextContent{Text: "(The person sees the plot now, beside the schematic.)"})
		}
		return resultOf(out)
	})
}

// ready asks the person where that is needed, and completes the input: the
// server gets full paths, and always the name of the file that it is to write,
// so that this is the one that the person has said yes to.
func (p *parser) ready(t *turn, x *mcp.Tool, input json.RawMessage) (full json.RawMessage, file draft, refusal string, err error) {
	input, files := withFull(input, []string{"path", "dest"}, p.a.full)
	given := map[string]json.RawMessage{}
	_ = json.Unmarshal(input, &given)
	text := func(name string) (out string) { _ = json.Unmarshal(given[name], &out); return out }

	path, dest := text("path"), text("dest")
	if len(files) == 0 || path == "" {
		return nil, file, "`path` has to name the file with the results.", nil
	}
	if refusal, err = t.mayRead(path); refusal != "" {
		return nil, file, refusal, err
	}
	engine := text("engine")
	if engine == "" { // then the parser takes the one that their environment names
		engine = strings.TrimSpace(os.Getenv("SRP_ENGINE"))
	}
	if engine == "waveview" {
		if refusal, err = t.mayStart("WaveView", "It reads the results in place of our own parser, and takes a licence while it runs."); refusal != "" {
			return nil, file, refusal, err
		}
	}
	kind := text("output")
	switch {
	case onlyReads(x):
	case x.Name != "extract": // of a newer parser
		if refusal, err = t.mayCall(resultServer, x, input); refusal != "" {
			return nil, file, refusal, err
		}
	case kind != "" && kind != "text" && kind != "summary": // csv, npz and png, or what a newer parser writes
		if dest == "" { // as the parser itself calls it
			end := filepath.Ext(path)
			dest = strings.TrimSuffix(path, end) + "_" + strings.TrimPrefix(end, ".") + "_traces." + kind
		}
		if filepath.Ext(dest) != "."+kind || filepath.Ext(real(dest)) != "."+kind { // (nor can it take the place of a netlist)
			return nil, file, fmt.Sprintf("`dest` has to end with .%s, and so has the file that it leads to if it is a link.", kind), nil
		}
		if real(dest) == real(path) { // (the parser would refuse that itself, but it gets the name of the draft)
			return nil, file, "`dest` is the file with the results. Give the new one another name.", nil
		}
		if refusal, err = t.mayWrite(dest); refusal != "" {
			return nil, file, refusal, err
		}
		file = draftOf(dest)
		given["dest"], _ = jsonOf(file.name())
		input, _ = jsonOf(given)
	}
	return input, file, "", nil
}

// run asks the server, and starts it if it does not run. While it reads a file
// it hears nothing: so what does not come to its end is ended with the server.
func (p *parser) run(t *turn, name string, input json.RawMessage, file draft) (*mcp.CallToolResult, error) {
	ctx, cancel := context.WithTimeout(t.ctx, mostParse)
	defer cancel()
	client, way, err := p.open(ctx)
	switch {
	case t.ctx.Err() != nil:
		return nil, errors.New("The person stopped you before this ran.")
	case errors.Is(err, context.DeadlineExceeded):
		err = fmt.Errorf("it did not start within %s", p.start)
		fallthrough
	case err != nil:
		return nil, fmt.Errorf("The parser of simulation results cannot run: %w", err)
	}
	out, err := client.CallTool(ctx, &mcp.CallToolParams{Name: name, Arguments: input})
	if err == nil && out.IsError {
		file.drop()
		return out, nil
	}
	if err == nil {
		return out, file.done()
	}
	p.stop(file.drop)
	switch {
	case t.ctx.Err() != nil:
		return nil, errors.New("The person stopped you while this ran.")
	case ctx.Err() != nil:
		return nil, fmt.Errorf("The parser had no answer within %s. Ask for less: fewer traces, a shorter part.", mostParse)
	}
	return nil, fmt.Errorf("The parser ended: %w", way.Explain(err))
}

func (p *parser) open(ctx context.Context) (*mcp.ClientSession, *mcpconn.Transport, error) {
	p.mu.Lock()
	client, way := p.client, p.way
	p.mu.Unlock()
	if client != nil {
		return client, way, nil
	}
	ctx, cancel := context.WithTimeout(ctx, p.start)
	defer cancel()
	// It has a folder of its own, for what WaveView writes for it: who is ended does not put that away.
	set, own := p.set, ""
	if folder, err := os.MkdirTemp("", "circuit-agent-results-"); err == nil {
		own = folder
		set.Cwd, set.Env = own, map[string]string{"TMPDIR": own}
	}
	way, err := set.Transport(nil)
	if err == nil {
		client, err = mcp.NewClient(&mcp.Implementation{Name: "circuit-agent", Version: version}, nil).Connect(ctx, way, nil)
		err = way.Explain(err)
	}
	if err != nil {
		_ = os.RemoveAll(own)
		return nil, nil, err
	}
	p.mu.Lock()
	defer p.mu.Unlock()
	p.ending.Go(func() { p.watch(client, own) })
	if p.isClosed {
		client.Close()
		return nil, nil, errors.New("this program ends")
	}
	p.client, p.way = client, way
	return client, way, nil
}

// watch waits for the end of a server, which can also come on its own.
func (p *parser) watch(client *mcp.ClientSession, own string) {
	_ = client.Wait()
	p.mu.Lock()
	if p.client == client {
		p.client = nil
	}
	p.mu.Unlock()
	_ = os.RemoveAll(own)
}

// stop ends the server, which can take some seconds, and does then what has to
// wait for that. The next call starts another one.
func (p *parser) stop(then func()) {
	p.mu.Lock()
	client := p.client
	p.client = nil
	p.mu.Unlock()
	p.ending.Go(func() {
		if client != nil {
			client.Close()
		}
		then()
	})
}

// close ends it for good, and waits for that.
func (p *parser) close() {
	p.mu.Lock()
	p.isClosed = true
	p.mu.Unlock()
	p.stop(func() {})
	p.ending.Wait()
}

// dense writes JSON without the spaces and lines that it was laid out with.
func dense(text string) string {
	var out bytes.Buffer
	if !strings.HasPrefix(text, "{") || json.Compact(&out, []byte(text)) != nil {
		return text
	}
	return out.String()
}
