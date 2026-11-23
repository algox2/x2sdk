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
// Source: cpp/pyx2/read.cpp
//
// A read, and the three Python types that hand its records to a program: Reader,
// Batch and Rec.
// A read is one open of a stream spec, name[@range] as x2read takes it, and one
// fetch per stream the open answers with.  lib_x2cli carries both across a lost
// connection, so a read sees each message once however often its stream moved.
// A read of a key address, name[key] and the other forms x2read takes, asks each
// stream's index for its keys a page at a time in place of the fetch.
// Each message a read receives is copied once, into the read's current batch: an
// Entry saying where the message sits, followed by the message.  Python takes the
// batch whole (Reader.next_batch, or the iterator, which takes one when the last
// is used up), and the read starts a new one.  A Rec is an index into a batch, so
// making one copies nothing, and a program that wants every payload of a batch at
// once asks the batch (Batch.data) and makes no Rec at all.

#include "include/algo.h"
#include "include/pyx2.h"

// -----------------------------------------------------------------------------

// Append MSG to BATCH, as the message at position SEQ of STREAM_ID, at PART_SEQ
// of its partition, sequenced at SEQ_TIME and produced at EVENT_TIME, one of the
// NMSG messages of the record that carried it.  The entry is padded to 8 bytes
// so the next one is aligned.
void pyx2::AppendEntry(pyx2::FBatch &batch, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg DFLTVAL(1)) {
    u32 len = msg.length;
    u32 off = u32(ary_N(batch.buf));
    algo::aryptr<u8> dst = ary_AllocN(batch.buf, (ssizeof(pyx2::Entry) + len + 7) & ~7);
    pyx2::Entry &entry = *(pyx2::Entry*)dst.elems;
    entry.stream_id = stream_id;
    entry.seq = seq;
    entry.part_seq = part_seq;
    entry.seq_time = seq_time;
    entry.event_time = event_time;
    entry.msglen = len;
    entry.nmsg = nmsg;
    memcpy(dst.elems + sizeof(pyx2::Entry), &msg, len);
    off_Alloc(batch) = off;
}

// Append MSG to the batch READ is filling, as AppendEntry describes it with
// STREAM_ID, SEQ, PART_SEQ, SEQ_TIME, EVENT_TIME and NMSG.  A read that took its
// last batch to Python starts a new one.
void pyx2::AppendMsg(pyx2::FRead &read, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg DFLTVAL(1)) {
    if (!read.p_batch) {
        read.p_batch = &pyx2::batch_Alloc();
        (void)pyx2::batch_XrefMaybe(*read.p_batch);
    }
    pyx2::AppendEntry(*read.p_batch, stream_id, seq, part_seq, seq_time, event_time, msg, nmsg);
}

// Mark READ done once every stream it reads has reached the end of its range.
void pyx2::ReadDoneMaybe(pyx2::FRead &read) {
    bool done = read.state == pyx2_ReadState_reading;
    ind_beg(pyx2::read_zd_readstream_curs, readstream, read) {
        done = done && readstream.done;
    }ind_end;
    if (done) {
        read.state = pyx2::ReadState(pyx2_ReadState_done);
    }
}

// Mark READSTREAM done: its fetch reached the end of its range or ended.  It
// leaves the index of live fetches, so the stream is free for another read.
void pyx2::ReadstreamDone(pyx2::FReadstream &readstream) {
    readstream.done = true;
    pyx2::ind_readstream_Remove(readstream);
}

// Fail READ with TEXT: the gateway refused it, and nothing more arrives for it.
void pyx2::ReadFail(pyx2::FRead &read, algo::strptr text) {
    if (read.state != pyx2_ReadState_failed) {
        read.state = pyx2::ReadState(pyx2_ReadState_failed);
        read.err = text;
    }
    pyx2::Wake();
}

// Send READSTREAM's next key query under a new request id, on the connection
// that holds its stream, and mark it out until its end arrives.  A history
// address asks for the records of the one key keyspec.beg names.  Any other key
// address asks for the next page of its range: the records of up to 256 keys of
// the index, from keyspec.beg up to keyspec.end, which the range excludes unless
// the two are equal and name one key.  A full page closes with the key the next
// page starts at (In_GUQueryRecMsg).
static void ReadstreamQuery(pyx2::FReadstream &readstream) {
    x2::Keyspec &keyspec = readstream.keyspec;
    pyx2::ind_readstream_req_Remove(readstream);
    readstream.fetch_req = pyx2::NextRequestId();
    (void)pyx2::ind_readstream_req_InsertMaybe(readstream);
    readstream.more = false;
    if (keyspec.hist) {
        u64 lastn = 0;
        u64 start = 0;
        u64 end = 0;
        (void)lib_x2prot::KeyHistWindowMaybe(keyspec.histrange, lastn, start, end);
        pyx2::UGQueryIndexRecMsg_FmtByteAry(pyx2::_db.msgbuf, readstream.fetch_req, readstream.stream_id, keyspec.index, 0, lastn, start, false, end, keyspec.beg);
    } else {
        algo::ByteAry bound;
        pyx2::Key_FmtAppend(bound, keyspec.beg);
        pyx2::Key_FmtAppend(bound, keyspec.end);
        pyx2::UGQueryRangeMsg_FmtByteAry(pyx2::_db.msgbuf, readstream.fetch_req, readstream.stream_id, keyspec.index, 256, false, ary_Getary(bound));
    }
    lib_x2cli::FConn *conn = lib_x2cli::StreamConn(readstream.stream_id);
    out_WriteReserve(conn ? *conn : *lib_x2cli::_db.cur_conn, pyx2::_db.msgbuf.ary_elems, pyx2::_db.msgbuf.ary_n);
    readstream.fetch_out = true;
}

