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
// Target: lib_agg (lib) -- Stream windows and aggregations: panes keyed by group, fired by event time
// Exceptions: yes
// Header: include/lib_agg.h
//

#include "include/gen/lib_agg_gen.h"
#include "include/gen/lib_agg_gen.inl.h"

namespace lib_agg { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_agg/lib_agg.cpp
    //

    // Create the aggregation named NAME with fixed windows and return it.  SIZE is
    // the window length in event time and SLIDE the distance between window
    // starts, which divides SIZE; a SLIDE equal to SIZE gives tumbling windows.
    // BOUND is how far out of order records may arrive, so the clock trails the
    // latest event time by that much.  LATENESS is how long a fired pane still
    // accepts records.  The name must be new.
    lib_agg::FAgg &CreateAgg(algo::strptr name, algo::UnDiff size, algo::UnDiff slide, algo::UnDiff bound, algo::UnDiff lateness);

    // Create the aggregation named NAME with session windows and return it.  GAP is
    // the silence after which a group's session closes.  BOUND and LATENESS are as
    // for CreateAgg.  The name must be new.
    lib_agg::FAgg &CreateSessionAgg(algo::strptr name, algo::UnDiff gap, algo::UnDiff bound, algo::UnDiff lateness);

    // Add one record of GROUP stamped EVENT_TIME and carrying VALUE to AGG, then bring AGG up to its
    // clock.  The record joins every window that contains it.  Return true when a window took the
    // record, and false when every window it belongs to was past its lateness, in which case the
    // record changes nothing but the clock.  Afterwards the fire list holds every pane the client now
    // has to emit.
    bool AddRecord(lib_agg::FAgg &agg, algo::strptr group, algo::UnTime event_time, i64 value);

    // Finish the round of AGG once the client has emitted every pane on its fire
    // list: clear the list, and delete every pane whose lateness has run out, and
    // every group left with no pane.
    void Settle(lib_agg::FAgg &agg);

    // Recreate in AGG a pane that a snapshot recorded, and return it.  KEY is its
    // window start and group, END its window end, STATE whether it had fired, and
    // COUNT and SUM its aggregate.  A restored pane is not put on the fire list,
    // since a pane that had fired was already emitted before the snapshot was
    // taken.
    lib_agg::FPane &RestorePane(lib_agg::FAgg &agg, lib_agg::Panekey &key, algo::UnTime end, lib_agg::Panestate state, u64 count, i64 sum);

    // Restore the clock of AGG from a snapshot: MAX_EVENT_TIME is the latest event
    // time it had seen, and CLOCK_FLOOR the floor its reader had raised.
    void RestoreClock(lib_agg::FAgg &agg, algo::UnTime max_event_time, algo::UnTime clock_floor);

    // Empty AGG: delete every group and pane, and put its clock back at the start, so AGG reads as
    // just created with its window settings unchanged.  A reader calls this before it restores a
    // snapshot into an aggregation it already used.
    // Every group holds a pane, and every pane waits on the open heap, the fired heap or the retire
    // list, so deleting the group of whichever pane comes first until all three are empty deletes
    // every group.
    void ClearAgg(lib_agg::FAgg &agg);

    // Raise the clock of AGG to at least CLOCK, and fire and retire what the new clock passes, which
    // leaves the fire list holding every pane the client now has to emit.  CLOCK below the current
    // clock changes nothing.
    // The clock is made from the records' event times, so it stops when the records stop, and a
    // window holding the last click would not fire until a later click moved the clock.  A reader
    // that knows a bound from elsewhere can state it here.  A stream reader takes it from sequencing:
    // a record sequenced at T, or a time marker at T, promises every later record is sequenced after
    // T, and a publisher that sequences within a delay D of the event time stamps no later record
    // below T - D.  So the reader calls this with T - D.  A record that breaks the promise is still
    // counted while one of its windows is held, and is late once every window containing it has
    // retired.
    void AdvanceClock(lib_agg::FAgg &agg, algo::UnTime clock);

    // -------------------------------------------------------------------
    // include/lib_agg.inl.h
    //

    // Return the clock of AGG: the latest event time it has seen, less the bound on
    // how far out of order records arrive, or the floor the reader raised with
    // AdvanceClock when that is later.  No record stamped below the clock is
    // expected, so a pane whose end the clock has passed is complete.
    inline algo::UnTime GetClock(lib_agg::FAgg &agg);

    // Return the event time at which the window of PANE ends, exclusive.
    inline algo::UnTime GetPaneEnd(lib_agg::FPane &pane);

    // True when PANE has been emitted at least once.
    inline bool FiredQ(lib_agg::FPane &pane);

    // True when AGG groups records into session windows, and false when its
    // windows are fixed.
    inline bool SessionQ(lib_agg::FAgg &agg);
}

#include "include/lib_agg.inl.h"
