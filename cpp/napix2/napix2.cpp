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
// Source: cpp/napix2/napix2.cpp
//
// The module and the connector: lib_x2cli loaded into Node.  A process holds one
// connector, since lib_x2cli is one instance per process.  connect() starts the
// connection and returns at once; the main loop then runs from libuv (loop.cpp).
// A call that waits returns a promise, which Settle resolves or rejects after the
// pass of the loop that decides it.  No call blocks the JavaScript thread, and
// every library error reaches JavaScript as a thrown Error or a rejected promise,
// never as a C++ exception across the Node-API boundary.

#include "include/algo.h"
#include "include/napix2.h"

// -----------------------------------------------------------------------------

// Throw a JavaScript Error with TEXT in ENV, and return NULL, which a Node-API
// callback returns to say that it threw.
napi_value napix2::ThrowError(napi_env env, algo::strptr text) {
    napi_throw_error(env, NULL, Zeroterm(tempstr(text)));
    return NULL;
}

// Read VALUE, a JavaScript string, into OUT as UTF-8.  Return false when VALUE is
// no string, or longer than a cstring holds.
bool napix2::GetStr(napi_env env, napi_value value, algo::cstring &out) {
    napi_valuetype type = napi_undefined;
    size_t len = 0;
    bool ok = napi_typeof(env, value, &type) == napi_ok && type == napi_string
        && napi_get_value_string_utf8(env, value, NULL, 0, &len) == napi_ok
        && len < size_t(INT32_MAX);
    if (ok) {
        ch_RemoveAll(out);
        ch_Reserve(out, i32(len + 1));
        ok = napi_get_value_string_utf8(env, value, out.ch_elems, len + 1, &len) == napi_ok;
        out.ch_n = ok ? i32(len) : 0;
    }
    return ok;
}

// Read the number property NAME of the JavaScript object OBJ into OUT, as
// GetStrProp reads a string; a value outside LO..HI is an error.
bool napix2::GetNumProp(napi_env env, napi_value obj, const char *name, double lo, double hi, double &out) {
    bool has = false;
    napi_value value = NULL;
    napi_valuetype type = napi_undefined;
    bool ok = napi_has_named_property(env, obj, name, &has) == napi_ok;
    if (ok && has) {
        ok = napi_get_named_property(env, obj, name, &value) == napi_ok
            && napi_typeof(env, value, &type) == napi_ok;
    }
    if (ok && has && type == napi_number) {
        ok = napi_get_value_double(env, value, &out) == napi_ok && out >= lo && out <= hi;
    } else if (ok && has && type != napi_undefined) {
        ok = false;
    }
    if (!ok) {
        napix2::_db.error = tempstr() << "napix2.arg: option " << name << " is not a number from " << lo << " to " << hi;
    }
    return ok;
}

// Read the property NAME of OBJ, an array of strings, into OUT, one string each.
// A missing or undefined property leaves OUT empty.  Return false with the error
// set when it is no array of strings.
bool napix2::GetStrArrayProp(napi_env env, napi_value obj, const char *name, algo_lib::FTxttbl &out) {
    bool has = false;
    bool isarray = false;
    napi_value value = NULL;
    napi_valuetype type = napi_undefined;
    u32 n = 0;
    bool ok = napi_has_named_property(env, obj, name, &has) == napi_ok;
    if (ok && has) {
        ok = napi_get_named_property(env, obj, name, &value) == napi_ok
            && napi_typeof(env, value, &type) == napi_ok;
    }
    if (ok && has && type != napi_undefined) {
        ok = napi_is_array(env, value, &isarray) == napi_ok && isarray
            && napi_get_array_length(env, value, &n) == napi_ok;
        for (u32 i = 0; ok && i < n; i++) {
            napi_value item = NULL;
            algo::cstring text;
            ok = napi_get_element(env, value, i, &item) == napi_ok && napix2::GetStr(env, item, text);
            if (ok) {
                algo_lib::AddRow(out);
                algo_lib::AddCol(out, text);
            }
        }
    }
    if (!ok) {
        napix2::_db.error = tempstr() << "napix2.arg: option " << name << " is not an array of strings";
    }
    return ok;
}

