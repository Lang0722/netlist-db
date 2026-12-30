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
// tools and one of a newer version. Each answer names the process, so that a
// test sees a new one. While it reads `slow.tr0` it hears nothing, as the real
// one, and a file that it writes is not whole until it has the answer.
func likeParser() {
	s := mcp.NewServer(&mcp.Implementation{Name: "spice-result-parser", Version: "1"}, nil)
	for _, x := range parserTools() {
		s.AddTool(x, func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
			var in struct{ Path, Output, Dest string }
			_ = json.Unmarshal(q.Params.Arguments, &in)
			put := func(text string) {
				if in.Dest != "" {
					_ = os.MkdirAll(filepath.Dir(in.Dest), 0o755)
					_ = os.WriteFile(in.Dest, []byte(text), 0o644)
				}
			}
			put("half")
			switch filepath.Base(in.Path) {
			case "slow.tr0":
				time.Sleep(time.Minute)
			case "ends.tr0":
				fmt.Fprintln(os.Stderr, "MemoryError")
				os.Exit(3)
			case "odd.tr0":
				return &mcp.CallToolResult{IsError: true, Content: []mcp.Content{&mcp.TextContent{Text: "no such trace"}}}, nil
			case "last.tr0":
				time.AfterFunc(50*time.Millisecond, func() { os.Exit(0) })
			}
			put("whole")
			folder, _ := os.Getwd()
			text, _ := json.MarshalIndent(parsed{os.Getpid(), in.Path, in.Dest, folder, os.TempDir(), os.Getenv("OPENAI_API_KEY")}, "", "  ")
			return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: string(text)}}}, nil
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
		{Name: "convert", Description: "Of a newer version", InputSchema: schema("")},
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
	Folder     string // where it works
	Temporary  string
	Key        string // of the model: nothing to give to others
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
			if one.Name == "spice" && len(one.Tools) == 3 {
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
	if one.Folder == cwd || one.Temporary != one.Folder || one.Key != "" {
		t.Errorf("it has no place of its own, or the key: %+v", one)
	}
	if got := status(); got != protocol.McpServerConnected {
		t.Errorf("after the first call it is %q", got)
	}
	first := p.model.questions()[0]
	has(t, string(first.System), "# Results of simulations")

	// What ends is started again.
	got = use(t, p, "mcp__spice__list_traces", `{"path":"ends.tr0"}`, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`)
	has(t, got[0], "The parser ended", "MemoryError")
	again := parsedOf(t, got[1])
	if again.Pid == one.Pid {
		t.Error("it is still the same one")
	}

	// Also when nobody asks it anything.
	use(t, p, "mcp__spice__list_traces", `{"path":"last.tr0"}`)
	for end := time.Now().Add(5 * time.Second); status() != protocol.McpServerNotStarted; time.Sleep(20 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal("nobody sees that it ended")
		}
	}
	idle := parsedOf(t, use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`)[0])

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
	for _, x := range []parsed{one, again, idle, last} {
		if err := syscall.Kill(x.Pid, 0); err != syscall.ESRCH {
			t.Errorf("the parser %d is still there: %v", x.Pid, err)
		}
		if _, err := os.Stat(x.Folder); err == nil {
			t.Errorf("its folder %s is still there", x.Folder)
		}
	}
}

// A file that it writes takes the place of the one before when it is whole, and
// not before. Else half a table looks like all of it.
func TestParserIsStoppedWhileItWrites(t *testing.T) {
	t.Parallel()
	const extract = "mcp__spice__extract"
	p := newPage(t, withParser(t))
	p.lets(modeEdit)
	table := filepath.Join(p.set.Cwd, "ldo.csv")
	write(t, table, "yesterday")
	if err := os.Chmod(table, 0o640); err != nil {
		t.Fatal(err)
	}
	expect := func(files string) { // `*` stands for the mark of a file that is not whole
		t.Helper()
		var there []string
		for end := time.Now().Add(5 * time.Second); time.Now().Before(end); time.Sleep(20 * time.Millisecond) {
			there, _ = filepath.Glob(filepath.Join(p.set.Cwd, "*"))
			if fits, _ := filepath.Match(files, strings.ReplaceAll(strings.Join(there, " "), p.set.Cwd+"/", "")); fits {
				return
			}
		}
		t.Fatalf("there are %s, not %s", there, files)
	}
	for path, want := range map[string]string{"odd.tr0": "Error: no such trace", "ends.tr0": "The parser ended"} {
		has(t, use(t, p, extract, `{"path":"`+path+`","output":"csv","dest":"ldo.csv"}`)[0], want)
		expect("ldo.csv")
	}
	p.model.then(replied{parts: []part{uses("t", extract, `{"path":"slow.tr0","output":"csv","dest":"ldo.csv"}`)}})
	p.says("Use it")
	expect("ldo.csv ldo.unfinished-????.csv")
	p.do(protocol.Interrupt{})
	next[protocol.TurnAborted](p)
	expect("ldo.csv")
	if text := read(t, table); text != "yesterday" {
		t.Errorf("the table is %q", text)
	}
	got := use(t, p, extract, `{"path":"ldo.tr0","output":"csv","dest":"ldo.csv"}`)
	if info, err := os.Stat(table); err != nil || parsedOf(t, got[0]).Dest != table || read(t, table) != "whole" || info.Mode().Perm() != 0o640 {
		t.Errorf("the table is %q, and the tool says %s", read(t, table), got)
	}
}

