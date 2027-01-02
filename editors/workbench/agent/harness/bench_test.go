package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/backend/mcpconn"
	"agenttui/protocol"
)

func TestWorkbench(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	p := newPage(t, func(set *settings) {
		set.Workbench = bench.path
		set.Approval = modeEdit
		for name, text := range map[string]string{"open.sp": "* saved\n", "edited.sp": "* saved\n", "other.sp": "* other\n", "closing.sp": "* saved\n", "latin.sp": "* 5 \xb5m\n", "stray.sp": "* a\r\r\n* b\r\n"} {
			write(t, filepath.Join(set.Cwd, name), text)
		}
		for _, name := range []string{"open.sp", "edited.sp", "closing.sp", "latin.sp", "stray.sp", "gone.sp"} {
			bench.tabs = append(bench.tabs, filepath.Join(set.Cwd, name))
		}
		bench.unsaved[filepath.Join(set.Cwd, "edited.sp")] = "* not saved yet\n"
		bench.closing = filepath.Join(set.Cwd, "closing.sp")
	})
	if c := next[protocol.SlashCommands](p).Commands; len(c) != 1 || c[0].Name != "explain" {
		t.Errorf("the page gets the commands %+v", c)
	}
	got := use(t, p,
		"circuit_net", `{"net":"vout"}`,
		"circuit_net", `{"knot":"vout"}`,
		"read_file", `{"path":"edited.sp"}`,
		"edit_file", `{"path":"edited.sp","edits":[{"old":"not saved yet","new":"changed"}]}`,
		"edit_file", `{"path":"open.sp","edits":[{"old":"saved","new":"changed"}],"reason":"It was saved."}`,
		"edit_file", `{"path":"other.sp","edits":[{"old":"other","new":"changed"}]}`,
		"edit_file", `{"path":"closing.sp","edits":[{"old":"saved","new":"changed"}]}`,
		"write_file", `{"path":"gone.sp","text":"* new\n","reason":"A testbench."}`,
		"edit_file", `{"path":"latin.sp","edits":[{"old":"* 5","new":"* 6"}],"reason":"Longer."}`,
		"edit_file", `{"path":"stray.sp","edits":[{"old":"* b","new":"* c"}]}`,
	)
	for i, want := range []string{
		`asked for {"net":"vout"}`, "Error: The input does not fit the tool", "     1\t* not saved yet\n",
		"Done: edited.sp is changed.\n\nThe checks find nothing new.", "Done: open.sp is changed.\n\nThe checks find nothing new.",
		"Done: other.sp is changed.\n\n1 new warning", "Error: the file was closed in the editor just now.",
		"Done: gone.sp is written.\n\n1 new warning", "Done: latin.sp is changed.\n\n1 new warning",
		"Done: stray.sp is changed.\n\n1 new warning",
	} {
		if !strings.HasPrefix(got[i], want) {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}
	if calls := all[protocol.ToolCallBegin](p); len(calls) != 1 || calls[0].Server != "circuit" || calls[0].Tool != "net" {
		t.Errorf("the page shows the calls %+v", calls)
	}
	// What is open is written by the editor, which gets the difference. But not a new file, although its text before is still
	// there, not one in another encoding, which the editor would spoil, and not one that has other lines there.
	for name, want := range map[string]string{"open.sp": "* saved\n", "edited.sp": "* saved\n", "closing.sp": "* saved\n", "other.sp": "* changed\n", "gone.sp": "* new\n", "latin.sp": "* 6 \xb5m\n", "stray.sp": "* a\r\r\n* c\r\n"} {
		if text := read(t, filepath.Join(p.set.Cwd, name)); text != want {
			t.Errorf("%s is %q on the disk", name, text)
		}
	}
	bench.mu.Lock()
	if want := []string{"edited.sp @@ -1 +1 @@\n-* not saved yet\n+* changed\n", "open.sp @@ -1 +1 @@\n-* saved\n+* changed\n"}; !slices.Equal(bench.written, want) {
		t.Errorf("the editor got %q", bench.written)
	}
	// The window hears of each of them before it is written, and why: it keeps the history.
	if want := []string{"edited.sp: ", "open.sp: It was saved.", "other.sp: ", "closing.sp: ", "gone.sp: A testbench.", "latin.sp: Longer.", "stray.sp: "}; !slices.Equal(bench.reasons, want) {
		t.Errorf("the window hears of %q", bench.reasons)
	}
	bench.mu.Unlock()
	q := p.model.questions()
	has(t, string(q[0].System), "The tools circuit_… know the circuit.")
	has(t, string(q[0].Messages[0]), `<workbench>\nFolder: `, "Netlist: ldo.sp")

	// Where the person is comes again only when it changed.
	p.model.then(replied{parts: []part{says("Yes.")}}, replied{parts: []part{says("An inverter.")}})
	p.says("Still there?")
	next[protocol.TaskComplete](p)
	bench.mu.Lock()
	bench.info = "Netlist: ldo.sp\nSelected: X1.M3"
	bench.mu.Unlock()
	p.do(protocol.SlashCommand{Name: "explain", Args: "the bias"})
	next[protocol.TaskComplete](p)
	q = p.model.questions()
	n := len(q) - 1
	if strings.Contains(q[n-1].news(), "<workbench>") {
		t.Error("the same place is told twice")
	}
	has(t, q[n].news(), "Selected: X1.M3", `Explain what this does.\n\nthe bias`)
	if said := all[protocol.UserMessage](p); len(said) != 0 {
		t.Error("the page gets its own message back")
	}

	// The plugin sends a command as a message that it has shown on the page: there it counts as one, the typed command does not.
	p.model.then(replied{parts: []part{says("A switch.")}}, replied{parts: []part{says("A file.")}})
	p.says("/explain X1.M3")
	next[protocol.TaskComplete](p)
	p.says("/home/a.sp explain it")
	next[protocol.TaskComplete](p)
	q = p.model.questions()
	has(t, q[len(q)-2].news(), `Explain what this does.\n\nX1.M3`)
	has(t, q[len(q)-1].news(), `/home/a.sp explain it`)
	for _, text := range []string{"explain X1.M3 to me", "review the bias circuit"} { // a sentence is none
		p.model.then(replied{parts: []part{says("Yes.")}})
		p.says(text)
		next[protocol.TaskComplete](p)
		q = p.model.questions()
		has(t, q[len(q)-1].news(), `"content":"`+text+`"`)
	}
	p.do(protocol.Rewind{UserMessageIndex: 2})
	next[protocol.SessionTitle](p)
	p.a.mu.Lock()
	defer p.a.mu.Unlock()
	if n := len(p.a.talk.starts); n != 3 {
		t.Errorf("%d messages are left, not 3", n)
	}
}

// A file of the open netlist can be read wherever it is. Another one is asked
// about, also when a tool of the workbench would read it.
func TestFilesOfTheNetlist(t *testing.T) {
	t.Parallel()
	bench, pdk := newFakeBench(t), t.TempDir()
	bench.part = filepath.Join(pdk, "nch.lib")
	write(t, bench.part, "* nch\n")
	write(t, filepath.Join(pdk, "old.sp"), "* old\n")
	p := newPage(t, func(set *settings) {
		set.Workbench = bench.path
		write(t, filepath.Join(set.Cwd, "tb.sp"), "* tb\n")
	}, replied{parts: []part{uses("t1", "read_file", `{"path":"`+bench.part+`"}`), uses("t2", "circuit_open", `{"file":"tb.sp"}`), uses("t3", "circuit_open", `{"file":"`+pdk+`/old.sp"}`)}}, replied{parts: []part{says("Done.")}})
	p.says("Look")
	ask := next[protocol.ElicitationRequest](p)
	has(t, ask.Message, "Read this file?", "\n"+pdk+"/old.sp\n")
	if calls := all[protocol.ToolCallBegin](p); len(calls) != 1 {
		t.Errorf("the page shows the calls %+v", calls)
	}
	p.do(protocol.ResolveElicitation{ServerName: ask.ServerName, RequestID: ask.RequestID, Action: protocol.ElicitationCancel})
	next[protocol.TaskComplete](p)
	for i, want := range []string{"     1\t* nch\n", `asked for {"file":"` + p.set.Cwd + `/tb.sp"}`, "Error: The person said no"} { // (the window can be in another folder)
		if got := results(t, p); !strings.HasPrefix(got[i], want) {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}
}

// The workbench writes the file of a cell itself. The person is asked first, as for a plot, and "Only look" is without it.
func TestCellForATestbench(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	p := newPage(t, func(set *settings) { set.Workbench = bench.path })
	at := func(file string) string {
		return `asked for {"cells":["ota"],"file":"` + p.set.Cwd + `/verify/` + file + `"}`
	}
	question, got := asks(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"verify/ota.sp"}`, protocol.ElicitationDecline, "")
	has(t, question, "Write this file?\n"+p.set.Cwd+"/verify/ota.sp", "allows all of "+p.set.Cwd+"/verify/*.sp")
	has(t, got, "The person said no. Nothing was written.")
	if _, got = asks(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"verify/ota.sp"}`, protocol.ElicitationAccept, protocol.PersistSession); got != at("ota.sp") {
		t.Errorf("the workbench is %q", got)
	}
	if got := use(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"verify/two.sp"}`)[0]; got != at("two.sp") {
		t.Errorf("after a yes for this session it is %q", got)
	}
	question, _ = asks(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"verify/netlist"}`, protocol.ElicitationDecline, "") // (not for all files there)
	has(t, question, "allows all files without an ending in "+p.set.Cwd+"/verify")
	p.lets(modeRead)
	has(t, use(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"verify/ota.sp"}`)[0], onlyLook)
	p.lets(modeEdit)
	if got := use(t, p, "circuit_save_cell", `{"cells":["ota"],"file":"three.sp"}`)[0]; got != `asked for {"cells":["ota"],"file":"`+p.set.Cwd+`/three.sp"}` {
		t.Errorf("without questions it is %q", got)
	}
}

func TestWorkbenchGoesAway(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	p := newPage(t, func(set *settings) { set.Workbench = bench.path; set.Approval = modeEdit })
	p.a.bench.link.Close()
	time.Sleep(20 * time.Millisecond)
	got := use(t, p, "circuit_net", `{"net":"vout"}`, "write_file", `{"path":"a.sp","text":"* a\n"}`, "read_file", `{"path":"a.sp"}`)
	if got[0] != "Error: the workbench is closed" || got[1] != "Done: a.sp is written." || got[2] != "     1\t* a\n" {
		t.Errorf("the tools say %q", got)
	}
	q := newPage(t, func(set *settings) { set.Workbench = bench.path + ".none" })
	if len(all[protocol.Warning](q)) != 1 {
		t.Error("the page does not hear that there is no workbench")
	}
}

// The bridge gives the tools of the workbench to any agent; here it is this
// one again, which gets them from an MCP server.
func TestServers(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	broken := 0.5
	p := newPage(t, func(set *settings) {
		set.Servers = map[string]serverConfig{
			"bridge": {ServerConfig: mcpconn.ServerConfig{Command: os.Args[0], Args: []string{"mcp", bench.path}, Env: map[string]string{"AS_CIRCUIT_AGENT": "1"}}},
			"silent": {ServerConfig: mcpconn.ServerConfig{Command: "sleep", Args: []string{"60"}, StartupTimeoutSec: &broken}},
			"none":   {ServerConfig: mcpconn.ServerConfig{Command: "there-is-no-such-program"}},
			"off":    {ServerConfig: mcpconn.ServerConfig{Command: "x", Enabled: new(bool)}},
		}
	})
	up := map[string]string{}
	for len(up) < 3 {
		u := next[protocol.McpStartupUpdate](p)
		if u.Status != protocol.McpStartupStarting {
			up[u.Server] = u.Status + " " + u.Error
		}
	}
	if up["bridge"] != "ready " {
		t.Errorf("the bridge is %s", up["bridge"])
	}
	has(t, up["silent"], "did not start within 500ms")
	has(t, up["none"], "there-is-no-such-program")
	p.do(protocol.ListMcpServers{})
	list := next[protocol.McpServerList](p).Servers
	if len(list) != 4 || list[0].Status != protocol.McpServerConnected || len(list[0].Tools) != 3 || list[1].Status != protocol.McpServerFailed || list[2].Status != protocol.McpServerDisabled {
		t.Errorf("the servers are %+v", list)
	}
	got := use(t, p, "mcp__bridge__circuit_net", `{"net":"vout"}`) // it only reads: no question
	if got[0] != `asked for {"net":"vout"}` {
		t.Errorf("the tool says %q", got)
	}

	// One that may change something is asked for first.
	one := p.a.servers.all[0]
	p.a.servers.mu.Lock()
	one.tools[0].Annotations.ReadOnlyHint = false
	p.a.servers.mu.Unlock()
	ask := func(action, persist string) string {
		p.model.then(replied{parts: []part{uses("t", "mcp__bridge__circuit_net", `{"net":"vin"}`)}}, replied{parts: []part{says("Done.")}})
		p.says("Use it")
		q := next[protocol.ElicitationRequest](p)
		if q.Kind != protocol.ElicitationToolCall || q.Message != "net: vin\nAllow \"circuit_net\" of the MCP server bridge?" {
			t.Errorf("the person is asked %+v", q)
		}
		p.do(protocol.ResolveElicitation{ServerName: q.ServerName, RequestID: q.RequestID, Action: action, Persist: persist})
		next[protocol.TaskComplete](p)
		all := p.model.questions()
		return string(all[len(all)-1].raw)
	}
	has(t, ask(protocol.ElicitationDecline, ""), "The person said no to this call.")
	has(t, ask(protocol.ElicitationAccept, protocol.PersistAlways), `asked for {\"net\":\"vin\"}`)
	if got := use(t, p, "mcp__bridge__circuit_net", `{"net":"vss"}`); got[0] != `asked for {"net":"vss"}` {
		t.Errorf("the tool says %q", got)
	}
	has(t, read(t, filepath.Join(filepath.Dir(p.set.Sessions), "allowed-tools.json")), `"bridge/circuit_net"`)

	// But not when the agent may only look: then only what changes nothing runs.
	p.lets(modeRead)
	got = use(t, p, "mcp__bridge__circuit_net", `{"net":"vss"}`, "mcp__bridge__circuit_open", `{"file":"a.sp"}`)
	if !strings.HasPrefix(got[0], "Error: The person lets you only look") || !strings.HasPrefix(got[1], "asked for ") {
		t.Errorf("the tools say %q", got)
	}
}

// "Always" is one file for all windows. What one adds, another keeps.
func TestAlways(t *testing.T) {
	t.Parallel()
	path := filepath.Join(t.TempDir(), "circuit-agent", "allowed-tools.json")
	one, other := openAlways(path), openAlways(path)
	for _, err := range []error{one.put("lab/measure", true), other.put("lab/sweep", true)} {
		if err != nil {
			t.Fatal(err)
		}
	}
	if now := openAlways(path).names(); !now["lab/measure"] || !now["lab/sweep"] || now["lab/heat"] {
		t.Errorf("the file has %s", read(t, path))
	}
}

// A server has a time for its answer. While it asks the person something, that
// stands still: with a newer server, which asks in its answer, and with an older one.
func TestTimeOfAServer(t *testing.T) {
	t.Parallel()
	for _, version := range []string{"2026-07-28", "2025-06-18"} {
		most := 0.4
		p := newPage(t, func(set *settings) {
			set.Servers = map[string]serverConfig{"lab": {ServerConfig: mcpconn.ServerConfig{Command: os.Args[0], Env: map[string]string{"AS_LAB": version}, ToolTimeoutSec: &most}}}
		}, replied{parts: []part{uses("t1", "mcp__lab__measure", `{}`), uses("t2", "mcp__lab__heat", `{}`)}}, replied{parts: []part{says("Done.")}})
		p.says("Measure")
		ask := next[protocol.ElicitationRequest](p)
		if ask.ServerName != "lab" || ask.Message != "Which corner?" {
			t.Errorf("the person is asked %+v", ask)
		}
		time.Sleep(600 * time.Millisecond)
		p.do(protocol.ResolveElicitation{ServerName: ask.ServerName, RequestID: ask.RequestID, Action: protocol.ElicitationAccept, Content: json.RawMessage(`{"corner":"ss"}`)})
		next[protocol.TaskComplete](p)
		got := results(t, p)
		if got[0] != "measured in ss" {
			t.Errorf("%s: the tool says %q", version, got[0])
		}
		if !strings.HasPrefix(got[1], "Error: no answer within 400ms") {
			t.Errorf("%s: the tool that never ends says %q", version, got[1])
		}
	}
}

// The model keeps the tools of a server that ended: the next call starts it
// again. It ends also by an answer that is too large.
func TestServerThatEnded(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) {
		set.Servers = map[string]serverConfig{"lab": {ServerConfig: mcpconn.ServerConfig{Command: os.Args[0], Env: map[string]string{"AS_LAB": "2025-06-18"}}}}
	})
	got := use(t, p, "mcp__lab__name", `{}`, "mcp__lab__switch_off", `{}`, "mcp__lab__name", `{}`, "mcp__lab__dump", `{}`, "mcp__lab__name", `{}`)
	has(t, got[1], "Error: server exited with exit status 3")
	has(t, got[3], "Error: the answer is larger than 16.8 MB, which is too much: ask for less")
	for i, text := range []string{got[0], got[2], got[4]} {
		if pid, err := strconv.Atoi(text); err != nil || pid == 0 || slices.Contains([]string{got[0], got[2], got[4]}[:i], text) {
			t.Errorf("the servers are %q", got)
		}
	}
	if tools := p.model.questions(); len(tools[1].Tools) != len(tools[0].Tools) {
		t.Error("the model lost its tools")
	}
	if said := all[protocol.Warning](p); len(said) != 1 || said[0].Message != "The MCP server `lab` ended: server exited with exit status 3" { // (we ended the other one)
		t.Errorf("the person hears %+v", said)
	}
}