// An answer MSG to the open of READ: one stream the spec names.  The stream joins
// the read with the range the spec states, resolved against the positions the
// answer gives, or with the key range of its key address.  A stream the read
// already holds is the library re-opening it after a lost connection.  The
// library carries a fetch on, and a key query the lost session took with it is
// asked again, so the records of that page may arrive twice.  A stream another read of this connector holds fails this one: the
// gateway labels records with their stream alone, so two reads of one stream on
// one session could not tell their records apart.
void pyx2::ReadOpenAnswer(pyx2::FRead &read, x2::GUOpenStreamResponseMsg &msg) {
    pyx2::FReadstream *held = pyx2::ind_readstream_Find(msg.stream_id);
    if (held && held->p_read != &read) {
        pyx2::ReadFail(read, tempstr() << "stream " << name_Getary(msg) << " is read by another Reader of this Connector; read it once, or from another process");
    } else if (held && held->keyspec.keyed && held->fetch_out) {
        ReadstreamQuery(*held);
    } else if (!held && read.state == pyx2_ReadState_opening) {
        i64 beg_seq = 0;
        i64 end_seq = 0;
        lib_x2prot::Msgrange_Resolve(read.range, i64(msg.end_seq), i64(msg.beg_seq), beg_seq, end_seq);
        if (msg.single) {
            beg_seq = i64(msg.beg_seq);
            end_seq = beg_seq + 1;
        }
        // a key read names keys, and no position for a fetch to read
        if (read.keyspec.keyed) {
            beg_seq = 0;
            end_seq = 0;
        }
        pyx2::FReadstream &readstream = pyx2::readstream_Alloc();
        readstream.stream_id = msg.stream_id;
        readstream.fetch_req = pyx2::NextRequestId();
        readstream.name = name_Getary(msg);
        readstream.beg_seq = u64(beg_seq);
        readstream.end_seq = u64(end_seq);
        readstream.open_eof = msg.end_seq;
        readstream.keyspec = read.keyspec;
        lib_x2prot::KeyAddrRange(readstream.keyspec);
        readstream.p_read = &read;
        vrfy(pyx2::readstream_XrefMaybe(readstream), algo_lib::_db.errtext);
        pyx2::ind_stream_GetOrCreate(msg.stream_id).name = name_Getary(msg);
    }
}

// Send the fetch of READSTREAM's range, from the position it reached to its end,
// under a new request id, and mark it out until its end arrives.  The library
// carries one read of a stream at a time, so a refusal fails the read.
static void ReadstreamFetch(pyx2::FReadstream &readstream) {
    x2::FetchFlags flags;
    x2::acklevel_Set(flags, readstream.p_read->acklevel);
    pyx2::ind_readstream_req_Remove(readstream);
    readstream.fetch_req = pyx2::NextRequestId();
    (void)pyx2::ind_readstream_req_InsertMaybe(readstream);
    readstream.fetch_out = lib_x2cli::Fetch(readstream.fetch_req, readstream.stream_id, readstream.beg_seq, readstream.end_seq, flags);
    if (!readstream.fetch_out) {
        pyx2::ReadFail(*readstream.p_read, "the stream carries another read");
    }
}

// Start READSTREAM: send the first query of its key address, or the fetch of its
// range, or end it at once when that range is empty.
static void ReadstreamStart(pyx2::FReadstream &readstream) {
    if (readstream.keyspec.keyed) {
        ReadstreamQuery(readstream);
    } else if (readstream.beg_seq < readstream.end_seq) {
        ReadstreamFetch(readstream);
    } else {
        pyx2::ReadstreamDone(readstream);
    }
}

// The open of READ ended, with RETCODE and TEXT when the gateway refused it: every
// stream it answered with is known, so each one starts.  An open that matched no
// stream fails.
void pyx2::ReadOpenEnd(pyx2::FRead &read, i32 retcode, algo::strptr text) {
    if (retcode != 0) {
        pyx2::ReadFail(read, text);
    } else if (read.state == pyx2_ReadState_opening && pyx2::zd_readstream_EmptyQ(read)) {
        pyx2::ReadFail(read, "no stream matches the spec");
    } else if (read.state == pyx2_ReadState_opening) {
        read.state = pyx2::ReadState(pyx2_ReadState_reading);
        ind_beg(pyx2::read_zd_readstream_curs, readstream, read) {
            ReadstreamStart(readstream);
        }ind_end;
        pyx2::ReadDoneMaybe(read);
        pyx2::Wake();
    }
}

