package main

import (
	"bytes"
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"agenttui/protocol"
)

func TestTalk(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) { set.Effort = "medium" },
		replied{parts: []part{thinks("A loop, and a pair."), says("It is a bandgap.")}},
		replied{parts: []part{says("Yes.")}})
	p.says("What is this?")
	if got := next[protocol.AgentMessage](p).Message; got != "It is a bandgap." {
		t.Errorf("the answer is %q", got)
	}
	if text := all[protocol.AgentMessageDelta](p); len(text) != 2 {
		t.Errorf("the answer comes in %d pieces, not 2", len(text))
	}
	if thoughts := all[protocol.AgentReasoningDelta](p); len(thoughts) != 2 {
		t.Errorf("the thoughts come in %d pieces, not 2", len(thoughts))
	}
	if n := next[protocol.TokenCount](p); n.TotalTokens != 1150 || n.ContextWindow != 100_000 {
		t.Errorf("tokens: %+v", n)
	}
	if last := next[protocol.TaskComplete](p).LastAgentMessage; last != "It is a bandgap." {
		t.Errorf("the turn ends with %q", last)
	}
	p.says("Sure?")
	next[protocol.TaskComplete](p)

	q := p.model.questions()
	if len(q) != 2 {
		t.Fatalf("%d questions", len(q))
	}
	if q[0].Model != "big-model" || q[0].Effort != "medium" || q[0].Header.Get("Authorization") != "Bearer a key for tests" {
		t.Errorf("model %s, effort %s, %s", q[0].Model, q[0].Effort, q[0].Header)
	}
	has(t, string(q[0].raw), `"stream":true`, `"stream_options":{"include_usage":true}`, `{"type":"function","function":{"name":"read_file","description":"`, "Folder: "+p.set.Cwd)
	if strings.Contains(string(q[0].raw), "tool_choice") {
		t.Error("the server is told to do what it does anyway")
	}
	// The second question begins with the first, byte by byte.
	if !bytes.Equal(q[0].System, q[1].System) || !same(q[0].Tools, q[1].Tools) {
		t.Error("the system prompt or the tools changed")
	}
	if len(q[1].Messages) != 3 || !bytes.Equal(q[0].Messages[0], q[1].Messages[0]) {
		t.Errorf("the messages changed:\n%s\n%s", q[0].Messages, q[1].Messages)
	}
	if want := `{"role":"assistant","content":"It is a bandgap.","reasoning_content":"A loop, and a pair."}`; string(q[1].Messages[1]) != want {
		t.Errorf("the answer goes back as\n%s", q[1].Messages[1])
	}
	if strings.Contains(q[1].news(), "<workbench>") {
		t.Error("the model hears twice where the person is")
	}
}

func same(a, b []json.RawMessage) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if !bytes.Equal(a[i], b[i]) {
			return false
		}
	}
	return true
}

func TestNotesBetweenCalls(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil,
		replied{parts: []part{says("I look at the files first."), uses("t1", "list_files", `{}`), uses("t2", "search", `{"pattern":"nch"}`)}},
		replied{parts: []part{says("Empty.")}})
	p.says("What is here?")
	next[protocol.TaskComplete](p)
	said := all[protocol.AgentMessage](p)
	if len(said) != 2 || said[0].Message != "I look at the files first." {
		t.Errorf("the page shows %+v", said)
	}
	if looks := all[protocol.ExecCommandBegin](p); len(looks) != 2 || looks[0].Parsed[0].Kind != protocol.CmdListFiles {
		t.Errorf("the look is shown as %+v", looks)
	}
	q := p.model.questions()[1]
	want := []string{
		`{"role":"assistant","content":"I look at the files first.","tool_calls":[{"id":"t1","type":"function","function":{"name":"list_files","arguments":"{}"}},{"id":"t2","type":"function","function":{"name":"search","arguments":"{\"pattern\":\"nch\"}"}}]}`,
		`{"role":"tool","content":"(nothing)","tool_call_id":"t1"}`,
		`{"role":"tool","content":"Nothing fits.\n","tool_call_id":"t2"}`,
	}
	for i, one := range q.Messages[1:] {
		if string(one) != want[i] {
			t.Errorf("the model gets\n%s\nnot\n%s", one, want[i])
		}
	}
}

