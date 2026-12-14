// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: atf_amc (exe) -- Unit tests for amc (see amctest table)
// Exceptions: yes
// Header: include/atf_amc.h
//

#include "include/algo.h"
#include "include/gen/atf_amc_gen.h"
#include "include/gen/atf_amc_gen.inl.h"

namespace atf_amc { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/atf_amc/atree.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_atree_test1(); // atfdb.amctest:atree_test1
    // void amctest_atree_test2(); // atfdb.amctest:atree_test2
    // void amctest_atree_RangeSearch(); // atfdb.amctest:atree_RangeSearch

    // -------------------------------------------------------------------
    // cpp/atf_amc/bheap.cpp
    //

    //
    // Insert 100 ascending values in bheap
    // - ascending
    // - descending
    // - mixed
    // Check they are inserted and read in the same order
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_BheapInsert100(); // atfdb.amctest:BheapInsert100
    // void amctest_BheapCursor(); // atfdb.amctest:BheapCursor
    // void bh_typec_FirstChanged();
    // void amctest_BhFirstChanged1(); // atfdb.amctest:BhFirstChanged1
    // void amctest_BhFirstChanged2(); // atfdb.amctest:BhFirstChanged2
    // void amctest_BhFirstChanged3(); // atfdb.amctest:BhFirstChanged3

    // -------------------------------------------------------------------
    // cpp/atf_amc/bheaphead.cpp
    //

    // OnXref hook for FHeadGroup.bh_heap_elem: record the firing on the row
    //     (user-implemented function, prototype is in amc-generated header)
    // void bh_heap_elem_OnXref(atf_amc::FHeadGroup &parent, atf_amc::FHeapElem &row); // dmmeta.ffunc:atf_amc.FHeadGroup.bh_heap_elem.OnXref

    // OnUnref hook for FHeadGroup.bh_heap_elem: record the firing on the row
    // void bh_heap_elem_OnUnref(atf_amc::FHeadGroup &parent, atf_amc::FHeapElem &row); // dmmeta.ffunc:atf_amc.FHeadGroup.bh_heap_elem.OnUnref

    // Step of FDb.bh_time_entry_head: delete the first entry
    // void bh_time_entry_head_Step(); // dmmeta.fstep:atf_amc.FDb.bh_time_entry_head

    // Step of FDb.bh_time_entry_recur: delete the first entry
    // void bh_time_entry_recur_Step(); // dmmeta.fstep:atf_amc.FDb.bh_time_entry_recur

    // Step of FDb.bh_time_entry_once: delete the first entry
    // void bh_time_entry_once_Step(); // dmmeta.fstep:atf_amc.FDb.bh_time_entry_once

    // Fill the Bheap with a head and its twin with N rows whose keys are drawn below
    // N/2+1, so that keys repeat.  Check the cursors, then drain both and check
    // that they agree at every step.  The sizes cross the boundary of the run, of
    // the root's children and of the first heap levels.
    // void amctest_BheapHeadOrder(); // atfdb.amctest:BheapHeadOrder

    // Check that the Bheap with a head agrees with its twin under random operations
    // over a large heap, over 20 rows, where most rows live in the run, and over 60
    // rows, where the run and the heap below it trade rows constantly.
    // void amctest_BheapHeadRandomOp(); // atfdb.amctest:BheapHeadRandomOp

    // Drive a row into the gap between the two largest rows of a full run while the
    // array is exactly full.  Making room demotes the root into the heap, so the
    // row has to go into the run, below the old root; a row sent to the heap as
    // well would take a second new slot that the array does not have.  The insert
    // path places 1937 between 1936 and 1938 of 63 rows.  The Reheap path moves a
    // heap row of 64, the 2000, to 1935 between 1934 and 1936.
    // void amctest_BheapHeadFullGap(); // atfdb.amctest:BheapHeadFullGap

    // Insert 100 rows in ascending key order, so each lands at or above the root and
    // the run holds the root alone.  Check that a walk of the best 10 with curs reads
    // them in order and leaves the run as it was, and that a full walk nests inside
    // it.  Check that a walk with fillcurs reads the same rows and leaves them in the
    // run, so the pops that follow take them in order.
    // void amctest_BheapHeadFillcurs(); // atfdb.amctest:BheapHeadFillcurs

    // Exercise a Bheap with a head owned by a record.  300 rows join it through
    // their xref, and each joining fires OnXref once.  A key change through the
    // generated Set moves a row without firing a callback.  Removing rows fires
    // OnUnref and compacts the pointer array once the rows fill less than a quarter
    // of it.  Deleting the group deletes the remaining rows through the cascade.
    // void amctest_BheapHeadGroup(); // atfdb.amctest:BheapHeadGroup

    // Drive a TimeHookOnce step from a Bheap with a head: the step's time hook follows the
    // first row of the heap through inserts, key changes and deletes, as it does
    // for the Bheap of amctest fstep_TimeHookOnce.
    // void amctest_BheapHeadFstep(); // atfdb.amctest:BheapHeadFstep

    // Drive a TimeHookRecur step from a Bheap with a head: the step's time hook is scheduled
    // while the heap holds a row and descheduled when it empties, whichever way
    // the rows leave it.
    // void amctest_BheapHeadTimeHookRecur(); // atfdb.amctest:BheapHeadTimeHookRecur

    // Exercise the memory of a Bheap with a head: Reserve makes room without changing the
    // rows, RemoveAll empties the heap and keeps the array, Dealloc frees it, and
    // the heap works again after both.  The unordered cursor visits every row
    // once, in the run and below it.
    // void amctest_BheapHeadMemory(); // atfdb.amctest:BheapHeadMemory

    // Drive an InlineOnce step from a Bheap with a head: each pass of the main loop steps
    // every entry whose time has passed, first to last, and leaves the entries
    // whose time is still ahead.
    // void amctest_BheapHeadInlineOnce(); // atfdb.amctest:BheapHeadInlineOnce

    // Mirror a bool field on a Bheap with a head through dmmeta.fcond: a record is in
    // the heap exactly while its heaped field is true.  Setting the field inserts or
    // removes the record, setting it to the value it holds does nothing, and
    // deleting a member record unlinks it.  The heap orders its members by prio.
    // void amctest_BheapHeadFcond(); // atfdb.amctest:BheapHeadFcond

    // Update a row of a table read with update:Y when a Bheap with a head orders
    // the table by the value the update changes.  The update takes the row out of
    // the heap before the copy and puts it back after it, so the heap orders the
    // row by its new value.
    // void amctest_BheapHeadUpdateMaybe(); // atfdb.amctest:BheapHeadUpdateMaybe

    // Benchmark the Bheap, the Bheap with a head and the Atree as priority queues at
    // sizes from 16 rows to 4M rows.  Each structure builds the heap, runs 500K
    // operations of each workload, then drains it.  Print one line per size and
    // workload with the nanoseconds per operation of each structure.
    // void amctest_PerfBheapHead(); // atfdb.amctest:PerfBheapHead

    // -------------------------------------------------------------------
    // cpp/atf_amc/bigend.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_BigEndian(); // atfdb.amctest:BigEndian
    // void amctest_BigendFconst(); // atfdb.amctest:BigendFconst

    // -------------------------------------------------------------------
    // cpp/atf_amc/bitfld.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TestBitfld(); // atfdb.amctest:TestBitfld
    // void amctest_TestBitfld2(); // atfdb.amctest:TestBitfld2

    // Big-endian bitfield test.
    // Set bits 0..4
    // Set bits 8..12
    // Set bits 0..4 again
    // At each step, check that total field has the expected value
    // void amctest_BitfldNet(); // atfdb.amctest:BitfldNet
    // void amctest_BitfldTuple(); // atfdb.amctest:BitfldTuple

    // Fconst on a bitfld field: the field has no direct member, so the numeric
    // fallback of ReadStrptrMaybe stores through the generated Set
    // void amctest_BitfldFconst(); // atfdb.amctest:BitfldFconst
    // void amctest_BitfldBitset(); // atfdb.amctest:BitfldBitset

    // Bitfld on a global (FDb) ctype: the default value is applied at init,
    // and Get/Set take no parent argument.
    // void amctest_BitfldGlobal(); // atfdb.amctest:BitfldGlobal

    // -------------------------------------------------------------------
    // cpp/atf_amc/bitset.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_BitsetTary64(); // atfdb.amctest:BitsetTary64
    // void amctest_BitsetInlary16(); // atfdb.amctest:BitsetInlary16
    // void amctest_BitsetVal8(); // atfdb.amctest:BitsetVal8
    // void amctest_BitsetVal64(); // atfdb.amctest:BitsetVal64
    // void amctest_BitsetVal128(); // atfdb.amctest:BitsetVal128
    // void amctest_BitsetBitcurs(); // atfdb.amctest:BitsetBitcurs

    // -------------------------------------------------------------------
    // cpp/atf_amc/blkhash.cpp
    //

    // Insert/Find semantics: exact lookup, idempotent re-insert, duplicate-key
    // rejection, block accounting (one block per (id, 4096-aligned seq region))
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_BlkhashInsertMaybe(); // atfdb.amctest:BlkhashInsertMaybe

    // Remove semantics: no-op on non-member, block freed when its last slot
    // clears, freed region usable again, bucket array growth past 4 blocks
    // void amctest_BlkhashRemove(); // atfdb.amctest:BlkhashRemove

    // Cursor visits every member exactly once
    // void amctest_BlkhashCurs(); // atfdb.amctest:BlkhashCurs

    // XrefMaybe inserts into the Blkhash index and reports duplicate keys
    // void amctest_BlkhashXref(); // atfdb.amctest:BlkhashXref

    // Rolling-window benchmark: 10M appends over a 1M-element window with 3
    // near-tail lookups per append, run once against the Thash twin and once
    // against the Blkhash index.
    // void amctest_PerfBlkhashRolling(); // atfdb.amctest:PerfBlkhashRolling

    // Growth by bucket splits: 5000 streams, one row each, take the index from 4
    // buckets to 5000.  Check that every row stays reachable, the cursor visits each
    // one once, and the index holds as many buckets as blocks.
    // void amctest_BlkhashSplit(); // atfdb.amctest:BlkhashSplit

    // Growth benchmark: 2M streams, one row each, so every insert makes a block.
    // Report the slowest single insert beside the mean; it is the re-chain of every
    // block when the bucket array doubles at a power of two.
    // void amctest_PerfBlkhashGrow(); // atfdb.amctest:PerfBlkhashGrow

    // Thash growth benchmark: 2M rows inserted one at a time.  Time each insert that
    // grows the bucket array and report it with the row count it grew at; a Thash
    // rehashes every row in one call.
    // void amctest_PerfThashGrow(); // atfdb.amctest:PerfThashGrow

