package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"syscall"
	"unicode/utf8"

	"github.com/aymanbagabas/go-udiff"

	"agenttui/protocol"
)

// The tools for files. What is open in the editor is read and written there:
// the model sees what the person sees, and a change can be undone.

const (
	mostLines  = 2000 // of one read
	mostLength = 2000 // of one line
	mostText   = 80_000
	mostFound  = 200
	mostNames  = 500
	mostEdit   = 64 << 20 // of a file that is changed
)

var fileTools = []*tool{
	{
		name:  "read_file",
		about: "Reads a text file, with the number of each line before it. A long file comes in parts: `first` is the line to begin with. Text that is open in the editor is read from there, also when it is not saved yet. For a part of a netlist, `circuit_text` is often shorter.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string","description":"The file. A relative path begins at the folder of the conversation."},
			"first":{"type":"integer","minimum":1,"description":"The first line to read. Default 1."},
			"lines":{"type":"integer","minimum":1,"description":"How many lines to read. Default and most: 2000."}},
			"required":["path"],"additionalProperties":false}`),
		run: readFile,
	},
	{
		name:  "list_files",
		about: "Lists a folder. With `names`, the files in it and in all folders below it whose name fits.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string","description":"The folder. Default: the folder of the conversation."},
			"names":{"type":"string","description":"A pattern for the names, such as *.sp or *.{sp,cir}."}},
			"additionalProperties":false}`),
		run: listFiles,
	},
	{
		name:  "search",
		about: "Finds the lines that fit a regular expression (RE2), in a file or in all text files of a folder and those below it. Each hit comes as file:line: text.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"pattern":{"type":"string","description":"The regular expression."},
			"path":{"type":"string","description":"A file or a folder. Default: the folder of the conversation."},
			"names":{"type":"string","description":"Only files with such a name, for example *.sp."},
			"ignore_case":{"type":"boolean","description":"HSPICE does not tell upper from lower case, so this is often wanted."}},
			"required":["pattern"],"additionalProperties":false}`),
		run: search,
	},
	{
		name:  "edit_file",
		about: "Changes a file: each edit puts `new` in the place of `old`. `old` is text of the file, exactly as it stands there (without the line numbers of read_file), and it must stand there once; give more of the text around it if it does not, or set `all`. Give all changes of one file in one call: the person is asked once for each call and sees the difference.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string"},
			"edits":{"type":"array","minItems":1,"items":{"type":"object","properties":{
				"old":{"type":"string","minLength":1},
				"new":{"type":"string"},
				"all":{"type":"boolean","description":"Change it everywhere it stands."}},
				"required":["old","new"],"additionalProperties":false}},
			"reason":{"type":"string","description":"What the change does in the circuit and why, in one short sentence. The person reads it when they are asked."}},
			"required":["path","edits"],"additionalProperties":false}`),
		run: editFile,
	},
	{
		name:  "write_file",
		about: "Writes a whole file: a new one, or one that was read before in this conversation. For a change in a file use edit_file.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string"},
			"text":{"type":"string","description":"All of the file."},
			"reason":{"type":"string","description":"What the file is for, in one short sentence. The person reads it when they are asked."}},
			"required":["path","text"],"additionalProperties":false}`),
		run: writeFile,
	},
}

// full is the path from the folder of the conversation.
func (a *agent) full(path string) string {
	a.mu.Lock()
	folder := a.talk.choice.Cwd
	a.mu.Unlock()
	if path == "~" || strings.HasPrefix(path, "~/") {
		if home, err := os.UserHomeDir(); err == nil {
			path = filepath.Join(home, path[1:])
		}
	}
	if !filepath.IsAbs(path) {
		path = filepath.Join(folder, path)
	}
	return filepath.Clean(path)
}

// brief is the path as it is shown: from the folder of the conversation.
func (a *agent) brief(path string) string {
	a.mu.Lock()
	folder := a.talk.choice.Cwd
	a.mu.Unlock()
	if within(path, folder) && path != folder {
		return path[len(strings.TrimSuffix(folder, "/"))+1:]
	}
	return path
}

// mayRead asks the person before the model reads what isFree does not let it
// read. The text is what the model is told if it may not. A yes for a file
// holds for all of its parts, and for what it is later.
func (t *turn) mayRead(path string) (refusal string, err error) {
	info, err := os.Stat(path)
	if err != nil || t.isFree(path) { // of what is not there the tool says so
		return "", nil
	}
	place, what := real(path), "file"
	all := place
	if info.IsDir() {
		what = "folder"
	} else if above := filepath.Dir(place); above != "/" && above != home() {
		all = above
	}
	question := "Read this " + what + "? It is not in the folder of the conversation:\n" + place
	if all != place {
		question += "\n“For this session” allows all of " + all
	}
	op, ok := t.elicit(protocol.ElicitationRequest{ServerName: "files", Message: question, Kind: protocol.ElicitationToolCall, Persist: []string{protocol.PersistSession}})
	switch {
	case !ok:
		return "The person stopped you before they answered. Nothing was read.", errStopped
	case op.Action != protocol.ElicitationAccept:
		return "The person said no: this is not in the folder of the conversation, and you may not read it. Go on without it.", nil
	case op.Persist == "" && info.IsDir():
		return "", nil
	case op.Persist == "":
		all = place
	}
	t.a.mu.Lock()
	t.a.allow.places = append(t.a.allow.places, all)
	t.a.mu.Unlock()
	return "", nil
}

// isFree tells whether the model can read this without a question: it is in
// the folder of the conversation or in one that the person allowed, or the
// person has it open. Hidden files of the home folder are not free with the
// home folder: programs keep keys and passwords there.
func (t *turn) isFree(path string) bool {
	a := t.a
	a.mu.Lock()
	places := append([]string{a.talk.choice.Cwd}, a.allow.places...)
	a.mu.Unlock()
	place, hidden := real(path), ""
	if rest, isIn := strings.CutPrefix(place, strings.TrimSuffix(home(), "/")+"/."); isIn {
		name, _, _ := strings.Cut(rest, "/")
		hidden = place[:len(place)-len(rest)] + name
	}
	for _, one := range places {
		if one = real(one); within(place, one) && (hidden == "" || within(one, hidden)) {
			return true
		}
	}
	return hidden == "" && a.bench != nil && a.bench.has(t.ctx, path)
}

func home() string {
	folder, err := os.UserHomeDir()
	if err != nil {
		return "/"
	}
	return real(folder)
}

// looked shows a look at files on the page: "Explored", with what was read.
func (t *turn) looked(what protocol.ParsedCommand, work func() (string, error)) (result, error) {
	id := t.a.nextID("look")
	t.setStatus("")
	line := []string{what.Cmd}
	t.a.tell(protocol.ExecCommandBegin{CallID: id, Command: line, Parsed: []protocol.ParsedCommand{what}})
	text, err := work()
	code := 0
	if err != nil {
		code = 1
	}
	end := protocol.ExecCommandEnd{CallID: id, Command: line, ExitCode: code}
	if err != nil {
		end.AggregatedOutput = err.Error()
	}
	t.a.tell(end)
	if err != nil {
		return wrong(err.Error()), nil
	}
	return done(text), nil
}

func readFile(t *turn, c call) (result, error) {
	var in struct {
		Path         string
		First, Lines int
	}
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	path := t.a.full(in.Path)
	if refusal, err := t.mayRead(path); refusal != "" {
		return wrong(refusal), err
	}
	in.First = max(in.First, 1)
	if in.Lines <= 0 || in.Lines > mostLines {
		in.Lines = mostLines
	}
	what := protocol.ParsedCommand{Kind: protocol.CmdRead, Cmd: "read " + in.Path, Name: filepath.Base(path), Path: path}
	return t.looked(what, func() (string, error) {
		from, err := t.a.open(t.ctx, path)
		if err != nil {
			return "", err
		}
		defer from.Close()
		hash := sha256.New()
		text, err := numbered(io.TeeReader(from, hash), in.First, in.Lines)
		if err == nil {
			t.a.saw(path, [32]byte(hash.Sum(nil)))
		}
		return text, err
	})
}

// open reads a file from the editor, if it is open there, else from the disk.
func (a *agent) open(ctx context.Context, path string) (io.ReadCloser, error) {
	if a.bench != nil {
		if text, ok := a.bench.read(ctx, path); ok {
			return io.NopCloser(strings.NewReader(text)), nil
		}
	}
	info, err := os.Stat(path)
	if err != nil {
		return nil, plain(err)
	}
	if info.IsDir() {
		return nil, errors.New(path + " is a folder: use list_files")
	}
	if !info.Mode().IsRegular() {
		return nil, errors.New(path + " is not a regular file")
	}
	file, err := os.Open(path)
	return file, plain(err)
}

// plain leaves the name of the system call out of an error.
func plain(err error) error {
	var e *fs.PathError
	if errors.As(err, &e) {
		return fmt.Errorf("%s: %w", e.Path, e.Err)
	}
	return err
}

func (a *agent) saw(path string, hash [32]byte) {
	a.mu.Lock()
	defer a.mu.Unlock()
	a.seen[path] = hash
}

// numbered is a part of a text with its line numbers. It reads to the end, to
// say how long the text is.
func numbered(from io.Reader, first, count int) (string, error) {
	in := bufio.NewReaderSize(from, 1<<16)
	var out strings.Builder
	line, last, isFull := 0, 0, false
	for {
		raw, err := longLine(in)
		if err != nil && err != io.EOF {
			return "", plain(err)
		}
		if len(raw) > 0 {
			line++
			if line == 1 && bytes.IndexByte(raw, 0) >= 0 {
				return "", errors.New("this is not a text file")
			}
			if line >= first && line < first+count && !isFull {
				text := strings.TrimRight(string(raw), "\r\n")
				if len(text) > mostLength {
					text = strings.ToValidUTF8(text[:mostLength], "") + fmt.Sprintf(" … (%d characters)", len(raw))
				}
				fmt.Fprintf(&out, "%6d\t%s\n", line, text)
				last = line
				isFull = out.Len() > mostText
			}
		}
		if err == io.EOF {
			break
		}
	}
	switch {
	case line == 0:
		return "(The file is empty.)", nil
	case last == 0:
		return fmt.Sprintf("(The file ends at line %d.)", line), nil
	case last < line:
		fmt.Fprintf(&out, "(Lines %d to %d of %d. `first` reads on.)", first, last, line)
	}
	return out.String(), nil
}

// longLine reads a line, but keeps only the beginning of one that has no end.
func longLine(in *bufio.Reader) ([]byte, error) {
	var line []byte
	for {
		part, err := in.ReadSlice('\n')
		if len(line) < 1<<20 {
			line = append(line, part...)
		}
		if err != bufio.ErrBufferFull {
			return line, err
		}
	}
}

func listFiles(t *turn, c call) (result, error) {
	var in struct{ Path, Names string }
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	folder := t.a.full(in.Path)
	if refusal, err := t.mayRead(folder); refusal != "" {
		return wrong(refusal), err
	}
	what := protocol.ParsedCommand{Kind: protocol.CmdListFiles, Cmd: "list " + folder, Path: folder}
	if in.Names != "" {
		what = protocol.ParsedCommand{Kind: protocol.CmdSearch, Cmd: "find " + in.Names, Query: in.Names, Path: folder}
	}
	return t.looked(what, func() (string, error) {
		var out strings.Builder
		count := 0
		add := func(path string, info fs.FileInfo) {
			if count++; count > mostNames {
				return
			}
			if info.IsDir() {
				fmt.Fprintf(&out, "%s/\n", path)
			} else {
				fmt.Fprintf(&out, "%s  (%s)\n", path, sizeOf(info.Size()))
			}
		}
		if in.Names == "" {
			all, err := os.ReadDir(folder)
			if err != nil {
				return "", plain(err)
			}
			for _, one := range all {
				if info, err := os.Stat(filepath.Join(folder, one.Name())); err == nil {
					add(one.Name(), info)
				}
			}
		} else {
			names := alternatives(in.Names)
			_, err := walk(t.ctx, folder, names, nil, func(path string, info fs.FileInfo) error {
				add(t.a.brief(path), info)
				return nil
			})
			if err != nil {
				return "", err
			}
		}
		if count > mostNames {
			fmt.Fprintf(&out, "(%d more)\n", count-mostNames)
		}
		return out.String(), nil
	})
}

func sizeOf(n int64) string {
	switch {
	case n < 1000:
		return fmt.Sprintf("%d B", n)
	case n < 1_000_000:
		return fmt.Sprintf("%.1f kB", float64(n)/1e3)
	}
	return fmt.Sprintf("%.1f MB", float64(n)/1e6)
}

// alternatives writes a pattern with {a,b} as several without.
func alternatives(pattern string) []string {
	open := strings.IndexByte(pattern, '{')
	if open < 0 {
		return []string{pattern}
	}
	end := strings.IndexByte(pattern[open:], '}')
	if end < 0 {
		return []string{pattern}
	}
	var all []string
	for _, one := range strings.Split(pattern[open+1:open+end], ",") {
		all = append(all, alternatives(pattern[:open]+one+pattern[open+end+1:])...)
	}
	return all
}

var errEnough = errors.New("enough")

// walk goes through the files of a folder and those below it. Hidden folders
// are left out, unless one is where it begins, and links that do not pass
// `follow`: these it counts.
func walk(ctx context.Context, folder string, names []string, follow func(string) bool, visit func(string, fs.FileInfo) error) (left int, err error) {
	seen := 0
	err = filepath.WalkDir(folder, func(path string, entry fs.DirEntry, err error) error {
		if err != nil {
			if path == folder {
				return plain(err)
			}
			return nil // a folder that may not be read
		}
		if ctx.Err() != nil {
			return ctx.Err()
		}
		if entry.IsDir() {
			if path != folder && strings.HasPrefix(entry.Name(), ".") {
				return fs.SkipDir
			}
			return nil
		}
		if seen++; seen > 200_000 {
			return errEnough
		}
		fits := len(names) == 0
		for _, name := range names {
			if ok, _ := filepath.Match(strings.ToLower(name), strings.ToLower(entry.Name())); ok {
				fits = true
			}
		}
		if !fits {
			return nil
		}
		if follow != nil && entry.Type()&fs.ModeSymlink != 0 && !follow(path) {
			left++
			return nil
		}
		info, err := os.Stat(path) // a link is what it leads to
		if err != nil || !info.Mode().IsRegular() {
			return nil
		}
		return visit(path, info)
	})
	if errors.Is(err, errEnough) {
		err = nil
	}
	return left, err
}

func search(t *turn, c call) (result, error) {
	var in struct {
		Pattern, Path, Names string
		IgnoreCase           bool `json:"ignore_case"`
	}
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	root := t.a.full(in.Path)
	if refusal, err := t.mayRead(root); refusal != "" {
		return wrong(refusal), err
	}
	what := protocol.ParsedCommand{Kind: protocol.CmdSearch, Cmd: "search " + in.Pattern, Query: in.Pattern}
	if in.Path != "" {
		what.Path = t.a.brief(root)
	}
	return t.looked(what, func() (string, error) {
		pattern := in.Pattern
		if in.IgnoreCase {
			pattern = "(?i)" + pattern
		}
		wanted, err := regexp.Compile(pattern)
		if err != nil {
			return "", err
		}
		info, err := os.Stat(root)
		if err != nil {
			return "", plain(err)
		}
		var out strings.Builder
		count, left := 0, 0
		look := func(path string, _ fs.FileInfo) error {
			from, err := t.a.open(t.ctx, path)
			if err != nil {
				return nil
			}
			defer from.Close()
			in := bufio.NewReaderSize(from, 1<<16)
			if start, _ := in.Peek(8000); bytes.IndexByte(start, 0) >= 0 {
				return nil
			}
			for line := 1; ; line++ {
				raw, err := longLine(in)
				raw = bytes.TrimRight(raw, "\r\n")
				if wanted.Match(raw) && (err == nil || len(raw) > 0) {
					if count++; count > mostFound {
						return errEnough
					}
					text := string(raw)
					if len(text) > 300 {
						text = strings.ToValidUTF8(text[:300], "") + " …"
					}
					fmt.Fprintf(&out, "%s:%d: %s\n", t.a.brief(path), line, text)
				}
				if err != nil {
					return nil
				}
				if line%4096 == 0 && t.ctx.Err() != nil {
					return t.ctx.Err()
				}
			}
		}
		if info.IsDir() {
			var names []string
			if in.Names != "" {
				names = alternatives(in.Names)
			}
			left, err = walk(t.ctx, root, names, t.isFree, look)
		} else if err = look(root, info); errors.Is(err, errEnough) {
			err = nil
		}
		if err != nil {
			return "", err
		}
		if count == 0 {
			out.WriteString("Nothing fits.\n")
		}
		if count > mostFound {
			fmt.Fprintf(&out, "(There are more: only the first %d are here.)\n", mostFound)
		}
		if left > 0 {
			fmt.Fprintf(&out, "(Not searched, because they are links to files in other places: %d. read_file asks the person about one.)\n", left)
		}
		return out.String(), nil
	})
}

func editFile(t *turn, c call) (result, error) {
	var in struct {
		Path, Reason string
		Edits        []struct {
			Old, New string
			All      bool
		}
	}
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	path := t.a.full(in.Path)
	if refusal, err := t.mayRead(path); refusal != "" { // what does not fit tells about the text
		return wrong(refusal), err
	}
	before, err := t.a.all(t.ctx, path)
	if err != nil {
		return wrong(err.Error()), nil
	}
	var edits []udiff.Edit
	for i, e := range in.Edits {
		which := ""
		if len(in.Edits) > 1 {
			which = fmt.Sprintf("Edit %d: ", i+1)
		}
		if strings.Contains(before, "\r\n") && !strings.Contains(e.Old, "\r\n") { // the model writes its lines without \r
			e.Old, e.New = strings.ReplaceAll(e.Old, "\n", "\r\n"), strings.ReplaceAll(e.New, "\n", "\r\n")
		}
		var places []int
		for at := 0; ; {
			n := strings.Index(before[at:], e.Old)
			if n < 0 {
				break
			}
			places = append(places, at+n)
			at += n + len(e.Old)
		}
		switch {
		case len(places) == 0:
			return failed("%s`old` does not stand in %s. Nothing was changed. Read that part of the file again and copy it exactly.", which, in.Path), nil
		case len(places) > 1 && !e.All:
			return failed("%s`old` stands %d times in %s, first in the lines %s. Nothing was changed. Give more of the text around it, or set `all`.", which, len(places), in.Path, linesOf(before, places)), nil
		}
		for _, at := range places {
			edits = append(edits, udiff.Edit{Start: at, End: at + len(e.Old), New: e.New})
		}
	}
	after, err := udiff.Apply(before, edits)
	if err != nil {
		return wrong("Two of the edits are for the same text. Nothing was changed: put them in one."), nil
	}
	return t.change(path, in.Reason, before, after, edits, false)
}

func linesOf(text string, places []int) string {
	var out []string
	for _, at := range places[:min(len(places), 10)] {
		out = append(out, fmt.Sprint(1+strings.Count(text[:at], "\n")))
	}
	return strings.Join(out, ", ")
}

// all is the whole text of a file that is to be changed.
func (a *agent) all(ctx context.Context, path string) (string, error) {
	if info, err := os.Stat(path); err == nil && info.Size() > mostEdit {
		return "", fmt.Errorf("%s is too large to be changed here (%s)", path, sizeOf(info.Size()))
	}
	from, err := a.open(ctx, path)
	if err != nil {
		return "", err
	}
	defer from.Close()
	text, err := io.ReadAll(from)
	return string(text), plain(err)
}

func writeFile(t *turn, c call) (result, error) {
	var in struct{ Path, Text, Reason string }
	if err := decode(c, &in); err != nil {
		return wrong(err.Error()), nil
	}
	path := t.a.full(in.Path)
	before, err := t.a.all(t.ctx, path)
	if errors.Is(err, fs.ErrNotExist) {
		return t.change(path, in.Reason, "", in.Text, nil, true)
	}
	if err != nil {
		return wrong(err.Error()), nil
	}
	t.a.mu.Lock()
	seen, isSeen := t.a.seen[path]
	t.a.mu.Unlock()
	if !isSeen {
		return failed("%s is there already. Read it before you write it anew.", in.Path), nil
	}
	if seen != sha256.Sum256([]byte(before)) {
		return failed("%s has changed since you read it. Read it again first.", in.Path), nil
	}
	return t.change(path, in.Reason, before, in.Text, nil, false)
}

// difference is a unified diff without the names of the files. Most of a
// large file is the same: only the part that is not is compared.
func difference(before, after string, edits []udiff.Edit) string {
	if edits == nil {
		start := 0
		for start < len(before) && start < len(after) && before[start] == after[start] {
			start++
		}
		start = strings.LastIndexByte(before[:start], '\n') + 1
		end := 0
		for end < len(before)-start && end < len(after)-start && before[len(before)-1-end] == after[len(after)-1-end] {
			end++
		}
		if i := strings.IndexByte(before[len(before)-end:], '\n'); i >= 0 {
			end -= i + 1
		} else {
			end = 0
		}
		edits = udiff.Lines(before[start:len(before)-end], after[start:len(after)-end])
		for i := range edits {
			edits[i].Start += start
			edits[i].End += start
		}
	}
	text, err := udiff.ToUnified("", "", before, edits, udiff.DefaultContextLines)
	if err != nil {
		return ""
	}
	if i := strings.Index(text, "@@"); i >= 0 {
		return text[i:]
	}
	return ""
}

// change asks the person for a change of a file, unless they allowed it
// already, and makes it.
func (t *turn) change(path, reason, before, after string, edits []udiff.Edit, isNew bool) (result, error) {
	a := t.a
	if !isNew && before == after {
		return wrong("This changes nothing."), nil
	}
	if a.mode() == modeRead {
		return wrong("The person lets you only look: no file can be changed now. Tell them what you would change. " + allow), nil
	}
	what := protocol.FileChange{Kind: protocol.ChangeAdd, Content: after}
	if !isNew {
		what = protocol.FileChange{Kind: protocol.ChangeUpdate, UnifiedDiff: difference(before, after, edits)}
	}
	changes := map[string]protocol.FileChange{path: what}
	a.mu.Lock()
	isAllowed := a.allow.files[path]
	folder := a.talk.choice.Cwd
	a.mu.Unlock()
	if a.mode() == modeEdit && within(real(path), real(folder)) {
		isAllowed = true
	}
	if !isAllowed {
		id := a.nextID("edit")
		op, ok := a.ask(t.ctx, id, protocol.ApplyPatchApprovalRequest{CallID: id, Changes: changes, Reason: reason})
		if !ok {
			return wrong("The person stopped you before they answered. Nothing was changed."), errStopped
		}
		switch decision := op.(protocol.PatchApproval).Decision; decision {
		case protocol.DecisionApproved:
		case protocol.DecisionApprovedForSession:
			a.mu.Lock()
			a.allow.files[path] = true
			a.mu.Unlock()
		case protocol.DecisionDenied:
			return wrong("The person said no to this change. Nothing was changed."), nil
		default:
			return wrong("The person said no to this change, and will say what to do instead. Nothing was changed."), errStopped
		}
	}
	id := a.nextID("patch")
	a.tell(protocol.PatchApplyBegin{CallID: id, AutoApproved: isAllowed, Changes: changes})
	note, err := a.write(t.ctx, path, before, after, isNew)
	if err != nil {
		a.tell(protocol.PatchApplyEnd{CallID: id, Stderr: err.Error()})
		return wrong(err.Error()), nil
	}
	a.tell(protocol.PatchApplyEnd{CallID: id, Success: true})
	a.saw(path, sha256.Sum256([]byte(after)))
	text := "Done: " + a.brief(path) + " is changed."
	if isNew {
		text = "Done: " + a.brief(path) + " is written."
	}
	if note != "" {
		text += "\n\n" + note
	}
	return done(text), nil
}

// real is the path without links; of a new file, the folder decides.
func real(path string) string {
	for at, rest := path, ""; ; at, rest = filepath.Dir(at), filepath.Join(filepath.Base(at), rest) {
		if clear, err := filepath.EvalSymlinks(at); err == nil {
			return filepath.Join(clear, rest)
		}
		if at == filepath.Dir(at) {
			return path
		}
	}
}

// write puts the text in the file, if that is still what it was. The answer
// is what the workbench has to say to the change.
func (a *agent) write(ctx context.Context, path, before, after string, isNew bool) (string, error) {
	now, err := a.all(ctx, path)
	switch {
	case isNew && err == nil:
		return "", errors.New("the file is there by now: read it first")
	case !isNew && err != nil:
		return "", err
	case !isNew && now != before:
		return "", errors.New("the file changed while the person was asked. Nothing was written: read it again")
	}
	if a.bench != nil && utf8.ValidString(before) { // the editor would spoil a text that is not UTF-8
		isDone, note, err := a.bench.write(ctx, path, after)
		if isDone || err != nil {
			return note, err
		}
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o777); err != nil {
		return "", plain(err)
	}
	if err := replace(path, after); err != nil {
		return "", plain(err)
	}
	if a.bench != nil {
		return a.bench.changed(ctx, path), nil
	}
	return "", nil
}

// replace writes a file in one step, so that nobody reads half of it. A file
// that has other names, or in a folder that takes no new one, is written in
// place. If the text does not fit on the disk, the file stays as it was.
func replace(path, text string) error {
	target := real(path)
	info, err := os.Stat(target)
	isNew := errors.Is(err, fs.ErrNotExist)
	if err != nil && !isNew {
		return err
	}
	isOver := false
	if isNew || links(info) == 1 {
		isOver, err = swap(target, text, info)
	}
	if !isOver && !isNew {
		err = overwrite(target, text)
	}
	var e *fs.PathError
	if errors.As(err, &e) {
		e.Path = path // not that of the new file
	}
	return err
}

// swap puts a new file in the place of the old one, which `old` tells about,
// if there is one. false: this cannot be done here, but the text can still go
// into the old one.
func swap(target, text string, old fs.FileInfo) (isOver bool, err error) {
	next, err := os.CreateTemp(filepath.Dir(target), ".circuit-agent-*")
	if err != nil {
		return false, err
	}
	defer os.Remove(next.Name()) // (after the last step it has another name)
	_, err = next.WriteString(text)
	if err == nil {
		err = flush(next)
	}
	if e := next.Close(); err == nil {
		err = e
	}
	if err != nil { // the disk is full
		return true, err
	}
	if old == nil {
		_ = os.Chmod(next.Name(), 0o666&^umask())
	} else if err := errors.Join(os.Chmod(next.Name(), old.Mode().Perm()), keepOwner(next.Name(), old)); err != nil {
		return false, err
	}
	err = os.Rename(next.Name(), target)
	return err == nil, err
}

// overwrite puts a text into the file that is there. If it does not fit, the
// old one comes back, for which there was room.
func overwrite(path, text string) error {
	file, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return err
	}
	defer file.Close()
	old, err := io.ReadAll(file)
	if err != nil {
		return err
	}
	put := func(text []byte) error {
		_, err := file.WriteAt(text, 0)
		if err == nil {
			err = file.Truncate(int64(len(text)))
		}
		if err == nil {
			err = flush(file)
		}
		return err
	}
	if err = put([]byte(text)); err != nil && put(old) != nil {
		return fmt.Errorf("%s is damaged: neither the new text nor the old one could be written (%v)", path, err)
	}
	return err
}

// flush waits until the text is on the disk, or on the server that has the
// file: only then it is sure that there was room for it.
func flush(file *os.File) error {
	err := file.Sync()
	if errors.Is(err, syscall.EINVAL) || errors.Is(err, errors.ErrUnsupported) { // there are such disks
		return nil
	}
	return err
}
