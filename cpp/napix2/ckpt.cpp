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
// Source: cpp/napix2/ckpt.cpp
//
// The checkpoint reader in Node: connect() with cut, state, inputs and outputs
// makes one, and ckptRun() runs it with four JavaScript callbacks.  lib_x2cli
// runs the sequence (cpp/lib_x2cli/ckpt.cpp) and asks the app through its four
// hooks h_ckpt_input, h_ckpt_state, h_ckpt_snap and h_ckpt_reset; napix2 sets them,
// and each hook calls its callback inside the pass, on the JavaScript thread.  The
// call is answered before the library goes on: onInput reads one input record and
// may emit and ask for a checkpoint, onSnap publishes the state, onState restores
// one state record, onReset empties the state.  So a callback runs synchronously.
// A callback that throws or returns a promise fails the sequence: no checkpoint
// may count the record it failed on, and ckptRun's promise rejects with what it
// threw, or with a napix2.ckpt error.  The program then restarts, and resumes from
// its last checkpoint.

#include "include/algo.h"
#include "include/napix2.h"


#include <signal.h>

// -----------------------------------------------------------------------------

// A function that returns undefined: the rejection handler CallCallback gives a
// promise that a callback returned.
static napi_value Ignore(napi_env, napi_callback_info) {
    return NULL;
}

// A callback returned PROMISE, which the library never awaits: give it a rejection
// handler, so its rejection does not end the process as an unhandled one, and
// return the error that fails the run.
static napi_value RefusePromise(napi_env env, napi_value promise) {
    napi_value fn = NULL;
    napi_value ignore = NULL;
    napi_value res = NULL;
    napi_value err = NULL;
    napi_value msg = NULL;
    if (napi_get_named_property(env, promise, "catch", &fn) == napi_ok
        && napi_create_function(env, "ignore", NAPI_AUTO_LENGTH, Ignore, NULL, &ignore) == napi_ok) {
        napi_call_function(env, promise, fn, 1, &ignore, &res);
    }
    napi_create_string_utf8(env, "napix2.ckpt: a checkpoint callback returned a promise; each callback runs synchronously", NAPI_AUTO_LENGTH, &msg);
    napi_create_error(env, NULL, msg, &err);
    return err;
}

// Call the callback FN, which REF holds, with ARG, or with no argument when ARG is
// NULL, as Node calls a callback from native code (napi_make_callback, with the
// global object as its receiver, since the receiver must be an object), and return
// true; or false when it threw or returned a promise (an async function's failure
// is a rejected promise), keeping the first error of the run's callbacks for the
// run's promise.  While FN runs it is the callback that emit, publishSnap and
// checkpoint test for (c_cb_cur), and a call that opens, closes, publishes, waits
// or sends a command is refused (lib_x2cli::FDb.in_ckptcall,
// CheckOutsideCkptcallMaybe).  onSnap runs inside the onInput that asked for a
// checkpoint, so both are put back after the call.
static bool CallCallback(napi_env env, napi_ref ref, napi_value fn, napi_value arg) {
    napi_value recv = NULL;
    napi_value res = NULL;
    napi_value err = NULL;
    napi_get_global(env, &recv);
    napi_ref outer = napix2::_db.c_cb_cur;
    bool outer_in = lib_x2cli::_db.in_ckptcall;
    napix2::_db.c_cb_cur = ref;
    lib_x2cli::_db.in_ckptcall = true;
    napi_status status = napi_make_callback(env, napix2::_db.async, recv, fn, arg ? 1 : 0, arg ? &arg : NULL, &res);
    lib_x2cli::_db.in_ckptcall = outer_in;
    napix2::_db.c_cb_cur = outer;
    // a throw leaves its exception pending whatever the status says, and a pending
    // exception would fail every later Node-API call of the pass
    bool threw = false;
    bool promise = false;
    napi_is_exception_pending(env, &threw);
    if (threw) {
        (void)napi_get_and_clear_last_exception(env, &err);
    } else if (status == napi_ok && res && napi_is_promise(env, res, &promise) == napi_ok && promise) {
        err = RefusePromise(env, res);
    }
    if (err && !napix2::_db.c_ckpt_error) {
        napi_create_reference(env, err, 1, &napix2::_db.c_ckpt_error);
    }
    return status == napi_ok && !threw && !promise;
}

