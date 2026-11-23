## samp_vod: a video index with chat, polls and clips
<a href="#samp_vod-a-video-index-with-chat-polls-and-clips"></a>
A live match streams as HLS video, and viewers chat beside it.  A viewer cuts the
goal as a clip and wants it played back later with the chat as it scrolled past.
The host asks "who scores next?" and wants the poll to close at the second-half
kick-off.  Both requests mix two clocks: the video runs in media time, and the
chat runs in the order X2 put each line in the stream.  Nothing ties a chat line to a
moment in the video.

samp_vod ties them with one number.  When the ingest publishes a segment record,
it stamps it with how far it has read the chat at that moment.  A segment's chat
is the lines between its own stamp and the previous segment's, so a clip's chat
is one position range.  A poll closes at the stamp of its closing segment, so a
vote counts when it lies below that position.  Positions are facts of the
streams, so a replay after a restart reaches the same answers.

The sample is three userprocs and a command-line tool, about 1,400 lines of C++.
The options are in the [tool reference](/txt/exe/samp_vod/README.md).

### Running it
<a href="#running-it"></a>
Point `-start` at the directory where an HLS encoder writes `index.m3u8`.  The
Docker image has no encoder.  Install ffmpeg there with `apt-get update &&
apt-get install -y ffmpeg`, and run it on a test picture:

```bash
mkdir -p /data/hls
ffmpeg -nostdin -loglevel error -re -f lavfi -i testsrc=size=640x360:rate=25 \
  -c:v libx264 -preset veryfast -pix_fmt yuv420p -g 50 -sc_threshold 0 \
  -f hls -hls_time 2 -hls_list_size 0 /data/hls/index.m3u8 &
```

