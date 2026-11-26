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
// Source: cpp/pyx2/write.cpp
//
// A writer, and the Python type Writer that publishes through it.
// A writer is one open of a stream for writing.  Its answer names the write handle
// and the position the next publish takes, and lib_x2cli opens the stream again on
// another gateway or after a lost connection, answering with a new handle.  A
// publish is formatted straight into the connection's out-buffer
// (lib_x2cli::PublishSeqmsg), so it costs a copy and no system call; the main loop
// sends the buffer.  A publish waits in three cases, each ended by an event the
// loop sees: the stream is not open on a logged-in session yet (the open's answer
// ends it); the gateway's pubcredit for the partition is spent (its grant ends it);
// and the out-buffers hold more than a megabyte (the outflow that drains them ends
// it).  The last bounds what a fast producer holds in memory.
// The record formats a publish takes (FmtRaw, FmtJson, FmtKeyed, and a framed
// message that ReadMsg checks in place) are the ones a checkpoint reader emits,
// too (cpp/pyx2/ckpt.cpp).

#include "include/algo.h"
#include "include/pyx2.h"
#include "include/lib_prot.h"

// -----------------------------------------------------------------------------

// Connector.write(path, mode='lane', ack=False): open PATH for publishing and
// return its Writer.  MODE is 'lane', where many writers publish and the
// partition appender merges them, or 'append', where this writer numbers its
// records and the gateway drops a repeat, so a producer that publishes a record
// twice stores it once.  ACK sends each publish as a UGPubMsg, which the gateway
// answers with a GUAckMsg once the appender has placed it, and the Writer counts
// the answers (nack, npending, nlost).  An acked publish carries no position, so
// ACK takes the lane mode alone.  The open goes out at once; the first publish
// waits for its answer.
PyObject *pyx2::Connector_Write(PyObject *, PyObject *args, PyObject *kwds) {
    const char *path = "";
    const char *mode = "lane";
    int ack = 0;
    const char *kwlist[] = {"path", "mode", "ack", NULL};
    PyObject *ret = NULL;
    if (PyArg_ParseTupleAndKeywords(args, kwds, "s|sp", (char**)kwlist, &path, &mode, &ack) && pyx2::CheckLive()) {
        try {
            lib_x2cli::FWrite &write = lib_x2cli::WriteOpen(path, mode, ack != 0);
            pyx2::PyWriter *writer = PyObject_New(pyx2::PyWriter, (PyTypeObject*)pyx2::_db.type_writer);
            if (writer) {
                writer->p_write = &write;
            } else {
                lib_x2cli::WriteRelease(write);
            }
            ret = (PyObject*)writer;
        } catch (algo_lib::ErrorX &x) {
            pyx2::RaiseError(tempstr() << x);
        }
    }
    return ret;
}

// Return the writer of the Python Writer SELF, or NULL with pyx2.Error raised when
// the Writer is closed.
static lib_x2cli::FWrite *GetWrite(PyObject *self) {
    lib_x2cli::FWrite *ret = ((pyx2::PyWriter*)self)->p_write;
    if (!ret) {
        pyx2::RaiseError("the Writer is closed");
    }
    return ret;
}

// Return the connection to publish WRITE on, waiting until DEADLINE for the stream
// to be open on a logged-in session, or NULL with an exception set: the writer
// failed, the connection ended, or the deadline passed.
static lib_x2cli::FConn *WriteConn(lib_x2cli::FWrite &write, algo::SchedTime deadline) {
    lib_x2cli::FConn *ret = NULL;
    bool wait = true;
    while (wait) {
        ret = lib_x2cli::WriteConn(write);
        wait = !ret && write.state != lib_x2cli_WriteStage_failed && pyx2::WaitSlice(deadline, true);
    }
    if (PyErr_Occurred()) {
        // a signal's handler raised during the wait, and its exception is the
        // answer, whatever else the slice brought
        ret = NULL;
    } else if (write.state == lib_x2cli_WriteStage_failed) {
        ret = NULL;
        pyx2::RaiseError(write.err);
    } else if (!ret) {
        pyx2::RaiseTimeout("the stream did not open before the timeout");
    }
    return ret;
}

