package main

import (
	"bufio"
	"cmp"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"regexp"
	"strings"
)

// An answer as it comes from the server: a line "data: {…}" for every few
// letters, and "data: [DONE]" at the end. The servers agree on that, but not on
// the rest, so what is read here is read with some patience.

type chunk struct {
	Object  string
	Choices []struct {
		Delta   delta
		Message *delta // of a server that sends the answer in one piece
		Reason  string `json:"finish_reason"`
	}
	Usage *struct {
		Input  int64 `json:"prompt_tokens"`
		Output int64 `json:"completion_tokens"`
	}
	Error json.RawMessage
}

type delta struct {
	Content          words
	Refusal          words
	Reasoning        words
	ReasoningContent words       `json:"reasoning_content"`
	Calls            []callPiece `json:"tool_calls"`
}

type callPiece struct {
	Index    *int
	ID       string
	Function struct {
		Name  string
		Input words `json:"arguments"`
	}
}

// words are a text. Some servers send it as a list of pieces, and the input of
// a tool as the object that it is.
type words string

func (w *words) UnmarshalJSON(raw []byte) error {
	switch raw[0] {
	case '"':
		return json.Unmarshal(raw, (*string)(w))
	case '{':
		*w = words(raw)
	case '[':
		var pieces []struct{ Text string }
		_ = json.Unmarshal(raw, &pieces)
		for _, one := range pieces {
			*w += words(one.Text)
		}
	}
	return nil
}

// An incoming answer, as far as it is there.
type incoming struct {
	see   viewer
	until string

	thoughts strings.Builder
	as       string          // the name under which they come
	content  strings.Builder // all of it, also thoughts between "<think>" and "</think>"
	stage    stage
	at       int // so much of the content the viewer has
	begin    int // here the thoughts in it end, and the text begins
	told     int // so much of it the viewer has as a whole

	calls  []*writing
	places map[int]*writing // the calls by the numbers that the server gives them

	reason        string // why it ended
	isOver        bool
	input, output int64 // tokens
}

// Where the content is at.
type stage int

const (
	atStart      stage = iota // nothing yet, or what may become "<think>"
	inThought                 // after "<think>"
	afterThought              // after "</think>", and nothing but blanks since
	inWordsNow                // it is text from here on
)

// A tool call that is being written.
type writing struct {
	id, name string
	input    strings.Builder
}

func newIncoming(see viewer, until string) *incoming {
	return &incoming{see: see, until: until, places: map[int]*writing{}}
}

// read takes the lines of the server until the answer is over. hears is called
// for each: there is still somebody.
func (in *incoming) read(from io.Reader, hears func()) error {
	lines := bufio.NewReaderSize(from, 1<<16)
	hasBegun := false
	for !in.isOver {
		line, err := lines.ReadString('\n')
		hears()
		line = strings.TrimSpace(line)
		data, isData := strings.CutPrefix(line, "data:")
		data = strings.TrimSpace(data)
		switch {
		case data == "[DONE]":
			in.isOver = true
		case isData && data != "":
			hasBegun = true
			if err := in.take([]byte(data)); err != nil {
				return err
			}
		case !hasBegun && strings.HasPrefix(line, "{"): // no stream: the whole answer
			rest, err := io.ReadAll(lines)
			if err != nil {
				return err
			}
			in.isOver = true
			return in.take([]byte(line + string(rest)))
		case !hasBegun && strings.HasPrefix(line, "<"):
			return errNoAPI
		} // (what else there is says only that somebody is there)
		if in.isOver || (err != nil && in.reason != "") {
			return nil
		}
		if err == io.EOF {
			return errShort
		}
		if err != nil {
			return err
		}
	}
	return nil
}

func (in *incoming) take(raw []byte) error {
	var c chunk
	if err := json.Unmarshal(raw, &c); isNoJSON(err) {
		return fmt.Errorf("the server sent something that is not JSON: %s", cutText(string(raw), 200))
	}
	if (len(c.Error) > 0 && string(c.Error) != "null") || c.Object == "error" {
		return refusalIn(raw)
	}
	if c.Usage != nil && c.Usage.Input > 0 {
		in.input, in.output = c.Usage.Input, c.Usage.Output
	}
	if len(c.Choices) == 0 {
		return nil
	}
	one := c.Choices[0]
	if one.Message != nil {
		one.Delta = *one.Message
	}
	switch d := one.Delta; { // (some servers send the same thoughts under both names)
	case d.ReasoningContent != "":
		in.thinks("reasoning_content", string(d.ReasoningContent))
	case d.Reasoning != "":
		in.thinks("reasoning", string(d.Reasoning))
	}
	in.says(string(one.Delta.Content + one.Delta.Refusal))
	for _, piece := range one.Delta.Calls {
		in.writes(piece)
	}
	in.reason = cmp.Or(one.Reason, in.reason)
	return nil
}

func (in *incoming) thinks(as, piece string) {
	in.as = cmp.Or(in.as, as)
	in.thoughts.WriteString(piece)
	in.see.thought(piece)
}

const (
	thinkMark   = "<think>"
	thoughtMark = "</think>"
	blanks      = " \t\r\n"
)

