#!/usr/bin/env bash
# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
# Source: py/samp_usdedit/demo.sh
#

# Run the warehouse demo on a local X2 instance.
#   demo.sh start [-hz:H] [-ckpt:S] [-port:P] [-fg]
#                                           set up what is missing, and start the instance,
#                                           the composer, the environment, the carts and the page
#   demo.sh carts [-hz:H] [-ckpt:S] [name...]
#                                           set up what is missing on the instance, run the
#                                           named carts, alice, bob or carol, and delete
#                                           the others
#   demo.sh quake [-force:G] [-sec:S]       shake the warehouse at G g (0.9) for S seconds (6),
#                                           as the page's earthquake button does
#   demo.sh stop                            stop the page and the instance, carts included
#   demo.sh status                          say what runs
#   demo.sh wipe                            stop, and delete the instance, so the next
#                                           start makes a fresh one
# -hz:H is the positions a second a cart publishes.  Without it a running cart keeps
# its rate, and a new one publishes 30.  -ckpt:S is the seconds between the composer's
# checkpoints, 0 for none; without it a running composer keeps its own, and a new one
# takes 10.  -port:P is the page's port (5180), and -fg keeps start in the foreground
# until Ctrl-C or the end of stdin, then stops it all.
# start runs the demo's own instance, temp/samp_usdedit/x2sup, which keeps its streams,
# so a start after a stop goes on with the history it had, and the carts that ran in it.  carts and quake act
# on the instance that $X2INITDIR names, else the one temp/x2dir points at, so it also
# sets the demo up on a cluster that bin/x2sup -i -temp -ui started, from the Demo tab of
# its x2ui, which serves the page at /demo/usdedit/.
# It is a script because it starts processes of several languages, which no C++ tool runs.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root"
export PYTHONPATH="$root/build/release/so:$root/py:$here:$root/temp/samp_usdedit/pylib"
INSTANCE=temp/samp_usdedit/x2sup
PROC=dev3.x2sup-0-0
SCENE=temp/samp_usdedit/factory/factory.usda
RUN=temp/samp_usdedit/run
LOG=$INSTANCE/$PROC.log
CART=$(python3 -s -c 'import factory; print(*factory.WRITER)')

usage() {
    # the comment block from its first line to the line before the code
    sed -n '/^# Run the warehouse demo/,/^[^#]/{/^#/p}' "$0" | sed 's/^# \{0,1\}//'
}

verb=${1:-}
[ $# -gt 0 ] && shift
FG=
PORT=5180
HZ=
CKPT=
FORCE=
SEC=
NAME=()
for a in "$@"; do
    case "$a" in
        -port:*) PORT=${a#-port:} ;;
        -hz:*) HZ=${a#-hz:} ;;
        -ckpt:*) CKPT=${a#-ckpt:} ;;
        -fg) FG=1 ;;
        -force:*) FORCE=${a#-force:} ;;
        -sec:*) SEC=${a#-sec:} ;;
        -*) echo "demo.sh: unknown flag $a" >&2; usage >&2; exit 2 ;;
        *) NAME+=("$a") ;;
    esac
done
if [ -n "$HZ" ] && ! { [[ $HZ =~ ^[0-9]+(\.[0-9]+)?$ ]] && [ "${HZ%%.*}" -ge 1 ]; }; then
    echo "demo.sh: -hz:$HZ is not a rate of 1 or more" >&2
    exit 2
fi
if [ -n "$CKPT" ] && ! [[ $CKPT =~ ^[0-9]+(\.[0-9]+)?$ ]]; then
    echo "demo.sh: -ckpt:$CKPT is not a number of seconds" >&2
    exit 2
fi
for n in "${NAME[@]}"; do
    [ "$verb" = carts ] || { echo "demo.sh: only carts takes names" >&2; exit 2; }
    [[ " $CART " == *" $n "* ]] || { echo "demo.sh: no cart is named $n; the carts are $CART" >&2; exit 2; }
done
# carts and quake act on the instance their shell reaches; every other verb on the demo's own
[ "$verb" = carts ] || [ "$verb" = quake ] || export X2INITDIR=$INSTANCE
mkdir -p "$RUN"

# The pid that the file $1 names when that process is alive; fails otherwise.
alive() {
    local pid
    pid=$(cat "$1" 2>/dev/null) && kill -0 "$pid" 2>/dev/null && echo "$pid"
}

