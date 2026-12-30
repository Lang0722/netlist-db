package main

import _ "embed"

// What the model is told. The files are plain text, to be read and changed.

//go:embed prompts/system.md
var systemPrompt string

//go:embed prompts/results.md
var resultsPrompt string // (after systemPrompt, if the parser is there)

//go:embed prompts/skills.md
var skillsPrompt string // (then the list of the skills, if there are some)

//go:embed prompts/init.md
var initPrompt string

//go:embed prompts/review.md
var reviewPrompt string

//go:embed prompts/compact.md
var shortenPrompt string

//go:embed prompts/complete.md
var completePrompt string
