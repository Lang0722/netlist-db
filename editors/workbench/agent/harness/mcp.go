package main

import (
	"context"
	"encoding/json"
	"io"
	"log/slog"
	"os"
	"os/signal"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"
)

// The bridge gives the tools of the workbench to another agent, by MCP. The
// two can start in any order, and the window can be closed and opened again.

type bridged struct {
	path   string // of the socket; empty: the window that was opened last
	server *mcp.Server

	mu    sync.Mutex
	bench *workbench
}

func bridge(path string) error {
	if path == "" {
		path = os.Getenv("CIRCUIT_WORKBENCH")
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	b := &bridged{path: path}
	b.make()
	go b.follow(ctx)
	err := b.server.Run(ctx, &mcp.StdioTransport{})
	if ctx.Err() != nil || err == io.EOF {
		return nil
	}
	return err
}

func (b *bridged) make() {
	bench, _ := b.open()
	options := &mcp.ServerOptions{
		Logger: slog.New(slog.DiscardHandler),
		Capabilities: &mcp.ServerCapabilities{
			Tools:   &mcp.ToolCapabilities{ListChanged: true},
			Prompts: &mcp.PromptCapabilities{ListChanged: true},
		},
	}
	if bench != nil {
		options.Instructions = bench.about
	}
	b.server = mcp.NewServer(&mcp.Implementation{Name: "circuit-workbench", Title: "Circuit Workbench", Version: version}, options)
	if bench != nil {
		b.offer(bench)
	}
}

// open is the window that is there, or the next one.
func (b *bridged) open() (*workbench, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.bench != nil && !b.bench.isCut() {
		return b.bench, nil
	}
	path := b.path
	if path == "" {
		var err error
		if path, err = newestWorkbench(); err != nil {
			return nil, err
		}
	}
	bench, err := openWorkbench(path)
	if err == nil {
		b.bench = bench
	}
	return bench, err
}

// follow looks for a window while there is none.
func (b *bridged) follow(ctx context.Context) {
	var last *workbench
	b.mu.Lock()
	last = b.bench
	b.mu.Unlock()
	for {
		select {
		case <-ctx.Done():
			return
		case <-time.After(3 * time.Second):
		}
		if bench, err := b.open(); err == nil && bench != last {
			last = bench
			b.offer(bench)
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

func (b *bridged) offer(bench *workbench) {
	for _, x := range bench.tools {
		b.server.AddTool(&mcp.Tool{Name: x.name, Description: x.about, InputSchema: x.schema, Annotations: &mcp.ToolAnnotations{ReadOnlyHint: x.isLook}},
			func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
				input := q.Params.Arguments
				if len(input) == 0 {
					input = json.RawMessage("{}")
				}
				text, isError := "", true
				if err := x.check(input); err != nil {
					text = "The input does not fit the tool: " + err.Error()
				} else if now, err := b.open(); err != nil {
					text = err.Error()
				} else {
					input, _ = withFull(input, x.files, here)
					input, _ = withFull(input, x.writes, fullPath)
					text, isError = now.call(ctx, x.name, input)
				}
				return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: text}}, IsError: isError}, nil
			})
	}
	for _, p := range bench.prompts {
		b.server.AddPrompt(&mcp.Prompt{Name: p.Name, Description: p.Description, Arguments: []*mcp.PromptArgument{{Name: "about", Description: "What it is about, if not the selection"}}},
			func(ctx context.Context, q *mcp.GetPromptRequest) (*mcp.GetPromptResult, error) {
				text := p.Text
				if now, err := b.open(); err == nil {
					if facts := now.context(ctx); facts != "" {
						text = "<workbench>\n" + facts + "\n</workbench>\n\n" + text
					}
				}
				if about := strings.TrimSpace(q.Params.Arguments["about"]); about != "" {
					text += "\n\n" + about
				}
				return &mcp.GetPromptResult{Messages: []*mcp.PromptMessage{{Role: "user", Content: &mcp.TextContent{Text: text}}}}, nil
			})
	}
}