// The fetch or key query of READSTREAM ended, with RETCODE and TEXT when the
// gateway refused it.  The gateway writes a request's records before its end, so
// every record it asked for has arrived.  A page that closed with a resume key is
// followed by the next page.  A range raised while the fetch was out
// (Reader.extend) is fetched on from there.  The request of a closed read was
// aborted, and its end means no record of it is still on the way, so the row goes.
void pyx2::ReadFetchEnd(pyx2::FReadstream &readstream, i32 retcode, algo::strptr text) {
    readstream.fetch_out = false;
    if (!readstream.p_read) {
        pyx2::readstream_Delete(readstream);
    } else if (retcode != 0) {
        pyx2::ReadstreamDone(readstream);
        pyx2::ReadFail(*readstream.p_read, text);
    } else if (readstream.more && readstream.p_read->state == pyx2_ReadState_reading) {
        ReadstreamQuery(readstream);
    } else if (readstream.beg_seq < readstream.end_seq && readstream.p_read->state == pyx2_ReadState_reading) {
        ReadstreamFetch(readstream);
    } else {
        pyx2::ReadstreamDone(readstream);
        pyx2::ReadDoneMaybe(*readstream.p_read);
        pyx2::Wake();
    }
}

// Release READ: abort each fetch or key query that has not ended, end its open so
// no lost connection opens its streams again, and delete it with what it buffered.
//
// A fetch that is aborted still delivers the records the gateway had on the way,
// and a record names its stream alone, so a new read of the stream would take
// them for its own.  So the stream of an aborted fetch stays held, by a row that
// belongs to no read and drops what arrives, until the gateway ends the fetch
// (ReadFetchEnd).  A key query's records name its request id, which no later read
// takes, so its row goes at once, and its stream is free even when the lost
// session took the query's end with it.
void pyx2::ReadRelease(pyx2::FRead &read) {
    while (pyx2::FReadstream *readstream = pyx2::zd_readstream_First(read)) {
        pyx2::zd_readstream_Remove(read, *readstream);
        bool out = !readstream->done && read.state == pyx2_ReadState_reading;
        if (out) {
            (void)lib_x2cli::FetchAbort(readstream->fetch_req, "reader closed");
        }
        if (out && !readstream->keyspec.keyed) {
            readstream->p_read = NULL;
        } else {
            pyx2::readstream_Delete(*readstream);
        }
    }
    if (!read.metric) {
        lib_x2cli::CloseOpen(read.open_req);
    }
    if (read.p_batch) {
        pyx2::batch_Delete(*read.p_batch);
    }
    if (pyx2::_db.c_msub == &read) {
        pyx2::_db.c_msub = NULL;
    }
    pyx2::read_Delete(read);
}

// -----------------------------------------------------------------------------

// Return READ wrapped in a new Python Reader, or NULL with an exception set.
static PyObject *NewReader(pyx2::FRead &read) {
    pyx2::PyReader *reader = PyObject_New(pyx2::PyReader, (PyTypeObject*)pyx2::_db.type_reader);
    if (reader) {
        reader->p_read = &read;
        reader->batch = NULL;
        reader->idx = 0;
    }
    return (PyObject*)reader;
}

// Connector.read(spec, acklevel=1): read the streams SPEC names and return a
// Reader of their records.  SPEC is name[@range], as x2read takes it: a bare name
// reads from the beginning and follows the stream, name@0..eof reads what the
// stream holds at the open and ends, name@eof.. follows new records only.  A name
// that matches several streams reads each.  SPEC may be a key address instead:
// name[key] reads the key's newest record, name[a]..[b] and name[] the newest
// record of each key in the range in key order, name:index[...] the same over a
// declared index, and name[key]@N..M the key's history.  A key read ends at its
// last key.  ACKLEVEL is the acklevel the fetch asks for, 0 for the live edge.
// The open goes out on the next slice of the main loop, so a program makes all
// its reads and then iterates them.
PyObject *pyx2::Connector_Read(PyObject *, PyObject *args, PyObject *kwds) {
    const char *spec = "";
    unsigned char acklevel = 1;
    const char *kwlist[] = {"spec", "acklevel", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "s|b", (char**)kwlist, &spec, &acklevel) && pyx2::CheckLive()) {
        tempstr name;
        tempstr rangestr;
        x2::Msgrange range;
        x2::Keyspec keyspec;
        u64 lastn = 0;
        u64 start = 0;
        u64 end = 0;
        bool addr = lib_x2prot::SplitKeyAddr(spec, name, rangestr, keyspec);
        bool ok = ch_N(rangestr) == 0 || lib_x2prot::Msgrange_ParseStr(rangestr, range);
        if (ch_N(rangestr) == 0) {
            range.beg.symbol = x2_Seqexpr_symbol_open;
            range.follow = true;
            range.end.symbol = x2_Seqexpr_symbol_inf;
        }
        if (!addr || (keyspec.keyed && ch_N(rangestr) > 0)) {
            pyx2::RaiseError(tempstr() << "bad key address " << spec << "; it takes name[key], name[key]@hist, name[a]..[b], name[] or name:index[...], with no position range");
        } else if (keyspec.hist && !lib_x2prot::KeyHistWindowMaybe(keyspec.histrange, lastn, start, end)) {
            pyx2::RaiseError(tempstr() << "bad history range " << keyspec.histrange << "; a key's history takes N, N..M, ..M, -N.. or eof-1");
        } else if (!ok) {
            pyx2::RaiseError(tempstr() << "bad range " << rangestr << "; it takes what x2read takes after @");
        } else {
            try {
                pyx2::FRead &read = pyx2::read_Alloc();
                read.open_req = pyx2::NextRequestId();
                read.range = range;
                read.keyspec = keyspec;
                read.acklevel = acklevel;
                vrfy(pyx2::read_XrefMaybe(read), algo_lib::_db.errtext);
                lib_x2cli::OpenStream(read.open_req, x2::Openmode(x2_Openmode_read), 'A', name);
                ret = NewReader(read);
            } catch (algo_lib::ErrorX &x) {
                pyx2::RaiseError(tempstr() << x);
            }
        }
    }
    return ret;
}

