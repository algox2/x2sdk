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
// Source: cpp/lib_agg/lib_agg.cpp
//
// An aggregation counts and sums records per group over windows of event time.  Each window of one
// group is a pane: a record holding the window's start and end, the group, and the running count
// and sum of what fell into it.  A fixed window is SIZE long and a new one starts every SLIDE, so
// a record is added to SIZE/SLIDE windows, and SLIDE equal to SIZE is tumbling.  A session window
// is one group's run of records with no silence longer than GAP: a record opens the window from
// its time to its time plus GAP, and merges with every session of its group that it overlaps or
// touches.
// The clock is the latest event time seen, less a declared bound on how far out of order records
// may come.  A pane fires when the clock passes its end, then stays for the allowed lateness, and a
// record arriving in that time updates it and fires it again.  A record whose windows have all run
// out of lateness is refused, and the caller decides what to do with it.
// Everything that decides an outcome is a function of the records in the order they were added and
// of the clock floors the reader raised with AdvanceClock between them; the library reads no wall
// clock.  So every copy of a reader, including one resumed from a snapshot, fires the same panes in
// the same order.  Two heaps keyed by window end and group order the panes, and each group keeps its
// panes in start order, which is how a session record finds the sessions it overlaps.
// Each pane field has one writer: count and sum in Accumulate, state in MarkFired, MarkOpen and
// MarkRetired, a session's range after creation in SetRange.  The clock moves forward only in
// UpdateMaxEventTime and UpdateClockFloor, and ClearAgg resets it.  A restore calls the same
// functions, so a restored pane is built exactly as a live one is.
// Results arrive as records on lists, never through a callback.  Firing puts a pane on the fire
// list, and the client walks it with a cursor, emits each pane, and then calls Settle, which clears
// the list and deletes the panes whose lateness has run out.

#include "include/algo.h"
#include "include/lib_agg.h"

// Return the start of the latest fixed window of AGG that contains EVENT_TIME.
// Window starts are aligned on multiples of the slide, and an event time below
// zero still lands in the window below it.
static algo::UnTime GetLastWindowStart(lib_agg::FAgg &agg, algo::UnTime event_time) {
    i64 slide = agg.slide.value;
    i64 offset = ((event_time.value % slide) + slide) % slide;
    return algo::UnTime(event_time.value - offset);
}

// Raise the latest event time AGG has seen to EVENT_TIME when it is later.  This is the one place
// the clock moves, and it only moves forward; ClearAgg puts it back at the start.
static void UpdateMaxEventTime(lib_agg::FAgg &agg, algo::UnTime event_time) {
    if (event_time > agg.max_event_time) {
        agg.max_event_time = event_time;
    }
}

// Raise the clock floor of AGG to CLOCK when CLOCK is later.
static void UpdateClockFloor(lib_agg::FAgg &agg, algo::UnTime clock) {
    if (clock > agg.clock_floor) {
        agg.clock_floor = clock;
    }
}

// Add COUNT records whose values sum to SUM into the aggregate of PANE.
static void Accumulate(lib_agg::FPane &pane, u64 count, i64 sum) {
    pane.count += count;
    pane.sum += sum;
}

// Return the group record of AGG for GROUP, creating it when the group has no
// pane yet.
static lib_agg::FGroup &GetGroup(lib_agg::FAgg &agg, algo::strptr group) {
    lib_agg::FGroup *ret = lib_agg::ind_group_Find(agg, group);
    if (!ret) {
        ret = &lib_agg::group_Alloc();
        ret->p_agg = &agg;
        ret->group = group;
        vrfy(lib_agg::group_XrefMaybe(*ret), algo_lib::_db.errtext);
    }
    return *ret;
}

// Create the pane of GROUP covering event time START up to END, empty and
// open, and return it.  The pane joins its group's list at its place in start
// order.
static lib_agg::FPane &CreatePane(lib_agg::FGroup &group, algo::UnTime start, algo::UnTime end) {
    lib_agg::FAgg &agg = *group.p_agg;
    lib_agg::FPane &pane = lib_agg::pane_Alloc();
    pane.p_agg = &agg;
    pane.p_group = &group;
    pane.key.start = start;
    pane.key.group = group.group;
    pane.firekey.end = end;
    pane.firekey.group = group.group;
    vrfy(lib_agg::pane_XrefMaybe(pane), algo_lib::_db.errtext);
    lib_agg::FPane *before = NULL;
    ind_beg(lib_agg::group_zd_pane_curs, other, group) {
        if (other.key.start > start) {
            before = &other;
            break;
        }
    }ind_end;
    lib_agg::zd_pane_InsertBefore(group, pane, before);
    lib_agg::bh_open_Insert(agg, pane);
    return pane;
}