# Send the x2cli commands on stdin to the instance, with every argument after them.
x2cli() {
    timeout 30 bin/x2cli -r "$@"
}

# The row of userproc $1, as ssim, or nothing when it does not exist.
userproc_row() {
    echo "userproc $1" | x2cli -ssim 2>/dev/null | grep '^x2rest.Userproc ' || true
}

# True when the userproc row $1 runs or is due to restart.  One that used up its
# -maxrestart keeps target:start but stands at state:stop.
live() {
    [[ $1 == *" target:start "* && ( $1 == *" state:run "* || $1 == *" state:wait "* ) ]]
}

# Make userproc $1 run the command $2: keep it when it is meant to run that command,
# and otherwise create it, or re-create it when it is stopped or runs another.
userproc_set() {
    local old out
    old=$(userproc_row "$1")
    live "$old" && [[ $old == *"cmd:\"$2\""* ]] && return 0
    [ -z "$old" ] || echo "userproc $1 -del" | x2cli >/dev/null
    # the del answers once its delete applies; the loop rides out a create the cluster refuses for another reason
    for _ in $(seq 30); do
        out=$(echo "userproc $1 -create -t:native-api -maxrestart:100 -cmd:'$2'" | x2cli 2>&1) && return 0
        sleep 1
    done
    echo "demo.sh: userproc $1 -create was refused for 30 s: $out" >&2
    exit 1
}

# Delete userproc $1 when it exists, and wait until its row is gone, so the caller
# creates it afresh.
userproc_del() {
    [ -z "$(userproc_row "$1")" ] && return 0
    echo "userproc $1 -del" | x2cli >/dev/null
    for _ in $(seq 30); do
        [ -z "$(userproc_row "$1")" ] && return 0
        sleep 1
    done
    echo "demo.sh: userproc $1 still exists 30 s after its delete" >&2
    exit 1
}

# Delete cart $1.  The delete sends SIGTERM and keeps the cart's bridge until it exits,
# so the cart hides itself on the way out.
cart_del() {
    echo "userproc $1 -del" | x2cli >/dev/null
}

# Run each cart that $@ names, each a native-api userproc named after its writer, and
# delete every other cart.  A cart that runs at another rate than -hz is re-created.
carts() {
    local n row
    for n in $CART; do
        row=$(userproc_row "$n")
        if [[ " $* " != *" $n "* ]]; then
            [ -z "$row" ] || { cart_del "$n"; echo "$n: deleted"; }
        elif [ -z "$HZ" ] && live "$row"; then
            echo "$n: runs at $(grep -o ' -hz:[^ "]*' <<<"$row" | cut -d: -f2) Hz"
        else
            userproc_set "$n" "env PYTHONPATH=$PYTHONPATH python3 -s -u $here/cart.py -name:$n -hz:${HZ:-30}"
            echo "$n: runs at ${HZ:-30} Hz"
        fi
    done
}

# Install usd-core and MuJoCo, write the factory, export its geometry and build the page
# that x2ui serves, each only when it is missing or older than what it is made from.
setup() {
    if ! python3 -s -c 'import pxr' 2>/dev/null; then
        python3 -m pip install -q --target temp/samp_usdedit/pylib usd-core
    fi
    if ! python3 -s -c 'import mujoco' 2>/dev/null; then
        python3 -m pip install -q --target temp/samp_usdedit/pylib mujoco
    fi
    python3 -s -c 'import pyx2' 2>/dev/null || { echo "demo.sh: pyx2 is missing; build it with ai" >&2; exit 1; }
    [ "$SCENE" -nt py/samp_usdedit/factory.py ] || python3 -s py/samp_usdedit/factory.py -out:$SCENE
    [ temp/samp_usdedit/web/manifest.json -nt "$SCENE" ] || python3 -s py/samp_usdedit/export.py -base:$SCENE -out:temp/samp_usdedit/web
    [ temp/samp_usdedit/web/nav.json -nt py/samp_usdedit/grid.py ] && [ temp/samp_usdedit/web/nav.json -nt "$SCENE" ] \
        || python3 -s py/samp_usdedit/grid.py -out:temp/samp_usdedit/web
    [ -d ts/samp_usdedit/node_modules ] || (cd ts/samp_usdedit && pnpm install)
    if [ -z "$(find ts/samp_usdedit/dist/index.html -newer temp/samp_usdedit/web/manifest.json 2>/dev/null)" ] \
        || [ -n "$(find ts/samp_usdedit/src ts/samp_usdedit/index.html -newer ts/samp_usdedit/dist/index.html)" ]; then
        pnpm -C ts/samp_usdedit build >"$RUN/build.log" 2>&1 || { tail -5 "$RUN/build.log" >&2; exit 1; }
    fi
}

