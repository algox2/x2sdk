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
// Source: cpp/napix2/read.cpp
//
// The JavaScript Reader: one read of a stream spec, a lib_x2cli read.  next()
// returns a promise of the next batch, an array of records, or null once a range
// read has ended; each record is a plain object, and its data is a Buffer copied
// out of the batch, which is then freed.  So JavaScript holds no pointer into the
// library's memory.  The reads hold at most readbuf bytes that no next() took:
// past it the connection's input is held, and a next() on a read that holds
// nothing rejects, naming the reads that hold the bytes (lib_x2cli::DecideRead).

#include "include/algo.h"
#include "include/napix2.h"


// -----------------------------------------------------------------------------

// Return the read the JavaScript Reader SELF holds, or NULL once it is closed.
static lib_x2cli::FRead *FindRead(napi_env env, napi_value self) {
    void *data = NULL;
    napix2::FReader *reader = napi_unwrap(env, self, &data) == napi_ok ? (napix2::FReader*)data : NULL;
    return reader ? lib_x2cli::ind_read_Find(reader->open_req) : NULL;
}

// Return the read of the Reader SELF, or NULL with an Error thrown in ENV: WHAT,
// the call, runs inside a checkpoint callback, the Reader is closed, or the
// connection ended.  A failed read is returned, so a
// wait on it rejects with the read's reason.
static lib_x2cli::FRead *GetLiveRead(napi_env env, napi_value self, algo::strptr what) {
    lib_x2cli::FRead *ret = FindRead(env, self);
    if (!napix2::CheckOutsideCkptcallMaybe(env, what)) {
        ret = NULL;
    } else if (!ret) {
        napix2::ThrowError(env, "napix2.reader: the Reader is closed");
    } else if (lib_x2cli::_db.ended) {
        napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
        ret = NULL;
    }
    return ret;
}

// Return message MSG, which ENTRY describes, as a JavaScript record: seq and
// partSeq, its positions on the stream and its partition; seqTime, the sequencer's
// clock, and eventTime, the message's event time, in nanoseconds; stream, STREAM, the
// name of the stream it came from, or null for a metric (STREAM NULL); type, the
// message's type number; and data, a Buffer holding the body a program reads
// (lib_x2cli::GetMsgData), the one copy of the message.  The numbers that may pass
// 2^53 are BigInts.
napi_value napix2::RecordValue(napi_env env, lib_x2cli::Entry &entry, ams::MsgHeader &msg, algo::cstring *stream) {
    algo::strptr data = lib_x2cli::GetMsgData(msg);
    napi_value ret = NULL;
    napi_value value = NULL;
    napi_create_object(env, &ret);
    napi_create_bigint_uint64(env, entry.seq, &value);
    napix2::SetProp(env, ret, "seq", value);
    napi_create_bigint_uint64(env, entry.part_seq, &value);
    napix2::SetProp(env, ret, "partSeq", value);
    napi_create_bigint_int64(env, entry.seq_time.value, &value);
    napix2::SetProp(env, ret, "seqTime", value);
    napi_create_bigint_int64(env, entry.event_time.value, &value);
    napix2::SetProp(env, ret, "eventTime", value);
    if (stream) {
        napi_create_string_utf8(env, stream->ch_elems, size_t(stream->ch_n), &value);
    } else {
        napi_get_null(env, &value);
    }
    napix2::SetProp(env, ret, "stream", value);
    napi_create_uint32(env, msg.type, &value);
    napix2::SetProp(env, ret, "type", value);
    napi_create_buffer_copy(env, size_t(data.n_elems), data.elems, NULL, &value);
    napix2::SetProp(env, ret, "data", value);
    return ret;
}