// One that is written wrongly in the settings is left out, and the person is told.
func TestServerThatIsWrittenWrongly(t *testing.T) {
	t.Setenv("LAB_TOKEN", "x")
	folder := t.TempDir()
	path := filepath.Join(folder, "set.json")
	for text, want := range map[string]string{
		`{"lab":"/tools/lab","good":{"command":"x","headers":{"a":"b"}}}`: "The MCP server `lab` in the setting agent.servers is left out: it cannot be a JSON string.",
		`{"lab":{"command":["/tools/lab"]},"good":{"command":"x"}}`:       "The MCP server `lab` in the setting agent.servers is left out: command cannot be a JSON array.",
		`["/tools/lab"]`:           "The setting agent.servers is left out: it has to be an object with a name for each MCP server.",
		`{"good":{"command":"x"}}`: "",
		`null`:                     "",
	} {
		write(t, path, `{"cwd":"`+folder+`","mcpServers":`+text+`}`)
		set, err := readSettings(path)
		if err != nil || strings.Join(set.wrong, "\n") != want || set.Cwd != folder {
			t.Errorf("%s gives %q, %v", text, set.wrong, err)
		}
		if _, isIn := set.Servers["lab"]; isIn || (strings.Contains(text, "good") && set.Servers["good"].Command != "x") || (strings.Contains(text, "headers") && set.Servers["good"].HTTPHeaders["a"] != "b") {
			t.Errorf("%s gives the servers %+v", text, set.Servers)
		}
	}
	p := newPage(t, func(set *settings) { set.wrong = []string{"The MCP server `lab` is left out."} })
	has(t, next[protocol.Warning](p).Message, "`lab` is left out")
}

