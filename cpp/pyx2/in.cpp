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
// Target: pyx2 (so) -- Python extension module: an X2 client built on lib_x2cli
// Exceptions: yes
// Source: cpp/pyx2/in.cpp
//
// What the gateway sends the app: every handler of the pyx2.In dispatch.
// lib_x2cli handles each message first and then hands it here (h_msg).  A request
// id names the read or the writer an answer belongs to, and a stream id the read
// a record belongs to.  The handlers run inside the main loop, with the GIL
// released, so they change the in-memory database and nothing of Python, and each
// one that changes what a Python call may wait on ends the loop's slice (Wake).

#include "include/algo.h"
#include "include/pyx2.h"

// An open answered with stream MSG, and the request id says whose: a read's or a
// writer's.
void pyx2::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    pyx2::FRead *read = pyx2::ind_read_Find(msg.request_id);
    pyx2::FWrite *write = read ? NULL : pyx2::ind_write_Find(msg.request_id);
    if (read) {
        pyx2::ReadOpenAnswer(*read, msg);
    } else if (write) {
        pyx2::WriteOpenAnswer(*write, msg);
    }
}

// An end-of-request MSG: the end of a read's open, of the fetch of one of its
// streams, of a writer's open, or of a command.
void pyx2::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    pyx2::FRead *read = pyx2::ind_read_Find(msg.request_id);
    pyx2::FReadstream *readstream = read ? NULL : pyx2::ind_readstream_req_Find(msg.request_id);
    pyx2::FWrite *write = read || readstream ? NULL : pyx2::ind_write_Find(msg.request_id);
    if (read) {
        pyx2::ReadOpenEnd(*read, msg.retcode, text_Getary(msg));
    } else if (readstream) {
        pyx2::ReadFetchEnd(*readstream, msg.retcode, text_Getary(msg));
    } else if (write) {
        pyx2::WriteOpenEnd(*write, msg.retcode, text_Getary(msg));
    } else {
        (void)pyx2::CmdEnd(msg.request_id);
    }
}

// An error MSG from the gateway, which refuses the request it names: a read's
// open or fetch, or a writer's open.  The read or the writer fails with the
// gateway's words.
void pyx2::In_GUErrorMsg(x2::GUErrorMsg &msg) {
    pyx2::FRead *read = pyx2::ind_read_Find(msg.request_id);
    pyx2::FReadstream *readstream = read ? NULL : pyx2::ind_readstream_req_Find(msg.request_id);
    pyx2::FWrite *write = read || readstream ? NULL : pyx2::ind_write_Find(msg.request_id);
    tempstr text;
    text << text_Getary(msg) << Keyval("reason", msg.reason);
    if (readstream && !readstream->p_read) {
        pyx2::readstream_Delete(*readstream);
    } else if (readstream) {
        read = readstream->p_read;
    }
    if (read) {
        pyx2::ReadFail(*read, text);
    } else if (write) {
        pyx2::WriteFail(*write, text);
    }
}

// Append to the batch of READSTREAM's read each message of record MSG, at the
// position it holds in READSTREAM's stream and in its partition.  A message
// below FROM_SEQ was delivered already and is skipped.
static void AppendRecord(pyx2::FReadstream &readstream, x2::Txnmsg &msg, u64 from_seq) {
    algo::SeqType first = lib_x2prot::StreamSeq(msg, readstream.stream_id);
    bool present = x2::SeqPresentQ(first);
    bool part = x2::SeqPresentQ(msg.part_seq);
    u64 seq = present ? first.value : from_seq;
    u64 part_seq = part ? msg.part_seq.value : 0;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        if (!present || seq >= from_seq) {
            pyx2::AppendMsg(*readstream.p_read, readstream.stream_id, seq, part_seq, msg.seq_time, msg.event_time, payload, lib_x2prot::TxnmsgSpan(msg));
        }
        seq++;
        part_seq += part;
    }ind_end;
}

// A record MSG: each message it carries joins the batch of the read that reads
// one of its streams -- the stream, its partition or its lane -- at the position
// it holds there, and the read moves past every position the record covers.  A
// message below the position the read has reached was delivered already.
void pyx2::In_Txnmsg(x2::Txnmsg &msg) {
    pyx2::FReadstream *readstream = pyx2::ind_readstream_Find(x2::StreamOf(msg.stream_id));
    if (!readstream) {
        readstream = pyx2::ind_readstream_Find(x2::PartOf(msg.stream_id));
    }
    if (!readstream) {
        readstream = pyx2::ind_readstream_Find(x2::LaneOf(msg.stream_id));
    }
    if (readstream && readstream->p_read) {
        AppendRecord(*readstream, msg, readstream->beg_seq);
        if (lib_x2prot::TxnmsgCoversQ(msg, readstream->stream_id, algo::SeqType(readstream->beg_seq))) {
            readstream->beg_seq = lib_x2prot::RunEnd(msg, readstream->stream_id).value;
        }
        pyx2::FRead &read = *readstream->p_read;
        if (readstream->beg_seq >= readstream->end_seq) {
            pyx2::ReadstreamDone(*readstream);
        }
        pyx2::ReadDoneMaybe(read);
        pyx2::Wake();
    }
}