// Read the string property NAME of the JavaScript object OBJ into OUT.  A missing
// or undefined property leaves OUT as it is; a property of another type is an
// error.  Return false with the error set in napix2::_db.error.
bool napix2::GetStrProp(napi_env env, napi_value obj, const char *name, algo::cstring &out) {
    bool has = false;
    napi_value value = NULL;
    napi_valuetype type = napi_undefined;
    bool ok = napi_has_named_property(env, obj, name, &has) == napi_ok;
    if (ok && has) {
        ok = napi_get_named_property(env, obj, name, &value) == napi_ok
            && napi_typeof(env, value, &type) == napi_ok;
    }
    if (ok && has && type == napi_string) {
        ok = napix2::GetStr(env, value, out);
    } else if (ok && has && type != napi_undefined) {
        ok = false;
    }
    if (!ok) {
        napix2::_db.error = tempstr() << "napix2.arg: option " << name << " is not a string";
    }
    return ok;
}

// Read the boolean property NAME of the JavaScript object OBJ into OUT, as
// GetStrProp reads a string.
bool napix2::GetBoolProp(napi_env env, napi_value obj, const char *name, bool &out) {
    bool has = false;
    napi_value value = NULL;
    napi_valuetype type = napi_undefined;
    bool ok = napi_has_named_property(env, obj, name, &has) == napi_ok;
    if (ok && has) {
        ok = napi_get_named_property(env, obj, name, &value) == napi_ok
            && napi_typeof(env, value, &type) == napi_ok;
    }
    if (ok && has && type == napi_boolean) {
        ok = napi_get_value_bool(env, value, &out) == napi_ok;
    } else if (ok && has && type != napi_undefined) {
        ok = false;
    }
    if (!ok) {
        napix2::_db.error = tempstr() << "napix2.arg: option " << name << " is not a boolean";
    }
    return ok;
}

// Read the first argument of INFO, a number of seconds, into the clock value
// DEADLINE at which a wait ends; DFLT_SECS when the argument is missing or
// undefined, and no deadline when DFLT_SECS is negative.  Return false with the
// error set when the argument is not a number.
bool napix2::GetDeadlineArg(napi_env env, napi_callback_info info, double dflt_secs, algo::SchedTime &deadline) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    bool ok = napi_get_cb_info(env, info, &argc, argv, NULL, NULL) == napi_ok
        && napix2::GetSecs(env, argc >= 1 ? argv[0] : NULL, dflt_secs, deadline);
    if (!ok) {
        napix2::_db.error = "napix2.arg: the timeout is not a number of seconds from 0 to 10^9";
    }
    return ok;
}

