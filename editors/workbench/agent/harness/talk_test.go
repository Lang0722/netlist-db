package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"

	"agenttui/protocol"
)

func TestSavedTalks(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("One.")}}, replied{parts: []part{says("Two.")}}, replied{parts: []part{says("Three.")}})
	files := func() []string {
		all, _ := filepath.Glob(filepath.Join(p.set.Sessions, "*"))
		return all
	}
	if len(files()) != 0 {
		t.Error("a conversation without a message has a file")
	}
	for _, text := range []string{"first message", "second message", "third message"} {
		p.says(text)
		next[protocol.TaskComplete](p)
	}
	path := files()[0]
	if info, _ := os.Stat(path); info.Mode().Perm() != 0o600 {
		t.Errorf("others can read the conversation: %s", info.Mode())
	}
	id := strings.TrimSuffix(filepath.Base(path), ".jsonl")

	p.do(protocol.ListSessions{})
	list := next[protocol.SessionList](p).Sessions
	if len(list) != 1 || list[0].ID != id || list[0].Title != "first message" || list[0].Cwd != p.set.Cwd || list[0].Messages != 6 {
		t.Errorf("the list has %+v", list)
	}

	// Back to the second message: it and all after it are gone.
	p.do(protocol.Rewind{UserMessageIndex: 1})
	next[protocol.SessionTitle](p)
	p.model.then(replied{parts: []part{says("Two again.")}})
	p.says("another second message")
	next[protocol.TaskComplete](p)
	q := p.model.questions()
	text := string(q[3].raw)
	has(t, text, "first message", "One.", "another second message")
	if strings.Contains(text, "third message") || strings.Contains(text, "Two.") {
		t.Error("what was dropped is still there")
	}
	if !same(q[3].Messages[:2], q[2].Messages[:2]) {
		t.Error("the part that stays has changed")
	}

	// A new one, then the old one again.
	p.do(protocol.SlashCommand{Name: "new"})
	if c := next[protocol.SessionConfigured](p); c.SessionID == id || c.Resumed || len(c.InitialMessages) != 0 {
		t.Errorf("the new conversation is %+v", c)
	}
	p.do(protocol.ResumeSession{ID: id})
	c := next[protocol.SessionConfigured](p)
	if c.SessionID != id || !c.Resumed || c.Title != "first message" {
		t.Errorf("the old conversation is %+v", c)
	}
	var said []string
	for _, m := range c.InitialMessages {
		switch m := m.(type) {
		case protocol.UserMessage:
			said = append(said, "> "+m.Message)
		case protocol.AgentMessage:
			said = append(said, m.Message)
		}
	}
	if got := strings.Join(said, "|"); got != "> first message|One.|> another second message|Two again." {
		t.Errorf("the page gets %s", got)
	}
	p.model.then(replied{parts: []part{says("Three again.")}})
	p.says("on we go")
	next[protocol.TaskComplete](p)
	q = p.model.questions()
	if !same(q[4].Messages[:3], q[3].Messages[:3]) || string(q[4].System) != string(q[3].System) || !same(q[4].Tools, q[3].Tools) {
		t.Error("the conversation is not the same after it was opened again")
	}

	// A copy.
	p.do(protocol.ForkSession{Name: "variant"})
	c = next[protocol.SessionConfigured](p)
	if c.SessionID == id || c.ForkedFrom != id || c.Title != "variant" || len(files()) != 2 {
		t.Errorf("the copy is %+v", c)
	}

	// Back to the very first message: nothing is left of it.
	p.do(protocol.Rewind{UserMessageIndex: 0})
	next[protocol.SessionTitle](p)
	if n := len(files()); n != 1 {
		t.Errorf("%d files, but the copy is empty now", n)
	}
	p.do(protocol.ResumeSession{ID: "../elsewhere"})
	has(t, next[protocol.Error](p).Message, "names no conversation")
}

