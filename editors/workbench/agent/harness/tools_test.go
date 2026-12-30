package main

import (
	"encoding/json"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"

	"agenttui/protocol"
)

// use runs tools of the agent, one after the other, and returns what the
// model gets.
func use(t *testing.T, p *page, calls ...string) []string {
	t.Helper()
	var parts []part
	for i := 0; i < len(calls); i += 2 {
		parts = append(parts, uses("t"+calls[i]+string(rune('0'+i)), calls[i], calls[i+1]))
	}
	p.model.then(replied{parts: parts}, replied{parts: []part{says("Done.")}})
	p.says("Use them")
	next[protocol.TaskComplete](p)
	return results(t, p)
}

// results are those of the last tools.
func results(t *testing.T, p *page) []string {
	t.Helper()
	q := p.model.questions()
	var out []string
	for line := range strings.Lines(q[len(q)-1].news()) {
		var m struct{ Role, Content string }
		if json.Unmarshal([]byte(line), &m) == nil && m.Role == "tool" {
			out = append(out, m.Content)
		}
	}
	return out
}

func TestFileTools(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) {
		write(t, filepath.Join(set.Cwd, "ldo.sp"), "* ldo\n.SUBCKT ldo in out\nM1 a b c d nch\n.ENDS\n")
		write(t, filepath.Join(set.Cwd, "sub", "bias.cir"), strings.Repeat("r1 a b 1k\n", 3000))
		write(t, filepath.Join(set.Cwd, "sub", "notes.txt"), "m1 is large\n")
		write(t, filepath.Join(set.Cwd, ".git", "x.sp"), "m1 hidden\n")
		write(t, filepath.Join(set.Cwd, "wave.tr0"), "\x00\x01m1")
	})
	got := use(t, p,
		"read_file", `{"path":"ldo.sp"}`,
		"read_file", `{"path":"sub/bias.cir","first":2999,"lines":5}`,
		"read_file", `{"path":"sub/bias.cir"}`,
		"read_file", `{"path":"wave.tr0"}`,
		"read_file", `{"path":"none.sp"}`,
		"list_files", `{}`,
		"list_files", `{"names":"*.{sp,cir}"}`,
		"search", `{"pattern":"^m1","ignore_case":true}`,
		"search", `{"pattern":"^M1 ","path":"ldo.sp"}`,
		"search", `{"pattern":"r1"}`,
		"search", `{"pattern":"("}`,
		"search", `{"pattern":"m1","path":"wave.tr0"}`,
		"search", `{"pattern":"m9"}`,
		"list_files", `{"names":"*.scs"}`,
	)
	want := []string{
		"     1\t* ldo\n     2\t.SUBCKT ldo in out\n     3\tM1 a b c d nch\n     4\t.ENDS\n",
		"  2999\tr1 a b 1k\n  3000\tr1 a b 1k\n",
		"",
		"Error: this is not a text file",
		"Error: " + p.set.Cwd + "/none.sp: no such file or directory",
		".git/\nldo.sp  (46 B)\nsub/\nwave.tr0  (4 B)\n",
		"ldo.sp  (46 B)\nsub/bias.cir  (30.0 kB)\n",
		"ldo.sp:3: M1 a b c d nch\nsub/notes.txt:1: m1 is large\n",
		"ldo.sp:3: M1 a b c d nch\n",
		"",
		"Error: error parsing regexp: missing closing ): `(`",
		"Error: this is not a text file",
		"Nothing fits.\n",
		"Nothing fits.\n",
	}
	for i := range want {
		if want[i] != "" && got[i] != want[i] {
			t.Errorf("number %d is %q, not %q", i, got[i], want[i])
		}
	}
	has(t, got[2], "  2000\tr1 a b 1k\n(Lines 1 to 2000 of 3000. `first` reads on.)")
	has(t, got[9], "sub/bias.cir:200: r1 a b 1k\n(There are more: only the first 200 are here.)")
}

