package main

import (
	"encoding/json"
	"fmt"
	"maps"
	"os"
	"path/filepath"

	"agenttui/backend/mcpconn"
)

// Settings of `serve` and `complete`. The key for the model is not one of
// them: it comes by the environment, as for every program that asks Claude.
type settings struct {
	Model   string `json:"model"`
	Effort  string `json:"effort"`
	BaseURL string `json:"baseUrl"` // of a gateway; empty: the Claude API

	Approval  string                  `json:"approval"`   // "read", "ask" or "edit": what the agent may do on its own
	Trusted   *bool                   `json:"trusted"`    // does the person trust the folder; if not, "edit" is as "ask" there
	Commands  *bool                   `json:"commands"`   // may it run commands at all (after a question)
	Servers   map[string]serverConfig `json:"mcpServers"` // more tools
	Sessions  string                  `json:"sessions"`   // the folder of the saved conversations
	Cwd       string                  `json:"cwd"`
	Workbench string                  `json:"workbench"` // the socket with the workbench's tools
}

// An MCP server: the keys of Codex, and "headers" as Claude Code writes it.
type serverConfig struct {
	mcpconn.ServerConfig
	Headers map[string]string `json:"headers"`
}

func readSettings(path string) (settings, error) {
	set := settings{Model: defaultModel, Effort: defaultEffort, Approval: modeAsk}
	if path != "" {
		text, err := os.ReadFile(path)
		if err != nil {
			return set, err
		}
		if err := json.Unmarshal(text, &set); err != nil {
			return set, fmt.Errorf("%s: %w", path, err)
		}
	}
	if set.Model == "" {
		set.Model = defaultModel
	}
	if set.Effort == "" {
		set.Effort = defaultEffort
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
