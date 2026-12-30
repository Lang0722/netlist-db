package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"strings"
	"unicode"

	"github.com/modelcontextprotocol/go-sdk/mcp"

	"agenttui/protocol"
)

// What the person says yes to has to be what is done then. The page leaves out
// of a text what a terminal would obey, and all that such an order hides. So
// what a question is about goes through here first.

// isUnseen tells whether a character is not seen, or moves others: a terminal's
// orders, blanks without a width, the marks that turn a line around.
func isUnseen(c rune) bool {
	return c != '\n' && c != '\t' && (unicode.IsControl(c) || unicode.In(c, unicode.Cf, unicode.Zl, unicode.Zp))
}

// visible writes the numbers of such characters in their place.
func visible(text string) string {
	if strings.IndexFunc(text, isUnseen) < 0 {
		return text
	}
	var out strings.Builder
	for i, c := range text {
		if isUnseen(c) && !strings.HasPrefix(text[i:], "\r\n") { // (these end the lines of some files)
			fmt.Fprintf(&out, "<U+%04X>", c)
		} else {
			out.WriteRune(c)
		}
	}
	return out.String()
}

// shownOf is a change of a file as the person sees it.
func shownOf(what protocol.FileChange) protocol.FileChange {
	what.Content, what.UnifiedDiff = visible(what.Content), visible(what.UnifiedDiff)
	return what
}

// A proposal is the question about such a change. The page shows it. The plugin
// has the change in its drawing and beside the text, so it needs the very one:
// that comes with it if it is not what the person sees.
type proposal struct {
	protocol.ApplyPatchApprovalRequest
	Exact map[string]protocol.FileChange `json:"exact,omitempty"`
}

func proposalOf(id, path, reason string, what protocol.FileChange) proposal {
	shown := shownOf(what)
	p := proposal{ApplyPatchApprovalRequest: protocol.ApplyPatchApprovalRequest{CallID: id, Changes: map[string]protocol.FileChange{path: shown}, Reason: reason}}
	if shown != what {
		p.Exact = map[string]protocol.FileChange{path: what}
	}
	return p
}

// keysOf writes what is typed into a program with the names of the keys, in
// lines as the program gets them.
func keysOf(text string) []string {
	var out strings.Builder
	for _, c := range text {
		switch {
		case c == '\n' || c == '\r':
			out.WriteString("<Enter>\n")
		case c == '\t':
			out.WriteString("<Tab>")
		case c == 0x1b:
			out.WriteString("<Esc>")
		case c < ' ':
			fmt.Fprintf(&out, "<Ctrl+%c>", c+'@')
		default:
			out.WriteRune(c)
		}
	}
	return strings.Split(visible(strings.TrimSuffix(out.String(), "\n")), "\n")
}

// The page has room for so much of a question, as it is shown. Of a longer one
// it leaves out the beginning, without a word, and of any if its window is low.
// So what is asked comes last, and tells the number of the lines above it. They
// are counted, too: then the person sees that some are missing.
const (
	mostRows  = 10
	mostTyped = 700
)

func counted(lines []string) []string {
	if len(lines) > 1 {
		for i, line := range lines {
			lines[i] = fmt.Sprintf("%d) %s", i+1, line)
		}
	}
	return lines
}

// inputOf writes the input of a call, a line for each value, in its order, and
// says what is not there. `count`: of the values.
func inputOf(x *mcp.Tool, input json.RawMessage) (lines []string, count int) {
	var schema struct {
		Properties map[string]struct{ Title string }
	}
	if raw, err := json.Marshal(x.InputSchema); err == nil {
		_ = json.Unmarshal(raw, &schema)
	}
	in := json.NewDecoder(bytes.NewReader(input))
	if start, err := in.Token(); err != nil || start != json.Delim('{') {
		return nil, 0
	}
	inOneLine := func(text string) string {
		if strings.ContainsFunc(text, unicode.IsControl) { // (of several lines: with \n)
			clean, _ := jsonOf(text)
			text = string(clean)
		}
		return visible(text)
	}
	var names, values []string
	for in.More() {
		name, err := in.Token()
		var raw json.RawMessage
		if err != nil || in.Decode(&raw) != nil {
			break
		}
		key, _ := name.(string)
		if title := schema.Properties[key].Title; title != "" {
			key = title
		}
		var flat bytes.Buffer
		_ = json.Compact(&flat, raw)
		value := flat.String()
		if raw[0] == '"' {
			_ = json.Unmarshal(raw, &value)
		}
		names, values = append(names, short(inOneLine(key), 40)), append(values, inOneLine(value))
	}
	for i, value := range values[:min(len(values), mostRows)] {
		lines = append(lines, names[i]+": "+short(value, max(mostTyped/len(values), 60)))
	}
	lines = counted(lines)
	if more := names[len(lines):]; len(more) > 0 {
		lines = append(lines, short(fmt.Sprintf("(%d more, which are not shown: %s", len(more), strings.Join(more, ", ")), 200)+")")
	}
	return lines, len(values)
}

// short is the beginning of a text, with a word about how long it is.
func short(text string, most int) string {
	letters := []rune(text)
	if len(letters) <= most {
		return text
	}
	return fmt.Sprintf("%s … (%d characters)", string(letters[:most]), len(letters))
}