// What is in another place is read only when the person lets the model.
func TestReadingElsewhere(t *testing.T) {
	home, pdk := t.TempDir(), t.TempDir()
	t.Setenv("HOME", home)
	models := filepath.Join(pdk, "models")
	write(t, filepath.Join(models, "nch.lib"), "* nch\n")
	write(t, filepath.Join(models, "pch.lib"), "* pch\n")
	write(t, filepath.Join(home, "notes.txt"), "a secret of the person\n")
	write(t, filepath.Join(home, ".ssh", "key"), "secret\n")
	write(t, filepath.Join(home, ".netrc"), "machine x password secret\n")
	work := filepath.Join(home, "work")
	write(t, filepath.Join(work, "a.sp"), "m1 d g s b nch\n")
	for link, to := range map[string]string{"link.lib": "nch.lib", "other.lib": "pch.lib"} {
		if err := os.Symlink(filepath.Join(models, to), filepath.Join(work, link)); err != nil {
			t.Fatal(err)
		}
	}
	p := newPage(t, func(set *settings) { set.Cwd = work })
	start := func(calls ...string) {
		var parts []part
		for i := 0; i < len(calls); i += 2 {
			parts = append(parts, uses("t"+string(rune('0'+i)), calls[i], calls[i+1]))
		}
		p.model.then(replied{parts: parts}, replied{parts: []part{says("Done.")}})
		p.says("Look")
	}
	answer := func(question, action, persist string) {
		t.Helper()
		ask := next[protocol.ElicitationRequest](p)
		if ask.Message != question {
			t.Errorf("asked: %s\nnot:   %s", ask.Message, question)
		}
		p.do(protocol.ResolveElicitation{ServerName: ask.ServerName, RequestID: ask.RequestID, Action: action, Persist: persist})
	}
	const file, folder, all = "Read this file? It is not in the folder of the conversation:\n", "Read this folder? It is not in the folder of the conversation:\n", "\n“For this session” allows all of "
	start(
		"read_file", `{"path":"link.lib"}`,
		"search", `{"pattern":"nch"}`,
		"read_file", `{"path":"`+models+`/pch.lib"}`,
		"list_files", `{"path":"`+models+`"}`,
		"read_file", `{"path":"link.lib"}`,
		"read_file", `{"path":"~/.ssh/key"}`,
		"read_file", `{"path":"~/notes.txt"}`,
		"read_file", `{"path":"`+pdk+`/none.lib"}`,
	)
	answer(file+models+"/nch.lib"+all+models, protocol.ElicitationAccept, "")
	answer(file+models+"/pch.lib"+all+models, protocol.ElicitationAccept, protocol.PersistSession)
	answer(file+home+"/.ssh/key"+all+home+"/.ssh", protocol.ElicitationCancel, "")
	answer(file+home+"/notes.txt", protocol.ElicitationDecline, "")
	next[protocol.TaskComplete](p)
	got := results(t, p)
	for i, want := range []string{"     1\t* nch\n", "a.sp:1: m1 d g s b nch\nlink.lib:1: * nch\n(Not searched, because the person has to allow it first: other.lib. read_file asks them about one.)\n",
		"     1\t* pch\n", "nch.lib  (6 B)\npch.lib  (6 B)\n", "     1\t* nch\n", "Error: The person said no", "Error: The person said no", "Error: " + pdk + "/none.lib: no such file"} {
		if !strings.HasPrefix(got[i], want) {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}

	// A yes for a file holds for all of its parts, and before a change the file is read, too.
	p = newPage(t, func(set *settings) { set.Cwd = work })
	start(
		"edit_file", `{"path":"`+models+`/nch.lib","edits":[{"old":"* secret","new":"* x"}]}`,
		"edit_file", `{"path":"`+models+`/nch.lib","edits":[{"old":"* nch","new":"* NCH"}]}`,
		"read_file", `{"path":"`+models+`/nch.lib"}`,
		"list_files", `{"path":"`+models+`"}`,
	)
	answer(file+models+"/nch.lib"+all+models, protocol.ElicitationDecline, "")
	answer(file+models+"/nch.lib"+all+models, protocol.ElicitationAccept, "")
	ask := next[protocol.ApplyPatchApprovalRequest](p)
	p.do(protocol.PatchApproval{CallID: ask.CallID, Decision: protocol.DecisionDenied})
	answer(folder+models, protocol.ElicitationAccept, "")
	next[protocol.TaskComplete](p)
	got = results(t, p)
	for i, want := range []string{"Error: The person said no: this is not in the folder", "Error: The person said no to this change", "     1\t* nch\n", "nch.lib  (6 B)\n"} {
		if !strings.HasPrefix(got[i], want) {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}

	// In the home folder itself, its hidden files are still asked about.
	p = newPage(t, func(set *settings) { set.Cwd = home })
	start("read_file", `{"path":"notes.txt"}`, "search", `{"pattern":"secret"}`, "search", `{"pattern":"secret","path":".ssh"}`)
	answer(folder+home+"/.ssh", protocol.ElicitationAccept, "")
	next[protocol.TaskComplete](p)
	for i, want := range []string{"     1\ta secret of the person\n", "notes.txt:1: a secret of the person\n(Not searched, because the person has to allow it first: .netrc, work/link.lib, work/other.lib. read_file", ".ssh/key:1: secret\n"} {
		if got := results(t, p); !strings.HasPrefix(got[i], want) {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}
}

// Folders of a project are often links to a larger disk. The one that the
// person works in is gone through as if it was none; the others are named.
func TestLinkedFolders(t *testing.T) {
	t.Parallel()
	disk, pdk := t.TempDir(), t.TempDir()
	write(t, filepath.Join(disk, "a.sp"), "m1 d g s b nch\n")
	write(t, filepath.Join(disk, "blocks", "b.sp"), "m2 d g s b nch\n")
	write(t, filepath.Join(disk, ".old", "c.sp"), "m3 d g s b nch\n")
	write(t, filepath.Join(pdk, "nch.sp"), "* nch\n")
	for link, to := range map[string]string{"models": pdk, "same": "blocks", "old": ".old", "loop": ".", "gone": "nowhere"} {
		if err := os.Symlink(to, filepath.Join(disk, link)); err != nil {
			t.Fatal(err)
		}
	}
	p := newPage(t, func(set *settings) {
		set.Cwd = filepath.Join(set.Cwd, "project")
		if err := os.Symlink(disk, set.Cwd); err != nil {
			t.Fatal(err)
		}
	})
	got := use(t, p, "search", `{"pattern":"nch"}`, "list_files", `{"names":"*.sp"}`, "search", `{"pattern":"nch","path":"old"}`)
	const rest = "(Links to other folders, which were not looked into: models, old. Give one as `path`.)\n"
	for i, want := range []string{
		"a.sp:1: m1 d g s b nch\nblocks/b.sp:1: m2 d g s b nch\n" + rest,
		"a.sp  (15 B)\nblocks/b.sp  (15 B)\n" + rest,
		"old/c.sp:1: m3 d g s b nch\n",
	} {
		if got[i] != want {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}
}

// Without a question the agent changes the work of the person, but nothing
// that is hidden beside it: git runs its hooks, a simulator its settings.
func TestHiddenFilesAreAskedAbout(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) {
		set.Approval = modeEdit
		write(t, filepath.Join(set.Cwd, ".git", "hooks", "README"), "")
		if err := os.Symlink(".git/hooks", filepath.Join(set.Cwd, "tools")); err != nil {
			t.Fatal(err)
		}
	})
	for _, path := range []string{".git/hooks/pre-commit", "tools/pre-push", ".cdsinit"} {
		p.model.then(replied{parts: []part{uses("t1", "write_file", `{"path":"`+path+`","text":"#!/bin/sh\n"}`)}}, replied{parts: []part{says("Done.")}})
		p.says("Write it")
		ask := next[protocol.ApplyPatchApprovalRequest](p)
		if _, isIt := ask.Changes[filepath.Join(p.set.Cwd, path)]; !isIt {
			t.Errorf("asked for %+v", ask)
		}
		p.do(protocol.PatchApproval{CallID: ask.CallID, Decision: protocol.DecisionDenied})
		next[protocol.TaskComplete](p)
	}
}

func TestWriteFile(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) {
		set.Approval = modeEdit
		write(t, filepath.Join(set.Cwd, "old.sp"), "* old\nm1 a b c d nch\n")
		write(t, filepath.Join(set.Cwd, "real", "x.sp"), "* x\n")
		if err := os.Symlink("real/x.sp", filepath.Join(set.Cwd, "link.sp")); err != nil {
			t.Fatal(err)
		}
		if err := os.Chmod(filepath.Join(set.Cwd, "real", "x.sp"), 0o640); err != nil {
			t.Fatal(err)
		}
	})
	got := use(t, p,
		"write_file", `{"path":"old.sp","text":"* new\n"}`,
		"edit_file", `{"path":"old.sp","edits":[{"old":"* old\nm1 a b","new":"* old\nm1 x y"}]}`,
		"write_file", `{"path":"old.sp","text":"* new\n"}`,
		"edit_file", `{"path":"link.sp","edits":[{"old":"* x","new":"* y"}]}`,
		"edit_file", `{"path":"link.sp","edits":[{"old":"* y","new":"* y"}]}`,
		"edit_file", `{"path":"link.sp","edits":[{"old":"* y","new":"* z"},{"old":"y","new":"zz"}]}`,
	)
	for i, part := range []string{"Error: old.sp is there already", "Done: old.sp is changed.", "Done: old.sp is changed.", "Done: link.sp is changed.", "Error: This changes nothing.", "Error: Two of the edits are for the same text."} {
		has(t, got[i], part)
	}
	if text := read(t, filepath.Join(p.set.Cwd, "old.sp")); text != "* new\n" {
		t.Errorf("old.sp is %q", text)
	}
	info, err := os.Lstat(filepath.Join(p.set.Cwd, "link.sp"))
	if err != nil || info.Mode()&os.ModeSymlink == 0 || read(t, filepath.Join(p.set.Cwd, "real", "x.sp")) != "* y\n" {
		t.Error("the link was replaced by a file")
	}
	if info, _ := os.Stat(filepath.Join(p.set.Cwd, "real", "x.sp")); info.Mode().Perm() != 0o640 {
		t.Errorf("the rights are now %s", info.Mode())
	}
	if rest, _ := filepath.Glob(filepath.Join(p.set.Cwd, "*", ".circuit-agent-*")); len(rest) != 0 {
		t.Errorf("left over: %s", rest)
	}
}

