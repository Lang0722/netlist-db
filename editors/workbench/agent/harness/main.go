// Command circuit-agent is the native part of the Circuit Agent plugin: the
// agent loop, and the small tools that join it to its page and its workbench.
//
//	circuit-agent serve [SETTINGS.json]     the agent loop. agenttui's protocol on stdin and stdout
//	circuit-agent complete [SETTINGS.json]  completes netlists: a question per line, an answer per line
//	circuit-agent models                    the models that the server has, as JSON
//	circuit-agent mcp [SOCKET]              gives the tools of the workbench to another agent (MCP on stdio)
//	circuit-agent relay SOCKET              joins stdin and stdout to a socket
//	circuit-agent pty COMMAND [ARGUMENT...] runs a command in a terminal of its own
//
// The first three find the model with OPENAI_BASE_URL and OPENAI_API_KEY.
package main

import (
	"errors"
	"fmt"
	"os"
)

const version = "0.1.0"

const usage = `usage: circuit-agent serve [SETTINGS.json]
       circuit-agent complete [SETTINGS.json]
       circuit-agent models
       circuit-agent mcp [SOCKET]
       circuit-agent relay SOCKET
       circuit-agent pty COMMAND [ARGUMENT...]`

func main() {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, "circuit-agent:", err)
		os.Exit(1)
	}
}

func run(args []string) error {
	if len(args) == 0 {
		return errors.New(usage)
	}
	name, rest := args[0], args[1:]
	first := ""
	if len(rest) > 0 {
		first = rest[0]
	}
	switch {
	case name == "serve" && len(rest) < 2:
		set, err := readSettings(first)
		if err != nil {
			return err
		}
		return serve(set, os.Stdin, os.Stdout)
	case name == "complete" && len(rest) < 2:
		set, err := readSettings(first)
		if err != nil {
			return err
		}
		return complete(set, os.Stdin, os.Stdout)
	case name == "models" && len(rest) == 0:
		set, err := readSettings("")
		if err != nil {
			return err
		}
		return tellModels(set, os.Stdout)
	case name == "mcp" && len(rest) < 2:
		return bridge(first)
	case name == "relay" && len(rest) == 1:
		return relay(first, os.Stdin, os.Stdout)
	case name == "pty" && len(rest) > 0:
		return terminal(rest, os.Stdin, os.Stdout)
	case name == "version" || name == "--version":
		fmt.Println("circuit-agent", version)
		return nil
	}
	return errors.New(usage)
}
