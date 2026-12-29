package main

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"os/exec"
	"strings"
	"sync"
	"syscall"
	"time"
	"unicode/utf8"

	"agenttui/protocol"
)

// The commands that the person types after "!".

// shell runs a command that the person typed after "!". The model hears of it
// with their next message.
func (a *agent) shell(command string) {
	if a.begin(func(t *turn) error {
		t.remark(a.typed(t.ctx, a.voice(), command))
		return nil
	}) {
		return
	}
	ctx, stop := context.WithCancel(context.Background()) // it can last longer than the turn
	id, v := a.nextID("typed"), a.voice()
	a.mu.Lock()
	a.stops[id] = stop
	a.mu.Unlock()
	go func() {
		defer stop()
		remark := a.typed(ctx, v, command)
		a.mu.Lock()
		defer a.mu.Unlock()
		delete(a.stops, id)
		if a.talk == v.talk {
			a.queue = append(a.queue, prompt{remark: remark})
		}
	}()
}

func (a *agent) typed(ctx context.Context, v voice, command string) string {
	a.mu.Lock()
	folder := v.talk.choice.Cwd
	a.mu.Unlock()
	id, line := a.nextID("shell"), []string{"bash", "-c", command}
	v.tell(protocol.ExecCommandBegin{CallID: id, Command: line, Cwd: folder, Source: protocol.SourceUserShell})
	began := time.Now()
	cmd := exec.Command(line[0], line[1:]...)
	cmd.Dir, cmd.Env = folder, cleanEnv()
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true} // away from the keys of the page
	cmd.WaitDelay = time.Second
	out := &pieces{say: func(text string) {
		v.say(protocol.ExecCommandOutputDelta{CallID: id, Stream: "stdout", Chunk: text})
	}}
	cmd.Stdout, cmd.Stderr = out, out
	code := 0
	err := cmd.Start()
	if err == nil {
		kill := func() { _ = syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL) }
		stop := context.AfterFunc(ctx, kill)
		err = cmd.Wait()
		stop()
		kill() // what it left running in the background
	}
	output := cutText(out.String(), 64_000)
	var exit *exec.ExitError
	switch {
	case ctx.Err() != nil:
		code, output = -1, "command aborted by user"
	case errors.As(err, &exit):
		code = exit.ExitCode()
	case err != nil && !errors.Is(err, exec.ErrWaitDelay):
		code, output = 127, output+err.Error()
	}
	took := time.Since(began)
	v.tell(protocol.ExecCommandEnd{CallID: id, Command: line, ExitCode: code, AggregatedOutput: output, DurationMs: took.Milliseconds(), Source: protocol.SourceUserShell})
	return fmt.Sprintf("<user_shell_command>\n<command>\n%s\n</command>\n<result>\nExit code: %d\nDuration: %.1f seconds\nOutput:\n%s\n</result>\n</user_shell_command>", command, code, took.Seconds(), cutText(output, 32_000))
}

func (a *agent) stopShells() {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, stop := range a.stops {
		stop()
	}
}

// pieces takes the output of a command: it passes it on as it comes, in whole
// characters, and keeps its beginning and its end.
type pieces struct {
	say func(string)

	mu         sync.Mutex
	rest       []byte // the beginning of a character
	head, tail bytes.Buffer
}

const mostKept = 128 << 10

func (p *pieces) Write(data []byte) (int, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	text := append(p.rest, data...)
	end := len(text)
	for back := 1; back < utf8.UTFMax && back <= len(text); back++ {
		if c := text[len(text)-back]; utf8.RuneStart(c) {
			if !utf8.FullRune(text[len(text)-back:]) {
				end = len(text) - back
			}
			break
		}
	}
	p.rest = bytes.Clone(text[end:])
	if text = bytes.ToValidUTF8(text[:end], []byte("\uFFFD")); len(text) == 0 {
		return len(data), nil
	}
	p.say(string(text))
	if room := mostKept - p.head.Len(); room > 0 {
		n := min(room, len(text))
		p.head.Write(text[:n])
		text = text[n:]
	}
	p.tail.Write(text)
	if over := p.tail.Len() - 2*mostKept; over > 0 {
		p.tail.Next(over + mostKept)
	}
	return len(data), nil
}

func (p *pieces) String() string {
	p.mu.Lock()
	defer p.mu.Unlock()
	return strings.ToValidUTF8(p.head.String()+p.tail.String(), "")
}
