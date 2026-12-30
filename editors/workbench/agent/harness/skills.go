package main

import (
	"cmp"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"syscall"

	"agenttui/protocol"
)

// A skill tells the model how to do one kind of work. It is a folder with the
// file SKILL.md, which begins with a name and a description, and with what else
// it needs: the format of agentskills.io, which other agents read, too. The
// model knows the names and the descriptions, and reads the file when it has
// such work.

type skill struct {
	name, about string
	path        string // of its SKILL.md
	scope       string // whose it is
}

// A shelf is a folder with skills.
type shelf struct{ path, scope string }

const mostSkills = 16_000 // what the model is told of all of them

// shelves are those for a conversation in this folder. A skill of the project,
// or of the person, takes the place of a later one with the same name.
func (a *agent) shelves(folder string) []shelf {
	var all []shelf
	for _, at := range upward(folder) {
		all = append(all, shelf{filepath.Join(at, ".agents", "skills"), "repo"})
	}
	all = append(all, shelf{filepath.Join(home(), ".agents", "skills"), "user"})
	if a.set.Skills != "" {
		all = append(all, shelf{a.set.Skills, "system"})
	}
	return all
}

func (a *agent) skills(folder string) (all []skill, broken []protocol.SkillError) {
	for _, from := range a.shelves(folder) {
		entries, _ := os.ReadDir(from.path)
		for _, entry := range entries {
			s := skill{path: filepath.Join(from.path, entry.Name(), "SKILL.md"), scope: from.scope}
			text, err := guideIn(s.path)
			if errors.Is(err, fs.ErrNotExist) || errors.Is(err, syscall.ENOTDIR) {
				continue
			}
			if err == nil {
				head := headOf(text)
				s.name, s.about = head["name"], head["description"]
				if s.name == "" || s.about == "" {
					err = errors.New("it does not begin with a name and a description, between two lines ---")
				}
			}
			other := slices.IndexFunc(all, func(other skill) bool { return other.name == s.name })
			if err == nil && other >= 0 && filepath.Dir(filepath.Dir(all[other].path)) == from.path {
				err = fmt.Errorf("the skill beside it in %s has the same name, %s", filepath.Base(filepath.Dir(all[other].path)), s.name)
			}
			if err != nil {
				broken = append(broken, protocol.SkillError{Path: s.path, Message: cause(err)})
			} else if other < 0 {
				all = append(all, s)
			}
		}
	}
	return all, broken
}

// cause is an error without the path, which stands beside it.
func cause(err error) string {
	var e *fs.PathError
	if errors.As(err, &e) {
		err = e.Err
	}
	return err.Error()
}

// headOf reads the lines `key: text` at the top of a SKILL.md, which are YAML. A
// text can go on in the next lines, which begin with a space then.
func headOf(text string) map[string]string {
	head := map[string]string{}
	in := strings.Split(strings.ReplaceAll(strings.TrimPrefix(text, "\uFEFF"), "\r\n", "\n"), "\n")
	isEdge := func(line string) bool { return strings.TrimRight(line, " \t") == "---" }
	end := slices.IndexFunc(in[1:], isEdge)
	if !isEdge(in[0]) || end < 0 {
		return head
	}
	key, lines := "", []string(nil)
	for _, line := range in[1 : end+2] { // (the last one ends the text before it)
		if line == "" || line[0] == ' ' || line[0] == '\t' {
			lines = append(lines, line)
			continue
		}
		if next, value, isOne := strings.Cut(line, ":"); isOne || isEdge(line) { // (else it is a remark)
			head[key] = scalar(lines)
			key, lines = strings.TrimSpace(next), []string{value}
		}
	}
	delete(head, "")
	return head
}

// scalar is the text that these lines are in YAML: in quotes, or after a sign
// that it follows as it is, or plain, where " #" begins a remark.
func scalar(lines []string) string {
	flat := func() string { return strings.Join(strings.Fields(strings.Join(lines, " ")), " ") }
	text := flat()
	switch {
	case text == "":
	case text[0] == '"':
		inner, err := strconv.QuotedPrefix(text)
		if err != nil { // it has something that only YAML knows
			return strings.Trim(text, `"`)
		}
		text, _ = strconv.Unquote(inner)
	case text[0] == '\'':
		inner, _, _ := strings.Cut(strings.ReplaceAll(text[1:], "''", "\x00"), "'")
		text = strings.ReplaceAll(inner, "\x00", "'")
	case asItIs.MatchString(lines[0]):
		lines = lines[1:]
		text = flat()
	default:
		for i, line := range lines {
			lines[i], _, _ = strings.Cut(" "+strings.TrimSpace(line), " #")
		}
		text = flat()
	}
	return text
}