// Read VALUE, a number of seconds or NULL or undefined, into the clock value
// DEADLINE at which a wait ends: DFLT_SECS when VALUE is missing, and no deadline
// when DFLT_SECS is negative.  Return false when VALUE is no number, or is negative,
// not finite or above 10^9 seconds, so the conversion to clocks stays in range.
bool napix2::GetSecs(napi_env env, napi_value value, double dflt_secs, algo::SchedTime &deadline) {
    napi_valuetype type = napi_undefined;
    double secs = dflt_secs;
    bool ok = !value || napi_typeof(env, value, &type) == napi_ok;
    if (ok && value && type == napi_number) {
        ok = napi_get_value_double(env, value, &secs) == napi_ok && secs >= 0 && secs <= 1e9;
    } else if (ok && value && type != napi_undefined) {
        ok = false;
    }
    deadline = algo::SchedTime();
    if (ok && secs >= 0) {
        deadline = algo::SchedTime(algo::CurrSchedTime().value + algo::ToSchedTime(secs).value);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Make a wait for KIND, ending at DEADLINE (none when zero), for a JavaScript
// caller: a promise, returned as OUT_PROMISE, whose deferred is the wait's token.
// Return the wait, or NULL when Node refuses the promise.
lib_x2cli::FWait *napix2::WaitMake(napi_env env, lib_x2cli::WaitKind kind, algo::SchedTime deadline, napi_value &out_promise) {
    u64 token = napix2::WaitPromise(env, NULL, out_promise);
    lib_x2cli::FWait *ret = token ? &lib_x2cli::WaitMake(kind, deadline, token) : NULL;
    if (ret) {
        napix2::WaitStarted();
    }
    return ret;
}

// Make the promise of a wait, returned as OUT_PROMISE, and return its deferred as
// the wait's token, or 0 when Node refuses.  HOLDER, a Reader or Writer object or
// NULL, stays alive until the wait settles (SettleCb), so a caller that awaits
// next() on a Reader it holds nowhere else gets its batch.
u64 napix2::WaitPromise(napi_env env, napi_value holder, napi_value &out_promise) {
    napi_deferred deferred = NULL;
    napi_ref ref = NULL;
    bool ok = napi_create_promise(env, &deferred, &out_promise) == napi_ok
        && (!holder || napi_create_reference(env, holder, 1, &ref) == napi_ok);
    if (ok && ref) {
        napix2::FWaitref &waitref = napix2::waitref_Alloc();
        waitref.token = u64(deferred);
        waitref.ref = ref;
        vrfy_(napix2::waitref_XrefMaybe(waitref));
    }
    return ok ? u64(deferred) : 0;
}

// A wait was made: hold Node's loop open and ask for a pass, which decides it.
void napix2::WaitStarted() {
    napix2::LoopRefSet(true);
    napix2::PassSoon();
}

// Return true when no checkpoint callback runs (lib_x2cli::FDb.in_ckptcall); else
// throw in ENV that WHAT is refused there and return false.  The callback runs
// inside a step of the main loop, so a call that opens, closes, publishes, waits or
// sends a command would change the library's records in the middle of that step
// (rule agents.step).  The callback may emit, publish its snapshot and ask for a
// checkpoint.
bool napix2::CheckOutsideCkptcallMaybe(napi_env env, algo::strptr what) {
    bool ret = !lib_x2cli::_db.in_ckptcall;
    if (!ret) {
        napix2::ThrowError(env, tempstr() << "napix2.ckpt: " << what
                           << " is refused inside a checkpoint callback, which runs inside a step; "
                           << "a callback emits, publishes its snapshot and takes checkpoints");
    }
    return ret;
}

// Set property NAME of OBJ to VALUE.
void napix2::SetProp(napi_env env, napi_value obj, const char *name, napi_value value) {
    napi_set_named_property(env, obj, name, value);
}

// Settle the promise of WAIT, which lib_x2cli decided, in DB's environment: a wait
// for the login resolves true once a connection has logged in, false at its
// deadline, and rejects when the connection has ended; a wait for the close
// resolves once no connection is left, or at its deadline.  A writer's flush
// resolves with the stream's eof as a BigInt, and its room wait with true; at the
// deadline both resolve false.  A read's next resolves with its batch, an array of
// records, or null at the end (BatchValue), and its waitOpen with the streams the
// open answered with (OpenValue); at the deadline both resolve false.  A failed
// wait rejects with its reason; a failed checkpoint run with what the failed
// callback threw.  A checkpoint run's end drops its callbacks (CkptRunEnd).  The
// wait's hold on its Reader or Writer ends.
static void SettleCb(napix2::FDb &db, lib_x2cli::FWait &wait) {
    napi_env env = db.env;
    napi_deferred deferred = (napi_deferred)wait.token;
    napi_value value = NULL;
    if (wait.result == lib_x2cli_WaitResult_failed) {
        napi_value msg = NULL;
        napi_create_string_utf8(env, wait.err.ch_elems, size_t(wait.err.ch_n), &msg);
        napi_create_error(env, NULL, msg, &value);
        if (wait.kind == lib_x2cli_WaitKind_ckpt) {
            napix2::CkptRunEnd(env);
            if (napix2::_db.c_ckpt_error) {
                napi_get_reference_value(env, napix2::_db.c_ckpt_error, &value);
            }
        }
        napi_reject_deferred(env, deferred, value);
    } else {
        if (wait.kind == lib_x2cli_WaitKind_conn) {
            napi_get_boolean(env, wait.result == lib_x2cli_WaitResult_ok, &value);
        } else if (wait.kind == lib_x2cli_WaitKind_flush && wait.result == lib_x2cli_WaitResult_ok) {
            napi_create_bigint_uint64(env, wait.p_write->eof, &value);
        } else if (wait.kind == lib_x2cli_WaitKind_flush || wait.kind == lib_x2cli_WaitKind_room) {
            napi_get_boolean(env, wait.result == lib_x2cli_WaitResult_ok, &value);
        } else if (wait.kind == lib_x2cli_WaitKind_batch && wait.result == lib_x2cli_WaitResult_ok) {
            value = napix2::BatchValue(env, *wait.p_read);
        } else if (wait.kind == lib_x2cli_WaitKind_open && wait.result == lib_x2cli_WaitResult_ok) {
            value = napix2::OpenValue(env, *wait.p_read);
        } else if (wait.kind == lib_x2cli_WaitKind_batch || wait.kind == lib_x2cli_WaitKind_open) {
            napi_get_boolean(env, false, &value);
        } else if (wait.kind == lib_x2cli_WaitKind_ckpt) {
            napix2::CkptRunEnd(env);
            napi_get_undefined(env, &value);
        } else if (wait.kind == lib_x2cli_WaitKind_cmd) {
            napi_get_boolean(env, wait.result == lib_x2cli_WaitResult_ok, &value);
        } else {
            napi_get_undefined(env, &value);
        }
        napi_resolve_deferred(env, deferred, value);
    }
    if (napix2::FWaitref *waitref = napix2::ind_waitref_Find(wait.token)) {
        napi_delete_reference(env, waitref->ref);
        napix2::waitref_Delete(*waitref);
    }
}

// Return true while the addon owes JavaScript something: a wait is pending, a
// writer holds publishes or owes a flush, or a leave waits for them.  The Node
// loop stays open while it is true, so a program that publishes and returns has
// its records sent before the process exits.
bool napix2::LoopBusyQ() {
    return !lib_x2cli::zd_wait_EmptyQ() || lib_x2cli::WriteBusyQ()
        || (lib_x2cli::_db.leave_req && !lib_x2cli::_db.left);
}

// Hand the results of a pass to JavaScript: settle each wait the pass decided
// (lib_x2cli::WaitDecide, then SettleCb).  The settles run inside a callback scope,
// so Node runs the promises' continuations when Settle returns, as it does after
// any callback.  Then the Node loop is held open while any wait is left.
void napix2::Settle() {
    napi_env env = napix2::_db.env;
    napi_handle_scope hscope = NULL;
    napi_callback_scope cscope = NULL;
    napi_value resource = NULL;
    napi_open_handle_scope(env, &hscope);
    napi_create_object(env, &resource);
    napi_open_callback_scope(env, resource, napix2::_db.async, &cscope);
    lib_x2cli::WaitDecide();
    napi_close_callback_scope(env, cscope);
    napi_close_handle_scope(env, hscope);
    napix2::LoopRefSet(napix2::LoopBusyQ());
}

// -----------------------------------------------------------------------------

// Start the process's one connection to X2, from the options OPTS gives, as x2read
// takes them: gw (the gateways and their policy, as -gw; empty for the local
// instance's), user, root and token (who to authenticate as, as -user, -r and
// -token), proc (the -proc of a native-api userproc, which connects over its shm
// pair), tls (as -tlsconf), quiet (keep the library's connect lines off stderr) and
// in (the directory of the tables the libraries read, as -in), retry and backoff (the
// reconnect budget, as -conn_max_retry and -conn_backoff), and cut, state, inputs
// and outputs, which make a checkpoint reader (napix2::CkptSetup).  Return false with
// the error set when an option is wrong or the library refuses.
static bool Connect(napi_env env, napi_value opts) {
    algo::cstring gw;
    algo::cstring user;
    algo::cstring token;
    algo::cstring proc;
    algo::cstring tls;
    algo::cstring in;
    algo::cstring cut;
    algo::cstring state;
    algo_lib::FTxttbl inputs;
    algo_lib::FTxttbl outputs;
    in = "data";
    bool root = false;
    bool quiet = true;
    double retry = 6;
    double backoff = 10;
    bool ok = napix2::GetStrProp(env, opts, "gw", gw)
        && napix2::GetStrProp(env, opts, "user", user)
        && napix2::GetBoolProp(env, opts, "root", root)
        && napix2::GetStrProp(env, opts, "token", token)
        && napix2::GetStrProp(env, opts, "proc", proc)
        && napix2::GetStrProp(env, opts, "tls", tls)
        && napix2::GetBoolProp(env, opts, "quiet", quiet)
        && napix2::GetStrProp(env, opts, "in", in)
        && napix2::GetNumProp(env, opts, "retry", 0, 1e6, retry)
        && napix2::GetNumProp(env, opts, "backoff", 0, 86400, backoff)
        && napix2::GetStrProp(env, opts, "cut", cut)
        && napix2::GetStrProp(env, opts, "state", state)
        && napix2::GetStrArrayProp(env, opts, "inputs", inputs)
        && napix2::GetStrArrayProp(env, opts, "outputs", outputs);
    bool ckpt = ch_N(cut) > 0 || ch_N(state) > 0 || algo_lib::c_txtrow_N(inputs) > 0 || algo_lib::c_txtrow_N(outputs) > 0;
    if (ok && ckpt && (ch_N(cut) == 0 || ch_N(state) == 0 || algo_lib::c_txtrow_N(inputs) == 0)) {
        napix2::_db.error = "napix2.arg: a checkpoint reader names its cut, its state stream and its inputs";
        ok = false;
    } else if (ok && retry != double(u32(retry))) {
        napix2::_db.error = "napix2.arg: option retry is not a whole number";
        ok = false;
    }
    if (ok) {
        lib_x2cli::_db.make_failed = true;   // until the make below succeeds
        try {
            // the tables the libraries read, as an executable's -in loads them: the
            // TLS configurations among them
            vrfy(napix2::LoadTuplesMaybe(in, true), algo_lib::_db.errtext);
            lib_x2cli::Init();
            if (!ch_N(proc)) {
                lib_x2cli::InstallGwList(gw, lib_x2cli::TlsQ(tls), "0-0", "ext", false);
            }
            lib_x2cli::SetCred(user, root, token);
            lib_x2cli::_db.cmdline.tlsconf_name = tls;
            lib_x2cli::_db.cmdline.quiet        = quiet;
            lib_x2cli::_db.cmdline.conn_max_retry = u32(retry);
            lib_x2cli::_db.cmdline.conn_backoff = backoff;
            lib_x2cli::_db.cmdline.procname     = "napix2";
            // a refused open is the caller's to report, and the session goes on
            // serving the others
            lib_x2cli::_db.cmdline.error_policy = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_app);
            if (ch_N(cut) > 0) {
                napix2::CkptSetup(cut, state, inputs, outputs);
            }
            lib_x2cli::BeginConnect(proc);
            // a checkpointing client loads no schemas (lib_x2cli.schemaown)
            x2::Schemaload schemaload;
            vrfy_(value_SetStrptrMaybe(schemaload, "none"));
            if (!lib_x2cli::_db.c_ckpt) {
                lib_x2cli::SchemaInit(schemaload);
            }
            lib_x2cli::ReqStart(256ull << 20);
            lib_x2cli::_db.make_failed = false;
        } catch (algo_lib::ErrorX &x) {
            napix2::_db.error = tempstr() << x;
            ok = false;
        }
    }
    return ok;
}

// connect(opts): make the process's one connector and start its connection.  It
// returns at once; waitConnected() waits for the login.  Every request made before
// the login goes out with it.
static napi_value JsConnect(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    napi_value opts = NULL;
    napi_value ret = NULL;
    napi_value name = NULL;
    napi_valuetype type = napi_undefined;
    bool ok = napi_get_cb_info(env, info, &argc, argv, NULL, NULL) == napi_ok;
    if (ok && argc >= 1) {
        ok = napi_typeof(env, argv[0], &type) == napi_ok && (type == napi_object || type == napi_undefined);
    }
    if (ok && argc >= 1 && type == napi_object) {
        opts = argv[0];
    } else if (ok) {
        ok = napi_create_object(env, &opts) == napi_ok;
    }
    if (!napix2::CheckOutsideCkptcallMaybe(env, "connect")) {
        // the call threw
    } else if (!ok) {
        ret = napix2::ThrowError(env, "napix2.arg: connect takes one object of options");
    } else if (lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: a process holds one connector, and this one has made it");
    } else if (lib_x2cli::_db.make_failed) {
        ret = napix2::ThrowError(env, "napix2.connector: an earlier connect() of this process failed part way; restart the process");
    } else if (!Connect(env, opts)) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else {
        napix2::_db.env = env;
        napi_create_string_utf8(env, "napix2", NAPI_AUTO_LENGTH, &name);
        napi_async_init(env, NULL, name, &napix2::_db.async);
        if (!napix2::LoopStart(env)) {
            ret = napix2::ThrowError(env, napix2::_db.error);
        } else {
            napi_add_env_cleanup_hook(env, napix2::EnvCleanup, NULL);
            napi_get_undefined(env, &ret);
        }
    }
    return ret;
}

// waitConnected(timeout): return a promise that resolves true once the client has
// logged in to a gateway, false when TIMEOUT seconds pass first (no timeout waits
// forever), and rejects when the connection has ended for good.
static napi_value JsWaitConnected(napi_env env, napi_callback_info info) {
    algo::SchedTime deadline;
    napi_value ret = NULL;
    if (!napix2::CheckOutsideCkptcallMaybe(env, "waitConnected")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (!napix2::GetDeadlineArg(env, info, -1, deadline)) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else if (!napix2::WaitMake(env, lib_x2cli::WaitKind(lib_x2cli_WaitKind_conn), deadline, ret)) {
        ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
    }
    return ret;
}

// connected(): true while the client holds a logged-in session.
static napi_value JsConnected(napi_env env, napi_callback_info) {
    napi_value ret = NULL;
    napi_get_boolean(env, lib_x2cli::_db.made && lib_x2cli::MainConn() != NULL, &ret);
    return ret;
}

// close(timeout): leave the cluster once every writer has sent what it holds, or
// once TIMEOUT seconds pass, 1 by default (lib_x2cli::LeaveRequest).  Every
// connection is then closed and none is dialed again.  Return a promise that
// resolves when the connections have drained what they were sending, or at the
// timeout.
static napi_value JsClose(napi_env env, napi_callback_info info) {
    algo::SchedTime deadline;
    napi_value ret = NULL;
    if (!napix2::CheckOutsideCkptcallMaybe(env, "close")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (!napix2::GetDeadlineArg(env, info, 1.0, deadline)) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else {
        if (!lib_x2cli::_db.ended) {
            lib_x2cli::LeaveRequest(deadline);
        }
        if (!napix2::WaitMake(env, lib_x2cli::WaitKind(lib_x2cli_WaitKind_close), deadline, ret)) {
            ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Wire this module into lib_x2cli, which Load has initialized.  A handler's wake
// needs no hook: every pass ends after one run of the steps, and Settle decides the
// waits after it.  A decided wait settles its promise in SettleCb.
void napix2::Main() {
    lib_x2cli::h_settle_Set2(napix2::_db, SettleCb);
}

// NAPI_MODULE_INIT defines Node's API-version query with no prior declaration,
// which -Wmissing-declarations refuses; this is that declaration.
extern "C" NAPI_MODULE_EXPORT int32_t NODE_API_MODULE_GET_API_VERSION(void);

// The module's entry point, which Node calls on require.  It loads the libraries of
// the closure (napix2::Load) and puts the connector's functions on EXPORTS.  A load
// that fails throws an Error naming the reason, and so does a second load in
// another thread (a worker), since every Node-API reference the addon keeps
// belongs to the environment of the thread that loaded it.
NAPI_MODULE_INIT() {
    // cpp.nostatic: algo_lib keeps the argument vector as the process's command line
    // for the process's life, as pyx2's entry point keeps its own
    static char argv0[] = "napix2";
    static char *argv[] = {argv0, NULL};
    napi_property_descriptor prop[] = {
        {"connect", NULL, JsConnect, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"waitConnected", NULL, JsWaitConnected, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"connected", NULL, JsConnected, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"close", NULL, JsClose, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"write", NULL, napix2::JsWrite, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"read", NULL, napix2::JsRead, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"keyEncode", NULL, napix2::JsKeyEncode, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"ckptRun", NULL, napix2::JsCkptRun, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"ckptStop", NULL, napix2::JsCkptStop, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"emit", NULL, napix2::JsEmit, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"emitJson", NULL, napix2::JsEmitJson, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"emitKeyed", NULL, napix2::JsEmitKeyed, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"emitMsg", NULL, napix2::JsEmitMsg, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"publishSnap", NULL, napix2::JsPublishSnap, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"checkpoint", NULL, napix2::JsCheckpoint, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"createStream", NULL, napix2::JsCreateStream, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"createKeyedStream", NULL, napix2::JsCreateKeyedStream, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"createDir", NULL, napix2::JsCreateDir, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"createPart", NULL, napix2::JsCreatePart, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"aclAdd", NULL, napix2::JsAclAdd, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"aclDel", NULL, napix2::JsAclDel, NULL, NULL, NULL, napi_default_jsproperty, NULL},
        {"subscribeMetric", NULL, napix2::JsSubscribeMetric, NULL, NULL, NULL, napi_default_jsproperty, NULL},
    };
    tempstr err;
    napi_value ret = NULL;
    if (napix2::_db.c_writer_cons) {
        err << "napix2.thread: the addon loads in one thread of a process; lib_x2cli is one instance per process";
    } else {
        try {
            napix2::Load(1, argv);
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
    }
    if (ch_N(err) > 0) {
        napix2::ThrowError(env, tempstr() << "napix2: " << err);
    } else if (!napix2::WriterClassDefine(env) || !napix2::ReaderClassDefine(env)) {
        napix2::ThrowError(env, "napix2: Node refused the Writer or Reader class");
    } else if (napi_define_properties(env, exports, sizeof(prop) / sizeof(prop[0]), prop) == napi_ok) {
        ret = exports;
    }
    return ret;
}