// One record of the answer MSG to a stream's key query, found by the query's
// request id.  A record joins the batch of the stream's read at the position it
// holds, in the order the index answers.  An x2.Key closing a full page is the
// key the stream's next page starts at, which its end sends (ReadFetchEnd).
void pyx2::In_GUQueryRecMsg(x2::GUQueryRecMsg &msg) {
    pyx2::FReadstream *readstream = pyx2::ind_readstream_req_Find(msg.request_id);
    if (readstream && readstream->p_read) {
        ind_beg(x2::GUQueryRecMsg_rec_curs, rec, msg) {
            x2::Key *resume = x2::Key_Castdown(rec);
            x2::Txnmsg *txnmsg = x2::Txnmsg_Castdown(rec);
            if (resume) {
                readstream->keyspec.beg = key_Getary(*resume);
                readstream->more = true;
            } else if (txnmsg) {
                AppendRecord(*readstream, *txnmsg, 0);
            }
        }ind_end;
        pyx2::Wake();
    }
}

// A gap MSG: positions of a stream a read reads are gone, freed by retention, and
// the read resumes past them.
void pyx2::In_GapMsg(x2::GapMsg &msg) {
    pyx2::FReadstream *readstream = pyx2::ind_readstream_Find(msg.stream_id);
    if (readstream && readstream->p_read) {
        u64_UpdateMax(readstream->beg_seq, msg.end.value);
        pyx2::FRead &read = *readstream->p_read;
        if (readstream->beg_seq >= readstream->end_seq) {
            pyx2::ReadstreamDone(*readstream);
        }
        pyx2::ReadDoneMaybe(read);
        pyx2::Wake();
    }
}

// Hand MSG, a message of the metric subscription, to the read that holds it.
static void MetricMsg(ams::MsgHeader &msg) {
    if (pyx2::_db.c_msub) {
        pyx2::AppendMsg(*pyx2::_db.c_msub, x2::StreamId(), 0, 0, algo::UnTime(), algo::UnTime(), msg);
        pyx2::Wake();
    }
}

// A metric definition MSG, for the metric subscription.
void pyx2::In_GUDefMetricMsg(x2::GUDefMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// A metric update MSG, for the metric subscription.
void pyx2::In_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// A metric withdrawal MSG, for the metric subscription.
void pyx2::In_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg) {
    MetricMsg(Castbase(msg));
}

// An ack MSG.  The gateway answers each publish of an acked writer with one, and
// a publish of any other writer only when it rejects it.  A repeat of a record
// the gateway already holds is no rejection.  Any other reason is counted, with
// the first one's reason kept (Writer.nreject, Writer.reason), and fails the
// writer of the stream, since the records after the rejected one would not
// follow on.
void pyx2::In_GUAckMsg(x2::GUAckMsg &msg) {
    pyx2::FWrite *write = pyx2::ind_write_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    bool success = msg.reason.value == x2_Reason_Success;
    bool reject = !success && msg.reason.value != x2_Reason_Duplicate_seqno;
    if (write && write->ack && write->npending > 0) {
        write->npending--;
        write->nack += success ? 1 : 0;
        pyx2::Wake();
    }
    if (write && reject && write->nreject == 0) {
        write->reject_reason = msg.reason;
    }
    if (write && reject) {
        write->nreject++;
        pyx2::WriteFail(*write, tempstr() << "the gateway rejected a publish" << Keyval("seq", msg.beg_seq) << Keyval("reason", msg.reason));
    }
}

// A sync answer MSG: every publish of the connection on the stream reached its
// txn, and the stream's eof then.
void pyx2::In_GUSyncMsg(x2::GUSyncMsg &msg) {
    pyx2::FWrite *write = pyx2::ind_write_stream_Find(lib_x2prot::StripEphemeralId(msg.stream_id));
    if (write) {
        write->sync_wait = false;
        write->eof = msg.eof;
        pyx2::Wake();
    }
}

// The gateway closed a stream, MSG says why.  The app's own close is expected.
// Any other -- the stream deleted, the right to it revoked, another writer
// preempting it -- fails the writer or the read that holds the stream.
void pyx2::In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg) {
    x2::StreamId stream_id = lib_x2prot::StripEphemeralId(msg.stream_id);
    pyx2::FWrite *write = pyx2::ind_write_stream_Find(stream_id);
    pyx2::FReadstream *readstream = pyx2::ind_readstream_Find(stream_id);
    if (msg.reason.value != x2_Closereason_userreq) {
        tempstr text;
        text << "the gateway closed the stream" << Keyval("reason", msg.reason);
        if (write) {
            pyx2::WriteFail(*write, text);
        }
        if (readstream && readstream->p_read) {
            pyx2::ReadFail(*readstream->p_read, text);
        }
    }
}

// A pubcredit grant: lib_x2cli has raised the limit, so a publish waiting for room
// tests again.
void pyx2::In_GUPubcreditMsg(x2::GUPubcreditMsg &) {
    pyx2::Wake();
}