    // -------------------------------------------------------------------
    // cpp/atf_amc/cascdel.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void key_Cleanup(atf_amc::FCascdel &parent); // dmmeta.ffunc:atf_amc.FCascdel.key.Cleanup

    // ptr
    // void amctest_CascdelPtr(); // atfdb.amctest:CascdelPtr

    // ptrary
    // void amctest_CascdelPtrary(); // atfdb.amctest:CascdelPtrary

    // ptrary - chain
    // void amctest_CascdelPtraryChain(); // atfdb.amctest:CascdelPtraryChain

    // ptrary - heaplike
    // void amctest_CascdelPtraryHeap(); // atfdb.amctest:CascdelPtraryHeap

    // ptrary - heaplike, chain: recursion through the delete-until-empty walk
    // void amctest_CascdelPtraryHeapChain(); // atfdb.amctest:CascdelPtraryHeapChain

    // ptrary - heaplike, with a cascade edge between two members of the same array.
    // Deleting c2 (visited first by Cascdel) cascade-deletes its sibling c1, whose
    // removal from the array must see the array's true state, not a count zeroed up
    // front, which would read elems[-1] and leave the count at (u64)-1.
    // void amctest_CascdelPtraryHeapSibling(); // atfdb.amctest:CascdelPtraryHeapSibling

    // thash
    // void amctest_CascdelThash(); // atfdb.amctest:CascdelThash

    // thash - chain
    // void amctest_CascdelThashChain(); // atfdb.amctest:CascdelThashChain

    // bheap
    // void amctest_CascdelBheap(); // atfdb.amctest:CascdelBheap

    // bheap - chain
    // void amctest_CascdelBheapChain(); // atfdb.amctest:CascdelBheapChain

    // zdlist
    // void amctest_CascdelZdlist(); // atfdb.amctest:CascdelZdlist

    // zdlist - chain
    // void amctest_CascdelZdlistChain(); // atfdb.amctest:CascdelZdlistChain

    // atree
    // void amctest_CascdelAtree(); // atfdb.amctest:CascdelAtree

    // atree - chain
    // void amctest_CascdelAtreeChain(); // atfdb.amctest:CascdelAtreeChain

    // Build a 1M-deep chain whose links cycle through the Ptrary, Llist, Bheap, Atree
    // and Ptr indexes, delete its root, and check that the delete keeps the stack flat.
    // 1. Build the chain; check that every row is live.
    // 2. Delete the root; check that every row is gone.
    // void amctest_CascdelDeepChain(); // atfdb.amctest:CascdelDeepChain

    // Delete a part in each way it can go, and check that the record holding it goes along.
    // 1. Delete a part; check that its record went and the owner's list is empty.
    // 2. Delete a record; check that its part went, once (a second delete of the part stops
    // the process with tpool_double_delete).
    // 3. Delete an owner whose list holds the parts of two records; check that both parts and
    // both records went.
    // void amctest_CascdelDelparent(); // atfdb.amctest:CascdelDelparent

    // Delete a part of either kind held through FDispwhole.part, a field of dispatch type with
    // delparent:Y, and check that the whole goes with it; delete a whole, and check that its part goes
    // and the delete stops there.
    // 1. Make a whole and a part of the first kind; check that the whole's field holds the part.
    // 2. Delete the part; check that no whole and no part is left.
    // 3. Make a whole and a part of the second kind; delete the whole; check that no whole and no
    // part is left.
    // void amctest_CascdelDispparent(); // atfdb.amctest:CascdelDispparent

    // -------------------------------------------------------------------
    // cpp/atf_amc/cdlist.cpp
    //

    //
    // create list item, check if it is not in list
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_CdlistItemDfltCtor(); // atfdb.amctest:CdlistItemDfltCtor

    //
    // Create empty list, check if it is really empty
    //
    // void amctest_CdlistDfltCtor(); // atfdb.amctest:CdlistDfltCtor

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_CdlistInsert1(); // atfdb.amctest:CdlistInsert1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_CdlistInsert2(); // atfdb.amctest:CdlistInsert2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_CdlistInsert3(); // atfdb.amctest:CdlistInsert3

    //
    // Insert 100 items to the list, remove first item 100 times
    // Then try on empty list
    //
    // void amctest_CdlistRemoveFirst(); // atfdb.amctest:CdlistRemoveFirst

    //
    // Insert 100 elements, Remove them in "random" order
    //
    // void amctest_CdlistRemove(); // atfdb.amctest:CdlistRemove

    //
    // Flush empty list
    //
    // void amctest_CdlistFlushEmpty(); // atfdb.amctest:CdlistFlushEmpty

    //
    // Flush 100 elements
    //
    // void amctest_CdlistFlush100(); // atfdb.amctest:CdlistFlush100

    //
    // InsertMaybe:
    // 1) try insert 1 element, check if inserted
    // 2) try insert the same element, check if not inserted
    // 3) try insert other element, check if inserted
    //
    // void amctest_CdlistInsertMaybe(); // atfdb.amctest:CdlistInsertMaybe

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_CdlistInsertHead1(); // atfdb.amctest:CdlistInsertHead1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_CdlistInsertHead2(); // atfdb.amctest:CdlistInsertHead2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_CdlistInsertHead3(); // atfdb.amctest:CdlistInsertHead3
    // void amctest_CdlistRotateFirst(); // atfdb.amctest:CdlistRotateFirst

    // -------------------------------------------------------------------
    // cpp/atf_amc/cleanup.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void field1_Cleanup(atf_amc::AmcCleanup2 &cleanup2); // dmmeta.ffunc:atf_amc.AmcCleanup2.field1.Cleanup
    // void field2_Cleanup(atf_amc::AmcCleanup2 &cleanup2); // dmmeta.ffunc:atf_amc.AmcCleanup2.field2.Cleanup
    // void amctest_CleanupOrder(); // atfdb.amctest:CleanupOrder

    // -------------------------------------------------------------------
    // cpp/atf_amc/cmp.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Fcmp(); // atfdb.amctest:Fcmp

    // fcmp on a Smallstr field: the field itself is the char array, so the
    // comparison reads it through the field's Getary/Nextchar
    // void amctest_SmallstrFcmp(); // atfdb.amctest:SmallstrFcmp

    // fcmp on a padded Smallstr field: the comparison reads the value through
    // Getary, which excludes the pad bytes, so neither the length tiebreak nor
    // the versionsort digit walk sees the padding
    // void amctest_SmallstrFcmpPad(); // atfdb.amctest:SmallstrFcmpPad

    // Lt for a ctype whose single field is an Upptr: compares the pointer values
    // void amctest_UpptrLtSingleField(); // atfdb.amctest:UpptrLtSingleField

    // Field-level Lt for an fcmp field whose arg type defines Cmp but no Lt
    // (ccmp order:N): the comparison goes through Cmp
    // void amctest_ErrcodeLtField(); // atfdb.amctest:ErrcodeLtField

    // Lt for an ordered ctype whose single field's type defines Cmp but no Lt
    // (ccmp order:N): the comparison goes through Cmp
    // void amctest_ErrcodeLtSingleField(); // atfdb.amctest:ErrcodeLtSingleField

    // Check that an rpascal string whose count byte exceeds its capacity reads, copies and
    // appends as a full string, and touches no byte outside its struct.
    // 1. Fill six adjacent Smallstr50 with a guard byte and set the count byte of the
    // first one to 255.
    // 2. Check that ch_N returns 50 and that the printed string is 50 bytes.
    // 3. Copy the first string onto the second, by assignment and by copy construction;
    // check that the copy holds 50 bytes and that the guard strings are unchanged.
    // 4. Append to an over-long string; check that it stays at 50 and the guards hold.
    // void amctest_RpascalCountClamp(); // atfdb.amctest:RpascalCountClamp

    // -------------------------------------------------------------------
    // cpp/atf_amc/cslist.cpp
    //

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_CslistInsertHead1(); // atfdb.amctest:CslistInsertHead1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_CslistInsertHead2(); // atfdb.amctest:CslistInsertHead2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_CslistInsertHead3(); // atfdb.amctest:CslistInsertHead3

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_CslistInsert1(); // atfdb.amctest:CslistInsert1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_CslistInsert2(); // atfdb.amctest:CslistInsert2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_CslistInsert3(); // atfdb.amctest:CslistInsert3

    //
    // Insert 100 items to the list, remove first item 100 times
    // Then try on empty list
    //
    // void amctest_CslistRemoveFirst(); // atfdb.amctest:CslistRemoveFirst

    //
    // Insert 100 elements, Remove them in "random" order
    //
    // void amctest_CslistRemove(); // atfdb.amctest:CslistRemove
    // void cs_t_typec_FirstChanged();

    //
    // Insert 3 items, check trigger fires only for the first
    //
    // void amctest_CslistFirstChangedInsert(); // atfdb.amctest:CslistFirstChangedInsert

    //
    // Insert 3 items
    // RemoveFirst 3 items, check trigger fires for each
    // RemoveFirst from empty list, check trigger does not fire
    // void amctest_CslistFirstChangedRemoveFirst(); // atfdb.amctest:CslistFirstChangedRemoveFirst

    //
    // Insert 4 items
    // Remove in the following order, check trigger:
    // first (first) - fires
    // third (middle) - does not fire
    // fourth (tail) - does not fire
    // second - (the only) - fires
    //
    // void amctest_CslistFirstChangedRemove(); // atfdb.amctest:CslistFirstChangedRemove

    //
    // Insert 100 items
    // Flush
    // Trigger fires once
    //
    // void amctest_CslistFirstChangedFlush(); // atfdb.amctest:CslistFirstChangedFlush
    // void csl_h_typec_FirstChanged();

    //
    // Insert 3 items, check the trigger fires for each
    //
    // void amctest_CslistHeadFirstChangedInsert(); // atfdb.amctest:CslistHeadFirstChangedInsert
    // void amctest_CslistRotateFirst(); // atfdb.amctest:CslistRotateFirst

    // -------------------------------------------------------------------
    // cpp/atf_amc/delptr.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Delptr(); // atfdb.amctest:Delptr

    // -------------------------------------------------------------------
    // cpp/atf_amc/dispatch.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_DispRead1(); // atfdb.amctest:DispRead1
    // void amctest_DispRead2(); // atfdb.amctest:DispRead2
    // void amctest_DispRead3(); // atfdb.amctest:DispRead3
    // void amctest_DispRead4(); // atfdb.amctest:DispRead4

    // Check that dispatch read supports both lowercase and uppercase versions
    // void amctest_DispReadSsimfile(); // atfdb.amctest:DispReadSsimfile
    // void amctest_TestDispFilter(); // atfdb.amctest:TestDispFilter
    // void amctest_TestDispFilter2(); // atfdb.amctest:TestDispFilter2
    // void amctest_TestDispFilter3(); // atfdb.amctest:TestDispFilter3
    // void amctest_TestDispFilter4(); // atfdb.amctest:TestDispFilter4