// Return what a decided batch wait on READ resolves with: the batch it took, as an
// array of records, freeing the batch; or null when the read has ended and every
// record was taken.
napi_value napix2::BatchValue(napi_env env, lib_x2cli::FRead &read) {
    napi_value ret = NULL;
    if (lib_x2cli::FBatch *batch = lib_x2cli::ReadTake(read)) {
        u32 n = u32(lib_x2cli::off_N(*batch));
        napi_create_array_with_length(env, n, &ret);
        for (u32 i = 0; i < n; i++) {
            lib_x2cli::Entry &entry = lib_x2cli::GetEntry(*batch, i);
            lib_x2cli::FStream *stream = lib_x2cli::ind_stream_Find(entry.stream_id);
            napi_value rec = napix2::RecordValue(env, entry, lib_x2cli::GetEntryMsg(entry), stream ? &stream->name : NULL);
            napi_set_element(env, ret, i, rec);
        }
        lib_x2cli::batch_Delete(*batch);
    } else {
        napi_get_null(env, &ret);
    }
    return ret;
}

// Return what a decided open wait on READ resolves with: an object that maps each
// stream the open answered with to its eof at the open, a BigInt.
napi_value napix2::OpenValue(napi_env env, lib_x2cli::FRead &read) {
    napi_value ret = NULL;
    napi_value eof = NULL;
    napi_create_object(env, &ret);
    ind_beg(lib_x2cli::read_zd_readstream_curs, readstream, read) {
        napi_create_bigint_uint64(env, readstream.open_eof, &eof);
        napix2::SetProp(env, ret, Zeroterm(tempstr(readstream.name)), eof);
    }ind_end;
    return ret;
}

// Make a wait of KIND on the read of the Reader in INFO, with the timeout of INFO's
// first argument (none by default), and return its promise; or throw.
static napi_value ReadWaitMake(napi_env env, napi_callback_info info, lib_x2cli_WaitKindEnum kind) {
    size_t argc = 0;
    napi_value self = NULL;
    napi_value ret = NULL;
    algo::SchedTime deadline;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    lib_x2cli::FRead *read = GetLiveRead(env, self, kind == lib_x2cli_WaitKind_open ? "reader.waitOpen" : "reader.next");
    if (!read) {
        // the call threw
    } else if (!napix2::GetDeadlineArg(env, info, -1, deadline)) {
        ret = napix2::ThrowError(env, napix2::_db.error);
    } else if (u64 token = napix2::WaitPromise(env, self, ret)) {
        (void)lib_x2cli::WaitMakeRead(lib_x2cli::WaitKind(kind), deadline, token, *read);
        napix2::WaitStarted();
    } else {
        ret = napix2::ThrowError(env, "napix2.promise: Node refused a promise");
    }
    return ret;
}

// reader.next(timeout): a promise of the next batch, an array of records, once the
// read holds one; null once a range read has ended and every record was taken;
// false when TIMEOUT seconds pass first.  It rejects when the read fails, when the
// connection ends, and when the read holds nothing while the other reads hold
// readbuf bytes untaken.
static napi_value JsNext(napi_env env, napi_callback_info info) {
    return ReadWaitMake(env, info, lib_x2cli_WaitKind_batch);
}

// reader.waitOpen(timeout): a promise of the streams the open answered with, an
// object mapping each name to its eof at the open (a BigInt); false when TIMEOUT
// seconds pass first; it rejects when the open is refused.
static napi_value JsWaitOpen(napi_env env, napi_callback_info info) {
    return ReadWaitMake(env, info, lib_x2cli_WaitKind_open);
}

