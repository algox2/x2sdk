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
// Target: napix2 (so) -- Node-API addon: an X2 client built on lib_x2cli, run from libuv
// Exceptions: yes
// Header: include/napix2.h
//

#include "include/gen/napix2_gen.h"
#include "include/gen/napix2_gen.inl.h"
#include "include/lib_ams.h"
#include "include/lib_x2prot.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2cli.h"

namespace napix2 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/napix2/admin.cpp
    //

    // createKeyedStream(path, timeout): create the keyed stream PATH, which holds a keyed
    // index from its first record.  A stream that exists is no error for a token that may
    // create, and keeps the index it has.
    napi_value JsCreateKeyedStream(napi_env env, napi_callback_info info);

    // createStream(path, timeout): create the stream PATH.  A stream that exists is
    // no error for a token that may create.
    napi_value JsCreateStream(napi_env env, napi_callback_info info);

    // createDir(path, timeout): create the directory PATH, which holds streams.
    napi_value JsCreateDir(napi_env env, napi_callback_info info);

    // createPart(path, npart, timeout): create the directory PATH holding NPART
    // partition streams, which a directory open reads as one partitioned stream.
    // NPART is a whole number from 0 to 2^32-1.
    napi_value JsCreatePart(napi_env env, napi_callback_info info);

    // aclAdd(path, user, perm, timeout): set the rule of principal USER on PATH to
    // PERM, which adds bits with + and takes them away with -, as "+rw" or "-c".
    napi_value JsAclAdd(napi_env env, napi_callback_info info);

    // aclDel(path, user, timeout): remove the rule of principal USER from PATH.
    napi_value JsAclDel(napi_env env, napi_callback_info info);

    // subscribeMetric(regx, rate): subscribe to the metrics whose names match REGX,
    // '%' by default, from every node of the gateway set, coalesced to RATE reports a
    // second, 1 by default, and return a Reader of the definitions and updates.  Each
    // record is one x2 metric message; its data is the whole message.  A process
    // subscribes once.
    napi_value JsSubscribeMetric(napi_env env, napi_callback_info info);

    // -------------------------------------------------------------------
    // cpp/napix2/ckpt.cpp
    //

    // Make this process a checkpoint reader: CUT is the cut entry every resume asks for
    // its cut, STATE the stream the snapshots go to, INPUTS and OUTPUTS the streams it
    // reads and emits to, one per row, in the order emit numbers the outputs.
    // lib_x2cli takes it all before the connection starts.  CkptInit installs handlers
    // of SIGINT and SIGTERM; Node's own handling of both is put back, and ckptStop(),
    // from a process.on('SIGTERM') handler, stops a run.
    void CkptSetup(algo::strptr cut, algo::strptr state, algo_lib::FTxttbl &inputs, algo_lib::FTxttbl &outputs);

    // Drop the callbacks of the run that ended, so the program may run again only
    // after a restart, and stop the resume in place.
    void CkptRunEnd(napi_env env);

    // ckptRun({onInput, onSnap, onState, onReset}): run the checkpoint reader until
    // ckptStop() or a SIGTERM stops it, and return a promise that resolves then, and
    // rejects with what a callback threw or when the connection ends.  onInput gets
    // each input record and may emit on the outputs (emit and its forms) and take a
    // checkpoint (checkpoint); onSnap publishes the state (publishSnap); onState gets
    // each record of the snapshot a resume reads back, before the first input; onReset
    // empties the state.  With onReset, a reader that loses its connection resumes from
    // its cut in the same process; without it, the loss ends the run.  The sequence
    // begins with the run (CkptArm), so no record is read before the callbacks are in
    // place, and a process runs one reader once.
    napi_value JsCkptRun(napi_env env, napi_callback_info info);

    // ckptStop(): ask the running checkpoint reader to stop, as a SIGTERM does: the
    // library takes no checkpoint, lets a held cut go out, and then ckptRun's promise
    // resolves.  Call it from a process.on('SIGTERM') handler; before connect() it does
    // nothing.
    napi_value JsCkptStop(napi_env env, napi_callback_info);

    // emit(data, out): emit DATA, a string or a Uint8Array, as a raw message on output
    // OUT, an index into the outputs connect() named, 0 by default.  Only onInput emits.
    napi_value JsEmit(napi_env env, napi_callback_info info);

    // emitJson(text, out): emit TEXT, one JSON value, as an x2 JSON message on OUT.
    napi_value JsEmitJson(napi_env env, napi_callback_info info);

    // emitKeyed(key, value, out): emit VALUE under KEY as an x2 keyed record on OUT, so
    // a keyed index over the output serves it by its key; a VALUE of null emits the
    // record that deletes KEY.
    napi_value JsEmitKeyed(napi_env env, napi_callback_info info);

    // emitMsg(msg, out): emit MSG, the bytes of one framed x2 message, on OUT as it is.
    napi_value JsEmitMsg(napi_env env, napi_callback_info info);

    // publishSnap(data): publish DATA, a string or a Uint8Array, as one record of the
    // snapshot being written.  Only onSnap publishes, once per record the state takes.
    napi_value JsPublishSnap(napi_env env, napi_callback_info info);

    // checkpoint(): take a checkpoint now.  The library calls onSnap for the state, and
    // records the cut naming it beside the position each input has reached, which is
    // the record onInput is on.  Only onInput asks, so the snapshot holds the state
    // after the records before it and that one.
    napi_value JsCheckpoint(napi_env env, napi_callback_info);

    // -------------------------------------------------------------------
    // cpp/napix2/loop.cpp
    //

    // Set the timer to the loop's next wake time: at once when the last pass asked for
    // another, or JavaScript asked for one since that pass began (PassSoon); never when
    // the loop holds no timer; else at wake_at.  The ask from JavaScript wins, since a
    // continuation that Settle ran after the pass queued work the pass never saw.
    void ArmTimer();

    // Callback step that overrides algo_lib's giveup_time, the last of every pass: the
    // outer event loop owns the waiting, so deliver the i/o the queue holds now
    // (algo_lib::IohookPoll) whenever algo_lib's step would wait on it (an iohook, or a
    // die-with watch while a step has work pending), and record in wake_at when the loop
    // next has work.  That is the clock when an event arrived, since its handling may
    // want another pass, as the waiting step does after an i/o wait; else the earliest
    // deadline the steps of the pass set in next_loop, from the limit the generated
    // MainLoop set it to.  Then set next_loop to the limit, so MainLoop ends after this
    // one pass and libuv does the waiting.
    //     (user-implemented function, prototype is in amc-generated header)
    // void giveup_time_Step(); // dmmeta.fstep:napix2.FDb.giveup_time

    // Hold the Node event loop open while REF is true: a JavaScript caller waits on the
    // connector.  With REF false a program that waits on nothing exits.
    void LoopRefSet(bool ref);

    // Stop driving the main loop, which lib_x2cli asked to end.  The connection has
    // ended for good.
    void LoopStop();

    // Run one pass of the main loop without waiting, hand its results to JavaScript,
    // and set the timer for the next pass, or stop when the pass ended at a lowered
    // limit.  A library error ends the connection: lib_x2cli threw from a step, and
    // the state it left is not one the next pass may run on.  Once the connection has
    // ended, no pass runs, and every wait decides at once: a continuation that Settle
    // ran may have made a new wait, so Settle runs again until none is left.  Before
    // each pass, a leave that close() asked for goes ahead once the writers drained
    // (lib_x2cli::LeaveMaybe), and the input is held while the reads hold readbuf
    // bytes untaken (lib_x2cli::ReadHoldUpdate).  After the pass, LeaveMaybe runs
    // again before Settle: the close wait's deadline is the leave's, and its timehook
    // fires inside the pass, so at the timeout the leave goes ahead before close()
    // resolves; a leave there asks for the pass that sends it and ends the loop.
    void Pass();

    // libuv callback: algo_lib's descriptor is readable, or holds an error.
    void OnPoll(uv_poll_t *, int, int);

    // libuv callback: the loop's wake time has come.
    void OnTimer(uv_timer_t *);

    // Node's cleanup hook of the environment, which runs as Node tears it down at
    // exit: stop driving the loop, since a pass would settle promises in an
    // environment that is going away.  Finalizers that run during the teardown then
    // ask for no pass.
    void EnvCleanup(void *);

    // Ask for a pass on the next turn of the Node event loop, after a JavaScript call
    // queued work for a step (a connect, a close, a publish).  The ask holds through the
    // ArmTimer of a pass that is running (pass_soon).  Once Node tears the environment
    // down, no pass is asked for (EnvCleanup).
    void PassSoon();

    // Start driving the main loop from ENV's libuv loop: set an unbounded limit, watch
    // algo_lib's descriptor for reading, and ask for a first pass.  Return false, with
    // the error set, when Node gives no loop or libuv refuses the descriptor.
    bool LoopStart(napi_env env);

    // -------------------------------------------------------------------
    // cpp/napix2/napix2.cpp
    //

    // Throw a JavaScript Error with TEXT in ENV, and return NULL, which a Node-API
    // callback returns to say that it threw.
    napi_value ThrowError(napi_env env, algo::strptr text);

    // Read VALUE, a JavaScript string, into OUT as UTF-8.  Return false when VALUE is
    // no string, or longer than a cstring holds.
    bool GetStr(napi_env env, napi_value value, algo::cstring &out);

    // Read the number property NAME of the JavaScript object OBJ into OUT, as
    // GetStrProp reads a string; a value outside LO..HI is an error.
    bool GetNumProp(napi_env env, napi_value obj, const char *name, double lo, double hi, double &out);

    // Read the property NAME of OBJ, an array of strings, into OUT, one string each.
    // A missing or undefined property leaves OUT empty.  Return false with the error
    // set when it is no array of strings.
    bool GetStrArrayProp(napi_env env, napi_value obj, const char *name, algo_lib::FTxttbl &out);

    // Read the string property NAME of the JavaScript object OBJ into OUT.  A missing
    // or undefined property leaves OUT as it is; a property of another type is an
    // error.  Return false with the error set in napix2::_db.error.
    bool GetStrProp(napi_env env, napi_value obj, const char *name, algo::cstring &out);

    // Read the boolean property NAME of the JavaScript object OBJ into OUT, as
    // GetStrProp reads a string.
    bool GetBoolProp(napi_env env, napi_value obj, const char *name, bool &out);

    // Read the first argument of INFO, a number of seconds, into the clock value
    // DEADLINE at which a wait ends; DFLT_SECS when the argument is missing or
    // undefined, and no deadline when DFLT_SECS is negative.  Return false with the
    // error set when the argument is not a number.
    bool GetDeadlineArg(napi_env env, napi_callback_info info, double dflt_secs, algo::SchedTime &deadline);

    // Read VALUE, a number of seconds or NULL or undefined, into the clock value
    // DEADLINE at which a wait ends: DFLT_SECS when VALUE is missing, and no deadline
    // when DFLT_SECS is negative.  Return false when VALUE is no number, or is negative,
    // not finite or above 10^9 seconds, so the conversion to clocks stays in range.
    bool GetSecs(napi_env env, napi_value value, double dflt_secs, algo::SchedTime &deadline);

    // Make a wait for KIND, ending at DEADLINE (none when zero), for a JavaScript
    // caller: a promise, returned as OUT_PROMISE, whose deferred is the wait's token.
    // Return the wait, or NULL when Node refuses the promise.
    lib_x2cli::FWait *WaitMake(napi_env env, lib_x2cli::WaitKind kind, algo::SchedTime deadline, napi_value &out_promise);

    // Make the promise of a wait, returned as OUT_PROMISE, and return its deferred as
    // the wait's token, or 0 when Node refuses.  HOLDER, a Reader or Writer object or
    // NULL, stays alive until the wait settles (SettleCb), so a caller that awaits
    // next() on a Reader it holds nowhere else gets its batch.
    u64 WaitPromise(napi_env env, napi_value holder, napi_value &out_promise);

    // A wait was made: hold Node's loop open and ask for a pass, which decides it.
    void WaitStarted();

    // Return true when no checkpoint callback runs (lib_x2cli::FDb.in_ckptcall); else
    // throw in ENV that WHAT is refused there and return false.  The callback runs
    // inside a step of the main loop, so a call that opens, closes, publishes, waits or
    // sends a command would change the library's records in the middle of that step
    // (rule agents.step).  The callback may emit, publish its snapshot and ask for a
    // checkpoint.
    bool CheckOutsideCkptcallMaybe(napi_env env, algo::strptr what);

    // Set property NAME of OBJ to VALUE.
    void SetProp(napi_env env, napi_value obj, const char *name, napi_value value);

    // Return true while the addon owes JavaScript something: a wait is pending, a
    // writer holds publishes or owes a flush, or a leave waits for them.  The Node
    // loop stays open while it is true, so a program that publishes and returns has
    // its records sent before the process exits.
    bool LoopBusyQ();

    // Hand the results of a pass to JavaScript: settle each wait the pass decided
    // (lib_x2cli::WaitDecide, then SettleCb).  The settles run inside a callback scope,
    // so Node runs the promises' continuations when Settle returns, as it does after
    // any callback.  Then the Node loop is held open while any wait is left.
    void Settle();

    // Wire this module into lib_x2cli, which Load has initialized.  A handler's wake
    // needs no hook: every pass ends after one run of the steps, and Settle decides the
    // waits after it.  A decided wait settles its promise in SettleCb.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:napix2

    // -------------------------------------------------------------------
    // cpp/napix2/read.cpp
    //

    // Return message MSG, which ENTRY describes, as a JavaScript record: seq and
    // partSeq, its positions on the stream and its partition; seqTime, the sequencer's
    // clock, and eventTime, the message's event time, in nanoseconds; stream, STREAM, the
    // name of the stream it came from, or null for a metric (STREAM NULL); type, the
    // message's type number; and data, a Buffer holding the body a program reads
    // (lib_x2cli::GetMsgData), the one copy of the message.  The numbers that may pass
    // 2^53 are BigInts.
    napi_value RecordValue(napi_env env, lib_x2cli::Entry &entry, ams::MsgHeader &msg, algo::cstring *stream);

    // Return what a decided batch wait on READ resolves with: the batch it took, as an
    // array of records, freeing the batch; or null when the read has ended and every
    // record was taken.
    napi_value BatchValue(napi_env env, lib_x2cli::FRead &read);

    // Return what a decided open wait on READ resolves with: an object that maps each
    // stream the open answered with to its eof at the open, a BigInt.
    napi_value OpenValue(napi_env env, lib_x2cli::FRead &read);

    // Return a new JavaScript Reader that holds READ, and ask for the pass that sends
    // its open; or release READ and return NULL with an Error thrown when Node refuses.
    napi_value ReaderMake(napi_env env, lib_x2cli::FRead &read);

    // Define the Reader class in ENV and keep a reference to it for read().  Return
    // false when Node refuses.
    bool ReaderClassDefine(napi_env env);

    // read(spec, opts): read the streams SPEC names and return a Reader.  SPEC is
    // name[@range] as x2read takes it: a bare name reads from the beginning and
    // follows, name@0..eof reads what the stream holds at the open and ends,
    // name@eof.. follows new records only; or a key address, name[key] and the other
    // forms x2read takes.  OPTS.acklevel is the acklevel the fetch asks for, 1 by
    // default, 0 for the live edge.  The open goes out on the next pass.
    napi_value JsRead(napi_env env, napi_callback_info info);

    // keyEncode(key): the text a key address's bracket holds for KEY, as lib_x2prot::KeyEncode
    // writes it, so a key that holds `%`, `]` or a control byte reads as itself and never as
    // a prefix or a malformed address.  A caller builds `stream[${keyEncode(k)}]`.
    napi_value JsKeyEncode(napi_env env, napi_callback_info info);

    // -------------------------------------------------------------------
    // cpp/napix2/write.cpp
    //

    // Copy the bytes of VALUE, a string or a Uint8Array (a Buffer is one), into
    // SCRATCH, as UTF-8 for a string.  The copy is read once, so a Uint8Array over a
    // SharedArrayBuffer that a worker rewrites cannot change a frame between its check
    // and its use.  Return false when VALUE is neither, or 2 GiB or more.
    bool GetBytes(napi_env env, napi_value value, algo::cstring &scratch);

    // Define the Writer class in ENV and keep a reference to it for write().  Return
    // false when Node refuses.
    bool WriterClassDefine(napi_env env);

    // write(path, opts): open PATH for publishing and return its Writer.  OPTS.mode is
    // 'lane' (the default), where many writers publish and the partition appender
    // merges them, or 'append', where this writer numbers its records and the gateway
    // drops a repeat.  OPTS.ack sends each publish as one the gateway acks, which
    // stats() counts; it takes the lane mode.  The open goes out on the next pass, and
    // publishes wait in the writer until it answers.
    napi_value JsWrite(napi_env env, napi_callback_info info);
}