    // Set a field of dispatch type to each member, and check each typed Get, the case and Remove.
    // 1. Check that a new query holds no requester: EmptyQ, and both Gets return NULL.
    // 2. Set req to a FReqA: check that GetFReqA returns it, GetFReqB NULL, the case is FReqA's.
    // 3. Set req to a FReqB: check that GetFReqA returns NULL and GetFReqB returns it.
    // 4. Remove the FReqA, which req does not hold: check that req still holds the FReqB.
    // 5. Remove the FReqB: check that req is empty and its case is the default.
    // void amctest_DispRefGet(); // atfdb.amctest:DispRefGet

    // Insert queries under requesters of two kinds through one field of dispatch type.
    // 1. Make query 1 hold a FReqA and query 2 a FReqB, and xref both: check that each
    // requester's zd_query holds exactly its own query.
    // 2. Delete query 1: check that the FReqA's list is empty and the FReqB's list holds query 2.
    // 3. Delete query 2: check that the FReqB's list is empty.
    // void amctest_DispRefXref(); // atfdb.amctest:DispRefXref

    // Delete an owner whose field of dispatch type holds a requester, and check the cascade.
    // 1. Make owner A hold a FReqA with two queries, and owner B a FReqB with one query,
    // each requester entering its owner's req through its own p_owner.
    // 2. Delete owner A: check that its FReqA and both its queries are gone, and that the
    // FReqB and its query remain.
    // 3. Delete owner B: check that no query and no FReqA remains.
    // void amctest_DispRefCascdel(); // atfdb.amctest:DispRefCascdel

    // Enter requesters of two kinds into one owner's field of dispatch type through their own Upptrs.
    // 1. Enter a FReqA under the owner: check that req holds it as a FReqA.
    // 2. Enter a FReqB under the same owner: check that XrefMaybe refuses it with duplicate_key
    // and that req still holds the FReqA.
    // 3. Delete the FReqA: check that its Uninit empties req.
    // 4. Enter the FReqB again: check that req now holds it as a FReqB.
    // void amctest_DispRefPtrXref(); // atfdb.amctest:DispRefPtrXref

    // Read two messages into one buffer, and check the dispatch value each read returns.
    // 1. Read a Varlen2Msg into an empty buffer: check that the value's case is Varlen2Msg and
    // its pointer is the buffer's start.
    // 2. Read a second one: check that its pointer is the first message's end, where the
    // buffer, possibly moved by the growth, now holds it.
    // 3. Read text naming no message: check that the value's pointer is NULL and ReadMsgMaybe
    // returns false.
    // void amctest_DispReadValue(); // atfdb.amctest:DispReadValue

    // Read field key across the messages of dispatch Getdisp through its generated getter:
    // 1. Check that a message with key at the top level and in a nested struct reads the top one.
    // 2. Check that a message with key only in a nested struct reads the nested one.
    // 3. Check that a message with no key, and one the row's skipmsg names, read NULL.
    // void amctest_DispGet(); // atfdb.amctest:DispGet

    // -------------------------------------------------------------------
    // cpp/atf_amc/exec.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Exec_Status(); // atfdb.amctest:Exec_Status
    // void amctest_ReadProc(); // atfdb.amctest:ReadProc
    // void amctest_ExecSh(); // atfdb.amctest:ExecSh
    // void amctest_ExecVerbose(); // atfdb.amctest:ExecVerbose

    // -------------------------------------------------------------------
    // cpp/atf_amc/fbuf.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_in_msg_Step(); // dmmeta.fstep:atf_amc.FDb.cd_in_msg
    // void amctest_msgbuf_test0(); // atfdb.amctest:msgbuf_test0
    // void amctest_msgbuf_test1(); // atfdb.amctest:msgbuf_test1
    // void amctest_msgbuf_test1_1(); // atfdb.amctest:msgbuf_test1_1
    // void amctest_msgbuf_test1_2(); // atfdb.amctest:msgbuf_test1_2
    // void amctest_msgbuf_test2(); // atfdb.amctest:msgbuf_test2
    // void amctest_msgbuf_test3(); // atfdb.amctest:msgbuf_test3
    // void amctest_msgbuf_test4(); // atfdb.amctest:msgbuf_test4
    // void amctest_msgbuf_test5(); // atfdb.amctest:msgbuf_test5
    // void amctest_msgbuf_test6(); // atfdb.amctest:msgbuf_test6
    // void amctest_msgbuf_test7(); // atfdb.amctest:msgbuf_test7
    // void amctest_msgbuf_test8(); // atfdb.amctest:msgbuf_test8
    // void amctest_msgbuf_test9(); // atfdb.amctest:msgbuf_test9
    // void amctest_msgbuf_test10(); // atfdb.amctest:msgbuf_test10
    // void amctest_msgbuf_extra_test(); // atfdb.amctest:msgbuf_extra_test
    // void amctest_linebuf_test1(); // atfdb.amctest:linebuf_test1
    // void amctest_linebuf_test2(); // atfdb.amctest:linebuf_test2
    // void amctest_linebuf_test3(); // atfdb.amctest:linebuf_test3
    // void amctest_linebuf_test4(); // atfdb.amctest:linebuf_test4
    // void amctest_linebuf_test5(); // atfdb.amctest:linebuf_test5
    // void amctest_bytebuf_test1(); // atfdb.amctest:bytebuf_test1
    // void amctest_bytebuf_test2(); // atfdb.amctest:bytebuf_test2
    // void amctest_bytebuf_dyn_test1(); // atfdb.amctest:bytebuf_dyn_test1

    // Custom framer: 4 bytes at a time, or, when _db.custom_msglen is set, a frame of that
    // length with a 4-byte header, as a scanner that reads a peer's length field does.
    // void in_custom_ScanMsg(atf_amc::Msgbuf &msgbuf); // dmmeta.ffunc:atf_amc.Msgbuf.in_custom.ScanMsg

    // Check that the generated buffer bounds the length a hand scanner reports.
    // 1. Write 10 bytes and make the scanner report 20; check that GetMsg returns no
    // message and leaves the buffer open.
    // 2. Make the scanner report 4 again; check that the message is served.
    // 3. On a fresh buffer, make it report more than the buffer holds; check that GetMsg
    // waits with the buffer open, and that it serves the message once the buffer grows
    // to the length and the bytes arrive, as a gateway grows a buffer with a frame's bytes.
    // 4. Make it report -1 on a fresh buffer; check the same, with EBADMSG.
    // 5. Make it report 2, below its 4-byte header, on a fresh buffer; check that GetMsg
    // returns no message and ends the buffer with EBADMSG, where a frame of 2 bytes would
    // lose the frame alignment.
    // 6. Force msgvalid with a msglen past the bytes held and call SkipMsg; check that the
    // read cursor stays put and that the buffer ends with EBADMSG.
    // void amctest_FbufScanBound(); // atfdb.amctest:FbufScanBound
    // void amctest_msgbuf_custom(); // atfdb.amctest:msgbuf_custom

    // Read-direction fbuf on a global (FDb) ctype: buffer state and trace counters
    // live on _db, and every generated member access goes through it.
    // void amctest_FbufGlobalRead(); // atfdb.amctest:FbufGlobalRead

    // Write-direction fbuf on a global (FDb) ctype:
    // WriteAll counts written bytes and messages on _db.
    // void amctest_FbufGlobalWrite(); // atfdb.amctest:FbufGlobalWrite

    // Out-direction flow control: the space condition.  A producer writing into a
    // full out buffer has no event to wait for, and a loop that re-judges a condition
    // it cannot bring about keeps the process awake through a congestion episode.
    // The room appears in one place, the drain, so the drain announces it.  An out
    // fbuf latches a congested flag on the write side at three quarters full and arms
    // the space condition once the buffer falls back to one quarter.
    // void amctest_FbufSpaceDrain(); // atfdb.amctest:FbufSpaceDrain

    // Discarding a congested out buffer is a drain: the room appears all at once, so
    // the producer parked on the space condition wakes.
    // void amctest_FbufSpaceRemoveAll(); // atfdb.amctest:FbufSpaceRemoveAll

    // Fill an out buffer by reserve writes past its 256-byte ceiling, and check that
    // the ceiling bounds the backlog, not one answer:
    // 1. Write 100 bytes, then 300 more, by WriteReserve.
    // 2. Check that both are in, 400 bytes, and the buffer is open.
    // 3. Write 8 more bytes by WriteReserve.
    // 4. Check that the buffer still holds 400 bytes, is at eof, records ENOBUFS,
    // and armed its eof condition.
    // 5. Drain 300 bytes, so that a small block fits the space again.
    // 6. Write 8 bytes by WriteAll, BeginAlloc and WriteReserve in turn.
    // 7. Check that every one is refused and the buffer still holds 100 bytes.
    // void amctest_FbufCeiling(); // atfdb.amctest:FbufCeiling

    // Reserve blocks in an out buffer by BeginAllocReserve, the path of a formatted
    // answer, and check that the ceiling closes it as it closes WriteReserve:
    // 1. Reserve 300 bytes, one answer past the 256-byte ceiling.
    // 2. Check that the block is granted and the buffer is open.
    // 3. Reserve 8 more bytes.
    // 4. Check that the block is refused, the buffer still holds 300 bytes, is at
    // eof, records ENOBUFS, and armed its eof condition.
    // void amctest_FbufCeilingAlloc(); // atfdb.amctest:FbufCeilingAlloc

    // Fill an out buffer that has a descriptor and an outflow ready list to the
    // 256-byte ceiling, and check that the close arms the ready list itself, because
    // a peer that stops reading never makes its descriptor writable again:
    // 1. Write 300 bytes by WriteReserve, and take the buffer off the ready list.
    // 2. Write 8 more bytes by WriteReserve.
    // 3. Check that the buffer is at eof, records ENOBUFS, and is on the ready
    // list again.
    // void amctest_FbufCeilingReady(); // atfdb.amctest:FbufCeilingReady

    // Grow an out buffer past its 64-byte reserve, and check that congestion is
    // judged against the reserve and that a drained buffer returns to it:
    // 1. Write 100 bytes by WriteReserve.
    // 2. Check that the buffer grew and is congested.
    // 3. Drain 60 bytes, and check that the buffer is still congested and grown.
    // 4. Drain the last 40 bytes.
    // 5. Check that the drain cleared the latch, armed the space condition, and
    // returned the allocation to 64 bytes.
    // 6. Write 200 bytes by WriteReserve, then discard them with RemoveAll.
    // 7. Check that the discard also returns the allocation to 64 bytes.
    // void amctest_FbufShrink(); // atfdb.amctest:FbufShrink

