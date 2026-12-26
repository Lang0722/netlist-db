package main

import (
	"errors"
	"io"
	"net"
	"time"
)

// relay joins stdin and stdout to a socket, until one side ends. agenttui
// starts it as its backend: this way what the two say to each other goes
// through the plugin.
func relay(path string, in io.Reader, out io.Writer) error {
	link, err := net.DialTimeout("unix", path, 5*time.Second)
	if err != nil {
		return err
	}
	defer link.Close()
	end := make(chan error, 2)
	go func() {
		_, err := io.Copy(link, in)
		if err == nil { // the other side may still have something to say
			err = link.(*net.UnixConn).CloseWrite()
			time.Sleep(time.Second)
		}
		end <- err
	}()
	go func() {
		_, err := io.Copy(out, link)
		end <- err
	}()
	if err := <-end; err != nil && !errors.Is(err, net.ErrClosed) {
		return err
	}
	return nil
}