// Connector.subscribe_metric(regx, rate=1): subscribe to the metrics whose names
// match REGX, from every node of the gateway set, coalesced to RATE reports a
// second, and return a Reader of the definitions and updates.  Each Rec of it is
// one x2 metric message; text() shows it.  A process subscribes once.
PyObject *pyx2::Connector_SubscribeMetric(PyObject *, PyObject *args, PyObject *kwds) {
    const char *regx = "%";
    unsigned int rate = 1;
    const char *kwlist[] = {"regx", "rate", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "|sI", (char**)kwlist, &regx, &rate) && pyx2::CheckLive()) {
        if (lib_x2cli::MsubQ()) {
            pyx2::RaiseError("the process subscribed to metrics already; the subscription lasts for its life");
        } else {
            try {
                pyx2::FRead &read = pyx2::read_Alloc();
                read.open_req = pyx2::NextRequestId();
                read.metric = true;
                read.state = pyx2::ReadState(pyx2_ReadState_reading);
                vrfy(pyx2::read_XrefMaybe(read), algo_lib::_db.errtext);
                pyx2::_db.c_msub = &read;
                lib_x2cli::SubscribeMetric(read.open_req, regx, rate);
                ret = NewReader(read);
            } catch (algo_lib::ErrorX &x) {
                pyx2::RaiseError(tempstr() << x);
            }
        }
    }
    return ret;
}

// Return BATCH wrapped in a new Python Batch, which owns it from then on and
// deletes it when Python frees it; or NULL with an exception set, and BATCH
// deleted.
PyObject *pyx2::NewBatch(pyx2::FBatch &batch) {
    pyx2::PyBatch *ret = PyObject_New(pyx2::PyBatch, (PyTypeObject*)pyx2::_db.type_batch);
    if (ret) {
        ret->p_batch = &batch;
    } else {
        pyx2::batch_Delete(batch);
    }
    return (PyObject*)ret;
}

// Return true when READ holds something for Python: a batch, or its end.
static bool ReadReadyQ(pyx2::FRead &read) {
    return (read.p_batch && pyx2::off_N(*read.p_batch) > 0)
        || read.state == pyx2_ReadState_done
        || read.state == pyx2_ReadState_failed;
}

// Wait until READER's read holds a batch or has ended, or DEADLINE comes, and
// return the batch as a new Python Batch, which the read gives up; Py_None when
// the read has ended and everything it received was taken; or NULL with
// pyx2.Error (the read failed, or the connection ended) or pyx2.Timeout set.
//
// A read that has nothing while the other reads hold readbuf bytes untaken
// raises pyx2.Error naming them.  Its records come over the same connection, so
// waiting for them would let the others grow past the bound, and a program that
// never takes the others would wait while they grew.
static PyObject *TakeBatch(pyx2::PyReader &reader, algo::SchedTime deadline) {
    pyx2::FRead *read = reader.p_read;
    PyObject *ret = NULL;
    if (!read) {
        pyx2::RaiseError("the Reader is closed");
    } else {
        // only a wait the deadline allows is refused: a take with timeout 0 is how a
        // program that polls several reads drains each, and it waits for nothing
        bool full = false;
        bool wait = true;
        while (wait) {
            full = !ReadReadyQ(*read) && algo::CurrSchedTime() < deadline && pyx2::ReadFullQ();
            wait = !ReadReadyQ(*read) && !full && pyx2::WaitSlice(deadline, true);
        }
        if (PyErr_Occurred()) {
            // a signal's handler raised during the wait, and its exception is
            // the answer, whatever else the slice brought
        } else if (full) {
            pyx2::RaiseReadFull();
        } else if (read->p_batch && pyx2::off_N(*read->p_batch) > 0) {
            ret = pyx2::NewBatch(*read->p_batch);
            read->p_batch = NULL;
        } else if (read->state == pyx2_ReadState_failed) {
            pyx2::RaiseError(read->err);
        } else if (read->state == pyx2_ReadState_done) {
            ret = Py_NewRef(Py_None);
        } else {
            pyx2::RaiseTimeout("no record arrived before the timeout");
        }
    }
    return ret;
}

// Return a new Rec naming message IDX of BATCH, or NULL with an exception set.  The
// Rec names its stream through ind_stream and holds no reference to its Reader, so
// no reference cycle runs through a batch.
PyObject *pyx2::NewRec(PyObject *batch, u32 idx) {
    pyx2::PyRec *rec = PyObject_New(pyx2::PyRec, (PyTypeObject*)pyx2::_db.type_rec);
    if (rec) {
        rec->batch = Py_NewRef(batch);
        rec->idx = idx;
    }
    return (PyObject*)rec;
}

