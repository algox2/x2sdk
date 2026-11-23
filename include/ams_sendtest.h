// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: ams_sendtest (exe) -- Algo Messaging System test tool
// Exceptions: yes
// Header: include/ams_sendtest.h
//

#include "include/algo.h"
#include "include/gen/ams_sendtest_gen.h"
#include "include/gen/ams_sendtest_gen.inl.h"

namespace ams_sendtest { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/ams_sendtest.cpp
    //
    lib_ams::FShm &GetOrCreateShm(ams::GrpId grp_id);

    // child reads parent messsage
    void ReadParentMsg(lib_ams::FShm &shm, ams::MsgHeader &msg);

    // TRUE when every lane the next message goes to has ring room for it.  Asked before the
    // message is built, so a refusal costs no padding; board mode needs room for a reference,
    // and BoardSendAll asks whether the chunk may be referenced.
    bool RoomQ();

    // TRUE when the next message is refused by its owner's channel limit alone: every lane
    // has ring room, and the owner's channel has none under the write limit.
    bool LimitRefusedQ();

    // Send MSG, formatted into the board, to every lane the run delivers on; TRUE when every
    // lane took a reference.  Ask every lane for room first, because a reader that missed a
    // numbered message cannot ask for it again; a refused message stays for the caller.
    bool BoardSendAll(ams::MsgHeader &msg);

    // Compose TEXT as a LogMsg and deliver it to every reader; TRUE when all got it.
    // Delivery is all or nothing, so a refusal here (a race with a reader, or an empty
    // board) is retried.  The message goes to one shared ring or a ring per reader, inline or
    // as a board reference; inline delivery to N rings is the N copies the board removes.
    bool SendText(algo::strptr text);

    // Return the child the next message belongs to in channel mode: message n goes to child
    // n % nchild + 1.
    ams_sendtest::FChild &MsgChild();

    // Return the channel the next message uses on CHILD's lane in channel mode: its owner's
    // channel on the owner's lane, else the lane's base channel.
    lib_ams::FChannel &LaneChannel(ams_sendtest::FChild &child);

    // Park the writer on every target the next message has no room on; return true when one
    // had room after all, so the next pass retries.  A park raises writer_sleeping and
    // re-checks under a barrier, so a reader either wakes it or the re-check sees the room.
    bool ParkRefused();

    // Send messages until one is refused, in park mode.  A pass that sent something, or
    // waits for children to start, keeps the loop awake; a pass refused for room parks the
    // writer and lets the loop sleep until a reader's wakeup arrives.
    //     (user-implemented function, prototype is in amc-generated header)
    // void send_Step(); // dmmeta.fstep:ams_sendtest.FDb.send
    void SendMsg();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:ams_sendtest
}
