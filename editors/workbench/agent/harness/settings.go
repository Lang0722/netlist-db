package main

import (
	"encoding/json"
	"fmt"
	"maps"
	"os"
	"path/filepath"

	"agenttui/backend/mcpconn"
)

// Settings of `serve` and `complete`. Where the model is comes by the
// environment, the address and the key for it together. With the address in the
// file, which can be written anew meanwhile, the key could get to another server.
type settings struct {
	BaseURL string `json:"-"` // of the server that has the model: OPENAI_BASE_URL. Empty: nobody has said where it is
	Key     string `json:"-"` // for this server: OPENAI_API_KEY

	Model  string `json:"model"`  // empty: the first one that the server names
	Effort string `json:"effort"` // how long it thinks, see `efforts`

	Approval  string                  `json:"approval"`   // "read", "ask" or "edit": what the agent may do on its own
	Trusted   *bool                   `json:"trusted"`    // does the person trust the folder; if not, "edit" is as "ask" there
	Commands  *bool                   `json:"commands"`   // may it run commands at all (after a question)
	Servers   map[string]serverConfig `json:"mcpServers"` // more tools
	Sessions  string                  `json:"sessions"`   // the folder of the saved conversations
	Cwd       string                  `json:"cwd"`
	Workbench string                  `json:"workbench"` // the socket with the workbench's tools
	Results   string                  `json:"results"`   // the folder of the parser of simulation results
	Skills    string                  `json:"skills"`    // the folder of the skills that come with this program
}

// An MCP server: the keys of Codex, and "headers", as many others write it.
type serverConfig struct {
	mcpconn.ServerConfig
	Headers map[string]string `json:"headers"`
}

func readSettings(path string) (settings, error) {
	set := settings{BaseURL: os.Getenv("OPENAI_BASE_URL"), Key: os.Getenv("OPENAI_API_KEY"), Effort: asServer, Approval: modeAsk}
	if path != "" {
		text, err := os.ReadFile(path)
		if err != nil {
			return set, err
		}
		if err := json.Unmarshal(text, &set); err != nil {
			return set, fmt.Errorf("%s: %w", path, err)
		}
	}
	if set.Effort == "" {
		set.Effort = asServer
	}
	if modeNamed(set.Approval) == nil {
		return set, fmt.Errorf(`the setting "approval" is "read", "ask" or "edit", not %q`, set.Approval)
	}
	if set.Cwd == "" {
		cwd, err := os.Getwd()
		if err != nil {
			return set, err
		}
		set.Cwd = cwd
	}
	if set.Sessions == "" {
		data := os.Getenv("XDG_DATA_HOME")
		if data == "" {
			home, err := os.UserHomeDir()
			if err != nil {
				return set, err
			}
			data = filepath.Join(home, ".local", "share")
		}
		set.Sessions = filepath.Join(data, "circuit-agent", "sessions")
	}
	for name, server := range set.Servers {
		if len(server.Headers) > 0 {
			headers := maps.Clone(server.Headers)
			maps.Copy(headers, server.HTTPHeaders)
			server.HTTPHeaders = headers
			set.Servers[name] = server
		}
	}
	return set, nil
}

func (set settings) isTrusted() bool { return set.Trusted == nil || *set.Trusted }

// hasCommands tells whether the agent can run commands at all.
func (set settings) hasCommands() bool { return set.Commands == nil || *set.Commands }