func TestInstructions(t *testing.T) {
	t.Parallel()
	skill := func(name string) string {
		return "---\nname: " + name + "\ndescription: x\n---\n"
	}
	p := newPage(t, func(set *settings) {
		write(t, filepath.Join(set.Cwd, "blocks", "pll", "AGENTS.md"), "The PLL.")
		write(t, filepath.Join(set.Cwd, "blocks", "pll", ".agents", "skills", "lock", "SKILL.md"), skill("lock"))
		write(t, filepath.Join(set.Cwd, "blocks", "ldo", ".agents", "skills", "load", "SKILL.md"), skill("load"))
		if err := os.MkdirAll(filepath.Join(set.Cwd, "blocks", "adc", "AGENTS.md"), 0o755); err != nil {
			t.Fatal(err)
		}
		write(t, filepath.Join(set.Cwd, "AGENTS.md"), "The top of the repository.")
		write(t, filepath.Join(set.Cwd, "blocks", "ldo", "AGENTS.md"), "The LDO.")
		if err := os.Mkdir(filepath.Join(set.Cwd, ".git"), 0o755); err != nil {
			t.Fatal(err)
		}
		set.Cwd = filepath.Join(set.Cwd, "blocks", "ldo")
	}, replied{parts: []part{says("Hello.")}})
	p.says("Hi")
	next[protocol.TaskComplete](p)
	text := string(p.model.questions()[0].Messages[0])
	has(t, text, "The top of the repository.", "The LDO.")
	if strings.Index(text, "The top") > strings.Index(text, "The LDO") {
		t.Error("the instructions of the nearest folder come last")
	}
	has(t, string(p.model.questions()[0].System), "- `load` (")

	// In another folder there are others. What holds in both is not said again.
	move := func(name string) string {
		p.do(protocol.ChangeDirectory{Cwd: filepath.Join(filepath.Dir(p.set.Cwd), name)})
		next[protocol.SessionConfigured](p)
		p.model.then(replied{parts: []part{says("Hello.")}})
		p.says("Hi again")
		next[protocol.TaskComplete](p)
		all := p.model.questions()
		return all[len(all)-1].news()
	}
	text = move("pll")
	has(t, text, "The PLL.", "- `lock` (", "Folder: ")
	if strings.Contains(text, "The top") || strings.Contains(text, "The LDO") || strings.Contains(text, "- `load` (") {
		t.Errorf("in the other folder it is told %s", text)
	}
	text = move("adc")
	has(t, p.story(), "blocks/adc/AGENTS.md is left out: it is not a regular file")
	has(t, text, `The skills are others now. These are there:\n\n(none)\n`)
	if strings.Contains(text, "- `load` (") || strings.Contains(text, "The PLL") {
		t.Errorf("in the third folder it is told %s", text)
	}

	// After a summary it is told all of it again.
	p.model.then(replied{parts: []part{says("They look at blocks.")}})
	p.do(protocol.SlashCommand{Name: "compact"})
	next[protocol.TaskComplete](p)
	text = move("pll")
	has(t, text, "The top of the repository.", "The PLL.", "- `lock` (")
}