// lab is a server with a tool that asks the person, and one that never ends.
func lab(version string) {
	schema := json.RawMessage(`{"type":"object"}`)
	s := mcp.NewServer(&mcp.Implementation{Name: "lab", Version: "1"}, &mcp.ServerOptions{SupportedProtocolVersions: []string{version}})
	add := func(name string, run mcp.ToolHandler) {
		s.AddTool(&mcp.Tool{Name: name, InputSchema: schema, Annotations: &mcp.ToolAnnotations{ReadOnlyHint: true}}, run)
	}
	add("measure", func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
		answer, ok := q.Params.InputResponses["corner"].(*mcp.ElicitResult)
		if !ok {
			return &mcp.CallToolResult{InputRequests: mcp.InputRequestMap{"corner": &mcp.ElicitParams{Message: "Which corner?", RequestedSchema: json.RawMessage(`{"type":"object","properties":{"corner":{"type":"string"}},"required":["corner"]}`)}}}, nil
		}
		return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: fmt.Sprintf("measured in %v", answer.Content["corner"])}}}, nil
	})
	add("heat", func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
		<-ctx.Done()
		return nil, ctx.Err()
	})
	add("dump", func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
		return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: strings.Repeat("0123456789abcdef", 1<<20)}}}, nil
	})
	add("switch_off", func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
		os.Exit(3)
		return nil, nil
	})
	add("name", func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
		return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: strconv.Itoa(os.Getpid())}}}, nil
	})
	_ = s.Run(context.Background(), &mcp.StdioTransport{})
}

