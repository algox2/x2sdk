## samp_vod - Sample video-on-demand index: clips, moderated chat and polls over HLS segment records
<a href="#samp_vod"></a>
samp_vod indexes a live HLS video in X2.  The video stays in its segment files,
and X2 holds one small record per segment, the chat beside the video, poll
results and clips.  A clip is a range of segments, so playing one back is three
small reads.  Viewers' chat is moderated into an approved stream and a refused
one, and a poll closes when the video reaches a given segment.

One program does all of it.  Three modes run as userprocs inside the cluster:
`-ingest`, `-moderate` and `-tally`.  The other modes are command-line actions.

### Syntax
<a href="#syntax"></a>
```usage
samp_vod: Sample video-on-demand index: clips, moderated chat and polls over HLS segment records
Usage: samp_vod [options]
    OPTION          TYPE    DFLT          COMMENT
    -chan           string  "chan1"       Channel; its streams live under /public/vod/<chan>
    -topo           string  "dev1"        (with -start, -stop) Topology of the local X2: dev1 runs one node, dev2 two
    -stop                                 Stop the local X2 that -start started, and the userprocs in it
    -start                                Start a local X2 with the channel's streams, its index and the three userprocs
    -setup                                Create the channel and its userprocs on the X2 the tools find
    -detach                               End the channel's userprocs on the X2 the tools find; its streams and clips stay
    -clear                                Stop the encoder, delete every clip and video file, cancel open polls
    -fg                                   (with -start) Keep X2 a child of this process until end of stdin
    -ingest                               Run as the ingest userproc: one segment record per new HLS segment
    -dir            string  ""            (with -start, -setup, -ingest) HLS directory whose playlist the ingest reads
    -moderate                             Run as the moderation userproc, which approves or refuses each chat line
    -words          string  "pills,spam"  (with -moderate) Comma-separated words that refuse a line holding one
    -rate_ms        int     1000          (with -moderate) Least sequencing time between two lines of one user, ms
    -tally                                Run as the tally userproc: count votes, publish poll results and live gauges
    -sim                                  Simulate five viewers who chat and vote in a poll, paced for a person
    -sim_ms         int     1500          (with -sim) Pause between two simulated lines, ms
    -poll           string  ""            Open a poll with this name
    -options        string  ""            (with -poll) Comma-separated vote options
    -segs           int     5             (with -poll) Segments the poll stays open for
    -cancel                               (with -poll) Cancel the open poll with this name
    -import         string  ""            Encode this video file into the channel as a clip named after it
    -import_max_mb  int     1024          (with -import) Most MB the channel's imports may take on disk
    -premiere                             (with -import) Encode at the video's own pace, as a live encoder does
    -clip           string  ""            Cut a clip with this name
    -from           string  ""            (with -clip) Media time the clip starts at, as mm:ss
    -to             string  ""            (with -clip) Media time the clip ends at, as mm:ss
    -play           string  ""            Write the playlist and chat of the clip with this name
    -out            string  "."           (with -play) Directory to write clip.m3u8 and chat.srt into
    -del            string  ""            Delete the clip with this name
    -proc           string  ""            How this process attaches: <proc_id>, or a key:value list
    -ckpt_every     int     10            Segments (-ingest) or records read (-moderate, -tally) between checkpoints
    -gw             string  ""            X2 gateway address(es), comma-separated (empty: every gateway node)
    -r                                    Authenticate as root
    -verbose        flag                  Verbosity level (0..255); alias -v; cumulative
    -debug          flag                  Debug level (0..255); alias -d; cumulative
    -trace          string  ""            Trace expression: log categories to enable, as category[:filter],...
    -help                                 Print help and exit; alias -h
    -version                              Print version and exit
    -signature                            Show signatures and exit; alias -sig
```

### Starting a channel
<a href="#starting-a-channel"></a>
`-start` starts a one-node X2, creates the channel's streams, and starts the
three userprocs.  Point `-dir` at the directory where the HLS encoder writes
`index.m3u8` and its segments:

```bash
samp_vod -start -dir:/data/hls
```

The X2 lives under `run/public/vod`, or under `$X2INITDIR` when it is set, and
its userprocs run in session `vod`.  `-start` begins in a fresh directory, so it
replaces only one it made, which it marks with `samp_vod.rundir`, or an empty
one; it refuses any other with `samp_vod.foreign_rundir`, touching nothing.
`-stop` ends the session and the X2, whatever `-topo` started it, and refuses
the same directories `-start` does.  With
`-fg`, samp_vod stays in the foreground, prints `samp_vod.ready`, and stops the
X2 when its stdin ends.  A test uses this form, since the X2 cannot outlive it.

