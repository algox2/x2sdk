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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/reqin.cpp
//
// What the gateway sends the requests of an app: every handler of the
// lib_x2cli.ReqIn dispatch.  AppTell hands each message here after lib_x2cli's own
// handlers, and before h_msg.  A request
// id names the read or the writer an answer belongs to, and a stream id the read
// a record belongs to.  The handlers run inside the main loop and change only the
// in-memory database; each one that changes what a caller may wait on calls Wake,
// and the client that loaded the library decides what a wake does.

#include "include/algo.h"
#include "include/lib_x2cli.h"


// An open answered with stream MSG, and the request id says whose: a read's or a
// writer's.
void lib_x2cli::ReqIn_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    lib_x2cli::FRead *read = lib_x2cli::ind_read_Find(msg.request_id);
    lib_x2cli::FWrite *write = read ? NULL : lib_x2cli::ind_write_Find(msg.request_id);
    if (read) {
        lib_x2cli::ReadOpenAnswer(*read, msg);
    } else if (write) {
        lib_x2cli::WriteOpenAnswer(*write, msg);
    }
}

// An end-of-request MSG: the end of a read's open, of the fetch of one of its
// streams, of a writer's open, or of a command.  A read the app hears through h_msg
// (tell) hears one end, the library's (zd_read_end_Step), so the ends of its open and
// of its queries are kept from h_msg (FDb.untold).
void lib_x2cli::ReqIn_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    lib_x2cli::FRead *read = lib_x2cli::ind_read_Find(msg.request_id);
    lib_x2cli::FReadstream *readstream = read ? NULL : lib_x2cli::ind_readstream_req_Find(msg.request_id);
    lib_x2cli::FWrite *write = read || readstream ? NULL : lib_x2cli::ind_write_Find(msg.request_id);
    if ((read && read->tell && !lib_x2cli::_db.read_telling) || (readstream && readstream->p_read && readstream->p_read->tell)) {
        lib_x2cli::_db.untold = true;
    }
    if (read) {
        lib_x2cli::ReadOpenEnd(*read, msg.retcode, text_Getary(msg));
    } else if (readstream) {
        lib_x2cli::ReadFetchEnd(*readstream, msg.retcode, text_Getary(msg));
    } else if (write) {
        lib_x2cli::WriteOpenEnd(*write, msg.retcode, text_Getary(msg));
    } else {
        (void)lib_x2cli::CmdEnd(msg.request_id);
    }
}

// An error MSG from the gateway, which refuses the request it names: a read's
// open or fetch, a writer's open, or a command.  The read, the writer or the
// command fails with the gateway's words.
void lib_x2cli::ReqIn_GUErrorMsg(x2::GUErrorMsg &msg) {
    lib_x2cli::FRead *read = lib_x2cli::ind_read_Find(msg.request_id);
    lib_x2cli::FReadstream *readstream = read ? NULL : lib_x2cli::ind_readstream_req_Find(msg.request_id);
    lib_x2cli::FWrite *write = read || readstream ? NULL : lib_x2cli::ind_write_Find(msg.request_id);
    lib_x2cli::FCmd *cmd = read || readstream || write ? NULL : lib_x2cli::ind_cmd_Find(msg.request_id);
    tempstr text;
    text << text_Getary(msg) << Keyval("reason", msg.reason);
    if (cmd) {
        lib_x2cli::CmdRefuse(*cmd, text);
    }
    if (readstream && !readstream->p_read) {
        lib_x2cli::readstream_Delete(*readstream);
    } else if (readstream) {
        read = readstream->p_read;
    }
    if (read) {
        read->refused = true;
        lib_x2cli::ReadRefuse(*read, msg.reason, text);
    } else if (write) {
        lib_x2cli::WriteFail(*write, text);
    }
}

