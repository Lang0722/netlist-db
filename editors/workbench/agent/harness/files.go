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
	"slices"
	"strings"
	"unicode/utf8"

	"github.com/aymanbagabas/go-udiff"

	"agenttui/protocol"
)

// The tools for files. The model sees what the person sees, also edits that
// are not saved. What is open in the editor is written there, so that a
// change can be undone.

const (
	mostLines  = 2000 // of one read
	mostLength = 2000 // of one line
	mostText   = 80_000
	mostFound  = 200
	mostNames  = 500
	mostEdit   = 256 << 20 // of a file that is changed: a netlist of a whole chip has more than 100 MB
)

var fileTools = []*tool{
	{
		name:  "read_file",
		about: "Reads a text file, with the number of each line before it. A long file comes in parts: `first` is the line to begin with. Text that is open in the editor is read from there, also when it is not saved yet. For a part of a netlist, which can have millions of lines, use `circuit_text`: it finds the place, too.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string","description":"The file. A relative path begins at the folder of the conversation."},
			"first":{"type":"integer","minimum":1,"description":"The first line to read. Default 1."},
			"lines":{"type":"integer","minimum":1,"description":"How many lines to read. Default and most: 2000."}},
			"required":["path"],"additionalProperties":false}`),
		isLook: true, run: readFile,
	},
	{
		name:  "list_files",
		about: "Lists a folder. With `names`, the files in it and in all folders below it whose name fits.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string","description":"The folder. Default: the folder of the conversation."},
			"names":{"type":"string","description":"A pattern for the names, such as *.sp or *.{sp,cir}."}},
			"additionalProperties":false}`),
		isLook: true, run: listFiles,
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
		isLook: true, run: search,
	},
	{
		name:  "edit_file",
		about: "Changes a file: each edit puts `new` in the place of `old`. `old` is text of the file, exactly as it stands there (without the line numbers of read_file), and it must stand there once; give more of the text around it if it does not, or set `all`. Give all changes of one file that belong together in one call: each call is a version in the history of the netlist, and the person is asked once for it.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string"},
			"edits":{"type":"array","minItems":1,"items":{"type":"object","properties":{
				"old":{"type":"string","minLength":1},
				"new":{"type":"string"},
				"all":{"type":"boolean","description":"Change it everywhere it stands."}},
				"required":["old","new"],"additionalProperties":false}},
			"reason":{"type":"string","description":"What the change does in the circuit and why, in one short sentence. The history of the netlist keeps it with the change, and the person reads it when they are asked."}},
			"required":["path","edits"],"additionalProperties":false}`),
		run: editFile,
	},
	{
		name:  "write_file",
		about: "Writes a whole file: a new one, or one that was read before in this conversation. For a change in a file use edit_file.",
		schema: json.RawMessage(`{"type":"object","properties":{
			"path":{"type":"string"},
			"text":{"type":"string","description":"All of the file."},
			"reason":{"type":"string","description":"What the file is for, or why it is changed, in one short sentence. The history of the netlist keeps it, and the person reads it when they are asked."}},
			"required":["path","text"],"additionalProperties":false}`),
		run: writeFile,
	},
}

// folder is where the conversation is.
func (a *agent) folder() string {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.talk.choice.Cwd
}

// full is the path from the folder of the conversation.
func (a *agent) full(path string) string {
	if path == "~" || strings.HasPrefix(path, "~/") {
		if home, err := os.UserHomeDir(); err == nil {
			path = filepath.Join(home, path[1:])
		}
	}
	if !filepath.IsAbs(path) {
		path = filepath.Join(a.folder(), path)
	}
	return filepath.Clean(path)
}

// brief is the path as it is shown: from the folder of the conversation.
func (a *agent) brief(path string) string {
	folder := a.folder()
	if within(path, folder) && path != folder {
		return path[len(strings.TrimSuffix(folder, "/"))+1:]
	}
	return path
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
	if err != nil {
		return nil, plain(err)
	}
	return untilStopped{file, ctx}, nil
}

// A file that is read no further when the person stops the turn: some take minutes.
type untilStopped struct {
	io.ReadCloser
	ctx context.Context
}

func (f untilStopped) Read(to []byte) (int, error) {
	if err := f.ctx.Err(); err != nil {
		return 0, err
	}
	return f.ReadCloser.Read(to)
}

func (a *agent) saw(path string, hash [32]byte) {
	a.mu.Lock()
	defer a.mu.Unlock()
	a.seen[path] = hash
}

var errNoText = errors.New("this is not a text file")

// textIn reads a text, after a look whether it is one.
func textIn(from io.Reader) (*bufio.Reader, error) {
	in := bufio.NewReaderSize(from, 1<<16)
	if start, _ := in.Peek(8000); bytes.IndexByte(start, 0) >= 0 {
		return nil, errNoText
	}
	return in, nil
}

// numbered is a part of a text with its line numbers. It reads to the end, to
// say how long the text is.
func numbered(from io.Reader, first, count int) (string, error) {
	in, err := textIn(from)
	if err != nil {
		return "", err
	}
	var out strings.Builder
	line, last, isFull := 0, 0, false
	for {
		raw, err := longLine(in)
		if err != nil && err != io.EOF {
			return "", plain(err)
		}
		if len(raw) > 0 {
			line++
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
		var below walk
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
			below.names = alternatives(in.Names)
			err := below.through(t.ctx, folder, func(path string, info fs.FileInfo) error {
				add(t.a.brief(path), info)
				return nil
			})
			if err != nil {
				return "", err
			}
			if count == 0 {
				out.WriteString("Nothing fits.\n")
			}
		}
		if count > mostNames {
			fmt.Fprintf(&out, "(%d more)\n", count-mostNames)
		}
		return out.String() + below.rest(t.a.brief), nil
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

// A walk goes through the files of a folder and of those below it. Hidden
// folders are left out, unless one is where it begins, and so is what a link
// to a folder leads to.
type walk struct {
	names  []string          // patterns: only files with such a name. None: all
	isFree func(string) bool // may a file be read that is hidden, or that a link leads to? nil: all may

	// What it did not go through, though somebody could expect it:
	asks    []string // files that are not free
	broken  []string // files that cannot be read
	folders []string // links to folders that are not below this one
	isCut   bool     // the files after the first mostWalked
}

const mostWalked = 200_000

func (w *walk) through(ctx context.Context, folder string, visit func(string, fs.FileInfo) error) error {
	top, count := real(folder), 0 // (WalkDir does not go into a folder that is a link itself)
	err := filepath.WalkDir(top, func(at string, entry fs.DirEntry, err error) error {
		path := filepath.Join(folder, strings.TrimPrefix(at, top))
		switch {
		case err != nil && at == top:
			return plain(err)
		case err != nil: // a folder that may not be read
			return nil
		case ctx.Err() != nil:
			return ctx.Err()
		case entry.IsDir() && at != top && isHidden(at, top):
			return fs.SkipDir
		case entry.IsDir():
			return nil
		}
		if count++; count > mostWalked {
			w.isCut = true
			return errEnough
		}
		isLink := entry.Type()&fs.ModeSymlink != 0
		if !isLink && !w.fits(entry.Name()) {
			return nil
		}
		info, err := os.Stat(at) // a link is what it leads to
		switch {
		case err != nil:
			return nil
		case info.IsDir():
			if to := real(at); !within(to, top) || isHidden(to, top) { // (the others it goes through anyway)
				w.folders = append(w.folders, path)
			}
			return nil
		case !info.Mode().IsRegular() || !w.fits(entry.Name()):
			return nil
		case w.isFree != nil && (isLink || strings.HasPrefix(entry.Name(), ".")) && !w.isFree(path):
			w.asks = append(w.asks, path)
			return nil
		}
		return visit(path, info)
	})
	if errors.Is(err, errEnough) {
		return nil
	}
	return err
}

func (w *walk) fits(name string) bool {
	return len(w.names) == 0 || slices.ContainsFunc(w.names, func(pattern string) bool {
		ok, _ := filepath.Match(strings.ToLower(pattern), strings.ToLower(name))
		return ok
	})
}

// rest tells the model what the walk did not go through.
func (w *walk) rest(brief func(string) string) string {
	some := func(paths []string) string {
		var out []string
		for _, path := range paths[:min(len(paths), 5)] {
			out = append(out, brief(path))
		}
		if more := len(paths) - len(out); more > 0 {
			out = append(out, fmt.Sprintf("%d more", more))
		}
		return strings.Join(out, ", ")
	}
	text := ""
	if len(w.asks) > 0 {
		text += "(Not searched, because the person has to allow it first: " + some(w.asks) + ". read_file asks them about one.)\n"
	}
	if len(w.broken) > 0 {
		text += "(Could not be read: " + some(w.broken) + ".)\n"
	}
	if len(w.folders) > 0 {
		text += "(Links to other folders, which were not looked into: " + some(w.folders) + ". Give one as `path`.)\n"
	}
	if w.isCut {
		text += fmt.Sprintf("(There are more than %d files: the others were not looked at. Give a folder further down.)\n", mostWalked)
	}
	return text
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
		var below walk
		count := 0
		look := func(path string) error {
			from, err := t.a.open(t.ctx, path)
			if err != nil {
				return err
			}
			defer from.Close()
			in, err := textIn(from)
			if err != nil {
				return err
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
				if err == io.EOF {
					return nil
				}
				if err != nil {
					return plain(err)
				}
			}
		}
		if info.IsDir() {
			if in.Names != "" {
				below.names = alternatives(in.Names)
			}
			below.isFree = func(path string) bool { return covers(root, path) || t.isFree(path) }
			err = below.through(t.ctx, root, func(path string, _ fs.FileInfo) error {
				err := look(path)
				if errors.Is(err, errEnough) || t.ctx.Err() != nil {
					return err
				}
				if err != nil && err != errNoText {
					below.broken = append(below.broken, path)
				}
				return nil
			})
		} else if err = look(root); errors.Is(err, errEnough) {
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
		return out.String() + below.rest(t.a.brief), nil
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
	text := evenOf(before)
	for i, e := range in.Edits {
		which := ""
		if len(in.Edits) > 1 {
			which = fmt.Sprintf("Edit %d: ", i+1)
		}
		e.Old, e.New = evenOf(e.Old).text, evenOf(e.New).text
		var places []int
		for at := 0; ; {
			n := strings.Index(text.text[at:], e.Old)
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
			return failed("%s`old` stands %d times in %s, first in the lines %s. Nothing was changed. Give more of the text around it, or set `all`.", which, len(places), in.Path, linesOf(text.text, places)), nil
		}
		for _, at := range places {
			edits = append(edits, udiff.Edit{Start: text.place(at), End: text.place(at + len(e.Old)), New: strings.ReplaceAll(e.New, "\n", text.end(at))})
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

// An even text ends each line with "\n", as the model writes and sees it. A
// file can have "\r\n", also in some of its lines only.
type even struct {
	text string
	cuts []int // where a "\r" was taken out: before the "\n" that is there
}

func evenOf(text string) even {
	if !strings.Contains(text, "\r\n") {
		return even{text: text}
	}
	var out strings.Builder
	var cuts []int
	for {
		line, rest, isMore := strings.Cut(text, "\r\n")
		out.WriteString(line)
		if !isMore {
			return even{out.String(), cuts}
		}
		cuts = append(cuts, out.Len())
		out.WriteByte('\n')
		text = rest
	}
}

// place is where a place of the even text is in the file.
func (e even) place(at int) int {
	before, _ := slices.BinarySearch(e.cuts, at)
	return at + before
}

// end is what the file has at the end of the line with this place. The last
// line can have none: then it is as the line before.
func (e even) end(at int) string {
	end := strings.IndexByte(e.text[at:], '\n') + at
	if end < at {
		end = strings.LastIndexByte(e.text, '\n')
	}
	if _, isCut := slices.BinarySearch(e.cuts, end); isCut {
		return "\r\n"
	}
	return "\n"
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
	after := strings.ReplaceAll(evenOf(in.Text).text, "\n", evenOf(before).end(0)) // the model writes "\n", also where the file has "\r\n"
	return t.change(path, in.Reason, before, after, nil, false)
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
	if !isNew && isLocked(path) {
		return failed("%s is write-protected. Nothing was changed. Tell the person: perhaps it has to be checked out first.", a.brief(path)), nil
	}
	what := protocol.FileChange{Kind: protocol.ChangeAdd, Content: after}
	if !isNew {
		what = protocol.FileChange{Kind: protocol.ChangeUpdate, UnifiedDiff: difference(before, after, edits)}
	}
	isSeen, refusal, err := t.mayChange(path, reason, what)
	if refusal != "" {
		return wrong(refusal), err
	}
	id := a.nextID("patch")
	a.tell(protocol.PatchApplyBegin{CallID: id, AutoApproved: !isSeen, Changes: map[string]protocol.FileChange{path: shownOf(what)}})
	note, err := a.write(t.ctx, path, reason, before, after, what)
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

// isForEditor says whether the editor has the same lines. It would spoil a
// text that is not UTF-8, and it ends a line at a "\r" alone, too.
func isForEditor(text string) bool {
	return utf8.ValidString(text) && strings.Count(text, "\r") == strings.Count(text, "\r\n")
}

// write puts the text in the file, if that is still what it was. The answer
// is what the workbench has to say to the change, which it keeps with the
// reason.
func (a *agent) write(ctx context.Context, path, reason, before, after string, change protocol.FileChange) (string, error) {
	now, err := a.all(ctx, path)
	switch isNew := change.Kind == protocol.ChangeAdd; {
	case isNew && err == nil:
		return "", errors.New("the file is there by now: read it first")
	case !isNew && err != nil:
		return "", err
	case !isNew && now != before:
		return "", errors.New("the file changed while the person was asked. Nothing was written: read it again")
	}
	if a.bench != nil {
		inEditor := change.UnifiedDiff
		if !isForEditor(before) {
			inEditor = ""
		}
		isDone, note, err := a.bench.write(ctx, path, reason, inEditor)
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