// The model writes "\n". The file keeps what it has at the end of its lines,
// also when that is not the same everywhere.
func TestLineEnds(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) {
		set.Approval = modeEdit
		write(t, filepath.Join(set.Cwd, "dos.sp"), "* one\r\n* two\r\n* three")
		write(t, filepath.Join(set.Cwd, "mixed.sp"), "* one\r\n* two\n* three\n* four\r\n* five\r\n")
		write(t, filepath.Join(set.Cwd, "anew.sp"), "* one\r\n* two\r\n")
	})
	got := use(t, p,
		"edit_file", `{"path":"dos.sp","edits":[{"old":"one","new":"1\r\n* 1a"},{"old":"\n* two\n* three","new":"\n* 2\n* 3\n"}]}`,
		"edit_file", `{"path":"mixed.sp","edits":[{"old":"* one\n* two\n* th","new":"* 1\n* 2\n* th"},{"old":"ree\n","new":"ree\n* 3a\n"},{"old":"* four\r\n* five\n","new":"* 4\n"}]}`,
		"read_file", `{"path":"anew.sp"}`, "write_file", `{"path":"anew.sp","text":"* one\n* 2\n* 3\n"}`,
	)
	for i, want := range []string{"Done: dos.sp is changed.", "Done: mixed.sp is changed.", "     1\t* one\n     2\t* two\n", "Done: anew.sp is changed."} {
		if got[i] != want {
			t.Errorf("number %d is %q, not %q", i, got[i], want)
		}
	}
	for name, want := range map[string]string{"dos.sp": "* 1\r\n* 1a\r\n* 2\r\n* 3\r\n", "mixed.sp": "* 1\r\n* 2\r\n* three\n* 3a\n* 4\r\n", "anew.sp": "* one\r\n* 2\r\n* 3\r\n"} {
		if text := read(t, filepath.Join(p.set.Cwd, name)); text != want {
			t.Errorf("%s is %q, not %q", name, text, want)
		}
	}
}