// Call the callback REF of the running run inside a handle scope, with MSG as a
// record object when MSG is given: the message at position SEQ of the stream
// lib_x2cli is dispatching (FCkpt.c_cur), at partition position PART_SEQ (0 for
// none), sequenced at SEQ_TIME and produced at EVENT_TIME.  The record's Buffer is the one copy of the message.  A callback that
// failed, or none, fails the sequence (lib_x2cli::CkptFail), so no checkpoint counts
// a record no callback read; the sequence begins only once ckptRun armed it (CkptArm).
static void CallHook(napi_ref ref, ams::MsgHeader *msg, u64 seq, u64 part_seq, algo::UnTime seq_time, algo::UnTime event_time) {
    napi_env env = napix2::_db.env;
    napi_handle_scope hscope = NULL;
    napi_value fn = NULL;
    napi_value arg = NULL;
    napi_open_handle_scope(env, &hscope);
    if (msg) {
        lib_x2cli::FCkptstream *cur = lib_x2cli::_db.c_ckpt->c_cur;
        lib_x2cli::Entry entry;
        entry.stream_id = cur ? cur->stream_id : x2::StreamId();
        entry.seq = seq;
        entry.part_seq = part_seq;
        entry.seq_time = seq_time;
        entry.event_time = event_time;
        entry.msglen = msg->length;
        entry.nmsg = 1;
        arg = napix2::RecordValue(env, entry, *msg, cur ? &cur->name : NULL);
    }
    bool ok = ref && napi_get_reference_value(env, ref, &fn) == napi_ok && fn;
    ok = ok && CallCallback(env, ref, fn, arg);
    napi_close_handle_scope(env, hscope);
    if (!ok) {
        lib_x2cli::CkptFail();
        lib_x2cli::Wake();
    }
}

// h_ckpt_input hook: hand the input record MSG to onInput, at its position
// lib_x2cli::CkptInputSeq.
static void InputHook(napix2::FDb &, ams::MsgHeader &msg) {
    lib_x2cli::FCkpt &ckpt = *lib_x2cli::_db.c_ckpt;
    u64 seq = lib_x2cli::CkptInputSeq();
    if (lib_x2cli::CkptLiveQ()) {
        CallHook(napix2::_db.c_cb_input, &msg, seq, lib_x2cli::CkptPartSeq(), ckpt.seq_time, ckpt.event_time);
    }
}

// h_ckpt_state hook: hand one record MSG of the snapshot a predecessor wrote to
// onState, which restores the state from it.
static void StateHook(napix2::FDb &, ams::MsgHeader &msg) {
    if (lib_x2cli::CkptLiveQ()) {
        CallHook(napix2::_db.c_cb_state, &msg, 0, 0, algo::UnTime(), algo::UnTime());
    }
}

// h_ckpt_snap hook: ask onSnap for the state, which it publishes with publishSnap.
// A callback that failed fails the session, and the library leaves the snapshot
// without a cut naming it.
static void SnapHook(napix2::FDb &, lib_x2cli::FCkptstream &) {
    CallHook(napix2::_db.c_cb_snap, NULL, 0, 0, algo::UnTime(), algo::UnTime());
}

// h_ckpt_reset hook: ask onReset to empty the state, at the start of a resume that
// the reader runs in place after it lost its connection.  ckptRun sets the hook
// only for a run that gave onReset.
static void ResetHook(napix2::FDb &, lib_x2cli::FCkpt &) {
    CallHook(napix2::_db.c_cb_reset, NULL, 0, 0, algo::UnTime(), algo::UnTime());
}

