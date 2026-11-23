// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: samp_vod (exe) -- Sample video-on-demand index: clips, moderated chat and polls over HLS segment records
// Exceptions: yes
// Source: cpp/samp_vod/ingest.cpp
//
// The ingest: a native-api userproc that turns a live HLS playlist into one
// SampVodSegMsg per segment on <chan>/seg.  An HLS encoder lists its segment files in
// a playlist, index.m3u8, which it rewrites each time it finishes a segment.  The
// ingest reads the playlist four times a second and publishes a record for each new
// segment, carrying the file's path, media time, duration and chat_pos, the ingest's
// read position on <chan>/chat/approved when it published the segment.  A clip
// replays the chat between two such positions, and a poll counts the votes below the
// chat_pos of the segment that closes it, so chat_pos is where the video clock meets
// the chat.  The ingest checkpoints like every reader in the SDK samples: its input
// is chat, read only for the position, its output is seg, and its state is the last
// segment it published.  A checkpoint comes from the playlist poll, not from an
// input, so the ingest holds its state stream (state_held).

#include "include/algo.h"
#include "include/samp_vod.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Make SEG, the bytes of a segment record or nothing, the last segment the ingest
// published.  Every change to that state passes through here: a resume clears it, a
// snapshot restores it, and a publish advances it.
static void SetLastseg(algo::memptr seg) {
    ary_RemoveAll(samp_vod::_db.lastseg);
    ary_Addary(samp_vod::_db.lastseg, seg);
}

// Return the last segment record the ingest published, or NULL before the first.
static ams::SampVodSegMsg *GetLastseg() {
    algo::ByteAry &lastseg = samp_vod::_db.lastseg;
    ams::MsgHeader *hdr = ary_N(lastseg) > 0 ? (ams::MsgHeader*)lastseg.ary_elems : NULL;
    return hdr ? ams::SampVodSegMsg_Castdown(*hdr) : NULL;
}

// Return the media sequence number of the next segment to publish: 0 before the first
// publish, so a fresh ingest publishes every segment the playlist lists.
static u64 GetNextSegno() {
    ams::SampVodSegMsg *last = GetLastseg();
    return last ? last->segno + 1 : 0;
}

// Return URI, a segment file named in the playlist, as the path a player opens.  A
// relative URI is joined to -dir; an absolute path or a URL is returned as it is.
static tempstr GetSegPath(strptr uri) {
    bool absolute = algo::StartsWithQ(uri, "/") || algo::FindStr(uri, "://") >= 0;
    tempstr ret;
    if (!absolute) {
        ret << samp_vod::_db.cmdline.dir << "/";
    }
    ret << uri;
    return ret;
}

// h_ckpt_state hook: restore the ingest's place in the playlist from MSG, the segment
// record its predecessor wrote as its snapshot.
static void IngestStateCb(samp_vod::FDb &, ams::MsgHeader &msg) {
    if (ams::SampVodSegMsg_Castdown(msg)) {
        SetLastseg(lib_ams::MsgBytes(msg));
    }
}

// h_ckpt_snap hook: write the last segment the ingest published as this checkpoint's
// snapshot.  An ingest that published nothing writes an empty snapshot, and its
// successor starts at the playlist's first segment.
static void IngestSnapCb(samp_vod::FDb &, lib_x2cli::FCkptstream &) {
    ams::SampVodSegMsg *seg = GetLastseg();
    if (seg) {
        lib_x2cli::CkptPublishSnap(&Castbase(*seg));
    }
}

// h_auth_ok hook: clear the state and start a resume.  A reconnect runs this hook
// again.  The resume puts the output's write position back at the cut, so state that
// still named a later segment would make the next record land at a position the
// gateway already holds, and the gateway would drop it.  Clearing the state first
// makes the snapshot, or its absence, the only source of where the playlist reading
// continues.
static void IngestAuthOkCb() {
    SetLastseg(algo::memptr());
    lib_x2cli::CkptBegin();
}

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