// Where a design is under version control, a file that is not checked out is
// write-protected. It is not replaced by another one.
func TestWriteProtected(t *testing.T) {
	t.Parallel()
	bench := newFakeBench(t)
	p := newPage(t, func(set *settings) {
		set.Workbench = bench.path
		for _, name := range []string{"a.sp", "open.sp"} {
			write(t, filepath.Join(set.Cwd, name), "* checked in\n")
			if err := os.Chmod(filepath.Join(set.Cwd, name), 0o444); err != nil {
				t.Fatal(err)
			}
		}
		bench.tabs = []string{filepath.Join(set.Cwd, "open.sp")}
	})
	got := use(t, p, "read_file", `{"path":"a.sp"}`, "edit_file", `{"path":"a.sp","edits":[{"old":"in","new":"out"}]}`, "write_file", `{"path":"a.sp","text":"* new\n"}`, "edit_file", `{"path":"open.sp","edits":[{"old":"in","new":"out"}]}`)
	for i, name := range []string{"", "a.sp", "a.sp", "open.sp"} {
		if name != "" && !strings.HasPrefix(got[i], "Error: "+name+" is write-protected.") {
			t.Errorf("number %d is %q", i, got[i])
		}
	}
	if text := read(t, filepath.Join(p.set.Cwd, "a.sp")); text != "* checked in\n" {
		t.Errorf("a.sp is %q", text)
	}
	bench.mu.Lock()
	defer bench.mu.Unlock()
	if len(bench.written) > 0 {
		t.Errorf("the editor got %q", bench.written)
	}
}