### Running on an X2 that is already up
<a href="#running-on-an-x2-that-is-already-up"></a>
`-setup` puts the channel on the X2 the tools find, the one `$X2INITDIR` names
or else the one the tree's `temp/x2dir` points to, such as a plain
`x2sup -temp`:

```bash
samp_vod -setup -dir:/data/hls
```

It creates the streams, the index, session `vod` and the three userprocs, and
links `vod/<chan>` in that instance's directory to `-dir`, where x2ui serves the
video from.  What exists is kept, so running it again changes nothing, and a
channel half set up is completed.  An ingest that already reads another
directory is refused with `samp_vod.chan_dir`, because the channel's segment
records name that directory's files.

`-detach` deletes session `vod`, which ends the three userprocs and the x2ui
demo's encoder.  The X2, the channel's streams and its clips stay, and a later
`-setup` resumes the userprocs from their checkpoints.  `-detach` fails with
`samp_vod.no_x2` when no X2 answers.

An X2 runs one channel.  A `-setup` or a `-detach` naming another `-chan` than
the running one is refused with `samp_vod.chan_other`.

`-chan` names the channel, `chan1` by default, and every path below lies under
`/public/vod/<chan>`:

| path            | written by       | holds |
| --------------- | ---------------- | ----- |
| `chat/raw`      | viewers, `-poll` | every line viewers type, and poll opens and cancels |
| `chat/approved` | the moderator    | the lines it approved, and the poll records |
| `chat/reject`   | the moderator    | the lines it refused, with the rule |
| `seg`           | the ingest       | one record per segment, indexed by segment number |
| `poll`          | the tally        | one result or cancel per poll |
| `clip`          | `-clip`, `-del`  | one record per clip, by name |
| `view`          | x2ui's viewers   | one record per seek, clip pick or page of chat read back |
| `snap/<role>`   | each userproc    | its checkpoints |

The streams take the grants of `/public`, so a browser, whether it signs in as
`ui` or connects as `anon`, writes `view` and `chat/raw`.  The same grants let
any client write `chat/approved`: the moderator is its one writer among the
channel's processes, and no ACL row keeps another client off it.

### Chat and moderation
<a href="#chat-and-moderation"></a>
A viewer's line is a `SampVodChatMsg` written to `chat/raw`:

```bash
echo 'ams.SampVodChatMsg  user:alice  text:"hi all"' \
  | x2write -stream:/public/vod/chan1/chat/raw -payload:x2msg
```

The moderator refuses a line that holds a word of `-words`, compared without
case.  It also refuses a user's line that comes less than `-rate_ms` after that
user's previous one.  A refused line lands on `chat/reject` with its reason:

```
ams.SampVodRejectMsg  user:bob  reason:word  text:"cheap pills here"
ams.SampVodRejectMsg  user:bob  reason:rate  text:sorry
```

The rate rule measures the time X2 sequenced each line, so a restarted moderator
makes every decision again the same way.

### Polls
<a href="#polls"></a>
Open a poll with its options and the number of segments it stays open for:

```bash
samp_vod -poll:mvp -options:a,b -segs:2
```

A poll and each option are named by 1 to 32 letters, digits, `_` or `-`, a
poll lists 1 to 16 options, none twice, and `-segs` is at least 1.  `-poll` refuses anything else
with `samp_vod.bad_poll`, and the tally refuses a poll record written to
`chat/raw` directly with `samp_vod.poll_refused`.

A viewer votes with a chat line `!vote <option>`, which counts for every open
poll that lists the option.  A user's last vote counts.  The poll closes when the
ingest publishes its closing segment, and a vote counts when the ingest had read
it by then.  The tally writes the result to `poll`:

```
ams.SampVodPollResultMsg  poll:mvp  nvote:3  winner:a  counts:a:2,b:1
```

The first listed option wins a tie, and a poll nobody voted in names no winner.
While a poll is open, each option publishes a gauge metric,
`vod_tally.poll.<poll>.<option>`, of the votes on it.

Results are written in the order the polls opened.  A poll whose closing segment
never comes holds every later result behind it; `samp_vod -poll:<name> -cancel`
ends it, and `poll` then holds its cancel in place of a result.

### Clips
<a href="#clips"></a>
Cut a clip by media time, play it, and delete it:

