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
// Source: cpp/napix2/write.cpp
//
// The JavaScript Writer: one stream open for publishing, a lib_x2cli writer.  No
// call waits.  A publish is formatted at once and held by the writer (PublishHold);
// the drain step of the next pass sends it as the open, the pubcredit and the
// out-buffers allow.  As a Node stream's write() does, publish returns false once
// the writer and the out-buffers hold a megabyte or more, and ready() returns a
// promise that resolves once they drained.  flush() resolves with the stream's eof
// once every publish made before it reached the cluster.
// A Writer holds its writer by the open's request id (napix2.FWriter), so a closed
// writer reads as gone, and the finalizer that runs when JavaScript drops the
// Writer closes the stream.

#include "include/algo.h"
#include "include/napix2.h"


// -----------------------------------------------------------------------------

// Return the writer the JavaScript Writer SELF holds, or NULL once it is closed.
static lib_x2cli::FWrite *FindWrite(napi_env env, napi_value self) {
    void *data = NULL;
    napix2::FWriter *writer = napi_unwrap(env, self, &data) == napi_ok ? (napix2::FWriter*)data : NULL;
    return writer ? lib_x2cli::ind_write_Find(writer->open_req) : NULL;
}

// Return the writer the JavaScript Writer SELF holds, or NULL with an Error thrown
// in ENV: WHAT, the call, runs inside a checkpoint callback, the Writer is closed,
// its writer failed, or the connection ended.
static lib_x2cli::FWrite *GetLiveWrite(napi_env env, napi_value self, algo::strptr what) {
    lib_x2cli::FWrite *ret = FindWrite(env, self);
    if (!napix2::CheckOutsideCkptcallMaybe(env, what)) {
        ret = NULL;
    } else if (!ret) {
        napix2::ThrowError(env, "napix2.writer: the Writer is closed");
    } else if (ret->state == lib_x2cli_WriteStage_failed) {
        napix2::ThrowError(env, tempstr() << "napix2.writer: " << ret->err);
        ret = NULL;
    } else if (lib_x2cli::_db.ended) {
        napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
        ret = NULL;
    }
    return ret;
}

// Copy the bytes of VALUE, a string or a Uint8Array (a Buffer is one), into
// SCRATCH, as UTF-8 for a string.  The copy is read once, so a Uint8Array over a
// SharedArrayBuffer that a worker rewrites cannot change a frame between its check
// and its use.  Return false when VALUE is neither, or 2 GiB or more.
bool napix2::GetBytes(napi_env env, napi_value value, algo::cstring &scratch) {
    bool isarray = false;
    napi_typedarray_type arraytype = napi_int8_array;
    size_t len = 0;
    void *data = NULL;
    size_t offset = 0;
    napi_value buffer = NULL;
    bool ok = napix2::GetStr(env, value, scratch);
    if (!ok) {
        ok = napi_is_typedarray(env, value, &isarray) == napi_ok && isarray
            && napi_get_typedarray_info(env, value, &arraytype, &len, &data, &buffer, &offset) == napi_ok
            && arraytype == napi_uint8_array && len < size_t(INT32_MAX);
        ch_RemoveAll(scratch);
        if (ok) {
            ch_Addary(scratch, algo::strptr((char*)data, i32(len)));
        }
    }
    return ok;
}

// Read the call INFO of a Writer method that takes NARG bytes arguments: the
// Writer's live writer, returned, and each argument's bytes in SCRATCH[i].  Return
// NULL with an Error thrown in ENV naming WHAT when the Writer is not live or an
// argument is neither a string nor a Uint8Array.
static lib_x2cli::FWrite *GetPublishArgs(napi_env env, napi_callback_info info, algo::strptr what, size_t narg, algo::cstring *scratch) {
    size_t argc = 2;
    napi_value argv[2] = {NULL, NULL};
    napi_value self = NULL;
    napi_get_cb_info(env, info, &argc, argv, &self, NULL);
    lib_x2cli::FWrite *ret = GetLiveWrite(env, self, tempstr() << "writer." << what);
    bool ok = ret != NULL && argc >= narg;
    for (size_t i = 0; ok && i < narg; i++) {
        ok = napix2::GetBytes(env, argv[i], scratch[i]);
    }
    if (ret && !ok) {
        napix2::ThrowError(env, tempstr() << "napix2.arg: " << what << " takes a string, a Buffer or a Uint8Array");
        ret = NULL;
    }
    return ret;
}

