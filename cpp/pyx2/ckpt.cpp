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
// Source: cpp/pyx2/ckpt.cpp
//
// The checkpoint reader: a Python program that reads its inputs into a state,
// emits records on its outputs, and writes the state down as a checkpoint, so
// that a restart resumes from the last checkpoint with no record lost or read
// twice.  lib_x2cli runs the sequence (cpp/lib_x2cli/ckpt.cpp) and asks the app
// four things through hooks: empty the state, restore one record of the state,
// read one input record, and publish the state now.  The library places each output record by
// how much input has been read, and records in each checkpoint the input
// positions it has handed over, so each hook has to be answered before the
// library goes on.  So each hook calls the Python callback the program gave, with
// the GIL taken back from the slice for the length of the call -- the one place
// pyx2 runs Python inside the main loop.

#include "include/algo.h"
#include "include/pyx2.h"

// -----------------------------------------------------------------------------

// Take the GIL back from the slice that released it, and return true; or return
// false when the calling thread holds it already, as it does when a hook runs
// inside a callback -- the input callback asks for a checkpoint, and the library
// calls the snapshot hook from there.
static bool TakeGil() {
    bool ret = pyx2::_db.tstate != NULL;
    if (ret) {
        PyEval_RestoreThread(pyx2::_db.tstate);
        pyx2::_db.tstate = NULL;
    }
    return ret;
}

// Give the GIL back to the slice when TOOK says TakeGil took it.
static void GiveGil(bool took) {
    if (took) {
        pyx2::_db.tstate = PyEval_SaveThread();
    }
}

// Call the Python callback CB with ARG, or with no argument when ARG is NULL, and
// return true; or false when CB raised, and then the exception stays set on the
// thread.  The caller holds the GIL.  While CB runs it is the callback that emit,
// publish_snap and checkpoint test for (cb_cur), and a call that opens, closes,
// publishes, waits or sends a command is refused (lib_x2cli::FDb.in_ckptcall,
// CheckOwner).  A snapshot callback runs inside the input callback that asked for a
// checkpoint, so both are put back after the call.
static bool CallCb(PyObject *cb, PyObject *arg) {
    PyObject *outer = pyx2::_db.cb_cur;
    bool outer_in = lib_x2cli::_db.in_ckptcall;
    pyx2::_db.cb_cur = cb;
    lib_x2cli::_db.in_ckptcall = true;
    PyObject *res = arg ? PyObject_CallFunctionObjArgs(cb, arg, NULL) : PyObject_CallNoArgs(cb);
    lib_x2cli::_db.in_ckptcall = outer_in;
    pyx2::_db.cb_cur = outer;
    Py_XDECREF(res);
    return res != NULL;
}

// Mark the session failed when a callback raised, as OK says it did not, and end
// the slice.  A record the program failed on is a record no checkpoint may count
// as read, so the library takes no further checkpoint (lib_x2cli::CkptFail), and
// the exception stays set for ckpt_run to raise.  Records the library dispatches
// after go to no callback.
static void CkptFailMaybe(bool ok) {
    if (!ok) {
        lib_x2cli::CkptFail();
        lib_x2cli::Wake();
    }
}

// Hand MSG to the callback CB as a Rec of a batch of its own, since a Rec reads its
// record from a batch: the message at position SEQ of the stream lib_x2cli is
// dispatching (FCkpt.c_cur), at partition position PART_SEQ (0 for none), sequenced
// at SEQ_TIME and produced at EVENT_TIME.
// No callback fails the sequence, so no checkpoint counts a record no callback read.
static void CallRecCb(PyObject *cb, ams::MsgHeader &msg, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time) {
    bool ok = false;
    if (cb) {
        lib_x2cli::FCkptstream *cur = lib_x2cli::_db.c_ckpt->c_cur;
        x2::StreamId stream_id = cur ? cur->stream_id : x2::StreamId();
        if (cur) {
            lib_x2cli::ind_stream_GetOrCreate(stream_id).name = cur->name;
        }
        lib_x2cli::FBatch &batch = lib_x2cli::batch_Alloc();
        (void)lib_x2cli::batch_XrefMaybe(batch);
        lib_x2cli::AppendEntry(batch, stream_id, seq, part_seq, seq_time, event_time, msg);
        bool took = TakeGil();
        PyObject *pybatch = pyx2::NewBatch(batch);
        PyObject *rec = pybatch ? pyx2::NewRec(pybatch, 0) : NULL;
        Py_XDECREF(pybatch);
        ok = rec && CallCb(cb, rec);
        Py_XDECREF(rec);
        GiveGil(took);
    }
    CkptFailMaybe(ok);
}

