package main

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"slices"
	"time"

	"agenttui/protocol"
)

// Which model answers, and how long it thinks.

// greet asks the server for its models before the page gets the conversation:
// so it can show which one answers, and the person hears before they write
// anything if there is none. A slow server is not waited for: what it says
// later is good for the first question.
func (a *agent) greet() error {
	looked := make(chan error, 1)
	go func() { looked <- a.brain.look(context.Background(), 15*time.Second) }()
	select {
	case err := <-looked:
		if err == nil {
			err = a.settle(context.Background())
		}
		if hasNoList(err) && a.set.Model != "" {
			return nil
		}
		return err
	case <-time.After(2 * time.Second):
		return nil
	}
}

// settle gives the conversation a model if it has none, or one that is no
// longer there: the one of the settings, else the first one of the server.
func (a *agent) settle(ctx context.Context) error {
	now := a.choice().Model
	list := a.brain.list()
	if now != "" && (now == a.set.Model || len(list) == 0 || slices.Contains(list, now)) {
		return nil
	}
	next := choiceLine{Model: a.set.Model, Effort: a.set.Effort}
	if next.Model == "" {
		first, err := a.brain.first(ctx)
		if err != nil {
			return err
		}
		next.Model = first
	}
	a.keep(talkLine{Choice: &next})
	if now != "" {
		a.keep(talkLine{Events: protocol.EventList{protocol.BackgroundEvent{Message: "The model " + now + " is not there any more: " + next.Model + " goes on with this conversation."}}})
	}
	return nil
}

// settle does the same in a turn, when the page has the conversation already.
func (t *turn) settle() error {
	a := t.a
	before := a.choice().Model
	if err := a.settle(t.ctx); err != nil {
		return err
	}
	if now := a.choice(); now.Model != before {
		a.say(protocol.SessionUpdated{Model: now.Model, ReasoningEffort: now.Effort})
	}
	return nil
}

func (a *agent) choice() choiceLine {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.talk.choice
}

// takeModel is /model with the name of one.
func (a *agent) takeModel(name string) {
	now, list := a.choice(), a.brain.list()
	if len(list) > 0 && !slices.Contains(list, name) {
		a.say(protocol.Error{Message: "The server has no model " + name + ". “/model” lists those that it has."})
		return
	}
	if name != now.Model {
		a.take(choiceLine{Model: name, Effort: now.Effort})
	}
}

// take makes this model, or this effort, the one of the conversation.
func (a *agent) take(next choiceLine) {
	a.keep(talkLine{Choice: &next})
	a.say(protocol.SessionUpdated{Model: next.Model, ReasoningEffort: next.Effort})
}

// chooseModel is /model.
func (a *agent) chooseModel() {
	now := a.choice()
	err := a.brain.look(context.Background(), 15*time.Second)
	list := a.brain.list()
	if hasNoList(err) {
		err, list = errNoModels, nil
		if now.Model != "" { // there is still the effort to choose
			err, list = nil, []string{now.Model}
		}
	}
	if err != nil {
		a.say(protocol.Error{Message: inWords(err)})
		return
	}
	var items []protocol.SelectionItem
	for _, name := range list {
		items = append(items, protocol.SelectionItem{Name: name, Current: name == now.Model})
	}
	i := a.choose("Choose a model", "It holds for this conversation. The setting “Agent: Model” holds for new ones.", items)
	if i < 0 {
		return
	}
	items = nil
	for _, level := range efforts {
		items = append(items, protocol.SelectionItem{Name: level, Description: effortAbout[level], Current: level == now.Effort})
	}
	j := a.choose("Choose the effort", "How long the model thinks before it answers. Not every model knows all of these.", items)
	if j < 0 {
		return
	}
	a.take(choiceLine{Model: list[i], Effort: efforts[j]})
}

var effortAbout = map[string]string{
	asServer:  "What the server takes when nobody says anything",
	"none":    "No thinking first, for models that can do without",
	"minimal": "Hardly any",
	"low":     "Quick answers to simple questions",
	"medium":  "For most work",
	"high":    "For harder questions",
	"xhigh":   "Slow and thorough",
	"max":     "As long as it takes",
}

// tellModels is `circuit-agent models`: the plugin asks with it whether a
// server is there, and what it has.
func tellModels(set settings, out io.Writer) error {
	b := newBrain(set)
	var said struct {
		Address  string   `json:"address"`
		Models   []string `json:"models"`
		Error    string   `json:"error,omitempty"`
		WantsKey bool     `json:"wantsKey,omitempty"`
	}
	err := b.look(context.Background(), 15*time.Second)
	if errors.Is(err, context.DeadlineExceeded) {
		err = errors.New("the server does not answer within 15 s")
	}
	if err != nil {
		said.Error, said.WantsKey = inWords(err), wantsKey(err)
	}
	said.Address, said.Models = b.base, append([]string{}, b.list()...)
	return json.NewEncoder(out).Encode(said)
}