// An outsider is another agent, which has the tools from the bridge.
type outsider struct {
	t      *testing.T
	ctx    context.Context
	link   *mcp.ClientSession
	folder string        // where it works
	socket string        // of a window that the bridge finds
	news   chan struct{} // the tools are others
}

func newOutsider(t *testing.T, program string) *outsider {
	if path, err := newestWorkbench(); err == nil {
		t.Skipf("a window is open on this machine (%s), and the bridge finds it", path)
	}
	root, err := os.MkdirTemp("", "r") // (a socket's path is short)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(root) })
	sockets := filepath.Join(root, fmt.Sprintf("circuit-agent-%d", os.Getuid()))
	if err := os.Mkdir(sockets, 0o700); err != nil {
		t.Fatal(err)
	}
	o := &outsider{t: t, folder: t.TempDir(), socket: filepath.Join(sockets, "77.tools.sock"), news: make(chan struct{}, 10)}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	t.Cleanup(cancel)
	o.ctx = ctx
	cmd := exec.Command(program, "mcp")
	cmd.Dir = o.folder
	cmd.Env = append(os.Environ(), "AS_CIRCUIT_AGENT=1", "XDG_RUNTIME_DIR="+root, "TMPDIR="+root)
	client := mcp.NewClient(&mcp.Implementation{Name: "test"}, &mcp.ClientOptions{ToolListChangedHandler: func(context.Context, *mcp.ToolListChangedRequest) { o.news <- struct{}{} }})
	if o.link, err = client.Connect(ctx, &mcp.CommandTransport{Command: cmd}, nil); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { o.link.Close() })
	return o
}

