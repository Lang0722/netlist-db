package main

import (
	"fmt"
	"os"
	"path/filepath"
	"reflect"
	"strings"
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
	list := func() (names []string, broken []protocol.SkillError) {
		p.do(protocol.ListSkills{})
		got := next[protocol.SkillsList](p)
		for _, s := range got.Skills {
			names = append(names, fmt.Sprintf("%s %s %v %s: %s", s.Scope, s.Name, s.Enabled, s.Path, s.Description))
		}
		return names, got.Errors
	}
	want := []string{"repo team true " + team + ": of this repository", "user layout true " + layout + ": is a link", "user verify true " + verify + ": as I do it", "system other true " + other + ": comes with the program"}
	got, broken := list()
	if !reflect.DeepEqual(got, want) {
		t.Errorf("the skills are\n%s", strings.Join(got, "\n"))
	}
	if len(broken) != 1 || broken[0].Path != filepath.Join(mine, "broken", "SKILL.md") || !strings.HasPrefix(broken[0].Message, "it does not begin with a name") {
		t.Errorf("broken: %+v", broken)
	}

	// One that is switched off stays so, in other windows, too.
	p.do(protocol.SetSkillEnabled{Path: other, Enabled: false})
	p.do(protocol.SetSkillEnabled{Path: team, Enabled: false})
	p.do(protocol.SetSkillEnabled{Path: team, Enabled: true})
	list()
	p = openPage(t, model, set)
	want[3] = strings.Replace(want[3], "true", "false", 1)
	if got, _ := list(); !reflect.DeepEqual(got, want) {
		t.Errorf("the skills are\n%s", strings.Join(got, "\n"))
	}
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

func TestHeadOfASkill(t *testing.T) {
	t.Parallel()
	for text, want := range map[string]map[string]string{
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