    // Trim a read buffer that grew past its 64-byte reserve:
    // 1. Grow the buffer to 4096 bytes and write 100 bytes into it.
    // 2. Check that Trim keeps the allocation while the buffer holds bytes.
    // 3. Skip the 100 bytes, and check that Skip alone keeps the allocation, so a handler may
    // hold a pointer into the buffer until the caller trims.
    // 4. Trim, and check that the allocation is back at 64 bytes and the buffer is empty.
    // void amctest_FbufTrim(); // atfdb.amctest:FbufTrim

    // Write blocks into a buffer whose cursor sits 10 bytes below INT32_MAX, where the
    // cursor plus the block overflows an i32, and check that each write shifts to the front:
    // 1. Grow the buffer to INT32_MAX bytes, and put both cursors 10 bytes below its end,
    // so the buffer holds no bytes.
    // 2. Write 100 bytes by WriteAll.
    // 3. Check that the write succeeded, and that the buffer holds the 100 bytes at the front.
    // 4. Put both cursors 10 bytes below the end again, and reserve 100 bytes by BeginAlloc.
    // 5. Check that the block is at the front of the buffer and the buffer holds 100 bytes.
    // void amctest_FbufOffsetOverflow(); // atfdb.amctest:FbufOffsetOverflow

    // Grow an lpool-backed buffer to 2 MiB and trim it, once with the block recorded as a
    // huge-route range and once without, and check that the generated FreeBlock keeps the
    // pages of the first and gives back the pages of the second.  The record is the one the
    // base allocator writes when it maps a block on hugetlb pages, so the test judges the
    // skip on any host, huge pages or not.
    // 1. Grow the buffer to 2 MiB, and record the block's range in sbrk's huge-range record.
    // 2. Trim the drained buffer.  Check that n_release_skip rose by one, that
    // n_release_page held, and that the buffer is back at its reserve.  Remove the record.
    // 3. Grow the buffer to 2 MiB again and trim it.  Check that n_release_page rose by one
    // and that n_release_skip held.
    // void amctest_FbufHugeRelease(); // atfdb.amctest:FbufHugeRelease

    // Grow an lpool-backed buffer to 2 MiB, write every byte, and trim it, and check that the
    // resident set falls by the block less one page.  The lpool takes a 2 MiB block from sbrk,
    // which advises its mappings onto transparent huge pages, so on a host whose THP mode is
    // madvise or always the block may sit on one huge page.  FreeBlock leaves the block's first
    // page out of the release, since the pool's free-list link lands there: advising it too
    // would let the link write fault in a fresh huge page, and the resident set would not fall.
    // 1. Grow the buffer to 2 MiB and write every byte, so each page is resident.
    // 2. Read the resident set.  Trim the drained buffer, and read the resident set again.
    // 3. When the block lies on the hugetlb route (sbrk_HugeQ), which keeps its pages, stop.
    // Else check that n_release_page rose by one, and on Linux, the platform with
    // /proc/self/status, that the resident set fell by at least 1.5 MiB.
    // void amctest_FbufReleaseRss(); // atfdb.amctest:FbufReleaseRss

    // Write-direction fbuf with iotype:openssl: a TLS hard error (SSL_write on an SSL
    // object with no connect/accept role fails with SSL_ERROR_SSL) must record the
    // error code and unschedule the buffer from the outflow ready list, as a plain
    // write() hard error does.  The failed write also closes the buffer: it is at
    // eof and a later write is refused.
    // void amctest_sslbuf_outflow_error(); // atfdb.amctest:sslbuf_outflow_error

    // Write-direction fbuf with iotype:openssl and nothing buffered: a fresh TLS
    // connection is scheduled for outflow when its descriptor is writable, before
    // anything is buffered, so Outflow runs with a byte count of zero.  OpenSSL
    // treats SSL_write with num=0 as an error, so Outflow must not call SSL_write
    // with an empty buffer.  It unschedules the empty buffer as it does a drained one.
    // void amctest_sslbuf_outflow_zero(); // atfdb.amctest:sslbuf_outflow_zero

    // Read an established TLS session whose peer sent nothing, with an entry another connection left
    // on the OpenSSL error queue of the thread, and check that the read waits and leaves the buffer open.
    // 1. Complete a handshake between a client and a server session over a socket pair.
    // 2. Call in_Refill on the client to take the session tickets, put an error on the queue, and call it again.
    // 3. Check that the read reports the descriptor drained and sets neither in_eof nor in_err.
    // void amctest_sslbuf_refill_stale_error(); // atfdb.amctest:sslbuf_refill_stale_error

    // Flush a TLS buffer into a socket whose send queue is full, and check that the write
    // takes the buffer off the ready list, as a plain write does on EAGAIN.
    // 1. Fill the send queue of one end of a socket pair, and start a client TLS session on it.
    // 2. Buffer one byte with epoll enabled, then call out_Outflow.
    // 3. Check that nothing was written, the buffer stays open, and it left the ready list.
    // void amctest_sslbuf_outflow_wantwrite(); // atfdb.amctest:sslbuf_outflow_wantwrite

    // Fbuf backed by a private lpool: Realloc allocates the buffer as plain bytes,
    // and Uninit must return it to the pool with that same byte size.  The lpool
    // files a freed block on a freelist keyed by size, so an inflated size would park
    // the 8K record on the 32K freelist.
    // void amctest_fbuf_lpool_free(); // atfdb.amctest:fbuf_lpool_free

    // A datagram buffer walks the whole messages one datagram packed, in order.
    // void amctest_dgrambuf_walk(); // atfdb.amctest:dgrambuf_walk

    // A length the datagram cannot satisfy ends the datagram and raises no eof.  A
    // stream framer sets eof for an unframeable length, which is wrong for a datagram
    // socket, and strands the bad header at the buffer start.  A datagram buffer
    // reports no message and leaves eof alone, so the next refill drops the bad bytes
    // with the datagram.
    // void amctest_dgrambuf_badlen(); // atfdb.amctest:dgrambuf_badlen

    // A message whose declared length runs past the datagram is not returned, and
    // it too raises no eof: the bytes are a truncated tail, not an error.
    // void amctest_dgrambuf_overrun(); // atfdb.amctest:dgrambuf_overrun

    // -------------------------------------------------------------------
    // cpp/atf_amc/fcond.cpp
    //

    // XrefMaybe performs the initial-membership dispatch: a record whose field holds
    // a watched value at xref time enters the row's list, so a record born in a
    // registered state needs no manual arm.
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_FcondInit(); // atfdb.amctest:FcondInit

    // A mirror row (ins:Y del:Y) keeps membership equal to field==value:
    // entering the value inserts, a repeated Set of the same value is a
    // no-op, leaving the value removes, and deleting a member record
    // unlinks it.
    // void amctest_FcondMirror(); // atfdb.amctest:FcondMirror

    // A queue row (ins:Y del:N) inserts on the rising edge only: the falling
    // edge leaves membership alone (the queue's consumer is the remover),
    // and a Set that does not change the level never re-inserts.
    // void amctest_FcondQueue(); // atfdb.amctest:FcondQueue

    // ReadStrptrMaybe stores through the generated Set for every spelling of the
    // value, the symbolic path ('run') and the numeric fallback ('0'), so both
    // dispatch fcond membership.
    // void amctest_FcondRead(); // atfdb.amctest:FcondRead

    // A via row operates on the pointed-to record: the parent enters the
    // list when the child's field becomes the value, leaves when it stops
    // being the value, and a NULL pointer skips the operation.
    // void amctest_FcondVia(); // atfdb.amctest:FcondVia

    // -------------------------------------------------------------------
    // cpp/atf_amc/fconst.cpp
    //

    // FCONST tests
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Fconst(); // atfdb.amctest:Fconst

    // An fconst with a zero-length name is the enum's sentinel member:
    // the empty string converts to it and it prints back as the empty string
    // void amctest_FconstEmptyName(); // atfdb.amctest:FconstEmptyName

    // -------------------------------------------------------------------
    // cpp/atf_amc/fdec.cpp
    //

    // fdec on a plain FDb field: the getter reads the value through _db
    // and the setter writes it through _db.
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_DecGlobal(); // atfdb.amctest:DecGlobal

    // Two fdec fields on one ctype: each field keeps its own accessors with its
    // own scale; the ctype-named GetScale convenience is not generated.
    // void amctest_DecTwoFields(); // atfdb.amctest:DecTwoFields

    // Printing a signed fdec at the underlying type's minimum: the minimum's
    // magnitude has no representation in the type, so Print must widen before
    // negating.  Check the exact digits at the i32 and i64 minimum, and an ordinary
    // negative value.
    // void amctest_DecPrintMin(); // atfdb.amctest:DecPrintMin

    // -------------------------------------------------------------------
    // cpp/atf_amc/fstep.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_fstep_Inline(); // atfdb.amctest:fstep_Inline
    // void amctest_fstep_InlineOnce(); // atfdb.amctest:fstep_InlineOnce
    // void amctest_fstep_InlineRecur(); // atfdb.amctest:fstep_InlineRecur

    // Check that a TimeHookRecur keeps calling its callback, and never faster than
    // the period it was given.
    // bh_timehook_Step reschedules the hook from the loop's own clock, so the period
    // is a floor and the firing count in a window measures the platform's sleep: a
    // tenth of a second at a hundredth-second period fires ten times on Linux and
    // three on a macOS runner.  So the window is a whole second, and the two bounds
    // state what the mechanism promises: it keeps firing (more than five times), and
    // it never outruns its period (at most a hundred firings plus the immediate one).
    // void amctest_fstep_TimeHookRecur(); // atfdb.amctest:fstep_TimeHookRecur
    // void bh_time_entry_Step(); // dmmeta.fstep:atf_amc.FDb.bh_time_entry
    // void amctest_fstep_TimeHookOnce(); // atfdb.amctest:fstep_TimeHookOnce

    // -------------------------------------------------------------------
    // cpp/atf_amc/gsymbol.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Gsymbol(); // atfdb.amctest:Gsymbol

    // -------------------------------------------------------------------
    // cpp/atf_amc/hook.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Hook1(); // atfdb.amctest:Hook1

    // Set a parent hook and call it, and check that its function receives the row holding it.
    // 1. Call the unset hook; check that the row is unchanged.
    // 2. Set the hook and call it twice; check that the row's value grew by 10 each call.
    // 3. Check that the hook keeps no context word: the row is the context hook's two words, the
    // value's padded word and the parent hook's one word.
    // void amctest_HookParent(); // atfdb.amctest:HookParent

    // Mark a static hook parent:Y, and check that amc refuses it.
    // 1. Write the bootstrap rows and a gstatic table algo_lib.FDb.hk of algo_lib.FHk, whose hook
    // step has parent:Y.
    // 2. Run amc on the rows; check that it exits nonzero and that amc.hook_parent_static names
    // algo_lib.FHk.step.
    // void amctest_HookParentStatic(); // atfdb.amctest:HookParentStatic