// h_ckpt_input hook: hand the input record MSG to the input callback, at its
// position lib_x2cli::CkptInputSeq.
static void InputHook(pyx2::FDb &, ams::MsgHeader &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    u64 seq = lib_x2cli::CkptInputSeq();
    if (lib_x2cli::CkptLiveQ()) {
        CallRecCb(pyx2::_db.cb_input, msg, seq, lib_x2cli::CkptPartSeq(), ckpt.seq_time, ckpt.event_time);
    }
}

// h_ckpt_state hook: hand one record MSG of the snapshot a predecessor wrote to
// the state callback, which restores the state from it.
static void StateHook(pyx2::FDb &, ams::MsgHeader &msg) {
    if (lib_x2cli::CkptLiveQ()) {
        CallRecCb(pyx2::_db.cb_state, msg, 0, 0, algo::UnTime(), algo::UnTime());
    }
}

// h_ckpt_snap hook: ask the snapshot callback for the state, which it publishes
// with publish_snap.  A callback that raised, or no callback at all, fails the
// session, and the library leaves the snapshot without a cut naming it.
static void SnapHook(pyx2::FDb &, lib_x2cli::FCkptstream &) {
    bool ok = pyx2::_db.cb_snap != NULL;
    if (ok) {
        bool took = TakeGil();
        ok = CallCb(pyx2::_db.cb_snap, NULL);
        GiveGil(took);
    }
    CkptFailMaybe(ok);
}

// h_ckpt_reset hook: ask the reset callback to empty the state, at the start of
// a resume that the reader runs in place after it lost its connection.  A
// callback that raised fails the session.  ckpt_run sets the hook only for a run
// that gave on_reset.
static void ResetHook(pyx2::FDb &, lib_x2cli::FCkpt &) {
    bool took = TakeGil();
    bool ok = CallCb(pyx2::_db.cb_reset, NULL);
    GiveGil(took);
    CkptFailMaybe(ok);
}

// Return the UTF-8 text of item I of SEQ, a list or tuple that PySequence_Fast
// made, or NULL with an exception raised when the item is no str.  SEQ holds the
// item, and the item holds its text, so the text lives as long as SEQ.
static const char *GetSeqName(PyObject *seq, Py_ssize_t i) {
    PyObject *item = PySequence_GetItem(seq, i);
    const char *ret = item ? PyUnicode_AsUTF8AndSize(item, NULL) : NULL;
    Py_XDECREF(item);
    return ret;
}

// Make this connector a checkpoint reader: CUT is the cut entry every resume asks
// for its cut, STATE the stream the snapshots go to, INPUTS and OUTPUTS Python
// sequences of the stream names it reads and emits to, in the order emit numbers
// the outputs.  Return true, or false with an exception raised when INPUTS or
// OUTPUTS is no sequence of str.  lib_x2cli takes all of it before the
// connection starts, so the Connector constructor calls it.
bool pyx2::CkptSetup(algo::strptr cut, algo::strptr state, PyObject *inputs, PyObject *outputs) {
    PyObject *in = PySequence_Fast(inputs, "inputs takes a sequence of stream names");
    PyObject *out = in ? PySequence_Fast(outputs, "outputs takes a sequence of stream names") : NULL;
    bool ret = out != NULL;
    if (ret) {
        // Python answers a Ctrl-C until a run begins, so the SIGINT handler that
        // CkptInit installs gives way to the one Python had
        struct sigaction sigint;
        (void)sigaction(SIGINT, NULL, &sigint);
        lib_x2cli::CkptInit(cut, state);
        (void)sigaction(SIGINT, &sigint, NULL);
        lib_x2cli::h_ckpt_input_Set2(pyx2::_db, InputHook);
        lib_x2cli::h_ckpt_state_Set2(pyx2::_db, StateHook);
        lib_x2cli::h_ckpt_snap_Set2(pyx2::_db, SnapHook);
        for (Py_ssize_t i = 0; ret && i < PySequence_Size(in); i++) {
            const char *name = GetSeqName(in, i);
            ret = name != NULL;
            if (ret) {
                (void)lib_x2cli::CkptAddInput(name);
            }
        }
        for (Py_ssize_t i = 0; ret && i < PySequence_Size(out); i++) {
            const char *name = GetSeqName(out, i);
            ret = name != NULL;
            if (ret) {
                lib_x2cli::CkptOutput(name);
            }
        }
    }
    Py_XDECREF(in);
    Py_XDECREF(out);
    return ret;
}

