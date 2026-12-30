package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"slices"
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
	mostStart    = time.Minute      // for Python to start, from a slow disk
	mostParse    = 30 * time.Minute // for one call: a result can have many GB
)

type parser struct {
	a     *agent
	set   mcpconn.ServerConfig
	tools []*mcp.Tool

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
	p := &parser{a: a, set: mcpconn.ServerConfig{Command: filepath.Join(folder, "srp-mcp")}}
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
	input, plot, refusal, err := p.ready(t, x, c.input)
	if refusal != "" {
		return wrong(refusal), err
	}
	return t.show(resultServer, x.Name, c.input, func() (result, string) {
		out, err := p.run(t, x.Name, input)
		if err != nil {
			return wrong(err.Error()), err.Error()
		}
		for _, one := range out.Content { // (its JSON comes with a line for each number)
			if one, ok := one.(*mcp.TextContent); ok {
				one.Text = dense(one.Text)
			}
		}
		if plot != "" && !out.IsError && p.a.bench != nil && p.a.bench.show(t.ctx, plot) {
			out.Content = append(out.Content, &mcp.TextContent{Text: "(The person sees the plot now, beside the schematic.)"})
		}
		return resultOf(out)
	})
}

// ready asks the person where that is needed, and completes the input: the
// server gets full paths, and always the name of the file that it is to write,
// so that this is the one that the person has said yes to. `plot` is that
// file, if it is a picture.
func (p *parser) ready(t *turn, x *mcp.Tool, input json.RawMessage) (full json.RawMessage, plot, refusal string, err error) {
	input, files := withFull(input, []string{"path", "dest"}, p.a.full)
	given := map[string]json.RawMessage{}
	_ = json.Unmarshal(input, &given)
	text := func(name string) (out string) { _ = json.Unmarshal(given[name], &out); return out }

	path, dest := text("path"), text("dest")
	if len(files) == 0 || path == "" {
		return nil, "", "`path` has to name the file with the results.", nil
	}
	if refusal, err = t.mayRead(path); refusal != "" {
		return nil, "", refusal, err
	}
	engine := text("engine")
	if engine == "" { // then the parser takes the one that their environment names
		engine = strings.TrimSpace(os.Getenv("SRP_ENGINE"))
	}
	if engine == "waveview" {
		if refusal, err = t.mayStart("WaveView", "It reads the results in place of our own parser, and takes a licence while it runs."); refusal != "" {
			return nil, "", refusal, err
		}
	}
	kind := text("output")
	switch {
	case onlyReads(x):
	case x.Name != "extract": // of a newer parser
		if refusal, err = t.mayCall(resultServer, x, input); refusal != "" {
			return nil, "", refusal, err
		}
	case slices.Contains([]string{"csv", "npz", "png"}, kind):
		if dest == "" { // as the parser itself calls it
			end := filepath.Ext(path)
			dest = strings.TrimSuffix(path, end) + "_" + strings.TrimPrefix(end, ".") + "_traces." + kind
		}
		if filepath.Ext(dest) != "."+kind { // (nor can it take the place of a netlist)
			return nil, "", fmt.Sprintf("`dest` has to end with .%s.", kind), nil
		}
		if refusal, err = t.mayWrite(dest); refusal != "" {
			return nil, "", refusal, err
		}
		given["dest"] = textOf(dest)
		if kind == "png" {
			plot = dest
		}
		input, _ = jsonOf(given)
	}
	return input, plot, "", nil
}

// run asks the server, and starts it if it does not run. While it reads a file
// it hears nothing: so what does not come to its end is ended with the server.
func (p *parser) run(t *turn, name string, input json.RawMessage) (*mcp.CallToolResult, error) {
	ctx, cancel := context.WithTimeout(t.ctx, mostParse)
	defer cancel()
	client, way, err := p.open(ctx)
	if err != nil {
		if errors.Is(err, context.DeadlineExceeded) {
			err = fmt.Errorf("it did not start within %s", mostStart)
		}
		return nil, fmt.Errorf("The parser of simulation results cannot run: %w", err)
	}
	out, err := client.CallTool(ctx, &mcp.CallToolParams{Name: name, Arguments: input})
	if err == nil {
		return out, nil
	}
	p.stop(false)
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
	ctx, cancel := context.WithTimeout(ctx, mostStart)
	defer cancel()
	way, err := p.set.Transport(nil)
	if err != nil {
		return nil, nil, err
	}
	client, err = mcp.NewClient(&mcp.Implementation{Name: "circuit-agent", Version: version}, nil).Connect(ctx, way, nil)
	if err != nil {
		return nil, nil, way.Explain(err)
	}
	p.mu.Lock()
	defer p.mu.Unlock()
	if p.isClosed {
		client.Close()
		return nil, nil, errors.New("this program ends")
	}
	p.client, p.way = client, way
	return client, way, nil
}

// stop ends the server, which can take some seconds; the next call starts
// another one. isLast: there is none, and this waits until all have ended.
func (p *parser) stop(isLast bool) {
	p.mu.Lock()
	if client := p.client; client != nil {
		p.ending.Go(func() { client.Close() })
	}
	p.client, p.isClosed = nil, p.isClosed || isLast
	p.mu.Unlock()
	if isLast {
		p.ending.Wait()
	}
}

// dense writes JSON without the spaces and lines that it was laid out with.
func dense(text string) string {
	var out bytes.Buffer
	if !strings.HasPrefix(text, "{") || json.Compact(&out, []byte(text)) != nil {
		return text
	}
	return out.String()
}