    // Static hooks with argument
    // amctest itself uses static hook without argument, so we'll assume it's been
    // tested.
    // void listtype_cd(atf_amc::FListtype &listtype); // dmmeta.listtype:cd
    // void listtype_cdl(atf_amc::FListtype &listtype); // dmmeta.listtype:cdl
    // void listtype_cs(atf_amc::FListtype &listtype); // dmmeta.listtype:cs
    // void listtype_csl(atf_amc::FListtype &listtype); // dmmeta.listtype:csl
    // void listtype_zd(atf_amc::FListtype &listtype); // dmmeta.listtype:zd
    // void listtype_zdl(atf_amc::FListtype &listtype); // dmmeta.listtype:zdl
    // void listtype_zs(atf_amc::FListtype &listtype); // dmmeta.listtype:zs
    // void listtype_zsl(atf_amc::FListtype &listtype); // dmmeta.listtype:zsl
    // void amctest_Hook2(); // atfdb.amctest:Hook2

    // -------------------------------------------------------------------
    // cpp/atf_amc/inlary.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Inlary_ReadPrint(); // atfdb.amctest:Inlary_ReadPrint

    // Copy of a variable inlary preserves the element count:
    // copy constructor and operator= both route through inlary_Setary
    // void amctest_InlaryCopyCount(); // atfdb.amctest:InlaryCopyCount

    // A variable inlary with min:2 preallocates two elements at Init.  Reading a
    // separated string replaces the contents, never drops the count below min, and
    // value-initializes the slots the input does not cover.
    // void amctest_InlaryMinRead(); // atfdb.amctest:InlaryMinRead

    // ReadStrptrMaybe into a variable-length char inlary on a global ctype:
    // the string is copied and the length updated on _db
    // void amctest_InlaryCharReadGlobal(); // atfdb.amctest:InlaryCharReadGlobal

    // -------------------------------------------------------------------
    // cpp/atf_amc/json.cpp -- JSON read and print of generated ctypes
    //

    // Print a JsonRecord that sets every field kind with FmtJson, read the text back with
    // ReadJsonMaybe, and check that the copy holds the values and prints the same text.
    // 1. Fill scalars, a nested ctype, a Tary of scalars, a Tary of ctypes and both Inlary kinds.
    // 2. Print it and read the text into a new row; check that the read succeeds.
    // 3. Check the values, then check that the new row prints the same text.
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_JsonReadRoundTrip(); // atfdb.amctest:JsonReadRoundTrip

    // Read an object that omits most members, holds a null and a member the ctype does not
    // declare, and check that each absent field keeps its default and its presence bit.
    // 1. Read {"label":"x","flag":null,"other":[1]}; check that the read succeeds.
    // 2. Check that count keeps its default 7 and num stays empty.
    // 3. Check that only label is present.
    // void amctest_JsonReadAbsent(); // atfdb.amctest:JsonReadAbsent

    // Read members of the wrong JSON type and values a read refuses, and check that each
    // read fails and names the reason and the field.
    // 1. Check a root that is no object.
    // 2. Check an object and an array for a scalar, and a text the scalar read refuses.
    // 3. Check a scalar for an array, an object for an array element, and a string for a ctype.
    // 4. Check one element more than each Inlary holds.
    // void amctest_JsonReadWrongType(); // atfdb.amctest:JsonReadWrongType

    // Read an array member into a row that holds elements, and check that the JSON array
    // replaces them.
    // 1. Read {"num":[1]}, then {"num":[2,3]} into the same row.
    // 2. Check that num holds 2 and 3.
    // void amctest_JsonReadReplace(); // atfdb.amctest:JsonReadReplace

    // Print and read JsonWrap, a ctype with one field and printfmt:Raw, whose JSON node is the field's
    // array itself, and check that an object is refused.
    // 1. Print a JsonWrap holding 1 and 2; check the text is [1,2].
    // 2. Read the text back; check the elements.
    // 3. Read {"num":[1]}; check that the read fails.
    // void amctest_JsonReadWrap(); // atfdb.amctest:JsonReadWrap

    // Print and read JsonOne, a one-field ctype whose Json cfmt has printfmt:Auto, and
    // check that its JSON node is an object, never the field's value.
    // 1. Print a JsonOne holding 5; check the text is {"id":5}.
    // 2. Read the text back; check the field.
    // 3. Read the bare value 5; check that the read fails.
    // void amctest_JsonReadOne(); // atfdb.amctest:JsonReadOne

    // -------------------------------------------------------------------
    // cpp/atf_amc/lary.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_LaryFind(); // atfdb.amctest:LaryFind

    // -------------------------------------------------------------------
    // cpp/atf_amc/lineiter.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_LineIter(); // atfdb.amctest:LineIter

    // -------------------------------------------------------------------
    // cpp/atf_amc/lpool.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Lpool(); // atfdb.amctest:Lpool

    // One typed alloc advances the alloc trace counter by exactly one, and one delete
    // advances the del counter by exactly one.  The typed alloc layer owns the
    // counter; a second increment in AllocMem would double-count.
    // void amctest_LpoolAllocTrace(); // atfdb.amctest:LpoolAllocTrace

    // ReserveBuffers stocks the free store: it allocates NBUF buffers of size BUFSIZE
    // and frees them all, so a later same-size AllocMem is served from the reserved
    // capacity without the base allocator.  For a blk-class size the follow-up alloc
    // is served from the class's dedicated blk, touching no raw level; for a
    // level-class size it pops exactly the class size from the raw free lists with no
    // refill.  Each check is a delta against captured state.  A bufsize beyond the
    // largest level makes AllocMem return NULL, and ReserveBuffers must report false.
    // void amctest_LpoolReserveBuffers(); // atfdb.amctest:LpoolReserveBuffers
    // void amctest_LpoolLockMem(); // atfdb.amctest:LpoolLockMem

    // -------------------------------------------------------------------
    // cpp/atf_amc/main.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_PrintBase36(); // atfdb.amctest:PrintBase36
    // void amctest_SetGetnumBase10(); // atfdb.amctest:SetGetnumBase10

    // not actually a test but scratch area
    // void amctest_Scratch(); // atfdb.amctest:Scratch
    // void amctest_CastUp(); // atfdb.amctest:CastUp
    // void amctest_CastDown(); // atfdb.amctest:CastDown
    // void amctest_CastDownFail(); // atfdb.amctest:CastDownFail
    // void amctest_CastDownTooShort(); // atfdb.amctest:CastDownTooShort
    // void amctest_CopyOut1(); // atfdb.amctest:CopyOut1
    // void amctest_CopyOut2(); // atfdb.amctest:CopyOut2
    // void amctest_CopyOut3(); // atfdb.amctest:CopyOut3
    // void amctest_TestInsertXref(); // atfdb.amctest:TestInsertXref
    // void amctest_TestInsertX3(); // atfdb.amctest:TestInsertX3

    // A pool whose finput carries update:Y takes an arriving row as a replacement for
    // the one it matches, and the row it replaces stays findable by every index that
    // reaches it.  The second index is keyed by a field the update changes, so the
    // record is removed from it before the copy, and this test pins the put-back
    // afterward.  Without it a keyed row stops resolving by its new value.
    // void amctest_UpdateMaybe(); // atfdb.amctest:UpdateMaybe

    // Replace rows of a pool whose finput carries update:Y with values that a unique
    // second hash or a Ptr refuses, and check that the replace is refused whole:
    // 1. Insert A (w:10, top, odd) and B (w:20, odd).
    // 2. Replace B with w:10, which A holds in ind_typev_w; check the NULL return, the
    // errtext, that B keeps w:20 and both keys find their rows.
    // 3. Replace B with w:30 and top, which A holds in c_typev_top; check the NULL return,
    // the errtext, that B keeps w:20 and no top, and that w:30 finds nothing; check
    // that tot_update_err counts both refusals.
    // 4. Replace A twice with its own values; check that c_typev_odd holds each row once.
    // 5. Replace A with odd cleared; check that c_typev_odd holds B alone.
    // void amctest_UpdateMaybeRefuse(); // atfdb.amctest:UpdateMaybeRefuse
    // void amctest_TestCstring1(); // atfdb.amctest:TestCstring1
    // void amctest_TestCstring2(); // atfdb.amctest:TestCstring2
    // void amctest_TestSep1(); // atfdb.amctest:TestSep1
    // void amctest_TestSep2(); // atfdb.amctest:TestSep2
    // void amctest_TestRegx1(); // atfdb.amctest:TestRegx1
    // void amctest_SubstrDfltval(); // atfdb.amctest:SubstrDfltval
    // void amctest_Minmax(); // atfdb.amctest:Minmax
    // void bh_typec_Step(); // dmmeta.fstep:atf_amc.FDb.bh_typec
    // void zsl_h_typec_Step(); // dmmeta.fstep:atf_amc.FDb.zsl_h_typec
    // void zs_t_typec_Step(); // dmmeta.fstep:atf_amc.FDb.zs_t_typec
    // void csl_h_typec_Step(); // dmmeta.fstep:atf_amc.FDb.csl_h_typec
    // void cs_t_typec_Step(); // dmmeta.fstep:atf_amc.FDb.cs_t_typec
    // void amctest_ImdXref(); // atfdb.amctest:ImdXref
    // void amctest_Typetag(); // atfdb.amctest:Typetag

    // Check that gconst field within tuple is printed as raw
    // void amctest_PrintRawGconst(); // atfdb.amctest:PrintRawGconst
    // void amctest_MsgLength(); // atfdb.amctest:MsgLength

    // Test that lenfld scale attribute works correctly
    // MsgHdrLTScale has: len (u8), scale:4, extra:-2
    // Formula: actual_length = len * scale - extra = len * 4 + 2
    // void amctest_LenfldScale(); // atfdb.amctest:LenfldScale
    void Phase(algo::strptr phase);

    // True when this process runs exactly one of the selected amctest steps, so no
    // earlier test has mutated the db.  A Thash index emptied with RemoveAll keeps the
    // bucket array it grew, so its initial bucket count is observable only in such a
    // process.  The forked run (-dofork:Y, the default) satisfies this; a
    // single-process run of more than one test does not.
    bool PristineDbQ();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:atf_amc

    // A field default that refers to the record itself (*this) resolves to
    // _db when the field's parent is the global FDb.
    // void amctest_ValGlobalDfltThis(); // atfdb.amctest:ValGlobalDfltThis

    // -------------------------------------------------------------------
    // cpp/atf_amc/msgcurs.cpp
    //

    // Read 2 messages from byteary
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_MsgCurs(); // atfdb.amctest:MsgCurs