func TestEdit(t *testing.T) {
	t.Parallel()
	edit := func(id, from, to string) part {
		raw, _ := json.Marshal(map[string]any{"path": "a.sp", "edits": []any{map[string]string{"old": from, "new": to}}, "reason": "Wider."})
		return uses(id, "edit_file", string(raw))
	}
	p := newPage(t, func(set *settings) {
		write(t, filepath.Join(set.Cwd, "a.sp"), "* title\nm1 d g s b nch w=1u\nm2 d g s b nch w=1u\n.end\n")
	},
		replied{parts: []part{edit("t1", "w=1u", "w=2u")}},                               // stands twice
		replied{parts: []part{edit("t2", "m1 d g s b nch w=1u", "m1 d g s b nch w=2u")}}, // approved
		replied{parts: []part{edit("t3", "m2 d g s b nch w=1u", "m2 d g s b nch w=3u")}}, // refused
		replied{parts: []part{says("Fine.")}},
		replied{parts: []part{edit("t4", "m2 d g s b nch w=1u", "m2 d g s b nch w=4u"), uses("t5", "list_files", `{}`)}}, // aborted
		replied{parts: []part{says("Then not.")}},
	)
	path := filepath.Join(p.set.Cwd, "a.sp")
	p.says("Make them wider")
	q := next[protocol.ApplyPatchApprovalRequest](p)
	if q.Reason != "Wider." || q.Changes[path].UnifiedDiff != "@@ -1,4 +1,4 @@\n * title\n-m1 d g s b nch w=1u\n+m1 d g s b nch w=2u\n m2 d g s b nch w=1u\n .end\n" {
		t.Errorf("the person is asked for %+v", q)
	}
	has(t, string(p.model.questions()[1].raw), "stands 2 times in a.sp, first in the lines 2, 3", `"content":"Error: `)
	if read(t, path) != "* title\nm1 d g s b nch w=1u\nm2 d g s b nch w=1u\n.end\n" {
		t.Error("the file changed before the answer")
	}
	p.do(protocol.PatchApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	if end := next[protocol.PatchApplyEnd](p); !end.Success {
		t.Errorf("the change failed: %+v", end)
	}
	q = next[protocol.ApplyPatchApprovalRequest](p)
	p.do(protocol.PatchApproval{CallID: q.CallID, Decision: protocol.DecisionDenied})
	next[protocol.TaskComplete](p)
	if got := read(t, path); got != "* title\nm1 d g s b nch w=2u\nm2 d g s b nch w=1u\n.end\n" {
		t.Errorf("the file is now\n%s", got)
	}
	has(t, string(p.model.questions()[2].raw), "Done: a.sp is changed.")
	has(t, string(p.model.questions()[3].raw), "The person said no to this change. Nothing was changed.")

	p.says("Again")
	q = next[protocol.ApplyPatchApprovalRequest](p)
	p.do(protocol.PatchApproval{CallID: q.CallID, Decision: protocol.DecisionAbort})
	next[protocol.TurnAborted](p)
	p.says("Leave it")
	next[protocol.TaskComplete](p)
	last := p.model.questions()[5]
	has(t, last.news(), `"tool_call_id":"t4"`, "will say what to do instead", `"tool_call_id":"t5"`, "Not run: the person stopped the work here.", "Leave it")
}

func TestModes(t *testing.T) {
	t.Parallel()
	for _, mode := range []string{modeRead, modeEdit} {
		p := newPage(t, func(set *settings) { set.Approval = mode },
			replied{parts: []part{uses("t1", "write_file", `{"path":"tb/new.sp","text":"* new\n"}`), uses("t2", "write_file", `{"path":"/tmp/outside-of-it/new.sp","text":"* new\n"}`), uses("t3", "exec_command", `{"cmd":"echo hello"}`)}},
			replied{parts: []part{says("Done.")}})
		p.says("Write it")
		if mode == modeEdit { // it asks only for what is not in the folder, and for commands
			q := next[protocol.ApplyPatchApprovalRequest](p)
			if len(q.Changes) != 1 || q.Changes["/tmp/outside-of-it/new.sp"].Content != "* new\n" {
				t.Errorf("asked for %+v", q)
			}
			if begin := all[protocol.PatchApplyBegin](p); len(begin) != 1 || !begin[0].AutoApproved {
				t.Errorf("the first change is shown as %+v", begin)
			}
			p.do(protocol.PatchApproval{CallID: q.CallID, Decision: protocol.DecisionDenied})
			run := next[protocol.ExecApprovalRequest](p)
			p.do(protocol.ExecApproval{CallID: run.CallID, Decision: protocol.DecisionDenied})
		}
		next[protocol.TaskComplete](p)
		text := string(p.model.questions()[1].raw)
		if mode == modeRead {
			if n := strings.Count(text, "The person lets you only look"); n != 3 {
				t.Errorf("%d of 3 are refused", n)
			}
			if _, err := os.Stat(filepath.Join(p.set.Cwd, "tb")); err == nil {
				t.Error("something was written")
			}
		} else if read(t, filepath.Join(p.set.Cwd, "tb", "new.sp")) != "* new\n" {
			t.Error("the file is not written")
		}
	}
}

func TestInterrupt(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("It is a long story: once")}, hangs: true}, replied{parts: []part{says("Short.")}})
	p.says("Tell me")
	next[protocol.AgentMessageDelta](p)
	next[protocol.AgentMessageDelta](p)
	p.do(protocol.Interrupt{})
	next[protocol.TurnAborted](p)
	if said := all[protocol.AgentMessage](p); len(said) != 1 || said[0].Message != "It is a long story: once" {
		t.Errorf("the page keeps %+v", said)
	}
	p.says("Shorter")
	next[protocol.TaskComplete](p)
	q := p.model.questions()[1]
	if len(q.Messages) != 1 {
		t.Fatalf("the answer that was cut off is in the conversation: %s", q.Messages)
	}
	has(t, string(q.Messages[0]), "Tell me", "The person stopped you here. They saw this much", "It is a long story: once", "Shorter")
}

