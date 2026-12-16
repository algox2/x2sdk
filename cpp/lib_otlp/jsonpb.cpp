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
// Target: lib_otlp (lib) -- OTLP records of x2gw's route decoded into typed export requests: headers, JSON or protobuf, gzip
// Exceptions: yes
// Source: cpp/lib_otlp/jsonpb.cpp -- OTLP schema rows stated to lib_pb's JSON read
//
// lib_pb::JsonToPbuf reads an OTLP JSON export request into protobuf in one pass, with no tree,
// from the messages a caller states.  JsonpbInit states them from the rows lib_otlp loads, for
// the namespaces of the signals' requests: dmmeta.fpbuf the number and protobuf type of each
// field, dmmeta.fpbufjson the fields whose JSON is hex, pbapidb.fpbufsub the message a field
// holds and whether it repeats, dmmeta.fpbufcase the oneofs, and dmmeta.pmaskfld_member and
// dmmeta.fpbufalways the fields the encoder writes at zero.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/lib_pb.h"

// Return the namespaces whose messages the JSON read covers, each between '|': those of the
// export requests of the signals of x2db.otlpsignal.
static tempstr ReadNsSet() {
    tempstr ret("|");
    ind_beg(lib_otlp::_db_otlpsignal_curs, signal, lib_otlp::_db) {
        lib_otlp::FRpc &rpc = lib_otlp::ind_rpc_FindX(signal.rpc);
        tempstr ns(algo::Pathcomp(rpc.request_type, ".LL"));
        if (FindStr(ret, tempstr() << "|" << ns << "|") < 0) {
            ret << ns << "|";
        }
    }ind_end;
    return ret;
}

// Return whether FIELD, a field key such as otlppb.Span.name, lies in one of the namespaces
// NSSET (ReadNsSet).
static bool ReadFieldQ(strptr field, strptr nsset) {
    return FindStr(nsset, tempstr() << "|" << algo::Pathcomp(field, ".LL") << "|") >= 0;
}

// State the messages of the signals' requests to lib_pb's JSON read, one field at a time,
// from the rows of dmmeta.fpbuf, fpbufjson, fpbufcase, pmaskfld_member and fpbufalways and
// pbapidb.fpbufsub, in the namespaces of ReadNsSet.  JsonToPbuf calls it on its first call.
// A pb_type with no JSON read, or a message field whose message has no field, is a named error.
void lib_otlp::JsonpbInit() {
    tempstr nsset(ReadNsSet());
    ind_beg(_db_fpbuf_curs, fpbuf, _db) if (ReadFieldQ(fpbuf.field, nsset)) {
        lib_pb::PbkeyAdd(fpbuf.field, fpbuf.field_number, fpbuf.pb_type, fpbuf.packed, "");
    }ind_end;
    ind_beg(_db_fpbufjson_curs, fpbufjson, _db) if (fpbufjson.json == "hex" && ReadFieldQ(fpbufjson.field, nsset)) {
        lib_pb::PbkeyHex(fpbufjson.field);
    }ind_end;
    ind_beg(_db_fpbufsub_curs, fpbufsub, _db) if (ReadFieldQ(fpbufsub.field, nsset)) {
        lib_pb::PbkeySub(fpbufsub.field, fpbufsub.msg, fpbufsub.rep);
    }ind_end;
    ind_beg(_db_fpbufcase_curs, fpbufcase, _db) if (ReadFieldQ(fpbuf_Get(fpbufcase), nsset)) {
        lib_pb::PbkeyOneof(fpbuf_Get(fpbufcase), oneof_Get(fpbufcase));
    }ind_end;
    ind_beg(_db_pmaskfld_member_curs, member, _db) if (ReadFieldQ(field_Get(member), nsset)) {
        lib_pb::PbkeyPresent(field_Get(member));
    }ind_end;
    ind_beg(_db_fpbufalways_curs, always, _db) if (ReadFieldQ(always.field, nsset)) {
        lib_pb::PbkeyPresent(always.field);
    }ind_end;
    lib_pb::PbkeyCheck();
}

// Replace PB with the protobuf export request of SIGNAL, a row of x2db.otlpsignal, that the
// OTLP JSON text JSON holds (lib_pb::JsonToPbuf).  Return false for text past BatchMax, text
// that is no JSON object, or a value its field's reader refuses; PB is then empty.  A key of
// no field of the request, such as the resource array of another signal, is skipped, so such
// text reads as an empty request.
bool lib_otlp::JsonToPbuf(strptr json, lib_otlp::FOtlpsignal &signal, algo::ByteAry &pb) {
    strptr request_type(ind_rpc_FindX(signal.rpc).request_type);
    if (!lib_pb::ind_pbmsg_Find(request_type)) {
        lib_otlp::JsonpbInit();
    }
    return lib_pb::JsonToPbuf(json, request_type, lib_otlp::BatchMax(), pb);
}