    // Byte array too small for message
    // void amctest_MsgCurs2(); // atfdb.amctest:MsgCurs2

    // Message too big for buffer;
    // void amctest_MsgCurs3(); // atfdb.amctest:MsgCurs3

    // Byte array too small for even message header
    // void amctest_MsgCurs4(); // atfdb.amctest:MsgCurs4

    // -------------------------------------------------------------------
    // cpp/atf_amc/numstr.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Numstr(); // atfdb.amctest:Numstr
    // void amctest_NumstrCorruption(); // atfdb.amctest:NumstrCorruption

    // Signed numstr with min_len>1: digits are zero-padded to min_len,
    // then '-' is prepended; canonical strings roundtrip exactly
    // void amctest_NumstrSignedMinLen(); // atfdb.amctest:NumstrSignedMinLen

    // Letter digits stop at the base's last valid digit: base 16 accepts a-f,
    // base 36 accepts a-z; the next letter ('g', '{', and the uppercase twins)
    // is invalid and GetnumDflt returns the default
    // void amctest_NumstrLetterDigit(); // atfdb.amctest:NumstrLetterDigit

    // A numstr longer than 64 bits' worth of digits detects u64 overflow in the
    // digit loop: values above 2^64-1 are rejected, the boundary parses exactly
    // void amctest_NumstrOverflowU64(); // atfdb.amctest:NumstrOverflowU64

    // A signed numstr range-checks the parsed magnitude even when the string
    // holds more digits than 64 bits: values beyond the numtype range are
    // rejected instead of wrapping through the i64 cast, and the negative
    // bound is one larger than the positive one
    // void amctest_NumstrOverflowSigned(); // atfdb.amctest:NumstrOverflowSigned

    // Geti64 fails when the stored value does not fit in i64: a u64 numstr
    // holding a value above i64max would otherwise wrap through the plain
    // cast and return a silently wrong negative number with out_ok true
    // void amctest_NumstrGeti64Range(); // atfdb.amctest:NumstrGeti64Range

    // SetnumMaybe returns false for a value outside the numtype range and leaves the
    // string unchanged, for every numtype width and sign.  The string-length gate does
    // not stand in for the range gate: the base-10 fast path formats through a
    // u32-parameter FmtBuf, whose mod-2^32 digit string can be short enough to pass.
    // void amctest_NumstrSetnumRange(); // atfdb.amctest:NumstrSetnumRange

    // SetnumMaybe negates a negative value in u64 space: i64min, whose
    // magnitude has no i64 representation, formats and round-trips exactly
    // void amctest_NumstrSetnumI64Min(); // atfdb.amctest:NumstrSetnumI64Min

    // min_len padding writes the base's zero digit -- ' ' in base 95, NUL in
    // base 256; the character '0' is a nonzero digit in those bases (16 and 48)
    // and padding with it would change the stored value
    // void amctest_NumstrPadHighBase(); // atfdb.amctest:NumstrPadHighBase

    // base-256 digits are unsigned bytes -- a byte >= 0x80 is a large digit,
    // not a negative one; base 95 accepts exactly the printable range ' '..'~'
    // and rejects every other character
    // void amctest_NumstrDigitHighBase(); // atfdb.amctest:NumstrDigitHighBase

    // -------------------------------------------------------------------
    // cpp/atf_amc/opt.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_OptG(); // atfdb.amctest:OptG
    // void amctest_OptG2(); // atfdb.amctest:OptG2
    // void amctest_OptOptG3(); // atfdb.amctest:OptOptG3
    // void amctest_OptOptG4(); // atfdb.amctest:OptOptG4
    // void amctest_OptOptG5(); // atfdb.amctest:OptOptG5
    // void amctest_OptOptG6(); // atfdb.amctest:OptOptG6
    // void amctest_OptOptG7(); // atfdb.amctest:OptOptG7
    // void amctest_OptG8(); // atfdb.amctest:OptG8
    // void amctest_OptOptG8(); // atfdb.amctest:OptOptG8
    // void amctest_OptG9(); // atfdb.amctest:OptG9
    // void amctest_OptOptG9(); // atfdb.amctest:OptOptG9
    // void amctest_OptOptG10(); // atfdb.amctest:OptOptG10
    // void amctest_OptAlloc(); // atfdb.amctest:OptAlloc

    // -------------------------------------------------------------------
    // cpp/atf_amc/pmask.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TestPmask1(); // atfdb.amctest:TestPmask1
    // void amctest_TestPmask2(); // atfdb.amctest:TestPmask2
    // void amctest_TestPmask3(); // atfdb.amctest:TestPmask3
    // void amctest_TestPmask4(); // atfdb.amctest:TestPmask4
    // void amctest_TestPmask5(); // atfdb.amctest:TestPmask5
    // void amctest_TestPmask6(); // atfdb.amctest:TestPmask6
    // void amctest_TestPmask7(); // atfdb.amctest:TestPmask7
    // void amctest_TestPmask8(); // atfdb.amctest:TestPmask8
    // void amctest_PmaskMultiple(); // atfdb.amctest:PmaskMultiple

    // Presence tracking on a global (FDb) pmask: the accessors take no parent
    // argument and mark bits directly on _db.
    // void amctest_PmaskGlobal(); // atfdb.amctest:PmaskGlobal

    // -------------------------------------------------------------------
    // cpp/atf_amc/ptrary.cpp
    //

    // A unique Ptrary's Insert and Remove are idempotent: the row carries a flag
    // saying whether it is a member, so inserting a member and removing a non-member
    // are no-ops, and neither the count nor the row's position moves.  Callers rely
    // on that and never guard these calls with a membership test.
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_PtraryInsert(); // atfdb.amctest:PtraryInsert
    // void amctest_PtraryCursor(); // atfdb.amctest:PtraryCursor

    // A once-cursor detaches the captured run's membership at Reset: the array
    // empties and every captured element's membership flag clears up front, so a
    // walk that exits early leaves no row claiming membership in the emptied array.
    // The run stays in the parent's buffer, which the cursor aliases, so inserting
    // into the array during the walk is forbidden: it would overwrite the unread tail.
    // void amctest_PtraryOnceCursEarlyExit(); // atfdb.amctest:PtraryOnceCursEarlyExit

    // Heaplike flavor of the once-cursor contract: after an early-exited walk
    // every captured element's index reads not-in-array, and a row can re-enter
    // the emptied array.
    // void amctest_PtraryOnceCursHeaplike(); // atfdb.amctest:PtraryOnceCursHeaplike
    // void amctest_PtraryHeaplike(); // atfdb.amctest:PtraryHeaplike

    // Reserve(n) must guarantee capacity for n more elements even when n exceeds the
    // doubled current capacity.  The request is relative to whatever capacity earlier
    // in-process tests left, so the test needs no pristine global state.
    // void amctest_PtraryReserve(); // atfdb.amctest:PtraryReserve

    // OnUnref hook for the non-unique Ptrary c_typem: record the firing on the row
    // void c_typem_OnUnref(atf_amc::FTypeM &row); // dmmeta.ffunc:atf_amc.FDb.c_typem.OnUnref

    // OnXref hook for the non-unique Ptrary c_typem: record the firing on the row
    // void c_typem_OnXref(atf_amc::FTypeM &row); // dmmeta.ffunc:atf_amc.FDb.c_typem.OnXref

    // Both insert paths of a Ptrary fire OnXref when the row enters the array:
    // Insert unconditionally appends and fires; ScanInsertMaybe fires only when
    // the scan found no duplicate and the row was actually inserted.
    // void amctest_PtraryScanInsertOnXref(); // atfdb.amctest:PtraryScanInsertOnXref

    // Remove on a non-unique Ptrary compacts away every occurrence of the row; once
    // none remain, OnUnref fires exactly once per Remove that removed something,
    // matching the heaplike and unique flavors.  A Remove of a row not in the array
    // fires nothing.
    // void amctest_PtraryNonUniqueOnUnref(); // atfdb.amctest:PtraryNonUniqueOnUnref
    // void amctest_PtraryNonUnique(); // atfdb.amctest:PtraryNonUnique

    // -------------------------------------------------------------------
    // cpp/atf_amc/readstr.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_ReadTuple1(); // atfdb.amctest:ReadTuple1
    // void amctest_ReadTuple2(); // atfdb.amctest:ReadTuple2

    // An attribute naming no field is extra information: the read succeeds and the
    // fields the tuple does name land.  With algo_lib::_db.strict_attr set the
    // attribute is an error naming itself, and acr.rowid is never one.  A positional
    // past the last anonymous field is refused under either setting.
    // void amctest_ReadTupleUnknownAttr(); // atfdb.amctest:ReadTupleUnknownAttr
    // void amctest_ReadTuple2a(); // atfdb.amctest:ReadTuple2a
    // void amctest_ReadTuple3(); // atfdb.amctest:ReadTuple3
    // void amctest_ReadTuple4(); // atfdb.amctest:ReadTuple4
    // void amctest_ReadTuple5(); // atfdb.amctest:ReadTuple5

    // -------------------------------------------------------------------
    // cpp/atf_amc/sbrk.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_SbrkMmapTrace(); // atfdb.amctest:SbrkMmapTrace

    // A block too big to fit under the huge-page ceiling leaves the ceiling in place.
    // A runtime arms each process with the ceiling its proctype declares, four
    // gigabytes, and a module's largest request, such as a twelve-gigabyte txn cache,
    // exceeds it.  That block takes ordinary pages, and the process keeps huge pages
    // for the two-megabyte pool blocks that follow.
    // The ceiling is four granules and the block eight, so the allocator declines the
    // huge route by arithmetic and never asks the kernel, which keeps the test
    // independent of the machine.
    // void amctest_SbrkHugeCeiling(); // atfdb.amctest:SbrkHugeCeiling

    // Check that algo_lib::ReleasePages leaves the pages of a block the huge route mapped
    // alone and gives back the pages of an ordinary block.  A huge-route block is
    // MAP_HUGETLB and mlocked; Linux 5.18 and later zaps it on the advice, and a later
    // write SIGBUSes when the node's huge-page pool is empty.  A released page reads as
    // zero, a kept one keeps its bytes, so the test reads the bytes back.
    // 1. Map a block past the huge-page ceiling, fill it, release it; check that the call
    // gives back the whole block, that the block reads as zero, and that HugeQ reads false.
    // 2. Map an ordinary block, record its range as the huge route does, fill it, release it;
    // check that the call gives back nothing and the bytes stay; free it and check that
    // the record is gone.
    // 3. Raise the ceiling and map a block; on a host with huge pages, check that the block
    // came from the huge route and that a release keeps its bytes; on a host without,
    // say that this step was skipped.
    // void amctest_SbrkHugeRelease(); // atfdb.amctest:SbrkHugeRelease