// Move session PANE to cover event time START up to END, keeping its hash
// entry and its place in whichever heap holds it.  Its place in the group list
// stays right, because a merge only grows a session over its neighbors.
static void SetRange(lib_agg::FPane &pane, algo::UnTime start, algo::UnTime end) {
    lib_agg::FAgg &agg = *pane.p_agg;
    lib_agg::ind_pane_Remove(agg, pane);
    pane.key.start = start;
    vrfy(lib_agg::ind_pane_InsertMaybe(agg, pane), algo_lib::_db.errtext);
    pane.firekey.end = end;
    if (lib_agg::bh_open_InBheapQ(pane)) {
        lib_agg::bh_open_Reheap(agg, pane);
    }
    if (lib_agg::bh_fired_InBheapQ(pane)) {
        lib_agg::bh_fired_Reheap(agg, pane);
    }
}

// Move PANE from the open heap of its aggregation to the fired heap, where it
// waits out the allowed lateness.
static void MarkFired(lib_agg::FPane &pane) {
    lib_agg::FAgg &agg = *pane.p_agg;
    lib_agg::bh_open_Remove(agg, pane);
    pane.state = lib_agg::Panestate(lib_agg_Panestate_fired);
    lib_agg::bh_fired_Insert(agg, pane);
}

// Move fired PANE back to the open heap, because a merge moved its end past
// the clock and it has to fire again when the clock gets there.
static void MarkOpen(lib_agg::FPane &pane) {
    lib_agg::FAgg &agg = *pane.p_agg;
    lib_agg::bh_fired_Remove(agg, pane);
    pane.state = lib_agg::Panestate(lib_agg_Panestate_open);
    lib_agg::bh_open_Insert(agg, pane);
}

// Retire fired PANE: its lateness has run out, so it leaves the fired heap and
// waits on the retire list for Settle to delete it.
static void MarkRetired(lib_agg::FPane &pane) {
    lib_agg::FAgg &agg = *pane.p_agg;
    lib_agg::bh_fired_Remove(agg, pane);
    pane.state = lib_agg::Panestate(lib_agg_Panestate_retired);
    lib_agg::zd_retire_Insert(agg, pane);
}

// Bring the panes of AGG up to its clock.  An open pane whose end the clock has passed fires, which
// puts it on the fire list.  A fired pane whose lateness has also run out retires.  With no
// lateness a pane does both in one call, and is emitted before it is deleted because Settle clears
// the fire list first.
static void Advance(lib_agg::FAgg &agg) {
    algo::UnTime clock = lib_agg::GetClock(agg);
    lib_agg::FPane *pane = NULL;
    while ((pane = lib_agg::bh_open_First(agg)) != NULL && lib_agg::GetPaneEnd(*pane) <= clock) {
        MarkFired(*pane);
        lib_agg::zd_fire_Insert(agg, *pane);
    }
    while ((pane = lib_agg::bh_fired_First(agg)) != NULL && lib_agg::GetPaneEnd(*pane) + agg.lateness <= clock) {
        MarkRetired(*pane);
    }
}

// Add a record of GROUP stamped EVENT_TIME and carrying VALUE to every fixed
// window of AGG that contains it and is still inside its lateness at CLOCK.
// Return true when at least one window took the record.
static bool AddWindowRecord(lib_agg::FAgg &agg, algo::strptr group, algo::UnTime event_time, i64 value, algo::UnTime clock) {
    algo::UnTime last = GetLastWindowStart(agg, event_time);
    i64 nwindow = agg.size.value / agg.slide.value;
    bool accept = false;
    for (i64 i = 0; i < nwindow; i++) {
        lib_agg::Panekey key;
        key.start = last - agg.slide * i;
        key.group = group;
        if (key.start + agg.size + agg.lateness > clock) {
            lib_agg::FPane *pane = lib_agg::ind_pane_Find(agg, key);
            if (!pane) {
                pane = &CreatePane(GetGroup(agg, group), key.start, key.start + agg.size);
            }
            Accumulate(*pane, 1, value);
            if (lib_agg::FiredQ(*pane)) {
                lib_agg::zd_fire_Insert(agg, *pane);
            }
            accept = true;
        }
    }
    return accept;
}