// Connector.ckpt_run(on_input, on_snap, on_state, on_reset=None): run the
// checkpoint reader until a SIGTERM or a Ctrl-C stops it, and return None; or raise what a
// callback raised, or pyx2.Error when the connection ended.  ON_INPUT gets each
// input record as a Rec and may emit on the outputs (emit) and take a checkpoint
// (checkpoint).  ON_SNAP takes no argument and publishes the state
// (publish_snap).  ON_STATE gets each record of the snapshot a resume reads back,
// before the first input.  ON_RESET takes no argument and empties the state.
// With it, a reader that loses its connection resumes from its cut in the same
// process; without it, the connection's loss ends the reader.  An x2.SnapReqMsg
// read as input takes a checkpoint as well.  After a callback raised the connector serves
// no further checkpoint: the record it failed on was handed over, and no
// checkpoint may count it as read, so the program restarts from the last one.
// close still sends what was published before, the last checkpoint among it.
// A Connector runs its reader once: a second ckpt_run raises pyx2.Error.
PyObject *pyx2::Connector_CkptRun(PyObject *, PyObject *args, PyObject *kwds) {
    PyObject *on_input = NULL;
    PyObject *on_snap = NULL;
    PyObject *on_state = NULL;
    PyObject *on_reset = Py_None;
    const char *kwlist[] = {"on_input", "on_snap", "on_state", "on_reset", NULL};
    PyObject *ret = NULL;
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "OOO|O", (char**)kwlist, &on_input, &on_snap, &on_state, &on_reset) && pyx2::CheckLive();
    if (ok && !lib_x2cli::_db.c_ckpt) {
        pyx2::RaiseError("the Connector reads no checkpoint; make it with cut, state, inputs and outputs");
    } else if (ok && pyx2::_db.cb_input) {
        pyx2::RaiseError("ckpt_run is running already");
    } else if (ok && !lib_x2cli::CkptLiveQ()) {
        pyx2::RaiseError("a callback of this reader raised; restart the program, which resumes from its last checkpoint");
    } else if (ok && (lib_x2cli::_db.c_ckpt->sig_stop || lib_x2cli::_db.ckpt_armed)) {
        // a second arm would begin the sequence again onto state the first run filled
        pyx2::RaiseError("this reader ran once; restart the program, which resumes from its last checkpoint");
    } else if (ok) {
        pyx2::_db.cb_input = on_input;
        pyx2::_db.cb_snap = on_snap;
        pyx2::_db.cb_state = on_state;
        pyx2::_db.cb_reset = on_reset != Py_None ? on_reset : NULL;
        // the library resumes in place only while a reset hook is installed
        if (pyx2::_db.cb_reset) {
            lib_x2cli::h_ckpt_reset_Set2(pyx2::_db, ResetHook);
        }
        lib_x2cli::CkptArm();
        // inside the run a Ctrl-C asks for the stop a SIGTERM asks for, and
        // Python's own handler comes back when the run returns
        struct sigaction sigint;
        (void)sigaction(SIGINT, NULL, &sigint);
        lib_ams::SetupTerminateSignal();
        algo::SchedTime forever(u64(INT64_MAX));
        while (lib_x2cli::CkptLiveQ() && !lib_x2cli::CkptStoppedQ() && pyx2::WaitSlice(forever, true)) {
        }
        (void)sigaction(SIGINT, &sigint, NULL);
        lib_x2cli::h_ckpt_reset_Set0(NULL);
        pyx2::_db.cb_input = NULL;
        pyx2::_db.cb_snap = NULL;
        pyx2::_db.cb_state = NULL;
        pyx2::_db.cb_reset = NULL;
        if (!PyErr_Occurred()) {
            ret = Py_NewRef(Py_None);
        }
    }
    return ret;
}

// Return output OUT, an index into the outputs the Connector was made with, when
// the input callback of ckpt_run is running, since only that callback emits.
// Otherwise return NULL with pyx2.Error raised.
static lib_x2cli::FCkptstream *GetEmitOut(int out) {
    bool incb = pyx2::_db.cb_cur && pyx2::_db.cb_cur == pyx2::_db.cb_input;
    lib_x2cli::FCkptstream *ret = incb ? lib_x2cli::CkptOut(out) : NULL;
    if (!incb) {
        pyx2::RaiseError("emit is called from the input callback of ckpt_run");
    } else if (!ret) {
        pyx2::RaiseError(tempstr() << "no output " << out << "; the Connector has " << lib_x2cli::c_ckptout_N());
    }
    return ret;
}

// Emit MSG on the output CKPTOUT and return None.  The record lands at the
// output's next position, which counts the records emitted, so a restart that
// reads input again emits each record at the position it had.  Return NULL, with
// the exception that the lookup, read or format raised, when either is NULL.
static PyObject *EmitFmt(lib_x2cli::FCkptstream *ckptout, ams::MsgHeader *msg) {
    PyObject *ret = NULL;
    if (ckptout && msg) {
        lib_x2cli::CkptEmit(ckptout, msg);
        ret = Py_NewRef(Py_None);
    }
    return ret;
}