// Reader.next_batch(timeout=None): wait for the next batch of records and return
// it, or None once the read has ended and every record was taken.  Raise
// pyx2.Timeout when TIMEOUT seconds pass first; a timeout of 0 takes what has
// arrived, which is how a program that polls several reads drains each.
static PyObject *Reader_NextBatch(PyObject *self, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    PyObject *ret = NULL;
    if (PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckOwner() && pyx2::ReadDeadline(timeout, deadline)) {
        ret = TakeBatch(*(pyx2::PyReader*)self, deadline);
    }
    return ret;
}

// Reader.wait_open(timeout=None): wait until the gateway has answered the read's
// open, and return a dict that maps the name of each stream the read reads to
// the stream's eof when the open answered.  A read of name@eof.. starts there.
// Raise pyx2.Timeout when TIMEOUT seconds pass first, and pyx2.Error when the
// gateway refused the open or the Reader is closed.
static PyObject *Reader_WaitOpen(PyObject *self, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    bool ok = PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckLive() && pyx2::ReadDeadline(timeout, deadline);
    pyx2::FRead *read = ok ? ((pyx2::PyReader*)self)->p_read : NULL;
    PyObject *ret = NULL;
    if (ok && !read) {
        pyx2::RaiseError("the Reader is closed");
    } else if (read) {
        while (read->state == pyx2_ReadState_opening && pyx2::WaitSlice(deadline, true)) {
        }
        if (PyErr_Occurred()) {
            // a signal's handler raised during the wait, and its exception is
            // the answer, whatever else the slice brought
        } else if (read->state == pyx2_ReadState_failed) {
            pyx2::RaiseError(read->err);
        } else if (read->state == pyx2_ReadState_opening) {
            pyx2::RaiseTimeout("the open did not answer before the timeout");
        } else {
            ret = PyDict_New();
            ind_beg(pyx2::read_zd_readstream_curs, readstream, *read) if (ret) {
                PyObject *eof = PyLong_FromUnsignedLongLong(readstream.open_eof);
                if (!eof || PyDict_SetItemString(ret, Zeroterm(tempstr(readstream.name)), eof) < 0) {
                    Py_CLEAR(ret);
                }
                Py_XDECREF(eof);
            }ind_end;
        }
    }
    return ret;
}

// Reader.extend(end): raise the end of SELF, a range read of one stream, to END.
// The positions the raise adds are fetched at once, or once the fetch that is
// out ends.  A read that took its range waits for more instead of ending, so a
// program that paces its reading asks for each step its pace releases, and the
// gateway delivers at that pace.  A read whose open has not answered, a failed
// or closed read, a read of several streams and a key read raise pyx2.Error.
static PyObject *Reader_Extend(PyObject *self, PyObject *args) {
    unsigned long long end = 0;
    bool ok = PyArg_ParseTuple(args, "K", &end) && pyx2::CheckLive();
    pyx2::FRead *read = ok ? ((pyx2::PyReader*)self)->p_read : NULL;
    pyx2::FReadstream *readstream = read ? pyx2::zd_readstream_First(*read) : NULL;
    bool one = readstream && pyx2::zd_readstream_N(*read) == 1;
    bool open = read && (read->state == pyx2_ReadState_reading || read->state == pyx2_ReadState_done);
    PyObject *ret = NULL;
    if (ok && !read) {
        pyx2::RaiseError("the Reader is closed");
    } else if (read && !open) {
        pyx2::RaiseError(read->state == pyx2_ReadState_failed ? algo::strptr(read->err) : algo::strptr("the read's open has not answered; wait_open first"));
    } else if (read && !one) {
        pyx2::RaiseError("extend takes a read of one stream");
    } else if (read && read->keyspec.keyed) {
        pyx2::RaiseError("extend takes a range read; a key read ends at its last key");
    } else if (read && end > readstream->end_seq) {
        readstream->end_seq = end;
        if (readstream->done && !pyx2::ind_readstream_InsertMaybe(*readstream)) {
            pyx2::ReadFail(*read, tempstr() << "stream " << readstream->name << " is read by another Reader of this Connector"); // ignore:cmd_splice
        } else {
            readstream->done = false;
            read->state = pyx2::ReadState(pyx2_ReadState_reading);
            if (!readstream->fetch_out) {
                ReadstreamFetch(*readstream);
            }
        }
        ret = read->state == pyx2_ReadState_failed ? pyx2::RaiseError(read->err) : Py_NewRef(Py_None);
    } else if (read) {
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Reader.__next__: the next record, waiting for it as long as it takes, or the end
// of the iteration when the read has ended.
static PyObject *Reader_Next(PyObject *self) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyObject *ret = NULL;
    if (pyx2::CheckOwner()) {
        if (reader.batch && reader.idx >= pyx2::off_N(*((pyx2::PyBatch*)reader.batch)->p_batch)) {
            Py_CLEAR(reader.batch);
        }
        if (!reader.batch) {
            PyObject *batch = TakeBatch(reader, algo::SchedTime(u64(INT64_MAX)));
            if (batch == Py_None) {
                // NULL with no exception set ends the iteration
                Py_DECREF(batch);
            } else if (batch) {
                reader.batch = batch;
                reader.idx = 0;
            }
        }
        if (reader.batch) {
            ret = pyx2::NewRec(reader.batch, reader.idx);
            reader.idx++;
        }
    }
    return ret;
}

// Reader.close(): stop reading.  Each fetch still running is aborted, and the
// records not yet taken are dropped.
static PyObject *Reader_Close(PyObject *self, PyObject *) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyObject *ret = NULL;
    if (pyx2::CheckOwner()) {
        if (reader.p_read) {
            pyx2::ReadRelease(*reader.p_read);
            reader.p_read = NULL;
        }
        Py_CLEAR(reader.batch);
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Reader.streams: the names of the streams the read reads.
static PyObject *Reader_GetStreams(PyObject *self, void *) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyObject *ret = PyList_New(0);
    if (ret && reader.p_read) {
        ind_beg(pyx2::read_zd_readstream_curs, readstream, *reader.p_read) {
            PyObject *name = PyUnicode_FromStringAndSize(readstream.name.ch_elems, readstream.name.ch_n);
            if (name) {
                (void)PyList_Append(ret, name);
                Py_DECREF(name);
            }
        }ind_end;
    }
    return ret;
}

// Reader.done: True once the read has ended and every record was taken.
static PyObject *Reader_GetDone(PyObject *self, void *) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    pyx2::FRead *read = reader.p_read;
    bool done = !read || (read->state == pyx2_ReadState_done && !(read->p_batch && pyx2::off_N(*read->p_batch) > 0));
    return PyBool_FromLong(done && !reader.batch);
}

