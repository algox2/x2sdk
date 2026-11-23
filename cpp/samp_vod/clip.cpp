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
// Source: cpp/samp_vod/clip.cpp
//
// The CLI actions on clips: cut one, play one back, delete one.  A clip is a name and
// a range of segments.  -clip turns two media times into that range by reading the
// segment records, and writes one keyed record to <chan>/clip.  -play reads the clip
// by its key, its segments by the dense index on segno, and the chat between two
// chat positions, and writes a playlist and a subtitle file.  -del writes the delete
// of the clip's key.  Each action runs x2read or x2write as a child process.

#include "include/algo.h"
#include "include/samp_vod.h"

// Parse TEXT, a media time written mm:ss, into MS milliseconds.  Return false when
// TEXT is not of that form.
static bool ReadMediaTimeMaybe(strptr text, u64 &ms) {
    u64 min = 0;
    u64 sec = 0;
    bool ok = algo::FindStr(text, ":") >= 0;
    ok = ok && u64_ReadStrptrMaybe(min, algo::Pathcomp(text, ":LL"));
    ok = ok && u64_ReadStrptrMaybe(sec, algo::Pathcomp(text, ":LR"));
    ok = ok && sec < 60;
    ms = (min * 60 + sec) * 1000;
    return ok;
}

// Append MS, a media time in milliseconds, to OUT as a subtitle time, HH:MM:SS,mmm.
static void PrintSrtTime(algo::cstring &out, u64 ms) {
    algo::strptr_PrintPadLeft(tempstr() << ms / 3600000, out, 2, '0');
    out << ":";
    algo::strptr_PrintPadLeft(tempstr() << ms / 60000 % 60, out, 2, '0');
    out << ":";
    algo::strptr_PrintPadLeft(tempstr() << ms / 1000 % 60, out, 2, '0');
    out << ",";
    algo::strptr_PrintPadLeft(tempstr() << ms % 1000, out, 3, '0');
}

// Cut the clip named by -clip from media time -from to -to, and write it to <chan>/clip
// under its name.  The clip starts at the segment playing at -from and ends after the
// last segment that starts before -to.  Finding them reads seg from its start, since
// it takes the media time of every segment; this runs once per clip.
void samp_vod::RunClip() {
    command::samp_vod &cmd = _db.cmdline;
    u64 from_ms = 0;
    u64 to_ms = 0;
    bool ok = ReadMediaTimeMaybe(cmd.from, from_ms);
    ok = ok && ReadMediaTimeMaybe(cmd.to, to_ms);
    ok = ok && to_ms > from_ms;
    u64 seg_from = 0;
    u64 seg_to = 0;
    bool found = false;
    if (ok) {
        tempstr out = ReadAddr(tempstr() << GetChanPath("seg") << "@0..eof");
        algo::ByteAry buf;
        ind_beg(algo::Line_curs, line, out) {
            ams::MsgHeader *msg = ReadMsg(line, buf);
            ams::SampVodSegMsg *seg = msg ? ams::SampVodSegMsg_Castdown(*msg) : NULL;
            if (seg && !found && seg->pts_ms + seg->dur_ms > from_ms) {
                seg_from = seg->segno;
                found = true;
            }
            if (seg && found && seg->pts_ms < to_ms) {
                seg_to = seg->segno + 1;
            }
        }ind_end;
    }
    if (!ok) {
        prerr("samp_vod.bad_time"
              << Keyval("from", cmd.from)
              << Keyval("to", cmd.to)
              << Keyval("comment", "write -from and -to as mm:ss, with -to after -from"));
        algo_lib::_db.exit_code = 1;
    } else if (!found) {
        prerr("samp_vod.no_segment"
              << Keyval("from", cmd.from)
              << Keyval("comment", "no segment of the video plays at -from"));
        algo_lib::_db.exit_code = 1;
    } else if (!WriteClip(cmd.clip, seg_from, seg_to, cmd.clip)) {
        algo_lib::_db.exit_code = 1;
    }
}

