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
// Source: cpp/samp_vod/moderate.cpp
//
// The moderator: a native-api userproc that decides each line of <chan>/chat/raw.  An
// approved line goes to <chan>/chat/approved, which viewers, the ingest and the tally
// read.  A refused line goes to <chan>/chat/reject with the rule that refused it.
// The word rule refuses a line that holds a word of -words, compared without case.
// The rate rule refuses a user's line that comes less than -rate_ms after that
// user's previous line, approved or not.  Both read only the record's text and its
// sequencing time, never a wall clock, because a replay from a checkpoint delivers
// the same records with the same times and must decide the same way.  A poll record
// (an open or a cancel) passes to chat/approved unmoderated, which keeps
// chat/approved one writer while -poll writes to chat/raw.  The moderator
// checkpoints like every reader in the SDK samples, with two outputs, one per
// decision.  Its state is one record per user who wrote within the last -rate_ms, kept
// in the order of their last lines, so users the rate rule no longer needs leave from
// the front.

#include "include/algo.h"
#include "include/samp_vod.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Return how long a user waits between two lines, as a time difference.
static algo::UnDiff GetRateDiff() {
    return algo::UnDiffMsecs(samp_vod::_db.cmdline.rate_ms);
}

// Record that USER wrote a line at TIME, the line's sequencing time.  The user moves
// to the back of the list, which keeps the list in the order of last lines.  A line
// read and a snapshot record restored both come through here.
static void TouchUser(algo::strptr user, algo::UnTime time) {
    samp_vod::FUser &row = samp_vod::ind_user_GetOrCreate(user);
    row.last_time = time;
    samp_vod::zd_user_Remove(row);
    samp_vod::zd_user_Insert(row);
}

// Forget every user whose last line is -rate_ms or more before NOW, the sequencing
// time of the line being read.  Such a user's next line passes the rate rule whatever
// the record says.  The list is in the order of last lines, so the users to forget
// are at its front.
static void ForgetUser(algo::UnTime now) {
    algo::UnDiff rate = GetRateDiff();
    samp_vod::FUser *head = samp_vod::zd_user_First();
    while (head && !(now < head->last_time + rate)) {
        samp_vod::user_Delete(*head);
        head = samp_vod::zd_user_First();
    }
}

// Return the rule that refuses CHAT, a line read at NOW, or an empty string when no
// rule does: "word" when it holds a word of -words, "rate" when its user wrote less
// than -rate_ms before.
static algo::strptr GetRefuseReason(ams::SampVodChatMsg &chat, algo::UnTime now) {
    algo::strptr text = ams::text_Getary(chat);
    bool word = false;
    ind_beg(algo::Sep_curs, item, samp_vod::_db.cmdline.words, ',') {
        word = word || (ch_N(item) > 0 && algo::FindStr(text, item, false) >= 0);
    }ind_end;
    samp_vod::FUser *user = samp_vod::ind_user_Find(algo::strptr(chat.user));
    bool rate = user && now < user->last_time + GetRateDiff();
    return word ? algo::strptr("word") : rate ? algo::strptr("rate") : algo::strptr();
}

// h_ckpt_input hook: decide MSG, one record of chat/raw.  A chat line is approved or
// refused, and its user's time is recorded either way; a poll open or cancel, or a
// clear, is approved as it is; anything else is dropped.  Every -ckpt_every records
// read the moderator checkpoints, counted by the input position so the checkpoint
// falls at the same record in every run.
static void ModerateInputCb(samp_vod::FDb &db, ams::MsgHeader &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    algo::UnTime now = ckpt.seq_time;
    ForgetUser(now);
    ams::SampVodChatMsg *chat = ams::SampVodChatMsg_Castdown(msg);
    bool poll = ams::SampVodPollOpenMsg_Castdown(msg) != NULL || ams::SampVodPollCancelMsg_Castdown(msg) != NULL;
    bool clear = ams::SampVodClearMsg_Castdown(msg) != NULL;
    algo::strptr reason = chat ? GetRefuseReason(*chat, now) : algo::strptr();
    bool approve = poll || clear || (chat && ch_N(reason) == 0);
    bool refuse = chat && ch_N(reason) > 0;
    if (approve) {
        lib_x2cli::CkptEmit(db.c_approved, &msg);
        db.trace.n_approve++;
    }
    if (refuse) {
        algo::ByteAry buf;
        ams::SampVodRejectMsg *reject = samp_vod::SampVodRejectMsg_FmtByteAry(buf, algo::strptr(chat->user), reason, ams::text_Getary(*chat));
        lib_x2cli::CkptEmit(db.c_reject, &Castbase(*reject));
        db.trace.n_reject++;
    }
    if (chat) {
        TouchUser(algo::strptr(chat->user), now);
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && ckpt.c_cur && (lib_x2cli::CkptInputSeq() + 1) % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_ckpt_state hook: restore one user's last line from MSG, a record of the snapshot a
// predecessor wrote.  The records come in the order of last lines, so the restored
// list keeps that order.
static void ModerateStateCb(samp_vod::FDb &, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    ams::SampVodRatestate state;
    if (rec && ams::SampVodRatestate_ReadStrptrMaybe(state, algo::memptr_ToStrptr(data_Getary(*rec)))) {
        TouchUser(algo::strptr(state.user), state.last_time);
    }
}

// h_ckpt_snap hook: write every user the rate rule still needs, oldest last line
// first, one record each.  Each record is an x2.RawMsg holding the state as its ssim
// tuple, which the platform carries without reading.
static void ModerateSnapCb(samp_vod::FDb &, lib_x2cli::FCkptstream &) {
    algo::ByteAry rec;
    ind_beg(samp_vod::_db_zd_user_curs, user, samp_vod::_db) {
        ams::SampVodRatestate state;
        state.user = user.user;
        state.last_time = user.last_time;
        ary_RemoveAll(rec);
        x2::RawMsg_FmtAlloc(ary_GetAlloc(rec), algo::strptr_ToMemptr(tempstr() << state));
        lib_x2cli::CkptPublishSnap((ams::MsgHeader*)rec.ary_elems);
    }ind_end;
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void ModerateAuthOkCb() {
    lib_x2cli::CkptBegin();
}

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