// Make this process a checkpoint reader: CUT is the cut entry every resume asks for
// its cut, STATE the stream the snapshots go to, INPUTS and OUTPUTS the streams it
// reads and emits to, one per row, in the order emit numbers the outputs.
// lib_x2cli takes it all before the connection starts.  CkptInit installs handlers
// of SIGINT and SIGTERM; Node's own handling of both is put back, and ckptStop(),
// from a process.on('SIGTERM') handler, stops a run.
void napix2::CkptSetup(algo::strptr cut, algo::strptr state, algo_lib::FTxttbl &inputs, algo_lib::FTxttbl &outputs) {
    struct sigaction sigint;
    struct sigaction sigterm;
    (void)sigaction(SIGINT, NULL, &sigint);
    (void)sigaction(SIGTERM, NULL, &sigterm);
    lib_x2cli::CkptInit(cut, state);
    (void)sigaction(SIGINT, &sigint, NULL);
    (void)sigaction(SIGTERM, &sigterm, NULL);
    lib_x2cli::h_ckpt_input_Set2(napix2::_db, InputHook);
    lib_x2cli::h_ckpt_state_Set2(napix2::_db, StateHook);
    lib_x2cli::h_ckpt_snap_Set2(napix2::_db, SnapHook);
    ind_beg(algo_lib::txttbl_c_txtrow_curs, row, inputs) {
        (void)lib_x2cli::CkptAddInput(algo_lib::c_txtcell_Find(row, 0)->text);
    }ind_end;
    ind_beg(algo_lib::txttbl_c_txtrow_curs, row, outputs) {
        lib_x2cli::CkptOutput(algo_lib::c_txtcell_Find(row, 0)->text);
    }ind_end;
}

// Drop the callbacks of the run that ended, so the program may run again only
// after a restart, and stop the resume in place.
void napix2::CkptRunEnd(napi_env env) {
    napi_ref *refs[] = {&napix2::_db.c_cb_input, &napix2::_db.c_cb_snap, &napix2::_db.c_cb_state, &napix2::_db.c_cb_reset};
    for (napi_ref *ref : refs) {
        if (*ref) {
            napi_delete_reference(env, *ref);
            *ref = NULL;
        }
    }
    lib_x2cli::h_ckpt_reset_Set0(NULL);
}

