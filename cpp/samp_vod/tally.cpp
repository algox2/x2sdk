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
// Source: cpp/samp_vod/tally.cpp
//
// Polls: -poll opens one, and the tally userproc counts its votes and writes its result
// to <chan>/poll.  -poll writes a SampVodPollOpenMsg to chat/raw, and the moderator
// forwards it to chat/approved.  The poll names the segment whose seal closes it,
// close_segno: the newest segment when it opened, plus -segs.  A viewer votes by writing
// a chat line "!vote <option>", which counts for every open poll that lists the option;
// a user's last vote in the window counts.  The window runs from the poll's open to the
// chat_pos of segment close_segno, judged by positions on chat/approved alone, so the
// result is independent of which input reaches the tally first.
// Three rules keep that true.  A vote is kept with its position until its poll closes.
// A segment whose chat_pos lies ahead of the chat read is held for later polls; one behind
// it is dropped, and a poll naming it has an empty window.  Results are written in the
// order the polls opened, so a replay writes them at the same positions.
// While a poll is open, each option publishes a gauge of the ballots on it for the bar
// widget.  -poll -cancel writes a SampVodPollCancelMsg; a canceled poll is ready at once
// and writes the cancel in place of a result.  A poll whose segment lies past the video's
// end never closes and holds every later result; canceling it releases them.

#include "include/algo.h"
#include "include/samp_vod.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Return how far the tally has read chat/approved: the position after the last chat
// record delivered.
static u64 GetChatReadPos() {
    return samp_vod::_db.c_chat ? samp_vod::_db.c_chat->resume.value : 0;
}

// Raise how far the tally's segment read reached to END, one past a segment number it
// read.  Read segments and a restored snapshot both come through here.
static void ReachSeg(u64 end) {
    samp_vod::_db.seg_end = u64_Max(samp_vod::_db.seg_end, end);
}

// Hold segment SEGNO and its CHAT_POS for a poll that may name it later.
static void HoldSeg(u64 segno, u64 chat_pos) {
    samp_vod::FSeg &seg = samp_vod::seg_Alloc();
    seg.seg = segno;
    seg.chat_pos = chat_pos;
    vrfy_(samp_vod::seg_XrefMaybe(seg));
}

// Drop the held segments that the chat read has reached.  A poll read from now on
// lies at or past the chat read, so it finds such a segment's boundary at or before
// its own open and needs nothing from the segment.
static void DropSeg() {
    samp_vod::FSeg *head = samp_vod::zd_seg_First();
    while (head && GetChatReadPos() >= head->chat_pos) {
        samp_vod::seg_Delete(*head);
        head = samp_vod::zd_seg_First();
    }
}

// Set the boundary of POLL to POS, the position below which a vote counts.  Every
// boundary passes through here: one found from a segment, one implied by a segment
// already behind the chat read, and one restored from a snapshot.
static void SetBoundary(samp_vod::FPoll &poll, u64 pos) {
    poll.close_pos = pos;
    poll.close_known = true;
}

// Mark POLL canceled: it writes its cancel in place of a result, as soon as the polls
// opened before it have written theirs.  A cancel read and one restored from a
// snapshot both come through here.
static void CancelPoll(samp_vod::FPoll &poll) {
    poll.canceled = true;
}

// Return the option of POLL named OPTION, or NULL when the poll lists none.
static samp_vod::FOption *FindOption(samp_vod::FPoll &poll, algo::strptr option) {
    samp_vod::FOption *ret = NULL;
    ind_beg(samp_vod::poll_zd_option_curs, row, poll) {
        if (!ret && row.option == option) {
            ret = &row;
        }
    }ind_end;
    return ret;
}

// Publish OPTION's gauge: the number of ballots now on it.
static void PublishGauge(samp_vod::FOption &option) {
    if (option.c_metric) {
        lib_ams::MetricSet(*option.c_metric, u64(samp_vod::zd_ballot_N(option)));
    }
}