// Append to the batch of READSTREAM's read each message of record MSG, at the
// position it holds in READSTREAM's stream and in its partition.  A message
// below FROM_SEQ was delivered already and is skipped.  A message's event time is
// the one its x2.EventTimeMsg carries, else the record's publish time.
static void AppendRecord(lib_x2cli::FReadstream &readstream, x2::Txnmsg &msg, u64 from_seq) {
    algo::SeqType first = lib_x2prot::StreamSeq(msg, readstream.stream_id);
    bool present = x2::SeqPresentQ(first);
    bool part = x2::SeqPresentQ(msg.part_seq);
    u64 seq = present ? first.value : from_seq;
    u64 part_seq = part ? msg.part_seq.value : 0;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        if (!present || seq >= from_seq) {
            lib_x2cli::AppendMsg(*readstream.p_read, readstream.stream_id, seq, part_seq, msg.seq_time, x2::GetEventTime(payload, msg.event_time), payload, lib_x2prot::TxnmsgSpan(msg));
        }
        seq++;
        part_seq += part;
    }ind_end;
}

// A record MSG: each message it carries joins the batch of the read that reads
// one of its streams -- the stream, its partition or its lane -- at the position
// it holds there, and the read moves past every position the record covers.  A
// message below the position the read has reached was delivered already.
void lib_x2cli::ReqIn_Txnmsg(x2::Txnmsg &msg) {
    // a key read names no position, and a record of its stream is some other read's, so
    // the lookup passes a key read by for the partition or the lane
    x2::StreamId axis[3] = {x2::StreamOf(msg.stream_id), x2::PartOf(msg.stream_id), x2::LaneOf(msg.stream_id)};
    lib_x2cli::FReadstream *readstream = NULL;
    for (int i = 0; i < 3; i++) {
        lib_x2cli::FReadstream *found = readstream ? NULL : lib_x2cli::ind_readstream_Find(axis[i]);
        readstream = found && !found->keyspec.keyed ? found : readstream;
    }
    if (readstream && readstream->p_read) {
        AppendRecord(*readstream, msg, readstream->beg_seq);
        if (lib_x2prot::TxnmsgCoversQ(msg, readstream->stream_id, algo::SeqType(readstream->beg_seq))) {
            readstream->beg_seq = lib_x2prot::RunEnd(msg, readstream->stream_id).value;
        }
        lib_x2cli::FRead &read = *readstream->p_read;
        if (readstream->beg_seq >= readstream->end_seq) {
            lib_x2cli::ReadstreamDone(*readstream);
        }
        lib_x2cli::ReadDoneMaybe(read);
        lib_x2cli::Wake();
    }
}

// One answer MSG to a stream's key query, found by the query's request id.  Each
// record joins the batch of the stream's read at the position it holds, in the order
// the index answers, unless the app hears the read through h_msg (tell).  A key that
// stands nowhere answers as a del-flagged x2.KeyedMsg, which adds no record to a batch.
// An x2.Key closing a full page is the key the stream's next page starts at, which its
// end sends (ReadFetchEnd).
void lib_x2cli::ReqIn_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_req_Find(msg.request_id);
    if (readstream && readstream->p_read) {
        bool batch = !readstream->p_read->tell;
        ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) {
            x2::Key *resume = x2::Key_Castdown(rec);
            x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(rec);
            if (resume) {
                readstream->keyspec.beg = key_Getary(*resume);
                readstream->more = true;
            } else if (txnmsg && batch) {
                AppendRecord(*readstream, *txnmsg, 0);
            }
        }ind_end;
        lib_x2cli::Wake();
    }
}

// A gap MSG: positions of a stream a read reads are gone, freed by retention, and
// the read resumes past them.
void lib_x2cli::ReqIn_GapMsg(x2::GapMsg &msg) {
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_Find(msg.stream_id);
    if (readstream && readstream->p_read && !readstream->keyspec.keyed) {
        u64_UpdateMax(readstream->beg_seq, msg.end.value);
        lib_x2cli::FRead &read = *readstream->p_read;
        if (readstream->beg_seq >= readstream->end_seq) {
            lib_x2cli::ReadstreamDone(*readstream);
        }
        lib_x2cli::ReadDoneMaybe(read);
        lib_x2cli::Wake();
    }
}