// Add a record of GROUP stamped EVENT_TIME and carrying VALUE to the session
// windows of AGG, as of CLOCK, and return whether it was taken.
// The record's own window runs from EVENT_TIME to EVENT_TIME plus the gap, and every session of
// the group that it overlaps or touches merges into the earliest of them, so a silence of exactly
// the gap stays inside one session.  The merged sessions are contiguous in the group's list.  A
// session that had fired makes the merge fired too, since part of it was already emitted.  The
// merged session then returns to open if its end is past the clock, or goes onto the fire list to
// be emitted again.
// A record that reaches no session is refused when its own window's lateness has run out.  One that
// reaches a session is always taken, since a held session is inside its lateness.  A retired
// session waits for Settle and takes no record.
static bool AddSessionRecord(lib_agg::FAgg &agg, algo::strptr group, algo::UnTime event_time, i64 value, algo::UnTime clock) {
    algo::UnTime start = event_time;
    algo::UnTime end = event_time + agg.gap;
    lib_agg::FGroup *grp = lib_agg::ind_group_Find(agg, group);
    lib_agg::FPane *target = NULL;
    if (grp) {
        ind_beg(lib_agg::group_zd_pane_curs, pane, *grp) {
            if (pane.state != lib_agg_Panestate_retired && pane.key.start <= end && start <= lib_agg::GetPaneEnd(pane)) {
                target = &pane;
                break;
            }
        }ind_end;
    }
    bool accept = target != NULL || end + agg.lateness > clock;
    if (accept && !target) {
        target = &CreatePane(GetGroup(agg, group), start, end);
    } else if (accept) {
        algo::UnTime merged_start = start < target->key.start ? start : target->key.start;
        algo::UnTime merged_end = end > lib_agg::GetPaneEnd(*target) ? end : lib_agg::GetPaneEnd(*target);
        bool fired = lib_agg::FiredQ(*target);
        lib_agg::FPane *next = NULL;
        while ((next = lib_agg::group_zd_pane_Next(*target)) != NULL && next->state != lib_agg_Panestate_retired && next->key.start <= merged_end) {
            if (lib_agg::GetPaneEnd(*next) > merged_end) {
                merged_end = lib_agg::GetPaneEnd(*next);
            }
            fired = fired || lib_agg::FiredQ(*next);
            Accumulate(*target, next->count, next->sum);
            lib_agg::pane_Delete(*next);
        }
        SetRange(*target, merged_start, merged_end);
        if (fired && !lib_agg::FiredQ(*target)) {
            MarkFired(*target);
        }
    }
    if (accept) {
        Accumulate(*target, 1, value);
        if (lib_agg::FiredQ(*target) && lib_agg::GetPaneEnd(*target) > clock) {
            MarkOpen(*target);
        } else if (lib_agg::FiredQ(*target)) {
            lib_agg::zd_fire_Insert(agg, *target);
        }
    }
    return accept;
}

// Create the aggregation named NAME with fixed windows and return it.  SIZE is
// the window length in event time and SLIDE the distance between window
// starts, which divides SIZE; a SLIDE equal to SIZE gives tumbling windows.
// BOUND is how far out of order records may arrive, so the clock trails the
// latest event time by that much.  LATENESS is how long a fired pane still
// accepts records.  The name must be new.
lib_agg::FAgg &lib_agg::CreateAgg(algo::strptr name, algo::UnDiff size, algo::UnDiff slide, algo::UnDiff bound, algo::UnDiff lateness) {
    vrfy(slide.value > 0 && size.value >= slide.value && size.value % slide.value == 0
         , tempstr() << "lib_agg.bad_window" << Keyval("agg", name) << Keyval("size", size) << Keyval("slide", slide)
         << Keyval("comment", "the slide must be positive and divide the size"));
    lib_agg::FAgg &agg = lib_agg::agg_Alloc();
    agg.agg = name;
    agg.size = size;
    agg.slide = slide;
    agg.bound = bound;
    agg.lateness = lateness;
    vrfy(lib_agg::agg_XrefMaybe(agg), algo_lib::_db.errtext);
    return agg;
}

