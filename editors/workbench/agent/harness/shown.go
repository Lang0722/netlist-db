package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"strings"
	"unicode"

	"github.com/modelcontextprotocol/go-sdk/mcp"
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

// keysOf writes what is typed into a program with the names of the keys.
func keysOf(text string) string {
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
	return strings.TrimSuffix(out.String(), "\n")
}

// The page has room for so much of a question. Of a longer one it would leave
// out the beginning, without a word.
const (
	mostRows  = 10
	mostTyped = 700
)

// inputOf writes the input of a call, a line for each value, in its order, and
// says what is not there.
func inputOf(x *mcp.Tool, input json.RawMessage) string {
	var schema struct {
		Properties map[string]struct{ Title string }
	}
	if raw, err := json.Marshal(x.InputSchema); err == nil {
		_ = json.Unmarshal(raw, &schema)
	}
	in := json.NewDecoder(bytes.NewReader(input))
	if start, err := in.Token(); err != nil || start != json.Delim('{') {
		return ""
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
			if strings.ContainsFunc(value, unicode.IsControl) { // (of several lines: in one, with \n)
				clean, _ := jsonOf(value)
				value = string(clean)
			}
		}
		names, values = append(names, short(key, 40)), append(values, value)
	}
	var lines []string
	for i, value := range values {
		if i == mostRows {
			lines = append(lines, short(fmt.Sprintf("(%d more, which are not shown: %s", len(names)-i, strings.Join(names[i:], ", ")), 200)+")")
			break
		}
		lines = append(lines, names[i]+": "+short(value, max(mostTyped/len(values), 60)))
	}
	return strings.Join(lines, "\n")
}

// short is the beginning of a text, with a word about how long it is.
func short(text string, most int) string {
	letters := []rune(text)
	if len(letters) <= most {
		return text
	}
	return fmt.Sprintf("%s … (%d characters)", string(letters[:most]), len(letters))
}