    // Big-block benchmark: map one 256 MB block on the ordinary route, the one a
    // process past its huge-page ceiling takes, and report how long the map took and
    // how much of the block transparent huge pages back.  The block is populated
    // before the call returns; on a host whose THP mode is madvise, only an advised
    // block gets huge pages.
    // void amctest_PerfSbrkBig(); // atfdb.amctest:PerfSbrkBig

    // -------------------------------------------------------------------
    // cpp/atf_amc/sort.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_AmcSort(); // atfdb.amctest:AmcSort
    // void amctest_PerfSortString(); // atfdb.amctest:PerfSortString

    // -------------------------------------------------------------------
    // cpp/atf_amc/strconv.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TestString(); // atfdb.amctest:TestString

    // -------------------------------------------------------------------
    // cpp/atf_amc/tary.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TaryInit(); // atfdb.amctest:TaryInit
    // void amctest_TaryInit2(); // atfdb.amctest:TaryInit2
    // void amctest_TaryInit3(); // atfdb.amctest:TaryInit3
    // void amctest_TaryInit4(); // atfdb.amctest:TaryInit4
    // void amctest_TaryReserve(); // atfdb.amctest:TaryReserve
    // void amctest_TaryHash(); // atfdb.amctest:TaryHash
    void Insary(algo::StringAry &ary, const char *rhs[], int at);
    bool Cmpary(algo::StringAry &ary, const char **rhs);
    bool Cmpary(algo::aryptr<cstring> ary, const char **rhs);
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TaryInsary(); // atfdb.amctest:TaryInsary

    // An out-of-range insertion index must abort via FatalErrorExit, not silently
    // corrupt memory.  Run ary_Insary in a child and check that it exited with the
    // FatalErrorExit status (1), not by a signal or with status 0.
    // void amctest_TaryInsaryBadIndex(); // atfdb.amctest:TaryInsaryBadIndex
    // void amctest_TaryAllocNAt(); // atfdb.amctest:TaryAllocNAt
    // void amctest_TaryRemove(); // atfdb.amctest:TaryRemove

    // Check that in all cases, Remove(i) == RemRegion(i,1)
    // void amctest_TaryRemove2(); // atfdb.amctest:TaryRemove2

    // -------------------------------------------------------------------
    // cpp/atf_amc/thash.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_ThashEmpty(); // atfdb.amctest:ThashEmpty
    // void amctest_ThashInsertMaybe(); // atfdb.amctest:ThashInsertMaybe
    // void amctest_ThashRemove(); // atfdb.amctest:ThashRemove
    // void amctest_ThashFindRemove(); // atfdb.amctest:ThashFindRemove
    // void amctest_ThashGetOrCreate(); // atfdb.amctest:ThashGetOrCreate
    // void amctest_ThashXref(); // atfdb.amctest:ThashXref
    // void amctest_PerfThashRemove(); // atfdb.amctest:PerfThashRemove
    // void amctest_ThashLinear(); // atfdb.amctest:ThashLinear

    // Test hash with string keys containing binary chars
    // void amctest_ThashStrkey(); // atfdb.amctest:ThashStrkey

    // Look up rows of a Smallstr16-keyed hash by keys longer than 16 bytes, and check that a longer key
    // names no row: it neither finds, removes nor creates the row whose stored key is its prefix.
    // 1. Store a row by an over-long key A; check that it holds A's first 16 bytes.
    // 2. Check that Find with A and with B, another over-long key with the same first 16 bytes,
    // finds nothing, and that Find with the 16-byte prefix finds the row.
    // 3. Check that FindRemove with B returns NULL and the table still holds the row.
    // 4. Check that GetOrCreate with B throws and the table still holds one row.
    // 5. Check that GetOrCreate with the prefix returns the row, and FindRemove with it removes it.
    // 6. With no row at the prefix, check that GetOrCreate with A throws, the table stays empty, and
    // Find with the prefix finds nothing: a clipped row would answer the prefix.
    // void amctest_ThashSmallstrKey(); // atfdb.amctest:ThashSmallstrKey

    // -------------------------------------------------------------------
    // cpp/atf_amc/thrift.cpp -- Thrift compact protocol codec
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_ThriftEncode(); // atfdb.amctest:ThriftEncode
    // void amctest_ThriftDecode(); // atfdb.amctest:ThriftDecode
    // void amctest_ThriftSkip(); // atfdb.amctest:ThriftSkip
    // void amctest_ThriftTruncated(); // atfdb.amctest:ThriftTruncated
    // void amctest_ThriftOptional(); // atfdb.amctest:ThriftOptional
    // void amctest_ThriftMalformed(); // atfdb.amctest:ThriftMalformed

    // -------------------------------------------------------------------
    // cpp/atf_amc/trie.cpp
    //

    // Allocate, find and re-allocate values at scattered keys: each key finds its
    // own value, a slot never allocated finds nothing, and a second Alloc returns
    // the value already there.
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_TrieFind(); // atfdb.amctest:TrieFind

    // Grow a 4-way trie from one key to a key near the top of u64: the root rises a
    // level at a time, and every value placed before survives each rise.
    // void amctest_TrieGrow(); // atfdb.amctest:TrieGrow

    // Remove ranges from a filled trie: whole leaves inside the range are freed,
    // the edge leaves keep what lies outside it, and a trie emptied by removal
    // frees every node and drops to height 0.  Remove takes the largest key too.
    // void amctest_TrieRemoveRange(); // atfdb.amctest:TrieRemoveRange

    // Walk sparse keys with the cursor: every value is visited once, in ascending
    // key order.  Each value is its own key, so the order can be read off them.
    // void amctest_TrieCurs(); // atfdb.amctest:TrieCurs

    // Fill a trie of heap-allocated strings and take them out by Remove,
    // RemoveRange and RemoveAll.  Memcheck confirms that each value is destroyed
    // exactly once.
    // void amctest_TrieDtor(); // atfdb.amctest:TrieDtor

    // Compare a Trie with the Tary it replaces on the operations of a stream's record
    // index, at 2M keys: the worst single append, a lookup behind the tip, the trim
    // of the oldest half, and a random seek.  Report the numbers without asserting
    // them, since a loaded machine moves them.
    // void amctest_TrieBench(); // atfdb.amctest:TrieBench

    // Place keys with holes of every size, in a 4-way trie so the holes span leaves
    // and levels, and check that NextKey and PrevKey land on the nearest held key
    // from every starting point, and report none past either end.
    // void amctest_TrieNextPrev(); // atfdb.amctest:TrieNextPrev

    // -------------------------------------------------------------------
    // cpp/atf_amc/varlen.cpp
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_VarlenExternLength(); // atfdb.amctest:VarlenExternLength
    // void length_Set(atf_amc::VarlenExtern &vl, u32 n); // dmmeta.cppfunc:atf_amc.VarlenExtern.length
    // u32 length_Get(atf_amc::VarlenExtern &vl);
    // void amctest_VarlenAlloc(); // atfdb.amctest:VarlenAlloc

    // Pool alloc must store the exact inverse of the lenfld read formula.
    // VarlenAllocScale's lenfld has scale:4 extra:-4, so the reader computes
    // total = length*4 + 4, and the alloc must store length = (total - 4)/4,
    // i.e. the number of 4-byte varlen words.
    // void amctest_PoolLenfldScale(); // atfdb.amctest:PoolLenfldScale

    // A negative Opt byte count, passed by the caller or read off a corrupt payload's
    // length word, underallocates the fixed portion, and the Opt memcpy converts the
    // count to a huge size_t.  Construction must refuse the count (NULL) before it
    // takes buffer space, on the caller-passed arm (OptG) and the payload-derived
    // arm (OptOptG, whose length word 0xFFFFFFFC reads as -4).
    // void amctest_PnewOptNegative(); // atfdb.amctest:PnewOptNegative

    // A message constructor over a scaled lenfld: VarlenB counts 4-byte words past
    // the first (scale:4 extra:-4) over a byte-granular payload, so only a total on a
    // scale multiple has a representable length word.  FmtByteAry with a 4-byte
    // payload round-trips; a 3-byte payload must fail (NULL) before allocation.
    // void amctest_PnewScaleGuard(); // atfdb.amctest:PnewScaleGuard

    // A message constructor whose lenfld extra exceeds the ctype's fixed size:
    // VarlenLow's u8 length word carries the total minus 8 (extra:-8) over a 1-byte
    // fixed part, so a total below 8 has no representable length word and would wrap
    // through the unsigned word.  An 8-byte total (7 payload bytes) round-trips; a
    // 1-byte total (empty payload) must fail (NULL) before allocation.
    // void amctest_PnewLowGuard(); // atfdb.amctest:PnewLowGuard

    // Pnew length arithmetic carries the buffer capacity and the varlen byte count in
    // u64, so neither wraps at 4GiB: each is compared at its true value, not mod 2^32.
    // A total the frame length cannot express is refused outright, because every
    // buffer takes its size as an i32 and a total above i32 max would allocate the
    // low bits while the payload copy moves the whole count.  The first case is the
    // accepted control; the accepted edge, a total of exactly i32 max, is pinned in
    // the emitted text (comptest amc.LenfldNarrow) because accepting it moves 2GiB.
    // No case needs real gigabytes: capacity and element count only feed comparisons.
    // void amctest_PnewWideLen(); // atfdb.amctest:PnewWideLen

    // An Opt element with a scaled lenfld: OptBMsg's optional trailing element is a
    // VarlenB, and reading the message from a string stores the element's length
    // through the element's own lenfld formula.  A 4-byte payload round-trips; a
    // 3-byte payload has no representable length word, so the read must fail.
    // void amctest_OptScaleGuard(); // atfdb.amctest:OptScaleGuard

    // Reading a message from its ascii form appends the varlen tail and stores the
    // resulting total through the message's length field.  The total is a runtime
    // value that the tuple does not bound to what the length word represents.
    // Text's word is a u16 counting the total, so 65535 is the largest total that
    // round-trips and 65536 stores 0.  MsgLTScaleV's word is a u8 counting
    // (total - 2) / 4, so a total not 2 above a multiple of 4 truncates, and one past
    // 1022 exceeds the word.  Read each accepted edge back through the length field
    // to check that the stored word reconstructs the total; each rejected edge must
    // fail the read.  A total below the word's low end is unreachable here, because
    // no in-tree header subtracts more than its own fixed size (see amctest
    // PnewLowGuard).
    // void amctest_DispReadLenfldGuard(); // atfdb.amctest:DispReadLenfldGuard