// Create the aggregation named NAME with session windows and return it.  GAP is
// the silence after which a group's session closes.  BOUND and LATENESS are as
// for CreateAgg.  The name must be new.
lib_agg::FAgg &lib_agg::CreateSessionAgg(algo::strptr name, algo::UnDiff gap, algo::UnDiff bound, algo::UnDiff lateness) {
    vrfy(gap.value > 0, tempstr() << "lib_agg.bad_gap" << Keyval("agg", name) << Keyval("gap", gap));
    lib_agg::FAgg &agg = lib_agg::agg_Alloc();
    agg.agg = name;
    agg.gap = gap;
    agg.bound = bound;
    agg.lateness = lateness;
    vrfy(lib_agg::agg_XrefMaybe(agg), algo_lib::_db.errtext);
    return agg;
}

// Add one record of GROUP stamped EVENT_TIME and carrying VALUE to AGG, then bring AGG up to its
// clock.  The record joins every window that contains it.  Return true when a window took the
// record, and false when every window it belongs to was past its lateness, in which case the
// record changes nothing but the clock.  Afterwards the fire list holds every pane the client now
// has to emit.
bool lib_agg::AddRecord(lib_agg::FAgg &agg, algo::strptr group, algo::UnTime event_time, i64 value) {
    algo::UnTime clock = lib_agg::GetClock(agg);
    bool accept = lib_agg::SessionQ(agg)
        ? AddSessionRecord(agg, group, event_time, value, clock)
        : AddWindowRecord(agg, group, event_time, value, clock);
    UpdateMaxEventTime(agg, event_time);
    Advance(agg);
    return accept;
}

// Finish the round of AGG once the client has emitted every pane on its fire
// list: clear the list, and delete every pane whose lateness has run out, and
// every group left with no pane.
void lib_agg::Settle(lib_agg::FAgg &agg) {
    lib_agg::zd_fire_RemoveAll(agg);
    while (lib_agg::FPane *pane = lib_agg::zd_retire_RemoveFirst(agg)) {
        lib_agg::FGroup &group = *pane->p_group;
        lib_agg::pane_Delete(*pane);
        if (lib_agg::zd_pane_EmptyQ(group)) {
            lib_agg::group_Delete(group);
        }
    }
}

// Recreate in AGG a pane that a snapshot recorded, and return it.  KEY is its
// window start and group, END its window end, STATE whether it had fired, and
// COUNT and SUM its aggregate.  A restored pane is not put on the fire list,
// since a pane that had fired was already emitted before the snapshot was
// taken.
lib_agg::FPane &lib_agg::RestorePane(lib_agg::FAgg &agg, lib_agg::Panekey &key, algo::UnTime end, lib_agg::Panestate state, u64 count, i64 sum) {
    lib_agg::FPane &pane = CreatePane(GetGroup(agg, key.group), key.start, end);
    Accumulate(pane, count, sum);
    if (state == lib_agg_Panestate_fired) {
        MarkFired(pane);
    }
    return pane;
}

// Restore the clock of AGG from a snapshot: MAX_EVENT_TIME is the latest event
// time it had seen, and CLOCK_FLOOR the floor its reader had raised.
void lib_agg::RestoreClock(lib_agg::FAgg &agg, algo::UnTime max_event_time, algo::UnTime clock_floor) {
    UpdateMaxEventTime(agg, max_event_time);
    UpdateClockFloor(agg, clock_floor);
}

// Empty AGG: delete every group and pane, and put its clock back at the start, so AGG reads as
// just created with its window settings unchanged.  A reader calls this before it restores a
// snapshot into an aggregation it already used.
// Every group holds a pane, and every pane waits on the open heap, the fired heap or the retire
// list, so deleting the group of whichever pane comes first until all three are empty deletes
// every group.
void lib_agg::ClearAgg(lib_agg::FAgg &agg) {
    bool more = true;
    while (more) {
        lib_agg::FPane *pane = lib_agg::bh_open_First(agg);
        pane = pane ? pane : lib_agg::bh_fired_First(agg);
        pane = pane ? pane : lib_agg::zd_retire_First(agg);
        more = pane != NULL;
        if (pane) {
            lib_agg::group_Delete(*pane->p_group);
        }
    }
    agg.max_event_time = algo::UnTime();
    agg.clock_floor = algo::UnTime();
}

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
void lib_agg::AdvanceClock(lib_agg::FAgg &agg, algo::UnTime clock) {
    UpdateClockFloor(agg, clock);
    Advance(agg);
}