// Hand MSG, a message of the metric subscription, to the read that holds it.
static void MetricMsg(ams::MsgHeader &msg) {
    if (lib_x2cli::_db.c_msub) {
        lib_x2cli::AppendMsg(*lib_x2cli::_db.c_msub, x2::StreamId(), 0, 0, algo::UnTime(), algo::UnTime(), msg);
        lib_x2cli::Wake();
    }
}

// A metric definition MSG, for the metric subscription.
void lib_x2cli::ReqIn_GUDefMetricMsg(x2::GUDefMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// A metric update MSG, for the metric subscription.
void lib_x2cli::ReqIn_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// A metric withdrawal MSG, for the metric subscription.
void lib_x2cli::ReqIn_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// An ack MSG.  The gateway answers each publish of an acked writer with one, and
// a publish of any other writer only when it rejects it.  A repeat of a record
// the gateway already holds is no rejection.  Any other reason is counted, with
// the first one's reason kept (FWrite.nreject, FWrite.reject_reason), and fails the
// writer of the stream, since the records after the rejected one would not
// follow on.
void lib_x2cli::ReqIn_GUAckMsg(x2::GUAckMsg &msg) {
    lib_x2cli::FWrite *write = lib_x2cli::ind_write_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    bool success = msg.reason.value == x2_Reason_Success;
    bool reject = !success && msg.reason.value != x2_Reason_Duplicate_seqno;
    if (write && write->ack && write->npending > 0) {
        write->npending--;
        write->nack += success ? 1 : 0;
        lib_x2cli::Wake();
    }
    if (write && reject && write->nreject == 0) {
        write->reject_reason = msg.reason;
    }
    if (write && reject) {
        write->nreject++;
        lib_x2cli::WriteFail(*write, tempstr() << "the gateway rejected a publish" << Keyval("seq", msg.beg_seq) << Keyval("reason", msg.reason));
    }
}

// A sync answer MSG: every publish of the connection on the stream reached its
// txn, and the stream's eof then.
void lib_x2cli::ReqIn_GUSyncMsg(x2::GUSyncMsg &msg) {
    lib_x2cli::FWrite *write = lib_x2cli::ind_write_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    if (write) {
        write->sync_wait = false;
        write->nsync_done = write->nsync_sent;
        write->eof = msg.eof;
        lib_x2cli::WaitDueWrite(*write);
        lib_x2cli::WriteWake(*write);
        lib_x2cli::Wake();
    }
}

// The gateway closed a stream, MSG says why.  The app's own close is expected.
// Any other close fails the writer that holds the stream, and fails the read only
// when the close takes the read role (CloseEveryQ), as In_GUCloseStreamMsg decides.
// A read of a revoked, deleted or partclose stream stays open, as the C++ client's
// does (atf_x2cli.Hold): the app hears the close through the writer's failure, and
// a deleted stream's read ends when a reconnect's reopen is refused.
void lib_x2cli::ReqIn_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    x2::StreamId stream_id = lib_x2prot::StripEphemeralId(msg.stream_id);
    lib_x2cli::FWrite *write = lib_x2cli::ind_write_stream_Find(stream_id);
    lib_x2cli::FReadstream *readstream = lib_x2cli::ind_readstream_Find(stream_id);
    bool gwclose = msg.reason.value != x2_Closereason_userreq;
    lib_x2cli::FRead *read = gwclose && lib_x2cli::CloseEveryQ(msg.reason) && readstream ? readstream->p_read : NULL;
    tempstr text;
    text << "the gateway closed the stream" << Keyval("reason", msg.reason);
    if (write && gwclose) {
        lib_x2cli::WriteFail(*write, text);
    }
    if (read) {
        lib_x2cli::ReadFail(*read, text);
    }
}
