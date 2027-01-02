package main

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"log/slog"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"syscall"
	"time"

	"github.com/modelcontextprotocol/go-sdk/jsonrpc"
	"github.com/modelcontextprotocol/go-sdk/mcp"
)

// The bridge gives the tools for the circuit to another agent, by MCP. They
// are those of the window of the workbench, about the netlist that is open
// there. While there is no window, the program netlist-mcp answers: it reads
// the files, and has the same tools but for what only a window can do. The
// agent and the window can start in any order, and the window can be closed
// and opened again.

type bridged struct {
	path   string // of the socket; empty: the window that was opened last
	server *mcp.Server

	mu      sync.Mutex
	bench   *workbench         // the window, or
	reader  *mcp.ClientSession // netlist-mcp: one of them answers, if there is one
	files   []*mcp.Tool        // those of netlist-mcp
	tools   []string           // the names of what the agent has now
	prompts []string
	isFiles bool   // these are the tools of netlist-mcp
	news    string // for the next answer: another one answers now
}

const (
	nowWindow = "(The Circuit Workbench was opened: the tools are about the netlist in its window now.)\n"
	nowFiles  = "(The window of the Circuit Workbench was closed: the tools read the files now. Open a netlist with circuit_open, or name its file in the argument netlist.)\n"
	// (behind what netlist-mcp says of itself)
	withWindow = "\n\nWhen the person opens the Circuit Workbench, the tools are about the netlist in its window, and can show things in its schematic, too."
)

func bridge(path string) error {
	if path == "" {
		path = os.Getenv("CIRCUIT_WORKBENCH")
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	b := &bridged{path: path}
	b.make(ctx)
	go b.follow(ctx)
	err := b.server.Run(ctx, &mcp.StdioTransport{})
	if ctx.Err() != nil || err == io.EOF {
		return nil
	}
	return err
}

func (b *bridged) make(ctx context.Context) {
	options := &mcp.ServerOptions{
		Logger: slog.New(slog.DiscardHandler),
		Capabilities: &mcp.ServerCapabilities{
			Tools:   &mcp.ToolCapabilities{ListChanged: true},
			Prompts: &mcp.PromptCapabilities{ListChanged: true},
		},
	}
	isThere, _ := b.find(ctx)
	if b.bench != nil {
		options.Instructions = b.bench.about
	} else if b.reader != nil {
		options.Instructions = b.reader.InitializeResult().Instructions + withWindow
	}
	b.server = mcp.NewServer(&mcp.Implementation{Name: "circuit-workbench", Title: "Circuit Workbench", Version: version}, options)
	if isThere {
		b.offer(ctx)
	}
}

// find looks for the one that answers: the window that is there, or the next
// one, or else netlist-mcp. It is true when the agent needs its tools.
func (b *bridged) find(ctx context.Context) (isOther bool, err error) {
	if b.bench != nil && !b.bench.isCut() {
		return false, nil
	}
	b.bench = nil
	path := b.path
	if path == "" {
		path, err = newestWorkbench()
	}
	if err == nil {
		b.bench, err = openWorkbench(path)
	}
	if err == nil {
		if b.reader != nil {
			go b.reader.Close()
			b.reader = nil
		}
		return true, nil
	}
	if b.reader != nil {
		return false, nil
	}
	if b.path != "" { // (this window alone is asked for)
		return false, err
	}
	reader, tools, none := openReader(ctx)
	if none != nil {
		return false, err
	}
	b.reader, b.files = reader, tools
	go func() {
		_ = reader.Wait()
		b.drop(reader)
	}()
	return !b.isFiles, nil
}

// drop gives up a netlist-mcp that has ended by itself: the next question
// starts another one.
func (b *bridged) drop(reader *mcp.ClientSession) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.reader == reader {
		b.reader = nil
	}
}

// openReader starts netlist-mcp, which stands beside this program, and asks
// for its tools: without them it is of no use, and the next question starts
// another one.
func openReader(ctx context.Context) (*mcp.ClientSession, []*mcp.Tool, error) {
	own, err := os.Executable()
	if err != nil {
		return nil, nil, err
	}
	cmd := exec.Command(filepath.Join(filepath.Dir(own), "netlist-mcp"))
	cmd.Stderr = os.Stderr
	ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	reader, err := mcp.NewClient(&mcp.Implementation{Name: "circuit-agent", Version: version}, nil).Connect(ctx, &mcp.CommandTransport{Command: cmd}, nil)
	if err != nil {
		return nil, nil, err
	}
	tools, err := collect(reader.Tools(ctx, nil))
	if err != nil {
		go reader.Close()
		return nil, nil, err
	}
	return reader, tools, nil
}