// Connector.emit(data, out=0): emit DATA, bytes or str, as a raw message on
// output OUT, an index into the outputs the Connector was made with.  Only the
// input callback emits.
PyObject *pyx2::Connector_Emit(PyObject *, PyObject *args, PyObject *kwds) {
    PyObject *data = NULL;
    int out = 0;
    const char *kwlist[] = {"data", "out", NULL};
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "O|i", (char**)kwlist, &data, &out) && pyx2::CheckCbOwner();
    lib_x2cli::FCkptstream *ckptout = ok ? GetEmitOut(out) : NULL;
    return EmitFmt(ckptout, ckptout ? pyx2::FmtRaw(lib_x2cli::_db.msgbuf, data) : NULL);
}

// Connector.emit_json(text, out=0): emit TEXT, one JSON value, as an x2 JSON
// message on output OUT, as Writer.publish_json publishes it.  Only the input
// callback emits.
PyObject *pyx2::Connector_EmitJson(PyObject *, PyObject *args, PyObject *kwds) {
    PyObject *text = NULL;
    int out = 0;
    const char *kwlist[] = {"text", "out", NULL};
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "O|i", (char**)kwlist, &text, &out) && pyx2::CheckCbOwner();
    lib_x2cli::FCkptstream *ckptout = ok ? GetEmitOut(out) : NULL;
    return EmitFmt(ckptout, ckptout ? pyx2::FmtJson(lib_x2cli::_db.msgbuf, text) : NULL);
}

// Connector.emit_keyed(key, value, out=0): emit VALUE under KEY as an x2 keyed
// record on output OUT, as Writer.publish_keyed publishes it, so a keyed index
// over the output serves the record by its key.  Only the input callback emits.
PyObject *pyx2::Connector_EmitKeyed(PyObject *, PyObject *args, PyObject *kwds) {
    PyObject *key = NULL;
    PyObject *value = NULL;
    int out = 0;
    const char *kwlist[] = {"key", "value", "out", NULL};
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "OO|i", (char**)kwlist, &key, &value, &out) && pyx2::CheckCbOwner();
    lib_x2cli::FCkptstream *ckptout = ok ? GetEmitOut(out) : NULL;
    return EmitFmt(ckptout, ckptout ? pyx2::FmtKeyed(lib_x2cli::_db.msgbuf, key, value) : NULL);
}

// Connector.emit_msg(msg, out=0): emit MSG, the bytes of one framed x2 message
// such as a py/gen codec encodes, on output OUT, as Writer.publish_msg publishes
// it.  A keyed record that deletes its key is one such message.  Only the input
// callback emits.
PyObject *pyx2::Connector_EmitMsg(PyObject *, PyObject *args, PyObject *kwds) {
    PyObject *msg = NULL;
    int out = 0;
    const char *kwlist[] = {"msg", "out", NULL};
    bool ok = PyArg_ParseTupleAndKeywords(args, kwds, "O|i", (char**)kwlist, &msg, &out) && pyx2::CheckCbOwner();
    lib_x2cli::FCkptstream *ckptout = ok ? GetEmitOut(out) : NULL;
    algo::strptr frame;
    PyObject *hold = ckptout ? pyx2::ReadMsg(msg, frame) : NULL;
    PyObject *ret = EmitFmt(ckptout, (ams::MsgHeader*)frame.elems);
    Py_XDECREF(hold);
    return ret;
}

// Connector.publish_snap(data): publish DATA, bytes or str, as one record of the
// snapshot being written.  Only the snapshot callback publishes, once per record
// the state takes.
PyObject *pyx2::Connector_PublishSnap(PyObject *, PyObject *arg) {
    PyObject *ret = NULL;
    if (!pyx2::CheckCbOwner()) {
        // raised
    } else if (!pyx2::_db.cb_cur || pyx2::_db.cb_cur != pyx2::_db.cb_snap) {
        pyx2::RaiseError("publish_snap is called from the snapshot callback of ckpt_run");
    } else {
        ams::MsgHeader *msg = pyx2::FmtRaw(lib_x2cli::_db.msgbuf, arg);
        if (msg) {
            lib_x2cli::CkptPublishSnap(msg);
            ret = Py_NewRef(Py_None);
        }
    }
    return ret;
}

// Connector.checkpoint(): take a checkpoint now.  The library calls the
// snapshot callback for the state, and records the cut naming it beside the
// position each input has reached, which is the record the input callback is
// on.  Only the input callback asks, so the state the snapshot writes is the
// state after the records before it and that one.
PyObject *pyx2::Connector_Checkpoint(PyObject *, PyObject *) {
    PyObject *ret = NULL;
    if (!pyx2::CheckCbOwner()) {
        // raised
    } else if (!pyx2::_db.cb_cur || pyx2::_db.cb_cur != pyx2::_db.cb_input) {
        pyx2::RaiseError("checkpoint is called from the input callback of ckpt_run");
    } else {
        lib_x2cli::CkptNow();
        if (!PyErr_Occurred()) {
            ret = Py_NewRef(Py_None);
        }
    }
    return ret;
}
