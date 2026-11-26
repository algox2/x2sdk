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
// Header: include/lib_otlp.h
//

#include "include/gen/lib_otlp_gen.h"
#include "include/gen/lib_otlp_gen.inl.h"

namespace lib_otlp { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_otlp/lib_otlp.cpp
    //

    // Return the header NAME of the canonical header block HDR (any case), or empty.
    tempstr GetHeader(strptr hdr, strptr name);

    // Return the most bytes a batch takes as text: 16 MiB, inflated, or as the JSON its protobuf
    // becomes.  A gateway record holds at most a few MB of gzip, so an exporter's batch stays far
    // below it, and a reader that parses the text into a tree spends a bounded amount of memory.
    i64 BatchMax();

    // Set TEXT to the OTLP JSON batch of the record MSG, which the gateway's OTLP route
    // wrote: an x2.HeadersMsg around an x2.JsonMsg, around an x2.PbufMsg (an
    // ExportTraceServiceRequest, or an ExportLogsServiceRequest when the header :path is
    // /v1/logs, read as its JSON by PbufToJson), or around an x2.RawMsg of a gzip body of either
    // content-type, inflated up to BatchMax.  A record with no :path, which a gateway before
    // /v1/logs wrote, is a trace batch.  Return false for any other record: an unknown encoding
    // or content-type, a gzip body that does not inflate within the cap, or a protobuf batch that
    // does not decode.
    bool GetBatch(ams::MsgHeader &msg, cstring &text);

    // Return the x2db.otlpsink row that sends the OTLP batches PRINCIPAL posts to x2gw's
    // route into STREAM, as the ssim text a /sys/req write takes.
    tempstr GetSinkRow(strptr principal, strptr stream);

    // Append to OUT, one to a line, the x2cli commands that grant PRINCIPAL PERM on the sink
    // STREAM (rw for a member, who reads its own stream; w for a bench writer).  SOLE first
    // denies every principal what it inherits, so a member's stream is that member's alone;
    // a bench stream stays open to the bench's readers.  Root, which reads a sink for the
    // relay, passes every acl.  A rule replaces its earlier copy, so running the commands
    // again changes nothing.
    void AddSinkAcl(strptr principal, strptr stream, strptr perm, bool sole, cstring &out);

    // Return the first token "x2-<id>.<secret>" in TEXT, the answer of user -create or token
    // -create, or an empty string.  The id and the secret are base64, so a token runs to the
    // next space, quote or line end.
    tempstr FindToken(strptr text);

    // Return the x2cli command that revokes TOKEN ("x2-<id>.<secret>") by its id.
    tempstr GetRevokeCmd(strptr token);

    // -------------------------------------------------------------------
    // cpp/lib_otlp/pb.cpp
    //

    // Append to OUT the AnyValue BUF holds (it and KeyValueJson call each other, and DEPTH
    // bounds them), as {"stringValue":...} and its siblings, DEPTH
    // levels below the attribute; return false for a value that does not decode, or one
    // nested past AnyDepthMax.
    bool AnyValueJson(algo::memptr buf, cstring &out, int depth);

    // Append to OUT the KeyValue BUF holds, as {"key":...,"value":{...}}, DEPTH levels below
    // the attribute; return false when it does not decode.
    bool KeyValueJson(algo::memptr buf, cstring &out, int depth);

    // Replace OUT with the OTLP JSON of PB, an ExportTraceServiceRequest, or an
    // ExportLogsServiceRequest when LOGS is true, whose field 1 is each resource.  Return false for
    // a batch that does not decode whole, nests an attribute value past AnyDepthMax, or builds a
    // list past JsonMax; OUT then holds no batch to relay.
    bool PbufToJson(algo::memptr pb, bool logs, cstring &out);
}
