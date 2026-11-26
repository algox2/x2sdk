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
# Target: samp_tsdb (exe) -- Sample time-series database: text points into one-second bars and multires rollups
# Exceptions: yes
# Source: cpp/samp_tsdb/demo.sh
#
# Play the steps of the TimeSeries: Energy Grid demo (txt/x2ui/tsdb.md) on the cluster that x2cfg -p names.
#   demo.sh load                make the streams, the bar reader and the Elexon source, fetch
#                               the 9 Aug 2019 blackout from NESO, and wait until the year is in
#   demo.sh noisy               backtest rule a '<49.9 for 30s' on the year
#   demo.sh tight               backtest rule b '<49.8 for 5s', and clear the later steps
#   demo.sh drill               replay the 2019 blackout at 12x as live points, and wait for
#                               rule b to fire
#   demo.sh kill                kill rule b mid-dip, count its alert records and pager lines,
#                               and compare a shadow replay from the pin
#   demo.sh yours               zoom the Frequency chart to rule b's worst alert
#   demo.sh drill-feed DIR      print the blackout in DIR/drill.txt as points stamped now
# The x2ui Demo tile runs each step from the checkout root.
# A step prints the OSC 7701 directives that x2ui reads from the shell: tabline points a tile
# at a line, note: shows a line under the step, and reset: later steps clears their marks.
# The step state, rule_*.txt, pager_*.txt, drill.txt and drill_t0.txt, is in $initdir/tsdb.
# It is a script because it drives x2cli, x2read, curl and a userproc from one shell.

D=$(realpath "$(x2cfg -p 2>/dev/null | sed -n 's/^initdir=//p')" 2>/dev/null)/tsdb
DEMO=$(realpath "$0")

usage() {
    sed -n '2,16p' "$DEMO" | sed 's/^# \{0,1\}//'
}

