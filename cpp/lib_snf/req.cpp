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
// Target: lib_snf (lib) -- Captured frames to tcp flows and whole messages, per vantage
// Exceptions: yes
// Source: cpp/lib_snf/req.cpp
//
// A request is one exchange seen at one or more vantages: a publish and its ack, a kafka
// request and its response.  Each message that belongs to it is a sighting, and the app
// numbers the sightings it waits for, up to four: x2snf waits for the ask and the answer
// at one vantage, and a reader joining two captures waits for both at each.  The table
// finds a request by its key, which every sighting carries, and ages it from its first
// sighting against a capture clock the app passes in, so a replay retires each request at
// the same frame as the live capture did.

#include "include/algo.h"
#include "include/lib_snf.h"

// Open the request KEY, first seen at TS_NS, with no sighting recorded, and return it; or
// return NULL when maxreq requests are already held.  TS_HW says the NIC stamped TS_NS,
// which decides with the other side's stamp how the request's latency is graded.  The cap
// refuses and does not retire the oldest to make room, because an app may hold several
// requests through one dispatch: a kafka produce response holds its produce, the oldest in
// the table, while it opens a fetch request per record.
lib_snf::FReq *lib_snf::ReqNew(lib_snf::Reqkey &key, u64 ts_ns, bool ts_hw DFLTVAL(false)) {
    lib_snf::FReq *ret = NULL;
    if (_db.maxreq == 0 || bh_req_N() < i32(_db.maxreq)) {
        ret = &req_Alloc();
        ret->req = key;
        ret->age.opened = ts_ns;
        ret->opened_hw = ts_hw;
        ret->age.req = key;
        vrfy_(req_XrefMaybe(*ret));
    }
    return ret;
}

// Record that REQ had its sighting ISIGHT, a number below 4 that the app assigns, at
// TS_NS.  A second sighting of one number keeps the first one's time.
void lib_snf::ReqSee(lib_snf::FReq &req, int isight, u64 ts_ns) {
    u64 &slot = ts_qFind(req, isight);
    if (slot == 0) {
        slot = ts_ns;
    }
}

// Expire every request first seen more than WAIT_NS before CLOCK, oldest first, handing
// each to h_req_expire and then deleting it.  The hook may read the request and write what
// it knows, and leaves the deleting to this call.
void lib_snf::ReqRetire(u64 clock, u64 wait_ns) {
    bool more = true;
    while (more) {
        lib_snf::FReq *req = bh_req_First();
        more = req && clock > req->age.opened + wait_ns;
        if (more) {
            h_req_expire_Call(*req);
            req_Delete(*req);
        }
    }
}