func (o *outsider) tools() string {
	tools, err := collect(o.link.Tools(o.ctx, nil))
	if err != nil {
		o.t.Error(err)
	}
	var names []string
	for _, x := range tools {
		names = append(names, strings.TrimPrefix(x.Name, "circuit_"))
	}
	return strings.Join(names, " ")
}

// hears waits until the tools have changed.
func (o *outsider) hears(what string) {
	o.t.Helper()
	select {
	case <-o.news:
	case <-o.ctx.Done():
		o.t.Fatal("it does not hear that " + what)
	}
}

func (o *outsider) call(name, argument, value string) string {
	o.t.Helper()
	r, err := o.link.CallTool(o.ctx, &mcp.CallToolParams{Name: "circuit_" + name, Arguments: map[string]any{argument: value}})
	if err != nil {
		return err.Error()
	}
	return fmt.Sprint(r.IsError, " ", r.Content[0].(*mcp.TextContent).Text)
}

// The bridge starts before the window, and lives longer.
func TestBridge(t *testing.T) {
	t.Parallel()
	o := newOutsider(t, os.Args[0])
	write(t, filepath.Join(o.folder, "here.sp"), "* here\n")
	if tools := o.tools(); tools != "" {
		t.Errorf("without a window it has the tools %s", tools)
	}
	bench := &fakeBench{path: o.socket, unsaved: map[string]string{}, info: "Netlist: ldo.sp"}
	bench.listen(t)
	o.hears("there is a window")
	for _, c := range []struct{ name, argument, value, want string }{
		{"net", "net", "a", `{"net":"a"}`},
		{"open", "file", "here.sp", `{"file":"` + o.folder + `/here.sp"}`},
		{"open", "file", "in the window.sp", `{"file":"in the window.sp"}`},
		{"save_cell", "file", "new.sp", `{"file":"` + o.folder + `/new.sp"}`},
	} {
		if got := o.call(c.name, c.argument, c.value); got != "false asked for "+c.want {
			t.Errorf("the tool says %s", got)
		}
	}
	prompt, err := o.link.GetPrompt(o.ctx, &mcp.GetPromptParams{Name: "explain", Arguments: map[string]string{"about": "the bias"}})
	if err != nil {
		t.Fatal(err)
	}
	has(t, prompt.Messages[0].Content.(*mcp.TextContent).Text, "Netlist: ldo.sp", "Explain what this does.\n\nthe bias")
	bench.close()
	has(t, o.call("net", "net", "a"), "true no Circuit Workbench with an open agent plugin is running")
}