# Make the streams, the composer and the environment when the instance lacks them.  The
# composer reads partition /sys/txn/part-1, which every writer's stream is embedded in.
# On an instance made without isolpart:1 the partition also carries other streams,
# which it skips.  Only root, as the carts, the environment and the composer run, writes or
# creates under /public/samp_usdedit, and anyone reads it.  The one exception is
# in/web, which every page writes in a lane of its own; the composer then grants an
# edit of a box to the writer the box names.  A composer that starts with no cut
# /cut/samp_usdedit writes the view from its first position, so the view is made empty
# for it.  A read of the deleted view stays silent, so env and the carts are deleted
# with it and start again on the new view.  A composer that keeps running, the one
# userproc_set leaves as it is, keeps its view.
start_composer() {
    local row keep n cmd fresh
    row=$(userproc_row usdcompose)
    keep=
    [ -z "$CKPT" ] && live "$row" && [[ $row == *" -ckpt_sec:"* ]] && keep=Y
    cmd="env PYTHONPATH=$PYTHONPATH python3 -s -u $here/compose.py -base:$root/$SCENE -ckpt_sec:${CKPT:-10}"
    fresh=
    [ -z "$keep" ] && ! { live "$row" && [[ $row == *"cmd:\"$cmd\""* ]]; } && fresh=Y
    if [ -n "$fresh" ] && ! echo 'ls /cut/samp_usdedit' | x2cli 2>/dev/null | grep -q samp_usdedit; then
        echo 'path /public/samp_usdedit/view -del' | x2cli >/dev/null 2>&1 || true
        for n in env $CART; do
            userproc_del "$n"
        done
    fi
    printf '%s\n' 'path /public/samp_usdedit/in -create -t:dir -p' \
        'acl /public/samp_usdedit -addperm:all:-wc' 'acl /public/samp_usdedit -addperm:root:+rwc' \
        'path /public/samp_usdedit/view -create -keyed' 'path /public/samp_usdedit/state -create' \
        'path /public/samp_usdedit/in/web -create -parent:/sys/txn/part-1' \
        'acl /public/samp_usdedit/in/web -addperm:all:+w' | x2cli
    if [ -n "$keep" ]; then
        echo "usdcompose: checkpoints every $(grep -o ' -ckpt_sec:[^ "]*' <<<"$row" | cut -d: -f2) s"
    else
        userproc_set usdcompose "$cmd"
        echo "usdcompose: checkpoints every ${CKPT:-10} s"
    fi
    userproc_set env "env PYTHONPATH=$PYTHONPATH python3 -s -u $here/env.py"
    echo "env: runs"
}

# Start the instance, on its files when an earlier start made them; make the streams
# and the composer, which reads the partition every cart's stream is embedded in; wait
# until the composer follows the partition.
start_instance() {
    if alive $INSTANCE/$PROC.pid >/dev/null; then
        echo "instance: running"
    else
        # an instance whose composer ran once holds the demo's streams, so it starts
        # on its files; any other starts fresh, which empties $INSTANCE
        grep -q 'samp_usdedit.compose  ready' "$LOG" 2>/dev/null && touch "$INSTANCE/samp_usdedit.made"
        echo "instance: starting  (log $LOG)"
        if [ -f "$INSTANCE/samp_usdedit.made" ]; then
            bin/x2sup -temp -reusefs -daemon -proc:$PROC -initdir:$INSTANCE -topo_opts:isolpart:1 </dev/null >>"$RUN/x2sup.out" 2>&1 || true
            alive $INSTANCE/$PROC.pid >/dev/null || { tail -3 "$RUN/x2sup.out" >&2; exit 1; }
        else
            bin/x2sup -temp -daemon -proc:$PROC -initdir:$INSTANCE -topo_opts:isolpart:1 </dev/null >>"$RUN/x2sup.out" 2>&1
        fi
    fi
    start_composer >>"$RUN/x2sup.out" 2>&1
    touch "$INSTANCE/samp_usdedit.made"
    echo -n "instance: waiting for the composer"
    local proc line
    for i in $(seq 300); do
        alive $INSTANCE/$PROC.pid >/dev/null || { echo; echo "instance: the supervisor exited; see $LOG" >&2; exit 1; }
        proc=$(userproc_row usdcompose | grep -o ' proc_id:[^ ]*' | cut -d: -f2)
        line=$(grep "samp_usdedit.compose  ready.*  proc_id:${proc:-none}\$" "$LOG" 2>/dev/null | tail -1)
        [ -n "$line" ] && break
        sleep 1
        [ $((i % 10)) -eq 0 ] && echo -n .
    done
    echo
    echo "${line:-instance: the composer is not ready after 300 s; see $LOG}"
}

