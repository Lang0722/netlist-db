package main

import (
	"bufio"
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"time"
	"unicode/utf8"

	"agenttui/protocol"
)

// A talk is one conversation: what the model has of it and what the page
// shows of it. It is a list of lines, and its file holds the same lines, as
// JSON. The list only grows (going back to an earlier message cuts its end):
// what the model has seen is sent to it again byte by byte. The cache of its
// server lives on that.
type talk struct {
	id    string
	path  string // of the file
	lines [][]byte
	kept  int // so many of the lines are in the file

	// What the lines come to:
	head    *headLine
	items   []item             // for the model, since the last /compact
	events  protocol.EventList // for the page
	starts  []int              // the line of each message of the person
	title   string
	choice  choiceLine
	tokens  protocol.TokenCount
	counted int    // so many of the items are in these tokens
	facts   string // about the workbench, as last told to the model
}

// A line has one of these.
type talkLine struct {
	Head    *headLine          `json:"head,omitempty"`
	Item    *item              `json:"item,omitempty"`
	Events  protocol.EventList `json:"events,omitempty"`
	Compact bool               `json:"compact,omitempty"` // the model starts afresh here
	Choice  *choiceLine        `json:"choice,omitempty"`
	Facts   *string            `json:"facts,omitempty"`
}

// The first line of a file. The system prompt and the tools stay as they
// were when the conversation began, whatever this program has by now.
type headLine struct {
	Version int               `json:"version"`
	ID      string            `json:"id"`
	Title   string            `json:"title"`
	Created time.Time         `json:"created"`
	System  string            `json:"system"`
	Tools   []json.RawMessage `json:"tools"`
	Parent  string            `json:"parent,omitempty"` // it began as a copy of this one
	Origin  string            `json:"origin,omitempty"` // and its title
}

// An item is a part of a message. The items of one side that follow each
// other are one message.
type item struct {
	Role   string            `json:"role"`
	Blocks []json.RawMessage `json:"blocks"`
}

type choiceLine struct {
	Model    string `json:"model,omitempty"`
	Effort   string `json:"effort,omitempty"`
	Approval string `json:"approval,omitempty"`
	Cwd      string `json:"cwd,omitempty"`
}

func newTalk(folder string, choice choiceLine) *talk {
	var random [3]byte
	_, _ = rand.Read(random[:])
	id := time.Now().Format("20060102-150405-") + hex.EncodeToString(random[:])
	return &talk{id: id, path: filepath.Join(folder, id+".jsonl"), choice: choice}
}

// begin writes the first lines, before what was said up to now. Without a
// message there is no file.
func (t *talk) begin(system string, tools []json.RawMessage, first string) error {
	head := headLine{Version: 1, ID: t.id, Title: titleOf(first), Created: time.Now().UTC(), System: system, Tools: tools}
	choice := t.choice
	var lines [][]byte
	for _, l := range []talkLine{{Head: &head}, {Choice: &choice}} {
		raw, err := jsonOf(l)
		if err != nil {
			return err
		}
		lines = append(lines, raw)
	}
	t.lines = append(lines, t.lines...)
	t.reread()
	return t.save()
}

// jsonOf writes "<" as it is: json.Marshal makes \u003c of it.
func jsonOf(v any) (json.RawMessage, error) {
	var out bytes.Buffer
	to := json.NewEncoder(&out)
	to.SetEscapeHTML(false)
	err := to.Encode(v)
	return bytes.TrimSuffix(out.Bytes(), []byte("\n")), err
}

func titleOf(text string) string {
	text = strings.Join(strings.Fields(text), " ")
	if utf8.RuneCountInString(text) > 80 {
		text = string([]rune(text)[:79]) + "…"
	}
	return text
}

// add takes the line into the talk, and into its file once there is a head.
func (t *talk) add(l talkLine) error {
	raw, err := jsonOf(l)
	if err != nil {
		return err
	}
	t.lines = append(t.lines, raw)
	t.take(l, len(t.lines)-1)
	if t.head == nil {
		return nil
	}
	return t.save()
}