// Read the playlist and publish every segment it lists that the ingest has not
// published yet.  A playlist that does not exist yet publishes nothing.
// #EXT-X-MEDIA-SEQUENCE gives the number of the first segment, #EXTINF the duration of
// the segment named on the next line, #EXT-X-DISCONTINUITY says the segment after it
// starts a new run of the encoder, and any other line names a segment file.  A live
// encoder drops old segments off the front and moves the media sequence on, so a
// segment's number is its media sequence, never its line.  An encoder can rewrite the
// playlist in place, so only the lines up to the last newline are read and a partial
// last line is read whole on the next pass.  A segment with no #EXTINF before it
// lasts 0 ms.  An encoder restarted without -hls_flags append_list starts its media
// sequence at 0 and overwrites the files that published records name, so the ingest
// publishes nothing below the next segment number and says once that the playlist
// went back.  The read is the one blocking call in the ingest; the playlist is a
// small local file.
static void ScanPlaylist() {
    tempstr path;
    path << samp_vod::_db.cmdline.dir << "/index.m3u8";
    tempstr text;
    if (algo::FileQ(path)) {
        text << algo::FileToString(path, algo::FileFlags());
    }
    strptr whole = ch_FirstN(text, algo::ch_FindLast(text, '\n').end);
    u64 segno = 0;
    double dur = 0;
    bool disc = false;
    bool listed = false;
    ind_beg(algo::Line_curs, line, whole) {
        if (algo::StartsWithQ(line, "#EXT-X-MEDIA-SEQUENCE:")) {
            u64_ReadStrptrMaybe(segno, algo::Pathcomp(line, ":LR"));
        } else if (algo::StartsWithQ(line, "#EXTINF:")) {
            double_ReadStrptrMaybe(dur, algo::Pathcomp(line, ":LR,LL"));
        } else if (algo::Trimmed(line) == "#EXT-X-DISCONTINUITY") {
            disc = true;
        } else if (ch_N(line) > 0 && line[0] != '#') {
            if (segno >= GetNextSegno()) {
                PublishSeg(segno, u32(dur * 1000 + 0.5), line, disc);
            }
            segno++;
            dur = 0;
            disc = false;
            listed = true;
        }
    }ind_end;
    bool back = listed && segno < GetNextSegno();
    if (back && !samp_vod::_db.seqback) {
        prerr("samp_vod.playlist_back"
              << Keyval("newest", segno - 1)
              << Keyval("published", GetNextSegno() - 1)
              << Keyval("comment", "the encoder restarted its media sequence; restart it with -hls_flags append_list"));
    }
    samp_vod::_db.seqback = back;
}

// InlineRecur step, 250 ms, armed by the ingest's entry point and paced by its fdelay:
// publish the segments the playlist gained since the last pass.  The ingest publishes
// only while its checkpoint sequence is reading and the gateway is connected.  Before
// the read begins its output has no write position, and the session's own resume
// reaches the read phase without help from this step.  A publish made with the
// gateway away takes no position and is lost.  The playlist read is the step's one
// blocking call; the playlist is a small local file.
void samp_vod::ingest_scan_Step() {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    bool fold = ckpt && ckpt->phase == lib_x2cli::Ckptphase(lib_x2cli_Ckptphase_fold);
    if (fold && lib_x2cli::_db.cur_conn) {
        ScanPlaylist();
    }
}

// Run as the ingest userproc: declare the streams the checkpoint stands on, connect,
// and let the main loop drive the playlist step and the checkpoint sequence until the
// userproc is ended.  Does not return before then.
void samp_vod::RunIngest() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_vod";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::CkptInit(GetCutPath("ingest"), GetChanPath("snap/ingest"));
    // The snapshot's chat_pos depends on when the poll ran, so a replay writes other bytes.
    // Hold the state stream: one writer, whose cursor starts at the stream's end.
    lib_x2cli::_db.c_ckpt->state_held = true;
    _db.c_seg = &lib_x2cli::CkptAddOutput(GetChanPath("seg"));
    _db.c_chat = &lib_x2cli::CkptAddInput(GetChanPath("chat/approved"));
    lib_x2cli::h_ckpt_state_Set2(_db, IngestStateCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, IngestSnapCb);
    lib_x2cli::h_auth_ok_Set0(IngestAuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    _db.ingest_scan = true;
    samp_vod::MainLoop();
}
