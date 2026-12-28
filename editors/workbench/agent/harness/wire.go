package main

import (
	"encoding/json"
	"strings"
)

// A question as the server gets it. The conversation is kept in blocks (see
// talk.go), and here they become the messages of "chat completions". The same
// blocks always become the same messages: the server's cache lives on that.

type request struct {
	Model    string         `json:"model"`
	Messages []message      `json:"messages"`
	Tools    []offer        `json:"tools,omitempty"`
	Choice   string         `json:"tool_choice,omitempty"`
	Effort   string         `json:"reasoning_effort,omitempty"`
	Stream   bool           `json:"stream"`
	Options  *streamOptions `json:"stream_options,omitempty"`
}

type streamOptions struct {
	Usage bool `json:"include_usage"`
}

type message struct {
	Role    string `json:"role"`
	Content any    `json:"content"` // a text, a list of pieces, or nothing
	// What the model thought before this answer, under the name that the server has for it
	Reasoning        string  `json:"reasoning,omitempty"`
	ReasoningContent string  `json:"reasoning_content,omitempty"`
	Calls            []asked `json:"tool_calls,omitempty"`
	CallID           string  `json:"tool_call_id,omitempty"`
}

// A piece of a message that has pictures.
type piece struct {
	Type    string   `json:"type"`
	Text    string   `json:"text,omitempty"`
	Picture *picture `json:"image_url,omitempty"`
}

type picture struct {
	URL string `json:"url"`
}

// A tool that the model is offered.
type offer struct {
	Type     string `json:"type"`
	Function struct {
		Name       string          `json:"name"`
		About      string          `json:"description"`
		Parameters json.RawMessage `json:"parameters"`
	} `json:"function"`
}

// A tool that the model has asked for.
type asked struct {
	ID       string `json:"id"`
	Type     string `json:"type"`
	Function struct {
		Name  string `json:"name"`
		Input string `json:"arguments"`
	} `json:"function"`
}

// A block of the conversation, whatever kind it is.
type block struct {
	Type     string
	Text     string
	Thinking string
	As       string // the name under which the server sent these thoughts
	ID, Name string
	Input    json.RawMessage
	CallID   string `json:"tool_use_id"`
	Content  []block
	IsError  bool `json:"is_error"`
	Source   struct {
		Kind string `json:"media_type"`
		Data string
	}
}

// Thoughts that came in the text itself, between "<think>" and "</think>".
const inText = "content"

func requestOf(q question, can traits) request {
	r := request{Model: q.model, Effort: q.effort, Stream: true}
	if q.isQuick {
		r.Effort = quickest[can.quick]
	}
	if r.Effort == asServer {
		r.Effort = ""
	}
	if !can.noUsage {
		r.Options = &streamOptions{Usage: true}
	}
	for _, raw := range q.tools {
		r.Tools = append(r.Tools, offerOf(raw))
	}
	if q.noTools && len(q.tools) > 0 && !can.noChoice {
		r.Choice = "none"
	}
	if q.system != "" {
		r.Messages = append(r.Messages, message{Role: "system", Content: q.system})
	}
	for _, one := range q.messages {
		if one.Role == "assistant" {
			r.Messages = append(r.Messages, answered(one, can)...)
		} else {
			r.Messages = append(r.Messages, heard(one, can)...)
		}
	}
	return r
}

func offerOf(raw json.RawMessage) offer {
	var x struct {
		Name, Description string
		Schema            json.RawMessage `json:"input_schema"`
	}
	_ = json.Unmarshal(raw, &x)
	o := offer{Type: "function"}
	o.Function.Name, o.Function.About, o.Function.Parameters = x.Name, x.Description, x.Schema
	return o
}

func blocksOf(one item) []block {
	out := make([]block, len(one.Blocks))
	for i, raw := range one.Blocks {
		_ = json.Unmarshal(raw, &out[i])
	}
	return out
}

// answered is an earlier answer. The model gets back what it thought before
// it, as the server sent it: many models need that while they work with tools,
// and what is of no use any more their server leaves out itself.
func answered(one item, can traits) []message {
	m := message{Role: "assistant"}
	var said []string
	thoughts := "" // in the text
	for _, b := range blocksOf(one) {
		switch b.Type {
		case "text":
			said = append(said, b.Text)
		case "tool_use":
			c := asked{ID: b.ID, Type: "function"}
			c.Function.Name, c.Function.Input = b.Name, string(b.Input)
			m.Calls = append(m.Calls, c)
		case "thinking":
			switch {
			case can.noThoughts:
			case b.As == inText:
				thoughts += b.Thinking
			case b.As == "reasoning":
				m.Reasoning += b.Thinking
			case b.As == "reasoning_content": // (and none that came by another API)
				m.ReasoningContent += b.Thinking
			}
		}
	}
	if text := thoughts + strings.Join(said, "\n\n"); text != "" {
		m.Content = text
	}
	if m.Content == nil && len(m.Calls) == 0 {
		return nil
	}
	if can.allThoughts && m.ReasoningContent == "" {
		m.ReasoningContent, m.Reasoning = m.Reasoning, ""
		if m.ReasoningContent == "" {
			m.ReasoningContent = " " // (nothing at all would not do)
		}
	}
	return []message{m}
}

// heard is what the model gets from here: the results of its calls, each a
// message of its own, and after them what the person says. A result can only
// be a text, so its pictures come after the results, too.
func heard(one item, can traits) []message {
	var out []message
	var said []piece
	hasPictures := false
	show := func(b block) {
		if can.noPictures {
			said = append(said, piece{Type: "text", Text: "(Here is a picture, but you cannot see pictures.)"})
			return
		}
		hasPictures = true
		said = append(said, piece{Type: "image_url", Picture: &picture{URL: "data:" + b.Source.Kind + ";base64," + b.Source.Data}})
	}
	for _, b := range blocksOf(one) {
		switch b.Type {
		case "text":
			said = append(said, piece{Type: "text", Text: b.Text})
		case "image":
			show(b)
		case "tool_result":
			var texts []string
			for _, c := range b.Content {
				if c.Type != "image" {
					texts = append(texts, c.Text)
					continue
				}
				texts = append(texts, "(a picture: it comes after the results)")
				said = append(said, piece{Type: "text", Text: "The picture that the call " + b.CallID + " returned:"})
				show(c)
			}
			text := strings.Join(texts, "\n")
			if b.IsError {
				text = "Error: " + text
			}
			out = append(out, message{Role: "tool", CallID: b.CallID, Content: text})
		}
	}
	switch {
	case hasPictures:
		out = append(out, message{Role: "user", Content: said})
	case len(said) > 0:
		var texts []string
		for _, one := range said {
			texts = append(texts, one.Text)
		}
		out = append(out, message{Role: "user", Content: strings.Join(texts, "\n\n")})
	}
	return out
}