// Free a Reader.  Its read is released when the thread that owns the connector
// frees it; any other thread may not touch the database, and leaves the read in
// place.
static void Reader_Dealloc(PyObject *self) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyTypeObject *type = Py_TYPE(self);
    if (reader.p_read && u64(PyThread_get_thread_ident()) == pyx2::_db.owner && !pyx2::_db.ended) {
        pyx2::ReadRelease(*reader.p_read);
    }
    Py_CLEAR(reader.batch);
    ((freefunc)PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

// Return the Python type spec of Reader.
PyType_Spec *pyx2::GetReaderSpec() {
    static PyMethodDef method[] = {
        {"next_batch", Reader_NextBatch, METH_VARARGS, "next_batch(timeout=None) -> Batch or None: the next batch of records; None at the end"},
        {"wait_open", Reader_WaitOpen, METH_VARARGS, "wait_open(timeout=None) -> dict: wait for the open; each stream's eof then"},
        {"extend", Reader_Extend, METH_VARARGS, "extend(end): raise the end of a range read of one stream, and fetch up to it"},
        {"close", Reader_Close, METH_NOARGS, "close(): stop reading"},
        {NULL, NULL, 0, NULL}
    };
    static PyGetSetDef getset[] = {
        {"streams", Reader_GetStreams, NULL, "names of the streams the read reads", NULL},
        {"done", Reader_GetDone, NULL, "True once every record was taken and the read has ended", NULL},
        {NULL, NULL, NULL, NULL, NULL}
    };
    static PyType_Slot slot[] = {
        {Py_tp_dealloc, (void*)Reader_Dealloc},
        {Py_tp_iter, (void*)PyObject_SelfIter},
        {Py_tp_iternext, (void*)Reader_Next},
        {Py_tp_methods, method},
        {Py_tp_getset, getset},
        {Py_tp_doc, (void*)"The records of a read; iterate it, or take whole batches with next_batch"},
        {0, NULL}
    };
    static PyType_Spec spec = {"pyx2.Reader", sizeof(pyx2::PyReader), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION, slot};
    return &spec;
}

// -----------------------------------------------------------------------------

// Return the entry at index IDX of BATCH.
static pyx2::Entry &GetEntry(pyx2::FBatch &batch, u32 idx) {
    return *(pyx2::Entry*)(batch.buf.ary_elems + pyx2::off_qFind(batch, idx));
}

// Return the message the entry ENTRY describes, which follows it.
static ams::MsgHeader &GetEntryMsg(pyx2::Entry &entry) {
    return *(ams::MsgHeader*)((u8*)&entry + sizeof(pyx2::Entry));
}

// Return the body MSG carries for a program, as Python bytes: the data of a raw,
// a text or a JSON message, looking through a keyed or a headers wrapper, and the
// whole message for any other.
static PyObject *GetData(ams::MsgHeader &msg) {
    ams::MsgHeader *body = &msg;
    while (ams::MsgHeader *inner = lib_x2cli::UnwrapMsg(*body)) {
        body = inner;
    }
    x2::RawMsg *raw = x2::RawMsg_Castdown(*body);
    x2::TextMsg *text = raw ? NULL : x2::TextMsg_Castdown(*body);
    x2::JsonMsg *json = raw || text ? NULL : x2::JsonMsg_Castdown(*body);
    algo::aryptr<char> data(raw ? algo::memptr_ToStrptr(data_Getary(*raw))
                            : text ? data_Getary(*text)
                            : json ? data_Getary(*json)
                            : algo::aryptr<char>((char*)&msg, msg.length));
    return PyBytes_FromStringAndSize(data.elems, data.n_elems);
}

// Batch.__len__: the number of records in the batch.
static Py_ssize_t Batch_Len(PyObject *self) {
    return pyx2::off_N(*((pyx2::PyBatch*)self)->p_batch);
}

// Batch.__getitem__: a Rec naming record IDX of the batch.
static PyObject *Batch_Item(PyObject *self, Py_ssize_t idx) {
    PyObject *ret = NULL;
    if (idx < 0 || idx >= Batch_Len(self)) {
        PyErr_SetString(PyExc_IndexError, "batch index out of range");
    } else {
        ret = pyx2::NewRec(self, u32(idx));
    }
    return ret;
}

// Batch.data(): the payload of every record of the batch, as a list of bytes, made
// in one pass with no Rec.
static PyObject *Batch_Data(PyObject *self, PyObject *) {
    pyx2::FBatch &batch = *((pyx2::PyBatch*)self)->p_batch;
    i32 n = pyx2::off_N(batch);
    PyObject *ret = PyList_New(n);
    for (i32 i = 0; ret && i < n; i++) {
        PyObject *data = GetData(GetEntryMsg(GetEntry(batch, u32(i))));
        if (data) {
            (void)PyList_SetItem(ret, i, data);
        } else {
            Py_CLEAR(ret);
        }
    }
    return ret;
}

// Batch.nbytes: the bytes the batch holds, entries and messages.
static PyObject *Batch_GetNbytes(PyObject *self, void *) {
    return PyLong_FromLongLong(ary_N(((pyx2::PyBatch*)self)->p_batch->buf));
}

// Free a Batch and the records it holds.  A thread other than the connector's
// owner may not touch the database, and leaves the records in place.
static void Batch_Dealloc(PyObject *self) {
    pyx2::PyBatch &batch = *(pyx2::PyBatch*)self;
    PyTypeObject *type = Py_TYPE(self);
    if (batch.p_batch && u64(PyThread_get_thread_ident()) == pyx2::_db.owner) {
        pyx2::batch_Delete(*batch.p_batch);
    }
    ((freefunc)PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

// Return the Python type spec of Batch.
PyType_Spec *pyx2::GetBatchSpec() {
    static PyMethodDef method[] = {
        {"data", Batch_Data, METH_NOARGS, "data() -> list of bytes: the payload of every record"},
        {NULL, NULL, 0, NULL}
    };
    static PyGetSetDef getset[] = {
        {"nbytes", Batch_GetNbytes, NULL, "bytes the batch holds", NULL},
        {NULL, NULL, NULL, NULL, NULL}
    };
    static PyType_Slot slot[] = {
        {Py_tp_dealloc, (void*)Batch_Dealloc},
        {Py_sq_length, (void*)Batch_Len},
        {Py_sq_item, (void*)Batch_Item},
        {Py_tp_methods, method},
        {Py_tp_getset, getset},
        {Py_tp_doc, (void*)"Records a read received together; a sequence of Rec"},
        {0, NULL}
    };
    static PyType_Spec spec = {"pyx2.Batch", sizeof(pyx2::PyBatch), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION, slot};
    return &spec;
}

// -----------------------------------------------------------------------------

// Return the entry the record SELF names.
static pyx2::Entry &GetRecEntry(PyObject *self) {
    pyx2::PyRec &rec = *(pyx2::PyRec*)self;
    return GetEntry(*((pyx2::PyBatch*)rec.batch)->p_batch, rec.idx);
}

// Rec.seq: the record's position on its stream.
static PyObject *Rec_GetSeq(PyObject *self, void *) {
    return PyLong_FromUnsignedLongLong(GetRecEntry(self).seq);
}

// Rec.part_seq: the record's position in its partition.
static PyObject *Rec_GetPartSeq(PyObject *self, void *) {
    return PyLong_FromUnsignedLongLong(GetRecEntry(self).part_seq);
}

// Rec.seq_time: when the cluster sequenced the record, in nanoseconds since the
// epoch.
static PyObject *Rec_GetSeqTime(PyObject *self, void *) {
    return PyLong_FromLongLong(GetRecEntry(self).seq_time.value);
}

// Rec.event_time: the time the producer stamped on the record, in nanoseconds
// since the epoch.
static PyObject *Rec_GetEventTime(PyObject *self, void *) {
    return PyLong_FromLongLong(GetRecEntry(self).event_time.value);
}

// Rec.stream_id: the id of the record's stream.
static PyObject *Rec_GetStreamId(PyObject *self, void *) {
    return PyLong_FromUnsignedLongLong(GetRecEntry(self).stream_id.value);
}

// Rec.stream: the name of the record's stream, or None for a message of the
// metric subscription, which belongs to no stream.
static PyObject *Rec_GetStream(PyObject *self, void *) {
    pyx2::FStream *stream = pyx2::ind_stream_Find(GetRecEntry(self).stream_id);
    return stream
        ? PyUnicode_FromStringAndSize(stream->name.ch_elems, stream->name.ch_n)
        : Py_NewRef(Py_None);
}

// Rec.type: the x2 message type of the record's message.
static PyObject *Rec_GetType(PyObject *self, void *) {
    return PyLong_FromUnsignedLong(GetEntryMsg(GetRecEntry(self)).type);
}

// Rec.nmsg: the messages of the record that carried this message.  They share
// its header, the x2.Txnmsg that a reader counts toward the bytes it moved.
static PyObject *Rec_GetNmsg(PyObject *self, void *) {
    return PyLong_FromUnsignedLong(GetRecEntry(self).nmsg);
}

// Rec.msg: the record's message, framed, as bytes; the codecs of py/gen read it.
static PyObject *Rec_GetMsg(PyObject *self, void *) {
    ams::MsgHeader &msg = GetEntryMsg(GetRecEntry(self));
    return PyBytes_FromStringAndSize((char*)&msg, msg.length);
}

// Rec.data: the body of the record's message, as bytes: what a writer published
// with publish, publish_json or publish_keyed, and the whole message for any other
// kind.
static PyObject *Rec_GetData(PyObject *self, void *) {
    return GetData(GetEntryMsg(GetRecEntry(self)));
}

// Rec.text(): the record's message as x2read prints it.
static PyObject *Rec_Text(PyObject *self, PyObject *) {
    algo::MsgFmt fmt;
    fmt.pretty = true;
    fmt.strip = INT_MAX;
    fmt.showlen = true;
    cstring out;
    lib_ams::PrintMsg(fmt, GetEntryMsg(GetRecEntry(self)), out);
    return PyUnicode_DecodeUTF8(out.ch_elems, out.ch_n, "replace");
}

// Rec.field(path): the field at PATH of the record's message -- an x2 message, a
// keyed record, a JSON or an Avro payload -- as a Python value, or None when the
// message has no such field (lib_x2cli::FieldGet).
static PyObject *Rec_Field(PyObject *self, PyObject *arg) {
    Py_ssize_t len = 0;
    const char *path = PyUnicode_AsUTF8AndSize(arg, &len);
    PyObject *ret = NULL;
    if (path) {
        lib_x2cli::Fieldval val = lib_x2cli::FieldGet(GetEntryMsg(GetRecEntry(self)), algo::strptr(path, i32(len)));
        if (val.absent != lib_x2cli_Absent_none) {
            ret = Py_NewRef(Py_None);
        } else if (val.kind == lib_x2cli_Fieldkind_bool) {
            ret = PyBool_FromLong(val.i != 0);
        } else if (val.kind == lib_x2cli_Fieldkind_int) {
            ret = PyLong_FromLongLong(val.i);
        } else if (val.kind == lib_x2cli_Fieldkind_float) {
            ret = PyFloat_FromDouble(val.d);
        } else {
            ret = PyUnicode_DecodeUTF8(val.str.ch_elems, val.str.ch_n, "replace");
        }
    }
    return ret;
}

// Rec.__repr__: the record's stream, position and message type.
static PyObject *Rec_Repr(PyObject *self) {
    pyx2::Entry &entry = GetRecEntry(self);
    pyx2::FStream *stream = pyx2::ind_stream_Find(entry.stream_id);
    tempstr out;
    out << "pyx2.Rec(stream=" << (stream ? algo::strptr(stream->name) : algo::strptr("-"))
        << ", seq=" << entry.seq << ", type=" << GetEntryMsg(entry).type << ")";
    return PyUnicode_FromStringAndSize(out.ch_elems, out.ch_n);
}

// Free a Rec, and its hold on its batch.
static void Rec_Dealloc(PyObject *self) {
    PyTypeObject *type = Py_TYPE(self);
    Py_CLEAR(((pyx2::PyRec*)self)->batch);
    ((freefunc)PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

// Return the Python type spec of Rec.
PyType_Spec *pyx2::GetRecSpec() {
    static PyMethodDef method[] = {
        {"text", Rec_Text, METH_NOARGS, "text() -> str: the message as x2read prints it"},
        {"field", Rec_Field, METH_O, "field(path) -> value or None: the field at PATH of the message"},
        {NULL, NULL, 0, NULL}
    };
    static PyGetSetDef getset[] = {
        {"seq", Rec_GetSeq, NULL, "position on the stream", NULL},
        {"part_seq", Rec_GetPartSeq, NULL, "position in the partition", NULL},
        {"seq_time", Rec_GetSeqTime, NULL, "sequencing time, ns since the epoch", NULL},
        {"event_time", Rec_GetEventTime, NULL, "producer event time, ns since the epoch", NULL},
        {"stream_id", Rec_GetStreamId, NULL, "stream id", NULL},
        {"stream", Rec_GetStream, NULL, "stream name", NULL},
        {"type", Rec_GetType, NULL, "x2 message type", NULL},
        {"nmsg", Rec_GetNmsg, NULL, "messages of the record that carried this one", NULL},
        {"msg", Rec_GetMsg, NULL, "the framed message, as bytes", NULL},
        {"data", Rec_GetData, NULL, "the payload, as bytes", NULL},
        {NULL, NULL, NULL, NULL, NULL}
    };
    static PyType_Slot slot[] = {
        {Py_tp_dealloc, (void*)Rec_Dealloc},
        {Py_tp_repr, (void*)Rec_Repr},
        {Py_tp_methods, method},
        {Py_tp_getset, getset},
        {Py_tp_doc, (void*)"One record of a read"},
        {0, NULL}
    };
    static PyType_Spec spec = {"pyx2.Rec", sizeof(pyx2::PyRec), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION, slot};
    return &spec;
}