// Make OPTION the ballot of USER in POLL, the option of the user's latest vote, and
// update the gauges of the options it moved between.  A ballot is created or changes
// option only here.
static void SetBallot(samp_vod::FPoll &poll, algo::strptr user, samp_vod::FOption &option) {
    samp_vod::FBallot *ballot = samp_vod::ind_ballot_Find(poll, user);
    samp_vod::FOption *old = ballot ? ballot->p_option : NULL;
    if (!ballot) {
        ballot = &samp_vod::ballot_Alloc();
        ballot->p_poll = &poll;
        ballot->p_option = &option;
        ballot->user = user;
        vrfy_(samp_vod::ballot_XrefMaybe(*ballot));
    } else if (old != &option) {
        samp_vod::zd_ballot_Remove(*old, *ballot);
        ballot->p_option = &option;
        samp_vod::zd_ballot_Insert(option, *ballot);
    }
    if (old && old != &option) {
        PublishGauge(*old);
    }
    PublishGauge(option);
}

// Record a vote by USER for OPTION in POLL, read at position POS of chat/approved, and
// make it the user's ballot.  Votes read and votes restored from a snapshot both come
// through here.
static void AddVote(samp_vod::FPoll &poll, algo::strptr user, samp_vod::FOption &option, u64 pos) {
    samp_vod::FVote &vote = samp_vod::vote_Alloc();
    vote.p_poll = &poll;
    vote.user = user;
    vote.option = option.option;
    vote.pos = pos;
    vrfy_(samp_vod::vote_XrefMaybe(vote));
    SetBallot(poll, user, option);
}

// Create poll NAME, closed by segment CLOSE_SEGNO, with the comma-separated OPTIONS,
// opened at position OPEN_POS of chat/approved, and a gauge per option.  Return the
// poll, or NULL, saying why, when a poll of that name is already open or the name or
// an option breaks the rule -poll applies.  Viewers write chat/raw, so a poll record
// can come from anyone.
static samp_vod::FPoll *CreatePoll(algo::strptr name, u64 close_segno, algo::strptr options, u64 open_pos) {
    tempstr refusal;
    if (!samp_vod::WordQ(name)) {
        refusal << "the poll name is not 1 to 32 letters, digits, _ or -";
    } else if (samp_vod::ind_poll_Find(name)) {
        refusal << "a poll of this name is still open";
    } else {
        refusal << samp_vod::GetOptionRefusal(options);
    }
    samp_vod::FPoll *ret = ch_N(refusal) == 0 ? &samp_vod::poll_Alloc() : NULL;
    if (ret) {
        ret->poll = name;
        ret->close_segno = close_segno;
        ret->options = options;
        ret->open_pos = open_pos;
        vrfy_(samp_vod::poll_XrefMaybe(*ret));
        ind_beg(algo::Sep_curs, item, options, ',') {
            samp_vod::FOption &option = samp_vod::option_Alloc();
            option.p_poll = ret;
            option.option = item;
            option.c_metric = &lib_ams::MetricDef(tempstr() << "poll." << name << "." << item, x2_MetricType_gauge, x2_Unit_);
            vrfy_(samp_vod::option_XrefMaybe(option));
            PublishGauge(option);
        }ind_end;
    } else {
        prerr("samp_vod.poll_refused"
              << Keyval("poll", name)
              << Keyval("options", options)
              << Keyval("comment", refusal));
    }
    return ret;
}

// Open the poll MSG announces, read at position OPEN_POS of chat/approved, and find
// its boundary if the segment that closes it was already read.  A segment still held
// gives the boundary.  A segment read and dropped lay behind the chat read, so the
// boundary is at or before the open and the window is empty.
static void OpenPoll(ams::SampVodPollOpenMsg &msg, u64 open_pos) {
    samp_vod::FPoll *poll = CreatePoll(algo::strptr(msg.poll), msg.close_segno, ams::options_Getary(msg), open_pos);
    samp_vod::FSeg *seg = poll ? samp_vod::ind_seg_Find(msg.close_segno) : NULL;
    if (seg) {
        SetBoundary(*poll, seg->chat_pos);
    } else if (poll && msg.close_segno < samp_vod::_db.seg_end) {
        SetBoundary(*poll, open_pos);
    }
}

// Read CHAT, a line at position POS of chat/approved, as a vote when it is "!vote
// <option>": it counts for every open poll that lists the option.
static void ReadVote(ams::SampVodChatMsg &chat, u64 pos) {
    algo::strptr text = ams::text_Getary(chat);
    bool vote = algo::StartsWithQ(text, "!vote ");
    algo::strptr choice = vote ? algo::Trimmed(algo::ch_RestFrom(text, 6)) : algo::strptr();
    if (vote && ch_N(choice) > 0) {
        ind_beg(samp_vod::_db_zd_poll_curs, poll, samp_vod::_db) {
            samp_vod::FOption *option = FindOption(poll, choice);
            if (option) {
                AddVote(poll, algo::strptr(chat.user), *option, pos);
            }
        }ind_end;
    }
}

