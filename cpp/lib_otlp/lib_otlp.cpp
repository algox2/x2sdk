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
// Target: lib_otlp (lib) -- OTLP records of x2gw's route read as OTLP JSON: headers, JSON or protobuf, gzip
// Exceptions: yes
// Source: cpp/lib_otlp/lib_otlp.cpp
//
// lib_otlp reads the records x2gw's OTLP route appends (txt/x2/otlp.md): an x2.HeadersMsg
// whose canonical header block holds the request's kept headers, around the body as
// received, JSON or protobuf, plain or gzip.  GetBatch turns one into OTLP JSON, so a reader
// of an OTLP stream (x2otlp) takes one path for every encoding.

#include "include/algo.h"
#include "include/lib_otlp.h"
#include "include/lib_x2prot.h"
#include "include/lib_gzip.h"

// Return the header NAME of the canonical header block HDR (any case), or empty.
tempstr lib_otlp::GetHeader(strptr hdr, strptr name) {
    strptr walk(hdr);
    strptr hname, hvalue;
    tempstr ret;
    bool found = false;
    while (!found && lib_x2prot::HdrPairNext(walk, hname, hvalue)) {
        found = algo::StrEqual(hname, name, false);
        ret = found ? tempstr(hvalue) : ret;
    }
    return ret;
}

// Return the most bytes a batch takes as text: 16 MiB, inflated, or as the JSON its protobuf
// becomes.  A gateway record holds at most a few MB of gzip, so an exporter's batch stays far
// below it, and a reader that parses the text into a tree spends a bounded amount of memory.
i64 lib_otlp::BatchMax() {
    return i64(16) << 20;
}

// Set TEXT to the OTLP JSON batch of the record MSG, which the gateway's OTLP route
// wrote: an x2.HeadersMsg around an x2.JsonMsg, around an x2.PbufMsg (an
// ExportTraceServiceRequest, or an ExportLogsServiceRequest when the header :path is
// /v1/logs, read as its JSON by PbufToJson), or around an x2.RawMsg of a gzip body of either
// content-type, inflated up to BatchMax.  A record with no :path, which a gateway before
// /v1/logs wrote, is a trace batch.  Return false for any other record: an unknown encoding
// or content-type, a gzip body that does not inflate within the cap, or a protobuf batch that
// does not decode.
bool lib_otlp::GetBatch(ams::MsgHeader &msg, cstring &text) {
    x2::HeadersMsg *headers = x2::HeadersMsg_Castdown(msg);
    ams::MsgHeader *payload = headers ? x2::GetHeadersPayload(*headers) : NULL;
    x2::JsonMsg *json = payload ? x2::JsonMsg_Castdown(*payload) : NULL;
    x2::PbufMsg *pbuf = payload && !json ? x2::PbufMsg_Castdown(*payload) : NULL;
    x2::RawMsg *raw = payload && !json && !pbuf ? x2::RawMsg_Castdown(*payload) : NULL;
    bool ok = json != NULL && elems_N(data_Getary(*json)) <= lib_otlp::BatchMax();
    bool logs = headers && lib_otlp::GetHeader(hdr_Getary(*headers), ":path") == "/v1/logs";
    if (json) {
        text = data_Getary(*json);
    } else if (pbuf) {
        ok = lib_otlp::PbufToJson(x2::data_Getary(*pbuf), logs, text);
    } else if (raw) {
        strptr hdr(hdr_Getary(*headers));
        tempstr type(lib_otlp::GetHeader(hdr, "content-type"));
        // the gateway stores the media type and the encoding as it judged them (x2gw OtlpHeaderValue)
        bool isjson = type == "application/json";
        bool ispbuf = type == "application/x-protobuf";
        cstring body;
        ok = lib_otlp::GetHeader(hdr, "content-encoding") == "gzip" && (isjson || ispbuf);
        if (ok) {
            try {
                lib_gzip::Gunzip(algo::memptr_ToStrptr(x2::data_Getary(*raw)), body, lib_otlp::BatchMax());
            } catch (algo_lib::ErrorX &) {
                ok = false;
            }
        }
        if (ok && isjson) {
            text = body;
        } else if (ok) {
            ok = lib_otlp::PbufToJson(algo::strptr_ToMemptr(body), logs, text);
        }
    }
    return ok;
}

// Return the x2db.otlpsink row that sends the OTLP batches PRINCIPAL posts to x2gw's
// route into STREAM, as the ssim text a /sys/req write takes.
tempstr lib_otlp::GetSinkRow(strptr principal, strptr stream) {
    x2db::Otlpsink row;
    row.principal = principal;
    row.stream = stream;
    tempstr ret;
    x2db::Otlpsink_Print(row, ret);
    return ret;
}

// Append to OUT, one to a line, the x2cli commands that grant PRINCIPAL PERM on the sink
// STREAM (rw for a member, who reads its own stream; w for a bench writer).  SOLE first
// denies every principal what it inherits, so a member's stream is that member's alone;
// a bench stream stays open to the bench's readers.  Root, which reads a sink for the
// relay, passes every acl.  A rule replaces its earlier copy, so running the commands
// again changes nothing.
void lib_otlp::AddSinkAcl(strptr principal, strptr stream, strptr perm, bool sole, cstring &out) {
    tempstr acl(tempstr() << "acl " << algo::strptr_ToSsimWord(stream) << " -addperm:");
    if (sole) {
        out << acl << "all:-rwc\n";
    }
    out << acl << algo::strptr_ToSsimWord(tempstr() << principal << ":+" << perm) << "\n";
}

// Return the first token "x2-<id>.<secret>" in TEXT, the answer of user -create or token
// -create, or an empty string.  The id and the secret are base64, so a token runs to the
// next space, quote or line end.
tempstr lib_otlp::FindToken(strptr text) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        ind_beg(algo::Word_curs, word, line) {
            if (ret == "" && algo::StartsWithQ(word, "x2-") && algo::FindChar(word, '.') > 3 && word[elems_N(word) - 1] != '.') {
                ret = word;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// Return the x2cli command that revokes TOKEN ("x2-<id>.<secret>") by its id.
tempstr lib_otlp::GetRevokeCmd(strptr token) {
    return tempstr() << "token " << algo::strptr_ToSsimWord(algo::Pathcomp(token, ".LL")) << " -del";
}