// Write clip NAME over segments SEG_FROM up to SEG_TO, the segment after its last one,
// with TITLE, to <chan>/clip under its name, and return whether it was written.  The
// clip names $USER as who cut it.
bool samp_vod::WriteClip(strptr name, u64 seg_from, u64 seg_to, strptr title) {
    const char *user = getenv("USER");
    algo::ByteAry clipbuf;
    samp_vod::SampVodClipMsg_FmtByteAry(clipbuf, seg_from, seg_to, algo::strptr(user ? user : ""), title);
    algo::ByteAry keyedbuf;
    x2::KeyedMsg *keyed = samp_vod::KeyedMsg_FmtByteAry(keyedbuf, algo::UnTime(), x2::KeyedFlags(), name, ary_Getary(clipbuf));
    bool ret = WriteMsg(GetChanPath("clip"), Castbase(*keyed));
    if (ret) {
        prlog("samp_vod.clip"
              << Keyval("clip", name)
              << Keyval("seg_from", seg_from)
              << Keyval("seg_to", seg_to));
    }
    return ret;
}

// Write the playlist and the chat of the clip named by -play into -out, as clip.m3u8
// and chat.srt.  The chat of a segment is what was typed while it was recorded: the
// lines from the previous segment's chat_pos up to its own.  So the segment range is
// read from one segment before the clip, whose chat_pos is where the clip's chat
// begins; a clip at the video's first segment has chat from position 0.  A subtitle
// shows each line for the length of the segment it was typed in.  A segment whose
// run differs from the one before it starts a new encoder run with its own
// timestamps, so the playlist marks it with #EXT-X-DISCONTINUITY.
void samp_vod::RunPlay() {
    command::samp_vod &cmd = _db.cmdline;
    algo::ByteAry buf;
    bool found = false;
    u64 seg_from = 0;
    u64 seg_to = 0;
    tempstr clipout = ReadAddr(tempstr() << GetChanPath("clip") << "[" << cmd.play << "]");
    ind_beg(algo::Line_curs, line, clipout) {
        ams::MsgHeader *msg = ReadMsg(line, buf);
        ams::SampVodClipMsg *clip = msg ? ams::SampVodClipMsg_Castdown(*msg) : NULL;
        if (clip) {
            seg_from = clip->seg_from;
            seg_to = clip->seg_to;
            found = true;
        }
    }ind_end;
    u64 chat_from = 0;
    playseg_RemoveAll();
    if (found) {
        u64 first = seg_from > 0 ? seg_from - 1 : 0;
        tempstr segout = ReadAddr(tempstr() << GetChanPath("seg") << ":segno[" << first << "].." << "[" << seg_to << "]");
        ind_beg(algo::Line_curs, line, segout) {
            ams::MsgHeader *msg = ReadMsg(line, buf);
            ams::SampVodSegMsg *seg = msg ? ams::SampVodSegMsg_Castdown(*msg) : NULL;
            if (seg && seg->segno < seg_from) {
                chat_from = seg->chat_pos;
            } else if (seg) {
                samp_vod::FPlayseg &playseg = playseg_Alloc();
                playseg.segno = seg->segno;
                playseg.pts_ms = seg->pts_ms;
                playseg.dur_ms = seg->dur_ms;
                playseg.chat_pos = seg->chat_pos;
                playseg.run = seg->run;
                playseg.uri = ams::uri_Getary(*seg);
            }
        }ind_end;
    }
    if (!found) {
        prerr("samp_vod.no_clip"
              << Keyval("clip", cmd.play)
              << Keyval("comment", "no clip of this name on the channel"));
        algo_lib::_db.exit_code = 1;
    } else if (playseg_N() == 0) {
        prerr("samp_vod.no_segment"
              << Keyval("clip", cmd.play)
              << Keyval("comment", "the clip's segments are not on seg"));
        algo_lib::_db.exit_code = 1;
    } else {
        samp_vod::FPlayseg &head = playseg_qFind(0);
        samp_vod::FPlayseg &tail = playseg_qFind(playseg_N() - 1);
        u32 target_ms = 0;
        tempstr m3u8;
        m3u8 << "#EXTM3U\n#EXT-X-VERSION:3\n";
        ind_beg(_db_playseg_curs, playseg, _db) {
            target_ms = u32_Max(target_ms, playseg.dur_ms);
        }ind_end;
        m3u8 << "#EXT-X-TARGETDURATION:" << (target_ms + 999) / 1000 << "\n";
        m3u8 << "#EXT-X-MEDIA-SEQUENCE:" << head.segno << "\n";
        u32 prev_run = head.run;
        ind_beg(_db_playseg_curs, playseg, _db) {
            if (playseg.run != prev_run) {
                m3u8 << "#EXT-X-DISCONTINUITY\n";
            }
            prev_run = playseg.run;
            m3u8 << "#EXTINF:";
            algo::double_PrintPrec(playseg.dur_ms / 1000.0, m3u8, 3, false, false);
            m3u8 << ",\n" << playseg.uri << "\n";
        }ind_end;
        m3u8 << "#EXT-X-ENDLIST\n";
        // The chat read returns one message per position, so a message's position is its count
        // from the range start.  Each line belongs to the first segment whose chat_pos lies above it.
        tempstr chatout = ReadAddr(tempstr() << GetChanPath("chat/approved") << "@" << chat_from << ".." << tail.chat_pos);
        tempstr srt;
        u64 pos = chat_from;
        i64 idx = 0;
        u64 nchat = 0;
        ind_beg(algo::Line_curs, line, chatout) {
            ams::MsgHeader *msg = ReadMsg(line, buf);
            ams::SampVodChatMsg *chat = msg ? ams::SampVodChatMsg_Castdown(*msg) : NULL;
            while (msg && idx < playseg_N() && pos >= playseg_qFind(idx).chat_pos) {
                idx++;
            }
            if (chat && idx < playseg_N()) {
                samp_vod::FPlayseg &playseg = playseg_qFind(idx);
                u64 beg_ms = playseg.pts_ms - head.pts_ms;
                nchat++;
                srt << nchat << "\n";
                PrintSrtTime(srt, beg_ms);
                srt << " --> ";
                PrintSrtTime(srt, beg_ms + playseg.dur_ms);
                srt << "\n" << chat->user << ": " << ams::text_Getary(*chat) << "\n\n";
            }
            if (msg) {
                pos++;
            }
        }ind_end;
        algo::CreateDirRecurse(cmd.out);
        algo::StringToFile(m3u8, tempstr() << cmd.out << "/clip.m3u8");
        algo::StringToFile(srt, tempstr() << cmd.out << "/chat.srt");
        prlog("samp_vod.play"
              << Keyval("clip", cmd.play)
              << Keyval("nseg", playseg_N())
              << Keyval("nchat", nchat)
              << Keyval("out", cmd.out));
    }
}

// Write the delete of clip NAME's key to <chan>/clip, and return whether it was
// written.  The clip's segments and chat stay on their streams.
bool samp_vod::WriteClipDel(strptr name) {
    x2::KeyedFlags flags;
    x2::del_Set(flags, true);
    algo::ByteAry keyedbuf;
    x2::KeyedMsg *keyed = samp_vod::KeyedMsg_FmtByteAry(keyedbuf, algo::UnTime(), flags, name, algo::memptr());
    return WriteMsg(GetChanPath("clip"), Castbase(*keyed));
}

// Delete the clip named by -del: write the delete of its key to <chan>/clip.  The
// clip's segments and chat stay on their streams.  A clip that -import cut also loses
// its files: its segment files and its kept source.
void samp_vod::RunDel() {
    command::samp_vod &cmd = _db.cmdline;
    if (WriteClipDel(cmd.del)) {
        int nfile = DelImportFile(cmd.del);
        prlog("samp_vod.del" << Keyval("clip", cmd.del) << Keyval("nfile", nfile));
    } else {
        algo_lib::_db.exit_code = 1;
    }
}
