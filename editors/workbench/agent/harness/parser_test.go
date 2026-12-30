package main

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/backend/mcpconn"
	"agenttui/protocol"
)

// likeParser stands in for the parser of simulation results, with two of its
// tools. Each answer names the process, so that a test sees a new one. While
// it reads `slow.tr0` it hears nothing, as the real one.
func likeParser() {
	s := mcp.NewServer(&mcp.Implementation{Name: "spice-result-parser", Version: "1"}, nil)
	for _, x := range parserTools() {
		s.AddTool(x, func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
			var in struct{ Path, Output, Dest string }
			_ = json.Unmarshal(q.Params.Arguments, &in)
			switch filepath.Base(in.Path) {
			case "slow.tr0":
				time.Sleep(time.Minute)
			case "ends.tr0":
				fmt.Fprintln(os.Stderr, "MemoryError")
				os.Exit(3)
			}
			text := fmt.Sprintf("{\n  \"pid\": %d,\n  \"path\": %q,\n  \"dest\": %q\n}", os.Getpid(), in.Path, in.Dest)
			return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: text}}}, nil
		})
	}
	_ = s.Run(context.Background(), &mcp.StdioTransport{})
}

func parserTools() []*mcp.Tool {
	schema := func(more string) json.RawMessage {
		return json.RawMessage(`{"type":"object","required":["path"],"properties":{"path":{"type":"string"},"engine":{"type":"string"}` + more + `}}`)
	}
	return []*mcp.Tool{
		{Name: "list_traces", Description: "What a result holds", InputSchema: schema(""), Annotations: &mcp.ToolAnnotations{ReadOnlyHint: true}},
		{Name: "extract", Description: "Read traces", InputSchema: schema(`,"output":{"type":"string"},"dest":{"type":"string"}`)},
	}
}

// withParser puts it where the plugin has the real one.
func withParser(t *testing.T) func(*settings) {
	folder := t.TempDir()
	raw, _ := json.Marshal(parserTools())
	write(t, filepath.Join(folder, "tools.json"), string(raw))
	write(t, filepath.Join(folder, "srp-mcp"), "#!/bin/sh\nAS_PARSER=1 exec '"+os.Args[0]+"'\n")
	if err := os.Chmod(filepath.Join(folder, "srp-mcp"), 0o755); err != nil {
		t.Fatal(err)
	}
	return func(set *settings) { set.Results = folder }
}

type parsed struct {
	Pid        int
	Path, Dest string
}

func parsedOf(t *testing.T, text string) (out parsed) {
	t.Helper()
	if err := json.Unmarshal([]byte(text), &out); err != nil || strings.Contains(text, "\n") {
		t.Errorf("the tool says %q", text)
	}
	return out
}

// asks lets the model use a tool, and answers the question that comes up.
func asks(t *testing.T, p *page, name, input, action, persist string) (question, got string) {
	t.Helper()
	p.model.then(replied{parts: []part{uses("t", name, input)}}, replied{parts: []part{says("Done.")}})
	p.says("Use it")
	q := next[protocol.ElicitationRequest](p)
	p.do(protocol.ResolveElicitation{ServerName: q.ServerName, RequestID: q.RequestID, Action: action, Persist: persist})
	next[protocol.TaskComplete](p)
	return q.Message, results(t, p)[0]
}

