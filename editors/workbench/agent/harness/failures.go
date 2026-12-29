package main

import (
	"cmp"
	"context"
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math/rand/v2"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

// What can go wrong with a question to the model, and what a person can do
// about it.

var (
	errNoServer = errors.New("nobody has said yet where the model is")
	errNoModels = errors.New("the server does not tell which models it has")
	errNoAPI    = errors.New("the server answers with a web page")
	errQuiet    = errors.New("the connection to the model went silent")
	errShort    = errors.New("the connection to the model broke off")
)

// A serverError is what a server says in place of an answer.
type serverError struct {
	status  int
	kind    string // its own words for the kind of error, and for the part of the question
	text    string // empty: it says nothing that a person could read
	pause   time.Duration
	address string // what was asked
	moved   string // where it is now
	hadKey  bool
}

func (e *serverError) Error() string {
	return cmp.Or(e.text, http.StatusText(e.status), "status "+strconv.Itoa(e.status))
}

// names tells whether the server speaks of one of these.
func (e *serverError) names(words ...string) bool {
	all := strings.ToLower(e.kind + e.text)
	return slices.ContainsFunc(words, func(word string) bool { return strings.Contains(all, word) })
}

func refusalOf(response *http.Response, raw []byte, hadKey bool) error {
	e := &serverError{status: response.StatusCode, address: response.Request.URL.Redacted(), moved: response.Header.Get("Location"), hadKey: hadKey}
	e.read(raw)
	for name, unit := range map[string]time.Duration{"retry-after": time.Second, "retry-after-ms": time.Millisecond} {
		if n, err := strconv.ParseFloat(response.Header.Get(name), 64); err == nil && n > 0 && n*float64(unit) <= float64(2*time.Minute) {
			e.pause = time.Duration(n * float64(unit))
		}
	}
	return e
}

// refusalIn is an error that comes in place of the rest of an answer. By then
// the status is out already: some servers tell another one here, and for the
// others it is an accident that may be over next time.
func refusalIn(raw []byte) error {
	e := &serverError{}
	e.status = cmp.Or(e.read(raw), http.StatusInternalServerError)
	return e
}

// read finds the words in what a server sent, and its number for the error if
// there is one. Each kind of server builds its errors in its own way:
// {"error":{"message":…}}, {"error":…}, {"message":…}, {"detail":[{"msg":…}]}.
// A gateway may send a page for a browser.
func (e *serverError) read(raw []byte) (number int) {
	var whole any
	if json.Unmarshal(raw, &whole) != nil {
		if text := strings.TrimSpace(string(raw)); !strings.HasPrefix(text, "<") {
			e.text = cutText(text, 300)
		}
		return 0
	}
	var wordsIn func(any) string
	wordsIn = func(part any) string {
		switch part := part.(type) {
		case string:
			return part
		case []any:
			var all []string
			for _, one := range part {
				if text := wordsIn(one); text != "" {
					all = append(all, text)
				}
			}
			return strings.Join(all, "; ")
		case map[string]any:
			for _, name := range []string{"type", "code", "param"} {
				if value := part[name]; value != nil {
					e.kind += fmt.Sprint(value) + " "
				}
			}
			if n, err := strconv.Atoi(fmt.Sprint(part["code"])); err == nil && http.StatusText(n) != "" {
				number = n
			}
			for _, name := range []string{"error", "message", "msg", "detail"} {
				text := wordsIn(part[name])
				if text == "" {
					continue
				}
				if place, ok := part["loc"].([]any); ok { // the part of the question that is wrong
					text = strings.Trim(strings.ReplaceAll(fmt.Sprint(place), " ", "."), "[]") + ": " + text
				}
				return text
			}
		}
		return ""
	}
	e.text = wordsIn(whole)
	return number
}

// passes tells whether an error may be over a little later.
func passes(err error) bool {
	var refusal *serverError
	if errors.As(err, &refusal) {
		switch refusal.status {
		case http.StatusRequestTimeout, http.StatusConflict, http.StatusTooEarly:
			return true
		case http.StatusTooManyRequests:
			return !refusal.names("insufficient_quota")
		case http.StatusNotImplemented, http.StatusHTTPVersionNotSupported:
			return false
		}
		return refusal.status >= 500 && !isTooLong(err)
	}
	var certificate *tls.CertificateVerificationError
	for _, stays := range []error{errNoServer, errNoModels, errNoAPI, http.ErrSchemeMismatch} {
		if errors.Is(err, stays) {
			return false
		}
	}
	return !errors.As(err, &certificate)
}

func pauseAfter(err error, try int) time.Duration {
	var refusal *serverError
	if errors.As(err, &refusal) && refusal.pause > 0 {
		return refusal.pause
	}
	pause := time.Second << (try - 1) // 1, 2, 4, 8, 16 s
	return pause + time.Duration(rand.Int64N(int64(pause)/4+1))
}

// There is no agreement on how to say that a conversation is too long. These
// are the words of vLLM, SGLang, llama.cpp, OpenAI and the gateways.
var tooLong = regexp.MustCompile(`(?i)context.?(length|window|size|limit)|maximum (model|input) length|(prompt|input) is too long|input tokens exceed|maximum number of tokens|length is \d+ while limit`)

// isTooLong tells whether a question had more than the server takes at once.
func isTooLong(err error) bool {
	var refusal *serverError
	if !errors.As(err, &refusal) {
		return false
	}
	switch refusal.status {
	case http.StatusRequestEntityTooLarge:
		return true
	case http.StatusBadRequest, http.StatusUnprocessableEntity, http.StatusInternalServerError:
		return tooLong.MatchString(refusal.kind + refusal.text)
	}
	return false
}

var limitIn = regexp.MustCompile(`(?i)(?:maximum|max|limit|context|available)\D{0,60}?(\d[\d,]{3,})`)

// windowIn is the window of the model if such an error tells it, else 0.
func windowIn(err error) int64 {
	if !isTooLong(err) || !tooLong.MatchString(err.Error()) { // (a gateway may count bytes)
		return 0
	}
	found := limitIn.FindStringSubmatch(err.Error())
	if found == nil {
		return 0
	}
	window, _ := strconv.ParseInt(strings.ReplaceAll(found[1], ",", ""), 10, 64)
	return window
}

// hasNoList tells whether a server answers, but not to the question for its
// models. Who knows the name of the model can go without.
func hasNoList(err error) bool {
	var refusal *serverError
	return errors.Is(err, errNoModels) || errors.Is(err, errNoAPI) ||
		errors.As(err, &refusal) && slices.Contains([]int{http.StatusNotFound, http.StatusMethodNotAllowed, http.StatusNotImplemented}, refusal.status)
}

// wantsKey tells whether a server lets nobody in without a key, or not with
// this one.
func wantsKey(err error) bool {
	var refusal *serverError
	return errors.As(err, &refusal) && (refusal.status == http.StatusUnauthorized || refusal.status == http.StatusForbidden)
}

// inWords says to a person what went wrong, and what can help. The first
// sentence is enough to know what it is.
func inWords(err error) string {
	const address = "the setting “Agent: Base Url”"
	var refusal *serverError
	var certificate *tls.CertificateVerificationError
	var away *url.Error
	switch {
	case errors.As(err, &refusal):
		return refusal.inWords()
	case errors.Is(err, errNoServer):
		return "The agent does not know yet where its model is. Tell it with the command “Agent: Connect a Model”."
	case errors.Is(err, errNoModels):
		return "The server does not tell which models it has. Write the name of the model into the setting “Agent: Model”."
	case errors.Is(err, errNoAPI):
		return "The server answers with a web page, not with a model. Look at its address in " + address + ": many end in /v1."
	case errors.As(err, &certificate):
		return "The certificate of the server is not known here (" + certificate.Error() + "). The certificate of a company goes into the file that SSL_CERT_FILE names."
	case errors.Is(err, http.ErrSchemeMismatch):
		return "The server does not speak https. Write its address with http:// into " + address + "."
	case errors.As(err, &away):
		where := away.URL
		if to, e := url.Parse(where); e == nil {
			where = to.Host
		}
		help := " If this network has a proxy, name it in the setting http.proxy or in HTTPS_PROXY."
		if hint := proxyHint(away.URL); hint != "" {
			help = hint
		}
		return where + " cannot be reached: " + sentence(causeOf(away.Err)) + " Is this the right address? It comes from " + address + ", or from OPENAI_BASE_URL." + help
	case errors.Is(err, context.DeadlineExceeded):
		return "The server does not answer."
	}
	text := []rune(err.Error())
	if len(text) > 0 {
		text[0] = unicode.ToUpper(text[0])
	}
	return string(text)
}

func (e *serverError) inWords() string {
	const connect = " with the command “Agent: Connect a Model”."
	text := sentence(e.Error())
	switch {
	case isTooLong(e):
		return "This is more than the server takes at once: " + text
	case wantsKey(e) && e.text == "" && proxyHint(e.address) != "":
		return "The way to the model is closed: " + text + proxyHint(e.address)
	case wantsKey(e) && e.hadKey:
		return "The server does not accept the key: " + text + " Set another one" + connect
	case wantsKey(e):
		return "The server wants a key: " + text + " Set it" + connect
	case e.names("enable-auto-tool-choice"):
		return "The server does not let its model use tools, and the agent cannot work without them. vLLM needs --enable-auto-tool-choice for that, and the --tool-call-parser of this model."
	case e.names("does not support tools"):
		return "This model cannot use tools, and the agent cannot work without them. Choose another one with /model."
	case e.names("reasoning_effort", "reasoning effort"):
		return "The server does not know this effort: " + text + " Choose another one with /model, or “default” in the setting “Agent: Effort”."
	case e.status == http.StatusTooManyRequests:
		return "The server takes no more questions now: " + text
	case e.status >= 500 && e.text == "":
		return "The server has a problem: " + text + proxyHint(e.address)
	case e.status >= 500:
		return "The server has a problem: " + text
	case e.status == http.StatusNotFound && e.names("model"):
		return "The server does not have this model: " + text + " Choose another one with /model."
	case e.status == http.StatusNotFound || e.status == http.StatusMethodNotAllowed:
		return "There is no model at " + e.address + ". Look at the setting “Agent: Base Url”: many addresses end in /v1."
	case e.status < 400:
		return "The server has moved to " + strings.TrimSuffix(e.moved, "/chat/completions") + ". If that is the right place, write it into the setting “Agent: Base Url”."
	}
	return text
}

// proxyHint is what can help when a proxy stands between here and the server.
func proxyHint(address string) string {
	request, err := http.NewRequest(http.MethodGet, address, nil)
	if err != nil {
		return ""
	}
	proxy, err := http.ProxyFromEnvironment(request)
	if err != nil || proxy == nil {
		return ""
	}
	return " The way there goes through the proxy " + proxy.Host + ". If the server is in your own network, name it in NO_PROXY: " + request.URL.Hostname() + "."
}

// causeOf is what has stopped a connection, without the calls of Go around
// it: "connection refused", "no such host".
func causeOf(err error) string {
	var name *net.DNSError
	var slow net.Error
	switch {
	case errors.As(err, &name):
		return name.Err
	case errors.As(err, &slow) && slow.Timeout():
		return "it does not answer"
	case errors.Is(err, io.EOF):
		return "it ends the connection"
	}
	for inner := errors.Unwrap(err); inner != nil; inner = errors.Unwrap(err) {
		err = inner
	}
	return err.Error()
}

// sentence ends a text with a full stop, if nothing else ends it.
func sentence(text string) string {
	text = strings.TrimSpace(text)
	if last, _ := utf8.DecodeLastRuneInString(text); unicode.IsLetter(last) || unicode.IsDigit(last) || strings.ContainsRune("\"'`)”", last) {
		return text + "."
	}
	return text
}