// A netlist that does not fit on the disk any more stays as it was.
func TestWriteOnAFullDisk(t *testing.T) { // (the limit holds for the whole program: not beside others)
	folder := t.TempDir()
	path := filepath.Join(folder, "ldo.sp")
	write(t, path, "* ldo\n")
	try := func(how string) {
		t.Helper()
		var err error
		fullDisk(t, 100, func() { err = replace(path, strings.Repeat("r1 a b 1k\n", 100)) })
		if err == nil || !strings.HasPrefix(plain(err).Error(), path+": ") {
			t.Errorf("%s: the error is %v", how, err)
		}
		if text := read(t, path); text != "* ldo\n" {
			t.Errorf("%s: the netlist is now %q", how, cutText(text, 40))
		}
	}
	try("a new file in its place")
	if err := os.Link(path, filepath.Join(folder, "other.sp")); err != nil {
		t.Fatal(err)
	}
	try("a file with two names")
	if all, _ := os.ReadDir(folder); len(all) != 2 {
		t.Errorf("left over: %v", all)
	}
}

func TestDifference(t *testing.T) {
	t.Parallel()
	big := strings.Repeat("r1 a b 1k\n", 1000)
	for _, c := range []struct{ before, after, want string }{
		{"a\nb\nc\n", "a\nx\nc\n", "@@ -1,3 +1,3 @@\n a\n-b\n+x\n c\n"},
		{"a\nb", "a\nb\n", "@@ -1,2 +1,2 @@\n a\n-b\n\\ No newline at end of file\n+b\n"},
		{"", "a\n", "@@ -0,0 +1 @@\n+a\n"},
		{big + "x\n" + big, big + "y\nz\n" + big, "@@ -998,7 +998,8 @@\n r1 a b 1k\n r1 a b 1k\n r1 a b 1k\n-x\n+y\n+z\n r1 a b 1k\n r1 a b 1k\n r1 a b 1k\n"},
	} {
		if got := difference(c.before, c.after, nil); got != c.want {
			t.Errorf("the difference is\n%s\nnot\n%s", got, c.want)
		}
	}
}