func TestErrors(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil,
		replied{status: 503},
		replied{parts: []part{says("Half an ans")}, inside: `{"error":{"message":"told by the test","code":503}}`},
		replied{parts: []part{says("A whole answer.")}},
		replied{status: 401},
		replied{status: 400},
	)
	p.says("Hi")
	next[protocol.TaskComplete](p)
	waits := all[protocol.StreamError](p)
	if len(waits) < 3 || waits[0].Message != "The server has a problem: told by the test. Trying again in 0 s (1 of 5)" {
		t.Errorf("the page hears %+v", waits)
	}
	said := all[protocol.AgentMessage](p)
	if len(said) != 2 || said[0].Message != "Half an ans …" || said[1].Message != "A whole answer." {
		t.Errorf("the page shows %+v", said)
	}
	p.says("Hi")
	if e := next[protocol.Error](p); !strings.Contains(e.Message, "The server does not accept the key: told by the test. Set another one with the command “Agent: Connect a Model”.") {
		t.Errorf("the page hears %q", e.Message)
	}
	next[protocol.TaskComplete](p)
	p.says("Hi")
	has(t, next[protocol.Error](p).Message, "told by the test")
	next[protocol.TaskComplete](p)
}

// A filter of the server can stop an answer. It is not in the conversation then,
// and the model knows why.
func TestFilter(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("Well, ")}, reason: "content_filter"}, replied{parts: []part{says("Yes?")}})
	p.says("Do it")
	has(t, next[protocol.Error](p).Message, "A filter of the server stopped this answer")
	next[protocol.TaskComplete](p)
	p.says("Something else")
	next[protocol.TaskComplete](p)
	q := p.model.questions()[1]
	if len(q.Messages) != 1 {
		t.Errorf("the refused answer is in the conversation: %s", q.Messages)
	}
	has(t, string(q.Messages[0]), "A filter of the server stopped your answer here", "Something else")
}

func TestCutOffAndBroken(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil,
		replied{parts: []part{says("I write"), uses("t1", "write_file", `{"path":"a.sp","text":"* `)}, reason: "length"},
		replied{parts: []part{uses("t2", "write_file", `{"path":"a.sp","text":"* " oops}`), uses("t3", "write_file", `{"path":7}`), uses("t4", "no_such_tool", `{}`)}},
		replied{parts: []part{says("Oh.")}})
	p.says("Write a.sp")
	has(t, next[protocol.Warning](p).Message, "cut off")
	next[protocol.TaskComplete](p)
	p.says("go on")
	next[protocol.TaskComplete](p)
	q := p.model.questions()
	has(t, q[1].news(), `"tool_call_id":"t1"`, "This call did not run")
	has(t, string(q[1].raw), `"function":{"name":"write_file","arguments":"{}"}`) // the server would stumble over half of it
	last := q[2].news()
	has(t, last, `INVALID_JSON`, `oops`, "The input does not fit the tool", `There is no tool \"no_such_tool\" now.`)
	if _, err := os.Stat(filepath.Join(p.set.Cwd, "a.sp")); err == nil {
		t.Error("a file was written")
	}
}

func TestSteer(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil,
		replied{parts: []part{uses("t1", "exec_command", `{"cmd":"echo hello"}`)}},
		replied{parts: []part{says("Both done.")}})
	p.says("Run it")
	q := next[protocol.ExecApprovalRequest](p)
	p.says("And be quick")
	time.Sleep(50 * time.Millisecond)
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	next[protocol.TaskComplete](p)
	has(t, p.model.questions()[1].news(), `"tool_call_id":"t1"`, "hello", "And be quick")
	if len(p.model.questions()) != 2 {
		t.Error("it is a turn of its own")
	}
}

// Another folder is for the next turn: the page begins anew with it, and what
// this turn has asked would be gone.
func TestMoveWhileBusy(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{uses("t1", "exec_command", `{"cmd":"echo hello"}`)}}, replied{parts: []part{says("Done.")}})
	p.says("Run it")
	q := next[protocol.ExecApprovalRequest](p)
	folder := t.TempDir()
	p.do(protocol.ChangeDirectory{Cwd: folder})
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	next[protocol.TaskComplete](p)
	if said := all[protocol.Error](p); len(said) != 1 || !strings.HasPrefix(said[0].Message, "Wait for the end of this turn") || len(all[protocol.SessionConfigured](p)) != 0 {
		t.Errorf("the page hears%s", p.story())
	}
	p.do(protocol.ChangeDirectory{Cwd: folder})
	if c := next[protocol.SessionConfigured](p); c.Cwd != folder {
		t.Errorf("the folder is %s", c.Cwd)
	}
}
