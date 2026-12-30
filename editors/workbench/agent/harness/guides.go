package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"slices"
	"strings"

	"agenttui/protocol"
)

// A guide is a text that somebody wrote for the agent: the instructions of a
// folder, AGENTS.md, and the SKILL.md of a skill (see skills.go).

const (
	mostGuide        = 1 << 20
	mostInstructions = 32_000 // of one AGENTS.md, for the model
)

// guides are the instructions that count in this folder, and that the model does
// not know from the one where it was before. "": it was nowhere, or has
// forgotten it.
func (t *turn) guides(before, folder string) (blocks []json.RawMessage) {
	a := t.a
	var known []string
	if before != "" {
		known = instructions(before)
	}
	for _, path := range instructions(folder) {
		if slices.Contains(known, path) {
			continue
		}
		text, err := guideIn(path)
		if err != nil && !errors.Is(err, fs.ErrNotExist) {
			a.say(protocol.Warning{Message: path + " is left out: " + cause(err)})
		}
		if strings.TrimSpace(text) != "" {
			blocks = append(blocks, textBlock("<instructions file=\""+path+"\">\n"+cutText(text, mostInstructions)+"\n</instructions>"))
		}
	}
	return blocks
}

// guideIn reads what somebody wrote for the agent, a SKILL.md or an AGENTS.md.
// It is read before the first answer, whoever made the folder: a device or a
// pipe in its place would never come to an end.
func guideIn(path string) (string, error) {
	info, err := os.Stat(path)
	switch {
	case err != nil:
		return "", err
	case !info.Mode().IsRegular():
		return "", errors.New("it is not a regular file")
	case info.Size() > mostGuide:
		return "", fmt.Errorf("it is larger than %s", sizeOf(mostGuide))
	}
	text, err := os.ReadFile(path)
	return string(text), err
}

// instructions are the files AGENTS.md for this folder, the topmost first.
func instructions(folder string) []string {
	var all []string
	for _, at := range slices.Backward(upward(folder)) {
		all = append(all, filepath.Join(at, "AGENTS.md"))
	}
	return all
}

// upward is this folder and those above it, up to the top of its repository. A
// folder that is in no repository is alone.
func upward(folder string) []string {
	var all []string
	for at := folder; ; at = filepath.Dir(at) {
		all = append(all, at)
		if _, err := os.Stat(filepath.Join(at, ".git")); err == nil {
			return all
		}
		if at == filepath.Dir(at) {
			return all[:1]
		}
	}
}
