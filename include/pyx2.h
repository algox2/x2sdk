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
// Header: include/pyx2.h
//

#pragma once
#include "include/gen/pyx2_gen.h"
#include "include/gen/pyx2_gen.inl.h"
#include "include/lib_ams.h"
#include "include/lib_x2prot.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2cli.h"

// The entry point the interpreter calls on `import pyx2`.
PyMODINIT_FUNC PyInit_pyx2();

namespace pyx2 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/pyx2/admin.cpp
    //

    // Connector.create_stream(path, timeout=None): create the stream PATH and wait
    // for the cluster's answer.  A stream that exists is no error for a token that
    // may create.
    PyObject *Connector_CreateStream(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.create_dir(path, timeout=None): create the directory PATH, which
    // holds streams, and wait for the cluster's answer.
    PyObject *Connector_CreateDir(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.create_part(path, npart, timeout=None): create the directory PATH
    // holding NPART partition streams, which a directory open reads as one
    // partitioned stream, and wait for the cluster's answer.  NPART is a u32, and
    // a value outside 0..4294967295 raises ValueError before anything is sent.
    PyObject *Connector_CreatePart(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.acl_add(path, user, perm, timeout=None): set the rule of principal
    // USER on PATH to PERM, and wait for the answer.  PERM adds bits with + and takes
    // them away with -, as "+rw" or "-c".
    PyObject *Connector_AclAdd(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.acl_del(path, user, timeout=None): remove the rule of principal USER
    // from PATH, and wait for the answer.
    PyObject *Connector_AclDel(PyObject *, PyObject *args, PyObject *kwds);

    // -------------------------------------------------------------------
    // cpp/pyx2/ckpt.cpp
    //

    // Make this connector a checkpoint reader: CUT is the cut entry every resume asks
    // for its cut, STATE the stream the snapshots go to, INPUTS and OUTPUTS Python
    // sequences of the stream names it reads and emits to, in the order emit numbers
    // the outputs.  Return true, or false with an exception raised when INPUTS or
    // OUTPUTS is no sequence of str.  lib_x2cli takes all of it before the
    // connection starts, so the Connector constructor calls it.
    bool CkptSetup(algo::strptr cut, algo::strptr state, PyObject *inputs, PyObject *outputs);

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
    PyObject *Connector_CkptRun(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.emit(data, out=0): emit DATA, bytes or str, as a raw message on
    // output OUT, an index into the outputs the Connector was made with.  Only the
    // input callback emits.
    PyObject *Connector_Emit(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.emit_json(text, out=0): emit TEXT, one JSON value, as an x2 JSON
    // message on output OUT, as Writer.publish_json publishes it.  Only the input
    // callback emits.
    PyObject *Connector_EmitJson(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.emit_keyed(key, value, out=0): emit VALUE under KEY as an x2 keyed
    // record on output OUT, as Writer.publish_keyed publishes it, so a keyed index
    // over the output serves the record by its key.  Only the input callback emits.
    PyObject *Connector_EmitKeyed(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.emit_msg(msg, out=0): emit MSG, the bytes of one framed x2 message
    // such as a py/gen codec encodes, on output OUT, as Writer.publish_msg publishes
    // it.  A keyed record that deletes its key is one such message.  Only the input
    // callback emits.
    PyObject *Connector_EmitMsg(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.publish_snap(data): publish DATA, bytes or str, as one record of the
    // snapshot being written.  Only the snapshot callback publishes, once per record
    // the state takes.
    PyObject *Connector_PublishSnap(PyObject *, PyObject *arg);

    // Connector.checkpoint(): take a checkpoint now.  The library calls the
    // snapshot callback for the state, and records the cut naming it beside the
    // position each input has reached, which is the record the input callback is
    // on.  Only the input callback asks, so the state the snapshot writes is the
    // state after the records before it and that one.
    PyObject *Connector_Checkpoint(PyObject *, PyObject *);

    // -------------------------------------------------------------------
    // cpp/pyx2/pyx2.cpp
    //

    // Raise pyx2.Error with TEXT, and return NULL, which a CPython function returns
    // to say that it raised.
    PyObject *RaiseError(algo::strptr text);

    // Return true when the calling thread made the connector.  Otherwise raise
    // RuntimeError and return false.  The library is single-threaded and its loop
    // runs with the GIL released, so a second thread calling in would mutate the
    // database under the first.  A checkpoint callback's own calls (emit and its forms,
    // publish_snap, checkpoint) check this alone.
    bool CheckCbOwner();

    // Return true when the calling thread made the connector and no checkpoint
    // callback runs (CheckCbOwner, lib_x2cli::FDb.in_ckptcall).  Otherwise raise,
    // RuntimeError or pyx2.Error, and return false: a callback runs inside a step of
    // the main loop, so a call that opens, closes, publishes, waits or sends a command
    // would change the library's records in the middle of that step (rule agents.step).
    bool CheckOwner();

    // Return true when the calling thread owns the connector and the connection has
    // not ended for good.  Otherwise raise, RuntimeError or pyx2.Error, and return
    // false.  Every call that asks the gateway for something checks it, so a program
    // that goes on after close or after the library gave up hears so at once.
    bool CheckLive();

    // Read TIMEOUT, a Python number of seconds or None, into the clock value
    // DEADLINE at which a wait ends.  None, or no argument, waits forever.  Return
    // false with TypeError raised when TIMEOUT is neither.
    bool ReadDeadline(PyObject *timeout, algo::SchedTime &deadline);

    // Raise pyx2.Error saying which reads hold the bytes that stop a Reader from
    // waiting, and return NULL.
    PyObject *RaiseReadFull();

    // Run one slice of a wait that ends at DEADLINE, and return true when the caller
    // may test its condition and wait again.  NEED_INPUT says whether what the caller
    // waits for arrives from the gateway: a record, pubcredit, an answer.  A wait that
    // needs only the out-buffers to drain, or the connections to close, runs its
    // slice with input held (lib_x2cli::ReadPause) while the reads hold readbuf bytes
    // untaken, so the bound holds through it.  A wait that needs input while the reads
    // hold readbuf bytes untaken raises pyx2.Error naming them (RaiseReadFull), since
    // reading on would grow the reads past readbuf and holding input would hold the
    // wait forever.  The slice runs the library's main loop
    // with the GIL released until a handler wakes it (WakeCb), a tenth of a second
    // passes, or DEADLINE comes.  A false return means DEADLINE has passed, or else a
    // Python exception is set: a pending signal raised its exception, the library
    // threw, or the connection ended for good.
    //
    // The connection ends for good when the library gives up on it, which it says
    // the way it says it to an executable: it sets the exit code and asks the main
    // loop to stop.  Its retry budget is spent, or the gateway refused this client in
    // a way no retry cures.  Every later call then raises at once.
    bool WaitSlice(algo::SchedTime deadline, bool need_input);

    // Run one pass of the library's main loop, which waits for nothing, with the
    // result WaitSlice gives: a call that asks for I/O at timeout 0 runs it here.
    bool PassOnce(bool need_input);

    // Raise pyx2.Timeout with TEXT, which says what did not happen before the
    // timeout, unless another exception is already set, and return NULL.  A wait
    // whose slice returned false calls it: either the slice set the exception that
    // ended the wait, or the deadline passed and nothing did.
    PyObject *RaiseTimeout(algo::strptr text);

    // Wire this module into lib_x2cli, which Load has initialized: a handler's wake
    // ends the slice.  The connection itself waits for a Connector.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:pyx2

    // -------------------------------------------------------------------
    // cpp/pyx2/read.cpp
    //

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
    PyObject *Connector_Read(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.subscribe_metric(regx, rate=1): subscribe to the metrics whose names
    // match REGX, from every node of the gateway set, coalesced to RATE reports a
    // second, and return a Reader of the definitions and updates.  Each Rec of it is
    // one x2 metric message; text() shows it.  A process subscribes once.
    PyObject *Connector_SubscribeMetric(PyObject *, PyObject *args, PyObject *kwds);

    // Return BATCH wrapped in a new Python Batch, which owns it from then on and
    // deletes it when Python frees it; or NULL with an exception set, and BATCH
    // deleted.
    PyObject *NewBatch(lib_x2cli::FBatch &batch);

    // Return a new Rec naming message IDX of BATCH, or NULL with an exception set.  The
    // Rec names its stream through ind_stream and holds no reference to its Reader, so
    // no reference cycle runs through a batch.
    PyObject *NewRec(PyObject *batch, u32 idx);

    // Return the Python type spec of Reader.
    PyType_Spec *GetReaderSpec();

    // Return the Python type spec of Batch.
    PyType_Spec *GetBatchSpec();

    // Return the Python type spec of Rec.
    PyType_Spec *GetRecSpec();

    // -------------------------------------------------------------------
    // cpp/pyx2/write.cpp
    //

    // Connector.write(path, mode='lane', ack=False): open PATH for publishing and
    // return its Writer.  MODE is 'lane', where many writers publish and the
    // partition appender merges them, or 'append', where this writer numbers its
    // records and the gateway drops a repeat, so a producer that publishes a record
    // twice stores it once.  ACK sends each publish as a UGPubMsg, which the gateway
    // answers with a GUAckMsg once the appender has placed it, and the Writer counts
    // the answers (nack, npending, nlost).  An acked publish carries no position, so
    // ACK takes the lane mode alone.  The open goes out at once; the first publish
    // waits for its answer.
    PyObject *Connector_Write(PyObject *, PyObject *args, PyObject *kwds);

    // Publish MSG on WRITE as its next record, and return true, or false with an
    // exception set.  The publish waits for the stream to be open, then for the
    // gateway's pubcredit on the partition to admit it.  It goes out as a Seqmsg at
    // the writer's next position, or on an acked writer as a UGPubMsg, which owes an
    // answer (npending).  Once the publish's connection holds more than 64 kilobytes,
    // one pass of the main loop sends it; once any connection holds the high-water
    // mark (OutRoomQ), the publish waits for it to drain.  The writer counts the seconds each wait took (wait_credit, wait_out).
    bool Publish(lib_x2cli::FWrite &write, ams::MsgHeader &msg);

    // Read the bytes of ARG, bytes-like or str, into OUT, and return a new reference
    // to the object that holds them, which the caller releases once it is done with
    // OUT; or NULL with TypeError raised when ARG is neither.  A str gives its UTF-8
    // form, and bytes its own bytes.  Any other object that exports a buffer is copied
    // into a bytes object first: the stable ABI this module builds against has no
    // buffer view before CPython 3.11, and a copy also keeps a bytearray from being
    // resized while OUT points into it.  The memoryview made on the way is what
    // refuses an object with no buffer, such as a list of ints, which bytes() would
    // otherwise accept.
    PyObject *ReadBytes(PyObject *arg, algo::strptr &out);

    // Format DATA, bytes or str, in BUF as a raw message, which a reader gets back as
    // Rec.data, and return the message.  Return NULL with an exception raised when
    // DATA is neither, or too large for one frame.
    ams::MsgHeader *FmtRaw(algo::ByteAry &buf, PyObject *data);

    // Format TEXT, one JSON value as bytes or str, in BUF as an x2 JSON message, whose
    // members Rec.field reads by path, and return the message.  Return NULL with an
    // exception raised when TEXT is neither, or too large for one frame.
    ams::MsgHeader *FmtJson(algo::ByteAry &buf, PyObject *text);

    // Format VALUE, bytes or str, under KEY in BUF as an x2 keyed record, as x2write
    // -payload:keyval writes it, and return the record.  The record sets the key
    // whether or not it exists; a VALUE of None makes the record that deletes the key.
    // A keyed index over the stream serves the record by its key, and
    // Rec.field('@key') reads the key back.  Return NULL with an exception raised when
    // KEY or VALUE is neither bytes nor str, or the record is too large for one frame.
    ams::MsgHeader *FmtKeyed(algo::ByteAry &buf, PyObject *key, PyObject *value);

    // Read MSG, the bytes of one framed x2 message such as a py/gen codec encodes, and
    // set OUT to the message's bytes where they lie, so a publish copies them once,
    // into the out-buffer.  Return a reference that keeps the bytes alive, which the
    // caller releases after its last use of OUT.  Return NULL with an exception raised,
    // and OUT empty, when MSG is not bytes-like, or when its header's length is not its size.
    PyObject *ReadMsg(PyObject *msg, algo::strptr &out);

    // Return the Python type spec of Writer.
    PyType_Spec *GetWriterSpec();
}
