// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Target: x2read (exe) -- X2 - Read client
// Exceptions: yes
// Header: include/x2read.h
//

#include "include/gen/x2read_gen.h"
#include "include/gen/x2read_gen.inl.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"
#include "include/lib_ams.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"
#include "include/gen/dev_gen.h"
#include "include/lib_x2prot.h"
#include <openssl/err.h>

namespace x2read { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2read/x2read.cpp
    //

    // -format:cut: print each x2.Cutcomp component of a KV map record's value as its tuple.
    // The printer hands this every byte field; only the data holds components.
    void Print_Cut(algo::MsgFmt &fmt);

    // Return the request id of x2read's next request, from the library's count of the app's
    // ids (lib_x2cli::NextAppRequestId), which the library's reads draw from too, so no two
    // requests of the process share an id.
    x2::RequestId NextRequestId();

    // Tell the gateway the rate this session paces its watches at: -rate reports a second on
    // each.  Sent once per connection, before any watch.
    void SendWatchRate();

    // Add each stream arg to the session's watch of kind -watch, under one request id.  An eof
    // or member watch arg is a path covering every stream under it; an ssim watch arg is a key
    // address stream[prefix] covering the rows whose key starts with the prefix.  No stream is
    // opened and no record fetched, so the call goes out as soon as the connection authenticates.
    void SendWatch();

    // Send again, under a new request id, each flush that a lost connection took with it, so
    // the history read waiting for it does not wait for good.
    void FlushResend();

    // A stream's open answered.  The per-open record found by the answer MSG's request id
    // holds the parsed @-suffix range, and stays alive until the open's end-of-request because
    // one open can match several streams.  An answer with no record is the library re-opening
    // a stream this reader holds, which carries the read on itself, a key read's lost query
    // included.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUOpenStreamResponseMsg
    void FetchSuspend(bool suspend);

    // Timer hook of th_testrace: run -test_race once, then issue the fetches it held back.
    void TestRaceRun();

    // Issue the work each fetch holds once the open that carried it finished.  A ranged fetch
    // at opened sends its UGFetchMsg and advances to inprogress; a done window is not
    // re-fetched.  A key read is the library's, which sends its queries itself.  Under -inorder
    // a ranged fetch waits for the last open of a range, so the gateway's merge holds every
    // stream's fetch before it serves a record.
    void IssueHeldWork();

    // Mark as ended the request this end-of-request names, and exit the main loop once no
    // fetch is outstanding.  An empty bounded window (@0..eof on an empty stream) delivers
    // no record, so the end-of-request is the only completion signal; it follows the fetch's
    // records on one ordered channel, so ending the fetch there loses none.  The end of a
    // range read's open sends its fetches; the end of a flush opens the history read waiting
    // for it; the one end of a key read (lib_x2cli::ReadOpenList) ends each fetch of it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUEndRequestMsg

    // Write BYTES to stdout as they are.  Under -format:bin x2dump reads each message by its
    // length, so a separator would corrupt the next header.
    void WriteBin(algo::strptr bytes);

    // Print MSG in the format the command line names, through the -inc filter of
    // PrintOut.
    void PrintMsgFmt(ams::MsgHeader &msg);

    // Append MSG to OUT in the format the command line names.
    void FormatMsgFmt(ams::MsgHeader &msg, algo::cstring &out);

    // -field: print the field the path names of each message record MSG carries, one line per
    // message, or the reason it is absent.
    void PrintField(x2::Txnmsg &msg);

    // True when every window and key read has been answered, the reader's exit condition: no
    // open or key read is out, and every fetch is done.  A finished fetch stays in state done,
    // because its consumed position stops a reconnect's re-open from reading the window twice.
    bool AllDoneQ();

    // The name a watch report prints STREAM_ID under: the path the gateway's echo gave it, or
    // the id before the echo.
    tempstr WatchStreamName(x2::StreamId stream_id);

    // The gateway's echo of a stream the -watch covers (or, with gone set, one a prefix no
    // longer covers).  Keep the id and path pair so reports print under the path, and print
    // the echo as a line, since a directory watch's echoes list what it covers.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUWatchMsg(x2::GUWatchMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUWatchMsg

    // An eof report on a -watch:eof watch: print the four positions the gateway answered with,
    // naming the stream by its echoed path or its id.  Each report prints as it arrives, since a
    // watch has no end; the gap between eof and eof_level is the commit lag.
    // void In_GUEofMsg(x2::GUEofMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUEofMsg

    // A prefix's snapshot is complete: what the gateway sends on it from here on is
    // change rather than the table as it stood.
    //
    // A read watching for changes ignores this, since it has nothing to do with the
    // rows.  A read bounded at eof is the reason the report exists: it asked for the
    // table as it stands, and no row can tell it that the last one has arrived -- a
    // snapshot row carries seq 0 and a change carries the record's seq, so the two
    // are told apart one at a time, and a prefix holding no rows sends nothing at
    // all.  The read ends once every prefix it named is bounded and has reported.
    // void In_GUWatchEndMsg(x2::GUWatchEndMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUWatchEndMsg

    // A member report on a -watch:member watch: print the member's row as reported, naming the
    // stream by its echoed path or its id.  The first burst is the table, and each later line is
    // one member's heartbeat, or its row going when `gone` is set.
    // void In_GUMemberMsg(x2::GUMemberMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUMemberMsg

    // A key query (name[key]) miss arrives as a del-flagged KeyedMsg with no payload in the
    // answer's x2.GUQueryRecMsg, naming the missed key, which is reported.  The gateway's end of
    // the request answers the key (In_GUEndRequestMsg).
    // void In_KeyedMsg(x2::KeyedMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.KeyedMsg

    // One block of a metric's bars, a record of an answer to a read of a metric at
    // a resolution, <path>:<name>[<metric>]@<range>: printed as it came, in the
    // read's format, or bar by bar with -bars.
    // void In_MetricBlockMsg(x2::MetricBlockMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.MetricBlockMsg

    // One answer MSG of a key read: each record it carries is read as a fetched record or a
    // key miss.  An x2.Key closing a full page is the library's, which asks for the next page.
    // void In_GUQueryRecMsg(x2::GUQueryRecMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUQueryRecMsg

    // A gap MSG: positions [beg,end) of a stream this read asked for are gone, freed by
    // retention on every holder.  Print the gap where a record would be and read on at END; a
    // gap that finishes the range ends the read.
    // void In_GapMsg(x2::GapMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GapMsg

    // Print data from Fetch Response
    // each record could contain Record, KeyedMsg, or another X2 message.
    //
    // A record that a key read of anything but plain keys answers with a row of an ssim table, as
    // every key of /sys/cmd is, prints the way a row of the cluster's tables prints:
    // a report.x2read_ssim line with the record's position, its stream, its verb and
    // the row, one line for each row the record carries (PrintRows).  A read of a partition prints the rows its keyed streams carry the
    // same way, so a reader of several keyed streams in the order of their partition
    // tells them apart by the stream.  The position is the record's on the stream
    // the read names.  A reader of the tables parses one line per row, the same for
    // a snapshot and for each change after it.  A record of such a read that carries
    // no row prints as one quoted report.x2read_record line (PrintRecord), so every
    // line of a row read is one tuple.  A -parent read names streams and reads them
    // through their partitions, so such a record prints as a read of its stream does.
    // -hdr and a format other than human print the record whole.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.Txnmsg

    // Iterate cmdline.stream Tary; for each entry parse name, name@range, or a key
    // address (name[key], name[a]..[b], name:index[...]), allocate an FOpenreq, and send
    // the open.  An argument list that names a stream with two different addresses is
    // refused first, unless both name plain keys (CheckStreamArgs).  A key address the
    // library refuses (lib_x2cli::KeyAddrRefusal) is refused here, before any read, and so
    // is a key address under -parent, since a key read reads its stream by key.  The plain
    // keys of one stream name ride one key read, in the order of the arguments, opened at
    // the first of them; any other key address is a key read of its own, and with -flush a
    // history read waits for its flush (SendFlush).  Cost: O(args x streams with plain keys).
    void SendOpenStream();

    // Renew the boost on every boostable metric this read has seen defined, every
    // BOOST_RENEW_SEC once the first is known.  Each run of ids whose nodes share a holder's
    // connection goes out as one ask; an id whose node has no holder logged in waits for a later
    // firing, and the renewals re-establish the boost on the new session.
    void BoostRenew();

    // A metric's definition on the metric subscription: print it, so a reader sees each metric
    // named once before its updates.  Under -format:bin write it whole, since it alone maps a
    // metric id to its name.  With -boost, ask for a boostable metric at once on the connection
    // the definition arrived on, because the definition's id is the only handle a boost can
    // name; keep the id for BoostRenew, whose first id arms the timer.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUDefMetricMsg(x2::GUDefMetricMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUDefMetricMsg

    // A metric's retirement on the metric subscription: print it, and drop the id from the
    // boost list, since a later definition may reuse the id.  Under -format:bin write it whole.
    // void In_GUUndefMetricMsg(x2::GUUndefMetricMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUUndefMetricMsg

    // A batch of folded metric updates on the metric subscription: print one update per line.
    // Under -format:bin write the batch whole as one message.
    // void In_GUUpdateMetricMsg(x2::GUUpdateMetricMsg &msg); // dmmeta.dispatch_msg:x2read.In/x2.GUUpdateMetricMsg

    // Tell the gateway how this reader wants its streams delivered: under -inorder as one
    // merged order, otherwise as records arrive.  Sent once per connection, so the reader's
    // mode overrides the gateway's default.
    void SendInorder();

    // Stop reading and exit gracefully, on SIGUSR1 and SIGTERM.  A caller bounding a read with
    // `timeout` reads the message count from the report printed on the way out, which ending
    // the main loop prints.  lib_ams::Init installs this stop but a pure TCP client never
    // reaches it, so x2read installs it itself, as lib_ams::Terminate's default does.
    void Sig(int);
    void ProgressReport();

    // Return the SQL regx that a metric watch subscribes with: the patterns the
    // positional args name, any of which a metric's name may match.  One arg is
    // its own pattern, and several are joined as alternatives.
    algo::tempstr GetMetricRegx();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2read
}
