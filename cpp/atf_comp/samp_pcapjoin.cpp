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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/samp_pcapjoin.cpp
//
// The fixtures under test/samp_pcapjoin are two hosts' captures of one synthetic
// exchange of 60 publishes, five percent of which the gateway's capture misses, with
// the gateway's clock 2.5ms ahead of the client's.  gateway_skew.pcap is the gateway
// capture with its clock 25ms ahead.  Regenerate them with samp_pcapgen when the x2
// wire format moves:
//
//   G="-seed:3 -nreq:60 -t0_ms:1791806400000 -drop_pct:5"
//   samp_pcapgen -side:client  $G -offset_ns:2500000  -out:test/samp_pcapjoin/client.pcap
//   samp_pcapgen -side:gateway $G -offset_ns:2500000  -out:test/samp_pcapjoin/gateway.pcap
//   samp_pcapgen -side:gateway $G -offset_ns:25000000 -out:test/samp_pcapjoin/gateway_skew.pcap
//

#include "include/algo.h"
#include "include/atf_comp.h"


// Join the two captures, print every record, and check that each publish the gateway
// saw is a match and each publish it missed is a miss.  A match has an offset of
// 2.5ms and a round trip of the service time plus two 40us crossings.  A miss
// carries t1 alone.
void atf_comp::comptest_samp_pcapjoin_Replay() {
    atf_comp::ProcStart("$bindir/samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:test/samp_pcapjoin/gateway.pcap");
}

// Join the captures cut into 7-byte blocks and into 64K blocks, and check that each
// join matches the join of the default 60K blocks.  At 7 bytes nearly every frame
// and every file header spans several blocks.  At 64K each file is one block.
void atf_comp::comptest_samp_pcapjoin_Block() {
    atf_comp::ProcStart("bash -c 'J=\"$bindir/samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:test/samp_pcapjoin/gateway.pcap\";"
                        " for b in 7 65536; do cmp <($$J) <($$J -block:$$b) && echo block:$$b identical; done'");
}

// Restart the join from a snapshot after 1, 50, 117 and 200 frames, and check that
// each run writes what an unbroken join writes:
// 1. Join the captures in 1000-byte blocks without a break.
// 2. Join them again with -resume_at at each of the four frames, the way a reader
//    killed there resumes from its checkpoint.
// 3. Check that each run shows samp_pcapjoin.resume, and that the rest of its
//    output matches the unbroken join.
// The snapshot holds each capture's half-read bytes and flows, and every request
// still open.
void atf_comp::comptest_samp_pcapjoin_Resume() {
    atf_comp::ProcStart("bash -c 'J=\"$bindir/samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:test/samp_pcapjoin/gateway.pcap -block:1000\";"
                        " $$J > $tempdir/whole; for n in 1 50 117 200; do $$J -resume_at:$$n > $tempdir/resumed;"
                        " grep -q samp_pcapjoin.resume $tempdir/resumed && grep -v samp_pcapjoin.resume $tempdir/resumed | cmp - $tempdir/whole && echo resume_at:$$n identical; done'");
}

// Join the client's capture with gateway_skew.pcap, whose clock reads 25ms ahead,
// past the 10ms window.  Count the records by kind, and check that every request
// misses twice: once for the client's sightings and once for the gateway's.
void atf_comp::comptest_samp_pcapjoin_Skew() {
    atf_comp::ProcStart("bash -c '$bindir/samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:test/samp_pcapjoin/gateway_skew.pcap | cut -d\" \" -f1 | sort | uniq -c'");
}

// Cut the gateway's capture at 12000 bytes, in the middle of a record a little past
// half its bytes, and join it.  Check that each request the gateway's capture saw
// whole is a match, that every later request is a miss, and that no match carries a
// time past the cut.
void atf_comp::comptest_samp_pcapjoin_Cutoff() {
    atf_comp::ProcStart("bash -c 'head -c 12000 test/samp_pcapjoin/gateway.pcap > $tempdir/gateway.pcap;"
                        " $bindir/samp_pcapjoin -a:test/samp_pcapjoin/client.pcap -b:$tempdir/gateway.pcap'");
}

// Join two captures of 300 publishes sent 50ms apart, with three percent of them
// missing from the gateway's capture, and check that no request id appears twice:
// 1. Generate the client's and the gateway's captures with samp_pcapgen.
// 2. Join them, and print the samp_pcapjoin.trace line.
// 3. Count the request ids that appear in more than one record, and check that the
//    count is zero (nrepeat:0).
// Each miss leaves the publishes after it behind a tcp gap until the gateway's next
// frame, 50ms later, while the client's frames move the merge on.  Every request
// that the captures saw whole is still one match.
void atf_comp::comptest_samp_pcapjoin_Quiet() {
    atf_comp::ProcStart("bash -c 'G=\"-seed:7 -nreq:300 -rate:20 -drop_pct:3 -t0_ms:1000\";"
                        " $bindir/samp_pcapgen -side:client $$G -out:$tempdir/client.pcap;"
                        " $bindir/samp_pcapgen -side:gateway $$G -out:$tempdir/gateway.pcap;"
                        " $bindir/samp_pcapjoin -a:$tempdir/client.pcap -b:$tempdir/gateway.pcap > $tempdir/out;"
                        " grep samp_pcapjoin.trace $tempdir/out;"
                        " echo nrepeat:$$(grep -o \"request_id:[0-9]*\" $tempdir/out | sort | uniq -d | wc -l)'");
}

// Join captures whose requests tie at their first sighting, restart the join at
// several frames, and check that every run writes the tied requests in one order:
// 1. Generate a client's capture of 200 publishes sent half a microsecond apart, and
//    a gateway's capture whose clock reads 25ms ahead.
// 2. Join them in 1000-byte blocks without a break.  Every request misses, and pairs
//    of them share a first sighting at the capture's microsecond resolution.
// 3. Join them again from a snapshot at frames 23, 60, 150 and 300.  Check that each
//    run shows samp_pcapjoin.resume, and that the rest of its output matches the
//    unbroken join.
void atf_comp::comptest_samp_pcapjoin_Ties() {
    atf_comp::ProcStart("bash -c 'G=\"-seed:11 -nreq:200 -rate:2000000 -drop_pct:3 -t0_ms:1000\";"
                        " $bindir/samp_pcapgen -side:client $$G -out:$tempdir/client.pcap;"
                        " $bindir/samp_pcapgen -side:gateway $$G -offset_ns:25000000 -out:$tempdir/gateway.pcap;"
                        " J=\"$bindir/samp_pcapjoin -a:$tempdir/client.pcap -b:$tempdir/gateway.pcap -block:1000\";"
                        " $$J > $tempdir/whole; for n in 23 60 150 300; do $$J -resume_at:$$n > $tempdir/resumed;"
                        " grep -q samp_pcapjoin.resume $tempdir/resumed && grep -v samp_pcapjoin.resume $tempdir/resumed | cmp - $tempdir/whole && echo resume_at:$$n identical; done'");
}
