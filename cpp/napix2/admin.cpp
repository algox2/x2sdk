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
// Source: cpp/napix2/admin.cpp
//
// The cluster commands and the metric subscription.  A command call sends one
// command line, as x2cli sends it (lib_x2cli's CmdLine functions), and returns a
// promise of its end: it resolves true when the command's status is 0; false at the
// timeout, when the command may still run, so its effect is unknown; and rejects
// with the command's line, status and error text, or when its connection dropped
// or ended first.  A command made before the login goes out at it.

#include "include/algo.h"
#include "include/napix2.h"


// -----------------------------------------------------------------------------

// Return the string argument IDX of ARGV, of ARGC, in OUT; false when it is none.
static bool GetStrArg(napi_env env, napi_value *argv, size_t argc, size_t idx, algo::cstring &out) {
    return idx < argc && napix2::GetStr(env, argv[idx], out);
}

// Read the timeout of a command, argument IDX of ARGV in seconds, into DEADLINE:
// none when it is missing or undefined (napix2::GetSecs).  Return false when it is
// no number from 0 to 10^9.
static bool GetTimeoutArg(napi_env env, napi_value *argv, size_t argc, size_t idx, algo::SchedTime &deadline) {
    return napix2::GetSecs(env, idx < argc ? argv[idx] : NULL, -1, deadline);
}