// Publish MSG on WRITE as its next record, and return true, or false with an
// exception set.  The publish waits for the stream to be open, then for the
// gateway's pubcredit on the partition to admit it.  It goes out as a Seqmsg at
// the writer's next position, or on an acked writer as a UGPubMsg, which owes an
// answer (npending).  Once the publish's connection holds more than 64 kilobytes,
// one pass of the main loop sends it; once any connection holds the high-water
// mark (OutRoomQ), the publish waits for it to drain.  The writer counts the seconds each wait took (wait_credit, wait_out).
bool pyx2::Publish(lib_x2cli::FWrite &write, ams::MsgHeader &msg) {
    algo::SchedTime forever(u64(INT64_MAX));
    lib_x2cli::FConn *conn = WriteConn(write, forever);
    i64 nbyte = lib_x2cli::PublishBytes(write, msg);
    algo::SchedTime credit_beg = algo::CurrSchedTime();
    bool credit_wait = false;
    while (conn && !lib_x2cli::PubRoomQ(*conn, write.next_id.stream_id, nbyte)) {
        credit_wait = true;
        lib_x2cli::PubStall(*conn, write.next_id.stream_id);
        conn = pyx2::WaitSlice(forever, true) ? WriteConn(write, forever) : NULL;
    }
    if (credit_wait) {
        write.wait_credit += algo::ElapsedSecs(credit_beg, algo::CurrSchedTime());
    }
    bool ret = conn != NULL;
    if (ret) {
        lib_x2cli::PublishOut(write, *conn, msg);
    }
    if (ret) {
        if (lib_x2cli::out_N(*conn) >= (1 << 16)) {
            ret = pyx2::PassOnce(false) || !PyErr_Occurred();
        }
        algo::SchedTime out_beg = algo::CurrSchedTime();
        bool out_wait = false;
        while (ret && !lib_x2cli::OutRoomQ()) {
            out_wait = true;
            ret = pyx2::WaitSlice(forever, false);
        }
        if (out_wait) {
            write.wait_out += algo::ElapsedSecs(out_beg, algo::CurrSchedTime());
        }
    }
    return ret;
}

// Read the bytes of ARG, bytes-like or str, into OUT, and return a new reference
// to the object that holds them, which the caller releases once it is done with
// OUT; or NULL with TypeError raised when ARG is neither.  A str gives its UTF-8
// form, and bytes its own bytes.  Any other object that exports a buffer is copied
// into a bytes object first: the stable ABI this module builds against has no
// buffer view before CPython 3.11, and a copy also keeps a bytearray from being
// resized while OUT points into it.  The memoryview made on the way is what
// refuses an object with no buffer, such as a list of ints, which bytes() would
// otherwise accept.
PyObject *pyx2::ReadBytes(PyObject *arg, algo::strptr &out) {
    Py_ssize_t len = 0;
    const char *data = NULL;
    PyObject *ret = NULL;
    if (PyUnicode_Check(arg)) {
        data = PyUnicode_AsUTF8AndSize(arg, &len);
        ret = data ? Py_NewRef(arg) : NULL;
    } else if (PyBytes_Check(arg)) {
        ret = Py_NewRef(arg);
    } else {
        PyObject *view = PyMemoryView_FromObject(arg);
        ret = view ? PyBytes_FromObject(view) : NULL;
        Py_XDECREF(view);
    }
    if (ret && !data) {
        data = PyBytes_AsString(ret);
        len = PyBytes_Size(ret);
    }
    out = algo::strptr(data, i32(len));
    return ret;
}

// Format DATA, bytes or str, in BUF as a raw message, which a reader gets back as
// Rec.data, and return the message.  Return NULL with an exception raised when
// DATA is neither, or too large for one frame.
ams::MsgHeader *pyx2::FmtRaw(algo::ByteAry &buf, PyObject *data) {
    algo::strptr bytes;
    PyObject *hold = pyx2::ReadBytes(data, bytes);
    ams::MsgHeader *raw = hold ? lib_x2cli::FmtRaw(buf, bytes) : NULL;
    if (hold && !raw) {
        pyx2::RaiseError("the record is too large for one frame");
    }
    Py_XDECREF(hold);
    return raw;
}

