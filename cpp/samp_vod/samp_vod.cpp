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
// Source: cpp/samp_vod/samp_vod.cpp
//
// samp_vod indexes a live HLS stream in X2: one record per video segment, chat
// moderated into an approved and a refused stream, polls closed on the segment clock,
// and clips cut as ranges of segments.  The modes on the command line run the three
// userprocs (ingest, moderate, tally) and the CLI actions (poll, import, clip, play,
// del).  Every path derives from -chan: the streams live under /public/vod/<chan>,
// each userproc's snapshot stream under its snap directory, and each userproc's cut
// entry under /cut/vod/<chan>.  This file holds the entry point, those paths and the
// CLI actions' reads and writes, which run x2read and x2write as child processes.
// The ingest is in ingest.cpp, the moderator in moderate.cpp, the poll actions and
// the tally in tally.cpp, the import in import.cpp, and the clip actions in clip.cpp.

#include "include/algo.h"
#include "include/samp_vod.h"

// Return the path of LEAF in this channel's directory, /public/vod/<chan>/LEAF.
tempstr samp_vod::GetChanPath(strptr leaf) {
    tempstr ret;
    ret << "/public/vod/" << _db.cmdline.chan << "/" << leaf;
    return ret;
}

// Return the path of the cut entry that the userproc ROLE of this channel resumes
// from, /cut/vod/<chan>/ROLE.
tempstr samp_vod::GetCutPath(strptr role) {
    tempstr ret;
    ret << "/cut/vod/" << _db.cmdline.chan << "/" << role;
    return ret;
}

// Return whether WORD can name a poll, one of its options or an imported clip: 1 to
// 32 letters, digits, '_' or '-'.  The tally names each option's gauge
// poll.<poll>.<option>, so a '.' could give two options one gauge.  The poll records,
// the snapshot and the result keep 32 bytes of a name.  An import names its segment
// files imp-<clip>.<n>.ts, so a '.' or wildcard in a clip's name could match another
// clip's files when -del removes them.
bool samp_vod::WordQ(strptr word) {
    bool ret = ch_N(word) > 0 && ch_N(word) <= 32;
    for (int i = 0; i < ch_N(word) && ret; i++) {
        ret = algo_lib::IdentCharQ(word[i]) || word[i] == '-';
    }
    return ret;
}

// Return why OPTIONS, the comma-separated options of a poll, cannot open it, or an
// empty string when they can: 1 to 16 options, each a valid word, none listed twice.
// -poll and the tally apply this one rule, so a poll that -poll accepts is one the
// tally opens.  Viewers write chat/raw, so the count is checked before the pairwise
// comparison, and a record listing thousands costs one pass.
tempstr samp_vod::GetOptionRefusal(strptr options) {
    tempstr ret;
    int n = 0;
    ind_beg(algo::Sep_curs, item, options, ',') {
        n += ch_N(item) >= 0 ? 1 : 0;
    }ind_end;
    if (ch_N(options) == 0 || n == 0) {
        ret << "a poll needs -options";
    } else if (n > 16) {
        ret << "a poll lists at most 16 options";
    }
    ind_beg(algo::Sep_curs, item, options, ',') {
        int seen = 0;
        if (ch_N(ret) == 0) {
            ind_beg(algo::Sep_curs, other, options, ',') {
                seen += other == item ? 1 : 0;
            }ind_end;
        }
        if (ch_N(ret) == 0 && !WordQ(item)) {
            ret << "option " << algo::strptr_ToSsim(item) << " is not 1 to 32 letters, digits, _ or -";
        } else if (ch_N(ret) == 0 && seen > 1) {
            ret << "option " << item << " is listed twice";
        }
    }ind_end;
    return ret;
}

// Return the command line of an x2read that reads ADDR to its end and prints each
// message as an ssim row, with this run's gateways and credentials.
static tempstr GetReadCmd(strptr addr) {
    command::samp_vod &cmd = samp_vod::_db.cmdline;
    command::x2read x2read;
    command::stream_Alloc(x2read) = addr;
    x2read.format = command_x2read_format_ssim;
    x2read.q = true;
    x2read.r = cmd.r;
    if (cmd.gw != "") {
        x2read.gw = cmd.gw;
    }
    return command::x2read_ToCmdline(x2read);
}