// While there is no window, netlist-mcp beside the bridge has the tools, and
// reads the files.
func TestBridgeToFiles(t *testing.T) {
	t.Parallel()
	programs := t.TempDir()
	own := filepath.Join(programs, "circuit-agent")
	raw, err := os.ReadFile(os.Args[0])
	if err != nil {
		t.Fatal(err)
	}
	if err := errors.Join(os.WriteFile(own, raw, 0o755), os.WriteFile(filepath.Join(programs, "netlist-mcp"), []byte("#!/bin/sh\nunset AS_CIRCUIT_AGENT; AS_READER=1 exec '"+own+"'\n"), 0o755)); err != nil {
		t.Fatal(err)
	}
	o := newOutsider(t, own)
	has(t, o.link.InitializeResult().Instructions, "It reads files.", "When the person opens the Circuit Workbench")
	if tools := o.tools(); tools != "end net open trace" {
		t.Errorf("without a window it has the tools %s", tools)
	}
	says := func(want, name, argument, value string) {
		t.Helper()
		if got := o.call(name, argument, value); got != want {
			t.Errorf("the tool says %s, not %s", got, want)
		}
	}
	says(`false read {"net":"a"}`, "net", "net", "a")
	says("true no such net", "net", "net", "none")
	says("true netlist-mcp has ended. The next call starts it again: open the netlist once more.", "end", "net", "a")
	says(`false read {"net":"b"}`, "net", "net", "b")

	bench := &fakeBench{path: o.socket, unsaved: map[string]string{}, info: "Netlist: ldo.sp"}
	bench.listen(t)
	o.hears("there is a window")
	if tools := o.tools(); tools != "net open save_cell" {
		t.Errorf("with the window it has the tools %s", tools)
	}
	says("false "+nowWindow+`asked for {"net":"a"}`, "net", "net", "a")
	says(`false asked for {"net":"a"}`, "net", "net", "a")

	bench.close()
	says("false "+nowFiles+`read {"net":"a"}`, "net", "net", "a")
	says(`false read {"net":"a"}`, "net", "net", "a")
	has(t, o.call("save_cell", "file", "new.sp"), `unknown tool "circuit_save_cell"`)
	o.hears("the window is closed")
	if tools := o.tools(); tools != "end net open trace" {
		t.Errorf("behind the window it has the tools %s", tools)
	}
	if prompts, err := o.link.ListPrompts(o.ctx, nil); err != nil || len(prompts.Prompts) != 0 {
		t.Errorf("without a window it has %d prompts (%v)", len(prompts.Prompts), err)
	}
}

// A netlist-mcp that ends before it has said what it can do is not the last
// one.
func TestBridgeStartsReaderAgain(t *testing.T) {
	t.Parallel()
	programs := t.TempDir()
	own := filepath.Join(programs, "circuit-agent")
	raw, err := os.ReadFile(os.Args[0])
	if err != nil {
		t.Fatal(err)
	}
	script := "#!/bin/sh\nunset AS_CIRCUIT_AGENT\nmkdir '" + programs + "/first' 2> /dev/null && export NO_TOOLS=1\nAS_READER=1 exec '" + own + "'\n"
	if err := errors.Join(os.WriteFile(own, raw, 0o755), os.WriteFile(filepath.Join(programs, "netlist-mcp"), []byte(script), 0o755)); err != nil {
		t.Fatal(err)
	}
	o := newOutsider(t, own)
	if tools := o.tools(); tools != "" {
		t.Errorf("it has the tools %s of a program that has ended", tools)
	}
	o.hears("another one was started")
	if tools := o.tools(); tools != "end net open trace" {
		t.Errorf("then it has the tools %s", tools)
	}
	if got := o.call("net", "net", "a"); got != `false read {"net":"a"}` {
		t.Errorf("the tool says %s", got)
	}
}