var asItIs = regexp.MustCompile(`^\s*[|>][-+0-9]*\s*(#.*)?$`)

// aboutSkills is what the model is told of those that the person has not
// switched off. "": there are none. It goes with every question: of very many,
// the last ones have only their names.
func (a *agent) aboutSkills(folder string) string {
	all, _ := a.skills(folder)
	unwanted := a.unwanted.names()
	all = slices.DeleteFunc(all, func(s skill) bool { return unwanted[s.name] })
	if len(all) == 0 {
		return ""
	}
	out := strings.TrimSpace(skillsPrompt) + "\n"
	for i, s := range all {
		if len(out) > mostSkills+mostSkills/4 {
			out += fmt.Sprintf("\n(There are %d more. The person can name one.)", len(all)-i)
			break
		}
		out += "\n- `" + s.name + "` (" + s.path + ")"
		if len(out) < mostSkills {
			out += ": " + cutText(s.about, 1500)
		}
	}
	return strings.ToValidUTF8(out, "\uFFFD") // (the model gets no other bytes, and newSkills compares what it was told)
}

// newSkills tells the model which skills there are, if these are not the ones
// that it was told of last: the person can switch one off or add one at any
// time, and another folder can have others.
func (t *turn) newSkills(folder string) []json.RawMessage {
	a := t.a
	a.mu.Lock()
	told, isTold := a.talk.toldOfSkills()
	a.mu.Unlock()
	now := a.aboutSkills(folder)
	if !isTold || told == now {
		return nil
	}
	return []json.RawMessage{textBlock(otherSkills + cmp.Or(now, noSkills) + endOfSkills)}
}

const (
	otherSkills = "<skills>\nThe skills are others now. These are there:\n\n"
	noSkills    = "(none)"
	endOfSkills = "\n</skills>"
)

// toldOfSkills is what the model was told of them last: in the system prompt,
// where they are the end, or later. false: it was told nothing yet.
func (t *talk) toldOfSkills() (text string, isTold bool) {
	if t.head == nil {
		return "", false
	}
	if at := strings.LastIndex(t.head.System, strings.TrimSpace(skillsPrompt)); at >= 0 {
		text = t.head.System[at:]
	}
	for _, one := range t.items {
		for _, b := range blocksOf(one) {
			if more, isIt := strings.CutPrefix(b.Text, otherSkills); isIt {
				text = strings.TrimPrefix(strings.TrimSuffix(more, endOfSkills), noSkills)
			}
		}
	}
	return text, true
}

// named are the texts of the skills that the person names in a message.
func (a *agent) named(folder string, refs []protocol.SkillRef) (texts []string) {
	if len(refs) == 0 {
		return nil
	}
	all, _ := a.skills(folder)
	for _, s := range all {
		if !slices.ContainsFunc(refs, func(ref protocol.SkillRef) bool { return ref.Path == s.path }) {
			continue
		}
		if text, err := guideIn(s.path); err == nil {
			texts = append(texts, "<skill name=\""+s.name+"\" file=\""+s.path+"\">\n"+cutText(text, mostText)+"\n</skill>")
		}
	}
	return texts
}

// isOfSkill tells whether a file belongs to a skill: the model reads these
// without a question.
func (a *agent) isOfSkill(path string) bool {
	for _, from := range a.shelves(a.folder()) {
		if rest, isIn := strings.CutPrefix(path, from.path+"/"); isIn {
			name, _, _ := strings.Cut(rest, "/")
			own := filepath.Join(from.path, name)
			_, err := os.Stat(filepath.Join(own, "SKILL.md"))
			return err == nil && covers(own, path)
		}
	}
	return false
}

// The page lists the skills, and switches them on and off.

func (a *agent) listSkills() protocol.SkillsList {
	all, broken := a.skills(a.folder())
	unwanted := a.unwanted.names()
	list := protocol.SkillsList{Skills: []protocol.Skill{}, Errors: broken}
	for _, s := range all {
		list.Skills = append(list.Skills, protocol.Skill{Name: s.name, Description: s.about, Path: s.path, Scope: s.scope, Enabled: !unwanted[s.name]})
	}
	return list
}

func (a *agent) switchSkill(path string, isOn bool) error {
	all, _ := a.skills(a.folder())
	for _, s := range all {
		if s.path == path {
			return a.unwanted.put(s.name, !isOn)
		}
	}
	return errors.New("it is not there any more")
}