// Format TEXT, one JSON value as bytes or str, in BUF as an x2 JSON message, whose
// members Rec.field reads by path, and return the message.  Return NULL with an
// exception raised when TEXT is neither, or too large for one frame.
ams::MsgHeader *pyx2::FmtJson(algo::ByteAry &buf, PyObject *text) {
    algo::strptr bytes;
    PyObject *hold = pyx2::ReadBytes(text, bytes);
    ams::MsgHeader *json = hold ? lib_x2cli::FmtJson(buf, bytes) : NULL;
    if (hold && !json) {
        pyx2::RaiseError("the record is too large for one frame");
    }
    Py_XDECREF(hold);
    return json;
}

// Format VALUE, bytes or str, under KEY in BUF as an x2 keyed record, as x2write
// -payload:keyval writes it, and return the record.  The record sets the key
// whether or not it exists; a VALUE of None makes the record that deletes the key.
// A keyed index over the stream serves the record by its key, and
// Rec.field('@key') reads the key back.  Return NULL with an exception raised when
// KEY or VALUE is neither bytes nor str, or the record is too large for one frame.
ams::MsgHeader *pyx2::FmtKeyed(algo::ByteAry &buf, PyObject *key, PyObject *value) {
    algo::strptr key_bytes;
    algo::strptr value_bytes;
    bool del = value == Py_None;
    PyObject *key_hold = pyx2::ReadBytes(key, key_bytes);
    PyObject *value_hold = key_hold && !del ? pyx2::ReadBytes(value, value_bytes) : NULL;
    ams::MsgHeader *ret = NULL;
    if (key_hold && del) {
        ret = lib_x2cli::FmtKeyedDel(buf, key_bytes);
    } else if (value_hold) {
        ret = lib_x2cli::FmtKeyed(buf, key_bytes, value_bytes);
    }
    if ((value_hold || (key_hold && del)) && !ret) {
        pyx2::RaiseError("the record is too large for one frame");
    }
    Py_XDECREF(key_hold);
    Py_XDECREF(value_hold);
    return ret;
}

// Read MSG, the bytes of one framed x2 message such as a py/gen codec encodes, and
// set OUT to the message's bytes where they lie, so a publish copies them once,
// into the out-buffer.  Return a reference that keeps the bytes alive, which the
// caller releases after its last use of OUT.  Return NULL with an exception raised,
// and OUT empty, when MSG is not bytes-like, or when its header's length is not its size.
PyObject *pyx2::ReadMsg(PyObject *msg, algo::strptr &out) {
    algo::strptr bytes;
    PyObject *ret = pyx2::ReadBytes(msg, bytes);
    out = algo::strptr();
    if (ret && !lib_x2cli::MsgFrameQ(bytes)) {
        pyx2::RaiseError("the message is not one whole framed message, whose header length is its size");
        Py_DECREF(ret);
        ret = NULL;
    } else if (ret) {
        out = bytes;
    }
    return ret;
}