```bash
samp_vod -clip:goal -from:00:07 -to:00:13
samp_vod -play:goal -out:/tmp/goal
samp_vod -del:goal
```

A clip starts at the segment playing at `-from` and ends after the last segment
that starts before `-to`.  `-play` writes `clip.m3u8`, a playlist any HLS player
opens, and `chat.srt`, the chat typed during the clip as subtitles.  A chat line
shows for the length of the segment it was typed in.  A clip that spans an
encoder restart or an import plays each run in turn.  Playing a deleted clip
fails with `samp_vod.no_clip`.

### Importing a video file
<a href="#importing-a-video-file"></a>
Encode a video file into the channel as a clip of its own:

```bash
samp_vod -import:/data/goal.mp4
samp_vod -import:goal.mp4 -clip:goal -premiere
```

The import runs ffmpeg into the channel's HLS directory, which it reads from
the running ingest's `-dir`.  On an X2 that runs no channel, the import sets
one up first, as `-setup` would, with `vod/<chan>` in the instance's directory
as its HLS directory.  That is the directory x2ui's relay serves and puts an
upload in, so a browser alone can start a channel.  A later `-setup` naming
another `-dir` is refused with `samp_vod.vod_dir_taken` while that directory
stands.  ffmpeg encodes H.264 in 4:2:0 with a keyframe
every two seconds, and appends 2-second segments to the channel's playlist.
Once the ingest has published them, the import cuts a clip over them, named
by `-clip` or after the file.  The player and the clip picker then show the
file as that clip.  ffmpeg has to be on the `PATH`; the import checks before
it encodes.

A bare file name is a file of the directory's `upload/`, where x2ui's Upload
tile puts a file it sends.  The import keeps it as `upload/imp-<clip>.src<ext>`
and names the segments `imp-<clip>.<n>.ts`, so `-del:<clip>` deletes the
clip's files with it.

`-premiere` encodes at the video's own pace, as a live encoder does, so a
60-second file takes 60 seconds and the chat said meanwhile lands at the moment
then playing.  Without it the segments arrive in one burst, after any chat said
so far.

The import is refused with `samp_vod.import_refused` when the channel cannot
be set up, when the file is missing, when another import or a clear of the
channel runs, and when an encoder keeps writing the playlist for seven seconds;
a playlist that an import just finished writing is waited out.  It is also
refused when its encode would take the imports past `-import_max_mb`, 1024 by
default, and when no directory of samp_vod's `PATH` holds ffmpeg.  An upload
stays for a retry when the refusal is one a retry can clear, the setup, the
other import or clear, the busy playlist, or the missing ffmpeg, and when the
encode fails, with `samp_vod.import_failed` carrying ffmpeg's own error.  Any
other refusal deletes the upload.  A file outside `upload/`
is never deleted, so `-import:holiday.mp4` run where no channel is found
refuses and leaves `holiday.mp4` in place.

### Clearing a channel
<a href="#clearing-a-channel"></a>
Start a channel anew, keeping its streams:

```bash
samp_vod -clear
```

The clear is refused with `samp_vod.chan_busy` while an import of the channel
runs.  It ends the `vod_encoder` userproc and waits for the playlist to go
quiet.  It then deletes every clip, cancels every open poll and deletes the
channel's segment files and `upload/`, keeping `index.m3u8`, so the next encode
numbers on from it.  The channel's segment files are the ones `index.m3u8`
names and the imports' `imp-*.ts`; any other file in the directory stays.  Last it writes `ams.SampVodClearMsg` with `$USER` to `chat/raw`, and
the moderator forwards it to `chat/approved`, where x2ui's live chat starts.
The records of the channel's streams stay, since X2 deletes no stream record.
`samp_vod.clear` reports the clips, polls and files it removed.

### Caveats
<a href="#caveats"></a>
- The ingest reads `<dir>/index.m3u8` and stores each segment's file path; it
  never opens a segment.  A player needs those paths, or a server for them.
- An encoder restarted without `-hls_flags append_list` numbers its segments
  from 0 again and overwrites the files already indexed.  The ingest publishes
  nothing below its next segment number and says `samp_vod.playlist_back`.
- A segment's media time counts from the first segment the ingest published.  A
  playlist that dropped segments while the ingest was down leaves a gap in the
  segment numbers, and the media times run on without it.
- `-del` of an imported clip deletes its segment files and keeps their segment
  records, so a clip cut later over the same segments plays nothing.