func TestProgramEndedTooEarly(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{uses("t1", "list_files", `{}`)}}, replied{parts: []part{says("Empty.")}}, replied{parts: []part{says("Still.")}})
	p.says("What is here?")
	next[protocol.TaskComplete](p)
	files, _ := filepath.Glob(filepath.Join(p.set.Sessions, "*"))
	text := read(t, files[0])
	at := strings.Index(text, `{"events":[{"call_id":"look1"`)
	if at < 0 {
		t.Fatalf("the look is not in the file:\n%s", text)
	}
	write(t, filepath.Join(p.set.Sessions, "cut.jsonl"), text[:at]+`{"item":{"role":"us`)
	p.do(protocol.ResumeSession{ID: "cut"})
	next[protocol.SessionConfigured](p)
	p.says("And now?")
	next[protocol.TaskComplete](p)
	q := p.model.questions()[2]
	has(t, q.news(), `"content":"Error: The program ended before this was done.","tool_call_id":"t1"`, "And now?")

	// What was said since comes after the line that was cut off, not into it.
	p.model.then(replied{parts: []part{says("Yes.")}})
	p.do(protocol.ResumeSession{ID: "cut"})
	next[protocol.SessionConfigured](p)
	p.says("And then?")
	next[protocol.TaskComplete](p)
	again := p.model.questions()[3]
	if len(again.Messages) != 6 || !same(again.Messages[:4], q.Messages) {
		t.Errorf("the conversation is now %s", again.Messages)
	}
}

func TestCompact(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("One.")}}, replied{parts: []part{says("The person wants a bandgap.")}}, replied{parts: []part{says("Two.")}})
	p.do(protocol.SlashCommand{Name: "compact"})
	has(t, next[protocol.BackgroundEvent](p).Message, "nothing to sum up")
	next[protocol.TaskComplete](p)
	p.says("first message")
	next[protocol.TaskComplete](p)
	p.do(protocol.SlashCommand{Name: "compact"})
	next[protocol.TaskComplete](p)
	if len(all[protocol.AgentMessage](p)) != 0 {
		t.Error("the page shows the summary")
	}
	p.says("second message")
	next[protocol.TaskComplete](p)
	q := p.model.questions()
	if q[1].Choice != "none" || !same(q[1].Tools, q[0].Tools) || !same(q[1].Messages[:1], q[0].Messages) {
		t.Errorf("the summary is asked for with %s", q[1].raw)
	}
	if len(q[2].Messages) != 1 {
		t.Fatalf("the conversation goes on with %s", q[2].Messages)
	}
	has(t, string(q[2].Messages[0]), "<summary>", "The person wants a bandgap.", "second message", "Folder: ")
	if strings.Contains(string(q[2].raw), "first message") {
		t.Error("the old part is still there")
	}
	p.do(protocol.Rewind{UserMessageIndex: 0}) // to before the summary
	next[protocol.SessionTitle](p)
}

func TestCommandsAreNotCounted(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("One.")}}, replied{parts: []part{says("Two.")}}, replied{parts: []part{says("Three.")}}, replied{parts: []part{says("Four.")}})
	p.do(protocol.SlashCommand{Name: "init"})
	next[protocol.TaskComplete](p)
	p.says("a message")
	next[protocol.TaskComplete](p)
	p.says("the last message")
	next[protocol.TaskComplete](p)
	p.do(protocol.Rewind{UserMessageIndex: 1}) // the page has two messages and a command
	next[protocol.SessionTitle](p)
	p.says("another last message")
	next[protocol.TaskComplete](p)
	text := string(p.model.questions()[3].raw)
	has(t, text, "Write the file AGENTS.md", "a message", "another last message")
	if strings.Contains(text, "the last message") {
		t.Error("it went back to the wrong message")
	}
}

func TestChoices(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("One.")}})
	p.do(protocol.SlashCommand{Name: "model"})
	q := next[protocol.SelectionRequest](p)
	if len(q.Items) != 2 || !q.Items[0].Current || q.Items[1].Name != "other-model" {
		t.Errorf("the models are %+v", q.Items)
	}
	p.do(protocol.SelectionResponse{ID: q.ID, Index: 1})
	q = next[protocol.SelectionRequest](p)
	if len(q.Items) != 8 || !q.Items[0].Current {
		t.Errorf("the levels are %+v", q.Items)
	}
	p.do(protocol.SelectionResponse{ID: q.ID, Index: 5})
	if u := next[protocol.SessionUpdated](p); u.Model != "other-model" || u.ReasoningEffort != "high" {
		t.Errorf("chosen: %+v", u)
	}
	p.do(protocol.SlashCommand{Name: "approvals"})
	q = next[protocol.SelectionRequest](p)
	p.do(protocol.SelectionResponse{ID: q.ID, Index: 0})
	if u := next[protocol.SessionUpdated](p); u.Permissions != "read-only" {
		t.Errorf("chosen: %+v", u)
	}
	p.says("Hi")
	next[protocol.TaskComplete](p)
	if q := p.model.questions()[0]; q.Model != "other-model" || q.Effort != "high" {
		t.Errorf("the model %s is asked, with effort %s", q.Model, q.Effort)
	}
	list, _ := filepath.Glob(filepath.Join(p.set.Sessions, "*"))
	has(t, read(t, list[0]), `"approval":"read"`)
}