// Read the function property NAME of OBJ into OUT as a strong reference, NULL when
// it is missing or undefined.  Return false when it is no function.
static bool GetFnProp(napi_env env, napi_value obj, const char *name, napi_ref &out) {
    bool has = false;
    napi_value value = NULL;
    napi_valuetype type = napi_undefined;
    bool ok = napi_has_named_property(env, obj, name, &has) == napi_ok;
    if (ok && has) {
        ok = napi_get_named_property(env, obj, name, &value) == napi_ok
            && napi_typeof(env, value, &type) == napi_ok
            && (type == napi_function || type == napi_undefined);
    }
    if (ok && has && type == napi_function) {
        ok = napi_create_reference(env, value, 1, &out) == napi_ok;
    }
    return ok;
}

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
napi_value napix2::JsCkptRun(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    napi_value ret = NULL;
    napi_valuetype type = napi_undefined;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = argc >= 1 && napi_typeof(env, argv[0], &type) == napi_ok && type == napi_object;
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    if (!napix2::CheckOutsideCkptcallMaybe(env, "ckptRun")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (!ckpt) {
        ret = napix2::ThrowError(env, "napix2.ckpt: the process reads no checkpoint; connect with cut, state, inputs and outputs");
    } else if (napix2::_db.c_cb_input) {
        ret = napix2::ThrowError(env, "napix2.ckpt: ckptRun is running already");
    } else if (!lib_x2cli::CkptLiveQ()) {
        ret = napix2::ThrowError(env, "napix2.ckpt: a callback of this reader failed; restart the program, which resumes from its last checkpoint");
    } else if (ckpt->sig_stop || lib_x2cli::_db.ckpt_armed) {
        ret = napix2::ThrowError(env, "napix2.ckpt: this reader ran once; restart the program, which resumes from its last checkpoint");
    } else {
        ok = ok && GetFnProp(env, argv[0], "onInput", napix2::_db.c_cb_input);
        ok = ok && GetFnProp(env, argv[0], "onSnap", napix2::_db.c_cb_snap);
        ok = ok && GetFnProp(env, argv[0], "onState", napix2::_db.c_cb_state);
        ok = ok && GetFnProp(env, argv[0], "onReset", napix2::_db.c_cb_reset);
        ok = ok && napix2::_db.c_cb_input && napix2::_db.c_cb_snap && napix2::_db.c_cb_state;
        lib_x2cli::FWait *wait = ok ? napix2::WaitMake(env, lib_x2cli::WaitKind(lib_x2cli_WaitKind_ckpt), algo::SchedTime(), ret) : NULL;
        if (!ok) {
            napix2::CkptRunEnd(env);
            ret = napix2::ThrowError(env, "napix2.arg: ckptRun takes {onInput, onSnap, onState, onReset}, functions, onReset optional");
        } else if (!wait) {
            napix2::CkptRunEnd(env);
            ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
        } else {
            // the library resumes in place only while a reset hook is installed
            if (napix2::_db.c_cb_reset) {
                lib_x2cli::h_ckpt_reset_Set2(napix2::_db, ResetHook);
            }
            lib_x2cli::CkptArm();
            napix2::PassSoon();
        }
    }
    return ret;
}

// ckptStop(): ask the running checkpoint reader to stop, as a SIGTERM does: the
// library takes no checkpoint, lets a held cut go out, and then ckptRun's promise
// resolves.  Call it from a process.on('SIGTERM') handler; before connect() it does
// nothing.
napi_value napix2::JsCkptStop(napi_env env, napi_callback_info) {
    napi_value ret = NULL;
    if (lib_x2cli::_db.made) {
        lib_x2cli::CkptStop();
        napix2::PassSoon();
    }
    napi_get_undefined(env, &ret);
    return ret;
}

// Return true when callback REF is the one running (c_cb_cur), else throw in ENV
// naming WHAT and the callback CB it is called from.
static bool CheckInCkptcallMaybe(napi_env env, napi_ref ref, algo::strptr what, algo::strptr cb) {
    bool ret = ref && napix2::_db.c_cb_cur == ref;
    if (!ret) {
        napix2::ThrowError(env, tempstr() << "napix2.ckpt: " << what << " is called from the " << cb << " callback of ckptRun");
    }
    return ret;
}

// Read the arguments of an emit form from INFO: NARG byte arguments into SCRATCH,
// a null second one as a key's delete when DEL may be, and the output index after
// them (0 by default).  Return the output, or NULL with an Error thrown.
static lib_x2cli::FCkptstream *GetEmitArgs(napi_env env, napi_callback_info info, algo::strptr what, size_t narg, algo::cstring *scratch, bool *del) {
    size_t argc = 3;
    napi_value argv[3] = {NULL, NULL, NULL};
    napi_valuetype type = napi_undefined;
    double out = 0;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = CheckInCkptcallMaybe(env, napix2::_db.c_cb_input, what, "onInput");
    bool isnull = del && argc >= 2 && napi_typeof(env, argv[1], &type) == napi_ok && type == napi_null;
    if (del) {
        *del = isnull;
    }
    for (size_t i = 0; ok && i < narg; i++) {
        ok = i < argc && ((isnull && i == 1) || napix2::GetBytes(env, argv[i], scratch[i]));
    }
    bool outok = ok && (argc <= narg || (napi_typeof(env, argv[narg], &type) == napi_ok
                                         && (type == napi_undefined || (napi_get_value_double(env, argv[narg], &out) == napi_ok
                                                                        && out >= 0 && out < 2147483648.0 && out == double(i32(out))))));
    lib_x2cli::FCkptstream *ret = outok ? lib_x2cli::CkptOut(i64(out)) : NULL;
    if (ok && !outok) {
        napix2::ThrowError(env, tempstr() << "napix2.arg: " << what << " takes bytes and an output index");
    } else if (outok && !ret) {
        napix2::ThrowError(env, tempstr() << "napix2.ckpt: no output " << out << "; the reader has " << lib_x2cli::c_ckptout_N());
    } else if (!ok && napix2::_db.c_cb_input && napix2::_db.c_cb_cur == napix2::_db.c_cb_input) {
        napix2::ThrowError(env, tempstr() << "napix2.arg: " << what << " takes a string, a Buffer or a Uint8Array");
    }
    return ret;
}

// Emit MSG on OUT, and return undefined; or throw when MSG is NULL, too large for
// one frame.  The record lands at the output's next position, which counts the
// records emitted, so a restart that reads input again emits each record at the
// position it had.
static napi_value EmitOut(napi_env env, lib_x2cli::FCkptstream *out, ams::MsgHeader *msg) {
    napi_value ret = NULL;
    if (out && !msg) {
        ret = napix2::ThrowError(env, "napix2.arg: the record is too large for one frame");
    } else if (out) {
        lib_x2cli::CkptEmit(out, msg);
        napi_get_undefined(env, &ret);
    }
    return ret;
}

// emit(data, out): emit DATA, a string or a Uint8Array, as a raw message on output
// OUT, an index into the outputs connect() named, 0 by default.  Only onInput emits.
napi_value napix2::JsEmit(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FCkptstream *out = GetEmitArgs(env, info, "emit", 1, scratch, NULL);
    return EmitOut(env, out, out ? lib_x2cli::FmtRaw(lib_x2cli::_db.msgbuf, scratch[0]) : NULL);
}

// emitJson(text, out): emit TEXT, one JSON value, as an x2 JSON message on OUT.
napi_value napix2::JsEmitJson(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FCkptstream *out = GetEmitArgs(env, info, "emitJson", 1, scratch, NULL);
    return EmitOut(env, out, out ? lib_x2cli::FmtJson(lib_x2cli::_db.msgbuf, scratch[0]) : NULL);
}

// emitKeyed(key, value, out): emit VALUE under KEY as an x2 keyed record on OUT, so
// a keyed index over the output serves it by its key; a VALUE of null emits the
// record that deletes KEY.
napi_value napix2::JsEmitKeyed(napi_env env, napi_callback_info info) {
    algo::cstring scratch[2];
    bool del = false;
    lib_x2cli::FCkptstream *out = GetEmitArgs(env, info, "emitKeyed", 2, scratch, &del);
    ams::MsgHeader *msg = !out ? NULL
        : del ? lib_x2cli::FmtKeyedDel(lib_x2cli::_db.msgbuf, scratch[0])
        : lib_x2cli::FmtKeyed(lib_x2cli::_db.msgbuf, scratch[0], scratch[1]);
    return EmitOut(env, out, msg);
}

// emitMsg(msg, out): emit MSG, the bytes of one framed x2 message, on OUT as it is.
napi_value napix2::JsEmitMsg(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FCkptstream *out = GetEmitArgs(env, info, "emitMsg", 1, scratch, NULL);
    napi_value ret = NULL;
    if (out && !lib_x2cli::MsgFrameQ(scratch[0])) {
        ret = napix2::ThrowError(env, "napix2.arg: the message is not one whole framed message, whose header length is its size");
    } else if (out) {
        ret = EmitOut(env, out, (ams::MsgHeader*)scratch[0].ch_elems);
    }
    return ret;
}

// publishSnap(data): publish DATA, a string or a Uint8Array, as one record of the
// snapshot being written.  Only onSnap publishes, once per record the state takes.
napi_value napix2::JsPublishSnap(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    napi_value ret = NULL;
    algo::cstring scratch;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    if (!CheckInCkptcallMaybe(env, napix2::_db.c_cb_snap, "publishSnap", "onSnap")) {
        // the call threw
    } else if (argc < 1 || !napix2::GetBytes(env, argv[0], scratch)) {
        ret = napix2::ThrowError(env, "napix2.arg: publishSnap takes a string, a Buffer or a Uint8Array");
    } else if (ams::MsgHeader *msg = lib_x2cli::FmtRaw(lib_x2cli::_db.msgbuf, scratch)) {
        lib_x2cli::CkptPublishSnap(msg);
        napi_get_undefined(env, &ret);
    } else {
        ret = napix2::ThrowError(env, "napix2.arg: the record is too large for one frame");
    }
    return ret;
}

// checkpoint(): take a checkpoint now.  The library calls onSnap for the state, and
// records the cut naming it beside the position each input has reached, which is
// the record onInput is on.  Only onInput asks, so the snapshot holds the state
// after the records before it and that one.
napi_value napix2::JsCheckpoint(napi_env env, napi_callback_info) {
    napi_value ret = NULL;
    if (CheckInCkptcallMaybe(env, napix2::_db.c_cb_input, "checkpoint", "onInput")) {
        lib_x2cli::CkptNow();
        napi_get_undefined(env, &ret);
    }
    return ret;
}