// says takes a piece of the content. A server that does not know how its model
// thinks leaves the thoughts in there, before the text.
func (in *incoming) says(piece string) {
	in.content.WriteString(piece)
	all := in.content.String()
	if in.stage == atStart {
		head := strings.TrimLeft(all, blanks)
		switch {
		case strings.HasPrefix(head, thinkMark):
			in.stage, in.at = inThought, len(all)-len(head)+len(thinkMark)
		case strings.HasPrefix(thinkMark, head): // nothing yet, or the beginning of the mark
			return
		default:
			in.stage = inWordsNow
		}
	}
	if in.stage == inThought {
		rest := all[in.at:]
		end := strings.Index(rest, thoughtMark)
		if end >= 0 {
			in.stage = afterThought
			in.at += end + len(thoughtMark)
		} else {
			end = len(rest) - begun(rest, thoughtMark)
			in.at += end
		}
		if end > 0 {
			in.see.thought(rest[:end])
		}
	}
	if in.stage == afterThought {
		text := strings.TrimLeft(all[in.at:], blanks)
		in.at = len(all) - len(text)
		in.begin = in.at
		if text != "" {
			in.stage = inWordsNow
		}
	}
	if in.stage == inWordsNow && in.at < len(all) {
		in.see.text(all[in.at:])
		in.at = len(all)
	}
	if in.until != "" && strings.Contains(all[in.begin:], in.until) && in.stage == inWordsNow {
		in.isOver = true
	}
}

// begun is how much of the mark the text ends with.
func begun(text, mark string) int {
	for n := min(len(mark)-1, len(text)); n > 0; n-- {
		if strings.HasSuffix(text, mark[:n]) {
			return n
		}
	}
	return 0
}

// endText gives the viewer as a whole what it has got in pieces.
func (in *incoming) endText() {
	all := in.content.String()
	switch end := strings.LastIndex(all, thoughtMark); {
	case in.stage == inThought: // the answer broke off there
		in.begin = len(all)
	case in.begin == 0 && end >= 0: // the beginning of the thoughts was in the question already, so they looked like text
		in.begin = len(all) - len(strings.TrimLeft(all[end+len(thoughtMark):], blanks))
	}
	if in.told = max(in.told, in.begin); in.told < len(all) {
		if text := all[in.told:]; strings.TrimSpace(text) != "" {
			in.see.said(text)
		}
		in.told = len(all)
	}
}

// writes takes a piece of a tool call.
func (in *incoming) writes(piece callPiece) {
	var one *writing
	if piece.Index != nil {
		one = in.places[*piece.Index]
	} else if len(in.calls) > 0 {
		one = in.calls[len(in.calls)-1]
	}
	if one == nil || one.isOther(piece) {
		in.endText()
		one = &writing{}
		in.calls = append(in.calls, one)
	}
	if piece.Index != nil {
		in.places[*piece.Index] = one
	}
	one.id = cmp.Or(one.id, piece.ID)
	one.name = cmp.Or(one.name, piece.Function.Name)
	one.input.WriteString(string(piece.Function.Input))
	in.see.writes(one.name, one.input.Len())
}

// isOther tells whether a piece begins another call. The number should say so,
// but some servers give all calls the same one.
func (x *writing) isOther(piece callPiece) bool {
	if x.name == "" || piece.Function.Name == "" {
		return false
	}
	return (piece.ID != "" && piece.ID != x.id) || (piece.Function.Input != "" && json.Valid([]byte(x.input.String())))
}

// answer is what has come, once it is over.
func (in *incoming) answer() (*answer, error) {
	in.endText()
	a := &answer{tokens: in.input + in.output, output: in.output}
	switch in.reason {
	case "length", "max_tokens", "model_length":
		a.end = isCut
	case "content_filter":
		a.end = isFiltered
	case "abort", "error", "insufficient_system_resource": // (it may have the time in a moment)
		return nil, fmt.Errorf("the server gave this answer up (%s)", in.reason)
	}
	content := in.content.String()
	keep := func(kind any) {
		raw, _ := jsonOf(kind)
		a.blocks = append(a.blocks, raw)
	}
	if in.thoughts.Len() > 0 {
		keep(thinkingBlock{"thinking", in.thoughts.String(), in.as})
	}
	if in.begin > 0 {
		keep(thinkingBlock{"thinking", content[:in.begin], inText})
	}
	if text := content[in.begin:]; strings.TrimSpace(text) != "" {
		a.text = text
		a.blocks = append(a.blocks, textBlock(text))
	}
	ids := map[string]bool{}
	for _, x := range in.calls {
		c := call{id: x.id, name: x.name, input: json.RawMessage(strings.TrimSpace(x.input.String()))}
		if c.id == "" || ids[c.id] { // (not every server gives them)
			c.id = "call_" + randomName()
		}
		ids[c.id] = true
		if s := string(c.input); s == "" || s == "null" {
			c.input = json.RawMessage("{}")
		} else if !json.Valid(c.input) { // the model is told, but the server would stumble over it in the conversation
			c.input, c.broken = json.RawMessage("{}"), s
		} else if half.MatchString(s) { // so do others, and the parser of results would never answer
			var all any
			in := json.NewDecoder(strings.NewReader(s))
			in.UseNumber()
			_ = in.Decode(&all)
			c.input, _ = jsonOf(all) // (Go writes � for it)
		}
		a.calls = append(a.calls, c)
		keep(struct {
			Type  string          `json:"type"`
			ID    string          `json:"id"`
			Name  string          `json:"name"`
			Input json.RawMessage `json:"input"`
		}{"tool_use", c.id, c.name, c.input})
	}
	return a, nil
}

// Half of a character: some are written as two, "\ud83d\ude00". With only one of
// them it is still JSON, but not a text.
var half = regexp.MustCompile(`(?i)\\ud[89a-f][0-9a-f]{2}`)

type thinkingBlock struct {
	Type     string `json:"type"`
	Thinking string `json:"thinking"`
	As       string `json:"as"`
}

func randomName() string {
	var random [12]byte
	_, _ = rand.Read(random[:])
	return hex.EncodeToString(random[:])
}

// isNoJSON tells whether a text was no JSON at all. (A field of another kind
// than expected is only left out.)
func isNoJSON(err error) bool {
	var kind *json.UnmarshalTypeError
	return err != nil && !errors.As(err, &kind)
}
