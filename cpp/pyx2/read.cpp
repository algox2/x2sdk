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
// stream's index in place of the fetch, as lib_x2cli::ReadOpen describes.
// Each message a read receives is copied once, into the read's current batch: an
// Entry saying where the message sits, followed by the message.  Python takes the
// batch whole (Reader.next_batch, or the iterator, which takes one when the last
// is used up), and the read starts a new one.  A Rec is an index into a batch, so
// making one copies nothing, and a program that wants every payload of a batch at
// once asks the batch (Batch.data) and makes no Rec at all.

#include "include/algo.h"
#include "include/pyx2.h"

// -----------------------------------------------------------------------------

// Return READ wrapped in a new Python Reader, or NULL with an exception set.
static PyObject *NewReader(lib_x2cli::FRead &read) {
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
// declared index, name[key]@N..M or @<time>..<time> the key's history, and
// name[key]@.. a follow of the key, which never ends (lib_x2cli::ReadOpen).  Any
// other key read ends at its last answer.  ACKLEVEL is the acklevel the fetch asks for, 0 for the live edge.
// The open goes out on the next slice of the main loop, so a program makes all
// its reads and then iterates them.
PyObject *pyx2::Connector_Read(PyObject *, PyObject *args, PyObject *kwds) {
    const char *spec = "";
    unsigned char acklevel = 1;
    const char *kwlist[] = {"spec", "acklevel", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "s|b", (char**)kwlist, &spec, &acklevel) && pyx2::CheckLive()) {
        try {
            ret = NewReader(lib_x2cli::ReadOpen(spec, acklevel));
        } catch (algo_lib::ErrorX &x) {
            pyx2::RaiseError(tempstr() << x);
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
        try {
            ret = NewReader(lib_x2cli::MetricOpen(regx, rate));
        } catch (algo_lib::ErrorX &x) {
            pyx2::RaiseError(tempstr() << x);
        }
    }
    return ret;
}

// Return BATCH wrapped in a new Python Batch, which owns it from then on and
// deletes it when Python frees it; or NULL with an exception set, and BATCH
// deleted.
PyObject *pyx2::NewBatch(lib_x2cli::FBatch &batch) {
    pyx2::PyBatch *ret = PyObject_New(pyx2::PyBatch, (PyTypeObject*)pyx2::_db.type_batch);
    if (ret) {
        ret->p_batch = &batch;
    } else {
        lib_x2cli::batch_Delete(batch);
    }
    return (PyObject*)ret;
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
    lib_x2cli::FRead *read = reader.p_read;
    PyObject *ret = NULL;
    if (!read) {
        pyx2::RaiseError("the Reader is closed");
    } else {
        // only a wait the deadline allows is refused: a take with timeout 0 is how a
        // program that polls several reads drains each, and it waits for nothing
        bool full = false;
        bool wait = true;
        while (wait) {
            full = !lib_x2cli::ReadReadyQ(*read) && algo::CurrSchedTime() < deadline && lib_x2cli::ReadFullQ();
            wait = !lib_x2cli::ReadReadyQ(*read) && !full && pyx2::WaitSlice(deadline, true);
        }
        if (PyErr_Occurred()) {
            // a signal's handler raised during the wait, and its exception is
            // the answer, whatever else the slice brought
        } else if (full) {
            pyx2::RaiseReadFull();
        } else if (lib_x2cli::FBatch *batch = lib_x2cli::ReadTake(*read)) {
            ret = pyx2::NewBatch(*batch);
        } else if (read->state == lib_x2cli_ReadStage_failed) {
            pyx2::RaiseError(read->err);
        } else if (read->state == lib_x2cli_ReadStage_done) {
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
    lib_x2cli::FRead *read = ok ? ((pyx2::PyReader*)self)->p_read : NULL;
    PyObject *ret = NULL;
    if (ok && !read) {
        pyx2::RaiseError("the Reader is closed");
    } else if (read) {
        while (read->state == lib_x2cli_ReadStage_opening && pyx2::WaitSlice(deadline, true)) {
        }
        if (PyErr_Occurred()) {
            // a signal's handler raised during the wait, and its exception is
            // the answer, whatever else the slice brought
        } else if (read->state == lib_x2cli_ReadStage_failed) {
            pyx2::RaiseError(read->err);
        } else if (read->state == lib_x2cli_ReadStage_opening) {
            pyx2::RaiseTimeout("the open did not answer before the timeout");
        } else {
            ret = PyDict_New();
            ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, *read) if (ret) {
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
    lib_x2cli::FRead *read = ok ? ((pyx2::PyReader*)self)->p_read : NULL;
    PyObject *ret = NULL;
    if (ok && !read) {
        pyx2::RaiseError("the Reader is closed");
    } else if (read) {
        tempstr err(lib_x2cli::ReadExtend(*read, end));
        ret = ch_N(err) > 0 ? pyx2::RaiseError(err) : Py_NewRef(Py_None);
    }
    return ret;
}

// Reader.__next__: the next record, waiting for it as long as it takes, or the end
// of the iteration when the read has ended.
static PyObject *Reader_Next(PyObject *self) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyObject *ret = NULL;
    if (pyx2::CheckOwner()) {
        if (reader.batch && reader.idx >= lib_x2cli::off_N(*((pyx2::PyBatch*)reader.batch)->p_batch)) {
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
            lib_x2cli::ReadRelease(*reader.p_read);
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
        ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, *reader.p_read) {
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
    lib_x2cli::FRead *read = reader.p_read;
    bool done = !read || (read->state == lib_x2cli_ReadStage_done && !(read->p_batch && lib_x2cli::off_N(*read->p_batch) > 0));
    return PyBool_FromLong(done && !reader.batch);
}

// Free a Reader.  Its read is released when the thread that owns the connector
// frees it (lib_x2cli::ReadDrop, which waits for a checkpoint callback that runs to
// return); any other thread may not touch the database, and leaves the read in
// place.
static void Reader_Dealloc(PyObject *self) {
    pyx2::PyReader &reader = *(pyx2::PyReader*)self;
    PyTypeObject *type = Py_TYPE(self);
    if (reader.p_read && u64(PyThread_get_thread_ident()) == pyx2::_db.owner && !lib_x2cli::_db.ended) {
        lib_x2cli::ReadDrop(*reader.p_read);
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

// Return the body MSG carries for a program, as Python bytes: the data of a raw,
// a text or a JSON message, looking through a keyed or a headers wrapper, and the
// whole message for any other.
static PyObject *GetData(ams::MsgHeader &msg) {
    algo::strptr data = lib_x2cli::GetMsgData(msg);
    return PyBytes_FromStringAndSize(data.elems, data.n_elems);
}

// Batch.__len__: the number of records in the batch.
static Py_ssize_t Batch_Len(PyObject *self) {
    return lib_x2cli::off_N(*((pyx2::PyBatch*)self)->p_batch);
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
    lib_x2cli::FBatch &batch = *((pyx2::PyBatch*)self)->p_batch;
    i32 n = lib_x2cli::off_N(batch);
    PyObject *ret = PyList_New(n);
    for (i32 i = 0; ret && i < n; i++) {
        PyObject *data = GetData(lib_x2cli::GetEntryMsg(lib_x2cli::GetEntry(batch, u32(i))));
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
        lib_x2cli::batch_Delete(*batch.p_batch);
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
static lib_x2cli::Entry &GetRecEntry(PyObject *self) {
    pyx2::PyRec &rec = *(pyx2::PyRec*)self;
    return lib_x2cli::GetEntry(*((pyx2::PyBatch*)rec.batch)->p_batch, rec.idx);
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

// Rec.event_time: the message's event time, its x2.EventTimeMsg's, else the
// record's publish time, in nanoseconds since the epoch.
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
    lib_x2cli::FStream *stream = lib_x2cli::ind_stream_Find(GetRecEntry(self).stream_id);
    return stream
        ? PyUnicode_FromStringAndSize(stream->name.ch_elems, stream->name.ch_n)
        : Py_NewRef(Py_None);
}

// Rec.type: the x2 message type of the record's message.
static PyObject *Rec_GetType(PyObject *self, void *) {
    return PyLong_FromUnsignedLong(lib_x2cli::GetEntryMsg(GetRecEntry(self)).type);
}

// Rec.nmsg: the messages of the record that carried this message.  They share
// its header, the x2.Txnmsg that a reader counts toward the bytes it moved.
static PyObject *Rec_GetNmsg(PyObject *self, void *) {
    return PyLong_FromUnsignedLong(GetRecEntry(self).nmsg);
}

// Rec.msg: the record's message, framed, as bytes; the codecs of py/gen read it.
static PyObject *Rec_GetMsg(PyObject *self, void *) {
    ams::MsgHeader &msg = lib_x2cli::GetEntryMsg(GetRecEntry(self));
    return PyBytes_FromStringAndSize((char*)&msg, msg.length);
}

// Rec.data: the body of the record's message, as bytes: what a writer published
// with publish, publish_json or publish_keyed, and the whole message for any other
// kind.
static PyObject *Rec_GetData(PyObject *self, void *) {
    return GetData(lib_x2cli::GetEntryMsg(GetRecEntry(self)));
}

// Rec.text(): the record's message as x2read prints it.
static PyObject *Rec_Text(PyObject *self, PyObject *) {
    algo::MsgFmt fmt;
    fmt.pretty = true;
    fmt.strip = INT_MAX;
    fmt.showlen = true;
    cstring out;
    lib_ams::PrintMsg(fmt, lib_x2cli::GetEntryMsg(GetRecEntry(self)), out);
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
        lib_x2cli::Fieldval val = lib_x2cli::FieldGet(lib_x2cli::GetEntryMsg(GetRecEntry(self)), algo::strptr(path, i32(len)));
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
    lib_x2cli::Entry &entry = GetRecEntry(self);
    lib_x2cli::FStream *stream = lib_x2cli::ind_stream_Find(entry.stream_id);
    tempstr out;
    out << "pyx2.Rec(stream=" << (stream ? algo::strptr(stream->name) : algo::strptr("-"))
        << ", seq=" << entry.seq << ", type=" << lib_x2cli::GetEntryMsg(entry).type << ")";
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
        {"event_time", Rec_GetEventTime, NULL, "event time: the message's x2.EventTimeMsg's, else the publish time, ns since the epoch", NULL},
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