// Hold MSG as WRITE's next publish, ask for a pass, and return to JavaScript
// whether the caller may publish on: false once the held publishes and the
// out-buffers hold the high-water mark.  The held publish keeps Node's loop open
// until it went out.  Return NULL with an Error thrown when MSG is NULL, too large
// for one frame.
static napi_value PublishHeld(napi_env env, lib_x2cli::FWrite &write, ams::MsgHeader *msg) {
    napi_value ret = NULL;
    i64 high = lib_x2cli::GetHighWater();
    if (!msg) {
        ret = napix2::ThrowError(env, "napix2.arg: the record is too large for one frame");
    } else {
        lib_x2cli::PublishHold(write, *msg);
        napix2::LoopRefSet(true);
        napix2::PassSoon();
        napi_get_boolean(env, lib_x2cli::HeldBytes(write) < high && lib_x2cli::OutRoomQ(), &ret);
    }
    return ret;
}

// writer.publish(data): publish DATA, a string or a Uint8Array, as the stream's
// next record, carried as a raw message.  Return false once the caller should wait
// for ready().
static napi_value JsPublish(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FWrite *write = GetPublishArgs(env, info, "publish", 1, scratch);
    return write ? PublishHeld(env, *write, lib_x2cli::FmtRaw(write->msgbuf, scratch[0])) : NULL;
}

// writer.publishJson(text): publish TEXT, one JSON value as a string or bytes, as an
// x2 JSON message, whose members a reader reads by path.
static napi_value JsPublishJson(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FWrite *write = GetPublishArgs(env, info, "publishJson", 1, scratch);
    return write ? PublishHeld(env, *write, lib_x2cli::FmtJson(write->msgbuf, scratch[0])) : NULL;
}

// Return true when argument IDX of INFO is null: a keyed record that deletes its
// key.
static bool NullArgQ(napi_env env, napi_callback_info info, size_t idx) {
    size_t argc = 3;
    napi_value argv[3] = {NULL, NULL, NULL};
    napi_valuetype type = napi_undefined;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    return idx < argc && napi_typeof(env, argv[idx], &type) == napi_ok && type == napi_null;
}

// writer.publishKeyed(key, value): publish VALUE under KEY as an x2 keyed record,
// which sets the key; a keyed index over the stream serves it by its key.  A VALUE
// of null publishes the record that deletes KEY.
static napi_value JsPublishKeyed(napi_env env, napi_callback_info info) {
    algo::cstring scratch[2];
    bool del = NullArgQ(env, info, 1);
    lib_x2cli::FWrite *write = GetPublishArgs(env, info, "publishKeyed", del ? 1 : 2, scratch);
    ams::MsgHeader *msg = !write ? NULL
        : del ? lib_x2cli::FmtKeyedDel(write->msgbuf, scratch[0])
        : lib_x2cli::FmtKeyed(write->msgbuf, scratch[0], scratch[1]);
    return write ? PublishHeld(env, *write, msg) : NULL;
}

// writer.publishMsg(msg): publish MSG, the bytes of one framed x2 message, as it
// is.  Throw when its header's length is not its size.
static napi_value JsPublishMsg(napi_env env, napi_callback_info info) {
    algo::cstring scratch[1];
    lib_x2cli::FWrite *write = GetPublishArgs(env, info, "publishMsg", 1, scratch);
    napi_value ret = NULL;
    if (!write) {
        // the call threw
    } else if (!lib_x2cli::MsgFrameQ(scratch[0])) {
        ret = napix2::ThrowError(env, "napix2.arg: the message is not one whole framed message, whose header length is its size");
    } else {
        ret = PublishHeld(env, *write, (ams::MsgHeader*)scratch[0].ch_elems);
    }
    return ret;
}

