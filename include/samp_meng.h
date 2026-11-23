// Copyright (C) 2026 AlgoX2 Corp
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
// Target: samp_meng (exe) -- Sample matching engine
// Exceptions: yes
// Header: include/samp_meng.h -- Main header
//

#include "include/gen/samp_meng_gen.h"
#include "include/gen/samp_meng_gen.inl.h"

namespace samp_meng { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/samp_meng/samp_meng.cpp -- Main source
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_SampMengTextMsg(ams::SampMengTextMsg &); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengTextMsg

    // Create new symbol
    // void In_SampMengNewSymbolReqMsg(ams::SampMengNewSymbolReqMsg &msg); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengNewSymbolReqMsg

    // Create new user
    // void In_SampMengNewUserReqMsg(ams::SampMengNewUserReqMsg &msg); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengNewUserReqMsg

    // Match new order MSG against the other side of its symbol's book, publish a trade for each
    // resting order it fills, and rest what is left, or drop it when MSG is IOC.  An order naming
    // a symbol or user the book lacks produces nothing.
    //
    // The best resting order trades first: the best price, and at one price the lowest order id,
    // which is arrival order.  Matching stops at the first resting order that does not cross,
    // since no order behind it crosses either (comptest samp_exch.Addorder).
    // The output order is: a trade per fill, a cancel for each resting order a fill empties, and
    // the NewOrder of the remainder last (samp_meng.Smoke, samp_exch.Sim).  A trade carries the
    // resting order's symbol, side and remaining quantity, and a cancel its symbol, so a tape
    // reader such as samp_md keeps no book of its own.
    //
    // The order is stamped with _db.now, not the wall clock, which is what makes this matcher
    // reproducible.  The stamp reaches the emitted SampMengNewOrderMsg, so a wall-clock stamp
    // would give a different tape every run and a twin would disagree about timestamps, a
    // disagreement the appender's dedup cannot detect.
    // void In_SampMengNewOrderReqMsg(ams::SampMengNewOrderReqMsg &msg); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengNewOrderReqMsg

    // Delete ORDER from the book; with NOTIFY, first emit a cancel that names its id and symbol.
    void CancelOrder(samp_meng::FOrder *order, bool notify);
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_SampMengCancelReqMsg(ams::SampMengCancelReqMsg &msg); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengCancelReqMsg
    // void In_SampMengMassCancelReqMsg(ams::SampMengMassCancelReqMsg &msg); // dmmeta.dispatch_msg:samp_meng.In/ams.SampMengMassCancelReqMsg

    // Run the matcher in the mode its options choose: a checkpointing X2 reader with -cut, or as a
    // template child whose -proc names its cut, input and state stream; otherwise a pipe filter.
    // void Main(); // dmmeta.main:samp_meng
}