# Print field $2 of the first row that x2cli prints for command $1.
q() { x2cli -r <<< "$1" 2>/dev/null | grep -o " $2:[^ ]*" | head -1 | cut -d: -f2-; }
# Print the number $1 with thousands commas.
g() { sed ':a;s/\B[0-9]\{3\}\>/,&/;ta' <<< "$1"; }
# Print field $1 of the ssim row $2.
f() { grep -o " $1:[^ ]*" <<< " $2" | cut -d: -f2- | tr -d '"'; }
# Send the directive $* to x2ui, under the run's nonce that x2ui exports as X2UI_NONCE.
say() { printf '\033]7701;%s;%s\007' "${X2UI_NONCE:-}" "$*"; }
# Print time $1 in UTC, in format $2.
u() { date -u -d "$1" "+${2:-%Y-%m-%d %H:%M} UTC"; }
# Print the 1 s bars of the series and range $1.
bars() { x2read -r -q -bars "/public/tsdb/bar-1s$1"; }
# Print the samp_tsdb flags of the rule $*, such as '<49.8 for 5s'.
flags() { local r="$*" h=0; r=${r// /}; [[ $r =~ for([0-9]+)s?$ ]] && h=${BASH_REMATCH[1]} && r=${r%for*}; echo "-line:${r:1} -hold:$h"; }
# Print rule b's drill alert records that start at $1 and have state $2.
alerts() { x2read -r -q '/public/tsdb/alerts/b[blackout.drill.freq]@..eof' 2>/dev/null | grep "start:$1" | grep "state:$2"; }
# Print the 2019 time and frequency of the drill bar $1, if the bar is from the current drill.
# The drill starts at 1565365900, 2019-08-09 15:51:40 UTC, and plays 12 points of 2019 a second.
# The bar of drill second s - d0 holds the 2019 seconds (s - d0) * 12 to (s - d0) * 12 + 11,
# and its vend is the last of them, so + 11.
at2019() {
    local s=$(f start "$1") d0=$(cat $D/drill_t0.txt)
    [ -n "$s" ] && s=$(date -d "$s" +%s) && [ $s -ge $d0 ] && echo "  $(TZ=Europe/London date -d @$(( 1565365900 + (s - d0) * 12 + 11 )) '+%H:%M:%S %Z') 9 Aug 2019: $(f vend "$1") Hz"
}
# Print the x2cli commands that make the alert stream of rule $1 and its daily bars.
mkalerts() {
    local p=/public/tsdb/alerts/$1
    printf '%s\n' "path /public/tsdb/alerts -create -t:dir" "path $p /public/tsdb/state/alerts_$1 -create" "acl $p -addperm:all:-w" "index $p:timeseries -history -create" "index $p:count -history -field:x2.MetricBlockMsg/metric -create" "index $p:1d -indextype:multires -period:86400 -nbar:366 -max_age:1576800000 -create"
}
# Print the peak and the peak time of rule $1's alert farthest past its line.
# A key history read prints each alert inside a quoted data: attribute, whose quote
# closes the last field.
worst() {
    x2read -r -q "/public/tsdb/alerts/$1[gb.freq]@..eof" 2>/dev/null | grep state:end | awk '{ for (i = 1; i <= NF; i++) { k = $i; sub(/:.*/, "", k); val = substr($i, length(k) + 2); sub(/[\047"]$/, "", val); v[k] = val } print v["peak"], v["tpeak"] }' | sort -n | head -1
}
# Point the Frequency chart at the 8 hours around time $1.
zoom() { say "tabline tsdb/freq: /public/tsdb/bar-1s[gb.freq] -res:48,10m -utc:Y -end:$(( $(date -u -d "$1" +%s) + 14400 ))"; }
# Start rule $2 in slot $1 (a or b) from the first point, and report its backtest of the year.
rule() {
    local s=$1 r=$2 p=/public/tsdb/alerts/$1 eof t0 ts m ms rows n ne nd span w e rate first
    printf '%s\n' "userproc tsdb_rule_$s -del" "path $p /public/tsdb/state/alerts_$s /cut/tsdb_alerts_$s -del" | x2cli -r >/dev/null 2>&1
    rm -f $D/pager_$s.txt
    echo "$r" > $D/rule_$s.txt
    mkalerts $s | x2cli -r >/dev/null 2>&1
    sleep 2
    eof=$(q 'stream /public/tsdb/points_in -ssim' nmsg)
    t0=$(date +%s%N)
    ts=$(date +%Y-%m-%dT%H:%M:%S.%N)
    x2cli -r <<< "userproc tsdb_rule_$s -t:native-api -create -maxrestart:1000 -cmd:'samp_tsdb -event -match:%freq $(flags $r) -pager:$D/pager_$s.txt -in:/public/tsdb/points_in -out:$p -cut:/cut/tsdb_alerts_$s -snap:/public/tsdb/state/alerts_$s'" >/dev/null
    for i in $(seq 240); do
        m=$(x2cli -r <<< "metric tsdb_rule_$s.samp_tsdb-inpos -ssim" 2>/dev/null)
        [[ "$(f tlast "$m")" > "$ts" ]] && [ "$(f vlast "$m")" -ge "$eof" ] 2>/dev/null && break
        sleep 0.25
    done
    ms=$(( ($(date +%s%N) - t0) / 1000000 ))
    rows=$(x2read -r -q "$p[gb.freq]@..eof")
    n=$(grep -c 'state:start' <<< "$rows")
    ne=$(grep -c 'state:end' <<< "$rows")
    nd=$(grep 'state:start' <<< "$rows" | grep -o ' start:[^T]*' | sort -u | wc -l)
    first=$(f start "$(bars ':1d[gb.freq]@..eof' | head -1)")
    span=$(( ($(date -u -d "$(date -u +%F)" +%s) - $(date -u -d "${first%%T*}" +%s)) / 86400 + 1 ))
    w=$(grep 'state:start' <<< "$rows" | awk -v s=$(date -u -d '7 days ago' +%Y-%m-%dT%H:%M:%SZ) '{ for (i = 1; i <= NF; i++) if ($i ~ /^start:/ && substr($i, 7) >= s) k++ } END { print k + 0 }')
    rate=$(awk -v n=$n -v d=$span 'BEGIN { if (n >= d) printf "%d a day", n / d; else if (n > 0) printf "one every %d days", d / n + 0.5; else printf "never" }')
    echo "rule $s: gb.freq $r"
    echo "  read $(g $eof) points ($span days) in $(awk -v m=$ms 'BEGIN { printf "%.1f", m / 1000 }') s"
    echo "  fired $(g $n) times on $nd of $span days: $rate"
    [ $n -gt $ne ] && echo "  one alert is still open: the series is past the line now"
    [ $w -gt 0 ] && echo "  last 7 days: $w alert$([ $w -gt 1 ] && echo s), a page every $(awk -v m=$(( 10080 / w )) 'BEGIN { if (m < 120) printf "%d minutes", m; else if (m < 2880) printf "%d hours", m / 60 + 0.5; else printf "%d days", m / 1440 + 0.5 }')"
    e=$(worst $s)
    if [ -n "$e" ]; then
        echo "  farthest past the line: ${e% *} Hz, $(u "${e#* }")"
        zoom "${e#* }"
        echo "  the Frequency chart shows the 8 hours around it;"
        echo "  double-click it to zoom out"
    fi
    echo "  the same process, pid $(q "userproc tsdb_rule_$s -ssim" pid), now reads live points"
    say "note: $r: $(g $n) alerts a year, $rate"
}
# Print the number of records on stream $1.
c() { q "stream $1 -ssim" nmsg; }
# Print the start of the newest 1 s bar of gb.freq.
last() { f start "$(bars '[gb.freq]@-1..' | tail -1)"; }
# Succeed if time $1 is less than an hour old.
fresh() { [ -n "$1" ] && [ $(( $(date +%s) - $(date -d "$1" +%s) )) -lt 3600 ]; }
# Print the blackout in $1/drill.txt as points of blackout.drill.freq, 12 a second, stamped from
# now, then a nan that ends the last bar.  The drill userproc runs it, with its output on points_in.
drill_feed() {
    local d=$1 t0 i v
    t0=$(date +%s)
    echo $t0 > $d/drill_t0.txt
    i=0
    while read v; do
        printf 'blackout.drill.freq %s %d.%03d\n' $v $((t0 + i / 12)) $(((i % 12) * 1000 / 12))
        i=$((i + 1))
        sleep 0.083
    done < $d/drill.txt
    printf 'blackout.drill.freq nan %d\n' $((t0 + i / 12 + 1))
}

# Step 1: make the streams, the bar reader and the Elexon source, fetch the drill, and wait
# until the bars reach now.  The indexes come before the reader, since an index covers the
# records committed after it.  The reader is the one writer of the bar stream, because a
# checkpointed output is written by position; the acl denies write to every principal but root.
step_load() {
    clear
    mkdir -p $D
    had=$(q 'userproc tsdb_read -ssim' name)
    held=$(c /public/tsdb/bar-1s)
    { printf '%s\n' "path /public/tsdb -create -t:dir" "path /public/tsdb/state -create -t:dir" "path /public/tsdb/points_in /public/tsdb/bar-1s /public/tsdb/state/bar_reader -create" "path /topic/public.tsdb.points_in -create -linkto:/public/tsdb/points_in" "acl /public/tsdb/bar-1s -addperm:all:-w" "index /public/tsdb/bar-1s:timeseries -history -field:x2.MetricBlockMsg/metric -create"
      [ "${held:-0}" = 0 ] && echo "index /public/tsdb/bar-1s:1s -indextype:multires -period:1 -nbar:600 -max_age:94608000 -create"
      printf '%s\n' "index /public/tsdb/bar-1s:10s -indextype:multires -period:10 -nbar:360 -max_age:94608000 -create" "index /public/tsdb/bar-1s:1m -indextype:multires -period:60 -nbar:1440 -max_age:94608000 -create" "index /public/tsdb/bar-1s:10m -indextype:multires -period:600 -nbar:1008 -max_age:94608000 -create" "index /public/tsdb/bar-1s:1h -indextype:multires -period:3600 -nbar:720 -max_age:157680000 -create" "index /public/tsdb/bar-1s:1d -indextype:multires -period:86400 -nbar:366 -max_age:1576800000 -create"
      mkalerts a
      mkalerts b
      printf '%s\n' "userproc tsdb_read -t:native-api -create -maxrestart:1000 -cmd:'samp_tsdb -in:/public/tsdb/points_in -out:/public/tsdb/bar-1s -cut:/cut/tsdb_bar_reader -snap:/public/tsdb/state/bar_reader'" "userproc tsdb_gbgrid -create -maxrestart:1000 -out:/public/tsdb/points_in -cmd:'samp_tsdb -gbgrid -days:365'"
    } | x2cli -r >/dev/null 2>&1
    if [ -n "$had" ]; then
        echo 'already set up: the streams, the bar reader and'
        echo 'the Elexon source run on this cluster'
    else
        echo 'made the point and bar streams, rollups from 1 s'
        echo 'to a day, the bar reader, and the Elexon source'
    fi
    if [ -s $D/drill.txt ]; then
        echo 'the 9 Aug 2019 blackout is cached for the drill'
    else
        curl -sfL -o $D/f-2019-8.zip 'https://api.neso.energy/dataset/cb1cc925-ecd8-4406-b021-3a3f368196e1/resource/819a0821-cc6d-4909-a1ea-7dba5cab0c33/download/f-2019-8.zip'
        unzip -p $D/f-2019-8.zip 2>/dev/null | awk -F, '$1 >= "2019-08-09 16:51:40" && $1 < "2019-08-09 16:58:00" { print $2 }' > $D/drill.txt
        rm -f $D/f-2019-8.zip
        if [ -s $D/drill.txt ]; then
            echo "fetched the 9 Aug 2019 blackout from NESO: $(grep -c . $D/drill.txt) s"
        else
            echo 'fetching the 2019 blackout from NESO failed: no drill'
        fi
    fi
    a=$(c /public/tsdb/points_in)
    k=$(c /public/tsdb/bar-1s)
    t=$(last)
    i=0
    while ! fresh "$t" && [ $i -lt 120 ]; do
        sleep 5
        i=$((i + 1))
        b=$(c /public/tsdb/points_in)
        l=$(c /public/tsdb/bar-1s)
        t=$(last)
        echo "to ${t:0:10}: $(g $(( (b - a) / 5 ))) points/s in, $(g $(( (l - k) / 5 ))) blocks/s out"
        a=$b
        k=$l
    done
    if fresh "$t"; then
        np=$(bars ':1h[gb.freq]@..eof' | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^n:/) s += substr($i, 3) } END { print s + 0 }')
        echo "the year is in: $(g $(c /public/tsdb/points_in)) records of 8 series,"
        echo "$(g $np) of them grid frequency, up to $(u "$t" %H:%M)"
        say "note: $(g $np) frequency points, a year to now"
        say "reset: later steps"
    else
        echo 'the load failed to reach now in 10 minutes: is Elexon down?'
    fi
}

# Steps 2 and 3: backtest a rule.  The tabline sets the rule's tile to its own line, because
# that makes the chart read its daily bars again: the chart rereads 1d bars once a day.
step_noisy() {
    clear
    if [ -d $D ]; then
        rule a '<49.9 for 30s'
        say 'tabline tsdb/rulea: /public/tsdb/alerts/a[gb.freq] -res:1095,8h -charttype:bar -utc:Y'
    else
        echo 'refused: set the sample up first, step 1'
    fi
}
step_tight() {
    clear
    if [ -d $D ]; then
        rule b '<49.8 for 5s'
        say 'reset: later steps'
        say 'tabline tsdb/ruleb: /public/tsdb/alerts/b[gb.freq] -res:1095,8h -charttype:bar -utc:Y'
    else
        echo 'refused: set the sample up first, step 1'
    fi
}

# Step 4: pin rule b's position, start the drill userproc, and wait for rule b's alert.
step_drill() {
    clear
    pb=$(q 'userproc tsdb_rule_b -ssim' pid)
    if [ -z "$pb" ] || [ ! -s $D/drill.txt ]; then
        echo 'refused: start rule b first, steps 1 to 3'
        return
    fi
    x2cli -r <<< 'userproc tsdb_drill -del' >/dev/null 2>&1
    echo 'blackout.drill.freq nan' | x2write -r -q -stream:/public/tsdb/points_in -payload:text -printacks:N
    printf '%s\n' 'path /cut/tsdb_alerts_b_pin -del' 'path /cut/tsdb_alerts_b_pin -create -linkto:/cut/tsdb_alerts_b/' | x2cli -r >/dev/null 2>&1
    t0=$(date +%s)
    echo $t0 > $D/drill_t0.txt
    say 'reset: later steps'
    say 'tabline tsdb/live: /public/tsdb/bar-1s[gb.freq,blackout.drill.freq] -res:300,1s -utc:Y'
    x2cli -r <<< "userproc tsdb_drill -create -out:/public/tsdb/points_in -cmd:'bash \"$DEMO\" drill-feed \"$D\"'" >/dev/null
    echo 'the drill replays 9 Aug 2019 from 16:51:40 BST,'
    echo '12 of its seconds a second, stamped as now'
    echo "rule b, $(cat $D/rule_b.txt), is pid $pb: the process"
    echo 'that backtested the year now watches the drill'
    hit=
    for i in $(seq 25); do
        sleep 2
        at2019 "$(bars '[blackout.drill.freq]@-1..' | tail -1)"
        hit=$(alerts '' start | tail -1)
        [ -n "$hit" ] && [ $(date -d "$(f start "$hit")" +%s) -ge $t0 ] && break
        hit=
    done
    if [ -n "$hit" ]; then
        S=$(f start "$hit")
        echo "ALERT: rule b fired, the dip began $(u "$S" %H:%M:%S)"
        echo 'an alert record on /public/tsdb/alerts/b, the stream'
        echo 'MQTT, Kafka and NATS subscribers read'
        echo 'the dip is still open: kill rule b now, next step'
        say "note: rule b fired at $(u "$S" %H:%M:%S), live"
    else
        echo "rule b, $(cat $D/rule_b.txt), did not fire on the drill."
        echo 'Run step 3 again, then the drill.'
    fi
}

# Step 5: SIGKILL rule b mid-dip, wait for its restart and for the dip to end, count the alert
# records and the pager lines, and compare a shadow replay of rule b from the pin.
step_kill() {
    clear
    S=$(f start "$(alerts '' start | tail -1)")
    if [ -z "$S" ]; then
        echo 'refused: rule b has no drill alert yet: run the drill'
        return
    elif [ -n "$(alerts $S end)" ]; then
        echo 'refused: the drill alert is over: run the drill again'
        return
    fi
    p=$(q 'userproc tsdb_rule_b -ssim' pid)
    x2cli -r <<< 'userproc tsdb_rule_b -kill' >/dev/null
    echo "1. kill: SIGKILL to rule b (pid $p) mid-dip,"
    echo '   so it takes no last checkpoint'
    sleep 1
    x2cli -r <<< 'userproc tsdb_rule_b -start' >/dev/null
    r=$p
    for i in $(seq 30); do
        [ -n "$r" ] && [ "$r" != "$p" ] && break
        sleep 0.5
        r=$(q 'userproc tsdb_rule_b -ssim' pid)
    done
    echo "2. restart: x2sup runs rule b again (pid $r)"
    echo '   from its last checkpoint, then the live points'
    low=
    for i in $(seq 60); do
        [ -n "$(alerts $S end)" ] && break
        b=$(bars '[blackout.drill.freq]@-30..')
        at2019 "$(tail -1 <<< "$b")"
        lo=$(grep -o 'vmin:[^ ]*' <<< "$b" | cut -d: -f2 | sort -n | head -1)
        if [ -z "$low" ] && awk -v v=$lo 'BEGIN { exit !(v > 0 && v < 48.8) }'; then
            low=$lo
            echo "  the dip reached $lo Hz.  Below 48.8 Hz the grid"
            echo '  sheds demand: on the day 1.1 million customers'
            echo '  lost power'
        fi
        sleep 2
    done
    echo "  back across rule b's line, so it wrote the end"
    ns=$(alerts $S start | wc -l)
    ne=$(alerts $S end | wc -l)
    np=$(grep -c "start:$S" $D/pager_b.txt)
    echo "3. the alert stream holds $ns start and $ne end for"
    echo '   the dip: what MQTT, Kafka and NATS readers get'
    if [ "$np" -gt 1 ]; then
        echo '   rule b, an X2 userproc, processes the log'
        echo '   exactly once: it read the dip again and'
        echo '   wrote one alert.  A naive app over the log,'
        echo "   the pager inside rule b, paged again: $np pages"
    else
        echo '   the naive app paged once: the last checkpoint'
        echo '   fell after the alert this time'
    fi
    eval $(x2cfg -p)
    rep=$(X2TOKEN=$(x2cfg -token -user:root) samp_tsdb -event -match:%freq $(flags $(cat $D/rule_b.txt)) -in:/public/tsdb/points_in -out:/public/tsdb/alerts/b -cut:/cut/tsdb_alerts_b_pin -snap:/public/tsdb/state/alerts_b -proc:gw:127.0.0.1:$x2port,shadow:Y 2>&1 | grep shadow_report)
    o=$(f old "$rep")
    k=$(f n_old "$rep")
    if cmp -s $o ${o%old.ssim}new.ssim; then
        echo "4. replay: a shadow of rule b from a pin taken"
        echo "   before the drill wrote the same $k records,"
        echo '   every alert record since the pin'
        sh=same
    else
        echo "4. replay: the records differ:"
        echo "   diff $o ${o%old.ssim}new.ssim"
        sh=different
    fi
    say "note: X2 userproc $ns alert, naive app $np pages; replay $sh"
}

# Step 6: zoom the Frequency chart to rule b's worst alert, and hand the charts to the reader.
step_yours() {
    clear
    if [ ! -d $D ]; then
        echo 'refused: set the sample up first, step 1'
        return
    fi
    e=$(worst b)
    if [ -n "$e" ]; then
        echo "rule b's alert farthest past its line:"
        echo "  ${e% *} Hz, $(u "${e#* }")"
        echo 'the Frequency chart now draws the 8 hours around it'
        zoom "${e#* }"
    fi
    echo
    echo 'your turn: drag across a chart to zoom in, and'
    echo 'double-click it to zoom out.  The chart title shows'
    echo 'the resolution it reads: a bar a day for the year,'
    echo 'down to a bar a second for a few minutes.'
}

case ${1:-} in
    load|noisy|tight|drill|kill|yours) step_$1 ;;
    drill-feed) drill_feed "$2" ;;
    '') usage ;;
    *) usage >&2; exit 1 ;;
esac