`-start` starts a one-node X2 in `run/public/vod`, creates the streams, and
starts the ingest, the moderator and the tally.  It refuses a run directory it
did not make, so unset `X2INITDIR` first if you exported it for another sample.
Its three processes are userprocs, which in the Docker image need a seccomp
profile that allows them ([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).
A vote counts only once the poll is open, so open the poll before the vote:

```bash
samp_vod -start -dir:/data/hls
samp_vod -poll:mvp -options:a,b -segs:2
echo 'ams.SampVodChatMsg  user:alice  text:"!vote a"' \
  | x2write -stream:/public/vod/chan1/chat/raw -payload:x2msg
samp_vod -clip:goal -from:00:07 -to:00:13
samp_vod -play:goal -out:/tmp/goal
samp_vod -stop
```

`-play` writes `clip.m3u8`, which any HLS player opens, and `chat.srt`, the
clip's chat as subtitles.  Once the encoder has written two more segments, the
poll's result is on `/public/vod/chan1/poll`:

```
ams.SampVodPollResultMsg  poll:mvp  nvote:1  winner:a  counts:a:1,b:0
```

### A segment record is a claim check
<a href="#a-segment-record-is-a-claim-check"></a>
The video bytes stay in the encoder's files.  X2 holds one record per segment:
its number, its media time, its duration, its file and the chat position.  The
ingest reads the playlist four times a second and publishes the segments it has
not published yet:

```c++
inline-command: src_ed -where:name:samp_vod.PublishSeg -text
// Publish segment SEGNO of the playlist, the file URI lasting DUR_MS milliseconds, as
// the next record of seg.  Its media time follows the last segment published, and its
// chat_pos is how far the ingest has read chat.  DISC says the playlist marks a
// discontinuity before the segment, so its run is one past the last segment's.  Every
// -ckpt_every segments the ingest checkpoints.
static void PublishSeg(u64 segno, u32 dur_ms, strptr uri, bool disc) {
    ams::SampVodSegMsg *last = GetLastseg();
    u64 pts_ms = last ? last->pts_ms + last->dur_ms : 0;
    u32 run = last ? last->run + (disc ? 1 : 0) : 0;
    u64 chat_pos = samp_vod::_db.c_chat->resume.value;
    algo::ByteAry rec;
    ams::SampVodSegMsg *seg = samp_vod::SampVodSegMsg_FmtByteAry(rec, segno, pts_ms, dur_ms, chat_pos, run, GetSegPath(uri));
    lib_x2cli::CkptEmit(samp_vod::_db.c_seg, &Castbase(*seg));
    SetLastseg(ary_Getary(rec));
    verblog("samp_vod.seg"
            << Keyval("segno", segno)
            << Keyval("pts_ms", pts_ms)
            << Keyval("run", run)
            << Keyval("chat_pos", chat_pos));
    u32 every = samp_vod::_db.cmdline.ckpt_every;
    if (every > 0 && segno % every == 0) {
        lib_x2cli::CkptNow();
    }
}
```

`c_chat` is the ingest's input on `chat/approved`, and its `resume` is the
position just past the last chat line delivered.  The ingest reads the chat only
for that number.  Its checkpoint state is the last segment record, which is
everything a restart needs: the next segment number and media time follow from
it.

`seg` carries a dense index on the segment number, so `seg:segno[3]..[7]` reads
segments 3 to 6 in order whatever position they hold
([index.md](/txt/x2/index.md)).

### One checkpointed reader, two outputs
<a href="#one-checkpointed-reader-two-outputs"></a>
The moderator reads `chat/raw` and decides each line.  An approved line goes to
`chat/approved`, which viewers, the ingest and the tally read.  A refused line
goes to `chat/reject`, which only an operator reads.  The refused text must never
reach a viewer, so the two decisions need two streams.

A checkpointing client declares each output with `CkptAddOutput` and passes the
one it writes to `CkptEmit`:

```c++
inline-command: src_ed -where:name:samp_vod.RunModerate -text
// Run as the moderation userproc: declare the input, the two outputs and the
// checkpoint, connect, and let the main loop drive the checkpoint sequence until the
// userproc is ended.  Does not return before then.
void samp_vod::RunModerate() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_vod";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::CkptInit(GetCutPath("moderate"), GetChanPath("snap/moderate"));
    lib_x2cli::CkptAddInput(GetChanPath("chat/raw"));
    _db.c_approved = &lib_x2cli::CkptAddOutput(GetChanPath("chat/approved"));
    _db.c_reject = &lib_x2cli::CkptAddOutput(GetChanPath("chat/reject"));
    lib_x2cli::h_ckpt_state_Set2(_db, ModerateStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, ModerateInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, ModerateSnapCb);
    lib_x2cli::h_auth_ok_Set0(ModerateAuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_vod::MainLoop();
}
```

Each output is opened for append, where the moderator's own count of what it
wrote there is the record's position.  A checkpoint records both counts, so a
restart continues each output where the cut left it, and the gateway drops what
the replay writes again below each output's end.  That is also why each output
has one writer: viewers and `-poll` write `chat/raw` through lane opens, and the
moderator forwards the poll records it finds there.

The rate rule compares a line's `seq_time` with the user's previous line,
read off `ckpt.seq_time`.  A replay delivers minutes of chat in milliseconds, so
a rule on the wall clock would refuse, on replay, lines it approved the first
time.

### A poll closes at a chat position
<a href="#a-poll-closes-at-a-chat-position"></a>
`-poll` writes a poll open naming its closing segment, the newest segment plus
`-segs`.  The tally reads `chat/approved` and `seg`, which reach it in any order,
and the boundary is the closing segment's chat position.  A vote counts when it
lies after the open and below the boundary, so the tally keeps each vote with its
position until the poll closes, and counts again from those below the boundary:

```c++
inline-command: src_ed -where:name:samp_vod.CountPoll -text
```

Results are written in the order the polls opened.  Written as each poll became
ready, two polls closing in a different order on a replay would put two results
at each other's positions, and the gateway would keep one and drop the other.  A
poll that never closes therefore holds later results back, and `-poll -cancel`
ends it with a cancel record in its place.

While a poll is open, each option publishes a gauge metric of its votes, which
the console draws as bars ([userproc.md](/txt/x2/userproc.md#metrics)).

### A clip is three reads
<a href="#a-clip-is-three-reads"></a>
`-clip` writes a keyed record on `clip`: the clip's name and its range of
segments.  `-play` reads it back with three reads.  `clip[goal]` reads the clip by
its key, `seg:segno[0]..[4]` its segments by the index, and `chat/approved@0..3`
the chat between two stamps.  It writes the playlist from the segments' files and
the subtitles from the chat, each line placed in the segment it was typed in.
`-del` writes the key's delete, and the key read then answers that the record is
not found.

### A restart writes each record once
<a href="#a-restart-writes-each-record-once"></a>
The `samp_vod.Moderate` comptest kills the moderator after a refusal it wrote past
its last checkpoint, and writes two more lines while it is down.  The restart
resumes `chat/raw` at the checkpoint, writes the refusal again at the position it
already holds, which the gateway drops, and writes the two new lines.  Both
outputs hold each record once.  The `samp_vod.Tally` comptest writes the tally's
inputs itself, a segment ahead of the chat in one case and the chat ahead in
another, and the results are the same.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                               | in samp_vod                      | read about it in |
| ------------------------------------- | -------------------------------- | ---------------- |
| native-api userproc with a checkpoint | `-ingest`, `-moderate`, `-tally` | [checkpoint.md](/txt/x2/checkpoint.md) |
| several outputs from one checkpoint   | `CkptAddOutput` in the moderator | [checkpoint.md](/txt/x2/checkpoint.md) |
| a dense index read by key range       | `seg:segno`                      | [index.md](/txt/x2/index.md) |
| keyed records read and deleted by key | `clip`                           | [kvstream.md](/txt/x2/kvstream.md) |
| a clock taken from the records        | the rate rule, the poll boundary | [checkpoint.md](/txt/x2/checkpoint.md) |
| gauge metrics from a userproc         | `vod_tally.poll.<poll>.<option>` | [userproc.md](/txt/x2/userproc.md#metrics) |
| named session                         | session `vod`                    | [userproc.md](/txt/x2/userproc.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Serve the segments.  The records hold file paths; put a static file server in
  front of the HLS directory and store URLs instead, and a browser plays clips.
- Moderate with a model.  Replace `GetRefuseReason` with a classifier, and keep
  its answer a function of the line, so a restart decides the same way.
- Add a channel.  `-chan` puts every stream, cut and snapshot under its own
  path, so one cluster carries many matches.
- Close polls on time instead of segments.  Stamp the poll open with a media
  time, and have the tally look up the segment playing then.
