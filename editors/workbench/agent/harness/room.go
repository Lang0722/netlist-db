package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"slices"
	"strings"

	"agenttui/protocol"
)

// A conversation has to fit into the window of its model. When it gets too
// long, the model sums it up and goes on with the summary in its place. The
// page keeps everything.

// ask puts the conversation as it is now to the model, and makes room first if
// there is not enough.
func (t *turn) ask() (*answer, error) {
	a := t.a
	if t.hasOld && !t.isCramped && a.isFull() {
		if err := t.makeRoom(false); t.ctx.Err() != nil {
			return nil, err
		} else if err != nil {
			t.isCramped = true // it may fit all the same
		}
	}
	for {
		if news := a.commands().news(); news != "" { // (after a summary all of them are news)
			t.remark(news)
		}
		answer, err := a.brain.ask(t.ctx, a.question(), t)
		if !isTooLong(err) || !t.hasOld {
			return answer, err
		}
		if err := t.makeRoom(true); err != nil {
			return nil, err
		}
	}
}

func (a *agent) question() question {
	a.mu.Lock()
	defer a.mu.Unlock()
	return question{model: a.talk.choice.Model, effort: a.talk.choice.Effort, system: a.talk.head.System, tools: a.talk.head.Tools, messages: a.talk.messages()}
}

// isFull tells whether there may be too little room for the next answer.
func (a *agent) isFull() bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	window := a.brain.window(a.talk.choice.Model)
	return window > 0 && a.talk.size() > window*8/10
}

// size is about how many tokens the next question has: those that the server
// has counted, and a third of the characters that came since.
func (t *talk) size() int64 {
	n := t.tokens.TotalTokens
	if n == 0 && t.head != nil {
		n = int64(len(t.head.System)) / 3
		for _, raw := range t.head.Tools {
			n += int64(len(raw)) / 3
		}
	}
	for _, one := range t.items[t.counted:] {
		for _, b := range blocksOf(one) {
			n += b.size()
		}
	}
	return n
}

func (b block) size() int64 {
	n := int64(len(b.Text)+len(b.Thinking)+len(b.Input)) / 3
	if b.Type == "image" {
		n += 1500
	}
	for _, c := range b.Content {
		n += c.size()
	}
	return n
}

// makeRoom sums the conversation up in the middle of a turn. What the person
// has said in this turn comes again after the summary, word by word.
func (t *turn) makeRoom(isRefused bool) error {
	t.setStatus("The conversation has got long: summing it up")
	if err := t.sumUp(isRefused); err != nil {
		return err
	}
	t.a.tell(protocol.BackgroundEvent{Message: "The older part of this conversation is summed up now, to make room."})
	blocks := append(t.surroundings(), t.words...)
	if t.hasAnswered {
		blocks = append(blocks, textBlock("<note>You have begun to work on this already. The summary says how far you are: go on from there.</note>"))
	}
	t.a.keep(talkLine{Item: &item{Role: "user", Blocks: blocks}})
	return nil
}

// shorten is /compact.
func (t *turn) shorten() error {
	a := t.a
	a.mu.Lock()
	isEmpty := len(a.talk.items) == 0
	a.mu.Unlock()
	if isEmpty {
		a.say(protocol.BackgroundEvent{Message: "There is nothing to sum up yet."})
		return nil
	}
	if err := t.settle(); err != nil {
		return err
	}
	t.setStatus("Summing up the conversation")
	if err := t.sumUp(false); err != nil {
		return err
	}
	a.tell(protocol.BackgroundEvent{Message: "The model goes on with a summary of the conversation."})
	return nil
}

// sumUp lets the model write a summary and puts it in the place of the
// conversation. isRefused: the conversation as it is does not fit any more.
func (t *turn) sumUp(isRefused bool) error {
	a := t.a
	q := a.question()
	q.noTools = true
	prompt := textBlock(shortenPrompt)
	var said *answer
	var err error
	isGood := func() bool {
		return err == nil && said != nil && said.end == isWhole && strings.TrimSpace(said.text) != ""
	}
	if !isRefused {
		q.messages = joined(append(q.messages, item{Role: "user", Blocks: []json.RawMessage{prompt}}))
		said, err = a.brain.ask(t.ctx, q, blind{})
	}
	if !isGood() && (err == nil || isTooLong(err)) { // as a text, which can be cut until it fits
		a.mu.Lock()
		items := slices.Clone(a.talk.items)
		a.mu.Unlock()
		most := int(a.brain.window(q.model)) * 2
		if most == 0 {
			most = 400_000
		}
		q.system, q.tools = "", nil
		for ; most >= 5000 && !isGood() && (err == nil || isTooLong(err)); most /= 2 {
			text := textBlock("<conversation>\n" + transcript(items, most) + "\n</conversation>")
			q.messages = []item{{Role: "user", Blocks: []json.RawMessage{text, prompt}}}
			said, err = a.brain.ask(t.ctx, q, blind{})
		}
	}
	if err != nil {
		return err
	}
	if !isGood() {
		return errors.New("the conversation could not be summed up; it stays as it is")
	}
	a.commands().forget()
	summary := textBlock("<summary>\nThe conversation so far, summed up by you:\n\n" + strings.TrimSpace(said.text) + "\n</summary>")
	a.keep(talkLine{Compact: true}, talkLine{Item: &item{Role: "user", Blocks: []json.RawMessage{summary}}})
	t.hasOld = false
	a.mu.Lock()
	size := a.talk.size()
	a.mu.Unlock()
	a.tell(protocol.TokenCount{InputTokens: size, TotalTokens: size, ContextWindow: a.brain.window(q.model)})
	return nil
}

// transcript is the conversation as a text of so many characters at most. What
// the tools returned is cut first.
func transcript(items []item, most int) string {
	text := ""
	for _, each := range []int{4000, 1000, 250} {
		var out strings.Builder
		for _, one := range items {
			who := "User"
			if one.Role == "assistant" {
				who = "Assistant"
			}
			for _, b := range blocksOf(one) {
				switch b.Type {
				case "text":
					fmt.Fprintf(&out, "%s: %s\n\n", who, b.Text)
				case "tool_use":
					fmt.Fprintf(&out, "Assistant calls %s: %s\n\n", b.Name, cutText(string(b.Input), each))
				case "tool_result":
					for _, c := range b.Content {
						fmt.Fprintf(&out, "Result: %s\n\n", cutText(c.Text, each))
					}
				}
			}
		}
		if text = out.String(); len(text) <= most {
			return text
		}
	}
	return cutText(text, most)
}
