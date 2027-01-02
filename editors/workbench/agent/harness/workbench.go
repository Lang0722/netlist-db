package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

// A workbench is the window that this agent works in. It has the netlist
// open and knows the circuit; it is asked through a socket, one JSON object
// per line each way:
//
//	{"id":1,"ask":"tools"}                                 {"about":…,"tools":[…],"prompts":[…]}
//	{"id":2,"ask":"call","name":…,"arguments":{…}}         {"text":…,"isError":…}
//	{"id":3,"ask":"context"}                               {"text":…}  where the person is
//	{"id":4,"ask":"read","path":…}                         {"text":…}  if it has edits in the editor that are not saved
//	{"id":5,"ask":"begin","path":…,"reason":…}             {"isOpen":…}  before a file is written: whether that is done in the editor
//	{"id":6,"ask":"write","path":…,"unified_diff":…}       {"done":…,"note":…}  there, if the file is still open
//	{"id":7,"ask":"changed","path":…}                      {"note":…}    not there: the agent has written it
//	{"id":8,"ask":"has","path":…}                          {"has":…}  the file is open in a tab, or part of the open netlist
//	{"id":9,"ask":"show","path":…}                         {"shown":…}  a plot that was made for the person
//
// An answer is {"id":1,"answer":…} or {"id":1,"error":"…"}.
type workbench struct {
	link net.Conn

	mu      sync.Mutex
	number  int
	waiting map[int]chan reply
	end     error // the link is cut

	about   string // for the model: what the tools are for
	tools   []*tool
	prompts []benchPrompt
}

type benchPrompt struct{ Name, Description, Text string }

type reply struct {
	ID     int
	Answer json.RawMessage
	Error  string
}

func openWorkbench(path string) (*workbench, error) {
	link, err := net.DialTimeout("unix", path, 3*time.Second)
	if err != nil {
		return nil, err
	}
	b := &workbench{link: link, waiting: map[int]chan reply{}}
	go b.listen()
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	var has struct {
		About string
		Tools []struct {
			Name, Description string
			Schema            json.RawMessage
			ReadOnly          bool
			Files, Writes     []string
		}
		Prompts []benchPrompt
	}
	if err := b.ask(ctx, map[string]any{"ask": "tools"}, &has); err != nil {
		link.Close()
		return nil, err
	}
	b.about, b.prompts = has.About, has.Prompts
	for _, x := range has.Tools {
		b.tools = append(b.tools, &tool{name: x.Name, about: x.Description, schema: x.Schema, files: x.Files, writes: x.Writes, isLook: x.ReadOnly, run: func(t *turn, c call) (result, error) {
			input, files := withFull(c.input, x.Files, t.a.full)
			for _, path := range files {
				if refusal, err := t.mayRead(path); refusal != "" {
					return wrong(refusal), err
				}
			}
			input, files = withFull(input, x.Writes, t.a.full)
			for _, path := range files {
				if refusal, err := t.mayWrite(path); refusal != "" {
					return wrong(refusal), err
				}
			}
			return t.show("circuit", strings.TrimPrefix(c.name, "circuit_"), c.input, func() (result, string) {
				text, isError := b.call(t.ctx, c.name, input)
				r := done(text)
				r.isError = isError
				return r, text
			})
		}})
	}
	return b, nil
}

// withFull gives the arguments that name a file the full path, and returns
// these paths too: the window can be in another folder than the conversation.
func withFull(input json.RawMessage, names []string, full func(string) string) (json.RawMessage, []string) {
	var given map[string]json.RawMessage
	_ = json.Unmarshal(input, &given)
	var files []string
	for _, name := range names {
		var path string
		if json.Unmarshal(given[name], &path) == nil && path != "" {
			path = full(path)
			given[name], _ = jsonOf(path)
			files = append(files, path)
		}
	}
	if len(files) > 0 {
		input, _ = jsonOf(given)
	}
	return input, files
}

var errClosed = errors.New("the workbench is closed")

func (b *workbench) listen() {
	in := bufio.NewReaderSize(b.link, 1<<16)
	for {
		raw, err := in.ReadBytes('\n')
		if err != nil {
			b.mu.Lock()
			b.end = errClosed
			for id, to := range b.waiting {
				to <- reply{ID: id, Error: b.end.Error()}
			}
			clear(b.waiting)
			b.mu.Unlock()
			return
		}
		var r reply
		if json.Unmarshal(raw, &r) != nil {
			continue
		}
		b.mu.Lock()
		if to := b.waiting[r.ID]; to != nil {
			to <- r
			delete(b.waiting, r.ID)
		}
		b.mu.Unlock()
	}
}

func (b *workbench) close() { b.link.Close() }

func (b *workbench) isCut() bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.end != nil
}

