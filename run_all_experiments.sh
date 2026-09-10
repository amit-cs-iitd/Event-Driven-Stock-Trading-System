#!/bin/sh

# Run all eight FreeBSD experiments sequentially and collect observations.
# Run this from the project root on the FreeBSD VM.

set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OBSERVATIONS="$ROOT/observations"
PORT=5000
HOST=127.0.0.1

mkdir -p "$OBSERVATIONS"

EXISTING_SERVER=$(pgrep -n -f 'build/exchange_server' 2>/dev/null || true)
if [ -n "$EXISTING_SERVER" ]; then
    echo "An exchange server is already running (PID $EXISTING_SERVER)."
    echo "Stop it before running this script."
    exit 1
fi

cleanup_processes() {
    if [ -n "${HARNESS_PID:-}" ]; then
        HARNESS_CHILD=$(pgrep -P "$HARNESS_PID" 2>/dev/null || true)
        if [ -n "$HARNESS_CHILD" ]; then
            kill -INT $HARNESS_CHILD 2>/dev/null || true
            kill -TERM $HARNESS_CHILD 2>/dev/null || true
        fi
        kill -INT "$HARNESS_PID" 2>/dev/null || true
        sleep 1
        kill -TERM "$HARNESS_PID" 2>/dev/null || true
    fi

    SERVER_PID=$(pgrep -n -f 'build/exchange_server' 2>/dev/null || true)
    if [ -n "$SERVER_PID" ]; then
        kill -TERM "$SERVER_PID" 2>/dev/null || true
    fi

    if [ -n "${TCPDUMP_PID:-}" ]; then
        kill -INT "$TCPDUMP_PID" 2>/dev/null || true
    fi

    if [ -n "${WATCHER_PID:-}" ]; then
        kill -TERM "$WATCHER_PID" 2>/dev/null || true
    fi
}

trap 'cleanup_processes; exit 130' INT TERM

run_experiment() {
    NUMBER=$1
    DURATION=$2
    DIRECTORY="$OBSERVATIONS/exp$NUMBER"
    mkdir -p "$DIRECTORY"

    echo "============================================================"
    echo "Starting experiment $NUMBER"
    echo "Output directory: $DIRECTORY"
    echo "============================================================"

    # Capture packets before the harness creates the server or clients.
    tcpdump -n -tttt -i lo0 -w "$DIRECTORY/traffic.pcap" \
        "tcp port $PORT" >"$DIRECTORY/tcpdump.log" 2>&1 &
    TCPDUMP_PID=$!

    # Poll automatically so no server PID has to be typed during a fast phase.
    (
        while :; do
            SERVER_PID=$(pgrep -n -f 'build/exchange_server' 2>/dev/null || true)
            if [ -n "$SERVER_PID" ]; then
                {
                    echo "===== $(date '+%Y-%m-%d %H:%M:%S.%N') PID=$SERVER_PID ====="
                    sockstat -4 -l | grep "$PORT" || true
                    sockstat -4 -c | grep "$PORT" || true
                    netstat -an -p tcp | grep "$PORT" || true
                    netstat -s -p tcp | egrep -i 'drop|overflow|retrans|listen|failed' || true
                    ps -p "$SERVER_PID" -o pid,state,%cpu,%mem,rss,vsz,command
                    procstat -f "$SERVER_PID" 2>&1 || true
                    procstat -k "$SERVER_PID" 2>&1 || true
                }
            fi
            sleep 0.1
        done
    ) >"$DIRECTORY/states.log" 2>&1 &
    WATCHER_PID=$!

    # -i traces the server process inherited from experiment.py.
    ktrace -i -f "$DIRECTORY/server.ktrace" \
        python3 -u "$ROOT/experiment.py" "$NUMBER" \
        >"$DIRECTORY/harness.log" 2>&1 &
    HARNESS_PID=$!

    START_TIME=$(date +%s)
    while kill -0 "$HARNESS_PID" 2>/dev/null; do
        NOW=$(date +%s)
        ELAPSED=$((NOW - START_TIME))
        if [ "$ELAPSED" -ge "$DURATION" ]; then
            echo "Timed stop for experiment $NUMBER after ${DURATION}s."
            HARNESS_CHILD=$(pgrep -P "$HARNESS_PID" 2>/dev/null || true)
            if [ -n "$HARNESS_CHILD" ]; then
                kill -INT $HARNESS_CHILD 2>/dev/null || true
                kill -TERM $HARNESS_CHILD 2>/dev/null || true
            fi
            kill -INT "$HARNESS_PID" 2>/dev/null || true
            break
        fi
        sleep 1
    done

    wait "$HARNESS_PID" 2>/dev/null || true
    HARNESS_PID=

    SERVER_PID=$(pgrep -n -f 'build/exchange_server' 2>/dev/null || true)
    if [ -n "$SERVER_PID" ]; then
        kill -TERM "$SERVER_PID" 2>/dev/null || true
    fi

    kill -TERM "$WATCHER_PID" 2>/dev/null || true
    wait "$WATCHER_PID" 2>/dev/null || true
    WATCHER_PID=

    kill -INT "$TCPDUMP_PID" 2>/dev/null || true
    wait "$TCPDUMP_PID" 2>/dev/null || true
    TCPDUMP_PID=

    kdump -f "$DIRECTORY/server.ktrace" >"$DIRECTORY/server.kdump" 2>"$DIRECTORY/kdump.log" || true
    tcpdump -n -tttt -r "$DIRECTORY/traffic.pcap" >"$DIRECTORY/traffic.txt" 2>"$DIRECTORY/tcpdump-read.log" || true
        cat >"$DIRECTORY/README.txt" <<EOF
Experiment $NUMBER evidence

harness.log       Harness output and timing.
states.log        100 ms snapshots from sockstat, netstat, ps, and procstat.
traffic.pcap      Binary packet capture; inspect with tcpdump -r.
traffic.txt       Decoded packet capture.
server.ktrace     Raw FreeBSD syscall trace.
server.kdump      Human-readable decoded syscall trace.

Useful commands:
    less harness.log
    less states.log
    less traffic.txt
    less server.kdump
    tcpdump -n -tttt -r traffic.pcap
    grep -n 'ESTABLISHED\|LISTEN\|CLOSE_WAIT\|TIME_WAIT' states.log
    grep -n 'kevent\|accept\|read\|send\|close' server.kdump
EOF

    echo "Experiment $NUMBER complete."
    echo "  Harness:  $DIRECTORY/harness.log"
    echo "  States:   $DIRECTORY/states.log"
    echo "  Packets:  $DIRECTORY/traffic.txt"
    echo "  Syscalls: $DIRECTORY/server.kdump"
    echo
}

# Experiments 1 and 3 wait for Ctrl-C in the harness. The other durations allow
# their built-in phases and observation windows to finish normally.
run_experiment 1 12
run_experiment 2 30
run_experiment 3 12
run_experiment 4 22
run_experiment 5 22
run_experiment 6 32
run_experiment 7 38
run_experiment 8 50

echo "All experiments complete. Results are under $OBSERVATIONS."