// Make a wait of KIND on the writer of the Writer in INFO, with the timeout of
// INFO's first argument (none by default), and return its promise; or throw.
static napi_value WriteWaitMake(napi_env env, napi_callback_info info, lib_x2cli_WaitKindEnum kind) {
    size_t argc = 0;
    napi_value self = NULL;
    napi_value ret = NULL;
    algo::SchedTime deadline;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    lib_x2cli::FWrite *write = GetLiveWrite(env, self, kind == lib_x2cli_WaitKind_flush ? "writer.flush" : "writer.ready");
    if (!write) {
        // the call threw
    } else if (!napix2::GetDeadlineArg(env, info, -1, deadline)) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else if (u64 token = napix2::WaitPromise(env, self, ret)) {
        (void)lib_x2cli::WaitMakeWrite(lib_x2cli::WaitKind(kind), deadline, token, *write);
        napix2::WaitStarted();
    } else {
        ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
    }
    return ret;
}

// writer.ready(timeout): a promise that resolves true once the writer holds no
// publish and the out-buffers drained below the high-water mark, false when
// TIMEOUT seconds pass first, and rejects when the writer fails.
static napi_value JsReady(napi_env env, napi_callback_info info) {
    return WriteWaitMake(env, info, lib_x2cli_WaitKind_room);
}

// writer.flush(timeout): a promise that resolves with the stream's eof, a BigInt,
// once every publish made before the call reached the cluster; false when TIMEOUT
// seconds pass first; and rejects when the writer fails.
static napi_value JsFlush(napi_env env, napi_callback_info info) {
    return WriteWaitMake(env, info, lib_x2cli_WaitKind_flush);
}

// writer.stats(): the writer's counters in one object: name, seq (the position the
// next publish takes, a BigInt), held (bytes not sent yet), nack, npending, nlost,
// nreject, reason (of the first rejected publish, or ''), and waitCredit and
// waitOut (the seconds publishes waited for the pubcredit and the out-buffers).
static napi_value JsStats(napi_env env, napi_callback_info info) {
    napi_value self = NULL;
    napi_value ret = NULL;
    napi_value value = NULL;
    size_t argc = 0;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    lib_x2cli::FWrite *write = FindWrite(env, self);
    if (!write) {
        ret = napix2::ThrowError(env, "napix2.writer: the Writer is closed");
    } else {
        tempstr reason;
        if (write->nreject > 0) {
            reason << write->reject_reason;
        }
        napi_create_object(env, &ret);
        napi_create_string_utf8(env, write->name.ch_elems, size_t(write->name.ch_n), &value);
        napix2::SetProp(env, ret, "name", value);
        napi_create_bigint_uint64(env, write->next_id.seq.value, &value);
        napix2::SetProp(env, ret, "seq", value);
        napi_create_int64(env, lib_x2cli::HeldBytes(*write), &value);
        napix2::SetProp(env, ret, "held", value);
        napi_create_double(env, double(write->nack), &value);
        napix2::SetProp(env, ret, "nack", value);
        napi_create_double(env, double(write->npending), &value);
        napix2::SetProp(env, ret, "npending", value);
        napi_create_double(env, double(write->nlost), &value);
        napix2::SetProp(env, ret, "nlost", value);
        napi_create_double(env, double(write->nreject), &value);
        napix2::SetProp(env, ret, "nreject", value);
        napi_create_string_utf8(env, reason.ch_elems, size_t(reason.ch_n), &value);
        napix2::SetProp(env, ret, "reason", value);
        napi_create_double(env, write->wait_credit, &value);
        napix2::SetProp(env, ret, "waitCredit", value);
        napi_create_double(env, write->wait_out, &value);
        napix2::SetProp(env, ret, "waitOut", value);
    }
    return ret;
}

// writer.close(): close the stream now.  Publishes still held are dropped, and a
// pending ready() or flush() rejects; flush first to keep them, or drop the Writer.
static napi_value JsWriterClose(napi_env env, napi_callback_info info) {
    napi_value self = NULL;
    napi_value ret = NULL;
    size_t argc = 0;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    lib_x2cli::FWrite *write = FindWrite(env, self);
    if (!napix2::CheckOutsideCkptcallMaybe(env, "writer.close")) {
        write = NULL;
    } else if (write) {
        lib_x2cli::WriteRelease(*write);
        napix2::PassSoon();
    }
    napi_get_undefined(env, &ret);
    return ret;
}

// The finalizer of a Writer that JavaScript dropped: its writer sends what it
// holds and then closes its stream (lib_x2cli::WriteDrop), and the hold is freed.
static void WriterFinalize(napi_env, void *data, void *) {
    napix2::FWriter *writer = (napix2::FWriter*)data;
    lib_x2cli::FWrite *write = lib_x2cli::ind_write_Find(writer->open_req);
    if (write) {
        lib_x2cli::WriteDrop(*write);
        napix2::PassSoon();
    }
    napix2::writer_Delete(*writer);
}