// likeReader stands in for netlist-mcp. With NO_TOOLS it ends when it is asked
// for them.
func likeReader() {
	s := mcp.NewServer(&mcp.Implementation{Name: "netlist-db", Version: "1"}, &mcp.ServerOptions{Instructions: "It reads files."})
	s.AddReceivingMiddleware(func(next mcp.MethodHandler) mcp.MethodHandler {
		return func(ctx context.Context, method string, q mcp.Request) (mcp.Result, error) {
			if method == "tools/list" && os.Getenv("NO_TOOLS") != "" {
				os.Exit(3)
			}
			return next(ctx, method, q)
		}
	})
	for _, name := range []string{"open", "net", "trace", "end"} {
		s.AddTool(&mcp.Tool{Name: "circuit_" + name, InputSchema: json.RawMessage(`{"type":"object"}`), Annotations: &mcp.ToolAnnotations{ReadOnlyHint: true}}, func(ctx context.Context, q *mcp.CallToolRequest) (*mcp.CallToolResult, error) {
			if name == "end" {
				os.Exit(3)
			}
			text, isError := "read "+string(q.Params.Arguments), strings.Contains(string(q.Params.Arguments), "none")
			if isError {
				text = "no such net"
			}
			return &mcp.CallToolResult{Content: []mcp.Content{&mcp.TextContent{Text: text}}, IsError: isError}, nil
		})
	}
	_ = s.Run(context.Background(), &mcp.StdioTransport{})
}

func TestRelay(t *testing.T) {
	t.Parallel()
	folder, err := os.MkdirTemp("", "s")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(folder) })
	path := filepath.Join(folder, "x.sock")
	door, err := net.Listen("unix", path)
	if err != nil {
		t.Fatal(err)
	}
	go func() {
		link, _ := door.Accept()
		line, _ := bufio.NewReader(link).ReadString('\n')
		fmt.Fprint(link, "heard "+line)
		link.Close()
	}()
	in, to := io.Pipe()
	var out strings.Builder
	go fmt.Fprintln(to, "hello")
	if err := relay(path, in, &out); err != nil || out.String() != "heard hello\n" {
		t.Errorf("%q, %v", out.String(), err)
	}
}

// The window can end at once, while a command writes. The agent still has to
// stop what it has started.
func TestPageIsGone(t *testing.T) {
	t.Parallel()
	folder := t.TempDir()
	set := filepath.Join(folder, "set.json")
	if err := os.WriteFile(set, []byte(fmt.Sprintf(`{"cwd":%q,"sessions":%q}`, folder, folder)), 0o600); err != nil {
		t.Fatal(err)
	}
	cmd := exec.Command(os.Args[0], "serve", set)
	cmd.Env = append(os.Environ(), "AS_CIRCUIT_AGENT=1")
	in, _ := cmd.StdinPipe()
	out, _ := cmd.StdoutPipe()
	if err := cmd.Start(); err != nil {
		t.Fatal(err)
	}
	fmt.Fprintln(in, `{"type":"shell_command","command":"sleep 60 & echo it is $!.; while echo more; do sleep 0.01; done"}`)
	var kept strings.Builder
	what := regexp.MustCompile(`it is (\d+)\.`)
	for lines := bufio.NewReader(out); !what.MatchString(kept.String()); {
		line, err := lines.ReadString('\n')
		if err != nil {
			t.Fatal(err, kept.String())
		}
		if strings.Contains(line, "exec_command_output_delta") {
			kept.WriteString(line)
		}
	}
	child, _ := strconv.Atoi(what.FindStringSubmatch(kept.String())[1])
	defer syscall.Kill(child, syscall.SIGKILL)
	out.Close()
	time.Sleep(200 * time.Millisecond) // what the command writes now goes nowhere
	in.Close()
	if err := cmd.Wait(); err != nil {
		t.Errorf("the agent ended with %v", err)
	}
	for end := time.Now().Add(3 * time.Second); syscall.Kill(child, 0) == nil; time.Sleep(20 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal("the command goes on without the agent")
		}
	}
}

func TestTerminal(t *testing.T) {
	t.Parallel()
	cmd := exec.Command(os.Args[0], "pty", "sh", "-c", `stty size; echo "[$COLUMNS$LINES]"; read x; stty size; echo "got $x"; exit 3`)
	cmd.Env = append(os.Environ(), "AS_CIRCUIT_AGENT=1", "COLUMNS=91", "LINES=17")
	in, _ := cmd.StdinPipe()
	out, _ := cmd.StdoutPipe()
	if err := cmd.Start(); err != nil {
		t.Fatal(err)
	}
	lines := bufio.NewReader(out)
	line := func() string { s, _ := lines.ReadString('\n'); return strings.TrimSpace(s) }
	if got := []string{line(), line()}; !slices.Equal(got, []string{"17 91", "[]"}) {
		t.Errorf("at first: %q", got)
	}
	fmt.Fprintln(in, `{"resize":[100,40]}`)
	fmt.Fprintln(in, `{"input":"Ωx\r"}`)
	if got := []string{line(), line(), line()}; !slices.Equal(got, []string{"Ωx", "40 100", "got Ωx"}) {
		t.Errorf("then: %q", got)
	}
	if err := cmd.Wait(); err == nil || cmd.ProcessState.ExitCode() != 3 {
		t.Errorf("it ends with %v", err)
	}

	// The page goes away: so does the command.
	cmd = exec.Command(os.Args[0], "pty", "sleep", "60")
	cmd.Env = append(os.Environ(), "AS_CIRCUIT_AGENT=1")
	in, _ = cmd.StdinPipe()
	if err := cmd.Start(); err != nil {
		t.Fatal(err)
	}
	in.Close()
	end := make(chan error, 1)
	go func() { end <- cmd.Wait() }()
	select {
	case <-end:
	case <-time.After(8 * time.Second):
		t.Error("the command goes on")
		_ = cmd.Process.Kill()
	}
}

