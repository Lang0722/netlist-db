package main

import (
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"syscall"
)

// Paths, and how a text gets into a file. What is in the file before stays
// there until the new text is safe.

// within tells whether a path is in this folder.
func within(path, folder string) bool {
	return path == folder || strings.HasPrefix(path, strings.TrimSuffix(folder, "/")+"/")
}

// isHidden tells whether a part of the path below this folder begins with a dot.
func isHidden(path, folder string) bool {
	return strings.Contains(strings.TrimPrefix(path, strings.TrimSuffix(folder, "/")), "/.")
}

// real is the path without links; of a new file, the folder decides.
func real(path string) string {
	for at, rest := path, ""; ; at, rest = filepath.Dir(at), filepath.Join(filepath.Base(at), rest) {
		if clear, err := filepath.EvalSymlinks(at); err == nil {
			return filepath.Join(clear, rest)
		}
		if at == filepath.Dir(at) {
			return path
		}
	}
}

func home() string {
	folder, err := os.UserHomeDir()
	if err != nil {
		return "/"
	}
	return real(folder)
}

// isLocked tells whether this file may not be written. A new file could still
// take its place, but where a design is under version control, this is how a
// file says that it is not checked out.
func isLocked(path string) bool {
	info, err := os.Stat(path)
	return err == nil && (info.Mode().Perm()&0o222 == 0 || syscall.Access(path, 2) != nil) // (2: to write)
}

// plain leaves the name of the system call out of an error.
func plain(err error) error {
	var e *fs.PathError
	if errors.As(err, &e) {
		return fmt.Errorf("%s: %w", e.Path, e.Err)
	}
	return err
}

// replace writes a file in one step, so that nobody reads half of it. A file
// that has other names, or in a folder that takes no new one, is written in
// place. If the text does not fit on the disk, the file stays as it was.
func replace(path, text string) error {
	target := real(path)
	info, err := os.Stat(target)
	isNew := errors.Is(err, fs.ErrNotExist)
	if err != nil && !isNew {
		return err
	}
	isOver := false
	if isNew || links(info) == 1 {
		isOver, err = swap(target, text, info)
	}
	if !isOver && !isNew {
		err = overwrite(target, text)
	}
	var e *fs.PathError
	if errors.As(err, &e) {
		e.Path = path // not that of the new file
	}
	return err
}

// swap puts a new file in the place of the old one, which `old` tells about,
// if there is one. false: this cannot be done here, but the text can still go
// into the old one.
func swap(target, text string, old fs.FileInfo) (isOver bool, err error) {
	next, err := os.CreateTemp(filepath.Dir(target), ".circuit-agent-*")
	if err != nil {
		return false, err
	}
	defer os.Remove(next.Name()) // (after the last step it has another name)
	_, err = next.WriteString(text)
	if err == nil {
		err = flush(next)
	}
	if e := next.Close(); err == nil {
		err = e
	}
	if err != nil { // the disk is full
		return true, err
	}
	if old == nil {
		_ = os.Chmod(next.Name(), 0o666&^umask())
	} else if err := errors.Join(os.Chmod(next.Name(), old.Mode().Perm()), keepOwner(next.Name(), old)); err != nil {
		return false, err
	}
	err = os.Rename(next.Name(), target)
	return err == nil, err
}

// overwrite puts a text into the file that is there. If it does not fit, the
// old one comes back, for which there was room.
func overwrite(path, text string) error {
	file, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return err
	}
	defer file.Close()
	old, err := io.ReadAll(file)
	if err != nil {
		return err
	}
	put := func(text []byte) error {
		_, err := file.WriteAt(text, 0)
		if err == nil {
			err = file.Truncate(int64(len(text)))
		}
		if err == nil {
			err = flush(file)
		}
		return err
	}
	if err = put([]byte(text)); err != nil && put(old) != nil {
		return fmt.Errorf("%s is damaged: neither the new text nor the old one could be written (%v)", path, err)
	}
	return err
}

// flush waits until the text is on the disk, or on the server that has the
// file: only then it is sure that there was room for it.
func flush(file *os.File) error {
	err := file.Sync()
	if errors.Is(err, syscall.EINVAL) || errors.Is(err, errors.ErrUnsupported) { // there are such disks
		return nil
	}
	return err
}

// links is how many names a file has.
func links(info fs.FileInfo) uint64 {
	if s, ok := info.Sys().(*syscall.Stat_t); ok {
		return uint64(s.Nlink)
	}
	return 1
}

// keepOwner gives a file the owner and the group of another. It fails where
// the person may not do that; the old file is then written in place.
func keepOwner(path string, info fs.FileInfo) error {
	s, ok := info.Sys().(*syscall.Stat_t)
	if !ok {
		return nil
	}
	mine, err := os.Stat(path)
	if err != nil {
		return err
	}
	if m, ok := mine.Sys().(*syscall.Stat_t); ok && m.Uid == s.Uid && m.Gid == s.Gid {
		return nil
	}
	return os.Chown(path, int(s.Uid), int(s.Gid))
}

var mask = func() os.FileMode {
	old := syscall.Umask(0)
	syscall.Umask(old)
	return os.FileMode(old)
}()

func umask() os.FileMode { return mask }