    // AllocExtraMaybe takes the varlen byte count as a signed i32, and InsertMaybe
    // computes it as the total length minus the fixed size, so a corrupt length word
    // smaller than the fixed size goes negative.  An unguarded negative count
    // underallocates the fixed portion and the memcpy converts it to a huge size_t.
    // The alloc must refuse the count (NULL) on the unscaled path (VarlenAlloc) and
    // on the scaled path (VarlenAllocScale, where -8 passes the multiple-of-scale
    // test).
    // void amctest_PoolAllocExtraNegative(); // atfdb.amctest:PoolAllocExtraNegative

    // InsertMaybe computes the varlen byte count as the inserted value's length word
    // minus the fixed size and hands it to the allocator as an i32.  A word smaller
    // than the fixed size makes the count negative, and one past 2^31-1 makes it
    // exceed the argument; both fail as NULL, and out-of-memory keeps dying.  A word
    // equal to the fixed size is a record with no trailing element and is accepted.
    // The length word is a u32, so the table runs: 0 and every word below the fixed
    // size reject, the fixed size and larger words accept, and words from 0x80000000
    // up reject.  The accepted upper edge is not exercised, because it asks the
    // allocator for two gigabytes.
    // void amctest_PoolInsertMaybeBound(); // atfdb.amctest:PoolInsertMaybeBound

    // A length word whose range runs past u32 cannot be expanded to a byte total
    // first, because the scaled multiply would overflow inside the expression meant
    // to keep the corrupt word visible.  So InsertMaybe bounds the raw word by a
    // generation-time constant, the largest word whose expanded total fits the i32
    // frame-length domain, and refuses anything above it.  OptWide is the unsigned
    // scaled case: a u64 word, scale 2 and extra -8 put that constant at 1073741819.
    // OptSigned is the signed case, where the bound rejects a negative stored length.
    // Each ctype's smallest frame, whose total is exactly the fixed size, is the
    // control that still inserts.
    // void amctest_PoolInsertMaybeWideWord(); // atfdb.amctest:PoolInsertMaybeWideWord
    // void amctest_VarlenMsgs(); // atfdb.amctest:VarlenMsgs
    // void amctest_VarlenMsgsPnew(); // atfdb.amctest:VarlenMsgsPnew
    template <typename T> strptr Bytes(T &arg);
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Varlen2(); // atfdb.amctest:Varlen2
    bool Arycmp(algo::aryptr<u32> a, algo::aryptr<u32> b);
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_Varlen2a(); // atfdb.amctest:Varlen2a
    // void amctest_Varlen2m(); // atfdb.amctest:Varlen2m
    // void amctest_Varlen2v(); // atfdb.amctest:Varlen2v

    // A message with several varlen fields carries the end offset of each but the
    // last, and every later field's accessor subtracts one end from another or from
    // the length.  The ends come off the wire, so the cast refuses a message whose
    // ends do not fit inside it: one past the varlen area, or one behind the end
    // before it.
    // void amctest_CastDownVarlenEnd(); // atfdb.amctest:CastDownVarlenEnd

    // Fixture: VarlenWMsg's header counts total bytes (MsgHeader.length, scale:1),
    // but each VarlenW element counts 4-byte words past the first (scale:4
    // extra:-4).  Reading an element from a string must store the length through the
    // element's own lenfld formula: 12 bytes store length 2, not 12, or the element
    // cursor strides past the element.
    // void amctest_VarlenNestScale(); // atfdb.amctest:VarlenNestScale

    // A varlen element with a scaled lenfld over a byte-granular payload: only a
    // byte count on a scale multiple has a representable length word.  VarlenB counts
    // 4-byte words past the first (scale:4 extra:-4).  A 4-byte payload round-trips;
    // a 3-byte payload has no length word that reconstructs it, so the read must fail.
    // void amctest_VarlenNestScaleGuard(); // atfdb.amctest:VarlenNestScaleGuard

    // A varlen field with a one-letter name: the field name becomes the element
    // ctype's reference name, so the generated readers take a parameter named w;
    // where the parameter is unused, the (void) suppression must still be
    // emitted even though the body contains w inside another token (new()).
    // void amctest_VarlenShortName(); // atfdb.amctest:VarlenShortName

    // Fixture: a wire frame combining fbigend storage, bitfield views (a typefld
    // enum + a lenfld), Base inheritance, a Varlen array of a ctype, and a String.
    // It pins three generator obligations:
    // - Base CopyOut/CopyIn reference an fbigend field by its _be member
    // - GetEnum on a bitfield field reads via the _Get accessor, not parent.<f>
    // - the lenfld default (ssizeof) uses the parent arg, not *this, in the
    // free _Init function generated for a bitfield lenfld.
    // void amctest_NetFrameVarlen(); // atfdb.amctest:NetFrameVarlen

    // Print a message whose varlen end offset lies past its length, and check that every
    // generated printer refuses it and reads no byte outside it.
    // 1. Read a Varlen2vMsg and wrap it as the Opt payload of a Seqmsg.
    // 2. Check that MsgHeaderMsgs_PrintMsg prints the message when it fits its buffer, and refuses
    // a buffer shorter than its length.
    // 3. Set v1_end past the message; check that MsgHeaderMsgs_PrintMsg returns false and prints nothing.
    // 4. Check that the Seqmsg's print omits the forged payload.
    // void amctest_PrintVarlenEnd(); // atfdb.amctest:PrintVarlenEnd

    // -------------------------------------------------------------------
    // cpp/atf_amc/zdlist.cpp
    //

    //
    // create list item, check if it is not in list
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_ZdlistItemDfltCtor(); // atfdb.amctest:ZdlistItemDfltCtor

    //
    // Create empty list, check if it is really empty
    //
    // void amctest_ZdlistDfltCtor(); // atfdb.amctest:ZdlistDfltCtor

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_ZdlistInsert1(); // atfdb.amctest:ZdlistInsert1

    //
    // InsertBefore: position-addressed insertion.  Cover every splice (empty list,
    // before First, before NULL, interior) and the two no-op guards (row already in
    // list; row given as its own anchor).
    //
    // void amctest_ZdlistInsertBefore(); // atfdb.amctest:ZdlistInsertBefore

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsert2(); // atfdb.amctest:ZdlistInsert2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsert3(); // atfdb.amctest:ZdlistInsert3

    //
    // Insert 100 items to the list, remove first item 100 times
    // Then try on empty list
    //
    // void amctest_ZdlistRemoveFirst(); // atfdb.amctest:ZdlistRemoveFirst

    //
    // Insert 100 elements, Remove them in "random" order
    //
    // void amctest_ZdlistRemove(); // atfdb.amctest:ZdlistRemove

    //
    // Flush empty list
    //
    // void amctest_ZdlistFlushEmpty(); // atfdb.amctest:ZdlistFlushEmpty

    //
    // Flush 100 elements
    //
    // void amctest_ZdlistFlush100(); // atfdb.amctest:ZdlistFlush100

    //
    // InsertMaybe:
    // 1) try insert 1 element, check if inserted
    // 2) try insert the same element, check if not inserted
    // 3) try insert other element, check if inserted
    //
    // void amctest_ZdlistInsertMaybe(); // atfdb.amctest:ZdlistInsertMaybe

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_ZdlistInsertHead1(); // atfdb.amctest:ZdlistInsertHead1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsertHead2(); // atfdb.amctest:ZdlistInsertHead2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsertHead3(); // atfdb.amctest:ZdlistInsertHead3

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_ZdlistInsertHeadNoTail1(); // atfdb.amctest:ZdlistInsertHeadNoTail1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsertHeadNoTail2(); // atfdb.amctest:ZdlistInsertHeadNoTail2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_ZdlistInsertHeadNoTail3(); // atfdb.amctest:ZdlistInsertHeadNoTail3
    // void amctest_ZdlistDelCurs(); // atfdb.amctest:ZdlistDelCurs

    // -------------------------------------------------------------------
    // cpp/atf_amc/zslist.cpp
    //

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void amctest_ZslistInsertHead1(); // atfdb.amctest:ZslistInsertHead1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_ZslistInsertHead2(); // atfdb.amctest:ZslistInsertHead2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_ZslistInsertHead3(); // atfdb.amctest:ZslistInsertHead3

    //
    // Insert 1 element in the list, check if it is really in the list
    //
    // void amctest_ZslistInsert1(); // atfdb.amctest:ZslistInsert1

    //
    // Insert 2 elements in the list, check if it they are really in the list
    //
    // void amctest_ZslistInsert2(); // atfdb.amctest:ZslistInsert2

    //
    // Insert 3 elements in the list, check if it they are really in the list
    //
    // void amctest_ZslistInsert3(); // atfdb.amctest:ZslistInsert3

    //
    // Insert 100 items to the list, remove first item 100 times
    // Then try on empty list
    //
    // void amctest_ZslistRemoveFirst(); // atfdb.amctest:ZslistRemoveFirst

    //
    // Insert 100 elements, Remove them in "random" order
    //
    // void amctest_ZslistRemove(); // atfdb.amctest:ZslistRemove

    //
    // check the newly created item is not in the list
    //
    // void amctest_ZslistmtItemDfltCtor(); // atfdb.amctest:ZslistmtItemDfltCtor

    //
    // check that newly created list is empty
    //
    // void amctest_ZslistmtDfltCtor(); // atfdb.amctest:ZslistmtDfltCtor

    //
    // add 1 item, and then delete
    //
    // void amctest_Zslistmt1(); // atfdb.amctest:Zslistmt1

    //
    // add 2 items, and then delete
    //
    // void amctest_Zslistmt2(); // atfdb.amctest:Zslistmt2

    //
    // add 3 items, and then delete
    //
    // void amctest_Zslistmt3(); // atfdb.amctest:Zslistmt3
    // void zs_t_typec_FirstChanged();

    //
    // Insert 3 items, check trigger fires only for the first
    //
    // void amctest_ZslistFirstChangedInsert(); // atfdb.amctest:ZslistFirstChangedInsert

    //
    // Insert 3 items
    // RemoveFirst 3 items, check trigger fires for each
    // RemoveFirst from empty list, check trigger does not fire
    // void amctest_ZslistFirstChangedRemoveFirst(); // atfdb.amctest:ZslistFirstChangedRemoveFirst

    //
    // Insert 4 items
    // Remove in the following order, check trigger:
    // first (first) - fires
    // third (middle) - does not fire
    // fourth (tail) - does not fire
    // second - (the only) - fires
    //
    // void amctest_ZslistFirstChangedRemove(); // atfdb.amctest:ZslistFirstChangedRemove

    //
    // Insert 100 items
    // Flush
    // Trigger fires once
    //
    // void amctest_ZslistFirstChangedFlush(); // atfdb.amctest:ZslistFirstChangedFlush
    // void zsl_h_typec_FirstChanged();

    //
    // Insert 3 items, check the trigger fires for each
    //
    // void amctest_ZslistHeadFirstChangedInsert(); // atfdb.amctest:ZslistHeadFirstChangedInsert
}
