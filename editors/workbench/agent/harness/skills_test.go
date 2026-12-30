package main

import (
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"syscall"
	"testing"

	"agenttui/protocol"
)

func TestSkills(t *testing.T) {
	home, repo, own := real(t.TempDir()), real(t.TempDir()), real(t.TempDir())
	t.Setenv("HOME", home)
	add := func(folder, name, about string) string {
		path := filepath.Join(folder, "SKILL.md")
		write(t, path, "---\nname: "+name+"\ndescription: "+about+"\n---\n# How "+name+" is done\n")
		return path
	}
	mine, theirs := filepath.Join(home, ".agents", "skills"), filepath.Join(repo, ".agents", "skills")
	add(filepath.Join(own, "verify"), "verify", "with the simulator")
	write(t, filepath.Join(own, "verify", "hspice.md"), "hspice -i\n")
	other := add(filepath.Join(own, "other"), "other", "comes with the program")
	verify := add(filepath.Join(mine, "verify"), "verify", "as I do it")
	layout := add(filepath.Join(home, "dotfiles", "layout"), "layout", "is a link")
	write(t, filepath.Join(mine, "broken", "SKILL.md"), "# No head\n")
	write(t, filepath.Join(mine, "README"), "no skill\n")
	add(filepath.Join(mine, "verify-old"), "verify", "the one of last year")
	write(t, filepath.Join(mine, "large", "SKILL.md"), "---\nname: large\ndescription: x\n---\n"+strings.Repeat("x", mostGuide))
	if err := os.MkdirAll(filepath.Join(mine, "pipe"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := syscall.Mkfifo(filepath.Join(mine, "pipe", "SKILL.md"), 0o600); err != nil { // (who reads it waits for ever)
		t.Fatal(err)
	}
	write(t, filepath.Join(home, ".agents", "key"), "secret\n")
	for from, to := range map[string]string{filepath.Join(mine, "layout"): filepath.Dir(layout), filepath.Join(mine, "verify", "key"): filepath.Join(home, ".agents", "key")} {
		if err := os.Symlink(to, from); err != nil {
			t.Fatal(err)
		}
	}
	layout = filepath.Join(mine, "layout", "SKILL.md")
	team := add(filepath.Join(theirs, "team"), "team", "of this repository")
	write(t, filepath.Join(repo, ".git", "HEAD"), "")
	write(t, filepath.Join(repo, "blocks", "ldo", "ldo.sp"), "* ldo\n")

	model := newStandIn(t)
	set := testSettings(t, model)
	set.Cwd, set.Skills = filepath.Join(repo, "blocks", "ldo"), own
	p := openPage(t, model, set)
	list := func(p *page) (names []string, broken []protocol.SkillError) {
		p.do(protocol.ListSkills{})
		got := next[protocol.SkillsList](p)
		for _, s := range got.Skills {
			names = append(names, fmt.Sprintf("%s %s %v %s: %s", s.Scope, s.Name, s.Enabled, s.Path, s.Description))
		}
		return names, got.Errors
	}
	want := []string{"repo team true " + team + ": of this repository", "user layout true " + layout + ": is a link", "user verify true " + verify + ": as I do it", "system other true " + other + ": comes with the program"}
	got, broken := list(p)
	if !reflect.DeepEqual(got, want) {
		t.Errorf("the skills are\n%s", strings.Join(got, "\n"))
	}
	for i, one := range [][2]string{{"broken", "it does not begin with a name"}, {"large", "it is larger than 1.0 MB"}, {"pipe", "it is not a regular file"}, {"verify-old", "the skill beside it in verify has the same name"}} {
		if len(broken) != 4 || broken[i].Path != filepath.Join(mine, one[0], "SKILL.md") || !strings.HasPrefix(broken[i].Message, one[1]) {
			t.Fatalf("broken: %+v", broken)
		}
	}

	// One that is switched off stays so, in other windows, too: in new ones and
	// in one that is open.
	window := openPage(t, model, set)
	p.do(protocol.SetSkillEnabled{Path: other, Enabled: false})
	p.do(protocol.SetSkillEnabled{Path: team, Enabled: false})
	p.do(protocol.SetSkillEnabled{Path: team, Enabled: true})
	list(p)
	want[3] = strings.Replace(want[3], "true", "false", 1)
	for _, p := range []*page{openPage(t, model, set), window} {
		if got, _ := list(p); !reflect.DeepEqual(got, want) {
			t.Errorf("the skills are\n%s", strings.Join(got, "\n"))
		}
	}
	p = window
	p.do(protocol.SetSkillEnabled{Path: "/none/SKILL.md"})
	has(t, next[protocol.Error](p).Message, "it is not there any more")

	// The model knows the others, gets the one that the person names, and reads
	// their files without a question: but nothing that a link in them leads to.
	model.then(replied{parts: []part{says("Done.")}})
	p.do(protocol.UserInput{Text: "Do it with $layout", Skills: []protocol.SkillRef{{Name: "layout", Path: layout}, {Name: "none", Path: "/none/SKILL.md"}}})
	next[protocol.TaskComplete](p)
	q := model.questions()[0]
	has(t, string(q.System), "# Skills", "- `team` ("+team+"): of this repository\\n- `layout` ("+layout+"): is a link\\n- `verify` ("+verify+"): as I do it")
	if strings.Contains(string(q.System), "comes with the program") {
		t.Error("the model is told of a skill that is switched off")
	}
	has(t, q.news(), `<skill name=\"layout\" file=\"`+layout+`\">\n---\nname: layout`, `Do it with $layout`)
	texts := use(t, p, "read_file", `{"path":"`+team+`"}`, "read_file", `{"path":"~/.agents/skills/layout/SKILL.md"}`, "list_files", `{"path":"`+filepath.Dir(verify)+`"}`, "read_file", `{"path":"`+own+`/verify/hspice.md"}`)
	for i, want := range []string{"     1\t---\n     2\tname: team\n", "     1\t---\n     2\tname: layout\n", "SKILL.md  (", "     1\thspice -i\n"} {
		if !strings.HasPrefix(texts[i], want) {
			t.Errorf("number %d is %q, not %q", i, texts[i], want)
		}
	}
	for _, path := range []string{filepath.Join(mine, "verify", "key"), filepath.Join(home, ".agents", "key"), filepath.Join(mine, "README")} {
		if question, _ := asks(t, p, "read_file", `{"path":"`+path+`"}`, protocol.ElicitationDecline, ""); !strings.HasPrefix(question, "Read this file?") {
			t.Errorf("for %s it asks %q", path, question)
		}
	}
}

// In the middle of a conversation skills come and go. The model hears of that
// with the next message, and once.
func TestNewsOfSkills(t *testing.T) {
	home, own, other := real(t.TempDir()), real(t.TempDir()), real(t.TempDir())
	t.Setenv("HOME", home)
	add := func(folder, name string) string {
		path := filepath.Join(folder, name, "SKILL.md")
		write(t, path, "---\nname: "+name+"\ndescription: about it\n---\n")
		return path
	}
	mine, last := add(filepath.Join(home, ".agents", "skills"), "mine"), add(own, "last")
	model := newStandIn(t)
	set := testSettings(t, model)
	set.Skills = own
	p := openPage(t, model, set)
	hears := func(want string) {
		t.Helper()
		model.then(replied{parts: []part{says("Fine.")}})
		p.says("Go on")
		next[protocol.TaskComplete](p)
		all := model.questions()
		news := all[len(all)-1].news()
		if told := strings.Contains(news, "<skills>"); told != (want != "") || !strings.Contains(news, want) {
			t.Errorf("it hears %s, not %q", news, want)
		}
	}
	put := func(path string, isWanted bool) {
		p.do(protocol.SetSkillEnabled{Path: path, Enabled: isWanted})
		p.do(protocol.ListSkills{})
		next[protocol.SkillsList](p)
	}
	hears("")
	put(last, false) // (what is left is the beginning of the old list)
	hears("- `mine` (" + mine + "): about it\\n</skills>")
	hears("")
	put(mine, false)
	hears(`\n\n(none)\n</skills>`)
	hears("")
	put(last, true)
	hears(`\n\n# Skills\n\n`)
	p.do(protocol.ChangeDirectory{Cwd: other})
	next[protocol.SessionConfigured](p)
	hears("")
	add(filepath.Join(other, ".agents", "skills"), "new")
	hears("- `new` (")
	// (one in the encoding of an old editor)
	write(t, filepath.Join(other, ".agents", "skills", "old", "SKILL.md"), "---\nname: old\ndescription: \xd1\xe9\xd6\xa4 of an LDO\n---\n")
	hears(" of an LDO\\n")
	hears("")

	// The summary has nothing of that.
	model.then(replied{parts: []part{says("They look at skills.")}})
	p.do(protocol.SlashCommand{Name: "compact"})
	next[protocol.TaskComplete](p)
	hears("- `new` (")
	hears("")
}

// What the model is told of all skills goes with every question.
func TestVeryManySkills(t *testing.T) {
	t.Parallel()
	p := newPage(t, nil)
	add := func(count int) string {
		for i := range count {
			name := fmt.Sprintf("skill-%03d", i)
			write(t, filepath.Join(p.set.Cwd, ".agents", "skills", name, "SKILL.md"), "---\nname: "+name+"\ndescription: "+strings.Repeat("x", 1000)+"\n---\n")
		}
		return p.a.aboutSkills(p.set.Cwd)
	}
	few, many := add(10), add(300)
	if strings.Count(few, "\n- `skill-") != 10 || strings.Count(few, ": xxx") != 10 {
		t.Errorf("of ten skills it is told %s", cutText(few, 2000))
	}
	if len(many) > 2*mostSkills || strings.Count(many, ": xxx") < 10 || !strings.Contains(many, "/SKILL.md)\n- ") || !strings.Contains(many, " more. The person can name one.)") {
		t.Errorf("of very many it is told %d characters: %s", len(many), cutText(many, 2000))
	}
}

func TestHeadOfASkill(t *testing.T) {
	t.Parallel()
	for text, want := range map[string]map[string]string{
		"--- \nname: 'a'  # mine\ndescription: |2-\n   One: # 1\n   two.\n---\t\n":                             {"name": "a", "description": "One: # 1 two."},
		"---\nname : a # mine\ndescription: Use it # when\n  you like#it\n---\n":                               {"name": "a", "description": "Use it you like#it"},
		"---\ndescription: \"Two: # lines\n  of it.\" # really\nname: a\n---\n":                                {"name": "a", "description": "Two: # lines of it."},
		"---\ndescription: 'Two: # lines\n\n  of ''it''.' # really\nname: a\n---\n":                            {"name": "a", "description": "Two: # lines of 'it'."},
		"---\nname: a\ndescription: Use it when: x\n---\n\n---\nname: b\n":                                     {"name": "a", "description": "Use it when: x"},
		"\uFEFF---\r\nname: \"a \\\"b\\\"\"\r\ndescription: 'it''s \"so\"'\r\n---\r\n":                         {"name": `a "b"`, "description": `it's "so"`},
		"---\n# a remark\nname: a\ndescription: >-\n  Two lines\n  of it.\nmetadata:\n  version: 1\n---\nText": {"name": "a", "description": "Two lines of it.", "metadata": "version: 1"},
		"---\nname: a\ndescription: Two lines\n  of it.\n":                                                     {},
		"name: a\n---\n": {},
		"":               {},
	} {
		if got := headOf(text); !reflect.DeepEqual(got, want) {
			t.Errorf("%q has the head %q", text, got)
		}
	}
}
