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

    // One GUCmdOutputMsg MSG of a command: stderr text is kept for the error, and the
    // status of an x2rest.Cmdstat line on stdout is the command's verdict.  A footer
    // that does not read as a Cmdstat counts as status -1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUCmdOutputMsg

    // End the command REQUEST_ID, whose end-of-request arrived, and wake the call
    // that waits for it.  Return true when REQUEST_ID names a command.
    bool CmdEnd(x2::RequestId request_id);

    // The connection CONN dropped: end every command that went out on it as lost,
    // since its answer went with the connection.
    void CmdDisconnect(lib_x2cli::FConn &conn);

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
    // cpp/pyx2/in.cpp
    //

    // An open answered with stream MSG, and the request id says whose: a read's or a
    // writer's.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUOpenStreamResponseMsg

    // An end-of-request MSG: the end of a read's open, of the fetch of one of its
    // streams, of a writer's open, or of a command.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUEndRequestMsg

    // An error MSG from the gateway, which refuses the request it names: a read's
    // open or fetch, or a writer's open.  The read or the writer fails with the
    // gateway's words.
    // void In_GUErrorMsg(x2::GUErrorMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUErrorMsg

    // A record MSG: each message it carries joins the batch of the read that reads
    // one of its streams -- the stream, its partition or its lane -- at the position
    // it holds there, and the read moves past every position the record covers.  A
    // message below the position the read has reached was delivered already.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.Txnmsg

    // One record of the answer MSG to a stream's key query, found by the query's
    // request id.  A record joins the batch of the stream's read at the position it
    // holds, in the order the index answers.  An x2.Key closing a full page is the
    // key the stream's next page starts at, which its end sends (ReadFetchEnd).
    // void In_GUQueryRecMsg(x2::GUQueryRecMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUQueryRecMsg

    // A gap MSG: positions of a stream a read reads are gone, freed by retention, and
    // the read resumes past them.
    // void In_GapMsg(x2::GapMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GapMsg

    // A metric definition MSG, for the metric subscription.
    // void In_GUDefMetricMsg(x2::GUDefMetricMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUDefMetricMsg

    // A metric update MSG, for the metric subscription.
    // void In_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUUpdateMetricMsg

    // A metric withdrawal MSG, for the metric subscription.
    // void In_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUUndefMetricMsg

    // An ack MSG.  The gateway answers each publish of an acked writer with one, and
    // a publish of any other writer only when it rejects it.  A repeat of a record
    // the gateway already holds is no rejection.  Any other reason is counted, with
    // the first one's reason kept (Writer.nreject, Writer.reason), and fails the
    // writer of the stream, since the records after the rejected one would not
    // follow on.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUAckMsg

    // A sync answer MSG: every publish of the connection on the stream reached its
    // txn, and the stream's eof then.
    // void In_GUSyncMsg(x2::GUSyncMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUSyncMsg

    // The gateway closed a stream, MSG says why.  The app's own close is expected.
    // Any other -- the stream deleted, the right to it revoked, another writer
    // preempting it -- fails the writer or the read that holds the stream.
    // void In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:pyx2.In/x2.GUCloseStreamMsg

    // A pubcredit grant: lib_x2cli has raised the limit, so a publish waiting for room
    // tests again.
    // void In_GUPubcreditMsg(x2::GUPubcreditMsg &); // dmmeta.dispatch_msg:pyx2.In/x2.GUPubcreditMsg

    // -------------------------------------------------------------------
    // cpp/pyx2/pyx2.cpp
    //

    // Return the request id of the app's next request.
    x2::RequestId NextRequestId();

    // End the slice of the main loop that is running, so the Python call waiting in
    // it tests its condition.  A handler calls it when it has changed what a call may
    // be waiting on.
    void Wake();

    // Raise pyx2.Error with TEXT, and return NULL, which a CPython function returns
    // to say that it raised.
    PyObject *RaiseError(algo::strptr text);

    // Return true when the calling thread made the connector.  Otherwise raise
    // RuntimeError and return false.  The library is single-threaded and its loop
    // runs with the GIL released, so a second thread calling in would mutate the
    // database under the first.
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

    // Return the bytes the reads hold that no Reader has taken: the batch each read
    // is filling.  A batch Python took is Python's, and is not counted.
    u64 UntakenBytes();

    // Return true when the reads hold readbuf bytes or more untaken.
    bool ReadFullQ();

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
    // with the GIL released until a handler wakes it (Wake), a tenth of a second
    // passes, or DEADLINE comes.  A false return means DEADLINE has passed, or else a
    // Python exception is set: a pending signal raised its exception, the library
    // threw, or the connection ended for good.
    //
    // The connection ends for good when the library gives up on it, which it says
    // the way it says it to an executable: it sets the exit code and asks the main
    // loop to stop.  Its retry budget is spent, or the gateway refused this client in
    // a way no retry cures.  Every later call then raises at once.
    bool WaitSlice(algo::SchedTime deadline, bool need_input);

    // Raise pyx2.Timeout with TEXT, which says what did not happen before the
    // timeout, unless another exception is already set, and return NULL.  A wait
    // whose slice returned false calls it: either the slice set the exception that
    // ended the wait, or the deadline passed and nothing did.
    PyObject *RaiseTimeout(algo::strptr text);

    // Wire this module into lib_x2cli, which Load has initialized.  The connection
    // itself waits for a Connector.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:pyx2

    // -------------------------------------------------------------------
    // cpp/pyx2/read.cpp
    //

    // Append MSG to BATCH, as the message at position SEQ of STREAM_ID, at PART_SEQ
    // of its partition, sequenced at SEQ_TIME and produced at EVENT_TIME, one of the
    // NMSG messages of the record that carried it.  The entry is padded to 8 bytes
    // so the next one is aligned.
    void AppendEntry(pyx2::FBatch &batch, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg = 1);

    // Append MSG to the batch READ is filling, as AppendEntry describes it with
    // STREAM_ID, SEQ, PART_SEQ, SEQ_TIME, EVENT_TIME and NMSG.  A read that took its
    // last batch to Python starts a new one.
    void AppendMsg(pyx2::FRead &read, x2::StreamId stream_id, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time, ams::MsgHeader &msg, u32 nmsg = 1);

    // Mark READ done once every stream it reads has reached the end of its range.
    void ReadDoneMaybe(pyx2::FRead &read);

    // Mark READSTREAM done: its fetch reached the end of its range or ended.  It
    // leaves the index of live fetches, so the stream is free for another read.
    void ReadstreamDone(pyx2::FReadstream &readstream);

    // Fail READ with TEXT: the gateway refused it, and nothing more arrives for it.
    void ReadFail(pyx2::FRead &read, algo::strptr text);

    // An answer MSG to the open of READ: one stream the spec names.  The stream joins
    // the read with the range the spec states, resolved against the positions the
    // answer gives, or with the key range of its key address.  A stream the read
    // already holds is the library re-opening it after a lost connection.  The
    // library carries a fetch on, and a key query the lost session took with it is
    // asked again, so the records of that page may arrive twice.  A stream another read of this connector holds fails this one: the
    // gateway labels records with their stream alone, so two reads of one stream on
    // one session could not tell their records apart.
    void ReadOpenAnswer(pyx2::FRead &read, x2::GUOpenStreamResponseMsg &msg);

    // The open of READ ended, with RETCODE and TEXT when the gateway refused it: every
    // stream it answered with is known, so each one starts.  An open that matched no
    // stream fails.
    void ReadOpenEnd(pyx2::FRead &read, i32 retcode, algo::strptr text);

    // The fetch or key query of READSTREAM ended, with RETCODE and TEXT when the
    // gateway refused it.  The gateway writes a request's records before its end, so
    // every record it asked for has arrived.  A page that closed with a resume key is
    // followed by the next page.  A range raised while the fetch was out
    // (Reader.extend) is fetched on from there.  The request of a closed read was
    // aborted, and its end means no record of it is still on the way, so the row goes.
    void ReadFetchEnd(pyx2::FReadstream &readstream, i32 retcode, algo::strptr text);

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
    void ReadRelease(pyx2::FRead &read);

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
    PyObject *Connector_Read(PyObject *, PyObject *args, PyObject *kwds);

    // Connector.subscribe_metric(regx, rate=1): subscribe to the metrics whose names
    // match REGX, from every node of the gateway set, coalesced to RATE reports a
    // second, and return a Reader of the definitions and updates.  Each Rec of it is
    // one x2 metric message; text() shows it.  A process subscribes once.
    PyObject *Connector_SubscribeMetric(PyObject *, PyObject *args, PyObject *kwds);

    // Return BATCH wrapped in a new Python Batch, which owns it from then on and
    // deletes it when Python frees it; or NULL with an exception set, and BATCH
    // deleted.
    PyObject *NewBatch(pyx2::FBatch &batch);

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

    // Fail WRITE with TEXT: its open was refused, a publish was rejected, or the
    // gateway closed the stream.  Every later publish raises TEXT.
    void WriteFail(pyx2::FWrite &write, algo::strptr text);

    // An answer MSG to the open of WRITE.  The first names the stream, its write
    // handle and the position the first publish takes.  A later one is the library
    // opening the stream again, with a new handle, and publishing goes on there.  An
    // append writer numbers its own records, so an answer whose eof stands below the
    // next position means records it published into the outage reached no
    // sequencer: the stream would read as whole and hold a hole, so the writer fails.
    // A sync that was out is sent again, since its answer went with the old session.
    void WriteOpenAnswer(pyx2::FWrite &write, x2::GUOpenStreamResponseMsg &msg);

    // The open of WRITE ended, with RETCODE and TEXT when the gateway refused it.  An
    // open that answered with no stream fails the writer.
    void WriteOpenEnd(pyx2::FWrite &write, i32 retcode, algo::strptr text);

    // The connection CONN dropped.  An acked publish that went out on it gets no
    // answer now, so every acked writer whose stream rides CONN moves the answers it
    // still waits for to nlost.  A writer whose stream rides another connection
    // keeps them, since that connection still answers.  The library reports the
    // drop of the control and pinned connections alone, so a writer on a placement
    // connection that drops keeps its pending answers, and the app judges them by
    // a deadline of its own, as pyx2bench does.
    void WriteDisconnect(pyx2::FDb &db, lib_x2cli::FConn &conn);

    // Release WRITE: end its open, which closes the stream on the gateway, and delete
    // it.  Records it published and the main loop has not sent yet still go out.
    void WriteRelease(pyx2::FWrite &write);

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
    // answer (npending).  Once the out-buffers hold more than 64 kilobytes, one pass
    // of the main loop sends them; above a megabyte, the publish waits for them to
    // drain.  The writer counts the seconds each wait took (wait_credit, wait_out).
    bool Publish(pyx2::FWrite &write, ams::MsgHeader &msg);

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
    // whether or not it exists.  A keyed index over the stream serves the record by
    // its key, and Rec.field('@key') reads the key back.  Return NULL with TypeError
    // raised when KEY or VALUE is neither bytes nor str.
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
