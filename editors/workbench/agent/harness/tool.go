package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/google/jsonschema-go/jsonschema"

	"agenttui/protocol"
)

// A tool that the model can call.
type tool struct {
	name, about string
	schema      json.RawMessage
	files       []string // arguments that name a file
	isLook      bool     // it changes nothing (see mayUse)
	run         func(*turn, call) (result, error)
}

// What came of a call. An error of the tool is one of these too: the model
// is told, and goes on.
type result struct {
	content []json.RawMessage
	isError bool
}

func done(text string) result {
	if text == "" {
		text = "(nothing)"
	}
	return result{content: []json.RawMessage{textBlock(strings.ToValidUTF8(text, string(utf8.RuneError)))}}
}

// wrong is a result that tells what went wrong.
func wrong(text string) result {
	r := done(text)
	r.isError = true
	return r
}

func failed(format string, args ...any) result { return wrong(fmt.Sprintf(format, args...)) }

// raw is the tool as the API gets it. Eager: its input comes as it is
// written and not in one piece at the end.
func (x *tool) raw(isEager bool) json.RawMessage {
	raw, _ := jsonOf(struct {
		Name   string          `json:"name"`
		About  string          `json:"description"`
		Schema json.RawMessage `json:"input_schema"`
		Eager  bool            `json:"eager_input_streaming,omitempty"`
	}{x.name, x.about, x.schema, isEager})
	return raw
}

// check compares an input with the schema. The API does not do it.
func (x *tool) check(input json.RawMessage) error {
	var schema jsonschema.Schema
	if err := json.Unmarshal(x.schema, &schema); err != nil {
		return nil // a server's own dialect: the server checks
	}
	resolved, err := schema.Resolve(nil)
	if err != nil {
		return nil
	}
	var value any
	if err := json.Unmarshal(input, &value); err != nil {
		return err
	}
	return resolved.Validate(value)
}

// toolbox is what there is now. The order is always the same: the first
// words of every question are the tools, and the cache wants them alike.
func (a *agent) toolbox() []*tool {
	var all []*tool
	if a.bench != nil {
		all = append(all, a.bench.tools...)
	}
	all = append(all, fileTools...)
	if a.set.hasCommands() {
		all = append(all, commandTools...)
	}
	return append(all, a.servers.tools()...)
}

// decode reads the input of a call that fits its schema.
func decode(c call, to any) error {
	in := json.NewDecoder(bytes.NewReader(c.input))
	return in.Decode(to)
}

// show runs a tool that the page shows as a call, with what comes of it.
func (t *turn) show(server, name string, input json.RawMessage, work func() (result, string)) (result, error) {
	id := t.a.nextID("tool")
	t.setStatus("")
	var short bytes.Buffer
	if json.Compact(&short, input) != nil || short.String() == "{}" {
		short.Reset()
	}
	t.a.tell(protocol.ToolCallBegin{CallID: id, Server: server, Tool: name, Arguments: short.String()})
	began := time.Now()
	r, text := work()
	t.a.tell(protocol.ToolCallEnd{CallID: id, Result: cutText(text, 16_000), IsError: r.isError, DurationMs: time.Since(began).Milliseconds()})
	return r, nil
}

// cutText takes the middle out of a long text.
func cutText(text string, most int) string {
	if len(text) <= most {
		return text
	}
	head, tail := text[:most/2], text[len(text)-most/2:]
	return strings.ToValidUTF8(head, "") + fmt.Sprintf("\n… %d characters left out …\n", len(text)-most) + strings.ToValidUTF8(tail, "")
}
