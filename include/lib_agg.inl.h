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
// Header: include/lib_agg.inl.h
//

#pragma once

// Return the clock of AGG: the latest event time it has seen, less the bound on
// how far out of order records arrive, or the floor the reader raised with
// AdvanceClock when that is later.  No record stamped below the clock is
// expected, so a pane whose end the clock has passed is complete.
inline algo::UnTime lib_agg::GetClock(lib_agg::FAgg &agg) {
    return algo::UnTime_Max(agg.max_event_time - agg.bound, agg.clock_floor);
}

// Return the event time at which the window of PANE ends, exclusive.
inline algo::UnTime lib_agg::GetPaneEnd(lib_agg::FPane &pane) {
    return pane.firekey.end;
}

// True when PANE has been emitted at least once.
inline bool lib_agg::FiredQ(lib_agg::FPane &pane) {
    return pane.state == lib_agg_Panestate_fired;
}

// True when AGG groups records into session windows, and false when its
// windows are fixed.
inline bool lib_agg::SessionQ(lib_agg::FAgg &agg) {
    return agg.gap.value > 0;
}