// reader.extend(end): raise the end of a range read of one stream to END, a whole
// number below 2^53 or a BigInt; the read then fetches up to it.  Throw when the read takes no raise
// (lib_x2cli::ReadExtend says why).
static napi_value JsExtend(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    napi_value self = NULL;
    napi_value ret = NULL;
    napi_valuetype type = napi_undefined;
    // napi takes a uint64_t*, which macOS defines as unsigned long long where u64 is unsigned long,
    // so end has napi's type and the call compiles on every platform.
    uint64_t end = 0;
    bool lossless = true;
    double num = 0;
    napi_get_cb_info(env, info, &argc, argv, &self, NULL);
    lib_x2cli::FRead *read = GetLiveRead(env, self, "reader.extend");
    bool ok = read && argc >= 1 && napi_typeof(env, argv[0], &type) == napi_ok;
    if (ok && type == napi_bigint) {
        ok = napi_get_value_bigint_uint64(env, argv[0], &end, &lossless) == napi_ok && lossless;
    } else if (ok && type == napi_number) {
        ok = napi_get_value_double(env, argv[0], &num) == napi_ok && num >= 0 && num <= 9007199254740991.0
            && num == double(u64(num));
        end = ok ? u64(num) : 0;
    } else {
        ok = false;
    }
    if (!read) {
        // the call threw
    } else if (!ok) {
        ret = napix2::ThrowError(env, "napix2.arg: extend takes a position: a whole number from 0 to 2^53-1, or a BigInt from 0 to 2^64-1");
    } else {
        tempstr err(lib_x2cli::ReadExtend(*read, end));
        if (ch_N(err) > 0) {
            ret = napix2::ThrowError(env, tempstr() << "napix2.reader: " << err);
        } else {
            napix2::PassSoon();
            napi_get_undefined(env, &ret);
        }
    }
    return ret;
}

// reader.close(): end the read.  A pending next() or waitOpen() rejects.
static napi_value JsReaderClose(napi_env env, napi_callback_info info) {
    napi_value self = NULL;
    napi_value ret = NULL;
    size_t argc = 0;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    lib_x2cli::FRead *read = napix2::CheckOutsideCkptcallMaybe(env, "reader.close") ? FindRead(env, self) : NULL;
    if (read) {
        lib_x2cli::ReadRelease(*read);
        napix2::PassSoon();
    }
    napi_get_undefined(env, &ret);
    return ret;
}

// The finalizer of a Reader that JavaScript dropped: end its read (ReadDrop, which
// waits for a checkpoint callback that runs to return), ask for the pass that sends
// the abort, and free its hold.  A Reader with a pending next() or
// waitOpen() is never dropped, since the wait holds it (napix2::WaitPromise).
static void ReaderFinalize(napi_env, void *data, void *) {
    napix2::FReader *reader = (napix2::FReader*)data;
    if (lib_x2cli::FRead *read = lib_x2cli::ind_read_Find(reader->open_req)) {
        lib_x2cli::ReadDrop(*read);
        napix2::PassSoon();
    }
    napix2::reader_Delete(*reader);
}

// Return a new JavaScript Reader that holds READ, and ask for the pass that sends
// its open; or release READ and return NULL with an Error thrown when Node refuses.
napi_value napix2::ReaderMake(napi_env env, lib_x2cli::FRead &read) {
    napi_value cons = NULL;
    napi_value ret = NULL;
    napix2::FReader *reader = NULL;
    if (napi_get_reference_value(env, napix2::_db.c_reader_cons, &cons) == napi_ok
        && napi_new_instance(env, cons, 0, NULL, &ret) == napi_ok) {
        reader = &napix2::reader_Alloc();
        reader->open_req = read.open_req;
    }
    if (reader && napi_wrap(env, ret, reader, ReaderFinalize, NULL, NULL) == napi_ok) {
        napix2::PassSoon();
    } else {
        if (reader) {
            napix2::reader_Delete(*reader);
        }
        lib_x2cli::ReadRelease(read);
        ret = napix2::ThrowError(env, "napix2.reader: Node refused a Reader");
    }
    return ret;
}

// The Reader class's constructor, which read() calls; a Reader made from
// JavaScript holds no read, and every call on it says it is closed.
static napi_value JsReaderNew(napi_env env, napi_callback_info info) {
    napi_value self = NULL;
    size_t argc = 0;
    napi_get_cb_info(env, info, &argc, NULL, &self, NULL);
    return self;
}