func (t *talk) save() error {
	if t.kept == 0 {
		if err := os.MkdirAll(filepath.Dir(t.path), 0o700); err != nil {
			return err
		}
	}
	how := os.O_RDWR | os.O_CREATE | os.O_APPEND
	if t.kept == 0 { // what is in the file is not of these lines
		how |= os.O_TRUNC
	}
	file, err := os.OpenFile(t.path, how, 0o600)
	if err != nil {
		return err
	}
	size, err := file.Seek(0, io.SeekEnd)
	if err == nil {
		text := append(bytes.Join(t.lines[t.kept:], []byte("\n")), '\n')
		last := []byte("\n")
		if size > 0 {
			_, err = file.ReadAt(last, size-1)
		}
		if last[0] != '\n' { // the program ended while it wrote: that line stays cut off
			text = append([]byte("\n"), text...)
		}
		if err == nil {
			_, err = file.Write(text)
		}
	}
	if e := file.Close(); err == nil {
		err = e
	}
	if err != nil {
		_ = os.Truncate(t.path, size) // the disk is full: all of these lines come again next time
		return err
	}
	t.kept = len(t.lines)
	return nil
}

func (t *talk) take(l talkLine, at int) {
	switch {
	case l.Head != nil:
		t.head, t.id = l.Head, l.Head.ID
		t.title = l.Head.Title
	case l.Compact:
		t.items, t.facts = nil, ""
		t.tokens, t.counted = protocol.TokenCount{}, 0
	case l.Item != nil:
		t.items = append(t.items, *l.Item)
	case l.Facts != nil:
		t.facts = *l.Facts
	case l.Choice != nil:
		c := l.Choice
		for _, one := range []struct{ to, from *string }{{&t.choice.Model, &c.Model}, {&t.choice.Effort, &c.Effort}, {&t.choice.Approval, &c.Approval}, {&t.choice.Cwd, &c.Cwd}} {
			if *one.from != "" {
				*one.to = *one.from
			}
		}
	}
	for _, e := range l.Events {
		switch e := e.(type) {
		case protocol.UserMessage:
			t.starts = append(t.starts, at)
		case protocol.TokenCount:
			t.tokens, t.counted = e, len(t.items)
		}
		t.events = append(t.events, e)
	}
}

// reread takes all lines again.
func (t *talk) reread() {
	*t = talk{id: t.id, path: t.path, lines: t.lines, kept: t.kept, choice: t.choice, title: t.title}
	for i, raw := range t.lines {
		var l talkLine
		if json.Unmarshal(raw, &l) == nil { // a line that was cut off is left out
			t.take(l, i)
		}
	}
}

func openTalk(path string) (*talk, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	t := &talk{path: path}
	in := bufio.NewReader(file)
	for {
		raw, err := in.ReadBytes('\n')
		if raw = bytes.TrimSpace(raw); len(raw) > 0 {
			t.lines = append(t.lines, raw)
		}
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}
	}
	t.kept = len(t.lines)
	t.reread()
	if t.head == nil {
		return nil, errors.New("this is not a saved conversation")
	}
	if t.head.Version != 1 {
		return nil, errors.New("this conversation was saved by a newer version")
	}
	return t, nil
}

var errNoMessage = errors.New("there is no such message")

// back drops the message number n of the person and all that came after it.
// Another error than errNoMessage means that it did, but could not save it.
func (t *talk) back(n int) error {
	if n < 0 || n >= len(t.starts) {
		return errNoMessage
	}
	return t.cut(t.starts[n])
}

// cut drops the lines from this one on.
func (t *talk) cut(line int) error {
	t.lines = t.lines[:line:line]
	if n := len(t.starts); n > 0 && t.starts[0] >= line { // nothing was said: no file
		t.kept = 0
		t.lines = slices.DeleteFunc(t.lines, isSetting)
		t.reread()
		t.title = ""
		if err := os.Remove(t.path); !errors.Is(err, os.ErrNotExist) {
			return err
		}
		return nil
	}
	chosen := t.choice
	t.kept = 0
	t.reread()
	if t.choice != chosen { // what the person chose since is no part of what was said: it still holds
		raw, _ := jsonOf(talkLine{Choice: &chosen})
		t.lines, t.choice = append(t.lines, raw), chosen
	}
	next := t.path + ".new"
	err := os.WriteFile(next, append(bytes.Join(t.lines, []byte("\n")), '\n'), 0o600)
	if err == nil {
		err = os.Rename(next, t.path)
	}
	if err != nil { // the disk is full, but there is room where the longer one was
		_ = os.Remove(next)
		return t.save()
	}
	t.kept = len(t.lines)
	return nil
}