// Publish MSG on WRITE and return None, or return NULL with the exception raised
// when MSG is NULL, as a failed read or format leaves it, or when the publish fails.
static PyObject *PublishFmt(lib_x2cli::FWrite *write, ams::MsgHeader *msg) {
    PyObject *ret = NULL;
    if (write && msg && pyx2::Publish(*write, *msg)) {
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Writer.publish(data): publish DATA, bytes or str, as the next record of the
// stream, carried as a raw message, which a reader gets back as Rec.data.
static PyObject *Writer_Publish(PyObject *self, PyObject *arg) {
    lib_x2cli::FWrite *write = pyx2::CheckLive() ? GetWrite(self) : NULL;
    return PublishFmt(write, write ? pyx2::FmtRaw(write->msgbuf, arg) : NULL);
}

// Writer.publish_json(text): publish TEXT, one JSON value, as the next record of
// the stream, carried as an x2 JSON message, whose members Rec.field reads by
// path.
static PyObject *Writer_PublishJson(PyObject *self, PyObject *arg) {
    lib_x2cli::FWrite *write = pyx2::CheckLive() ? GetWrite(self) : NULL;
    return PublishFmt(write, write ? pyx2::FmtJson(write->msgbuf, arg) : NULL);
}

// Writer.publish_keyed(key, value): publish VALUE, bytes or str, under KEY as the
// next record of the stream, carried as an x2 keyed record (FmtKeyed).
static PyObject *Writer_PublishKeyed(PyObject *self, PyObject *args) {
    PyObject *key = NULL;
    PyObject *value = NULL;
    lib_x2cli::FWrite *write = PyArg_ParseTuple(args, "OO", &key, &value) && pyx2::CheckLive() ? GetWrite(self) : NULL;
    return PublishFmt(write, write ? pyx2::FmtKeyed(write->msgbuf, key, value) : NULL);
}

// Writer.publish_msg(msg): publish MSG, the bytes of one framed x2 message such as
// a py/gen codec encodes, as the next record of the stream.
static PyObject *Writer_PublishMsg(PyObject *self, PyObject *arg) {
    lib_x2cli::FWrite *write = pyx2::CheckLive() ? GetWrite(self) : NULL;
    algo::strptr msg;
    PyObject *hold = write ? pyx2::ReadMsg(arg, msg) : NULL;
    PyObject *ret = PublishFmt(write, (ams::MsgHeader*)msg.elems);
    Py_XDECREF(hold);
    return ret;
}

// Writer.flush(timeout=None): wait until every record published so far has
// reached the cluster, and return the stream's eof then.  Raise pyx2.Timeout when
// TIMEOUT seconds pass first, and pyx2.Error when the gateway rejected a publish.
static PyObject *Writer_Flush(PyObject *self, PyObject *args) {
    PyObject *timeout = NULL;
    algo::SchedTime deadline;
    bool ok = PyArg_ParseTuple(args, "|O", &timeout) && pyx2::CheckLive() && pyx2::ReadDeadline(timeout, deadline);
    lib_x2cli::FWrite *write = ok ? GetWrite(self) : NULL;
    PyObject *ret = NULL;
    if (write && WriteConn(*write, deadline)) {
        lib_x2cli::WriteSync(*write);
        while (write->sync_wait && write->state != lib_x2cli_WriteStage_failed && pyx2::WaitSlice(deadline, true)) {
        }
        if (PyErr_Occurred()) {
            // a signal's handler raised during the wait, and its exception is
            // the answer, whatever else the slice brought
        } else if (write->state == lib_x2cli_WriteStage_failed) {
            pyx2::RaiseError(write->err);
        } else if (write->sync_wait) {
            pyx2::RaiseTimeout("the flush did not finish before the timeout");
        } else {
            ret = PyLong_FromUnsignedLongLong(write->eof);
        }
    }
    return ret;
}

// Writer.close(): close the stream.  Records published and not flushed may be lost.
static PyObject *Writer_Close(PyObject *self, PyObject *) {
    pyx2::PyWriter &writer = *(pyx2::PyWriter*)self;
    PyObject *ret = NULL;
    if (pyx2::CheckOwner()) {
        if (writer.p_write) {
            lib_x2cli::WriteRelease(*writer.p_write);
            writer.p_write = NULL;
        }
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Writer.name: the stream's name, as the open answered with it.
static PyObject *Writer_GetName(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return write ? PyUnicode_FromStringAndSize(write->name.ch_elems, write->name.ch_n) : Py_NewRef(Py_None);
}

// Writer.seq: the position the next publish takes.
static PyObject *Writer_GetSeq(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyLong_FromUnsignedLongLong(write ? write->next_id.seq.value : 0);
}

// Writer.nack: the acked publishes the gateway answered with Success.
static PyObject *Writer_GetNack(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyLong_FromUnsignedLongLong(write ? write->nack : 0);
}

// Writer.npending: the acked publishes sent and not answered yet.
static PyObject *Writer_GetNpending(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyLong_FromUnsignedLongLong(write ? write->npending : 0);
}

// Writer.nlost: the acked publishes whose connection dropped before the answer.
static PyObject *Writer_GetNlost(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyLong_FromUnsignedLongLong(write ? write->nlost : 0);
}

// Writer.nreject: the publishes the gateway rejected, a repeat of a record it
// already holds aside.
static PyObject *Writer_GetNreject(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyLong_FromUnsignedLongLong(write ? write->nreject : 0);
}

// Writer.reason: the gateway's reason for the first publish it rejected, as
// x2.Reason names it, or '' while it rejected none.
static PyObject *Writer_GetReason(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    tempstr reason;
    if (write && write->nreject > 0) {
        reason << write->reject_reason;
    }
    return PyUnicode_FromStringAndSize(reason.ch_elems, reason.ch_n);
}

// Writer.wait_credit: the seconds publishes waited for the gateway's pubcredit.
static PyObject *Writer_GetWaitCredit(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyFloat_FromDouble(write ? write->wait_credit : 0);
}

// Writer.wait_out: the seconds publishes waited for room in the out-buffers.
static PyObject *Writer_GetWaitOut(PyObject *self, void *) {
    lib_x2cli::FWrite *write = ((pyx2::PyWriter*)self)->p_write;
    return PyFloat_FromDouble(write ? write->wait_out : 0);
}

// Free a Writer and close its stream, when the thread that owns the connector
// frees it (lib_x2cli::WriteDrop, which waits for a checkpoint callback that runs
// to return).
static void Writer_Dealloc(PyObject *self) {
    pyx2::PyWriter &writer = *(pyx2::PyWriter*)self;
    PyTypeObject *type = Py_TYPE(self);
    if (writer.p_write && u64(PyThread_get_thread_ident()) == pyx2::_db.owner && !lib_x2cli::_db.ended) {
        lib_x2cli::WriteDrop(*writer.p_write);
    }
    ((freefunc)PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

// Return the Python type spec of Writer.
PyType_Spec *pyx2::GetWriterSpec() {
    static PyMethodDef method[] = {
        {"publish", Writer_Publish, METH_O, "publish(data): publish bytes or str as the next record"},
        {"publish_json", Writer_PublishJson, METH_O, "publish_json(text): publish one JSON value, whose fields Rec.field reads"},
        {"publish_keyed", Writer_PublishKeyed, METH_VARARGS, "publish_keyed(key, value): publish VALUE under KEY as a keyed record"},
        {"publish_msg", Writer_PublishMsg, METH_O, "publish_msg(msg): publish one framed x2 message"},
        {"flush", Writer_Flush, METH_VARARGS, "flush(timeout=None) -> int: wait until every record reached the cluster; return the eof"},
        {"close", Writer_Close, METH_NOARGS, "close(): close the stream"},
        {NULL, NULL, 0, NULL}
    };
    static PyGetSetDef getset[] = {
        {"name", Writer_GetName, NULL, "stream name", NULL},
        {"seq", Writer_GetSeq, NULL, "position the next publish takes", NULL},
        {"nack", Writer_GetNack, NULL, "acked publishes the gateway answered with Success", NULL},
        {"npending", Writer_GetNpending, NULL, "acked publishes sent and not answered yet", NULL},
        {"nlost", Writer_GetNlost, NULL, "acked publishes whose connection dropped before the answer", NULL},
        {"nreject", Writer_GetNreject, NULL, "publishes the gateway rejected", NULL},
        {"reason", Writer_GetReason, NULL, "the gateway's reason for the first publish it rejected, or ''", NULL},
        {"wait_credit", Writer_GetWaitCredit, NULL, "seconds publishes waited for the gateway's pubcredit", NULL},
        {"wait_out", Writer_GetWaitOut, NULL, "seconds publishes waited for room in the out-buffers", NULL},
        {NULL, NULL, NULL, NULL, NULL}
    };
    static PyType_Slot slot[] = {
        {Py_tp_dealloc, (void*)Writer_Dealloc},
        {Py_tp_methods, method},
        {Py_tp_getset, getset},
        {Py_tp_doc, (void*)"A stream open for publishing"},
        {0, NULL}
    };
    static PyType_Spec spec = {"pyx2.Writer", sizeof(pyx2::PyWriter), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION, slot};
    return &spec;
}
