package main

import (
	"bufio"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"strconv"
	"syscall"
	"time"

	"golang.org/x/sys/unix"
)

// terminal runs a command in a terminal of its own, for a page that draws it.
// The page sends a JSON object per line: {"input":"…"} is typed,
// {"resize":[columns,lines]} is the size. What the command writes comes back
// as it is. The size at the start is in COLUMNS and LINES.
//
// (VS Code has a module for this, node-pty: but it is native, and as good as
// its build for one Electron. The editor alone does not need it any more.)
func terminal(command []string, in io.Reader, out io.Writer) error {
	columns, _ := strconv.Atoi(os.Getenv("COLUMNS"))
	lines, _ := strconv.Atoi(os.Getenv("LINES"))
	os.Unsetenv("COLUMNS")
	os.Unsetenv("LINES")
	master, slave, err := openTerminal(columns, lines)
	if err != nil {
		return fmt.Errorf("no terminal: %w", err)
	}
	defer master.Close()
	cmd := exec.Command(command[0], command[1:]...)
	cmd.Stdin, cmd.Stdout, cmd.Stderr = slave, slave, slave
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true, Setctty: true}
	err = cmd.Start()
	slave.Close()
	if err != nil {
		return err
	}

	go func() {
		from := bufio.NewReaderSize(in, 1<<16)
		for {
			raw, err := from.ReadBytes('\n')
			var m struct {
				Input  string
				Resize []int
			}
			if json.Unmarshal(raw, &m) == nil {
				if len(m.Resize) == 2 {
					_ = resize(master, m.Resize[0], m.Resize[1])
				}
				if m.Input != "" {
					_, _ = io.WriteString(master, m.Input)
				}
			}
			if err != nil { // the page is gone: so is the terminal
				_ = syscall.Kill(-cmd.Process.Pid, syscall.SIGHUP)
				time.AfterFunc(5*time.Second, func() { _ = syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL) })
				return
			}
		}
	}()

	_, _ = io.Copy(out, master) // ends with an error (EIO) when the last user of the terminal ends
	err = cmd.Wait()
	var exit *exec.ExitError
	if errors.As(err, &exit) && exit.ExitCode() > 0 {
		os.Exit(exit.ExitCode())
	}
	return err
}

func openTerminal(columns, lines int) (master, slave *os.File, err error) {
	master, err = os.OpenFile("/dev/ptmx", os.O_RDWR|unix.O_NOCTTY|unix.O_NONBLOCK, 0)
	if err != nil {
		return nil, nil, err
	}
	var number int
	err = onFile(master, func(fd int) error {
		if err := unix.IoctlSetPointerInt(fd, unix.TIOCSPTLCK, 0); err != nil {
			return err
		}
		number, err = unix.IoctlGetInt(fd, unix.TIOCGPTN)
		return err
	})
	if err == nil {
		err = resize(master, columns, lines)
	}
	if err == nil {
		slave, err = os.OpenFile("/dev/pts/"+strconv.Itoa(number), os.O_RDWR|unix.O_NOCTTY, 0)
	}
	if err != nil {
		master.Close()
		return nil, nil, err
	}
	return master, slave, nil
}

func resize(master *os.File, columns, lines int) error {
	if columns <= 0 || lines <= 0 {
		columns, lines = 80, 24
	}
	size := unix.Winsize{Col: uint16(min(columns, 1000)), Row: uint16(min(lines, 1000))}
	return onFile(master, func(fd int) error { return unix.IoctlSetWinsize(fd, unix.TIOCSWINSZ, &size) })
}

// onFile works on the descriptor without making the file block (Fd does).
func onFile(file *os.File, work func(fd int) error) error {
	raw, err := file.SyscallConn()
	if err != nil {
		return err
	}
	var inner error
	if err := raw.Control(func(fd uintptr) { inner = work(int(fd)) }); err != nil {
		return err
	}
	return inner
}