// What the person chose holds from then on. It is not taken back with what was
// said, neither now nor when the conversation is opened again.
func TestChoicesStay(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) { set.Approval = modeEdit }, replied{parts: []part{says("One.")}}, replied{parts: []part{says("Two.")}})
	for _, text := range []string{"first message", "second message"} {
		p.says(text)
		next[protocol.TaskComplete](p)
	}
	p.lets(modeRead)
	folder := t.TempDir()
	p.do(protocol.ChangeDirectory{Cwd: folder})
	id := next[protocol.SessionConfigured](p).SessionID
	p.do(protocol.Rewind{UserMessageIndex: 1})
	next[protocol.SessionTitle](p)
	if mode := p.a.mode(); mode != modeRead {
		t.Errorf("after going back, the agent may do %q", mode)
	}
	p.do(protocol.ListSessions{})
	if list := next[protocol.SessionList](p).Sessions; len(list) != 1 || list[0].Cwd != folder || list[0].Title != "first message" {
		t.Errorf("the list has %+v", list)
	}
	p.do(protocol.ResumeSession{ID: id})
	if c := next[protocol.SessionConfigured](p); c.Permissions != "read-only" || c.Cwd != folder {
		t.Errorf("opened again, the conversation has %+v", c)
	}
}

// A conversation in which the agent changes files without asking can go on in a
// folder that the person does not trust. There it asks. Their choice stays, for
// a folder that they trust.
func TestFolderThatIsNotTrusted(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) { set.Approval = modeEdit }, replied{parts: []part{says("Hello.")}},
		replied{parts: []part{uses("t1", "write_file", `{"path":"note.txt","text":"one"}`)}}, replied{parts: []part{says("Done.")}})
	p.says("Hello")
	next[protocol.TaskComplete](p)
	again := func(isTrusted bool) (*page, protocol.SessionConfigured) {
		set := p.set
		set.Trusted = &isTrusted
		q := openPage(t, p.model, set)
		q.do(protocol.ResumeSession{ID: p.a.voice().id})
		return q, next[protocol.SessionConfigured](q)
	}
	q, c := again(false)
	if c.ApprovalMode != modeNamed(modeAsk).approval {
		t.Errorf("the page shows %q", c.ApprovalMode)
	}
	q.says("Write")
	if ask := next[protocol.ApplyPatchApprovalRequest](q); len(ask.Changes) != 1 {
		t.Errorf("the person is asked %+v", ask)
	} else {
		q.do(protocol.PatchApproval{CallID: ask.CallID, Decision: protocol.DecisionDenied})
	}
	next[protocol.TaskComplete](q)
	q.do(protocol.SlashCommand{Name: "approvals"})
	menu := next[protocol.SelectionRequest](q)
	if len(menu.Items) != 2 || menu.Items[0].Current || !menu.Items[1].Current || !strings.Contains(menu.Subtitle, "“Manage Workspace Trust”") {
		t.Errorf("the menu is %+v", menu)
	}
	q.do(protocol.SelectionResponse{ID: menu.ID, Index: -1})
	if _, c := again(true); c.ApprovalMode != modeNamed(modeEdit).approval {
		t.Errorf("in a folder that is trusted, the page shows %q", c.ApprovalMode)
	}
}

// alone runs the test again in a program of its own, and is true there. What a test does to a whole program touches no
// other test then, nor the notes that Go takes of them.
func alone(t *testing.T) bool {
	t.Helper()
	const variable = "TEST_ALONE"
	if os.Getenv(variable) == t.Name() {
		return true
	}
	cmd := exec.Command(os.Args[0], "-test.run=^"+t.Name()+"$")
	cmd.Env = append(os.Environ(), variable+"="+t.Name())
	if said, err := cmd.CombinedOutput(); err != nil {
		t.Fatalf("%v\n%s", err, said)
	}
	return false
}