# Serve the page with vite, in the background.
start_page() {
    if alive "$RUN/vite.pid" >/dev/null; then
        echo "page: running; stop it to change its port"
        return
    fi
    if ss -ltn | grep -q ":$PORT "; then
        echo "page: port $PORT is taken by another process; stop it first" >&2
        exit 1
    fi
    # the page reaches the gateway of this instance, whichever env slot it took
    local gw
    gw=$(bin/x2cfg -gw:http-0)
    (cd ts/samp_usdedit && USDEDIT_PORT=$PORT USDEDIT_GW=http://$gw exec setsid node_modules/.bin/vite) </dev/null >"$RUN/vite.log" 2>&1 &
    echo $! >"$RUN/vite.pid"
    for _ in $(seq 30); do
        ss -ltn | grep -q ":$PORT " && break
        sleep 1
    done
    echo "page: http://127.0.0.1:$PORT/  (log $RUN/vite.log)"
}

# Stop the process that the pid file $1 names with signal $2, waiting up to $3 seconds.
stop_pid() {
    local pid
    pid=$(alive "$1") || { rm -f "$1"; return 0; }
    kill "-$2" "$pid"
    for _ in $(seq "$3"); do
        kill -0 "$pid" 2>/dev/null || break
        sleep 1
    done
    kill -0 "$pid" 2>/dev/null && kill -KILL "$pid"
    rm -f "$1"
}

stop_all() {
    stop_pid "$RUN/vite.pid" TERM 10
    echo "page: stopped"
    stop_pid $INSTANCE/$PROC.pid TERM 120
    echo "instance: stopped"
}

status() {
    local pid
    if pid=$(alive $INSTANCE/$PROC.pid); then
        echo "instance: running, pid $pid"
        # one line per userproc: its name, its state, and the flags of its command
        echo 'userproc %' | x2cli -ssim | sed -n 's/^x2rest.Userproc .* name:\([^ ]*\) .* state:\([^ ]*\) .*\.py\( [^"]*\)\{0,1\}".*/\1: \2 \3/p' || true
    else
        echo "instance: stopped"
    fi
    if pid=$(alive "$RUN/vite.pid"); then echo "page: pid $pid, $(grep -o 'http://[^/]*/' "$RUN/vite.log" | head -1)"; else echo "page: stopped"; fi
}

case "$verb" in
    start)
        # in the foreground, any exit stops what the start has started so far; read is a
        # builtin, so a TERM runs the trap at once
        if [ -n "$FG" ]; then
            trap stop_all EXIT
            trap 'exit 0' INT TERM
        fi
        setup
        start_instance
        carts $CART
        start_page
        if [ -n "$FG" ]; then
            echo "DEMO_READY  page:http://127.0.0.1:$PORT/  (Ctrl-C or the end of stdin stops the demo)"
            while read -r _; do :; done
        fi
        ;;
    carts)
        setup
        start_composer >"$RUN/composer.out" 2>&1 || { cat "$RUN/composer.out" >&2; exit 1; }
        carts "${NAME[@]}"
        ;;
    quake)
        python3 -s -u "$here/quake.py" ${FORCE:+-force:$FORCE} ${SEC:+-seconds:$SEC}
        ;;
    stop) stop_all ;;
    wipe)
        # the next start makes a fresh instance, with an empty history
        stop_all
        rm -rf "$INSTANCE"
        echo "instance: wiped; demo.sh start makes a fresh one"
        ;;
    status) status ;;
    *)
        usage
        exit 2
        ;;
esac
