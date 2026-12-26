package main

import (
	"bufio"
	"context"
	"encoding/json"
	"io"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/anthropics/anthropic-sdk-go/v2"
)

// Completion: what belongs at the cursor? A question and its answer are a
// line each, and many can be on their way:
//
//	{"id":1,"before":"…","after":"…","facts":"…","cells":{"inv":4}}  →  {"id":1,"text":"…"}
//	{"id":1,"cancel":true}
//
// "cells" says how many ports each cell has: an instance that does not fit is
// not shown.

type spot struct {
	ID     int
	Before string // the text of the file up to the cursor, or the last part of it
	After  string
	Facts  string // of the circuit: ports of cells, models, nets
	Cells  map[string]int
	Cancel bool
}

type filled struct {
	ID    int    `json:"id"`
	Text  string `json:"text"`
	Error string `json:"error,omitempty"`
}

func complete(set settings, in io.Reader, out io.Writer) error {
	b := newBrain(set)
	var mu sync.Mutex
	running := map[int]context.CancelFunc{}
	var all sync.WaitGroup
	send := func(f filled) {
		raw, _ := json.Marshal(f)
		mu.Lock()
		defer mu.Unlock()
		_, _ = out.Write(append(raw, '\n'))
	}
	defer all.Wait()
	defer func() {
		mu.Lock()
		defer mu.Unlock()
		for _, stop := range running {
			stop()
		}
	}()
	lines := bufio.NewReaderSize(in, 1<<16)
	for {
		raw, err := lines.ReadBytes('\n')
		var s spot
		if json.Unmarshal(raw, &s) == nil {
			mu.Lock()
			if stop := running[s.ID]; stop != nil {
				stop()
			}
			if !s.Cancel {
				ctx, stop := context.WithCancel(context.Background())
				running[s.ID] = stop
				all.Go(func() {
					defer stop()
					text, err := b.fill(ctx, set, s)
					mu.Lock()
					delete(running, s.ID)
					mu.Unlock()
					switch {
					case ctx.Err() != nil:
						send(filled{ID: s.ID})
					case err != nil:
						send(filled{ID: s.ID, Error: inWords(err)})
					default:
						send(filled{ID: s.ID, Text: text})
					}
				})
			}
			mu.Unlock()
		}
		if err == io.EOF {
			return nil
		}
		if err != nil {
			return err
		}
	}
}

var inserted = regexp.MustCompile(`(?s)<insert>(.*?)</insert>`)

// fill asks for the text at the cursor. If an instance in it does not fit its
// cell the model hears of it and gets one more try.
func (b *brain) fill(ctx context.Context, set settings, s spot) (string, error) {
	message := func(role, text string) json.RawMessage {
		raw, _ := jsonOf(map[string]any{"role": role, "content": []json.RawMessage{textBlock(text)}})
		return raw
	}
	question := question{model: set.Model, effort: "low", system: completePrompt, output: 16_000, patience: 5 * time.Second, messages: []json.RawMessage{
		message("user", "<facts>\n"+s.Facts+"\n</facts>\n\n<before>"+s.Before+"</before>\n<after>"+s.After+"</after>"),
	}}
	for try := 0; ; try++ {
		a, err := b.ask(ctx, question, blind{})
		if err != nil {
			return "", err
		}
		found := inserted.FindStringSubmatch(a.text)
		if a.stop != anthropic.BetaStopReasonEndTurn || found == nil {
			return "", nil
		}
		text := trimAfter(found[1], s.After)
		wrong := misfits(s, text)
		if wrong == "" {
			return text, nil
		}
		if try == 1 {
			return "", nil
		}
		said, err := jsonOf(map[string]any{"role": "assistant", "content": a.blocks})
		if err != nil {
			return "", err
		}
		question.messages = append(question.messages, said, message("user", wrong+" Write the text at the cursor again."))
	}
}

// trimAfter drops the end of the text if it stands after the cursor already.
func trimAfter(text, after string) string {
	text = strings.TrimRight(text, " \t")
	if rest, _, _ := strings.Cut(after, "\n"); strings.TrimSpace(rest) != "" {
		return strings.TrimSuffix(text, strings.TrimRight(rest, "\r"))
	}
	if next := strings.TrimLeft(after, "\r\n"); next != after { // the cursor is at the end of a line
		line, _, _ := strings.Cut(next, "\n")
		if line = strings.TrimSpace(line); line != "" {
			head, last := text, ""
			if i := strings.LastIndexByte(strings.TrimRight(text, "\r\n"), '\n'); i >= 0 {
				head, last = text[:i], text[i+1:]
			}
			if head != text && strings.EqualFold(strings.TrimSpace(last), line) {
				return head
			}
		}
		return strings.TrimRight(text, "\r\n")
	}
	return text
}

// misfits looks at the instances that the text finishes: has each as many
// nets as its cell has ports? Empty: all do, or the cell is not known.
func misfits(s spot, text string) string {
	start := strings.LastIndexByte(s.Before, '\n') + 1
	for start > 0 && strings.HasPrefix(strings.TrimLeft(s.Before[start:], " \t"), "+") {
		start = strings.LastIndexByte(s.Before[:start-1], '\n') + 1
	}
	whole := s.Before[start:] + text
	if rest, _, _ := strings.Cut(s.After, "\n"); strings.TrimSpace(rest) != "" {
		whole += rest
	}
	for _, line := range cards(whole) {
		words := strings.Fields(line)
		if len(words) < 2 || !strings.EqualFold(words[0][:1], "x") {
			continue
		}
		for i, word := range words { // parameters come after the cell: "w = 1u", "w=1u"
			if at := strings.IndexByte(word, '='); at == 0 {
				words = words[:max(i-1, 1)]
				break
			} else if at > 0 {
				words = words[:i]
				break
			}
		}
		cell := strings.ToLower(words[len(words)-1])
		ports, isKnown := s.Cells[cell]
		if nets := len(words) - 2; isKnown && nets != ports {
			return "The line `" + line + "` does not fit: " + cell + " has " + count(ports, "port") + " and the line has " + count(nets, "net") + "."
		}
	}
	return ""
}

// cards joins the lines that belong together and leaves the comments out.
func cards(text string) []string {
	var out []string
	for _, line := range strings.Split(text, "\n") {
		if i := strings.IndexByte(line, '$'); i == 0 || (i > 0 && (line[i-1] == ' ' || line[i-1] == '\t')) {
			line = line[:i]
		}
		line = strings.TrimSpace(line)
		switch {
		case line == "" || line[0] == '*':
		case line[0] == '+' && len(out) > 0:
			out[len(out)-1] += " " + strings.TrimSpace(line[1:])
		case line[0] != '+':
			out = append(out, line)
		}
	}
	return out
}

func count(n int, what string) string {
	if n == 1 {
		return "1 " + what
	}
	return strconv.Itoa(n) + " " + what + "s"
}