// The Writer class's constructor, which write() calls; a Writer made from
// JavaScript holds no writer, and every call on it says it is closed.
static napi_value JsWriterNew(napi_env env, napi_callback_info info) {
    napi_value self = NULL;
    size_t argc = 0;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    return self;
}

// Define the Writer class in ENV and keep a reference to it for write().  Return
// false when Node refuses.
bool napix2::WriterClassDefine(napi_env env) {
    napi_property_descriptor prop[] = {
        {"publish", NULL, JsPublish, NULL, NULL, NULL, napi_default_method, NULL},
        {"publishJson", NULL, JsPublishJson, NULL, NULL, NULL, napi_default_method, NULL},
        {"publishKeyed", NULL, JsPublishKeyed, NULL, NULL, NULL, napi_default_method, NULL},
        {"publishMsg", NULL, JsPublishMsg, NULL, NULL, NULL, napi_default_method, NULL},
        {"ready", NULL, JsReady, NULL, NULL, NULL, napi_default_method, NULL},
        {"flush", NULL, JsFlush, NULL, NULL, NULL, napi_default_method, NULL},
        {"stats", NULL, JsStats, NULL, NULL, NULL, napi_default_method, NULL},
        {"close", NULL, JsWriterClose, NULL, NULL, NULL, napi_default_method, NULL},
    };
    napi_value cons = NULL;
    return napi_define_class(env, "Writer", NAPI_AUTO_LENGTH, JsWriterNew, NULL, sizeof(prop) / sizeof(prop[0]), prop, &cons) == napi_ok
        && napi_create_reference(env, cons, 1, &napix2::_db.c_writer_cons) == napi_ok;
}

// write(path, opts): open PATH for publishing and return its Writer.  OPTS.mode is
// 'lane' (the default), where many writers publish and the partition appender
// merges them, or 'append', where this writer numbers its records and the gateway
// drops a repeat.  OPTS.ack sends each publish as one the gateway acks, which
// stats() counts; it takes the lane mode.  The open goes out on the next pass, and
// publishes wait in the writer until it answers.
napi_value napix2::JsWrite(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value argv[2] = {NULL, NULL};
    napi_value ret = NULL;
    napi_value cons = NULL;
    algo::cstring path;
    algo::cstring mode;
    mode = "lane";
    bool ack = false;
    napi_valuetype type = napi_undefined;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    napix2::_db.error = "napix2.arg: write takes a path and an object of options";
    bool ok = argc >= 1 && napix2::GetStr(env, argv[0], path);
    if (ok && argc >= 2) {
        ok = napi_typeof(env, argv[1], &type) == napi_ok && (type == napi_object || type == napi_undefined);
        ok = ok && (type == napi_undefined || (napix2::GetStrProp(env, argv[1], "mode", mode) && napix2::GetBoolProp(env, argv[1], "ack", ack)));
    }
    if (!napix2::CheckOutsideCkptcallMaybe(env, "write")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (lib_x2cli::_db.ended) {
        ret = napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
    } else if (!ok) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else {
        tempstr err;
        lib_x2cli::FWrite *write = NULL;
        try {
            write = &lib_x2cli::WriteOpen(path, mode, ack);
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
        napix2::FWriter *writer = NULL;
        if (write && napi_get_reference_value(env, napix2::_db.c_writer_cons, &cons) == napi_ok
            && napi_new_instance(env, cons, 0, NULL, &ret) == napi_ok) {
            writer = &napix2::writer_Alloc();
            writer->open_req = write->open_req;
        }
        if (writer && napi_wrap(env, ret, writer, WriterFinalize, NULL, NULL) == napi_ok) {
            napix2::PassSoon();
        } else if (write) {
            if (writer) {
                napix2::writer_Delete(*writer);
            }
            lib_x2cli::WriteRelease(*write);
            ret = napix2::ThrowError(env, "napix2.writer: Node refused a Writer");
        } else {
            ret = napix2::ThrowError(env, tempstr() << "napix2.writer: " << err);
        }
    }
    return ret;
}
