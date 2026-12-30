# Work that goes on side by side, for the scripts here: `also COMMAND...` begins it, and `all` waits for what was begun,
# and fails if something of it did. (`jobs -p` would not do: it leaves out what has failed already.)
begun=()
also() { "$@" & begun+=($!); }
all() { local job bad=0; for job in "${begun[@]}"; do wait "$job" || bad=1; done; begun=(); return $bad; }