// Some files are written in place: a new one would take away a link, or what
// another program holds.
func TestDrafts(t *testing.T) {
	t.Parallel()
	folder := real(t.TempDir())
	at := func(name string) string { return filepath.Join(folder, name) }
	for _, name := range []string{"old.csv", "locked.csv", "twice.csv"} {
		write(t, at(name), "yesterday")
	}
	for _, err := range []error{os.Chmod(at("locked.csv"), 0o444), os.Link(at("twice.csv"), at("other.csv")), os.Symlink("old.csv", at("link.csv")), os.Mkdir(at("folder.csv"), 0o755)} {
		if err != nil {
			t.Fatal(err)
		}
	}
	for name, want := range map[string]string{"new.csv": "new.csv", "old.csv": "old.csv", "link.csv": "old.csv", "locked.csv": "", "twice.csv": "", "folder.csv": "", "no.ending/new": "no.ending/new"} {
		d := draftOf(at(name))
		if (d.mark == "") != (want == "" || name == "no.ending/new") || want != "" && d.target != at(want) || d.told(d.name()) != d.target {
			t.Errorf("for %s it is %+v", name, d)
		}
	}
}

func TestParserDoesNotStart(t *testing.T) {
	t.Parallel()
	folder := t.TempDir()
	broken := newPage(t, func(set *settings) { set.Results = folder })
	has(t, broken.story(), "The tools for the results of simulations are not there", "tools.json")

	place := withParser(t)
	p := newPage(t, func(set *settings) {
		place(set)
		write(t, filepath.Join(set.Results, "srp-mcp"), "#!/bin/sh\nexec sleep 60\n")
	})
	p.a.parser.start = 200 * time.Millisecond
	has(t, use(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0"}`)[0], "cannot run: it did not start within 200ms")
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

	elsewhere := filepath.Join(t.TempDir(), "sram.tr0")
	write(t, elsewhere, "")
	question, got := asks(t, p, "mcp__spice__list_traces", `{"path":"`+elsewhere+`"}`, protocol.ElicitationDecline, "")
	has(t, question, "Read this file?", elsewhere)
	has(t, got, "you may not read it")
	question, got = asks(t, p, "mcp__spice__convert", `{"path":"ldo.tr0"}`, protocol.ElicitationDecline, "")
	has(t, question, `Allow "convert"`, "path: "+filepath.Join(cwd, "ldo.tr0"))
	has(t, got, "The tool did not run.")
	question, _ = asks(t, p, extract, `{"path":"ldo.tr0","output":"html"}`, protocol.ElicitationDecline, "") // (also of a newer one)
	has(t, question, "Write this file?", "ldo_tr0_traces.html")

	question, got = asks(t, p, extract, `{"path":"ldo.tr0","output":"png"}`, protocol.ElicitationDecline, "")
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
	write(t, filepath.Join(cwd, "ldo.sp"), "* ldo\n")
	if err := os.Symlink("../ldo.sp", filepath.Join(cwd, "tables/link.csv")); err != nil {
		t.Fatal(err)
	}
	all := use(t, p, extract, `{"path":"ldo.ac0","output":"csv","dest":"tables/other.csv"}`, extract, `{"path":"ldo.ac0","output":"csv","dest":"ldo.sp"}`, extract, `{"path":"ldo.ac0","output":"csv","dest":"tables/link.csv"}`)
	if parsedOf(t, all[0]).Dest == "" || !strings.Contains(all[1], "`dest` has to end with .csv") || !strings.Contains(all[2], "`dest` has to end with .csv") {
		t.Errorf("the tools say %q", all)
	}
	bench.mu.Lock()
	bench.log = nil
	bench.mu.Unlock()
	_, got = asks(t, p, extract, `{"path":"odd.tr0","output":"png"}`, protocol.ElicitationAccept, "")
	bench.mu.Lock()
	if strings.Contains(strings.Join(bench.log, "\n"), "show ") || strings.Contains(got, "sees the plot") {
		t.Errorf("the page shows a plot that failed: %s, %q", bench.log, got)
	}
	bench.mu.Unlock()
	question, _ = asks(t, p, "mcp__spice__list_traces", `{"path":"ldo.tr0","engine":"waveview"}`, protocol.ElicitationAccept, protocol.PersistSession)
	has(t, question, "Start WaveView?", "licence")
	use(t, p, extract, `{"path":"ldo.tr0","engine":"waveview"}`) // (no further question)

	// Whoever lets the agent change their files is not asked for a plot there.
	p.lets(modeEdit)
	use(t, p, extract, `{"path":"new.tr0","output":"png"}`)
	// No table takes the place of the results that it is made from.
	write(t, filepath.Join(cwd, "waves.csv"), "the results")
	if err := os.Symlink("waves.csv", filepath.Join(cwd, "last.csv")); err != nil {
		t.Fatal(err)
	}
	for _, input := range []string{`{"path":"waves.csv","output":"csv","dest":"./waves.csv"}`, `{"path":"waves.csv","output":"csv","dest":"last.csv"}`, `{"path":"last.csv","output":"csv","dest":"waves.csv"}`} {
		has(t, use(t, p, extract, input)[0], "`dest` is the file with the results")
	}
	if got := read(t, filepath.Join(cwd, "waves.csv")); got != "the results" {
		t.Errorf("the results are %q now", got)
	}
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