func TestComplete(t *testing.T) {
	t.Parallel()
	model := newStandIn(t,
		replied{parts: []part{says("<insert>b vdd vss inv</insert>")}},
		replied{parts: []part{says("<insert>b x vdd vss inv</insert>")}},
		replied{parts: []part{says("<insert>b vdd vss inv</insert>")}},
		replied{parts: []part{says("I would write nothing.")}},
	)
	in, to := io.Pipe()
	from, out := io.Pipe()
	end := make(chan error, 1)
	go func() { end <- complete(testSettings(t, model), in, out) }()
	lines := bufio.NewReader(from)
	ask := func(id int, before, after string) filled {
		raw, _ := json.Marshal(map[string]any{"id": id, "before": before, "after": after, "facts": "inv: in out vdd vss", "cells": map[string]int{"inv": 4}})
		fmt.Fprintf(to, "%s\n", raw)
		var f filled
		line, _ := lines.ReadBytes('\n')
		_ = json.Unmarshal(line, &f)
		return f
	}
	if f := ask(1, "* t\nx1 a ", "\n.ends\n"); f.ID != 1 || f.Text != "b vdd vss inv" {
		t.Errorf("filled in: %+v", f)
	}
	if f := ask(2, "* t\nx1 a ", "\n.ends\n"); f.Text != "b vdd vss inv" {
		t.Errorf("filled in: %+v", f)
	}
	if f := ask(3, "* t\n", ""); f.Text != "" || f.Error != "" {
		t.Errorf("filled in: %+v", f)
	}
	q := model.questions()
	if len(q) != 4 || q[0].Effort != "none" || q[0].Model != "big-model" {
		t.Errorf("%d questions, to %s with effort %q", len(q), q[0].Model, q[0].Effort)
	}
	has(t, string(q[0].raw), "<facts>\\ninv: in out vdd vss", "<before>* t\\nx1 a </before>")
	has(t, string(q[2].raw), "inv has 4 ports and the line has 5 nets.")
	to.Close()
	if err := <-end; err != nil {
		t.Error(err)
	}
}

// Nobody waits half a minute for a completion. And where the way out is
// closed, the error says what can help.
func TestCompleteUnreachable(t *testing.T) {
	t.Parallel()
	set, began := settings{Model: "a-model", BaseURL: "http://127.0.0.1:1"}, time.Now()
	_, err := newBrain(set).fill(context.Background(), set, spot{Before: "x1 a "})
	if took := time.Since(began); err == nil || took > 8*time.Second {
		t.Fatalf("after %s: %v", took, err)
	}
	has(t, inWords(err), "127.0.0.1:1 cannot be reached: ", "connection refused. ", "http.proxy", "“Agent: Base Url”")
}

func TestMisfits(t *testing.T) {
	t.Parallel()
	cells := map[string]int{"inv": 4, "nand2": 5}
	for _, c := range []struct {
		before, text, after string
		isGood              bool
	}{
		{"", "x1 a b vdd vss inv", "", true},
		{"", "x1 a b vdd vss inv w=1u l = 2u", "", true},
		{"", "X1 a b vdd vss INV m = 2", "", true},
		{"", "x1 a b vdd inv w=1u", "", false},
		{"x1 a b\n+ ", "vdd vss inv", "\n", true},
		{"x1 a b\n+ c\n+", " vdd vss inv", "\n", false},
		{"x1 a ", "b ", "vdd vss inv\n", true},
		{"", "x1 a b vdd vss inv $ x2 a inv\n* x3 a inv\nx4 a b y vdd vss nand2", "", true},
		{"", "x1 a b unknown\nm1 d g s b nch", "", true},
		{"", "x", "", true},
	} {
		if got := misfits(spot{Before: c.before, After: c.after, Cells: cells}, c.text); (got == "") != c.isGood {
			t.Errorf("%q + %q: %s", c.before, c.text, got)
		}
	}
	for _, c := range []struct{ text, after, want string }{
		{"b c inv", "\n.ends\n", "b c inv"},
		{"b c inv\n.ends", "\n.ends\n", "b c inv"},
		{"b c inv\n", "\n.ends\n", "b c inv"},
		{"b c inv", " c inv\n", "b"},
		{"m1 a b\nm2 c d\n", "", "m1 a b\nm2 c d\n"},
	} {
		if got := trimAfter(c.text, c.after); got != c.want {
			t.Errorf("%q before %q becomes %q, not %q", c.text, c.after, got, c.want)
		}
	}
}