func TestCommands(t *testing.T) {
	t.Parallel()
	p := newPage(t, func(set *settings) { write(t, filepath.Join(set.Cwd, "ldo.sp"), "* ldo\n") },
		replied{parts: []part{uses("t1", "exec_command", `{"cmd":"cat ldo.sp","reason":"To see it."}`), uses("t2", "exec_command", `{"cmd":"cat ldo.sp ldo.sp"}`), uses("t3", "exec_command", `{"cmd":"cat ldo.sp; echo $OPENAI_API_KEY-"}`)}},
		replied{parts: []part{uses("t4", "exec_command", `{"cmd":"read x; echo got $x; read y","tty":true,"yield_time_ms":250}`)}},
	)
	p.says("Run")
	q := next[protocol.ExecApprovalRequest](p)
	if q.Reason != "To see it." || !slices.Equal(q.ProposedPrefix, []string{"cat"}) || q.Cwd != p.set.Cwd {
		t.Errorf("asked: %+v", q)
	}
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApprovedForPrefix, Prefix: q.ProposedPrefix})
	q = next[protocol.ExecApprovalRequest](p) // for the third: it is more than one command
	if q.Command[2] != "cat ldo.sp; echo $OPENAI_API_KEY-" || q.ProposedPrefix != nil {
		t.Errorf("asked: %+v", q)
	}
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	q = next[protocol.ExecApprovalRequest](p)
	if end := all[protocol.ExecCommandEnd](p); len(end) != 1 || end[0].AggregatedOutput != "* ldo\n-\n" {
		t.Errorf("the command has the key: %+v", end)
	}
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	begin := next[protocol.ExecCommandBegin](p)
	p.model.then(
		replied{parts: []part{uses("t5", "write_stdin", `{"session_id":`+begin.ProcessID+`,"chars":"rm -rf\n"}`), uses("t6", "write_stdin", `{"session_id":`+begin.ProcessID+`,"chars":"\u0003"}`)}},
		replied{parts: []part{says("Done.")}})
	ask := next[protocol.ElicitationRequest](p)
	has(t, ask.Message, "Type this into `read x; echo got $x; read y`?")
	p.do(protocol.ResolveElicitation{ServerName: ask.ServerName, RequestID: ask.RequestID, Action: protocol.ElicitationDecline})
	next[protocol.TaskComplete](p)
	text := p.model.questions()
	has(t, string(text[2].raw), "Process running with session ID "+begin.ProcessID, "<command_sessions>", begin.ProcessID+": running")
	has(t, string(text[3].raw), "The person said no. Nothing was typed.")
}

// Who lets the agent only look can still have a command running. The model may
// follow and stop it, but not type into it: that is as good as a command.
func TestTypingWhileOnlyLooking(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{uses("t1", "exec_command", `{"cmd":"read x; echo got $x; read y","tty":true,"yield_time_ms":250}`)}}, replied{parts: []part{says("It waits.")}})
	p.says("Run")
	q := next[protocol.ExecApprovalRequest](p)
	p.do(protocol.ExecApproval{CallID: q.CallID, Decision: protocol.DecisionApproved})
	session := `{"session_id":` + next[protocol.ExecCommandBegin](p).ProcessID
	next[protocol.TaskComplete](p)
	p.model.then(replied{parts: []part{uses("t2", "write_stdin", session+`,"chars":"one\n"}`)}}, replied{parts: []part{says("Done.")}})
	p.says("Type")
	ask := next[protocol.ElicitationRequest](p)
	p.do(protocol.ResolveElicitation{ServerName: ask.ServerName, RequestID: ask.RequestID, Action: protocol.ElicitationAccept, Persist: protocol.PersistSession})
	next[protocol.TaskComplete](p)
	has(t, results(t, p)[0], "got one")

	p.lets(modeRead)
	got := use(t, p, "write_stdin", session+`,"chars":"two\n"}`, "write_stdin", session+`,"chars":"\u0003"}`)
	if !strings.HasPrefix(got[0], "Error: The person lets you only look") {
		t.Errorf("typing gives %q", got[0])
	}
	has(t, got[1], "Process exited")
}