func TestParser(t *testing.T) {
	t.Parallel()
	p := newPage(t, withParser(t))
	cwd := p.set.Cwd
	status := func() string {
		p.do(protocol.ListMcpServers{})
		for _, one := range next[protocol.McpServerList](p).Servers {
			if one.Name == "spice" && len(one.Tools) == 2 {
				return one.Status
			}
		}
		return "none"
	}
	if got := status(); got != protocol.McpServerNotStarted {
		t.Errorf("before the first call it is %q", got)
	}
	got := use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`, "mcp__spice__extract", `{"path":"ldo.tr0"}`)
	one, other := parsedOf(t, got[0]), parsedOf(t, got[1])
	if one.Path != filepath.Join(cwd, "ldo.tr0") || other.Dest != "" || one.Pid != other.Pid {
		t.Errorf("the tools were asked for %+v and %+v", one, other)
	}
	if got := status(); got != protocol.McpServerConnected {
		t.Errorf("after the first call it is %q", got)
	}
	first := p.model.questions()[0]
	has(t, string(first.System), "# Results of simulations")

	// What ends is started again.
	got = use(t, p, "mcp__spice__list_traces", `{"path":"ends.tr0"}`, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`)
	has(t, got[0], "The parser ended", "MemoryError")
	if again := parsedOf(t, got[1]); again.Pid == one.Pid {
		t.Error("it is still the same one")
	}

	// So is one that the person did not want to wait for.
	p.model.then(replied{parts: []part{uses("t", "mcp__spice__list_traces", `{"path":"slow.tr0"}`)}})
	p.says("Use it")
	next[protocol.ToolCallBegin](p)
	began := time.Now()
	p.do(protocol.Interrupt{})
	next[protocol.TurnAborted](p)
	got = use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`)
	last := parsedOf(t, got[0])
	if last.Path == "" || time.Since(began) > 10*time.Second {
		t.Errorf("after a stop it took %s", time.Since(began))
	}
	p.in.Close()
	p.end <- <-p.end // (what cleans up waits for it, too)
	for _, pid := range []int{one.Pid, last.Pid} {
		if err := syscall.Kill(pid, 0); err != syscall.ESRCH {
			t.Errorf("the parser %d is still there: %v", pid, err)
		}
	}
}

// Before it writes a file, or starts a program, the person is asked.
func TestParserAsks(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	place := withParser(t)
	p := newPage(t, func(set *settings) { place(set); set.Workbench = bench.path })
	cwd := p.set.Cwd
	const extract = "mcp__spice__extract"
	plot := filepath.Join(cwd, "ldo_tr0_traces.png")

	question, got := asks(t, p, extract, `{"path":"ldo.tr0","output":"png"}`, protocol.ElicitationDecline, "")
	has(t, question, plot)
	has(t, got, "The person said no. Nothing was written.")
	write(t, plot, "the one of yesterday")
	question, got = asks(t, p, extract, `{"path":"ldo.tr0","output":"png"}`, protocol.ElicitationAccept, "")
	has(t, question, "It takes the place of the one that is there.")
	first, seen, _ := strings.Cut(got, "\n")
	if parsedOf(t, first).Dest != plot || !strings.Contains(seen, "The person sees the plot now") {
		t.Errorf("the tool says %q", got)
	}
	question, got = asks(t, p, extract, `{"path":"ldo.ac0","output":"csv","dest":"tables/ldo.csv"}`, protocol.ElicitationAccept, protocol.PersistSession)
	has(t, question, "“For this session” allows all of "+filepath.Join(cwd, "tables/*.csv"))
	if dest := parsedOf(t, got).Dest; dest != filepath.Join(cwd, "tables/ldo.csv") {
		t.Errorf("it writes %q", dest)
	}
	all := use(t, p, extract, `{"path":"ldo.ac0","output":"csv","dest":"tables/other.csv"}`, extract, `{"path":"ldo.ac0","output":"csv","dest":"ldo.sp"}`)
	if parsedOf(t, all[0]).Dest == "" || !strings.Contains(all[1], "`dest` has to end with .csv.") {
		t.Errorf("the tools say %q", all)
	}
	question, _ = asks(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0","engine":"waveview"}`, protocol.ElicitationAccept, protocol.PersistSession)
	has(t, question, "Start WaveView?", "licence")
	use(t, p, extract, `{"path":"ldo.tr0","engine":"waveview"}`) // (no further question)

	// Whoever lets the agent change their files is not asked for a plot there.
	p.lets(modeEdit)
	use(t, p, extract, `{"path":"new.tr0","output":"png"}`)
	question, _ = asks(t, p, extract, `{"path":"new.tr0","output":"png","dest":".git/a.png"}`, protocol.ElicitationDecline, "")
	has(t, question, ".git/a.png")

	p.lets(modeRead)
	all = use(t, p, extract, `{"path":"ldo.tr0"}`, extract, `{"path":"ldo.tr0","output":"csv","dest":"tables/other.csv"}`, extract, `{"path":"ldo.tr0","engine":"waveview"}`)
	if parsedOf(t, all[0]).Path == "" || !strings.Contains(all[1], "only look") || !strings.Contains(all[2], "only look") {
		t.Errorf("when it may only look the tools say %q", all)
	}
}

// The parser takes the engine that the environment names, when the model names
// none: that is no way around the question.
func TestParserAsksForTheirEngine(t *testing.T) {
	t.Setenv("SRP_ENGINE", " waveview ")
	p := newPage(t, withParser(t))
	question, got := asks(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`, protocol.ElicitationDecline, "")
	has(t, question, "Start WaveView?")
	has(t, got, "It was not started.")
	use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0","engine":"python"}`) // (no question)
	p.lets(modeRead)
	if all := use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`); !strings.Contains(all[0], "only look") {
		t.Errorf("when it may only look the tool says %q", all)
	}
}

// A server of the person with this name takes its place, and one that is
// switched off leaves none.
func TestParserOfTheirOwn(t *testing.T) {
	t.Parallel()
	place := withParser(t)
	p := newPage(t, func(set *settings) {
		place(set)
		set.Servers = map[string]serverConfig{"spice": {ServerConfig: mcpconn.ServerConfig{Enabled: new(bool)}}}
	})
	if got := use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`); !strings.Contains(got[0], "There is no tool") {
		t.Errorf("the tool says %q", got)
	}
	if strings.Contains(string(p.model.questions()[0].System), "# Results of simulations") {
		t.Error("the model is told of tools that are not there")
	}
}