// Read SEG, a record of seg: it may give an open poll its boundary, and it is held
// while its chat_pos lies ahead of the chat read.
static void ReadSeg(ams::SampVodSegMsg &seg) {
    ReachSeg(seg.segno + 1);
    ind_beg(samp_vod::_db_zd_poll_curs, poll, samp_vod::_db) {
        if (!poll.close_known && poll.close_segno == seg.segno) {
            SetBoundary(poll, seg.chat_pos);
        }
    }ind_end;
    if (seg.chat_pos > GetChatReadPos()) {
        HoldSeg(seg.segno, seg.chat_pos);
    }
}

// Return whether POLL can close: it was canceled, or its boundary is known and the
// chat read has reached it, so every vote below the boundary has been read.
static bool PollReadyQ(samp_vod::FPoll &poll) {
    return poll.canceled || (poll.close_known && GetChatReadPos() >= poll.close_pos);
}

// Count each user's last vote in POLL below its boundary, format the result into BUF,
// and return it.  The ballots hold each user's latest vote of any position, including
// a vote read past the boundary before the boundary was known, so the ballots are
// rebuilt from the votes below the boundary, in chat order, and the result is read off
// them.  The winner is the option with the most ballots, the first listed on a tie; a
// poll nobody voted in has none.
static ams::SampVodPollResultMsg *CountPoll(samp_vod::FPoll &poll, algo::ByteAry &buf) {
    samp_vod::FBallot *ballot = samp_vod::zd_ballot_First(poll);
    while (ballot) {
        samp_vod::ballot_Delete(*ballot);
        ballot = samp_vod::zd_ballot_First(poll);
    }
    ind_beg(samp_vod::poll_zd_vote_curs, vote, poll) {
        samp_vod::FOption *option = vote.pos < poll.close_pos ? FindOption(poll, vote.option) : NULL;
        if (option) {
            SetBallot(poll, vote.user, *option);
        }
    }ind_end;
    tempstr counts;
    algo::ListSep sep(",");
    samp_vod::FOption *winner = NULL;
    ind_beg(samp_vod::poll_zd_option_curs, option, poll) {
        counts << sep << option.option << ":" << samp_vod::zd_ballot_N(option);
        i32 nballot = samp_vod::zd_ballot_N(option);
        if (nballot > 0 && (!winner || nballot > samp_vod::zd_ballot_N(*winner))) {
            winner = &option;
        }
    }ind_end;
    return samp_vod::SampVodPollResultMsg_FmtByteAry(buf, poll.poll, u32(samp_vod::zd_ballot_N(poll)), winner ? algo::strptr(winner->option) : algo::strptr(), counts);
}

// Close POLL: write its result, or its cancel when it was canceled, to poll, retire
// its gauges and delete it.
static void ClosePoll(samp_vod::FPoll &poll) {
    algo::ByteAry buf;
    ams::MsgHeader *out = poll.canceled
        ? &Castbase(*samp_vod::SampVodPollCancelMsg_FmtByteAry(buf, poll.poll))
        : &Castbase(*CountPoll(poll, buf));
    lib_x2cli::CkptEmit(samp_vod::_db.c_poll, out);
    prlog("samp_vod.poll_end"
          << Keyval("poll", poll.poll)
          << Keyval("record", lib_ams::ToString(*out)));
    ind_beg(samp_vod::poll_zd_option_curs, option, poll) {
        if (option.c_metric) {
            lib_ams::UndefMetric(*option.c_metric);
            option.c_metric = NULL;
        }
    }ind_end;
    samp_vod::poll_Delete(poll);
}

// Close the polls that are ready, in the order they opened.  A ready poll behind one
// still open waits, so results come out in poll order whatever order the boundaries
// arrive in.
static void CloseReadyPoll() {
    samp_vod::FPoll *head = samp_vod::zd_poll_First();
    while (head && PollReadyQ(*head)) {
        ClosePoll(*head);
        head = samp_vod::zd_poll_First();
    }
}