func TestWords(t *testing.T) {
	t.Parallel()
	for command, want := range map[string]string{
		"git status -s":           "git status",
		"git -C x status":         "",
		"hspice tb.sp -o out":     "hspice",
		"'hspice' tb.sp":          "hspice",
		"ls":                      "ls",
		"ls; rm x":                "",
		"ls && rm x":              "",
		"ls $(rm x)":              "",
		"ls `rm x`":               "",
		`grep "a$(rm x)" f`:       "",
		`grep "a;b" f`:            "grep",
		"ls > f":                  "",
		"ls\nrm x":                "",
		"FOO=1 ls":                "",
		"./run.sh":                "",
		"bash -c ls":              "",
		"bsub hspice tb.sp":       "",
		"python3 plot.py":         "",
		"python3.11 plot.py":      "",
		"tclsh8.6 x.tcl":          "",
		"pip3 list":               "pip3 list",
		"p4 edit ldo.sp":          "p4 edit",
		"virtuoso -replay x.il":   "",
		"":                        "",
		`echo 'it is $5; really'`: "echo",
		`echo 'not closed`:        "",
		`echo a\;b`:               "",

		"/tools/hspice/bin/hspice -i tb.sp": "/tools/hspice/bin/hspice",
		"/tools/bin/git status":             "/tools/bin/git status",
		"/tools/bin/python3 plot.py":        "",
		"/mine/bin/hspice -i tb.sp":         "", // (its folder can be written)
		"/tools/../mine/hspice tb.sp":       "",
		"tools/hspice tb.sp":                "",
	} {
		if got := strings.Join(prefixOf(command, func(path string) bool { return strings.HasPrefix(path, "/mine") }), " "); got != want {
			t.Errorf("%q offers %q, not %q", command, got, want)
		}
	}

	// Behind a link, and on the way to there, is another place that can be written.
	folder := t.TempDir()
	write(t, filepath.Join(folder, "tools/2024/hspice"), "")
	write(t, filepath.Join(folder, "mine/spectre"), "")
	for link, to := range map[string]string{"tools/hspice": "2024/hspice", "tools/spectre": "../mine/spectre", "tools/around": filepath.Join(folder, "mine/link"), "mine/link": "../tools/hspice", "tools/loop": "loop"} {
		if err := os.Symlink(to, filepath.Join(folder, link)); err != nil {
			t.Fatal(err)
		}
	}
	for name, want := range map[string]bool{"hspice": true, "spectre": false, "around": false, "loop": true} {
		got := prefixOf(filepath.Join(folder, "tools", name)+" tb.sp", func(path string) bool { return strings.HasPrefix(path, filepath.Join(folder, "mine")) })
		if (len(got) > 0) != want {
			t.Errorf("%s offers %q", name, got)
		}
	}
}

func TestShell(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil, replied{parts: []part{says("I see.")}})
	p.do(protocol.ShellCommand{Command: "echo hello; exit 3"})
	end := next[protocol.ExecCommandEnd](p)
	if end.ExitCode != 3 || end.AggregatedOutput != "hello\n" || end.Source != protocol.SourceUserShell {
		t.Errorf("the command ended with %+v", end)
	}
	next[protocol.TaskComplete](p)
	p.do(protocol.ShellCommand{Command: "sleep 60"})
	next[protocol.ExecCommandBegin](p)
	p.do(protocol.Interrupt{})
	if end := next[protocol.ExecCommandEnd](p); end.ExitCode != -1 {
		t.Errorf("the command ended with %+v", end)
	}
	next[protocol.TurnAborted](p)
	p.says("What was that?")
	next[protocol.TaskComplete](p)
	has(t, string(p.model.questions()[0].Messages[0]), "<user_shell_command>", "echo hello; exit 3", "Exit code: 3", "command aborted by user", "What was that?")
}

func TestPieces(t *testing.T) {
	t.Parallel()
	var live strings.Builder
	p := &pieces{say: func(s string) { live.WriteString(s) }}
	for _, b := range []byte("Ω µ ok\n") {
		if _, err := p.Write([]byte{b}); err != nil {
			t.Fatal(err)
		}
	}
	if live.String() != "Ω µ ok\n" || p.String() != "Ω µ ok\n" {
		t.Errorf("live %q, kept %q", live.String(), p.String())
	}
	for range 100 {
		_, _ = p.Write([]byte(strings.Repeat("x", 10_000)))
	}
	if n := len(p.String()); n > 3*mostKept+10_000 {
		t.Errorf("%d bytes are kept", n)
	}
}