// Read ADDR with x2read and return what it prints, one message per line.  An x2read
// that fails throws, which ends the run with its message.
tempstr samp_vod::ReadAddr(strptr addr) {
    return algo::SysEval(GetReadCmd(addr), algo::FailokQ(false), 1 << 30);
}

// Parse LINE, one row x2read printed, into BUF, and return the message it holds, or
// NULL when LINE holds none.  A keyed record returns the message it carries, so a clip
// read by key comes back as its SampVodClipMsg.
ams::MsgHeader *samp_vod::ReadMsg(strptr line, algo::ByteAry &buf) {
    ary_RemoveAll(buf);
    bool ok = ams::MsgHeaderMsgs_ReadMsgMaybe(line, buf);
    ams::MsgHeader *hdr = ok && ary_N(buf) >= ssizeof(ams::MsgHeader) ? (ams::MsgHeader*)buf.ary_elems : NULL;
    x2::KeyedMsg *keyed = hdr ? x2::KeyedMsg_Castdown(*hdr) : NULL;
    algo::memptr payload = keyed ? payload_Getary(*keyed) : algo::memptr();
    ams::MsgHeader *ret = hdr;
    if (keyed) {
        ret = payload.n_elems >= ssizeof(ams::MsgHeader) ? (ams::MsgHeader*)payload.elems : NULL;
    }
    return ret;
}

// Publish MSG to STREAM with x2write and return whether it was written.  The message
// goes as its ssim row with an x2msg payload, so it lands as the typed message.
// x2write skips a row it cannot parse with x2write.ignore and still exits 0, so the
// output is checked for that line too.
bool samp_vod::WriteMsg(strptr stream, ams::MsgHeader &msg) {
    command::samp_vod &cmd = samp_vod::_db.cmdline;
    tempstr text;
    ams::MsgHeaderMsgs_PrintMsg(text, msg, msg.length);
    command::x2write x2write;
    x2write.stream = stream;
    x2write.payload = command_x2write_payload_x2msg;
    x2write.printacks = false;
    x2write.q = true;
    x2write.r = cmd.r;
    if (cmd.gw != "") {
        x2write.gw = cmd.gw;
    }
    tempstr sh;
    sh << "echo " << algo::strptr_ToBash(text) << " | " << command::x2write_ToCmdline(x2write) << " 2>&1";
    int status = 0;
    tempstr out = algo::SysEval(sh, algo::FailokQ(true), 1 << 20, false, &status);
    bool ok = status == 0 && algo::FindStr(out, "x2write.ignore") < 0;
    if (!ok) {
        prerr("samp_vod.write_failed"
              << Keyval("stream", stream)
              << Keyval("status", status)
              << Keyval("output", out));
    }
    return ok;
}

// Run the mode the command line names.  A command line that names none reports
// samp_vod.no_mode and exits 1.
void samp_vod::Main() {
    command::samp_vod &cmd = _db.cmdline;
    if (cmd.stop) {
        RunStop();
    } else if (cmd.start) {
        RunStart();
    } else if (cmd.setup) {
        RunSetup();
    } else if (cmd.detach) {
        RunDetach();
    } else if (cmd.clear) {
        RunClear();
    } else if (cmd.ingest) {
        RunIngest();
    } else if (cmd.moderate) {
        RunModerate();
    } else if (cmd.tally) {
        RunTally();
    } else if (cmd.sim) {
        RunSim();
    } else if (cmd.poll != "") {
        RunPoll();
    } else if (cmd.import != "") {
        RunImport();
    } else if (cmd.clip != "") {
        RunClip();
    } else if (cmd.play != "") {
        RunPlay();
    } else if (cmd.del != "") {
        RunDel();
    } else {
        prerr("samp_vod.no_mode" << Keyval("comment", "name a mode: -start, -stop, -setup, -detach, -clear, -sim, -poll, -import, -clip, -play, -del, or a userproc mode"));
        algo_lib::_db.exit_code = 1;
    }
}