// Send the command LINE with the timeout DEADLINE, and return the promise of its
// end; or throw when the connector is not live or Node refuses the promise.
static napi_value CmdRun(napi_env env, algo::strptr line, algo::SchedTime deadline) {
    napi_value ret = NULL;
    if (!napix2::CheckOutsideCkptcallMaybe(env, "a cluster command")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (lib_x2cli::_db.ended) {
        ret = napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
    } else if (u64 token = napix2::WaitPromise(env, NULL, ret)) {
        (void)lib_x2cli::WaitMakeCmd(deadline, token, line);
        napix2::WaitStarted();
    } else {
        ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
    }
    return ret;
}

// Read NSTR string arguments of INFO into STR and the timeout after them into
// DEADLINE, or throw naming USAGE and return false.
static bool GetCmdArgs(napi_env env, napi_callback_info info, size_t nstr, algo::cstring *str, algo::SchedTime &deadline, algo::strptr usage) {
    size_t argc = 4;
    napi_value argv[4] = {NULL, NULL, NULL, NULL};
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = true;
    for (size_t i = 0; ok && i < nstr; i++) {
        ok = GetStrArg(env, argv, argc, i, str[i]);
    }
    ok = ok && GetTimeoutArg(env, argv, argc, nstr, deadline);
    if (!ok) {
        napix2::ThrowError(env, tempstr() << "napix2.arg: " << usage);
    }
    return ok;
}

// createKeyedStream(path, timeout): create the keyed stream PATH, which holds a keyed
// index from its first record.  A stream that exists is no error for a token that may
// create, and keeps the index it has.
napi_value napix2::JsCreateKeyedStream(napi_env env, napi_callback_info info) {
    algo::cstring str[1];
    algo::SchedTime deadline;
    bool ok = GetCmdArgs(env, info, 1, str, deadline, "createKeyedStream takes a path and a timeout in seconds");
    return ok ? CmdRun(env, lib_x2cli::CmdLineCreateKeyedStream(str[0]), deadline) : NULL;
}

// createStream(path, timeout): create the stream PATH.  A stream that exists is
// no error for a token that may create.
napi_value napix2::JsCreateStream(napi_env env, napi_callback_info info) {
    algo::cstring str[1];
    algo::SchedTime deadline;
    bool ok = GetCmdArgs(env, info, 1, str, deadline, "createStream takes a path and a timeout in seconds");
    return ok ? CmdRun(env, lib_x2cli::CmdLineCreateStream(str[0]), deadline) : NULL;
}

// createDir(path, timeout): create the directory PATH, which holds streams.
napi_value napix2::JsCreateDir(napi_env env, napi_callback_info info) {
    algo::cstring str[1];
    algo::SchedTime deadline;
    bool ok = GetCmdArgs(env, info, 1, str, deadline, "createDir takes a path and a timeout in seconds");
    return ok ? CmdRun(env, lib_x2cli::CmdLineCreateDir(str[0]), deadline) : NULL;
}

// createPart(path, npart, timeout): create the directory PATH holding NPART
// partition streams, which a directory open reads as one partitioned stream.
// NPART is a whole number from 0 to 2^32-1.
napi_value napix2::JsCreatePart(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value argv[3] = {NULL, NULL, NULL};
    algo::cstring path;
    algo::SchedTime deadline;
    double npart = -1;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = GetStrArg(env, argv, argc, 0, path) && argc >= 2
        && napi_get_value_double(env, argv[1], &npart) == napi_ok
        && npart >= 0 && npart <= 4294967295.0 && npart == double(u32(npart))
        && GetTimeoutArg(env, argv, argc, 2, deadline);
    return ok ? CmdRun(env, lib_x2cli::CmdLineCreatePart(path, u32(npart)), deadline)
        : napix2::ThrowError(env, "napix2.arg: createPart takes a path, a whole number of partitions from 0 to 2^32-1, and a timeout");
}

// aclAdd(path, user, perm, timeout): set the rule of principal USER on PATH to
// PERM, which adds bits with + and takes them away with -, as "+rw" or "-c".
napi_value napix2::JsAclAdd(napi_env env, napi_callback_info info) {
    algo::cstring str[3];
    algo::SchedTime deadline;
    bool ok = GetCmdArgs(env, info, 3, str, deadline, "aclAdd takes a path, a user, a permission and a timeout");
    return ok ? CmdRun(env, lib_x2cli::CmdLineAclAdd(str[0], str[1], str[2]), deadline) : NULL;
}

// aclDel(path, user, timeout): remove the rule of principal USER from PATH.
napi_value napix2::JsAclDel(napi_env env, napi_callback_info info) {
    algo::cstring str[2];
    algo::SchedTime deadline;
    bool ok = GetCmdArgs(env, info, 2, str, deadline, "aclDel takes a path, a user and a timeout");
    return ok ? CmdRun(env, lib_x2cli::CmdLineAclDel(str[0], str[1]), deadline) : NULL;
}

// subscribeMetric(regx, rate): subscribe to the metrics whose names match REGX,
// '%' by default, from every node of the gateway set, coalesced to RATE reports a
// second, 1 by default, and return a Reader of the definitions and updates.  Each
// record is one x2 metric message; its data is the whole message.  A process
// subscribes once.
napi_value napix2::JsSubscribeMetric(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value argv[2] = {NULL, NULL};
    napi_valuetype type = napi_undefined;
    algo::cstring regx;
    regx = "%";
    double rate = 1;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = argc < 1 || (napi_typeof(env, argv[0], &type) == napi_ok && (type == napi_undefined || napix2::GetStr(env, argv[0], regx)));
    ok = ok && (argc < 2 || (napi_typeof(env, argv[1], &type) == napi_ok
                             && (type == napi_undefined || (napi_get_value_double(env, argv[1], &rate) == napi_ok
                                                            && rate >= 1 && rate <= 4294967295.0 && rate == double(u32(rate))))));
    napi_value ret = NULL;
    tempstr err;
    lib_x2cli::FRead *read = NULL;
    if (!napix2::CheckOutsideCkptcallMaybe(env, "subscribeMetric")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (lib_x2cli::_db.ended) {
        ret = napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
    } else if (!ok) {
        ret = napix2::ThrowError(env, "napix2.arg: subscribeMetric takes a pattern and a whole rate from 1 a second");
    } else {
        try {
            read = &lib_x2cli::MetricOpen(regx, u32(rate));
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
        ret = read ? napix2::ReaderMake(env, *read) : napix2::ThrowError(env, tempstr() << "napix2.reader: " << err);
    }
    return ret;
}