// Define the Reader class in ENV and keep a reference to it for read().  Return
// false when Node refuses.
bool napix2::ReaderClassDefine(napi_env env) {
    napi_property_descriptor prop[] = {
        {"next", NULL, JsNext, NULL, NULL, NULL, napi_default_method, NULL},
        {"waitOpen", NULL, JsWaitOpen, NULL, NULL, NULL, napi_default_method, NULL},
        {"extend", NULL, JsExtend, NULL, NULL, NULL, napi_default_method, NULL},
        {"close", NULL, JsReaderClose, NULL, NULL, NULL, napi_default_method, NULL},
    };
    napi_value cons = NULL;
    return napi_define_class(env, "Reader", NAPI_AUTO_LENGTH, JsReaderNew, NULL, sizeof(prop) / sizeof(prop[0]), prop, &cons) == napi_ok
        && napi_create_reference(env, cons, 1, &napix2::_db.c_reader_cons) == napi_ok;
}

// read(spec, opts): read the streams SPEC names and return a Reader.  SPEC is
// name[@range] as x2read takes it: a bare name reads from the beginning and
// follows, name@0..eof reads what the stream holds at the open and ends,
// name@eof.. follows new records only; or a key address, name[key] and the other
// forms x2read takes.  OPTS.acklevel is the acklevel the fetch asks for, 1 by
// default, 0 for the live edge.  The open goes out on the next pass.
napi_value napix2::JsRead(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value argv[2] = {NULL, NULL};
    napi_value ret = NULL;
    napi_value prop = NULL;
    napi_valuetype type = napi_undefined;
    algo::cstring spec;
    double acklevel = 1;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    bool ok = argc >= 1 && napix2::GetStr(env, argv[0], spec);
    if (ok && argc >= 2) {
        bool has = false;
        ok = napi_typeof(env, argv[1], &type) == napi_ok && (type == napi_object || type == napi_undefined);
        ok = ok && (type == napi_undefined || napi_has_named_property(env, argv[1], "acklevel", &has) == napi_ok);
        napi_valuetype proptype = napi_undefined;
        if (ok && has) {
            ok = napi_get_named_property(env, argv[1], "acklevel", &prop) == napi_ok
                && napi_typeof(env, prop, &proptype) == napi_ok;
        }
        if (ok && has && proptype != napi_undefined) {
            ok = napi_get_value_double(env, prop, &acklevel) == napi_ok
                && acklevel >= 0 && acklevel <= 255 && acklevel == double(u8(acklevel));
        }
    }
    if (!napix2::CheckOutsideCkptcallMaybe(env, "read")) {
        // the call threw
    } else if (!lib_x2cli::_db.made) {
        ret = napix2::ThrowError(env, "napix2.connector: connect() first");
    } else if (lib_x2cli::_db.ended) {
        ret = napix2::ThrowError(env, "napix2.connector: the connection to X2 has ended");
    } else if (!ok) {
        ret = napix2::ThrowError(env, "napix2.arg: read takes a stream spec and an object of options, acklevel an integer 0 to 255");
    } else {
        tempstr err;
        lib_x2cli::FRead *read = NULL;
        try {
            read = &lib_x2cli::ReadOpen(spec, u8(acklevel));
        } catch (algo_lib::ErrorX &x) {
            err << x;
        }
        ret = read ? napix2::ReaderMake(env, *read) : napix2::ThrowError(env, tempstr() << "napix2.reader: " << err);
    }
    return ret;
}

// keyEncode(key): the text a key address's bracket holds for KEY, as lib_x2prot::KeyEncode
// writes it, so a key that holds `%`, `]` or a control byte reads as itself and never as
// a prefix or a malformed address.  A caller builds `stream[${keyEncode(k)}]`.
napi_value napix2::JsKeyEncode(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1] = {NULL};
    napi_value ret = NULL;
    algo::cstring key;
    napi_get_cb_info(env, info, &argc, argv, NULL, NULL);
    if (argc >= 1 && napix2::GetStr(env, argv[0], key)) {
        algo::cstring out;
        lib_x2prot::KeyEncode(key, out);
        napi_create_string_utf8(env, out.ch_elems, size_t(out.ch_n), &ret);
    } else {
        napix2::ThrowError(env, "napix2.arg: keyEncode takes a key string");
    }
    return ret;
}