// h_ckpt_input hook: read MSG, a record of chat/approved or of seg.  A poll open opens
// a poll, a cancel cancels an open poll of that name, a chat line may be a vote, and a
// segment may give a poll its boundary.  Then the segments the chat read reached are
// dropped and the ready polls close.  Every -ckpt_every chat records the tally
// checkpoints, counted by the chat position so the checkpoint falls at the same record
// in every run.
static void TallyInputCb(samp_vod::FDb &db, ams::MsgHeader &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    bool from_seg = ckpt.c_cur == db.c_seg_in;
    ams::SampVodSegMsg *seg = from_seg ? ams::SampVodSegMsg_Castdown(msg) : NULL;
    ams::SampVodPollOpenMsg *open = from_seg ? NULL : ams::SampVodPollOpenMsg_Castdown(msg);
    ams::SampVodPollCancelMsg *cancel = from_seg ? NULL : ams::SampVodPollCancelMsg_Castdown(msg);
    ams::SampVodChatMsg *chat = from_seg ? NULL : ams::SampVodChatMsg_Castdown(msg);
    samp_vod::FPoll *canceled = cancel ? samp_vod::ind_poll_Find(algo::strptr(cancel->poll)) : NULL;
    u64 pos = GetChatReadPos() - 1;
    if (seg) {
        ReadSeg(*seg);
    }
    if (open) {
        OpenPoll(*open, pos);
    }
    if (canceled) {
        CancelPoll(*canceled);
    }
    if (chat) {
        ReadVote(*chat, pos);
    }
    DropSeg();
    CloseReadyPoll();
    u32 every = db.cmdline.ckpt_every;
    if (!from_seg && every > 0 && GetChatReadPos() % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// Publish TUPLE, one snapshot record as its ssim tuple, as an x2.RawMsg on the
// snapshot being written, using BUF as scratch.
static void PublishTallyState(algo::ByteAry &buf, algo::strptr tuple) {
    ary_RemoveAll(buf);
    x2::RawMsg_FmtAlloc(ary_GetAlloc(buf), algo::strptr_ToMemptr(tuple));
    lib_x2cli::CkptPublishSnap((ams::MsgHeader*)buf.ary_elems);
}

// h_ckpt_snap hook: write the tally's state.  One mark says how far the segment read
// reached, one record per held segment follows, and each open poll comes in the order
// it opened, followed by its votes in chat order.  The ballots and gauges are not
// written: a restore rebuilds them from the votes.
static void TallySnapCb(samp_vod::FDb &, lib_x2cli::FCkptstream &) {
    algo::ByteAry buf;
    ams::SampVodTallyMark mark;
    mark.seg_end = samp_vod::_db.seg_end;
    PublishTallyState(buf, tempstr() << mark);
    ind_beg(samp_vod::_db_zd_seg_curs, seg, samp_vod::_db) {
        ams::SampVodTallySeg row;
        row.segno = seg.seg;
        row.chat_pos = seg.chat_pos;
        PublishTallyState(buf, tempstr() << row);
    }ind_end;
    ind_beg(samp_vod::_db_zd_poll_curs, poll, samp_vod::_db) {
        ams::SampVodTallyPoll row;
        row.poll = poll.poll;
        row.close_segno = poll.close_segno;
        row.open_pos = poll.open_pos;
        row.close_pos = poll.close_pos;
        row.close_known = poll.close_known;
        row.canceled = poll.canceled;
        row.options = poll.options;
        PublishTallyState(buf, tempstr() << row);
        ind_beg(samp_vod::poll_zd_vote_curs, vote, poll) {
            ams::SampVodTallyVote vrow;
            vrow.poll = poll.poll;
            vrow.user = vote.user;
            vrow.option = vote.option;
            vrow.pos = vote.pos;
            PublishTallyState(buf, tempstr() << vrow);
        }ind_end;
    }ind_end;
}

// h_ckpt_state hook: restore one record MSG of the snapshot a predecessor wrote, which
// is a mark, a held segment, an open poll or one of its votes.
static void TallyStateCb(samp_vod::FDb &, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    algo::strptr data = rec ? algo::memptr_ToStrptr(data_Getary(*rec)) : algo::strptr();
    ams::SampVodTallyMark mark;
    ams::SampVodTallySeg seg;
    ams::SampVodTallyPoll poll;
    ams::SampVodTallyVote vote;
    if (ams::SampVodTallyMark_ReadStrptrMaybe(mark, data)) {
        ReachSeg(mark.seg_end);
    } else if (ams::SampVodTallySeg_ReadStrptrMaybe(seg, data)) {
        HoldSeg(seg.segno, seg.chat_pos);
    } else if (ams::SampVodTallyPoll_ReadStrptrMaybe(poll, data)) {
        samp_vod::FPoll *row = CreatePoll(algo::strptr(poll.poll), poll.close_segno, poll.options, poll.open_pos);
        if (row && poll.close_known) {
            SetBoundary(*row, poll.close_pos);
        }
        if (row && poll.canceled) {
            CancelPoll(*row);
        }
    } else if (ams::SampVodTallyVote_ReadStrptrMaybe(vote, data)) {
        samp_vod::FPoll *row = samp_vod::ind_poll_Find(algo::strptr(vote.poll));
        samp_vod::FOption *option = row ? FindOption(*row, algo::strptr(vote.option)) : NULL;
        if (option) {
            AddVote(*row, algo::strptr(vote.user), *option, vote.pos);
        }
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void TallyAuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Run as the tally userproc: declare its two inputs, its output and its checkpoint,
// connect, and let the main loop drive the checkpoint sequence until the userproc is
// ended.  Does not return before then.
void samp_vod::RunTally() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_vod";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::CkptInit(GetCutPath("tally"), GetChanPath("snap/tally"));
    _db.c_chat = &lib_x2cli::CkptAddInput(GetChanPath("chat/approved"));
    _db.c_seg_in = &lib_x2cli::CkptAddInput(GetChanPath("seg"));
    _db.c_poll = &lib_x2cli::CkptAddOutput(GetChanPath("poll"));
    lib_x2cli::h_ckpt_state_Set2(_db, TallyStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, TallyInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, TallySnapCb);
    lib_x2cli::h_auth_ok_Set0(TallyAuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_vod::MainLoop();
}

// Open the poll named by -poll with -options, closed by the segment -segs after the
// newest one, by writing its SampVodPollOpenMsg to chat/raw.  With -cancel, write a
// SampVodPollCancelMsg for the open poll of that name instead.  The moderator forwards
// either to chat/approved, where the tally reads it.
void samp_vod::RunPoll() {
    command::samp_vod &cmd = _db.cmdline;
    algo::ByteAry buf;
    bool found = false;
    u64 last = 0;
    if (!cmd.cancel) {
        tempstr out = ReadAddr(tempstr() << GetChanPath("seg") << "@-1..eof");
        ind_beg(algo::Line_curs, line, out) {
            ams::MsgHeader *msg = ReadMsg(line, buf);
            ams::SampVodSegMsg *seg = msg ? ams::SampVodSegMsg_Castdown(*msg) : NULL;
            if (seg) {
                last = seg->segno;
                found = true;
            }
        }ind_end;
    }
    tempstr refusal;
    if (!WordQ(cmd.poll)) {
        refusal << "name the poll with 1 to 32 letters, digits, _ or -";
    } else if (!cmd.cancel && cmd.segs < 1) {
        refusal << "-segs must be at least 1, since the newest segment is already sealed";
    } else if (!cmd.cancel) {
        refusal << GetOptionRefusal(cmd.options);
    }
    if (ch_N(refusal) > 0) {
        prerr("samp_vod.bad_poll"
              << Keyval("poll", cmd.poll)
              << Keyval("options", cmd.options)
              << Keyval("comment", refusal));
        algo_lib::_db.exit_code = 1;
    } else if (!cmd.cancel && !found) {
        prerr("samp_vod.no_segment"
              << Keyval("comment", "the ingest has published no segment yet, so no segment can close a poll"));
        algo_lib::_db.exit_code = 1;
    } else {
        algo::ByteAry msgbuf;
        ams::MsgHeader *msg = cmd.cancel
            ? &Castbase(*samp_vod::SampVodPollCancelMsg_FmtByteAry(msgbuf, cmd.poll))
            : &Castbase(*samp_vod::SampVodPollOpenMsg_FmtByteAry(msgbuf, cmd.poll, last + cmd.segs, cmd.options));
        if (WriteMsg(GetChanPath("chat/raw"), *msg)) {
            prlog("samp_vod.poll" << Keyval("record", lib_ams::ToString(*msg)));
        } else {
            algo_lib::_db.exit_code = 1;
        }
    }
}
