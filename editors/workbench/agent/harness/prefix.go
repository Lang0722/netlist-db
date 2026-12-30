package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"syscall"
)

// The person can allow all commands that begin alike, `hspice` for example.
// That is on offer only where the beginning tells what such a command can do.

// Programs that change nothing, whatever stands after their name, and the
// simulators, which this is for.
var harmless = strings.Fields(`ls cat tac head tail wc nl cut tr paste join column fold od hexdump grep egrep fgrep zcat diff cmp comm
	echo seq expr date stat du df ps free uptime uname id who whoami groups which whereis type pwd basename dirname realpath readlink
	cksum md5sum sha1sum sha256sum jq nproc lscpu printenv bjobs bqueues bhosts qstat qhost squeue sinfo
	hspice hspicerf finesim primesim ngspice spectre`)

// Programs that do what the words after their name say: who allows all of that
// allows everything. Those of the system are not on offer anyway (see below),
// but people also have them from elsewhere, from conda or a folder of tools.
var doers = strings.Fields(`sh bash dash zsh ksh csh tcsh fish env xargs find fd rg time timeout parallel watch busybox script screen tmux
	sudo su doas runuser pkexec nohup nice ionice taskset numactl chrt prlimit stdbuf flock setsid setarch chroot unshare at batch crontab
	ssh scp sftp rsync rsh docker podman singularity apptainer strace ltrace gdb valgrind perf unbuffer xvfb-run xterm
	python ipython jupyter pypy perl ruby node npx npm yarn pnpm bun deno php lua luajit tclsh wish expect java groovy
	awk gawk mawk nawk sed octave matlab julia R Rscript gnuplot sqlite3 m4 pip pipx uv conda mamba cargo go make gmake cmake ninja meson scons
	virtuoso ocean skill wv waveview dc_shell icc_shell icc2_shell fc_shell lc_shell pt_shell innovus genus tempus vcs vsim xrun irun
	bsub blaunch lsrun lsgrun qsub qrsh qlogin srun sbatch salloc nc gh
	vi vim nvim view ex ed emacs less more man sort split csplit uniq shuf test printf tee dd tar unzip patch curl wget
	rm rmdir mv cp ln install chmod chown kill pkill killall truncate`)

// Programs whose first word says what they do, and the words that are on offer.
var (
	many   = strings.Fields(`git svn hg p4 sos`)
	manyDo = strings.Fields(`status st log show diff blame annotate describe rev-parse ls ls-files list info add edit opened changes filelog files have where`)
	butNot = regexp.MustCompile(`^--(ou|config|diff.*-cmd)|[*?[{]`) // `git diff --output=ldo.sp` writes a file, `svn diff --diff-cmd x` runs a program
	newer  = regexp.MustCompile(`^(-?[0-9]|\.)`)
)

// isOneOf tells whether a program is in the list, also as python3.11.
func isOneOf(list []string, program string) bool {
	return slices.ContainsFunc(list, func(name string) bool {
		rest, isIt := strings.CutPrefix(program, name)
		return isIt && (rest == "" || newer.MatchString(rest))
	})
}

// The programs of the system. There are hundreds, and nobody knows all that
// they can do: `sort -o` writes a file. So of these, only the harmless ones are
// on offer, and the same goes for what the shell has itself, as `trap`.
var ofSystem = regexp.MustCompile(`^(/usr)?/(s?bin/[^/]*|lib[^/]*/.*)$`)

// prefixOf is the beginning of a command that is worth allowing for good; nil:
// there is none. `find` tells where the shell finds a program: "" is in itself,
// or nowhere. One that is named with a path has a beginning only if nothing on
// the way there can be written, as with a simulator: any other can be another
// program the next time.
func prefixOf(command string, find func(string) string, isWritable func(string) bool) []string {
	words, isSimple := wordsOf(command)
	if !isSimple || len(words) == 0 || strings.ContainsAny(words[0], "=*?[{~") {
		return nil
	}
	program, path := filepath.Base(words[0]), words[0]
	if program == path {
		path = find(program)
	} else if !filepath.IsAbs(path) || slices.ContainsFunc(partsOf(path), isWritable) {
		return nil
	}
	switch {
	case path != "" && !filepath.IsAbs(path):
		return nil
	case isOneOf(many, program):
		if len(words) < 2 || !slices.Contains(manyDo, words[1]) || slices.ContainsFunc(words[2:], butNot.MatchString) {
			return nil
		}
		return words[:2]
	case slices.Contains(harmless, program):
	case path == "" || ofSystem.MatchString(path) || isOneOf(doers, program):
		return nil
	}
	return words[:1]
}

// startOf is what is on offer for a command in this folder.
func (a *agent) startOf(command, folder string) []string {
	start := prefixOf(command, a.find, isWritable)
	if len(start) > 1 && isOpenRepository(folder) {
		return nil
	}
	return start
}

// isOpenRepository tells whether the files of the repository that git finds from
// this folder can be where the agent may write without a question. git runs what
// the `config` there names. In a folder .git they are hidden. But the folder, or
// one above it, can be a repository itself, as those on a server are; and in a
// worktree .git is a file, which names another folder.
func isOpenRepository(folder string) bool {
	for at := real(folder); ; at = filepath.Dir(at) {
		if _, err := os.Lstat(filepath.Join(at, "HEAD")); err == nil {
			return true
		}
		if git, err := os.Lstat(filepath.Join(at, ".git")); err == nil {
			return !git.IsDir()
		}
		if at == filepath.Dir(at) {
			return false
		}
	}
}

// find is where the shell finds a program. What is in the folder of the
// conversation has a relative path: the agent can write there.
func (a *agent) find(program string) string {
	path, _ := exec.LookPath(program) // (with an error, it is the one of a relative folder)
	if rest, isIn := strings.CutPrefix(real(path), strings.TrimSuffix(real(a.folder()), "/")+"/"); isIn {
		return rest
	}
	return path
}

// partsOf is a full path and the folders that it leads through, with those
// that its links lead through: who can write into one of them can put another
// file there.
func partsOf(path string) []string {
	at, all := "/", []string{"/"}
	for left := strings.Split(path, "/"); len(left) > 0 && len(all) < 1000; { // (a link can lead to itself)
		next := filepath.Join(at, left[0])
		left, all = left[1:], append(all, next)
		to, err := os.Readlink(next)
		if err != nil {
			at = next
			continue
		}
		if filepath.IsAbs(to) {
			at = "/"
		}
		left = append(strings.Split(to, "/"), left...)
	}
	return all
}

func isWritable(path string) bool { return syscall.Access(path, 2) == nil } // (2: W_OK)

// wordsOf splits a command into its words. It is false for one that is more
// than words: such a command can hold others.
func wordsOf(command string) ([]string, bool) {
	var all []string
	var word strings.Builder
	quote, isWord := rune(0), false
	for _, c := range command {
		switch {
		case quote == '\'' && c != '\'':
			word.WriteRune(c)
		case strings.ContainsRune("`$\\\n\r", c):
			return nil, false
		case c == quote:
			quote = 0
		case quote != 0:
			word.WriteRune(c)
		case c == '\'' || c == '"':
			quote, isWord = c, true
		case strings.ContainsRune(";&|<>()", c):
			return nil, false
		case c == ' ' || c == '\t':
			if isWord {
				all = append(all, word.String())
			}
			word.Reset()
			isWord = false
		default:
			word.WriteRune(c)
			isWord = true
		}
	}
	if isWord {
		all = append(all, word.String())
	}
	return all, quote == 0
}