// isSetting tells whether a line is a head or a choice: nothing that was said.
func isSetting(raw []byte) bool {
	return bytes.HasPrefix(raw, []byte(`{"head":`)) || bytes.HasPrefix(raw, []byte(`{"choice":`))
}

// copy is another conversation that begins with all of this one.
func (t *talk) copy(name string) (*talk, error) {
	if t.head == nil {
		return nil, errors.New("there is nothing to copy yet")
	}
	c := newTalk(filepath.Dir(t.path), t.choice)
	head := *t.head
	head.ID, head.Parent, head.Origin, head.Created = c.id, t.id, t.title, time.Now().UTC()
	if name != "" {
		head.Title = name
	}
	raw, err := jsonOf(talkLine{Head: &head})
	if err != nil {
		return nil, err
	}
	c.lines = slices.Clone(t.lines)
	c.lines[0] = raw
	c.reread()
	return c, c.save()
}

// messages is the conversation as the model gets it.
func (t *talk) messages() []item { return joined(t.items) }

// joined makes one item of those of the same side that follow each other.
func joined(items []item) []item {
	var out []item
	for i := 0; i < len(items); {
		one := item{Role: items[i].Role}
		for ; i < len(items) && items[i].Role == one.Role; i++ {
			one.Blocks = append(one.Blocks, items[i].Blocks...)
		}
		out = append(out, one)
	}
	return out
}

// unanswered are the tool calls without a result: the program ended too early.
func (t *talk) unanswered() []string {
	if len(t.items) == 0 || t.items[len(t.items)-1].Role != "assistant" {
		return nil
	}
	var ids []string
	for _, raw := range t.items[len(t.items)-1].Blocks {
		var block struct{ Type, ID string }
		if json.Unmarshal(raw, &block) == nil && block.Type == "tool_use" {
			ids = append(ids, block.ID)
		}
	}
	return ids
}

// The blocks of messages.

func textBlock(text string) json.RawMessage {
	raw, _ := jsonOf(map[string]string{"type": "text", "text": text})
	return raw
}

func resultBlock(id string, content []json.RawMessage, isError bool) json.RawMessage {
	block := struct {
		Type    string            `json:"type"`
		ID      string            `json:"tool_use_id"`
		Content []json.RawMessage `json:"content,omitempty"`
		IsError bool              `json:"is_error,omitempty"`
	}{"tool_result", id, content, isError}
	raw, _ := jsonOf(block)
	return raw
}

// saved lists the conversations of the folder, the latest first.
func saved(folder string) ([]protocol.SessionSummary, error) {
	paths, err := filepath.Glob(filepath.Join(folder, "*.jsonl"))
	if err != nil {
		return nil, err
	}
	var out []protocol.SessionSummary
	for _, path := range paths {
		if info, err := os.Stat(path); err == nil {
			out = append(out, protocol.SessionSummary{ID: strings.TrimSuffix(filepath.Base(path), ".jsonl"), UpdatedAt: info.ModTime()})
		}
	}
	slices.SortFunc(out, func(a, b protocol.SessionSummary) int { return b.UpdatedAt.Compare(a.UpdatedAt) })
	out = out[:min(len(out), 100)]
	for i := range out {
		describe(folder, &out[i])
	}
	return out, nil
}

var said = regexp.MustCompile(`"type":"(user|agent)_message"`)

// describe reads the title, the last folder and the length of a conversation.
func describe(folder string, s *protocol.SessionSummary) {
	text, err := os.ReadFile(filepath.Join(folder, s.ID+".jsonl"))
	if err != nil {
		return
	}
	s.Messages = len(said.FindAllIndex(text, -1))
	for raw := range bytes.Lines(text) {
		var l talkLine
		if !isSetting(raw) || json.Unmarshal(raw, &l) != nil {
			continue
		}
		if l.Head != nil {
			s.Title = l.Head.Title
		}
		if l.Choice != nil && l.Choice.Cwd != "" {
			s.Cwd = l.Choice.Cwd
		}
	}
}

// find is the file of a saved conversation; an empty id is the latest.
func find(folder, id string) (string, error) {
	if id == "" {
		list, err := saved(folder)
		if err != nil {
			return "", err
		}
		if len(list) == 0 {
			return "", errors.New("there is no saved conversation")
		}
		id = list[0].ID
	}
	if id != filepath.Base(id) || strings.HasPrefix(id, ".") {
		return "", fmt.Errorf("%q names no conversation", id)
	}
	return filepath.Join(folder, id+".jsonl"), nil
}