// fullDisk lets no file of the program grow beyond this size while it works. Only for a test that is alone.
func fullDisk(t *testing.T, most uint64, work func()) {
	t.Helper()
	var limit syscall.Rlimit
	if err := syscall.Getrlimit(syscall.RLIMIT_FSIZE, &limit); err != nil {
		t.Fatal(err)
	}
	if err := syscall.Setrlimit(syscall.RLIMIT_FSIZE, &syscall.Rlimit{Cur: most, Max: limit.Max}); err != nil {
		t.Fatal(err)
	}
	defer func() {
		if err := syscall.Setrlimit(syscall.RLIMIT_FSIZE, &limit); err != nil {
			t.Fatal(err)
		}
	}()
	work()
}

// On a full disk nothing is lost that was saved, and what was said meanwhile
// is saved when there is room again.
func TestFullDisk(t *testing.T) {
	if !alone(t) {
		return
	}
	c := newTalk(t.TempDir(), choiceLine{Model: "m"})
	say := func(text string) error {
		return c.add(talkLine{Events: protocol.EventList{protocol.UserMessage{Message: text}}})
	}
	want := func(texts ...string) {
		t.Helper()
		again, err := openTalk(c.path)
		if err != nil {
			t.Fatal(err)
		}
		for _, one := range []*talk{c, again} {
			var got []string
			for _, e := range one.events {
				got = append(got, e.(protocol.UserMessage).Message)
			}
			if strings.Join(got, "|") != strings.Join(texts, "|") {
				t.Errorf("the conversation is %q, not %q", got, texts)
			}
		}
	}
	if err := c.begin("system", nil, "one"); err != nil {
		t.Fatal(err)
	}
	for _, text := range []string{"one", "two", "three"} {
		if err := say(text); err != nil {
			t.Fatal(err)
		}
	}
	saved := read(t, c.path)
	fullDisk(t, uint64(len(saved)+10), func() {
		if say("four") == nil {
			t.Error("a line that did not fit counts as saved")
		}
	})
	if read(t, c.path) != saved {
		t.Error("a part of a line is in the file")
	}
	if err := say("five"); err != nil {
		t.Error(err)
	}
	want("one", "two", "three", "four", "five")

	// Going back needs a second file. If it does not fit, there is room where the first one was.
	write(t, c.path+".new/x", "")
	if err := c.back(3); err != nil {
		t.Error(err)
	}
	want("one", "two", "three")
	fullDisk(t, 10, func() {
		if c.back(1) == nil {
			t.Error("a conversation that did not fit counts as saved")
		}
	})
	if err := say("another two"); err != nil {
		t.Error(err)
	}
	want("one", "another two")
}

// Where the conversation cannot be saved, the person hears it once, and goes on.
func TestUnsaved(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("One.")}}, replied{parts: []part{says("Two.")}}, replied{parts: []part{says("Two again.")}}, replied{parts: []part{says("Three.")}})
	for _, text := range []string{"first message", "second message"} {
		p.says(text)
		next[protocol.TaskComplete](p)
	}
	p.a.mu.Lock()
	path := p.a.talk.path
	p.a.mu.Unlock()
	if err := os.Remove(path); err != nil {
		t.Fatal(err)
	}
	write(t, filepath.Join(path, "x"), "a folder in its place")
	p.do(protocol.Rewind{UserMessageIndex: 1})
	next[protocol.SessionTitle](p)
	if said := all[protocol.Warning](p); len(said) != 1 || !strings.HasPrefix(said[0].Message, "The conversation could not be saved: ") {
		t.Errorf("the person hears %+v", said)
	}
	p.says("another second message")
	next[protocol.TaskComplete](p)
	if len(all[protocol.Warning](p)) != 0 {
		t.Error("the person hears it again")
	}
	if err := os.RemoveAll(path); err != nil {
		t.Fatal(err)
	}
	p.says("third message")
	next[protocol.TaskComplete](p)
	text := read(t, path)
	has(t, text, "first message", "another second message", "Two again.", "third message", "Three.")
	if n := strings.Count(text, `"head"`); n != 1 || strings.Contains(text, `"second message"`) {
		t.Errorf("the file has %d heads:\n%s", n, cutText(text, 3000))
	}
}