- The CLI actions run `x2read` and `x2write`, so they need those programs and a
  reachable gateway (`-gw`, or `$X2INITDIR`).

### Options
<a href="#options"></a>
#### -chan -- Channel; its streams live under /public/vod/<chan>
<a href="#-chan"></a>

#### -topo -- (with -start, -stop) Topology of the local X2: dev1 runs one node, dev2 two
<a href="#-topo"></a>

#### -stop -- Stop the local X2 that -start started, and the userprocs in it
<a href="#-stop"></a>

#### -start -- Start a local X2 with the channel's streams, its index and the three userprocs
<a href="#-start"></a>

It creates the channel's streams and index, then starts the ingest, moderation
and tally userprocs.

#### -setup -- Create the channel and its userprocs on the X2 the tools find
<a href="#-setup"></a>

Repeating it is safe: what exists is kept, and a channel half set up is
completed.

#### -detach -- End the channel's userprocs on the X2 the tools find; its streams and clips stay
<a href="#-detach"></a>

#### -clear -- Stop the encoder, delete every clip and video file, cancel open polls
<a href="#-clear"></a>

#### -fg -- (with -start) Keep X2 a child of this process until end of stdin
<a href="#-fg"></a>

It prints `samp_vod.ready` once the channel is up, and stops X2 at end of
stdin.

#### -ingest -- Run as the ingest userproc: one segment record per new HLS segment
<a href="#-ingest"></a>

Each segment record is stamped with the chat position at the moment the
segment appeared.

#### -dir -- (with -start, -setup, -ingest) HLS directory whose playlist the ingest reads
<a href="#-dir"></a>

#### -moderate -- Run as the moderation userproc, which approves or refuses each chat line
<a href="#-moderate"></a>

Approved lines go to `<chan>/chat/approved`, and refused lines go to
`<chan>/chat/reject`.

#### -words -- (with -moderate) Comma-separated words that refuse a line holding one
<a href="#-words"></a>

#### -rate_ms -- (with -moderate) Least sequencing time between two lines of one user, ms
<a href="#-rate_ms"></a>

#### -tally -- Run as the tally userproc: count votes, publish poll results and live gauges
<a href="#-tally"></a>

#### -sim -- Simulate five viewers who chat and vote in a poll, paced for a person
<a href="#-sim"></a>

The poll opens partway through the chat.

#### -sim_ms -- (with -sim) Pause between two simulated lines, ms
<a href="#-sim_ms"></a>

#### -poll -- Open a poll with this name
<a href="#-poll"></a>

#### -options -- (with -poll) Comma-separated vote options
<a href="#-options"></a>

#### -segs -- (with -poll) Segments the poll stays open for
<a href="#-segs"></a>

#### -cancel -- (with -poll) Cancel the open poll with this name
<a href="#-cancel"></a>

#### -import -- Encode this video file into the channel as a clip named after it
<a href="#-import"></a>

#### -import_max_mb -- (with -import) Most MB the channel's imports may take on disk
<a href="#-import_max_mb"></a>

#### -premiere -- (with -import) Encode at the video's own pace, as a live encoder does
<a href="#-premiere"></a>

#### -clip -- Cut a clip with this name
<a href="#-clip"></a>

#### -from -- (with -clip) Media time the clip starts at, as mm:ss
<a href="#-from"></a>

#### -to -- (with -clip) Media time the clip ends at, as mm:ss
<a href="#-to"></a>

#### -play -- Write the playlist and chat of the clip with this name
<a href="#-play"></a>

#### -out -- (with -play) Directory to write clip.m3u8 and chat.srt into
<a href="#-out"></a>

#### -del -- Delete the clip with this name
<a href="#-del"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a proc key, `[<cluster>.]<proctype>-<node>-<proc>`, or a
comma-separated list of `key:value` tokens.  The keys are `id`, `prefix`, `in`,
`out`, `nick`, `gw` and `shadow`.  A bare token in the list stands for the `id`
([userproc.md](/txt/x2/userproc.md#the-proc-argument)).  x2sup sets it for a
native-api userproc.

#### -ckpt_every -- Segments (-ingest) or records read (-moderate, -tally) between checkpoints
<a href="#-ckpt_every"></a>

0 takes no checkpoint.

#### -gw -- X2 gateway address(es), comma-separated (empty: every gateway node)
<a href="#-gw"></a>

#### -r -- Authenticate as root
<a href="#-r"></a>