// ask sends a question and reads its answer into `to`.
func (b *workbench) ask(ctx context.Context, question map[string]any, to any) error {
	answer := make(chan reply, 1)
	b.mu.Lock()
	if b.end != nil {
		defer b.mu.Unlock()
		return b.end
	}
	b.number++
	id := b.number
	b.waiting[id] = answer
	question["id"] = id
	raw, err := json.Marshal(question)
	if err == nil {
		if _, err = b.link.Write(append(raw, '\n')); err != nil {
			b.end = errClosed
			err = b.end
		}
	}
	if err != nil {
		delete(b.waiting, id)
	}
	b.mu.Unlock()
	if err != nil {
		return err
	}
	select {
	case r := <-answer:
		if r.Error != "" {
			return errors.New(r.Error)
		}
		return json.Unmarshal(r.Answer, to)
	case <-ctx.Done():
		b.mu.Lock()
		delete(b.waiting, id)
		b.mu.Unlock()
		return ctx.Err()
	}
}

func (b *workbench) call(ctx context.Context, name string, input json.RawMessage) (text string, isError bool) {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Minute) // a large netlist may be read again first
	defer cancel()
	var r struct {
		Text    string
		IsError bool
	}
	if err := b.ask(ctx, map[string]any{"ask": "call", "name": name, "arguments": input}, &r); err != nil {
		if errors.Is(err, context.DeadlineExceeded) {
			err = errors.New("the workbench did not answer within 5 minutes")
		}
		return err.Error(), true
	}
	return r.Text, r.IsError
}

// context is where the person is: the netlist, the level, the selection.
func (b *workbench) context(ctx context.Context) string {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	var r struct{ Text string }
	_ = b.ask(ctx, map[string]any{"ask": "context"}, &r)
	return r.Text
}

// read is the text of a file in the editor, if it is not saved there yet.
func (b *workbench) read(ctx context.Context, path string) (string, bool) {
	ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	var r struct{ Text *string }
	if err := b.ask(ctx, map[string]any{"ask": "read", "path": path}, &r); err != nil || r.Text == nil {
		return "", false
	}
	return *r.Text, true
}

// has tells whether the person has the file open: in the editor, or as a part
// of the netlist.
func (b *workbench) has(ctx context.Context, path string) bool {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	var r struct{ Has bool }
	return b.ask(ctx, map[string]any{"ask": "has", "path": path}, &r) == nil && r.Has
}

// show puts a picture before the person. It is false when that did not work.
func (b *workbench) show(ctx context.Context, path string) bool {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	var r struct{ Shown bool }
	return b.ask(ctx, map[string]any{"ask": "show", "path": path}, &r) == nil && r.Shown
}

// write changes a file that is open in the editor. Without a difference it only
// tells that the file will be written: of a new one the editor can only have
// its text before. The note tells what the change did to the circuit. The
// reason is for the history of the netlist.
func (b *workbench) write(ctx context.Context, path, reason, difference string) (isDone bool, note string, err error) {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Minute)
	defer cancel()
	if b.isCut() { // the file can still be written
		return false, "", nil
	}
	var is struct{ IsOpen bool }
	if err = b.ask(ctx, map[string]any{"ask": "begin", "path": path, "reason": reason}, &is); err != nil || !is.IsOpen || difference == "" {
		return false, "", err
	}
	var r struct {
		Done bool
		Note string
	}
	err = b.ask(ctx, map[string]any{"ask": "write", "path": path, "unified_diff": difference}, &r)
	if err == nil && !r.Done { // (what is on the disk can be another text)
		err = errors.New("the file was closed in the editor just now. Nothing was written: read it again")
	}
	return err == nil, r.Note, err
}

// changed tells the workbench that a file was written, and returns its note.
func (b *workbench) changed(ctx context.Context, path string) string {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Minute)
	defer cancel()
	var r struct{ Note string }
	_ = b.ask(ctx, map[string]any{"ask": "changed", "path": path}, &r)
	return r.Note
}

// newestWorkbench finds the window that was opened last. Each has a socket
// PLACE-NUMBER.tools.sock in a folder that only the person can enter.
func newestWorkbench() (string, error) {
	uid := os.Getuid()
	var folders []string
	for _, root := range []string{os.Getenv("XDG_RUNTIME_DIR"), "/run/user/" + strconv.Itoa(uid), os.TempDir(), "/tmp"} {
		folder := filepath.Join(root, "circuit-agent-"+strconv.Itoa(uid))
		if root != "" && !slices.Contains(folders, folder) {
			folders = append(folders, folder)
		}
	}
	newest, when := "", time.Time{}
	for _, folder := range folders {
		info, err := os.Lstat(folder)
		if err != nil || !info.IsDir() || info.Mode().Perm()&0o077 != 0 || info.Sys().(*syscall.Stat_t).Uid != uint32(uid) {
			continue
		}
		sockets, _ := filepath.Glob(filepath.Join(folder, "*.tools.sock"))
		for _, path := range sockets {
			info, err := os.Lstat(path)
			if err != nil || !info.ModTime().After(when) {
				continue
			}
			link, err := net.DialTimeout("unix", path, time.Second)
			if err != nil {
				continue // of a window that crashed, or on another machine with the same folder
			}
			link.Close()
			newest, when = path, info.ModTime()
		}
	}
	if newest == "" {
		return "", fmt.Errorf("no Circuit Workbench with an open agent plugin is running")
	}
	return newest, nil
}
