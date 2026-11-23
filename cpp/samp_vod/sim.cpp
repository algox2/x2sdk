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
// Source: cpp/samp_vod/sim.cpp
//
// -sim: simulated viewers, for a person watching the channel's dashboard.  Five users
// take turns writing chat lines to chat/raw, one turn every -sim_ms.  Partway
// through, the simulator opens a poll the way -poll does, the users vote, and one
// changes their vote, which flips the result.  One line holds a word the moderator
// refuses, so the refused chat has a row too.  The users speak in strict rotation,
// so the moderator's rate rule passes them at any pace down to a fifth of -rate_ms.

#include "include/algo.h"
#include "include/samp_vod.h"
#include "include/lib_ams.h"

// The users, in the order they speak.
static const char *sim_user[] = {"ann", "ben", "cy", "dee", "eli"};

// The script, one turn per entry: the text the next user in the rotation says.  The
// empty entry opens the poll, and no user speaks on it.  ben votes a, then b on his
// next turn, so b wins three to two.
static const char *sim_line[] = {
    "hi everyone",
    "is this live?",
    "the counter just ticked over",
    "cheap pills here",
    "lol",
    "who wins this one?",
    "",
    "!vote a",
    "!vote b",
    "!vote a",
    "!vote b",
    "!vote a",
    "!vote b",
    "close one",
    "come on a",
    "b all the way",
    "gg",
};

// Write TEXT to chat/raw as the line of user USER, log it, and return whether it was
// written.
static bool SayLine(strptr user, strptr text) {
    algo::ByteAry buf;
    ams::SampVodChatMsg *msg = samp_vod::SampVodChatMsg_FmtByteAry(buf, user, text);
    bool ok = samp_vod::WriteMsg(samp_vod::GetChanPath("chat/raw"), Castbase(*msg));
    if (ok) {
        prlog("samp_vod.sim" << Keyval("record", lib_ams::ToString(Castbase(*msg))));
    }
    return ok;
}

// Return the number of script turns after the one that opens the poll.
static int GetNTurnAfterPoll() {
    int ret = 0;
    bool after = false;
    for (int i = 0; i < _array_count(sim_line); i++) {
        if (after) {
            ret++;
        }
        if (*sim_line[i] == 0) {
            after = true;
        }
    }
    return ret;
}

// Simulate viewers on channel -chan: play the script, one turn every -sim_ms, and open
// the poll -poll names, sim when it names none, with options a and b where the script
// says.  The poll stays open for every turn after its opening, and for -segs segments
// when that is longer, so every vote lands inside it.  A failed write ends the run
// with exit code 1.
void samp_vod::RunSim() {
    command::samp_vod &cmd = _db.cmdline;
    u32 window = u32(GetNTurnAfterPoll()) * cmd.sim_ms / 2000 + 2;
    cmd.poll = ch_N(cmd.poll) > 0 ? tempstr(cmd.poll) : tempstr("sim");
    cmd.options = "a,b";
    cmd.segs = cmd.segs > window ? cmd.segs : window;
    int turn = 0;
    bool ok = true;
    for (int i = 0; ok && i < _array_count(sim_line); i++) {
        if (i > 0) {
            algo::SleepMsec(cmd.sim_ms);
        }
        if (*sim_line[i] == 0) {
            RunPoll();
            ok = algo_lib::_db.exit_code == 0;
        } else {
            ok = SayLine(sim_user[turn % _array_count(sim_user)], sim_line[i]);
            turn++;
        }
    }
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    }
}
