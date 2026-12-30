package main

import (
	"errors"
	"io/fs"
	"os"
	"path/filepath"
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
			text, err := os.ReadFile(s.path)
			if errors.Is(err, fs.ErrNotExist) || errors.Is(err, syscall.ENOTDIR) {
				continue
			}
			if err == nil {
				head := headOf(string(text))
				s.name, s.about = head["name"], head["description"]
				if s.name == "" || s.about == "" {
					err = errors.New("it does not begin with a name and a description, between two lines ---")
				}
			}
			if err != nil {
				broken = append(broken, protocol.SkillError{Path: s.path, Message: cause(err)})
			} else if !slices.ContainsFunc(all, func(other skill) bool { return other.name == s.name }) {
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

// headOf reads the lines `key: text` at the top of a SKILL.md. A text can be in
// quotes, or go on in the next lines, which begin with a space then.
func headOf(text string) map[string]string {
	head := map[string]string{}
	text = strings.ReplaceAll(strings.TrimPrefix(text, "\uFEFF"), "\r\n", "\n")
	inside, isHead := strings.CutPrefix(text, "---\n")
	inside, _, isClosed := strings.Cut(inside, "\n---")
	if !isHead || !isClosed {
		return head
	}
	last := ""
	for line := range strings.Lines(inside) {
		if line[0] == ' ' || line[0] == '\t' {
			head[last] = strings.TrimSpace(head[last] + " " + strings.TrimSpace(line))
			continue
		}
		key, value, isOne := strings.Cut(line, ":")
		if !isOne {
			continue
		}
		if value = strings.TrimSpace(value); strings.Trim(value, "|>+-") == "" { // (the text begins in the next line)
			value = ""
		}
		last, head[key] = key, value
	}
	for key, value := range head {
		if inner, err := strconv.Unquote(value); err == nil && value[0] == '"' {
			head[key] = inner
		} else if len(value) > 1 && value[0] == '\'' && value[len(value)-1] == '\'' {
			head[key] = strings.ReplaceAll(value[1:len(value)-1], "''", "'")
		}
	}
	return head
}

// aboutSkills is what the model is told of those that the person has not
// switched off. "": there are none.
func (a *agent) aboutSkills(folder string) string {
	all, _ := a.skills(folder)
	var lines []string
	for _, s := range all {
		if !a.unwanted.has(s.name) {
			lines = append(lines, "- `"+s.name+"` ("+s.path+"): "+cutText(s.about, 1500))
		}
	}
	if len(lines) == 0 {
		return ""
	}
	return strings.TrimSpace(skillsPrompt) + "\n\n" + strings.Join(lines, "\n")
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
		if text, err := os.ReadFile(s.path); err == nil {
			texts = append(texts, "<skill name=\""+s.name+"\" file=\""+s.path+"\">\n"+cutText(string(text), mostText)+"\n</skill>")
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
	list := protocol.SkillsList{Skills: []protocol.Skill{}, Errors: broken}
	for _, s := range all {
		list.Skills = append(list.Skills, protocol.Skill{Name: s.name, Description: s.about, Path: s.path, Scope: s.scope, Enabled: !a.unwanted.has(s.name)})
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