// offer gives the agent what the one that answers has, in place of what it had.
func (b *bridged) offer(ctx context.Context) {
	var tools []*mcp.Tool
	var prompts []benchPrompt
	news := nowFiles
	if b.isFiles = b.bench == nil; b.isFiles {
		tools = b.files
	} else {
		for _, x := range b.bench.tools {
			tools = append(tools, &mcp.Tool{Name: x.name, Description: x.about, InputSchema: x.schema, Annotations: &mcp.ToolAnnotations{ReadOnlyHint: x.isLook}})
		}
		prompts, news = b.bench.prompts, nowWindow
	}
	if len(b.tools) > 0 {
		b.news = news
	}
	var names, asks []string
	for _, x := range tools {
		b.server.AddTool(x, b.call)
		names = append(names, x.Name)
	}
	for _, p := range prompts {
		b.server.AddPrompt(&mcp.Prompt{Name: p.Name, Description: p.Description, Arguments: []*mcp.PromptArgument{{Name: "about", Description: "What it is about, if not the selection"}}}, b.prompt(p.Text))
		asks = append(asks, p.Name)
	}
	b.server.RemoveTools(without(b.tools, names)...)
	b.server.RemovePrompts(without(b.prompts, asks)...)
	b.tools, b.prompts = names, asks
}

func without(all, some []string) []string {
	return slices.DeleteFunc(slices.Clone(all), func(one string) bool { return slices.Contains(some, one) })
}

// now is the one that answers.
func (b *bridged) now(ctx context.Context) (*workbench, *mcp.ClientSession, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	isOther, err := b.find(ctx)
	if isOther {
		b.offer(ctx)
	}
	return b.bench, b.reader, err
}

// follow looks whether a window was opened or closed.
func (b *bridged) follow(ctx context.Context) {
	for {
		select {
		case <-ctx.Done():
			return
		case <-time.After(3 * time.Second):
			_, _, _ = b.now(ctx)
		}
	}
}

// here is the full path of a file in the folder where the agent runs this
// program. What is not there, the window may find from its own folder.
func here(path string) string {
	full := fullPath(path)
	if _, err := os.Stat(full); err == nil {
		return full
	}
	return path
}

func fullPath(path string) string {
	if full, err := filepath.Abs(path); err == nil {
		return full
	}
	return path
}

func (b *bridged) call(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
	input := q.Params.Arguments
	if len(input) == 0 {
		input = json.RawMessage("{}")
	}
	text, isError := b.answer(ctx, q.Params.Name, input)
	b.mu.Lock()
	text, b.news = b.news+text, ""
	b.mu.Unlock()
	return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: text}}, IsError: isError}, nil
}

func (b *bridged) answer(ctx context.Context, name string, input json.RawMessage) (text string, isError bool) {
	bench, reader, err := b.now(ctx)
	if err != nil {
		return err.Error(), true
	}
	if bench != nil {
		text, isError = bench.answer(ctx, name, input)
		if isError && bench.isCut() { // (it was closed just now)
			return b.answer(ctx, name, input)
		}
		return text, isError
	}
	r, err := reader.CallTool(ctx, &mcp.CallToolParams{Name: name, Arguments: input})
	var refused *jsonrpc.Error
	switch {
	case err == nil:
		return allText(r), r.IsError
	case errors.As(err, &refused):
		return refused.Message, true
	case ctx.Err() == nil:
		b.drop(reader)
		return "netlist-mcp has ended. The next call starts it again: open the netlist once more.", true
	}
	return err.Error(), true
}

// answer is that of the window to a call from another folder.
func (b *workbench) answer(ctx context.Context, name string, input json.RawMessage) (text string, isError bool) {
	i := slices.IndexFunc(b.tools, func(x *tool) bool { return x.name == name })
	if i < 0 {
		return "There is no tool " + name + " in the window.", true
	}
	if err := b.tools[i].check(input); err != nil {
		return "The input does not fit the tool: " + err.Error(), true
	}
	input, _ = withFull(input, b.tools[i].files, here)
	input, _ = withFull(input, b.tools[i].writes, fullPath)
	return b.call(ctx, name, input)
}

func allText(r *mcp.CallToolResult) string {
	var all []string
	for _, one := range r.Content {
		if one, ok := one.(*mcp.TextContent); ok {
			all = append(all, one.Text)
		}
	}
	return strings.Join(all, "\n")
}

func (b *bridged) prompt(text string) mcp.PromptHandler {
	return func(ctx context.Context, q *mcp.GetPromptRequest) (*mcp.GetPromptResult, error) {
		text := text
		if now, _, _ := b.now(ctx); now != nil {
			if facts := now.context(ctx); facts != "" {
				text = "<workbench>\n" + facts + "\n</workbench>\n\n" + text
			}
		}
		if about := strings.TrimSpace(q.Params.Arguments["about"]); about != "" {
			text += "\n\n" + about
		}
		return &mcp.GetPromptResult{Messages: []*mcp.PromptMessage{{Role: "user", Content: &mcp.TextContent{Text: text}}}}, nil
	}
}
