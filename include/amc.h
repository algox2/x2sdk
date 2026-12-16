// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Header: include/amc.h -- Main header
//

#include "include/algo.h"
#include "include/gen/amc_gen.h"
#include "include/gen/amc_gen.inl.h"

// Report the schema defect that X does not hold, and count it.
// Counting keeps a pass from lowering a code an earlier pass raised. The step
// loop notices a failing pass by the exit code rising, so a pass that printed
// two defects and assigned 1 behind a pass that had already raised the code to
// 2 read as clean, and its two lines went out under a code that had not moved.
// Assignment is how many other checks in amc still leave the code, so the code
// a run exits with is not a count of every defect it printed; the generated main
// clamps it at 255 either way.
// amc.BadOptDtor holds two of these defects alone and exits 2, and
// amc.SideloadNossimfile is the same rule read through four of another kind.
#define amccheck(x,y) { if (!(x)) { prerr(y); algo_lib::_db.exit_code++; } }

namespace amc { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/amc/alias.cpp -- Alias field type
    //

    // True if FIELD is an alias of a field of another ctype: a global field naming another
    // namespace's list so that a step can be declared on it.  Such an alias has no value to
    // get, set or read.
    bool ListAliasQ(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Alias(); // amcdb.tclass:Alias
    // void tfunc_Alias_Get(); // amcdb.tfunc:Alias.Get
    // void tfunc_Alias_Set(); // amcdb.tfunc:Alias.Set
    // void tfunc_Alias_ReadStrptrMaybe(); // amcdb.tfunc:Alias.ReadStrptrMaybe

    // -------------------------------------------------------------------
    // cpp/amc/avl.cpp -- AVL tree
    //

    // Declare the tree's fields: on the parent the root, the element count and the cached
    // first and last elements; on each element its parent, children and subtree height.  An
    // element outside the tree has its parent pointer at -1.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Atree(); // amcdb.tclass:Atree

    // Generate the sort predicate, which takes the parent for comparisons that need it.
    // void tfunc_Atree_ElemLt(); // amcdb.tfunc:Atree.ElemLt

    // Generate Prev, the mirror of Next.
    // void tfunc_Atree_Prev(); // amcdb.tfunc:Atree.Prev

    // Generate Next: the element after NODE in sort order, or NULL after the last.
    // void tfunc_Atree_Next(); // amcdb.tfunc:Atree.Next

    // Generate Init: an empty tree.
    // void tfunc_Atree_Init(); // amcdb.tfunc:Atree.Init

    // Generate InTreeQ: true when the element is in the tree.
    // void tfunc_Atree_InTreeQ(); // amcdb.tfunc:Atree.InTreeQ

    // Generate EmptyQ: true when the tree holds no element.
    // void tfunc_Atree_EmptyQ(); // amcdb.tfunc:Atree.EmptyQ

    // Generate First: the smallest element, read from the parent.
    // void tfunc_Atree_First(); // amcdb.tfunc:Atree.First

    // Generate Last: the largest element, read from the parent.
    // void tfunc_Atree_Last(); // amcdb.tfunc:Atree.Last

    // Generate RotateLeft: the right child rises.
    // void tfunc_Atree_RotateLeft(); // amcdb.tfunc:Atree.RotateLeft

    // Generate RotateRight: the left child rises.
    // void tfunc_Atree_RotateRight(); // amcdb.tfunc:Atree.RotateRight

    // Generate Rebalance, which restores heights and balance from NODE up to the root after
    // one element was linked or unlinked below NODE.  The walk stops at a subtree whose height
    // is unchanged: an insert stops at most one rotation after it starts, and a remove
    // continues only while heights shrink.
    // void tfunc_Atree_Rebalance(); // amcdb.tfunc:Atree.Rebalance

    // Generate Insert: descend once to the leaf position, link the row there, note whether
    // every step went left (a new first) or right (a new last), and rebalance from the
    // parent.  A row equal to existing elements goes after them.
    // void tfunc_Atree_Insert(); // amcdb.tfunc:Atree.Insert

    // Generate the cascade delete of every element, when the field has cascdel.
    // void tfunc_Atree_Cascdel(); // amcdb.tfunc:Atree.Cascdel

    // Generate RemoveAll: unlink every element, deleting none.
    // void tfunc_Atree_RemoveAll(); // amcdb.tfunc:Atree.RemoveAll

    // Generate RemoveFirst: remove the smallest element, if any.
    // void tfunc_Atree_RemoveFirst(); // amcdb.tfunc:Atree.RemoveFirst

    // Generate Reinsert: move an element whose key changed to its new place.
    // void tfunc_Atree_Reinsert(); // amcdb.tfunc:Atree.Reinsert

    // Generate Remove.  A row with two children trades places with its successor, the
    // leftmost element of its right subtree, which has no left child; any other row is
    // replaced by its only child.  Rebalancing starts at the lowest element whose children
    // changed.  The cached first and last move to the row's neighbors before it unlinks.
    // void tfunc_Atree_Remove(); // amcdb.tfunc:Atree.Remove

    // Generate FirstGe: the first element not less than a sortfld value.
    // void tfunc_Atree_FirstGe(); // amcdb.tfunc:Atree.FirstGe

    // Generate LastLt: the last element less than a sortfld value.
    // void tfunc_Atree_LastLt(); // amcdb.tfunc:Atree.LastLt

    // Generate the cursor, which walks with Next and needs no state beyond the current row.
    // void tfunc_Atree_curs(); // amcdb.tfunc:Atree.curs

    // -------------------------------------------------------------------
    // cpp/amc/base.cpp -- Base reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Base(); // amcdb.tclass:Base

    // Generate a function to copy fields from a ctype to its base type
    // void tfunc_Base_CopyOut(); // amcdb.tfunc:Base.CopyOut
    // void tfunc_Base_CopyIn(); // amcdb.tfunc:Base.CopyIn
    // void tfunc_Base_Castbase(); // amcdb.tfunc:Base.Castbase
    // void tfunc_Base_Castdown(); // amcdb.tfunc:Base.Castdown
    double ChildRowid(double rowid);
    void CloneFields(amc::FCtype &from, amc::FCtype &to, double next_rowid);

    // -------------------------------------------------------------------
    // cpp/amc/bheap.cpp -- Binary heaps
    //

    // Check the Bheap field being generated and declare its fields in the parent and in the
    // row.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Bheap(); // amcdb.tclass:Bheap

    // Generate Upheap, which moves a hole at heap slot IDX toward the root until ROW fits.
    // With a run it never moves the root, because every caller passes a row at least the root.
    // void tfunc_Bheap_Upheap(); // amcdb.tfunc:Bheap.Upheap

    // Generate Downheap, which moves a hole at slot IDX, the root or below it, toward the
    // leaves until ROW fits.
    // void tfunc_Bheap_Downheap(); // amcdb.tfunc:Bheap.Downheap

    // Generate RemoveRoot, which empties the root when the run holds only the root: the last
    // heap row fills it and sinks.  With no heap rows left the whole Bheap is empty.
    // void tfunc_Bheap_RemoveRoot(); // amcdb.tfunc:Bheap.RemoveRoot

    // Generate RunRemove, which takes the row in run slot IDX out.  The run rows to its left
    // shift right by one; when IDX is the root, the next largest run row becomes the root,
    // which keeps the heap order.
    // void tfunc_Bheap_RunRemove(); // amcdb.tfunc:Bheap.RunRemove

    // Generate Demote, which moves the root of a full run into the heap.  The run's rows shift
    // right, so the next largest becomes the root.  The demoted row is at most every heap row,
    // so it rises to just below the new root.
    // void tfunc_Bheap_Demote(); // amcdb.tfunc:Bheap.Demote

    // Generate RunInsert, which places ROW into its sorted position in a run that is not full.
    // ROW must be at most every heap row.  The run rows smaller than ROW, the root among them,
    // move one slot left, so a ROW at least the root becomes the root.
    // void tfunc_Bheap_RunInsert(); // amcdb.tfunc:Bheap.RunInsert

    // Generate InsertImpl, which places a row that is not in the heap.  It fires no callback;
    // Insert and Reheap decide which ones apply.
    // void tfunc_Bheap_InsertImpl(); // amcdb.tfunc:Bheap.InsertImpl

    // Generate RemoveImpl, which takes a row that is in the heap out of the run or out of the
    // heap.  It fires no callback; Remove, RemoveFirst, Reheap and Cascdel decide which ones
    // apply.
    // void tfunc_Bheap_RemoveImpl(); // amcdb.tfunc:Bheap.RemoveImpl

    // Generate Promote, which moves the smallest heap row into the run: the run shifts left by
    // one slot, the old root becomes an ordinary run row, and the smaller child of the root
    // takes the root's slot.  The last heap row fills the vacated slot and sinks.  The run must
    // have room and the heap must hold a row.  Only fillcurs calls it, so it exists only for a
    // field that asks for one.
    // void tfunc_Bheap_Promote(); // amcdb.tfunc:Bheap.Promote

    // Generate Reheap, which inserts a row or moves it after its key changed.  Without a run
    // the row moves up or down from its slot.  With a run, a root that is the run's only row
    // sinks in place, a heap row whose key is still at least the root moves within the heap,
    // and any other row leaves and enters again.  A row already in the heap fires no OnXref or
    // OnUnref, since it never leaves the index.
    // void tfunc_Bheap_Reheap(); // amcdb.tfunc:Bheap.Reheap

    // Generate ReheapFirst, which moves the first row after its key grew.  The root alone in
    // the run sinks in place; the first of several run rows leaves and enters again.
    // void tfunc_Bheap_ReheapFirst(); // amcdb.tfunc:Bheap.ReheapFirst

    // Generate Set, which writes the key of a row and repositions it.  With a run, Reheap and
    // Remove fire FirstChanged themselves.
    // void tfunc_Bheap_Set(); // amcdb.tfunc:Bheap.Set

    // Generate SetIfBetter, which writes the key of a row unless the row is in the heap with a
    // smaller key.
    // void tfunc_Bheap_SetIfBetter(); // amcdb.tfunc:Bheap.SetIfBetter

    // Generate Cascdel, which deletes every row in the heap.  It takes the row whose removal
    // moves no other row: the last one without a run, and with a run the last heap row while
    // the heap holds one, then the first row of the run.
    // void tfunc_Bheap_Cascdel(); // amcdb.tfunc:Bheap.Cascdel

    // Generate RemoveFirst, which takes the smallest row.  With a run of two or more rows that
    // is the run's leftmost slot, and nothing else moves.
    // void tfunc_Bheap_RemoveFirst(); // amcdb.tfunc:Bheap.RemoveFirst

    // Generate First, which returns the smallest row or NULL.
    // void tfunc_Bheap_First(); // amcdb.tfunc:Bheap.First

    // Generate InBheapQ, which tests a row for membership.  It takes the row alone, since the
    // row's slot says whether it is in the heap.
    // void tfunc_Bheap_InBheapQ(); // amcdb.tfunc:Bheap.InBheapQ

    // Generate Insert, which adds a row that is not in the heap.
    // void tfunc_Bheap_Insert(); // amcdb.tfunc:Bheap.Insert

    // Generate Compact, which halves the pointer array when the rows fill less than a quarter
    // of it.
    // void tfunc_Bheap_Compact(); // amcdb.tfunc:Bheap.Compact

    // Generate Remove, which takes a row out of the heap.
    // void tfunc_Bheap_Remove(); // amcdb.tfunc:Bheap.Remove

    // Generate N, the number of rows in the heap.
    // void tfunc_Bheap_N(); // amcdb.tfunc:Bheap.N

    // Generate EmptyQ
    // void tfunc_Bheap_EmptyQ(); // amcdb.tfunc:Bheap.EmptyQ

    // Generate RemoveAll, which empties the heap and keeps its memory.
    // void tfunc_Bheap_RemoveAll(); // amcdb.tfunc:Bheap.RemoveAll

    // Generate Dealloc, which empties the heap and frees its memory.
    // void tfunc_Bheap_Dealloc(); // amcdb.tfunc:Bheap.Dealloc

    // Generate Reserve, which makes room for N more rows.
    // void tfunc_Bheap_Reserve(); // amcdb.tfunc:Bheap.Reserve

    // Generate the Init statements of the parent
    // void tfunc_Bheap_Init(); // amcdb.tfunc:Bheap.Init

    // Generate the Uninit statements of the parent
    // void tfunc_Bheap_Uninit(); // amcdb.tfunc:Bheap.Uninit

    // Generate ElemLt, which compares the sort fields of rows A and B.
    // void tfunc_Bheap_ElemLt(); // amcdb.tfunc:Bheap.ElemLt

    // Generate ElemLtval, which compares the key of row A with the value B.
    // void tfunc_Bheap_ElemLtval(); // amcdb.tfunc:Bheap.ElemLtval

    // Generate the unordered cursor, which walks the occupied slots in index order.
    // void tfunc_Bheap_unordcurs(); // amcdb.tfunc:Bheap.unordcurs

    // Generate the sorted cursor, which walks the rows in key order.
    // void tfunc_Bheap_curs(); // amcdb.tfunc:Bheap.curs

    // Generate the fillcurs cursor, a sorted cursor that fills the run as it walks.  A field
    // asks for it with a dmmeta.fcurs row, and only a Bheap with a head has a run to fill, so
    // amc refuses it on a field without one.
    // void tfunc_Bheap_fillcurs(); // amcdb.tfunc:Bheap.fillcurs

    // -------------------------------------------------------------------
    // cpp/amc/bitfld.cpp -- Bit fields
    //

    // Validate the bitfield width (1..64) and set up the substitution variables that the
    // bitfield accessors share: source field, bit offset, width, mask, and the integer type of
    // the mask operations.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Bitfld(); // amcdb.tclass:Bitfld

    // Generate the bitfield's contribution to the parent's Init: a Set call storing the field
    // default, emitted only when a default exists.  The source field's row comes first
    // (amc.bitfld_order) when a default exists, so its init does not erase the default.
    // void tfunc_Bitfld_Init(); // amcdb.tfunc:Bitfld.Init

    // Generate the bitfield getter: shift and mask the source field's value to extract the
    // field's bits.
    // void tfunc_Bitfld_Get(); // amcdb.tfunc:Bitfld.Get

    // Generate the bitfield setter: replace the field's bits within the source field's value,
    // leaving the other bits unchanged.
    // void tfunc_Bitfld_Set(); // amcdb.tfunc:Bitfld.Set

    // -------------------------------------------------------------------
    // cpp/amc/bitset.cpp -- Bit sets
    //

    // Check that the bitset element is an unsigned integer builtin of a width the accessors
    // can index, and set up the substitution variables that the bitset accessors share:
    // element width, the index shift and mask that split a bit index, and the bit-scan width.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Bitset(); // amcdb.tclass:Bitset

    // Generate the element-count function for a single-element bitset (the constant 1); an
    // array-backed bitset takes it from the array reftype.
    // void tfunc_Bitset_N(); // amcdb.tfunc:Bitset.N

    // Generate the element accessor for a single-element bitset: return the value itself,
    // ignoring the index; arrays take it from the array reftype.
    // void tfunc_Bitset_qFind(); // amcdb.tfunc:Bitset.qFind

    // Generate the capacity function: the number of bits the bitset holds (element count times
    // element width).
    // void tfunc_Bitset_NBits(); // amcdb.tfunc:Bitset.NBits

    // Generate the unchecked bit read: fetch one bit without bounds checking.
    // void tfunc_Bitset_qGetBit(); // amcdb.tfunc:Bitset.qGetBit

    // Generate the checked bit read: fetch one bit, returning false when the bit index is out
    // of bounds.
    // void tfunc_Bitset_GetBit(); // amcdb.tfunc:Bitset.GetBit

    // Generate the population count: total number of set bits over all elements.
    // void tfunc_Bitset_Sum1s(); // amcdb.tfunc:Bitset.Sum1s

    // Generate the emptiness predicate: true when every bit is zero.
    // void tfunc_Bitset_BitsEmptyQ(); // amcdb.tfunc:Bitset.BitsEmptyQ

    // Generate the unchecked bit clear: zero one bit without bounds checking.
    // void tfunc_Bitset_qClearBit(); // amcdb.tfunc:Bitset.qClearBit

    // Generate the checked bit clear: zero one bit, a no-op when the bit index is out of
    // bounds.
    // void tfunc_Bitset_ClearBit(); // amcdb.tfunc:Bitset.ClearBit

    // Generate the unchecked bit set: set one bit without bounds checking.
    // void tfunc_Bitset_qSetBit(); // amcdb.tfunc:Bitset.qSetBit

    // Generate the checked bit set: set one bit, a no-op when the bit index is out of bounds.
    // void tfunc_Bitset_SetBit(); // amcdb.tfunc:Bitset.SetBit

    // Generate the unchecked bit write: overwrite one bit with VAL without bounds checking.
    // void tfunc_Bitset_qSetBitVal(); // amcdb.tfunc:Bitset.qSetBitVal

    // Generate the unchecked bit or: or VAL into one bit without bounds checking.
    // void tfunc_Bitset_qOrBitVal(); // amcdb.tfunc:Bitset.qOrBitVal

    // Generate the whole-set clear: zero every element; the capacity is unchanged.
    // void tfunc_Bitset_ClearBitsAll(); // amcdb.tfunc:Bitset.ClearBitsAll

    // Generate the set difference: clear the bits of PARENT that are set in RHS.  Skipped for
    // a global ctype, which has no second instance, and a minimal pmask.
    // void tfunc_Bitset_ClearBits(); // amcdb.tfunc:Bitset.ClearBits

    // Generate the set union: or RHS's bits into PARENT.  Skipped for a global ctype, which
    // has no second instance, and a minimal pmask.
    // void tfunc_Bitset_OrBits(); // amcdb.tfunc:Bitset.OrBits

    // Generate the capacity grower for an expandable array: allocate zeroed elements until at
    // least N_BITS bits exist.
    // void tfunc_Bitset_ExpandBits(); // amcdb.tfunc:Bitset.ExpandBits

    // Generate the single-bit grower for an expandable array: ensure bits up to and including
    // BIT_IDX exist, initialized to zero.
    // void tfunc_Bitset_AllocBit(); // amcdb.tfunc:Bitset.AllocBit

    // Generate the supremum function: 1 plus the index of the highest set bit, 0 when no bit
    // is set.
    // void tfunc_Bitset_Sup(); // amcdb.tfunc:Bitset.Sup

    // Generate the bitcurs cursor (struct plus Reset/ValidQ/Access/Next): iterate the indexes
    // of the set bits in ascending order, skipping zero elements with a bit scan.
    // void tfunc_Bitset_bitcurs(); // amcdb.tfunc:Bitset.bitcurs

    // -------------------------------------------------------------------
    // cpp/amc/blkhash.cpp
    //

    // Return the member access path from a key value to the integer named by LINFLD, such as
    // ".seq.value" for a (stream,seq) key whose LINFLD is its seq.  Descend single-field wrapper
    // ctypes (algo.SeqType) until a builtin.  Blkhash and Trie both reach their dense integer
    // this way.
    tempstr LinfldSuffix(amc::FField &linfld);

    // Return the builtin ctype at the end of the wrapper chain that starts at LINFLD, or NULL
    // if the chain does not end in a builtin.
    amc::FCtype *LinfldTerminal(amc::FField &linfld);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Blkhash(); // amcdb.tclass:Blkhash

    // Generate Head, which returns the address of bucket INDEX's chain head.  The bucket sits
    // in segment INDEX/512 of the directory.
    // void tfunc_Blkhash_Head(); // amcdb.tfunc:Blkhash.Head

    // Generate Index, which returns the bucket that a block of hash HASHVAL lives in.  With n
    // buckets and low the largest power of two not above n, buckets below n-low have been split
    // and take one more hash bit.
    // void tfunc_Blkhash_Index(); // amcdb.tfunc:Blkhash.Index

    // Generate Split, which adds bucket n and moves into it the blocks of bucket n-low whose
    // next hash bit is set.  Allocate a new segment when bucket n starts one, and double the
    // directory when it has no room for that segment.
    // void tfunc_Blkhash_Split(); // amcdb.tfunc:Blkhash.Split
    // void tfunc_Blkhash_Find(); // amcdb.tfunc:Blkhash.Find
    // void tfunc_Blkhash_FindX(); // amcdb.tfunc:Blkhash.FindX
    // void tfunc_Blkhash_N(); // amcdb.tfunc:Blkhash.N

    // Generate BlkBytes, which returns the bytes one resident block holds: its header and its
    // slot array.  Times nblk, it is what the index holds in blocks, which a caller with a
    // memory budget charges.
    // void tfunc_Blkhash_BlkBytes(); // amcdb.tfunc:Blkhash.BlkBytes
    // void tfunc_Blkhash_EmptyQ(); // amcdb.tfunc:Blkhash.EmptyQ
    // void tfunc_Blkhash_InsertMaybe(); // amcdb.tfunc:Blkhash.InsertMaybe
    // void tfunc_Blkhash_Remove(); // amcdb.tfunc:Blkhash.Remove
    // void tfunc_Blkhash_FindRemove(); // amcdb.tfunc:Blkhash.FindRemove
    // void tfunc_Blkhash_Cascdel(); // amcdb.tfunc:Blkhash.Cascdel
    // void tfunc_Blkhash_Init(); // amcdb.tfunc:Blkhash.Init
    // void tfunc_Blkhash_Uninit(); // amcdb.tfunc:Blkhash.Uninit
    // void tfunc_Blkhash_curs(); // amcdb.tfunc:Blkhash.curs

    // -------------------------------------------------------------------
    // cpp/amc/blkpool.cpp -- Block pool
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Blkpool(); // amcdb.tclass:Blkpool
    // void tfunc_Blkpool_AllocMem(); // amcdb.tfunc:Blkpool.AllocMem
    // void tfunc_Blkpool_SetBufferSize(); // amcdb.tfunc:Blkpool.SetBufferSize
    // void tfunc_Blkpool_ReserveBuffers(); // amcdb.tfunc:Blkpool.ReserveBuffers
    // void tfunc_Blkpool_FreeMem(); // amcdb.tfunc:Blkpool.FreeMem
    // void tfunc_Blkpool_UsedBytes(); // amcdb.tfunc:Blkpool.UsedBytes
    // void tfunc_Blkpool_Init(); // amcdb.tfunc:Blkpool.Init

    // -------------------------------------------------------------------
    // cpp/amc/cget.cpp -- Getters / Setters
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_cget(); // amcdb.gen:cget

    // -------------------------------------------------------------------
    // cpp/amc/charset.cpp -- Charset functions
    //

    // Preprocess charsets
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_newfield_charset(); // amcdb.gen:newfield_charset
    // void tclass_Charset(); // amcdb.tclass:Charset
    // void tfunc_Charset_Match(); // amcdb.tfunc:Charset.Match

    // -------------------------------------------------------------------
    // cpp/amc/checkxref.cpp -- X-reference checker
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_xref(); // amcdb.gen:check_xref

    // -------------------------------------------------------------------
    // cpp/amc/cmdline.cpp
    //

    // Return the name of the value option FIELD of a command line takes, as its help shows it:
    // the dmmeta.argvtype of its type, enum, flag, pkey, regx, else string.
    tempstr GetCmdArgType(amc::FField& field);

    // Return TRUE if FIELD (in command line context) requires no argument: a bool field or one
    // with "emptyval" provided.
    bool CmdArgValueRequiredQ(amc::FField &field);

    // True if field is a required command-line argument
    bool CmdArgRequiredQ(amc::FField &field);

    // Generate the help string for CTYPE as a command line description, including BASE, the
    // base command line, when provided.  Example output:
    // Usage: dmsess [sess] [options]
    // sess          session name
    // -list         list processes in session
    // -cfg:string   (with -create) debug or release. default: debug
    algo::tempstr GenHelpString(amc::FCtype &ctype, amc::FCtype *base, strptr comment);

    // -------------------------------------------------------------------
    // cpp/amc/cmp.cpp -- Comparison functions
    //

    // Field comparison functions
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Cmp(); // amcdb.tclass:Cmp

    // Next char function for version sort
    // void tfunc_Cmp_Nextchar(); // amcdb.tfunc:Cmp.Nextchar

    // Comparison function for field
    // void tfunc_Cmp_Cmp(); // amcdb.tfunc:Cmp.Cmp

    // Lt function for field
    // void tfunc_Cmp_Lt(); // amcdb.tfunc:Cmp.Lt

    // -------------------------------------------------------------------
    // cpp/amc/concat.cpp -- Pkey constructor
    //
    void GenerateSetForCoveredTrees(amc::FField& sourceField, u64 filledRange, int lastIndex);

    // -------------------------------------------------------------------
    // cpp/amc/count.cpp -- Count reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Count(); // amcdb.tclass:Count
    // void tfunc_Count_Insert(); // amcdb.tfunc:Count.Insert
    // void tfunc_Count_Remove(); // amcdb.tfunc:Count.Remove
    // void tfunc_Count_N(); // amcdb.tfunc:Count.N

    // -------------------------------------------------------------------
    // cpp/amc/cppfunc.cpp -- Cppfunc reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Cppfunc(); // amcdb.tclass:Cppfunc
    // void tfunc_Cppfunc_Get(); // amcdb.tfunc:Cppfunc.Get

    // C++ already constructs the field; no extra Init needed.
    // void tfunc_Cppfunc_Init(); // amcdb.tfunc:Cppfunc.Init
    // void tfunc_Cppfunc_Set(); // amcdb.tfunc:Cppfunc.Set

    // -------------------------------------------------------------------
    // cpp/amc/cppsym.cpp
    //

    // Return the key of the record that TUPLE holds, <ssimfile>:<first attribute>, the
    // spelling every record key takes.
    tempstr GetTupleRec(algo::Tuple &tuple);

    // Register CPPNAME, a symbol spelled ns.name (or name alone at global scope), as coming
    // from the record whose key is ACRKEY.  With EXTRN, hand-written code defines the symbol
    // and generated code calls it; otherwise generated code defines it.  One name can come from
    // several records, as the overloads of one user function do, so the row's key is the pair.
    // An empty CPPNAME, which the schema's empty ctype row yields, registers nothing.
    void InsCppsym(algo::strptr cppname, algo::strptr acrkey, bool extrn = false);

    // Return the C++ name of FUNC as ns.name, or name alone at global scope, the spelling that
    // gendb.cppsym uses.
    tempstr GetCppname(amc::FFunc &func);

    // Return the key of the record that makes amc call user function FUNC, as
    // <ssimfile>:<pkey>, or empty when no record does.  amc spells the binding
    // gstatic/<ssimfile>:<pkey> for a gstatic table, and <table>:<pkey> for a dmmeta table
    // such as fstep or dispatch_msg.
    tempstr GetFuncAcrkey(amc::FFunc &func);

    // Mark what the run loaded from disk, before any generator adds ctypes or constants of its
    // own.  A loaded ctype is original, and in a namespace with C++ output its struct ns::Name
    // comes from dmmeta.ctype.  A loaded constant comes from its own dmmeta.fconst row; a
    // constant that amc makes up later sets its own record or none.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_origin(); // amcdb.gen:origin

    // -------------------------------------------------------------------
    // cpp/amc/ctype.cpp -- Ctype code generators
    //

    // Validate the per-ctype attributes that the generators assume: a global ctype admits no
    // ccmp, no chash and no second instance, and minmax requires a raw operator < (builtin,
    // extrn ccmp, or genop:Y order:Y ccmp).
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Ctype(); // amcdb.tclass:Ctype

    // Generate the de-initialization function, scanning all fields in reverse order: cascdel
    // fields, remove the record from all indexes, run user-defined cleanup for all fields, and
    // un-init fields (frees memory).
    // void tfunc_Ctype_Uninit(); // amcdb.tfunc:Ctype.Uninit

    // The key field of XREF in child CTYPE: the child's pointer to the parent.  The xref of a
    // field of dispatch type has one per member, the member's own Upptr to the parent.
    amc::FField *XrefKeyfld(amc::FXref &xref, amc::FCtype &ctype);

    // True when the key field of XREF, the child's pointer to the parent, is of dispatch type.
    bool DispViaQ(amc::FXref &xref);

    // Name of the local variable, after p_, that holds the parent of XREF in a function of child
    // CTYPE: the key field's name, and for a key field of dispatch type the parent ctype's name
    // too, since one such key field reaches parents of several types.
    tempstr XrefParentVar(amc::FXref &xref, amc::FCtype &ctype);

    // Introduce a local variable that points to the parent side of XREF by evaluating the path
    // given by the xref, xreffld and xrefvia records.
    bool ComputeAccess(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FXref &xref, amc::FFunc &func, amc::FGenXref &frame, bool check_null, algo::strptr rowname);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype_XrefMaybe(); // amcdb.tfunc:Ctype.XrefMaybe
    // void tfunc_Ctype_Unref(); // amcdb.tfunc:Ctype.Unref
    // void tfunc_Ctype_Hash(); // amcdb.tfunc:Ctype.Hash

    // Comparison function for the ctype.  Equality is a property of a field as well as of a
    // type: the same field (algo.Smallstr100) can be made case-insensitive for comparison within
    // some ctype.  So the Cmp function for a ctype does not call out to the field type's own
    // function.
    // void tfunc_Ctype_Cmp(); // amcdb.tfunc:Ctype.Cmp

    // Less-than function for ctype
    // void tfunc_Ctype_Lt(); // amcdb.tfunc:Ctype.Lt
    // void tfunc_Ctype_Init(); // amcdb.tfunc:Ctype.Init
    // void tfunc_Ctype_Update(); // amcdb.tfunc:Ctype.Update
    // void tfunc_Ctype_Min(); // amcdb.tfunc:Ctype.Min
    // void tfunc_Ctype_Max(); // amcdb.tfunc:Ctype.Max
    // void tfunc_Ctype_UpdateMin(); // amcdb.tfunc:Ctype.UpdateMin
    // void tfunc_Ctype_UpdateMax(); // amcdb.tfunc:Ctype.UpdateMax

    // Equality function for the ctype, field by field:
    // - ignore pad bytes;
    // - call a field's Eq function if it has one (usually a custom fcmp record);
    // - compare pointers and big-endian fields bitwise;
    // - compare string fields as regular strings;
    // - use the field type's Eq function if the field has none;
    // - otherwise use C++ operator "==", which must be defined.
    // void tfunc_Ctype_Eq(); // amcdb.tfunc:Ctype.Eq
    // void tfunc_Ctype_ToCmdline(); // amcdb.tfunc:Ctype.ToCmdline

    // Used with command lines
    // void tfunc_Ctype_NArgs(); // amcdb.tfunc:Ctype.NArgs
    // void tfunc_Ctype_Print(); // amcdb.tfunc:Ctype.Print
    // void tfunc_Ctype_Read(); // amcdb.tfunc:Ctype.Read
    // void tfunc_Ctype_EqEnum(); // amcdb.tfunc:Ctype.EqEnum
    // void tfunc_Ctype_GetAnon(); // amcdb.tfunc:Ctype.GetAnon
    // void tfunc_Ctype_GetMsgLength(); // amcdb.tfunc:Ctype.GetMsgLength
    // void tfunc_Ctype_GetMsgMemptr(); // amcdb.tfunc:Ctype.GetMsgMemptr
    // void tclass_Ctype2(); // amcdb.tclass:Ctype2

    // Generate constructor.
    // void tfunc_Ctype2_Ctor(); // amcdb.tfunc:Ctype2.Ctor

    // True when the ctype gets a fieldwise constructor: a cpptype row asks for a constructor,
    // over at least one field that the constructor can take an argument for.
    bool FieldwiseCtorQ(amc::FCtype &ctype);

    // Generate the fieldwise constructor: one argument per constructor-passable field, each
    // member initialized from its argument.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype2_FieldwiseCtor(); // amcdb.tfunc:Ctype2.FieldwiseCtor
    // void tfunc_Ctype2_EnumCtor(); // amcdb.tfunc:Ctype2.EnumCtor

    // Generate the copy constructor or assignment operator (the two are very similar).
    void GenCopyCtorOrAssignOp(bool copyctor);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype2_CopyCtor(); // amcdb.tfunc:Ctype2.CopyCtor
    // void tfunc_Ctype_AssignOp(); // amcdb.tfunc:Ctype.AssignOp
    // void tfunc_Ctype2_Dtor(); // amcdb.tfunc:Ctype2.Dtor
    // void tfunc_Ctype_EqOp(); // amcdb.tfunc:Ctype.EqOp
    // void tfunc_Ctype_NeOp(); // amcdb.tfunc:Ctype.NeOp
    // void tfunc_Ctype_LtOp(); // amcdb.tfunc:Ctype.LtOp
    // void tfunc_Ctype_GtOp(); // amcdb.tfunc:Ctype.GtOp
    // void tfunc_Ctype_LeOp(); // amcdb.tfunc:Ctype.LeOp
    // void tfunc_Ctype_GeOp(); // amcdb.tfunc:Ctype.GeOp
    // void tfunc_Ctype_EqOpAryptr(); // amcdb.tfunc:Ctype.EqOpAryptr

    // -------------------------------------------------------------------
    // cpp/amc/delptr.cpp -- Delptr reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Delptr(); // amcdb.tclass:Delptr
    // void tfunc_Delptr_Init(); // amcdb.tfunc:Delptr.Init
    // void tfunc_Delptr_Uninit(); // amcdb.tfunc:Delptr.Uninit
    // void tfunc_Delptr_Delete(); // amcdb.tfunc:Delptr.Delete
    // void tfunc_Delptr_Access(); // amcdb.tfunc:Delptr.Access

    // -------------------------------------------------------------------
    // cpp/amc/dflt.cpp -- Field default
    //

    // Compute the C++ expression for FIELD's default value: the field's own dflt or, for a
    // reftype that stores the value inline, the value type's cdflt row.  A cextern type
    // initialized by memset gets 0 in place of an empty default.  An empty result means no
    // default; print emitters compare against the expression to skip default-valued fields.
    tempstr DfltExprVal(amc::FField &field);

    // Compute the initialization expression for a bitfield: the field's dflt, squashed to empty
    // when it is a no-op (bool false, or 0 when the value type's cdflt is already 0).  The
    // source field's initializer zeroes every bit, so an empty result tells the bitfield Init
    // generator to emit no initialization step.
    tempstr DfltExprBitfld(amc::FField &field);

    // Retarget the instance reference in DFLT, a field-default C++ expression.  A default may
    // name the containing instance as *this (Field_UpdateDflt's message-length default
    // ssizeof(*this)), and an emitter that names the instance differently (the Init function's
    // parent parameter, a pool row, _db) substitutes PAREXPR for the reference.  Substitute
    // each reference as a whole identifier, so a longer identifier that starts with the same
    // characters (*thisvalue) survives verbatim.
    // C++ spells the implicit object two ways: *this is the object, and this is a pointer to it.
    // The pointer spelling substitutes the address of PAREXPR, parenthesized, so the member
    // access in this->len binds to the whole address expression (&parent->len would take the
    // address of the member).  Run both passes, because a reference left in either spelling
    // would reach a generated non-member function, where neither name is declared.
    void DfltRetarget(cstring &dflt, strptr parexpr);

    // Compute the field's effective default (field.dflt) from the schema: a field with no
    // explicit default inherits its value type's cdflt; a message's type field defaults to the
    // msgtype constant, and its length field to the message-length expression.  A freshly
    // constructed message then identifies its own type and length without caller involvement.
    void Field_UpdateDflt(amc::FField &field);

    // -------------------------------------------------------------------
    // cpp/amc/disp/call.cpp -- Dispatch call
    //

    // Private function adding a message's cycles to the dispatch trace, one per member, for a
    // call:Y dispatch whose disptrace has cycle:Y.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_UpdateCycles(); // amcdb.tfunc:Dispatch.UpdateCycles

    // Declaration of the user-implemented callback of each member, for a call:Y dispatch.
    // void tfunc_Dispatch_Msg(); // amcdb.tfunc:Dispatch.Msg

    // Declaration of the user-implemented default case, for a call:Y dispatch with unk:Y.
    // void tfunc_Dispatch_Unkmsg(); // amcdb.tfunc:Dispatch.Unkmsg

    // Call-dispatch by case, the raw form, for a call:Y dispatch.
    // void tfunc_Dispatch_DispatchRaw(); // amcdb.tfunc:Dispatch.DispatchRaw

    // Call-dispatch by message header, for a call:Y dispatch whose members share a header with
    // a type field and a length (in the header or from the caller).
    // void tfunc_Dispatch_Dispatch(); // amcdb.tfunc:Dispatch.Dispatch

    // Dispatch returning void, for hooks; present wherever Dispatch is.
    // void tfunc_Dispatch_DispatchVoid(); // amcdb.tfunc:Dispatch.DispatchVoid

    // -------------------------------------------------------------------
    // cpp/amc/disp/casetype.cpp -- Dispatch case: the dispatch ctype and its type field
    //

    // Check the dispatch ctype against the members, compute P_CTYPE_HDR, P_CASETYPE and each
    // member's selector, and add the field ptr.  P_CTYPE_HDR is non-NULL if all members share one message header.
    // P_CASETYPE is the ctype holding the case constants: the dispatch ctype when its type
    // field is an integer, or the header's type ctype.  A type field whose arg differs from the
    // shared header's typefld arg, a ctype type field over members without one header, and two
    // members of one case are errors.
    void Disp_PrepCtype(amc::FDispatch &dispatch);

    // -------------------------------------------------------------------
    // cpp/amc/disp/del.cpp
    //

    // Tfunc Dispatch.DeleteMsg: generate <Dispatch>_DeleteMsg when the dispatch calls for it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_DeleteMsg(); // amcdb.tfunc:Dispatch.DeleteMsg

    // -------------------------------------------------------------------
    // cpp/amc/disp/filter.cpp -- Dispatch filter
    //

    // Create new fields for dispatch filters.
    void Filter_NewField();

    // Generate the match functions of the dispatch's filter ctype, <Dispatch>Filter, for a
    // dispatch with a dispfilter.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_Filter(); // amcdb.tfunc:Dispatch.Filter

    // -------------------------------------------------------------------
    // cpp/amc/disp/get.cpp -- Dispatch getter: one field across the messages of a dispatch
    //

    // Tfunc Dispatch.Get: generate one getter per dmmeta.dispget row of a dispatch of messages
    // framed by one header with a type field.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_Get(); // amcdb.tfunc:Dispatch.Get

    // -------------------------------------------------------------------
    // cpp/amc/disp/kafka_decode.cpp
    //

    // Tfunc Dispatch.KafkaDecode: generate <Dispatch>_KafkaDecode when the dispatch calls for it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_KafkaDecode(); // amcdb.tfunc:Dispatch.KafkaDecode

    // -------------------------------------------------------------------
    // cpp/amc/disp/kafka_encode.cpp
    //

    // Tfunc Dispatch.KafkaEncode: generate <Dispatch>_KafkaEncode when the dispatch calls for it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_KafkaEncode(); // amcdb.tfunc:Dispatch.KafkaEncode

    // -------------------------------------------------------------------
    // cpp/amc/disp/main.cpp -- Dispatch main
    //

    // The dispatch whose type field the current tfunc generates for.
    amc::FDispatch &Disp_Cur();

    // Create a function of the current Dispatch tfunc, keyed <field>.<NAME>, NAME defaulting to
    // the tfunc's name.  The generator gives the function its name and arguments.
    amc::FFunc &Disp_CreateFunc(algo::strptr name = "");
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Dispatch(); // amcdb.tclass:Dispatch

    // Run tclass Dispatch on the type field of each dispatch of the namespace.
    // void gen_ns_dispatch(); // amcdb.gen:ns_dispatch

    // Create new fields for dispatch filters.
    void Disp_NewField();
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_dispenum(); // amcdb.gen:dispenum

    // -------------------------------------------------------------------
    // cpp/amc/disp/msg.cpp -- Dispatch on message
    //

    // Create a dispatch collecting all messages that use a given message header.  For example,
    // collect all xyz messages into a dispatch xyz::MsgHeaderMsgs, which can read and print xyz
    // message types.
    void Disp_CreateFromMsg();

    // -------------------------------------------------------------------
    // cpp/amc/disp/print.cpp -- Dispatch print
    //

    // Tfunc Dispatch.PrintMsg: generate <Dispatch>_PrintMsg for a print:Y dispatch whose members
    // share a header.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_PrintMsg(); // amcdb.tfunc:Dispatch.PrintMsg

    // Tfunc Dispatch.PrintFmt: generate <Dispatch>_PrintFmt when PrintFmtQ.
    // void tfunc_Dispatch_PrintFmt(); // amcdb.tfunc:Dispatch.PrintFmt

    // Tfunc Dispatch.HeartbeatQ: generate <Dispatch>_HeartbeatQ when PrintFmtQ.
    // void tfunc_Dispatch_HeartbeatQ(); // amcdb.tfunc:Dispatch.HeartbeatQ

    // -------------------------------------------------------------------
    // cpp/amc/disp/read.cpp -- Dispatch read from string
    //
    amc::FCfmt *FindStringRead(amc::FCtype &ctype);

    // Tfunc Dispatch.ReadMsg: generate <Dispatch>_ReadMsg for a read:Y dispatch.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Dispatch_ReadMsg(); // amcdb.tfunc:Dispatch.ReadMsg

    // Tfunc Dispatch.ReadMsgMaybe: generate <Dispatch>_ReadMsgMaybe for a read:Y dispatch.
    // void tfunc_Dispatch_ReadMsgMaybe(); // amcdb.tfunc:Dispatch.ReadMsgMaybe

    // -------------------------------------------------------------------
    // cpp/amc/disp/ref.cpp -- Fields of dispatch type: a pointer to one member and its case
    //

    // True when FIELD is a Val whose arg is a dispatch ctype.
    bool DispRefQ(amc::FField &field);

    // Expression for the integer case stored in the dispatch value EXPR, of the dispatch ctype
    // of DISP.  The type field holds an integer, or a ctype whose one field holds it.
    tempstr DispCaseValExpr(amc::FDispatch &disp, algo::strptr expr);

    // The member's via for the xref of a dispatch-typed FIELD: the one Upptr of MEMBER to the
    // ctype of FIELD, or NULL when MEMBER has none or several.
    amc::FField *DispMemberVia(amc::FField &field, amc::FCtype &member);

    // True when XREF indexes the members of a dispatch through a field of dispatch type; each
    // member then reaches the parent through its own via (DispMemberVia).
    bool DispXrefQ(amc::FXref &xref);

    // Check the fields of dispatch type, and list each one's xref on the dispatch's members
    // (c_dispxref).  A field of dispatch type is a Val (amc.dispref_reftype).  Its xref names no
    // via (amc.dispref_via): each member's via is its one Upptr to the parent ctype, which must
    // exist and be unique.
    void Disp_CheckRef();

    // Variables of a field of dispatch type.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Dispref(); // amcdb.tclass:Dispref

    // Return true when the field holds no member.
    // void tfunc_Dispref_EmptyQ(); // amcdb.tfunc:Dispref.EmptyQ

    // Per member: return the member the field holds, or NULL when it holds another or none.
    // void tfunc_Dispref_Get(); // amcdb.tfunc:Dispref.Get

    // Per member, for a field with no xref: make the field hold ROW.  A field with an xref is
    // filled only through each member's own xref (InsertMaybe), so that the member's Upptr and
    // the field agree; a Set there would replace the member without unlinking it.
    // void tfunc_Dispref_Set(); // amcdb.tfunc:Dispref.Set

    // Per member: make the field hold nothing when it holds ROW.
    // void tfunc_Dispref_Remove(); // amcdb.tfunc:Dispref.Remove

    // Per member, for a field with an xref: make the field hold ROW unless it holds another row,
    // and return whether it holds ROW.  The member's XrefMaybe calls it.
    // void tfunc_Dispref_InsertMaybe(); // amcdb.tfunc:Dispref.InsertMaybe

    // For a cascdel field: delete the member the field holds, through the pool of the member's
    // ctype.
    // void tfunc_Dispref_Cascdel(); // amcdb.tfunc:Dispref.Cascdel

    // -------------------------------------------------------------------
    // cpp/amc/enum.cpp -- Enumerated types
    //

    // Emit constants: c++ enums (fconst for integers) and extern strings (fconst for
    // non-integers).
    void Main_GenEnum(amc::FNs& ns, amc::FCtype &ctype);
    tempstr Enumtype(amc::FField &field);

    // -------------------------------------------------------------------
    // cpp/amc/exec.cpp -- Exec reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Exec(); // amcdb.tclass:Exec

    // The child runs in field proc, an algo_lib.FProc, and algo_lib starts, waits and kills it:
    // callers call algo_lib::ProcWait and algo_lib::ProcKill on it, and its own Uninit kills a
    // child still running.  A generated function only fills proc.args from path and cmd.
    // void tfunc_Exec_Init(); // amcdb.tfunc:Exec.Init
    // void tfunc_Exec_Start(); // amcdb.tfunc:Exec.Start
    // void tfunc_Exec_Exec(); // amcdb.tfunc:Exec.Exec
    // void tfunc_Exec_ExecX(); // amcdb.tfunc:Exec.ExecX
    // void tfunc_Exec_ToCmdline(); // amcdb.tfunc:Exec.ToCmdline

    // Append to FUNC's body code that passes this process's -verbose, -debug and -trace to the
    // child whose argv it builds, when CMDTYPE is a command with a ccmdline, so a trace given to
    // a tool also reaches the processes it starts.
    void GenArgvInherit(algo_lib::Replscope &R, amc::FCtype &cmdtype, amc::FFunc &func);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Exec_ToArgv(); // amcdb.tfunc:Exec.ToArgv
    // void tfunc_Exec_Execv(); // amcdb.tfunc:Exec.Execv
    void NewFieldExec();

    // -------------------------------------------------------------------
    // cpp/amc/fast.cpp -- Fixfast generator
    //

    // Check that every namespace with FAST codecs declares the two pmasks that those codecs
    // qualify each field's previous value through.  The pmask is a field of the namespace's own
    // FastState record, so a missing row is one defect of the namespace however many messages it
    // codes.  Report it once, since reporting per message or codec function would charge the same
    // defect hundreds of times.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_fast(); // amcdb.gen:check_fast

    // Prepare FAST data
    // void gen_fast_presence(); // amcdb.gen:fast_presence

    // Type FAST encode
    // void tfunc_Ctype_FastEncode(); // amcdb.tfunc:Ctype.FastEncode

    // Type FAST decode
    // void tfunc_Ctype_FastDecode(); // amcdb.tfunc:Ctype.FastDecode
    // void tfunc_Ctype_FixEncode(); // amcdb.tfunc:Ctype.FixEncode

    // FAST - ns functions
    // void gen_ns_fast(); // amcdb.gen:ns_fast

    // -------------------------------------------------------------------
    // cpp/amc/fbuf.cpp -- Byte buffer
    //

    // Check the element type of every Bytebuf and Linebuf: one byte wide, and for a Linebuf
    // comparable with ==.
    // A Linebuf or Bytebuf measures its message in bytes, and its element type is the unit the
    // message is handed back in.  A Bytebuf of u32 keeps a 12-byte message as msglen 12 and
    // returns 12 elements, 48 bytes, 36 of them past the data.  Only a one-byte element makes
    // the two units the same.  A Msgbuf carries its length in the header and has any element type.
    // Run after gen_compute_size: only a bltin or extern ctype carries a declared csize, and a
    // generated ctype's width comes from the emitted struct body.  An element of unknown width
    // is rejected under its own reason.
    // A Linebuf finds the end of its message by comparing each element with the delimiter, so
    // its ScanMsg reads `hdr[msglen] == <dflt>`.  Emit the comparison only for the reading
    // direction and only when the scanner is amc's own (an ffunc ScanMsg with extrn:Y is the user's).
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_fbuf(); // amcdb.gen:check_fbuf

    // Generate the buffer's members and the functions that its direction and buffer type call;
    // txt/exe/amc/fbuf.md documents the reftype.
    // void tclass_Fbuf(); // amcdb.tclass:Fbuf

    // Generate $name_BeginRead: attach a file descriptor to the read buffer and arm its
    // edge-triggered epoll readiness hook.
    // void tfunc_Fbuf_BeginRead(); // amcdb.tfunc:Fbuf.BeginRead

    // Generate $name_BindMsg for a read fbuf whose ScanMsg is hand-written (ffunc ScanMsg with
    // extrn:Y).  A hand scanner takes the length of the message at the read cursor from the peer:
    // a frame header or a parser.  BindMsg is the one place a hand scanner reports a message,
    // and badline hand_msgvalid refuses a hand write of the msgvalid flag, so every length a
    // peer names is bounded here before GetMsg returns it or SkipMsg advances by it.
    // A length below MINLEN ends the buffer with EBADMSG: a frame shorter than its header would
    // skip less than itself, and 0 would read the same frame forever.  A length the bytes held
    // cover is the message; a longer one waits, since the scanner may grow the buffer toward it
    // (a gateway grows it with the bytes that arrive), and Refill ends a full buffer that holds no
    // message with E2BIG.
    // A scanner that holds a message of no bytes as its own state passes MINLEN 0.
    // void tfunc_Fbuf_BindMsg(); // amcdb.tfunc:Fbuf.BindMsg
    // void tfunc_Fbuf_GetMsg(); // amcdb.tfunc:Fbuf.GetMsg
    // void tfunc_Fbuf_Init(); // amcdb.tfunc:Fbuf.Init
    // void tfunc_Fbuf_Max(); // amcdb.tfunc:Fbuf.Max

    // Generate $name_Ceiling for a buffer that declares one: the backlog at which a reserve
    // write closes the buffer.  The ceiling belongs to the field, but the function takes the
    // parent as Max does, because two ctypes of one namespace may each hold a buffer of the same
    // name, and the parent's type tells their functions apart.
    // void tfunc_Fbuf_Ceiling(); // amcdb.tfunc:Fbuf.Ceiling
    // void tfunc_Fbuf_N(); // amcdb.tfunc:Fbuf.N

    // Generate $name_Refill: read available bytes from the file descriptor into the read buffer.
    // void tfunc_Fbuf_Refill(); // amcdb.tfunc:Fbuf.Refill
    // void tfunc_Fbuf_RemoveAll(); // amcdb.tfunc:Fbuf.RemoveAll
    // void tfunc_Fbuf_ScanMsg(); // amcdb.tfunc:Fbuf.ScanMsg
    // void tfunc_Fbuf_Shift(); // amcdb.tfunc:Fbuf.Shift

    // Generate $name_SkipBytes: mark a number of buffer bytes as consumed, advancing the read cursor.
    // void tfunc_Fbuf_SkipBytes(); // amcdb.tfunc:Fbuf.SkipBytes

    // Generate $name_SkipMsg: advance the read cursor past the current message.
    // void tfunc_Fbuf_SkipMsg(); // amcdb.tfunc:Fbuf.SkipMsg

    // Generate $name_Grow: make room for a reserve write by doubling the allocation, or by
    // closing the buffer when the peer has stopped reading.
    // A peer that stops reading while it keeps asking would make doubling spend the process's
    // memory on one connection, so a buffer that declares a ceiling stops there.  The mark of
    // such a peer is its backlog, the bytes queued from earlier answers, and not the size of one
    // answer.  So a write closes the buffer when the backlog has reached the ceiling, and a
    // buffer holds at most the ceiling plus one answer.
    // Refusing the one write would leave a hole in the peer's stream, because a reserve writer
    // never checks.  So the close records ENOBUFS, sets eof (every later write is refused), and
    // arms the teardown condition: eof when the buffer has one, ready otherwise.
    // An i32 addresses the allocation, so no buffer grows past INT32_MAX: one with a ceiling
    // closes there; one without exits, since its writer was promised that every block is written.
    // void tfunc_Fbuf_Grow(); // amcdb.tfunc:Fbuf.Grow

    // Generate $name_WriteReserve: append a block of bytes, growing the buffer as the block
    // needs.
    // void tfunc_Fbuf_WriteReserve(); // amcdb.tfunc:Fbuf.WriteReserve

    // Generate $name_WriteAll: append a block of bytes to the write buffer, shifting or flushing to the fd to make room.
    // void tfunc_Fbuf_WriteAll(); // amcdb.tfunc:Fbuf.WriteAll
    // void tfunc_Fbuf_WriteMsg(); // amcdb.tfunc:Fbuf.WriteMsg

    // Generate $name_BeginWrite: attach a file descriptor to the write buffer and arm its edge-triggered outflow hook.
    // void tfunc_Fbuf_BeginWrite(); // amcdb.tfunc:Fbuf.BeginWrite

    // Generate $name_PairReady: turn one descriptor's readiness into the ready condition of each buffer of the pair.
    // The kernel reports a hangup or an error together with the bytes that came before it, so
    // the function arms the read side on either, as on a read event; the read reaches the end
    // after the bytes.  A pair whose read buffer has no ready list ends at once.
    // void tfunc_Fbuf_PairReady(); // amcdb.tfunc:Fbuf.PairReady

    // Generate $name_BeginReadWrite: attach one descriptor to a read/write buffer pair under a single epoll registration.
    // void tfunc_Fbuf_BeginReadWrite(); // amcdb.tfunc:Fbuf.BeginReadWrite

    // Generate $name_Outflow: write buffered bytes to the file descriptor, retiring the readiness hook once drained.
    // void tfunc_Fbuf_Outflow(); // amcdb.tfunc:Fbuf.Outflow
    // void tfunc_Fbuf_EndRead(); // amcdb.tfunc:Fbuf.EndRead
    // void tfunc_Fbuf_EndWrite(); // amcdb.tfunc:Fbuf.EndWrite
    // void tfunc_Fbuf_Realloc(); // amcdb.tfunc:Fbuf.Realloc

    // Generate the fbuf's contribution to the parent's Uninit: return the buffer's memory to its
    // pool and leave the field in the state of a fresh Init, so a record reinitialized in place
    // neither frees a block twice nor reuses a freed one.
    // void tfunc_Fbuf_Uninit(); // amcdb.tfunc:Fbuf.Uninit
    // void tfunc_Fbuf_GetAlloc(); // amcdb.tfunc:Fbuf.GetAlloc
    // void tfunc_Fbuf_GetAllocReserve(); // amcdb.tfunc:Fbuf.GetAllocReserve

    // Generate $name_BeginAlloc: reserve a contiguous block of bytes in the byte buffer and
    // return a write pointer, or NULL when it does not fit.
    // void tfunc_Fbuf_BeginAlloc(); // amcdb.tfunc:Fbuf.BeginAlloc
    // void tfunc_Fbuf_BeginAllocReserve(); // amcdb.tfunc:Fbuf.BeginAllocReserve

    // Generate $name_Trim for a read buffer that declares a reserve: a drained buffer that
    // grew past its reserve returns to it (InsReturnToReserve).  The caller picks the moment,
    // because a frame handler may hold a pointer into the buffer until it has finished with
    // the message.  A buffer that holds bytes keeps its allocation.  A write buffer returns to
    // its reserve in RemoveAll, which SkipBytes calls once the buffer drains.
    // void tfunc_Fbuf_Trim(); // amcdb.tfunc:Fbuf.Trim

    // Generate $name_FreeBlock for a buffer that declares a reserve: the one free of the
    // buffer's block, which the return to the reserve and Uninit call, and Realloc too on an
    // Lpool.  An Lpool keeps a freed block resident for the life of the process, so on an
    // Lpool (LpoolBlockQ) a block that grew past the reserve to 1 MiB or more first gives its
    // pages to the system (algo_lib::ReleasePages), all but the first page, where the pool
    // writes its free-list link.  On a transparent huge page the advice splits the huge page
    // under the block, and only the first small page stays resident; advising the first page
    // too would let the link write fault in a whole new huge page, and the resident set would
    // not fall.  Realloc rounds a grown max up to the Lpool's power-of-two block, so the
    // release covers the whole block past its first page.  A block under
    // 1 MiB keeps its pages: a reserve-size block, which the next record reuses, and a grown
    // block under the threshold, such as a 256 or 512 KiB block grown from a 128 KiB reserve,
    // which stays resident in the Lpool.  A block on huge pages keeps its pages too, since
    // ReleasePages never advises it.  Malloc returns a large chunk to the
    // system itself, so a malloc-backed FreeBlock only frees.
    // void tfunc_Fbuf_FreeBlock(); // amcdb.tfunc:Fbuf.FreeBlock

    // Generate $name_Reserve for a buffer that declares a reserve: the size the buffer
    // allocates at init and returns to through Trim.  The function takes the parent as Max does.
    // void tfunc_Fbuf_Reserve(); // amcdb.tfunc:Fbuf.Reserve

    // -------------------------------------------------------------------
    // cpp/amc/fcast.cpp -- Implicit casts
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Fcast(); // amcdb.tclass:Fcast
    // void tfunc_Fcast_Cast(); // amcdb.tfunc:Fcast.Cast

    // -------------------------------------------------------------------
    // cpp/amc/fcmap.cpp -- Fcmap generation (enum<->enum conversion)
    //

    // Get the conversion function if it exists
    amc::FFunc* ConvertFuncMaybe(amc::FCtype& from, amc::FCtype& to);

    // TODO: warn about this case: A.b = A.c, A.d = A.e yields only one function A_FromA()
    // instead of 2 (and a compile error).
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_fcmap(); // amcdb.gen:fcmap

    // -------------------------------------------------------------------
    // cpp/amc/fcond.cpp
    //

    // The Upptr field that FCOND redirects through (NULL when via is empty): the pointed-to
    // record, and not the record carrying the watched field, enters and leaves the list.
    amc::FField *FcondViaField(amc::FFcond &fcond);

    // The tclass condition that FCOND watches on FIELD, NULL when FIELD is a Val whose
    // conditions are its own values.  Every other reftype declares its conditions as amcdb.tcond
    // rows of its tclass, and the value component of the fcond key names one.
    amc::FTcond *FcondTcond(amc::FField &field, amc::FFcond &fcond);

    // The fcond row declaring condition TCOND on FIELD, NULL when FIELD declares no membership
    // for it.  A tclass generator calls this at each point it can report TCOND, naming the
    // condition by its generated symbol (amcdb_tcond_Fbuf_ready), and emits nothing where the row
    // is absent.  A generator that asks for a condition its own tclass does not declare is a
    // generator bug, and fails here.
    amc::FFcond *FindFcond(amc::FField &field, algo::strptr tcond);

    // The namespace-qualified name of the function that does OP (Insert or Remove) of a record on
    // FCOND's index.
    tempstr FcondOpFunc(amc::FFcond &fcond, algo::strptr op);

    // The insert function of FCOND's index, for a generator that needs the function itself (an
    // fbuf hands it to callback_Set1 as the file descriptor's readiness hook).  The function
    // takes the record carrying the watched field, so a via redirection has no way through;
    // FcondNocallbackQ rejects that combination up front.
    tempstr FcondInsFunc(amc::FFcond &fcond);

    // True when FCOND cannot be installed as a plain callback on the record carrying the watched
    // field, because it redirects the membership elsewhere.
    bool FcondNocallbackQ(amc::FFcond &fcond);

    // Emit into BODY the list operation that FCOND declares, OP being Insert or Remove, on the
    // record carrying the watched field or on the record its via pointer names.  The generated
    // Insert and Remove are self-guarding, so repeating the operation is a no-op, and a NULL via
    // pointer skips it.
    void AddFcondOp(algo::cstring &body, amc::FFcond &fcond, algo::strptr op);

    // Resolve FCOND's value component to the C++ expression that the generated setter compares
    // against: the fconst symbol when FIELD's values are named by fconsts, the literal for bool
    // and integer fields.  An unresolvable value fails with an error naming the record.
    tempstr FcondCppValue(amc::FField &field, amc::FFcond &fcond);

    // Check fcond records: the condition belongs to the watched field's domain (a value of a Val
    // field, or a condition that its reftype's tclass declares); the ins index is intrusive and
    // lives on the namespace global of the same namespace; its xref does not compete for
    // insertion; and the type of the inserted record (the watched ctype, or the via target)
    // matches the index's element type.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_fcond(); // amcdb.gen:check_fcond

    // Emit the fcond membership dispatch as the body of SET, the generated setter of FIELD: on a
    // value change, rows matching the old value remove (rem:Y), the assignment happens, and rows
    // matching the new value insert.  A same-value Set performs no list operation, because
    // conditions are level-triggered and the level did not change.
    void AddFcondSetBody(amc::FFunc &set, amc::FField &field);

    // Emit the initial-membership dispatch into XREFMAYBE, the generated x-reference function of
    // CTYPE: each fcond row on a Val field inserts the record (or its via target) when the field
    // holds the row's value at xref time.  The initial value thereby decides the initial
    // membership: a record that must start registered leaves the field at its default (or sets
    // it before XrefMaybe), and no manual arm is written.  Emit after the xref inserts, so via
    // pointers assigned by the x-reference step are in place.  A condition of another reftype has
    // no initial value to read: its tclass reports it when it flips, and a buffer that starts
    // empty never flipped.
    void AddFcondXrefMaybeBody(amc::FFunc &xrefmaybe, amc::FCtype &ctype);

    // -------------------------------------------------------------------
    // cpp/amc/fconst.cpp -- Constants, string <-> int conversion
    //

    // Bit mask that FIELD's store applies to a value: the declared width for a Bitfld field,
    // whose setter masks the store to those bits, and all ones for any other field.
    // This is the one place the mask is computed.  The bitfield accessors, the decimal reader's
    // range, an fconst value's range check and a length field's largest frame all ask here.
    // The shift computes the mask for widths one to sixty-three, because a u64 has no shift by
    // sixty-four or more.  A width of exactly sixty-four is legal and names every bit, so all
    // ones is its exact mask.
    // A width outside one to sixty-four is out of bounds, and the bitfield check reports it,
    // naming the field, before any accessor is emitted.  This rule then falls back on all ones.
    // test/amc/fconst_bitfld_width.ssim pins the accepted and refused widths, and
    // amc.FconstBitfldWidth is the golden.
    u64 FieldStoreMask(amc::FField &field);

    // Max value that FIELD's store can hold: the arg type's max (GetMinMax), clamped to the bits
    // the store keeps (FieldMaxStore).  Return false when the arg resolves to no integer type; the
    // field then has no numeric range and MAX holds the widest-signed fallback.
    bool FieldMaxStore(amc::FField &field, u64 &max);

    // Min value that FIELD's store can hold: the arg type's min (GetMinMax), raised to zero when
    // the store keeps fewer bits than a signed arg type spans.  A Bitfld's Set masks the store to
    // the declared width, and its Get casts those bits back to the arg type without
    // sign-extending, so a 4-bit field with arg i8 stores -1 as 0xf and reads 15.  The store keeps
    // the sign only when its bits, minus the sign bit, still reach the arg type's maximum (an
    // 8-bit field with arg i8).  Return false when the arg resolves to no integer type; the field
    // then has no numeric range and MIN holds the widest-signed fallback.
    bool FieldMinStore(amc::FField &field, u64 &min);

    // True when FIELD carries bitfields.  Its constants then name bits within a value and not
    // whole values, so no constant names a value for print.
    bool FieldBitsetQ(amc::FField &field);

    // True when FCONST is the first constant of its field, in the field's order, to carry its
    // value.  Some fields give one value two or more names, and the code that prints a value, in
    // every language, names it by the first.
    bool FirstFconstQ(amc::FFconst &fconst);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Fconst(); // amcdb.tclass:Fconst

    // Generate $name_GetEnum: read the field's stored value as its enum type.
    // void tfunc_Fconst_GetEnum(); // amcdb.tfunc:Fconst.GetEnum
    // void tfunc_Fconst_SetEnum(); // amcdb.tfunc:Fconst.SetEnum

    // Generate $name_ToCstr: map the field's numeric value to its string constant, or NULL when none matches.
    // void tfunc_Fconst_ToCstr(); // amcdb.tfunc:Fconst.ToCstr

    // Generate $name_Print: emit the field as its string constant, falling back to the numeric value.
    // void tfunc_Fconst_Print(); // amcdb.tfunc:Fconst.Print

    // Generate $name_SetStrptrMaybe: set the field from a string constant, returning false when the string matches none.
    // void tfunc_Fconst_SetStrptrMaybe(); // amcdb.tfunc:Fconst.SetStrptrMaybe

    // Generate $name_SetStrptr: set the field from a string constant, using the supplied default when none matches.
    // void tfunc_Fconst_SetStrptr(); // amcdb.tfunc:Fconst.SetStrptr

    // Generate $name_ReadStrptrMaybe: read the field from a string, trying the string constant
    // first, then the underlying type.
    // void tfunc_Fconst_ReadStrptrMaybe(); // amcdb.tfunc:Fconst.ReadStrptrMaybe

    // Validate each fconst's value against the store of the field it names.  A ten-bit bitfield
    // with arg u32 that carries an fconst of 2000 sets 976 through the generated Set, so a tuple
    // naming that symbol comes back holding a number the schema never named.  Hold the value to
    // the store's bounds (FieldMinStore, FieldMaxStore), which the field's reader already
    // imposes; a value outside them fails the run naming the fconst and the range.
    // The store bounds a magnitude one side at a time: the positive side reaches the store's
    // maximum, and the negative side reaches the negation of its minimum, which is zero for an
    // unsigned store.  Keeping sign and magnitude apart lets an unsigned store hold every value
    // up to 18446744073709551615.
    // Do not bound a value that is no complete integer literal (a shift expression, character
    // literal, LE_STR, a name only the C++ compiler resolves), nor a field whose arg resolves
    // to no integer type.  Report a magnitude that outruns 64 bits.
    // The fconsts of a field that sources bitfields are masks, so a word using its top bit
    // carries a mask past its own signed maximum by design; gen_check_bitfld bounds each.
    // void gen_check_fconst(); // amcdb.gen:check_fconst

    // -------------------------------------------------------------------
    // cpp/amc/fdec.cpp -- Decimal types
    //

    // Compute the numeric range that the fdec field's storage holds, once per field; the Dec
    // tfuncs generate their range checks from the stored bounds.  An arg with no integer range
    // cannot back those checks, so the run fails naming the field and its arg.  Check the decimal
    // place count here too, before any tfunc builds arithmetic from it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Dec(); // amcdb.tclass:Dec

    // Generate $name_GetDouble: return the fixed-point field as a double, dividing by the decimal scale.
    // void tfunc_Dec_GetDouble(); // amcdb.tfunc:Dec.GetDouble

    // Generate $name_GetInt: return the integer portion of the fixed-point field, dividing by the decimal scale.
    // void tfunc_Dec_GetInt(); // amcdb.tfunc:Dec.GetInt

    // Generate the ctype's GetScale accessor returning the fixed-point scale constant, only when
    // the ctype carries a single fdec field.
    // void tfunc_Dec_GetScale(); // amcdb.tfunc:Dec.GetScale

    // Generate $name_qSetDouble: set the fixed-point field from a double, rounding to the nearest representable value.
    // void tfunc_Dec_qSetDouble(); // amcdb.tfunc:Dec.qSetDouble

    // Generate $name_SetDoubleMaybe: store VAL scaled and rounded to the nearest scaled integer,
    // returning false when that integer is outside the field's range.
    // Check both bounds before the rounding, against the field's range widened by the half unit
    // that the rounding moves: maxval must be accepted (214748364.7 scales to exactly 2147483647,
    // the top of an i32 field with one implied place) while a value that rounds to maxval+1 must
    // not, and the bottom of the range needs the same allowance or a value that rounds up to
    // minval is refused while its mirror at the top stores.  Half a unit also keeps the upper bound
    // safe for a field as wide as the double's integer reach: converting the type's maximum to a
    // double rounds it up to the next power of two, and half a unit disappears into that rounding,
    // leaving the bound strict, so no double at or above the type's magnitude is stored (that would
    // be undefined behavior).  At the bottom of such a field the type's minimum is a power of two,
    // exactly representable, and the half unit disappears the other way: the strict bound then
    // refuses the minimum, a double whose neighbors are a thousand units away.
    // void tfunc_Dec_SetDoubleMaybe(); // amcdb.tfunc:Dec.SetDoubleMaybe

    // Generate $name_ReadStrptrMaybe: parse a decimal string into the scaled integer that the field
    // stores, returning false on a bad character or a value the field cannot hold.
    // void tfunc_Dec_ReadStrptrMaybe(); // amcdb.tfunc:Dec.ReadStrptrMaybe

    // Generate $name_Print: format the fixed-point field as a decimal string.
    // void tfunc_Dec_Print(); // amcdb.tfunc:Dec.Print

    // -------------------------------------------------------------------
    // cpp/amc/field.cpp -- Generic field generator
    //

    // A field's ffunc names are validated by the MarkUsed mechanism alone: every emission site
    // calls FindFfunc(...,true), so a name that no generator consumes (a typo, or a name that does
    // not apply to the field's reftype/tclass) stays unmarked and gen_check_ffunc reports it.  The
    // set of tfuncs that actually run for the field is the authority, so no upfront tclass check
    // is needed.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Field(); // amcdb.tclass:Field
    // void tclass_Field2(); // amcdb.tclass:Field2
    // void tfunc_Field_Cleanup(); // amcdb.tfunc:Field.Cleanup
    // void tfunc_Field_Userinit(); // amcdb.tfunc:Field.Userinit

    // Declare the user function that an ffunc OnArgv asks for on the current field.  A generated
    // reader calls it once the words of a command line are read into their record, passing the
    // record's usage text and the reader's errors, and it returns true when the command should
    // run.  FIELD holds the common options: the base command line of a tool, or the hook of a
    // gfunc whose argument is the request, in which case the function takes that argument first.
    // void tfunc_Field_OnArgv(); // amcdb.tfunc:Field.OnArgv

    // Find the ffunc named NAME that dmmeta.ffunc declares on FIELD; NULL if none.  The field's
    // zs_ffunc list holds every ffunc declared on it, and for almost every field it is empty.  If
    // MARK_USED is true and the ffunc is found, set ffunc.used so gen_check_ffunc does not warn.
    // Pass true at emission sites and false at classification-only queries (PlaindataVisit).
    amc::FFfunc *FindFfunc(amc::FField &field, algo::strptr name, bool mark_used = false);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Field_OnXref(); // amcdb.tfunc:Field.OnXref
    // void tfunc_Field_OnUnref(); // amcdb.tfunc:Field.OnUnref
    // void tfunc_Field_Cascdel(); // amcdb.tfunc:Field.Cascdel

    // Provide a read function for the field if it already has a Set function or the underlying
    // type supports read.  The field reader reads text, so it calls the type's String read
    // (<Type>_ReadStrptrMaybe); a type with only a Json or Tuple read gives a reader that
    // reads nothing, and a JSON read of the field goes through <Type>_ReadJsonMaybe.
    // void tfunc_Field2_ReadStrptrMaybe(); // amcdb.tfunc:Field2.ReadStrptrMaybe
    // void tfunc_Field_Concat(); // amcdb.tfunc:Field.Concat

    // True if deleting a row of FIELD's ctype deletes the rows FIELD holds (dmmeta.cascdel delchild:Y)
    bool DelchildQ(amc::FField &field);

    // True if deleting the row FIELD holds deletes FIELD's parent (dmmeta.cascdel delparent:Y)
    bool DelparentQ(amc::FField &field);

    // True if ReadFieldExpr for the field
    bool HasReadExprQ(amc::FField &field);

    // Return a bool expression reading field FIELD in struct PARENT from value STRVAL, or FALSE
    // if impossible.
    tempstr ReadFieldExpr(amc::FField &field, algo::strptr parent, algo::strptr strval);

    // -------------------------------------------------------------------
    // cpp/amc/func.cpp -- C++ function output
    //

    // Add argument CPPEXPR to the most recent function call or declaration in TEXT:
    // AddCallArg("abcd();","x") -> "abcd(x);" and AddCallArg("abcd(y) abc","x") ->
    // "abcd(y, x) abc".  Experimental: if CONDITION is false, do nothing.
    void AddArg(cstring &text, strptr cppexpr, bool condition);

    // Same but without conditions
    void AddArg(cstring &text, strptr cppexpr);

    // Add prototype arg of type TYPE and name NAME to function FUNC, only if CONDITION is true.
    amc::Funcarg* AddProtoArg(amc::FFunc &func, strptr type, strptr name, bool condition);

    // Same but without condition
    amc::Funcarg* AddProtoArg(amc::FFunc &func, strptr type, strptr name);

    // Declare the return value of function FUNC: a Funcarg marked RETVAL=true, of type TYPE and
    // name NAME, initialized with INITIALIZER.  If NAME is not empty, also declare a variable with
    // that name and type: `TYPE NAME;` when INITIALIZER is "", otherwise `TYPE NAME = INITIALIZER;`.
    // The "finalize" step inserts "return <retval>" automatically.
    amc::Funcarg* AddRetval(amc::FFunc &func, strptr type, strptr name, strptr initializer);

    // Add a type argument TYPE (a c++ expression) to function FUNC, which becomes a template.
    amc::Funcarg* AddTypearg(amc::FFunc &func, strptr type);

    // Append to FUNC's body a call to FIELD's Set<Present> accessor for each pmask that the field
    // belongs to; REF names the parent record (collapsed by ParentArgExpr when the parent is a
    // global).
    void SetPresent(amc::FFunc &func, strptr ref, amc::FField &field);

    // Create the function for the current field (amc::_db.genctx.p_field) and tfunc
    // (amc::_db.genctx.p_tfunc), named from the field name and the tfunc name ("field_FuncName")
    // unless FUNCNAME gives an explicit name.  Return a reference to the FUNC record.
    // Set these options in FUNC from the TFUNC prototype: glob, wur, inl, globns, isalloc,
    // nothrow, ismacro, pure.  Initialize the function comment from the tfunc prototype.  Disable
    // the function if the namespace has exceptions disabled and the tfunc is labeled HASTHROW.
    // If PROTO is set, initialize FUNC.PROTO to the function name and add a default first argument
    // unless the function is on a global field.
    amc::FFunc &CreateCurFunc(bool proto = false, algo::strptr funcname = "");

    // Return non-null pointer to ctype's init function.
    amc::FFunc *init_GetOrCreate(amc::FCtype &ctype);

    // True if FUNC is private to its namespace's .cpp text and gets a prototype at the top of
    // it (gen_ns_print_proto).
    bool PrivProtoQ(amc::FFunc &func);

    // Emit the function prototype into OUT.  If CTYPE_CONTEXT is specified, the declaration is
    // for use inside the struct, so different C++ syntax rules apply.
    void PrintFuncProto(amc::FFunc& func, amc::FCtype *ctype_context, cstring &out, bool querymode);
    void PrintFuncBody(amc::FNs& ns, amc::FFunc& func);
    bool SetRetType(amc::FFunc &func, amc::FCtype &ctype);

    // Append to FUNC's body a (void)NAME statement unless NAME is already used in the body (as a
    // whole identifier) or consumed by a constructor initializer; this keeps generated functions
    // clean under -Wunused-parameter.
    void MaybeUnused(amc::FFunc &func, strptr name);
    amc::Funcarg* FindArg(amc::FFunc &func, strptr name);

    // Create function marked as inline,nothrow,ret.
    amc::FFunc &CreateInlineFunc(algo::strptr name);

    // -------------------------------------------------------------------
    // cpp/amc/fwddecl.cpp -- Forward declarations
    //

    // Return TRUE if namespace NS already contains a forward declaration of FWDDECL, directly or
    // transitively through a namespace included in ns_gen.h.
    bool FwdDeclExistsQ(amc::FNs &ns, amc::FFwddecl &fwddecl);

    // Return TRUE if FIELD requires a forward declaration for its type, which may be unknown where
    // the field is defined.
    bool FwdDeclQ(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_fwddecl2(); // amcdb.gen:ns_fwddecl2

    // emit forward-declarations of steps
    // void gen_ns_fwddecl(); // amcdb.gen:ns_fwddecl

    // -------------------------------------------------------------------
    // cpp/amc/gen.cpp -- AMC Generators (amcdb.gen)
    //
    amc::FField *InsField(const dmmeta::Field &field);

    // Move FIELD so that it appears immediately after field AFTER.
    void PlaceFieldAfter(amc::FField &field, amc::FField &after);
    bool HasAllocQ(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_usedns(); // amcdb.gen:usedns
    // void gen_include(); // amcdb.gen:include
    // void gen_ns_check_main(); // amcdb.gen:ns_check_main

    // Check each cascdel row.  A row with delchild:Y names an unambiguous delete target: more
    // than one instance access path to the field's target leaves unclear which instance a cascade
    // delete removes.  A row with delparent:Y has delchild:Y and sits on a Ptr whose xref goes
    // through an Upptr of the child to the parent, or on an indexing field of dispatch type, whose
    // members each have one Upptr to the parent: the child finds its parent through that Upptr, and
    // the parent's delete takes the child along.
    // void gen_check_cascdel(); // amcdb.gen:check_cascdel
    // void gen_check_ssimsort(); // amcdb.gen:check_ssimsort

    // Check that every field of a command line (a ctype read with a strfmt:Argv cfmt, HasArgvReadQ,
    // whose fields are the options a person types) carries a comment of at most 80 characters.  The
    // comment is the option's line in -help and its heading in the README, and anything longer goes
    // in the README under that heading.
    // void gen_check_cmdcomment(); // amcdb.gen:check_cmdcomment
    // void gen_countxref(); // amcdb.gen:countxref

    // Check the dependency order of gstatic tables: a table may refer only to tables loaded before
    // it and never to a finput table, because finput data is not loaded when the static
    // initializers run.  Within one namespace the tables load in the order of their gstatic
    // rows (rowid, an index over all gstatic rows).  The generated init loads each library
    // before a namespace that depends on it through dev.targdep, so a table may refer to
    // another namespace's table only when its own namespace depends on that one.  Check that
    // each dmmeta.gfunc names a Hook field of a gstatic table, and that each hook of a gstatic
    // table has its gfunc.
    // void gen_check_static(); // amcdb.gen:check_static
    // void gen_check_prefix(); // amcdb.gen:check_prefix
    // void gen_basepool(); // amcdb.gen:basepool

    // TODO: also check that targdep path exists between namespaces?
    // void gen_check_basepool(); // amcdb.gen:check_basepool

    // Validate each bitfield against its source field: the source must be a sized integer, the
    // bitfield must fit within its bits, and bitfields sharing a source field must not overlap.
    // Bound the width above by 64 as well as below by 1, because 64 bits is all that a mask over
    // the field can select (the mask is a u64).  A 65-bit field of a u128 source has an offset and a
    // width that the source holds, so the two tests below pass it.  The bitfield accessors refuse
    // such a width later, one field at a time, and end the run with a message that carries neither
    // offset nor width.  Reporting it here carries both and counts it as a defect, so a universe
    // with several bad widths reports every one (amc.FconstBitfldWidth holds a negative width, a
    // zero one and a 65, and draws a line for each).
    // void gen_check_bitfld(); // amcdb.gen:check_bitfld

    // Rewrite reftype:Pkey fields into reftype:Val
    // void gen_lookuppkey(); // amcdb.gen:lookuppkey

    // Ensure an fregx record exists for each field of type Regx or RegxSql.  Rewrite RegxSql fields
    // as Regx, regxtype Sql (a generalization of the original RegxSql reftype).
    // void gen_rewrite_regx(); // amcdb.gen:rewrite_regx

    // Validate every ffunc by the code actually generated: each emission site calls FindFfunc with
    // mark_used=true, so an ffunc left unused names a function that no generator produced (a typo,
    // or a name that does not apply to the field, such as FindRemove on a Val, OnXref on a field
    // whose access path never inserts, InputMaybe on a non-finput field).  This is the sole
    // ffunc-name check, and the set of tfuncs that run for the field is the authority.
    // void gen_check_ffunc(); // amcdb.gen:check_ffunc

    // Check that each field's reftype is backed by its per-reftype record (dmmeta.tary,
    // dmmeta.thash, ...).  Later gen phases dereference these records, so reftype errors end the
    // run here.
    // void gen_check_reftype(); // amcdb.gen:check_reftype
    // void gen_detectinst(); // amcdb.gen:detectinst
    // void gen_prep_field(); // amcdb.gen:prep_field

    // Check that each big-endian field can be stored byteswapped: the field is a Val of a builtin
    // type flagged bigendok, and the type's width is one that the byteswap primitives cover
    // (be16toh/be32toh/be64toh).  Verify the width independently of the bigendok claim, because a
    // bltin row could flag a width with no primitive (a 128-bit integer), and Val Get/Set would emit
    // a call to a nonexistent swap function: uncompilable output with a zero exit.  A width of zero
    // means the width is unknown in this universe (the type's csize row is absent), and the
    // diagnostic names the missing row and does not prescribe a width change.  Each rejection
    // reports and continues, accumulating into the exit code.
    // void gen_check_bigend(); // amcdb.gen:check_bigend

    // Walk all xrefs and populate ctype.c_parent, which lists the "parent" ctypes (those used by
    // this ctype).
    // void gen_xref_parent(); // amcdb.gen:xref_parent

    // Record that ctype CHILD of XREF depends on ctype PARENT, and check that the ssimfiles of
    // the two load in that order.
    void XrefParent(amc::FXref &xref, amc::FCtype &child, amc::FCtype &parent);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_datafld(); // amcdb.gen:datafld
    // void gen_ctype_toposort(); // amcdb.gen:ctype_toposort

    // Determine CTYPE's plaindata and has_dtor flags, recursing into the type of every member
    // first, and store both on the ctype (see gen_plaindata).  A ctype already on the visit list
    // keeps its values, so the walk costs one pass over the graph and a ctype that contains itself
    // terminates.
    void PlaindataVisit(amc::FCtype &ctype);

    // Determine, for each ctype, whether it can be copied with memcpy (plaindata) and whether
    // destroying it does anything (has_dtor).  The two facts are separate, and one field reftype
    // tells them apart: a Varlen or Opt member is addressed in place inside its parent, so the
    // parent allocates nothing and needs no destructor, but the member's extent is decided at
    // runtime, so the parent has no fixed size and cannot be memcopied.  Conflating them would
    // report a destructor for every nested variable-length message, and amc refuses to nest one
    // whose element type has a destructor.  Both walk the same ctype graph, so one pass computes
    // both.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_plaindata(); // amcdb.gen:plaindata
    tempstr Argtype(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_prep_ctype(); // amcdb.gen:prep_ctype
    // void gen_xref2(); // amcdb.gen:xref2

    // Select every namespace that generates C++ or is projected into a language.
    // void gen_select_ns(); // amcdb.gen:select_ns

    // Generate Fconst from a column of some table.
    // void gen_gconst(); // amcdb.gen:gconst

    // Generate Fconst from a column of some table.
    // void gen_bitfldenum(); // amcdb.gen:bitfldenum
    // void gen_prep_fconst(); // amcdb.gen:prep_fconst

    // Read the rows of the table SSIMFILE (SideloadRows) into amc's static tuples, each tagged with
    // ctype ROWCTYPE so that ctype's c_static lists them, and return how many rows were read.  WHAT
    // names the declaration kind that wants the rows (gstatic, gfunc) and SUBJECT the field it
    // declares; both appear in every diagnostic.  Report and count an unreadable file or a line that
    // is no tuple as an error, and go on, so one run reports every bad line.
    int LoadStaticRows(algo::strptr what, algo::strptr subject, algo::strptr ssimfile, algo::strptr rowctype);

    // Side-load the ssimfile rows behind each gstatic field into the static_tuple table; they
    // become the compiled-in initializers of the gstatic table.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_load_gstatic(); // amcdb.gen:load_gstatic

    // Generate numeric fconsts from string fconsts
    // void gen_clonefconst(); // amcdb.gen:clonefconst
    // void gen_newfield_exec(); // amcdb.gen:newfield_exec
    // void gen_newfield_count(); // amcdb.gen:newfield_count

    // convert cbase records into fields of reftype Base
    // void gen_newfield_cbase(); // amcdb.gen:newfield_cbase

    // convert cbase records into fields of reftype Base
    // void gen_check_basefield(); // amcdb.gen:check_basefield
    // void gen_newfield_sortfld(); // amcdb.gen:newfield_sortfld

    // Check that every Ptrary field has its dmmeta.ptrary record, and extend unique ptrarys with a
    // membership flag on the target ctype.
    // void gen_newfield_ptrary(); // amcdb.gen:newfield_ptrary
    // void gen_newfield_dispatch(); // amcdb.gen:newfield_dispatch
    // void gen_newfield_cfmt(); // amcdb.gen:newfield_cfmt

    // Check pack consistency within a namespace: every ctype in a packed namespace must be packed,
    // and every field of a packed ctype must be packed.
    // void gen_ns_check_pack(); // amcdb.gen:ns_check_pack

    // A singly linked list must scan to locate the element to delete, so it is an access path with
    // quadratic deletion cost.  So is a Ptrary.
    bool SlowDelQ(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_check_path(); // amcdb.gen:ns_check_path
    // void gen_ns_pkeytypedef(); // amcdb.gen:ns_pkeytypedef
    // void gen_ns_enums(); // amcdb.gen:ns_enums
    // void gen_ns_include(); // amcdb.gen:ns_include
    // void gen_ns_funcindex(); // amcdb.gen:ns_funcindex

    // Write into OUT the prototypes of NS's private functions, the ones PrivProtoQ selects,
    // in one namespace block.  Every .cpp file of NS carries the block.
    void PrintPrivProto(amc::FNs &ns, cstring &out);

    // Print the static function prototype declarations to the cpp file.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_print_proto(); // amcdb.gen:ns_print_proto
    // void gen_ns_print_struct(); // amcdb.gen:ns_print_struct
    // void gen_ns_curstext(); // amcdb.gen:ns_curstext
    // void gen_ns_pnew(); // amcdb.gen:ns_pnew
    // void gen_ns_func(); // amcdb.gen:ns_func
    // void gen_ns_operators(); // amcdb.gen:ns_operators

    // Generate code to load gstatic tables, added to the FDb Init function.  Gstatics load in the
    // order of their ctypes.
    // void gen_ns_gstatic(); // amcdb.gen:ns_gstatic
    // void gen_ns_check_lim(); // amcdb.gen:ns_check_lim
    // void gen_proc(); // amcdb.gen:proc

    // Check that each fcurs row names a cursor that its field's reftype supports (the matching
    // amcdb.tcurs row is in the input set).
    // void gen_check_fcurs(); // amcdb.gen:check_fcurs

    // Check that the element type of a Varlen or Opt field has no destructor.  Both reftypes address
    // their element in place inside the enclosing message, so no separate object has a lifetime for
    // amc to end, and a destructor would never be called.
    // Check also that no ctype's fields claim the end of the fixed portion twice: varlen data and an
    // optional trailing element both begin there, and only varlen fields carry the end offset that
    // lets one follow another.
    // void gen_check_varlen(); // amcdb.gen:check_varlen

    // Generate a global list c_ssimfile_sorted, which indexes ssimfiles in topological order.
    // void gen_sortssimfile(); // amcdb.gen:sortssimfile
    // void gen_create_userfunc(); // amcdb.gen:create_userfunc

    // Write the derived tables (ctypelen, cppsym, dispsig, tracefld, tracerec) back to the output
    // dataset through an acr subprocess, so they match the code that this run generated.
    // void gen_table_write(); // amcdb.gen:table_write
    // void gen_ssimdb(); // amcdb.gen:ssimdb

    // -------------------------------------------------------------------
    // cpp/amc/gfunc.cpp
    //

    // Make each namespace that binds a row of a gfunc with a gfuncargv include the generated header
    // of the gfuncargv's ns.  The function that amc writes for the row declares a record of that
    // ns's ctype, and a generated file prints its includes before any function, so add the edge
    // here, once the namespaces' closures are known.
    void GfuncInclude();

    // For every dmmeta.gfunc whose functions come from several namespaces, read the source table
    // that its gfuncsrc names and bind each row: the row's namespace gets the function for the row's
    // key, and its Init assigns it.  A row binds the hook only when the hook's namespace is in the
    // row's closure, since one source table may serve the hooks of several tables, each reachable
    // from its own processes.  These are generation errors: a row that reaches no hook of its table,
    // two strangers binding one record in one process, and a gfuncargv on a gfunc with no source
    // table or on a hook with no ffunc OnArgv.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_gfunc(); // amcdb.gen:ns_gfunc

    // -------------------------------------------------------------------
    // cpp/amc/global.cpp -- Global (FDb)
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Global(); // amcdb.tclass:Global
    // void tfunc_Global_Init(); // amcdb.tfunc:Global.Init
    int c_parentns_FindIndex(amc::FNs& ns, amc::FNs *val);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Global_LoadTuplesMaybe(); // amcdb.tfunc:Global.LoadTuplesMaybe
    // void tfunc_Global_LoadTuplesFile(); // amcdb.tfunc:Global.LoadTuplesFile
    // void tfunc_Global_LoadTuplesFd(); // amcdb.tfunc:Global.LoadTuplesFd
    // void tfunc_Global_SaveTuples(); // amcdb.tfunc:Global.SaveTuples
    // void tfunc_Global_InsertStrptrMaybe(); // amcdb.tfunc:Global.InsertStrptrMaybe

    // Generate <ns>::RemoveStrptrMaybe(strptr str), the mirror of InsertStrptrMaybe for the delete
    // branch of Syscmd_SsimMsg.  Switch on the type-tag, parse the tuple, find the record by pkey via
    // the basetype's Thash, and call <finput-name>_Delete.  Skip finputs without a pkey-Thash: the
    // generated case logs a verblog and returns true, so unrelated tables cause no errors.
    // void tfunc_Global_RemoveStrptrMaybe(); // amcdb.tfunc:Global.RemoveStrptrMaybe
    // void tfunc_Global_InitReflection(); // amcdb.tfunc:Global.InitReflection
    // void tfunc_Global_LoadSsimfileMaybe(); // amcdb.tfunc:Global.LoadSsimfileMaybe
    // void tfunc_Global_main(); // amcdb.tfunc:Global.main
    // void tfunc_Global_WinMain(); // amcdb.tfunc:Global.WinMain

    // Generate Load() for a shared object with a main.  A host process calls it once it has loaded
    // the object, and it does what an executable's main() does before the main loop: initialize
    // every library of the closure in dependency order, store ARGC and ARGV where an executable
    // keeps its command line, start the clock and call the user-defined Main.  The host drives the
    // main loop after that, so Load returns, and an exception goes to the host, which reports it as a
    // failed load.
    // void tfunc_Global_Load(); // amcdb.tfunc:Global.Load

    // Generate Unload() for a shared object with a main: uninitialize every library of the closure in
    // reverse dependency order, as an executable's main() does on its way out.  The host is unloading
    // the object and has nobody to report an error to, so drop an error.
    // void tfunc_Global_Unload(); // amcdb.tfunc:Global.Unload
    // void tfunc_Global_MainLoop(); // amcdb.tfunc:Global.MainLoop

    // True if namespace OTHER is in the dependency closure of NS: NS itself, or a namespace that NS
    // depends on through dev.targdep.  The closure is what one process built from NS links, and so
    // what shares its main loop.
    bool InClosureQ(amc::FNs &ns, amc::FNs &other);

    // Generate the Steps function of an executable NS: one call per direct step of every namespace in
    // its closure.  Steps run by band (amcdb.stepband: input, work, output, idle, yield), and within a
    // band in dependency order, the executable's own first.  A library contributes its steps here and
    // emits no step function of its own, which lets a namespace override one of them.  An alias step
    // on a list whose own namespace steps it takes that step's place, in that slot, and the library's
    // step function is not called; the overriding step may call it.  An alias step on a list with no
    // step of its own is an ordinary step of the namespace that declares it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Global_Steps(); // amcdb.tfunc:Global.Steps
    // void tfunc_Global_Main(); // amcdb.tfunc:Global.Main

    // Return the expression `$cpptype &NAME = $ns::$_db.$fieldname`, where $cpptype is the type of
    // FIELD, $ns its namespace, $_db the global instance in $ns, and $fieldname the field's name.
    tempstr VarRefToGlobal(amc::FField &field, strptr name);

    // Per-ctype field-aware command-line reader, the single intelligent parser.  Parse ARGS, a word
    // array already split (from real argv, or from a tokenized command string), into the fields of
    // PARENT, accumulating diagnostics in ERR.  It consults $Name_NArgs so a bare "-opt" consumes the
    // next word as its value, and it splits "-opt:value".  When the ctype carries a basecmdline (a
    // tool's algo_lib.Cmdline), read those base options into that global in the same pass.
    void GenReadArgvFunc(amc::FCtype &ctype);

    // Emit $Name_ReadArgv only for ctypes that declare a readable strfmt:Argv cfmt (command lines),
    // the gate that tfunc_Ctype_NArgs uses.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype_ReadArgv(); // amcdb.tfunc:Ctype.ReadArgv

    // Emit a by-name lookup over the namespace's commands: how many words the option FIELD of the
    // command named CMD takes.  Each command has a $Name_NArgs, and nothing maps a name to one, so a
    // caller holding only a typed line cannot ask.  A hand-written map would fall behind the schema
    // silently; one emitted from the ctype list that the functions come from cannot.
    // void tfunc_Ns_CmdNArgs(); // amcdb.tfunc:Ns.CmdNArgs

    // Emit a by-name walk over the options of the namespace's commands: the IDX-th option of the
    // command named CMD, in field order, with the name of the value it takes and its comment.  A
    // program that reads a typed line (lltui's verbs) lists, completes and explains a command's
    // options from it, so its help and its parser come from the same ctype.  A positional
    // (anonfld), a Base field and an alias are no options.
    // void tfunc_Ns_CmdOpt(); // amcdb.tfunc:Ns.CmdOpt
    // void tfunc_Global_ReadArgv(); // amcdb.tfunc:Global.ReadArgv

    // -------------------------------------------------------------------
    // cpp/amc/gsymbol.cpp -- Generate strings from tables
    //

    // Generate regular c++ symbols from tables
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_gsymbol(); // amcdb.gen:ns_gsymbol

    // -------------------------------------------------------------------
    // cpp/amc/hook.cpp -- Hook (function pointer)
    //

    // Return true if HOOK keeps a context word: an instance hook whose function is not called with
    // its parent row.
    bool HookCtxQ(amc::FHook &hook);

    // Determine if the hook is static: the parent ctype uses gstatic to assign all hook values at
    // start time.  Non-static hooks get a Set function.
    bool StaticQ(amc::FHook &hook);

    // Return true when FIELD is a hook whose functions a dmmeta.gfunc row places in the hooked
    // table's own namespace.  The table's static load assigns such a hook from the row's function.
    bool GfuncLocalQ(amc::FField &field);

    // Create a new ctype for the hook, named <ctype>_<field>_hook, in the style of cursors.
    void NewFieldHook(amc::FHook &hook);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_newfield_hook(); // amcdb.gen:newfield_hook
    // void tclass_Hook(); // amcdb.tclass:Hook
    // void tfunc_Hook_Set0(); // amcdb.tfunc:Hook.Set0
    // void tfunc_Hook_Set1(); // amcdb.tfunc:Hook.Set1
    // void tfunc_Hook_Set2(); // amcdb.tfunc:Hook.Set2

    // Generate the Set function of a hook called with its parent row: FCN takes that row, and the
    // argument the field names, by their types.
    // void tfunc_Hook_Set(); // amcdb.tfunc:Hook.Set

    // Implement _Call function for the hook
    // void tfunc_Hook_Call(); // amcdb.tfunc:Hook.Call
    bool InlaryQ(amc::FHook& hook);

    // -------------------------------------------------------------------
    // cpp/amc/include.cpp -- Manage includes for generated files
    //

    // Write into OUT the include block that opens every .cpp file of NS: the hard-coded
    // include, then the headers of the namespaces the .cpp uses, then the endinclude pragma
    // (abt stops scanning for headers there).  A namespace split into several .cpp files
    // (dmmeta.cppsplit) opens each of them with the same block.
    void PrintCppInclude(amc::FNs &ns, cstring &out);

    // Emit #pragma once for all headers and inline headers, #includes for all cpp files, and include
    // scan guards for all headers.
    void GenInclude();

    // Determine the .cpp and .h dependencies between namespaces from fields.  A struct in ns A that
    // includes a struct from ns B by value gives a header dependency; a Tary of ns B structs gives a
    // cpp dependency.  Dispatch, pnew and some cursors create non-field dependencies.
    void GenUsedNs();

    // Add .h dependencies to NS on PREREQ
    void AddHeaderDep(amc::FNs &ns, amc::FNs &prereq);

    // Add .cpp dependency to NS on PREREQ
    void AddSourceDep(amc::FNs &ns, amc::FNs &prereq);

    // Add .cpp and .h dependencies to NS on PREREQ
    void AddFullDep(amc::FNs &ns, amc::FNs &prereq);

    // Check if the header for NS includes header for OTHER
    bool HdrIncludesQ(amc::FNs &ns, amc::FNs &other);

    // -------------------------------------------------------------------
    // cpp/amc/inlary.cpp -- Inline array
    //

    // Declare the storage of an inlary field: a fixed inlary (min==max) is a bare C
    // array; a variable one is raw element storage plus a count, with the Pool tfuncs
    // on top.  Validate the separator, the char/u8 min floor, min vs max and fnoremove.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Inlary(); // amcdb.tclass:Inlary

    // Generate $name_AllocMem for a variable inlary: hand out the next raw slot, or NULL when the array is full.
    // void tfunc_Inlary_AllocMem(); // amcdb.tfunc:Inlary.AllocMem

    // Generate $name_EmptyQ: true when a variable inlary holds no elements.
    // void tfunc_Inlary_EmptyQ(); // amcdb.tfunc:Inlary.EmptyQ

    // Generate $name_Fill for a fixed inlary: assign the given value to every slot.
    // void tfunc_Inlary_Fill(); // amcdb.tfunc:Inlary.Fill
    // void tfunc_Inlary_Find(); // amcdb.tfunc:Inlary.Find

    // Generate $name_Getary: view the inlary's live elements as an aryptr.
    // void tfunc_Inlary_Getary(); // amcdb.tfunc:Inlary.Getary

    // Generate the Init fragment: a variable inlary starts empty and preallocates its
    // min floor; a fixed inlary with a field default fills every slot with it.
    // void tfunc_Inlary_Init(); // amcdb.tfunc:Inlary.Init
    // void tfunc_Inlary_Eq(); // amcdb.tfunc:Inlary.Eq
    // void tfunc_Inlary_Cmp(); // amcdb.tfunc:Inlary.Cmp

    // Generate $name_Max: return the inlary's capacity, its maximum element count.
    // void tfunc_Inlary_Max(); // amcdb.tfunc:Inlary.Max
    // void tfunc_Inlary_N(); // amcdb.tfunc:Inlary.N

    // Generate $name_RemoveAll for a variable inlary: destroy every element and reset the count to zero.
    // void tfunc_Inlary_RemoveAll(); // amcdb.tfunc:Inlary.RemoveAll

    // Generate $name_RemoveLast for a variable inlary: destroy the last element and shrink the count by one.
    // void tfunc_Inlary_RemoveLast(); // amcdb.tfunc:Inlary.RemoveLast
    // void tfunc_Inlary_RowidFind(); // amcdb.tfunc:Inlary.RowidFind

    // Generate $name_Setary, which replaces the array's contents with a copy of the
    // source.  A variable inlary with min>0 is topped back up to its floor.
    // void tfunc_Inlary_Setary(); // amcdb.tfunc:Inlary.Setary

    // Generate the variable inlary's Uninit fragment, which destroys its elements; skipped in global scope.
    // void tfunc_Inlary_Uninit(); // amcdb.tfunc:Inlary.Uninit
    // void tfunc_Inlary_qFind(); // amcdb.tfunc:Inlary.qFind

    // Generate $name_rowid_Get: recover an element's rowid from its address within the inlary.
    // void tfunc_Inlary_rowid_Get(); // amcdb.tfunc:Inlary.rowid_Get

    // Generate the inlary's cursor: a cursor type and the functions that walk the array's elements in order.
    // void tfunc_Inlary_curs(); // amcdb.tfunc:Inlary.curs

    // Read an inline array from a string.
    // - Fixed array: repeated reads leave old data in the tail, which is not cleared.
    // - char or u8: flush the array, then copy the input; clip a long input silently.
    // - Other type with separator: flush, split the input on the separator and append
    // each element; clip silently.  A variable inlary with min>0 is topped back up to
    // min afterward, so the result depends on the input alone.  Explicit removal
    // (RemoveAll, RemoveLast) still empties the array.
    // - Other type without separator: read one element and append it without flushing;
    // return false when it does not fit.  A fixed array reads element 0.
    // void tfunc_Inlary_ReadStrptrMaybe(); // amcdb.tfunc:Inlary.ReadStrptrMaybe

    // Print the array: char/u8 as-is, anything else separated by SEP; pad_byte is
    // ignored.  With neither, no print function is generated.  Tary and Varlen reuse
    // this function, so it must not assume an Inlary.
    // void tfunc_Inlary_Print(); // amcdb.tfunc:Inlary.Print

    // -------------------------------------------------------------------
    // cpp/amc/io.cpp -- I/O functions
    //

    // Generate <pool>_InputMaybe for a finput field: parse one row and add it to the
    // pool.  The user can take over via ffunc (see tclass-tfunc.md#ffunc).
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Io_InputMaybe(); // amcdb.tfunc:Io.InputMaybe

    // Emit the extern prototype for a user-supplied <pool>_Input when the field
    // declares ffunc:<field>.Input extrn:Y; InputMaybe calls it.
    // void tfunc_Io_Input(); // amcdb.tfunc:Io.Input
    // void tfunc_Io_SaveSsimfile(); // amcdb.tfunc:Io.SaveSsimfile
    // void tclass_Io(); // amcdb.tclass:Io

    // Generate the user function's name for the specified hook: amc::tclass_Io for
    // hook 'step' (legacy), amc::tclass_Io_newfield for hook 'newfield'.
    tempstr StaticHookName(amc::FField &field, strptr suffix);

    // Return the C++ name of the function that namespace NS supplies to hook FIELD for
    // the record keyed SUFFIX: table instance name, key, and the hook's name unless it
    // is 'step'.  E.g. app::cmd_config for hook step of table cmd, app::proto_tcp_call
    // for hook call of table proto.
    tempstr GfuncName(strptr ns, amc::FField &field, strptr suffix);
    tempstr StaticHookPkey(amc::FField &field, strptr suffix);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Io_LoadStatic(); // amcdb.tfunc:Io.LoadStatic

    // -------------------------------------------------------------------
    // cpp/amc/kafka.cpp
    //

    // Generate the kafka wire codec for a ctype with a ckafka record: encoder when DIR
    // is 0, decoder otherwise.  Generated version checks skip fields outside the
    // message's valid version range.
    void KafkaCodec(int dir);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype_KafkaEncode(); // amcdb.tfunc:Ctype.KafkaEncode
    // void tfunc_Ctype_KafkaDecode(); // amcdb.tfunc:Ctype.KafkaDecode

    // -------------------------------------------------------------------
    // cpp/amc/lang_go.cpp
    //

    // Write go/gen/<ns>/<ns>_gen.go for the current namespace: a Go struct and codec
    // per projected ctype, their constants, and each displang dispatch signature.
    // A namespace with nothing to project writes nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_lang_go(); // amcdb.gen:lang_go

    // -------------------------------------------------------------------
    // cpp/amc/lang_java.cpp -- Java class per namespace, with codecs
    //

    // Write java/gen/<ns>.java for the current namespace: one class with a static
    // nested class per projected ctype (a codec implementing gen.Encode when packed),
    // their constants, each displang dispatch signature and the shared byte helpers.
    // The first namespace of the projection also writes java/gen/Encode.java.  A
    // namespace with nothing to project writes nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_lang_java(); // amcdb.gen:lang_java

    // -------------------------------------------------------------------
    // cpp/amc/lang_py.cpp
    //

    // Write py/gen/<ns>_gen.py for the current namespace: a class and codec per
    // projected ctype, their constants, and each displang dispatch signature.  A
    // namespace with nothing to project writes nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_lang_py(); // amcdb.gen:lang_py

    // -------------------------------------------------------------------
    // cpp/amc/lang_rs.cpp
    //

    // Write rs/gen/src/<ns>_gen.rs for the current namespace: a struct, constants,
    // Default, decode and Encode per projected ctype, and each displang dispatch
    // signature.  The first namespace holding such a dispatch is the crate root; a
    // second is refused because a crate has one root.  A namespace with nothing to
    // project writes nothing.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_lang_rs(); // amcdb.gen:lang_rs

    // -------------------------------------------------------------------
    // cpp/amc/lang_ts.cpp
    //

    // add separator if lhs is not empty
    void MaybeSep(cstring &lhs, strptr sep = ", ");

    // Return TRUE when CTYPE is projected into TypeScript with a module entry of its
    // own: a class and codec when it is packed, an interface otherwise.
    bool TsQ(amc::FCtype &ctype);

    // Map FIELD to a JavaScript built-in type: Uint8Array, Array, Map, string, number,
    // boolean, bigint, undefined or object ("object" for unknown types).  GetJsClass
    // builds a class name from the field and jsbltin.
    amc::FJsbltin *GetJsBltin(amc::FField &field, bool json = false);
    algo::tempstr GetJsClass(amc::FField &field, amc::FJsbltin *jsbltin);
    algo::tempstr GetJsClass(amc::FField &field, bool json = false);

    // String constructing specified javascript type from provided value
    tempstr JsDflt(amc::FField &field);

    // String constructing specified javascript type from provided value
    tempstr JsCons(amc::FField &field, algo::strptr val);

    // add import statement for name if not already in place
    void TsImportMaybe(amc::FField &field, strptr name);

    // Return a javscript expression evaluating NAME, of type CTYPE, to a number.
    tempstr JsGetnumExpr(amc::FCtype &ctype, algo::strptr name);
    void JsGenBitfld();

    // Emit the enum of the current field's constants and, when not all names are
    // identifiers (TsNameTableQ), the table of the names C++ prints, by value.  A
    // shared value takes the first constant's name.
    void TsGenEnum();
    void JsGenField();

    // Refuse a packed TypeScript ctype carrying a field with no TypeScript wire form,
    // naming every such field.
    //
    // An inline char array has no byte-copy wire form, so the decoder reads nothing for
    // it and leaves the offset in place, and the next u32 reads the array's bytes.  The
    // frame decodes with wrong values and no error.  TsFixedSlotBytes decides a field's
    // wire form once, so a field it cannot place is a schema error, reported before
    // any code is generated.  amc writes no file once a generation error is recorded.
    //
    // A ctype that declares a Varlen or Opt tail and no length field leaves the decoder
    // no length to find the tail's end, so it is refused as amc.ts_lenfld.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_ts(); // amcdb.gen:check_ts

    // Generate $ctype_Encode: write PARENT's wire form into VIEW at OFFSET, the varlen
    // and Opt tails first (fixing the frame length), then the fixed fields.  Return the
    // frame byte count.
    void TsGenEncode();

    // Emit into OUT the TS statement writing (ENCODE) or reading FIELD's fixed-size
    // wire form at $offset: DataView get/set for scalars, a byte window for a fixed
    // string laid out as its smallstr row says, and a nested $jsclass_Encode/_Decode
    // call for a ctype-valued field.
    void TsSerdeSimpleType(algo_lib::Replscope &R, cstring &out, amc::FField &field, bool encode);

    // Generate $ctype_Decode: read a $ctype from VIEW at OFFSET, the fixed fields at
    // their static offsets, then the varlen tails framed by the length field.
    void TsGenDecode();

    // Generate $ctype_Print: render a decoded value as text, as the C++ Tuple print
    // does: space-separated field:value pairs, or the bare value for one printed field.
    // The body is a template literal assembled raw, because Ins would substitute the
    // literal's ${...}.
    void TsGenPrint();

    // Generate the interface of the current ctype for JSON payloads, where most fields
    // stay strings.
    void TsGenJsonInterface();
    void JsGenCtype();
    void TsGenMsgtype();

    // Generate $ns_MsgPrint: decode a packed message by its msgtype and render it with
    // the ctype's _Print; return null for a type this namespace does not define.
    void TsGenMsgPrint();
    void JsGenNs();

    // Write the TypeScript module of the current namespace when it holds a projected
    // ctype: the prologue, a class per packed ctype with codec and interface, an
    // interface per unpacked one, and the schemas and dispatch signatures.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_lang_ts(); // amcdb.gen:lang_ts

    // -------------------------------------------------------------------
    // cpp/amc/lary.cpp -- Level array with permanent pointers
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Lary(); // amcdb.tclass:Lary
    // void tfunc_Lary_AllocMem(); // amcdb.tfunc:Lary.AllocMem
    // void tfunc_Lary_EmptyQ(); // amcdb.tfunc:Lary.EmptyQ
    // void tfunc_Lary_Find(); // amcdb.tfunc:Lary.Find
    // void tfunc_Lary_Init(); // amcdb.tfunc:Lary.Init
    // void tfunc_Lary_Last(); // amcdb.tfunc:Lary.Last
    // void tfunc_Lary_N(); // amcdb.tfunc:Lary.N
    // void tfunc_Lary_RemoveAll(); // amcdb.tfunc:Lary.RemoveAll
    // void tfunc_Lary_RemoveLast(); // amcdb.tfunc:Lary.RemoveLast
    // void tfunc_Lary_RowidFind(); // amcdb.tfunc:Lary.RowidFind
    // void tfunc_Lary_Uninit(); // amcdb.tfunc:Lary.Uninit
    // void tfunc_Lary_qFind(); // amcdb.tfunc:Lary.qFind
    // void tfunc_Lary_curs(); // amcdb.tfunc:Lary.curs

    // -------------------------------------------------------------------
    // cpp/amc/llist.cpp -- Linked lists
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Llist(); // amcdb.tclass:Llist
    // void tfunc_Llist_Cascdel(); // amcdb.tfunc:Llist.Cascdel
    // void tfunc_Llist_DestructiveFirst(); // amcdb.tfunc:Llist.DestructiveFirst
    // void tfunc_Llist_EmptyQ(); // amcdb.tfunc:Llist.EmptyQ
    // void tfunc_Llist_First(); // amcdb.tfunc:Llist.First
    // void tfunc_Llist_InLlistQ(); // amcdb.tfunc:Llist.InLlistQ
    // void tfunc_Llist_Init(); // amcdb.tfunc:Llist.Init
    // void tfunc_Llist_Last(); // amcdb.tfunc:Llist.Last
    // void tfunc_Llist_N(); // amcdb.tfunc:Llist.N
    // void tfunc_Llist_Next(); // amcdb.tfunc:Llist.Next
    // void tfunc_Llist_Prev(); // amcdb.tfunc:Llist.Prev
    // void tfunc_Llist_Remove(); // amcdb.tfunc:Llist.Remove
    // void tfunc_Llist_RemoveAll(); // amcdb.tfunc:Llist.RemoveAll
    // void tfunc_Llist_RemoveFirst(); // amcdb.tfunc:Llist.RemoveFirst
    // void tfunc_Llist_RotateFirst(); // amcdb.tfunc:Llist.RotateFirst
    // void tfunc_Llist_Insert(); // amcdb.tfunc:Llist.Insert

    // Insert ROW before BEFORE, or at the tail when BEFORE is NULL.  This is the
    // position-addressed primitive of a doubly-linked list, of which head insertion and
    // the listtype's own Insert direction are special cases.  It ranks a row ahead of
    // the list order (an eviction candidate) without a second list.  Emitted only for
    // non-circular doubly-linked listtypes with a tail pointer, which make the splice
    // and the BEFORE = NULL case O(1).
    // void tfunc_Llist_InsertBefore(); // amcdb.tfunc:Llist.InsertBefore
    // void tfunc_Llist_qLast(); // amcdb.tfunc:Llist.qLast
    // void tclass_ZSListMT(); // amcdb.tclass:ZSListMT
    // void tfunc_ZSListMT_DestructiveFirst(); // amcdb.tfunc:ZSListMT.DestructiveFirst
    // void tfunc_ZSListMT_RemoveFirst(); // amcdb.tfunc:ZSListMT.RemoveFirst
    // void tfunc_ZSListMT_InLlistQ(); // amcdb.tfunc:ZSListMT.InLlistQ
    // void tfunc_ZSListMT_Insert(); // amcdb.tfunc:ZSListMT.Insert
    // void tfunc_ZSListMT_Remove(); // amcdb.tfunc:ZSListMT.Remove
    // void tfunc_ZSListMT_Init(); // amcdb.tfunc:ZSListMT.Init

    // Generate cursor for llist
    void Llist_curs(bool needdel);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Llist_curs(); // amcdb.tfunc:Llist.curs
    // void tfunc_Llist_delcurs(); // amcdb.tfunc:Llist.delcurs

    // -------------------------------------------------------------------
    // cpp/amc/lpool.cpp -- Variable-length free pool
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Lpool(); // amcdb.tclass:Lpool
    // void tfunc_Lpool_FreeMem(); // amcdb.tfunc:Lpool.FreeMem

    // Generate the lpool's untyped allocator.  A small size class is served from a
    // per-class block (a freed record first, else the bump tip); a larger size takes a
    // whole level block, from the lowest populated free level at or above the request,
    // splitting upper halves back onto the free lists.  An empty level refills from
    // the base pool at huge-page friendly sizes.
    //
    // Each handout is marked for the memory checker, so a record this pool lent and
    // never got back reads as a leak.  The refill is unmarked where the base pool marks
    // its own handouts, because a block and its carved records may not both be held by
    // the checker (see amc::MemcheckedPoolQ).
    // void tfunc_Lpool_AllocMem(); // amcdb.tfunc:Lpool.AllocMem

    // Generate the lpool's pre-reservation function: allocate NBUF buffers of BUFSIZE
    // bytes, then free them all, which stocks the free store.
    // void tfunc_Lpool_ReserveBuffers(); // amcdb.tfunc:Lpool.ReserveBuffers
    // void tfunc_Lpool_ReallocMem(); // amcdb.tfunc:Lpool.ReallocMem
    // void tfunc_Lpool_Init(); // amcdb.tfunc:Lpool.Init
    // void tfunc_Lpool_N(); // amcdb.tfunc:Lpool.N

    // -------------------------------------------------------------------
    // cpp/amc/main.cpp -- Main driver
    //

    // Whether a value of CTYPE must be destroyed rather than forgotten.  gen_plaindata
    // computes the flag: an owning field, a Cleanup callback, a cascdel dependent, or
    // an index the record must unlink from.
    bool HasDtorQ(amc::FCtype &ctype);

    //
    bool CanCopyQ(amc::FCtype &ctype);

    // Return TRUE if field is a padding field with no semantic significance
    bool PadQ(amc::FField &field);
    bool CanDeleteQ(amc::FCtype &ctype);

    // Return FIELD's Lenfld, or NULL when it is not one.
    amc::FLenfld *GetLenfld(amc::FField &field);

    // Compose the expression deleting child pointer CHILDREF of FIELD in the scope of
    // parent PARENTREF.
    tempstr DeleteExpr(amc::FField &field, strptr parentref, strptr childref);

    // Compose the expression deleting CHILDREF, a row of CTYPE, through the first pool of
    // CTYPE, in the scope of parent PARENTREF; empty when CTYPE has no pool.
    tempstr DeleteCtypeExpr(amc::FCtype &ctype, strptr parentref, strptr childref);
    amc::FField *GetViafld(amc::FXref &xref);
    amc::FField *GetKeyfld(amc::FXref &xref);
    void BeginNsBlock(cstring &out, amc::FNs &ns, strptr tag);
    void EndNsBlock(cstring &out, amc::FNs &ns, strptr tag);
    bool PtrQ(amc::FField &field);

    // make sure CTYPE is forward-declared in NS
    void AddFwdDecl(amc::FNs &ns, amc::FCtype &ctype);
    tempstr Refto(strptr s);
    tempstr ConstRefto(strptr s);
    tempstr Castto(strptr type, strptr expr);
    bool CastsToU64Q(amc::FField& field);

    // True if ctype is instantiated through a memory pool.
    bool HasPoolQ(amc::FCtype &ctype);
    bool HasFinputsQ(amc::FNs &ns);
    tempstr PkeyCppident(algo::Tuple &tuple);
    amc::FField *FirstInst(amc::FCtype &ctype);

    // Return TRUE if FSTEP executes directly from the scheduling Step function; an
    // indirect step is called through a Timehook.
    bool DirectStepQ(amc::FFstep &fstep);
    bool ExternStepQ(amc::FFstep &fstep);

    // True if FSTEP is called from algo_lib's armed mask: its own bit, set by Arm and
    // cleared by Disarm, picks the passes it runs in.
    bool ArmedStepQ(amc::FFstep &fstep);

    // Return the name of the algo_lib field holding the armed bits of FSTEP's band:
    // step_armed for the work band, step_armed_idle for the idle band.
    tempstr ArmedMaskName(amc::FFstep &fstep);

    // Return the name of the algo_lib table that holds the calls of FSTEP's band, by bit.
    tempstr ArmedCallName(amc::FFstep &fstep);

    // add text to c++ body of class
    void InsStruct(algo_lib::Replscope &R, amc::FCtype *ctype, const algo::strptr &text);

    // Insert a variable declaration into the struct body of CTYPE.
    // NOTE: the Init function must initialize the field; the constructor does not.
    void InsVar(algo_lib::Replscope &R, amc::FCtype *ctype, const algo::strptr &type, const algo::strptr &name, const algo::strptr &dflt, const algo::strptr &comment);

    // True if ctype can be read from string
    bool ConstructFromStringQ(amc::FCtype &ctype);
    bool HasRemoveLastQ(amc::FReftype &reftype);
    bool GenThrowQ(amc::FNs &ns);
    amc::FThash *PrimaryIndex(amc::FCtype &ctype);

    // Compute the expression casting FIELD's default to the stored value: the field's
    // cpp_type, or the fcast expression when it has one.
    tempstr Initcast(amc::FField &field);

    // Emit a statement printing FIELD of the record PARENTNAME into the string STRNAME:
    // the field's own Print function when one exists (parent argument collapsed by
    // ParentArgExpr for a global), else the field type's Print.
    void GenPrintStmt(cstring &out, amc::FCtype &parenttype, amc::FField &field, strptr strname, strptr parentname);
    bool FldfuncQ(amc::FField &field);
    bool PoolVarlenQ(amc::FField &field);
    bool BlkpoolQ(amc::FField &field);
    bool FieldStringQ(amc::FField &field);
    bool FieldNumericQ(amc::FField &field);

    // Convert constant string to case label
    // RHS       string to convert (1..8 chars)
    // RETURN    constant string converted to switch case label
    // !!! experimental -  export from amc_enum.cpp to amc_pool.cpp
    tempstr ConstStringToCaseLabel(strptr rhs);

    // Convert variable string to to switch value
    // NAME          variable name
    // LEN           length of string (1..8 chars)
    // RETURN        variable string converted to switch value
    tempstr VarStringToInteger(strptr name, i32 len);

    // The builtin CTYPE stands for, as a bltin id.  A ctype whose single field is a Val
    // stands for what that field holds, so algo.Uint32 stands for u32, through a chain
    // of wrappers.  True when the chain ends at a builtin amc knows by name (the name
    // is the authority, not the amcdb.bltin row), false at a struct.  A chain can close
    // on itself (a ctype whose Val names itself, or a pair), so the descent is capped,
    // and a chain that hits the cap names no builtin.  The callers report that field
    // by field before the size computation reports the cycle;
    // test/amc/bad_size_cycle.ssim covers each shape, so the run stays a diagnostic.
    bool GetBltinId(amc::FCtype& _ctype, amc::BltinId &bltin_id);

    // Why a value of integer builtin CTYPE stands for cannot move in and out of CTYPE,
    // as a sentence naming what is missing; empty when it moves both ways.
    // A field declared with a wrapper ctype stores the wrapper, while range checks,
    // scale factors and parse results are arithmetic on the builtin, so generators
    // convert both ways.  Out of the wrapper is the operator dmmeta.fcast generates;
    // into it is the fieldwise constructor, from a dmmeta.cpptype row asking for one.
    // With only one of the two the generated code names the other anyway, so the
    // answer names the missing one and the generator reports the field instead of
    // emitting C++ that does not compile.
    // The constructor takes one argument of the field's own type, so it converts from
    // the builtin only when the builtin is what the one field holds.  A chain of two
    // wrappers converts from the inner wrapper.  The builtin itself needs no
    // conversion, and is the empty answer.
    tempstr BadBltinCast(amc::FCtype &ctype);

    // Numeric range of CTYPE as u64 bit patterns; CTYPE may wrap the bltin in a chain
    // of single-Val-field ctypes.  The resolved bltin id fixes bounds and signedness,
    // so a signed integer named by a universe lacking its amcdb.bltin row still gets
    // signed range checks.  Types with a range are the fixed-width integers, u8 through
    // i64.  Return false for the rest (bool, char, pad_byte, u128, float, double) and
    // hand back the widest signed bounds, which bound nothing, so each generator that
    // needs a range rejects the field first (gen_check_lenfld, tclass_Dec,
    // tclass_Numstr) and the run exits nonzero.
    bool GetMinMax(amc::FCtype& _ctype, u64 &min, u64 &max, bool &issigned);

    // Query whether FIELD's type is passed by value; see gen_cheapcopy.
    bool CheapCopyQ(amc::FField &field);
    bool HasFcast(amc::FCtype& ctype);

    // Determine if ctype should have a private constructor.  A type may reach itself through a
    // Tary, which holds its elements by pointer (OTLP AnyValue through ArrayValue): the inner
    // visit then answers false and the outer one decides.  A walk that returns to a type with
    // no Tary on its path is a cycle of by-value fields, an error.  FDb.copypriv_tary counts
    // the path's Tary fields, so a walk that enters a by-value cycle through a Tary does not
    // report it.  A walk stops at the first field that makes its type copy-private, so it may
    // end before the field that closes a cycle; gen_compute_size reports every by-value cycle
    // (amc.size_cycle), so this check is the early one, never the only one.
    bool CopyPrivQ(amc::FCtype &ctype);

    // Return the c++ type of FCtype's rowid: u64, or the type of the field marked rowid.
    tempstr EvalRowid(amc::FCtype &ctype);

    // True if CTYPE is a global, with a single instance of type Global.
    bool GlobalQ(amc::FCtype &ctype);

    // Append to OUT the instname of a ctype named NAME (no namespace): the lower_under
    // form of the name, with a leading F dropped (FTarget gives target).  A word
    // boundary is a capital after a lowercase letter or digit, so AbcDef is abc_def and
    // H2Stream is h2_stream, while a run of capitals has none and ABCDef is abcdef.
    // The instname depends on the name alone, so moving a field row changes struct layout
    // and never a generated identifier.
    void strptr_PrintInstname(algo::strptr name, algo::cstring &out);

    // The name CTYPE contributes to a generated identifier (a trace counter, static
    // hook function, hook ctype, ptrary membership field).  It derives from the ctype's
    // own name, so it does not depend on which fields instantiate the ctype or in what
    // order.  The result is stored on the ctype and derived on first read, because
    // gen_trace composes an identifier from an instname and runs sixth, while gen_proc,
    // gen_msgcurs and gen_clonefconst create ctypes much later, and ResetVars asks for
    // the instname of every one.
    strptr Instname(amc::FCtype &ctype);

    // The name of the variable holding a record of CTYPE.  A global ctype is held by
    // the namespace global, named by the instname behind an underscore: _db.  Any other
    // record is held by the field that instantiates it, which the instname names.
    // Build path-like identifiers from this and not the instname alone, because the
    // underscore belongs to the global's name: a trace counter over the malloc pool is
    // _db.trace.alloc__db_malloc, and the metric layer recovers the pool's name by
    // stripping the three leading components.
    tempstr Varname(amc::FCtype &ctype);

    // The name a generated function body uses for a record of CTYPE.  A global ctype
    // has one record, named directly as the namespace global (_db).  Any other record
    // is the function's first argument, named parent in every generated function.  One
    // fixed word is safe where a ctype-derived name is not: lib_sqlite.FRow's body
    // aliases its argument to row, so a parameter also called row would shadow it, and
    // 33 ctypes in the tree would collide the same way.  A single reserved word also
    // lets the Atree child Init and the ctype's own Init write the same parameter by
    // construction.
    tempstr Refname(amc::FCtype &ctype);

    // Returns TRUE if the field is an inline value, except for Varlen and Opt
    bool ValQ(amc::FField &field);
    bool ComputedFieldQ(amc::FField &field);
    tempstr char_ToCppSingleQuote(char c);

    // Return the separator of array FIELD, or 0 (NUL) if there is none.
    char GetSep(amc::FField &field);

    // Evaluate the SSIM attribute described by FIELD in TUPLE.
    tempstr EvalAttr(Tuple &tuple, amc::FField &field);
    i32 WidthMin(amc::FField &field);
    i32 WidthMax(amc::FField &field);
    bool IdentQ(strptr type);

    // Byte size of FIELD's storage: the arg's byte size (Ctype_Nbit) times the inline
    // array multiple.  Before gen_compute_size runs, a non-builtin arg reports 0.  i64
    // because an uncapped csize times a multiple can exceed i32.
    i64 Field_Sizeof(amc::FField &field);

    // Remove naming layers from CTYPE: while it holds a single val field, descend, then
    // return the basic type.  A layer with more than one such field names no single type
    // below it, and the answer is DFLT.  Layers can close on themselves (a Val naming
    // its own ctype, or a pair), so the descent is capped, and a chain that hits the
    // cap answers DFLT too.  Every caller handles DFLT, so a cyclic ctype is left to the
    // schema checks, which name each field and the cycle itself.
    // test/amc/bad_size_cycle.ssim pins both as diagnostics.
    amc::FCtype *StripWrappers(amc::FCtype &ctype, amc::FCtype *dflt);
    bool FixaryQ(amc::FField &field);

    // Return the parent-argument prefix for a call to an accessor of CTYPE (Get, Set,
    // ReadStrptrMaybe, Set<Present>, the pmask bitset accessors).  A global CTYPE has
    // one instance, reached through the namespace global, so its accessors take no
    // parent and the result is empty.  Otherwise it is PARENT, then ", " when COMMA is
    // set (further arguments follow).
    tempstr ParentArgExpr(amc::FCtype &ctype, strptr parent, bool comma);

    // Return the C++ expression accessing the 'value' of FIELD given parent reference
    // PARNAME.  A NULL CTYPE means FIELD.P_CTYPE.  The field may be immediate in CTYPE
    // or in one of its Val fields, and the search must find exactly one match.  A Get
    // function yields its call.  Results are like:
    // parent.subfield.field
    // parent.field
    // field_Get(parent)
    // field_Get(parent.subfield)
    tempstr FieldvalExpr(amc::FCtype *ctype, amc::FField &field, strptr parname, strptr fldname = strptr());

    // True when CTYPE's frame length is known only at runtime: a varlen tail or an Opt
    // field appends bytes past the fixed portion.  Any other ctype occupies its fixed
    // size, so every store of its length writes a value the generator computed.  This
    // is amc's one predicate for "is this frame's length fixed": gen_check_lenfld, the
    // Fmt* constructor, the TS Encode and the dispatch read consult it to decide
    // whether a runtime total needs a guard.
    bool RuntimeFrameLenQ(amc::FCtype &ctype);

    // Largest frame byte count the wire format admits.  A 3GiB frame in an unsigned
    // 32-bit length word fits the word, but the reader reconstructs the total through
    // LengthExpr in i32 and reads a negative length.  So the count a word can hold is
    // not the count the format admits, and every backend must produce frames the other's
    // reader can represent.  The narrower representation is the i32 the C++ reader uses,
    // which is also every buffer size argument in the tree, so the domain is i32 and
    // is stated here alone.  The C++ range guard drops its maximum term once the word
    // covers this bound (LenfldCheckExpr), the message constructor refuses a total past
    // it, and the TypeScript encoder throws at it.
    u64 FrameLenMax();

    // Return the C++ expression computing the total length of CTYPE accessible via NAME.
    tempstr LengthExpr(amc::FCtype &ctype, strptr name);

    // Return the C++ expression computing the total length of CTYPE accessible via
    // NAME, in the i64 domain.  LengthExpr multiplies in the length word's own type, so
    // a corrupt value wraps mod 2^N into a plausible total; here the word is widened to
    // i64 first, so a caller validating an untrusted length word (InsertMaybe) sees the
    // exact total.  The widening is exact only while the arithmetic fits i64: for a word
    // wider than u32 the caller must bound the raw word first (InsertMaybe emits a
    // generation-time bound).
    tempstr LengthExpr64(amc::FCtype &ctype, strptr name);

    // Max value LENFLD's word can store, as FieldMaxStore answers for the field: the arg
    // type's max, clamped to the bits a Bitfld store keeps.  Return false when the arg
    // resolves to no integer type; MAX then holds the widest-signed fallback, and
    // gen_check_lenfld rejects the schema, so expressions built from it are never
    // consumed.
    bool LenfldMaxStore(amc::FLenfld &lenfld, u64 &max);

    // Largest frame byte total LENFLD can store: max word * scale - extra (the reader
    // formula at the word's max).  Exact for a word within u32, which is every range an
    // emitter guards; a wider word stores any total either backend meets (C++ i32, JS
    // 2^53), so the formula, which could wrap u64, saturates.  gen_check_lenfld rejects
    // an extra beyond the range, and the clamp keeps the reject-run expression harmless.
    u64 LenfldMaxLen(amc::FLenfld &lenfld);

    // True if a runtime byte total stored through LENFLD can fall below the smallest
    // total the word represents, so the store numerator (total + extra) goes negative
    // and wraps in the word's type.  A total of 1 through a u8 word with extra:-8 writes
    // 249, and the reader reconstructs 257.  Only a negative extra whose magnitude
    // exceeds the ctype's fixed size can do it, since a store site's smallest total is
    // the fixed size.  gen_check_lenfld rejects the same shape where the total is the
    // fixed size itself.
    bool LenfldLowGuardNeededQ(amc::FLenfld &lenfld);

    // True if a runtime byte total stored through LENFLD needs a guard: an indivisible
    // total truncates (scale != 1), a total beyond the storable range wraps, and a
    // total below the low end wraps (LenfldLowGuardNeededQ).  A scale-1 lenfld whose
    // range covers FrameLenMax and whose fixed size covers its extra stores any total.
    bool LenfldGuardNeededQ(amc::FLenfld &lenfld);

    // Return the C++ boolean expression testing that LENEXPR, a total byte length, is
    // representable in LENFLD.  (LENEXPR + extra) / scale truncates unless scale divides
    // the numerator; a total beyond LenfldMaxLen wraps and frames a shorter message; a
    // total below the low end (LenfldLowGuardNeededQ) wraps and frames a longer one.
    // Emitters of a runtime-length store guard with it when LenfldGuardNeededQ.  Each
    // term appears only where its failure is possible.
    tempstr LenfldCheckExpr(amc::FLenfld &lenfld, strptr lenexpr);

    // Return the C++ expression for the value stored in LENFLD from LENEXPR, a total
    // byte length: (LENEXPR + extra) / scale, the inverse of LengthExpr.
    tempstr LenfldStoreExpr(amc::FLenfld &lenfld, strptr lenexpr);

    // True if FIELD has no direct member to write: its value lives behind an accessor
    // pair (fbigend, a bitfld slice, a fldfunc view), so a store goes through the
    // generated $name_Set.  Codecs that manage side effects themselves (the kafka
    // decoder, whose presence bits depend on the wire's null flag) route on this alone.
    bool NoDirectMemberQ(amc::FField &field);

    // True if CTYPE has the shape a wire enum codec (pb_type enum, thrifttype enum) compiles
    // against: an fconst-carrying i32 'value' field.  The codec substitutes $fldval.value into
    // the i32 varint calls of lib_pb or lib_thrift, whose only overload binds i32&, so another
    // integer type generates code that does not compile.
    bool WireEnumQ(amc::FCtype &ctype);

    // True if a wire decoder's store into FIELD names a function amc generates.  A
    // singular field whose value lives behind an accessor is stored through its Set,
    // and only three shapes have one: an fbigend, a bitfld, and a cppfunc with set:Y.  A
    // substr, a falias and a cppfunc with set:N have a Get and no Set.  A repeated field
    // is always storable, because the decoder appends through Alloc.  Pinned by comptest
    // amc.BadPbufStore.
    bool WireStorableQ(amc::FField &field);

    // True if a store through FIELD's generated Set already marks the field present in
    // every pmask it belongs to.  Only the Val Set updates the pmask, and only for a
    // field with a member of its own: a Bitfld's Set writes a slice of its source word
    // and a fldfunc's Set goes through an accessor, neither of which touches a presence
    // bit.
    bool SetMarksPresentQ(amc::FField &field);

    // True if a wire decoder's store into singular field FIELD must go through the
    // generated Set and not into a member of the parent.  Two shapes need it.  A field
    // with no member of its own (NoDirectMemberQ) offers only its accessor pair.  A
    // field with fcond rows has a Set that moves the parent record between the lists its
    // value selects, and a store into the member would leave that membership behind.
    // A pmask membership also generates a Set, but the decoder marks presence itself
    // through SetPresent (SetPresentForMember writes both, sibling-variant clear
    // included), so such a field decodes into its member and is marked present after.
    // Comptests amc.PbufStore and pbapi.DecodeOneof pin both halves.
    bool StoreViaSetQ(amc::FField &field);

    // True if a store to FIELD must go through $name_Set: it has no direct member
    // (NoDirectMemberQ), or a Set exists for side effects (fcond membership, pmask
    // presence).  Store sites that run after the record is xreffed (assignment, read
    // fallbacks) route on this.  Init is the exception: it writes the raw member of a
    // fresh record before XrefMaybe derives fcond membership and before the presence
    // mask may be touched.
    bool AssignViaSetQ(amc::FField &field);

    // Return the C++ expression assigning VALUE to FIELD given parent reference
    // PARNAME; NEEDS_CAST adds a cast to the target type.
    tempstr AssignExpr(amc::FField &field, strptr parname, strptr value, bool needs_cast, strptr fldname = strptr());

    // Heuristically determine if the type is a string type; when in doubt, no.
    bool StringQ(amc::FCtype &ctype);

    // check if ctype has a string print function
    bool HasStringPrintQ(amc::FCtype &ctype);

    // check if ctype has an argv print function
    bool HasArgvPrintQ(amc::FCtype &ctype);

    // check if ctype has a string read function
    bool HasStringReadQ(amc::FCtype &ctype);
    bool HasReadQ(amc::FCtype &ctype);
    bool HasArgvReadQ(amc::FCtype &ctype);

    // Set IDENT to a sanitized FROM.  With MASK_KEYWORD, a c++ keyword gets a leading
    // '_'; an empty FROM gives "_".  Replace /, -, ., etc. with underscores, + with P,
    // ' with A, " with Q.  E.g. "ab.cd" -> ab_cd, "+-$" -> P__, "int" -> _int, "" -> _.
    void strptr_PrintCppIdent(strptr from, cstring &out, bool mask_keyword);
    tempstr strptr_ToCppIdent(strptr s, bool mask_keyword);

    // Return IDENT with . replaced with ::.
    tempstr NsToCpp(strptr ident);
    tempstr NsTo_(strptr ident);

    // Return TRUE if the type is relational (ctype is in a ssimdb namespace)
    bool RelationalQ(amc::FCtype &ctype);

    // Return the base class of CTYPE (its field of reftype Base), or DFLT if none.
    amc::FCtype *GetBaseType(amc::FCtype &ctype, amc::FCtype *dflt);
    amc::FCtype *UltimateBaseType(amc::FCtype *ctype, amc::FCtype *dflt);

    // Read into TEXT the rows of SSIMFILE that amc side-loads (a gconst's values, a
    // gstatic's or gfunc source's rows, a gsymbol's symbols), and return whether the
    // input holds the table.  SOURCE returns the file the rows came from.  A missing
    // table is reported as amc.load, with COMMENT saying which declaration wanted it.
    //
    // The rows come from where the schema came from.  Under a directory -in_dir they
    // are the table's own file in it.  Under a file -in_dir they are the lines whose
    // type tag is SSIMFILE or the table's ctype, so one file holds a whole universe
    // (an amc test case).  Every other line reads as blank, so a diagnostic's line
    // number counts lines of the file.
    //
    // A table is absent when its file is missing, or when the -in_dir file holds no row
    // of it.  Both fail the read, because zero rows would compile an empty enum,
    // registry or symbol block and exit 0.
    //
    // Stdin reads once, so under -in_dir:- the rows come from the table's file under
    // ./data of the current directory, which may belong to another universe than the
    // schema.  The first read through that fallback prints a notice naming the root and
    // the file.
    bool SideloadRows(strptr ssimfile, strptr comment, algo::cstring &text, algo::cstring &source);

    // Return the ssimfile that holds the rows of CTYPE, because CTYPE owns it or its
    // base does; NULL when CTYPE reaches none.  A ctype with no base and one whose
    // base owns no ssimfile give the same NULL, so the caller, which knows which gconst
    // or gstatic field asked, names it in the diagnostic.
    amc::FSsimfile *SsimfileOf(amc::FCtype& ctype);

    //
    // Append horizontal separator to STR
    //
    void CppSection(algo::cstring &out, strptr label, bool major);
    void CppSectionAll(amc::FNs& ns, strptr label);
    void TopoSortVisit(amc::FNs& ns, amc::FCtype& ctype);

    // True when NS is an executable.
    bool ExeQ(amc::FNs &ns);

    // True when NS is the root of an image: an executable, or a shared object a host
    // process loads.  An image links the closure of NS, so it holds every library's FDb
    // and its Steps() runs all their steps.
    bool ImageQ(amc::FNs &ns);

    // Return the C++ expression for the argument type of CTYPE: T for a cheap-copy
    // type, else T&.  ISCONST marks it const, omitted for a cheap copy.
    tempstr ByvalArgtype(amc::FCtype &ctype, bool isconst = false);
    void Main_CloneFconst_Field(amc::FField &field);

    // HOW IS THIS DIFFERENT FROM INSFIELD?
    void Field_AddChild(amc::FField &parent, const dmmeta::Field &field);
    bool NeedSetQ(amc::FField &field);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Cppstack(); // amcdb.tclass:Cppstack
    // void tclass_Pkey(); // amcdb.tclass:Pkey
    int c_anonfld_N(amc::FCtype &ctype);

    // Go over the `amcdb.gen` table and invoke each global generator, collecting
    // performance data.  amc spends most of its time here.
    void Main_Gen();

    // The commit the running amc was built from, read from the build identity abt stamps
    // (algo::gitinfo_Get); empty for an unversioned build.
    tempstr BuildGitref();

    // The hand-written sources of target amc, each quoted for bash and led by a space: the
    // dev.targsrc rows of amc in DATAROOT, generated files apart.  Empty when the table is
    // unreadable.  The rows name amc's files only, never those of amc_gc or amc_vis.
    tempstr AmcSrcPaths(strptr dataroot);

    // Run git to find whether a file of amc's source in the working tree differs from GITREF,
    // the commit this amc was built from, matches HEAD, and is newer than the running binary.
    // Such a binary writes generated code that the tree no longer means: after a rebase across
    // a commit that changed amc, it drops that commit's change from every file it writes, and
    // the result builds.  A file that differs from HEAD is an uncommitted edit, and passes:
    // amc's code may need the code amc generates from the edited schema before it builds, and
    // its author rebuilds amc next; once a commit records the edit, the test reads it.  A file
    // that differs from GITREF but is older than the binary went into the build, so an amc
    // rebuilt from edits runs, and so does one after a commit, reset or amend that leaves the
    // files alone, or in a sandbox that copies the edited files and build/ with their times.
    // amc's generated files are its own output, so they are left out.  The test passes when it
    // cannot compare: no build commit, no git checkout, a commit git lacks (a shallow clone),
    // or no binary path.
    bool DetectSourceMove(strptr gitref);

    // OUTPUT        Generate files for the namespace(s)
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:amc

    // -------------------------------------------------------------------
    // cpp/amc/malloc.cpp -- Malloc allocator
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Malloc(); // amcdb.tclass:Malloc
    // void tfunc_Malloc_AllocMem(); // amcdb.tfunc:Malloc.AllocMem
    // void tfunc_Malloc_ReallocMem(); // amcdb.tfunc:Malloc.ReallocMem
    // void tfunc_Malloc_FreeMem(); // amcdb.tfunc:Malloc.FreeMem

    // -------------------------------------------------------------------
    // cpp/amc/msgcurs.cpp -- Message scanning cursor
    //

    // Generate a message-scanning cursor for each message header with length
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_msgcurs(); // amcdb.gen:msgcurs

    // -------------------------------------------------------------------
    // cpp/amc/msgschema.cpp
    //

    // Derive gendb.payloadhdr, gendb.msg and gendb.msgfield rows for every message ctype
    // whose ultimate base is a header with typefld and lenfld, and enforce unique
    // msgtype numbers within one payload header.  Packing is not required, because the
    // layout walk inserts the compiler's alignment padding.  A message whose layout
    // cannot be represented is skipped whole, with a verbose log line naming the ctype.
    // Runs after compute_size and before table_write.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_msgschema(); // amcdb.gen:msgschema

    // Return the canonical text of the openacr layout of MSG: its gendb.msg row, then
    // each gendb.msgfield row in ascending key order, each ended by a newline, as the
    // C++ printer prints them.  The layout id is the hash of that text, so every
    // language computes the C++ id.  The call sorts MSG's fields.
    tempstr GetOpenacrText(amc::FMsg &msg);

    // -------------------------------------------------------------------
    // cpp/amc/nsversion.cpp
    //

    // Read the major and minor (the first two dot-separated numbers of the version) of
    // each dmmeta.nsversion row into the row.  A version without two numbers fails the
    // run, since each projection prints them.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_prep_nsversion(); // amcdb.gen:prep_nsversion

    // Emit into the C++ header of the current namespace the constants Nsversion_major
    // and Nsversion_minor, when it has a dmmeta.nsversion row.
    // void gen_ns_nsversion(); // amcdb.gen:ns_nsversion

    // -------------------------------------------------------------------
    // cpp/amc/numstr.cpp -- Small strings
    //

    // Set up the numeric-range substitution variables shared by the numstr tfuncs, and
    // fail the amc run on a spec whose stored strings would not parse back: a pad or
    // base the sign is confused with, a pad that reads as a digit, or a min_len wider
    // than the string, the pad budget, or the room for the sign
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Numstr(); // amcdb.tclass:Numstr

    // Generate $name_Getnum: parse the stored digit string to the numeric type, clearing
    // and_ok on an invalid digit or a value outside the numtype range; empty reads as zero
    // void tfunc_Numstr_Getnum(); // amcdb.tfunc:Numstr.Getnum

    // Generate $name_GetnumDflt: read the stored value through Getnum, returning DFLT
    // when the string does not parse
    // void tfunc_Numstr_GetnumDflt(); // amcdb.tfunc:Numstr.GetnumDflt

    // Generate $name_Geti64: read the stored value as an i64, failing a value above
    // i64max instead of wrapping it negative
    // void tfunc_Numstr_Geti64(); // amcdb.tfunc:Numstr.Geti64

    // Generate $name_SetnumMaybe: format the number into the string through an auxiliary
    // buffer, refusing a value outside the numtype range or digits that do not fit the
    // string, and leaving the stored string unchanged
    // void tfunc_Numstr_SetnumMaybe(); // amcdb.tfunc:Numstr.SetnumMaybe

    // Generate $ns::ForAllStrings: each numstr field appends a block that fills a
    // descriptor (accessor pointers, shape facts) and calls the test function on it
    // void tfunc_Numstr_ForAllStrings(); // amcdb.tfunc:Numstr.ForAllStrings
    // void gen_parsenum(); // amcdb.gen:parsenum

    // -------------------------------------------------------------------
    // cpp/amc/opt.cpp -- Opt reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Opt(); // amcdb.tclass:Opt
    // void tfunc_Opt_Get(); // amcdb.tfunc:Opt.Get
    // void tfunc_Opt_Getary(); // amcdb.tfunc:Opt.Getary

    // Generate the print function for an Opt field: append the optional trailing element
    // to OUT when present.
    // void tfunc_Opt_Print(); // amcdb.tfunc:Opt.Print

    // Generate the read function for an Opt field: parse the optional trailing element
    // from a string into the active varlen buffer and mark the field in the parent's
    // presence mask, when one covers it.  An element whose byte total is off the lenfld
    // scale has no representable length word, so the read returns false and the caller
    // discards the buffer.
    // void tfunc_Opt_ReadStrptrMaybe(); // amcdb.tfunc:Opt.ReadStrptrMaybe

    // -------------------------------------------------------------------
    // cpp/amc/outfile.cpp -- Output functions
    //

    // Number of newline characters in TEXT.
    int CountLines(strptr text);

    // Write the output file to disk and free its memory.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_write(); // amcdb.gen:ns_write

    // Create and return the record of FILENAME, a file that namespace NS writes.  The
    // file opens with NS's license, and gen_ns_write writes it in NS's turn.  Each
    // generator names the namespace it writes, since a file's path need not spell it.
    amc::FOutfile &outfile_Create(amc::FNs &ns, strptr filename);

    // -------------------------------------------------------------------
    // cpp/amc/pbuf.cpp -- Protobuf wire codec
    //

    // Check that every fpbuf field names a known protobuf type: pb_type needs an
    // amcdb.pbtype row binding it to its wire type and lib_pb codec functions.  An
    // unknown pb_type emits an encoder that writes a tag with no payload.
    // The field number is bounded by the wire tag: a number at or above 2^29 aliases
    // another field, 0 is an illegal tag, and 19000..19999 is reserved for protobuf
    // itself.  Duplicate numbers in one ctype emit two identical case labels.
    // The field's shape must fit pb_type, because the codec substitutes the field access
    // into lib_pb calls: a wrong arg, a non-cpbuf arg under message, an arg without the
    // enum shape (WireEnumQ) under enum, or a reftype other than Val, Tary or Bitfld
    // generates code that does not compile, as does a singular field that only a Set amc
    // never generates could store.
    // An fpbuf row on a ctype with no cpbuf row generates nothing, so reject it.
    // cpbuf.syntax must name a dmmeta.pbsyntax row (implicit presence or not); acr -check
    // rejects it too, but amc also reads a schema from -in_dir.  A dmmeta.fpbufalways row must
    // name a singular field outside any oneof.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_pbuf(); // amcdb.gen:check_pbuf

    // Check that the codec can tell an unset field from a set one where the wire cannot.
    // The variants of every oneof share one presence mask.  A oneof is a
    // union: at most one variant may be set, and the encoder must write at most one.
    // With variants a and b and no mask, the encoder guards each field with the proto3
    // default test, so a record with both nonzero writes both field numbers and the peer
    // keeps the last.  Variants on two different masks fail the same way, because the
    // sibling bits a store clears live on the mask it writes.
    // So the mutual exclusion lives in one mask: a store sets the variant's bit and
    // clears every sibling's bit on that mask, and the encoder's presence guard is true
    // for at most one.
    // A singular submessage is a pmask member, a oneof variant, or named by
    // dmmeta.fpbufalways, which declares it always written (UnguardedSubmsgQ).
    // This runs after gen_pmask, which derives the mask's member set (a pmaskfld with no
    // member rows takes every field of the ctype); gen_check_pbuf runs before it, so
    // the presence checks live here.
    // void gen_check_pbufpresence(); // amcdb.gen:check_pbufpresence

    // Generate the protobuf codec of a cpbuf ctype: the encoder (write each fpbuf field
    // to a byte array, in field order, or in reverse field order for a dmmeta.cpbufrev message,
    // as the Collector's pdata writes) when DIR is 0, the decoder (a tag-driven switch reading a
    // memptr) when DIR is 1.
    void PbufCodec(int dir);

    // Generate $Name_PbufJson of a cpbuf ctype: append the record as a proto3 JSON object
    // to OUT, each field under its JSON name (JsonName) in the form its pb_type or its
    // dmmeta.fpbufjson row gives.  A singular field prints when the encoder would write it
    // (GuardExpr), a repeated one as an array when it has an element.  Return false once
    // OUT passes MAX bytes; OUT then holds a partial object.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype_PbufJson(); // amcdb.tfunc:Ctype.PbufJson

    // Generate $Name_PbufTree of a cpbuf ctype: read the protobuf bytes BUF straight into OBJ, a
    // lib_json object, as the nodes a parse of the record's PbufJson text makes, with no record
    // and no text in between.  A field becomes its node in wire order; a singular field the wire
    // repeats takes its last value, as protobuf reads it, a message merging into its object and a
    // list growing, a scalar rewritten in its node in O(1), its default included; a call on an
    // object that already holds nodes finds them by name.  A singular field at its proto3 default,
    // with no presence bit, makes no node when the wire sends it once,
    // as PbufJson prints none.  Strings and bytes are read as views of BUF.  Return false for
    // bytes that do not decode, past lib_pb's decode depth, or past the nodes lib_pb::TreeBegin
    // allowed (lib_pb::TreeRoomQ, checked after each field); OBJ then holds a partial object.
    // void tfunc_Ctype_PbufTree(); // amcdb.tfunc:Ctype.PbufTree

    // Generate $Name_JsonDecode of a cpbuf ctype: read the record from OBJ, a lib_json
    // object of proto3 JSON, by the JSON names and forms PbufJson prints, and store each
    // value as PbufDecode does (EmitStore).  A key no field names is skipped, as is a key
    // holding null; a value of the wrong JSON type, or an enum by name (pbapi keeps no proto
    // enum names), fails the read.  The depth and allocation bounds are PbufDecode's.
    // void tfunc_Ctype_JsonDecode(); // amcdb.tfunc:Ctype.JsonDecode
    // void tfunc_Ctype_PbufEncode(); // amcdb.tfunc:Ctype.PbufEncode
    // void tfunc_Ctype_PbufDecode(); // amcdb.tfunc:Ctype.PbufDecode

    // Emit the by-name encoder of a protobuf namespace: read a tuple of any of its messages,
    // selected by the tuple's head, and encode it.  A tool that takes messages as text (pbapi
    // -encode) then needs no list of the namespace's messages.
    // void tfunc_Ns_PbufEncodeTuple(); // amcdb.tfunc:Ns.PbufEncodeTuple

    // Emit the by-name decoder of a protobuf namespace: decode bytes as the message a name
    // selects and print it as a tuple, the inverse of PbufEncodeTuple.
    // void tfunc_Ns_PbufDecodeTuple(); // amcdb.tfunc:Ns.PbufDecodeTuple

    // Emit the decoder of one value of any protobuf type, by its descriptor.proto number: a
    // length-delimited type into STR, unread; a real into D; any other scalar into I.
    // void tfunc_Ns_PbtypeDecode(); // amcdb.tfunc:Ns.PbtypeDecode

    // Emit the encoder of the JSON value of any protobuf scalar type, by its descriptor.proto
    // number: the type's JSON form reads the value, and its codec writes it.
    // void tfunc_Ns_PbtypeJsonEncode(); // amcdb.tfunc:Ns.PbtypeJsonEncode

    // Emit the printer of a value of any protobuf scalar type as proto3 JSON, by its
    // descriptor.proto number: the type's JSON form prints I or D as the type's C++ type.
    // void tfunc_Ns_PbtypeText(); // amcdb.tfunc:Ns.PbtypeText

    // -------------------------------------------------------------------
    // cpp/amc/pmask.cpp -- Presence masks
    //

    // Prepare each pmask for generation: derive the accessor name, create the backing
    // bitset, populate the members (every suitable field, unless an explicit list was
    // given), validate them, and assign each its bit
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_pmask(); // amcdb.gen:pmask

    // Check that every pmask has no more member fields than its pmask field has bits.
    // Runs after gen_compute_size, since a pmask field of non-builtin type has no csize
    // before it.  A pmask field of unknown size (nbit 0) is reported by tclass_Bitset.
    // void gen_check_pmask(); // amcdb.gen:check_pmask
    // void tclass_Pmask(); // amcdb.tclass:Pmask

    // Create multiple functions, one for each pmask of which this field is a member
    // void tfunc_Pmask_PresentQ(); // amcdb.tfunc:Pmask.PresentQ

    // Emit C++ that sets FIELD's bit on the pmaskfld carrying MEMBER and, for a oneof
    // variant, clears its siblings' bits on that pmaskfld.
    tempstr SetPresentForMember(amc::FField &field, amc::FPmaskfldMember &member, strptr parent);

    // Return the C++ expression testing the present bit of FIELD through the generated
    // <field>_<Funcname>Q accessor of each pmask it belongs to, AND-joined.  PARENT names
    // the parent record (collapsed by ParentArgExpr for a global).  Empty when FIELD has
    // no pmask membership.
    tempstr PresentQExpr(amc::FField &field, strptr parent);

    // Return the C++ expression(s) setting FIELD's present bit in every pmask it
    // belongs to, clearing sibling variants of a oneof.  Empty when FIELD has no pmask
    // membership.
    tempstr SetPresentExpr(amc::FField &field, strptr parent);

    // Create multiple functions, one for each pmask of which this field is a member
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Pmask_SetPresent(); // amcdb.tfunc:Pmask.SetPresent

    // Create multiple functions, one for each pmask of which this field is a member, except
    // a minimal pmask (dmmeta.Pmaskfld.minimal), whose message code never asks a bit number
    // void tfunc_Pmask_GetBit(); // amcdb.tfunc:Pmask.GetBit

    // Create <pmask>_FindBit on a pmask field: the bit of the member a field name names, so
    // a row of data that names a member (serdedb.pqlogical.member) reaches its bit through
    // the generic bit accessors, with no hand-written function per member.
    // void tfunc_Pmask_FindBit(); // amcdb.tfunc:Pmask.FindBit

    // Return the FPmaskfld that filters printing for CTYPE, or NULL.
    amc::FPmaskfld *GetPrintFilter(amc::FCtype &ctype);

    // Find the PMASKFLD_MEMBER record for FIELD and PMASKFLD, or NULL.
    amc::FPmaskfldMember *FindMember(amc::FField &field, amc::FPmaskfld *pmaskfld);

    // -------------------------------------------------------------------
    // cpp/amc/pnew.cpp -- Custom constructors
    //

    // Generate various constructors
    void GenPnew(amc::FNs& ns, amc::FPnew& pnew, amc::FCtype& ctype);

    // -------------------------------------------------------------------
    // cpp/amc/pool.cpp -- Generic pool functions
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Pool(); // amcdb.tclass:Pool
    // void tfunc_Pool_AllocMaybe(); // amcdb.tfunc:Pool.AllocMaybe
    // void tfunc_Pool_Alloc(); // amcdb.tfunc:Pool.Alloc

    // Generate an Alloc function that takes a pointer to extra (varlen) memory to tack
    // onto the record and its number of bytes
    // void tfunc_Pool_AllocExtraMaybe(); // amcdb.tfunc:Pool.AllocExtraMaybe

    // Like AllocExtraMaybe, but die on out-of-memory
    // void tfunc_Pool_AllocExtra(); // amcdb.tfunc:Pool.AllocExtra

    // VarlenMaybe -- array of fixed-size structs tacked onto the end of a struct
    // void tfunc_Pool_AllocVarlenMaybe(); // amcdb.tfunc:Pool.AllocVarlenMaybe

    // Like VarlenMaybe, but die on out-of-memory
    // void tfunc_Pool_AllocVarlen(); // amcdb.tfunc:Pool.AllocVarlen
    // void tfunc_Pool_InsertMaybe(); // amcdb.tfunc:Pool.InsertMaybe
    amc::FField *FindFieldByName(amc::FCtype &ctype, algo::strptr name);

    // Generate $name_UpdateMaybe: find the row by the primary key of VALUE and replace
    // its values, or insert VALUE when no row has the key.  A replace leaves the row in
    // the indexes exactly as an insert of the new values would.  When an index refuses
    // the row under its new values (a hash key or a Ptr that another row holds), the
    // replace restores the old values and indexes, sets algo_lib::_db.errtext as an
    // insert does, counts itself in algo_lib's tot_update_err, and returns NULL.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Pool_UpdateMaybe(); // amcdb.tfunc:Pool.UpdateMaybe
    // void tfunc_Pool_Delete(); // amcdb.tfunc:Pool.Delete

    // Check each lenfld against the store formula len = (fixed size + extra) / scale
    // (LenfldStoreExpr, the inverse of the reader formula): when the numerator is not a
    // multiple of scale, the stored length truncates and the reader reconstructs less
    // than was written.
    // Two predicates select the arms, because a packed TypeScript ctype with a 6-byte
    // fixed portion, a varlen tail and a u32 length at scale 4 never stores 6.
    // STOREFIXED names a ctype whose fixed size is the stored value (pool alloc, the
    // message constructor and field default, the Fmt* constructor of a fixed-only ctype,
    // the TypeScript Encode of a fixed-length ctype) and carries the divisibility arm.
    // STORETOTAL adds the TypeScript Encode of a ctype with a tail and carries the range
    // and low-end arms.  A TypeScript store site is a Val lenfld of a packed ctype in a
    // typescript namespace.
    // Runs after gen_compute_size.  A ctype of unknown size (cextern) has nothing
    // checkable; a ctype with no store site is legal even when indivisible.  Stores of
    // runtime totals guard at runtime.
    // The lenfld type also bounds extra: with a positive extra above max times scale every
    // storable value maps to a negative frame length, so reject it for every ctype.
    // TsLenfldStoreExpr relies on the invariant max*scale >= extra.
    // A store site tightens the bound: (fixed size + extra) / scale must lie in the type's
    // range, since below zero the store wraps and above max every encode throws.
    // void gen_check_lenfld(); // amcdb.gen:check_lenfld

    // Ensure that all instances of CTYPE's record are varlen pools
    void EnsureVarlenPool(amc::FCtype &ctype);

    // True when a pool allocates values of CTYPE, in any namespace
    bool HasAllocInstQ(amc::FCtype &ctype);

    // Find pool used for allocating values of type CTYPE
    amc::FField *FindPool(amc::FCtype &ctype);

    // Find default used for allocating things in namespace NS
    amc::FField *DefaultPool(amc::FNs &ns);

    // -------------------------------------------------------------------
    // cpp/amc/print.cpp -- Print ctype to string
    //

    // Return the single data field of CTYPE whose JSON node stands in for an object
    // wrapper, when CFMT asks for it with printfmt:Raw: the ctype then prints as that
    // field's value, so x.y reads y directly and not as {"y":...}.  Any other printfmt
    // prints an object, so a ctype that gains or loses a field keeps its JSON shape.
    // NULL when the printfmt is not Raw, when CTYPE has zero or several data fields, when
    // its one field produces no node of its own (the presence mask, a Base anchor, a
    // Global anchor), or when the field carries a bit on the ctype's print filter, because
    // it prints only when the bit is set while the inlined node is the return value and
    // must exist on every path.  Membership decides, not the filter's presence: a filter
    // giving the field no bit leaves it printing unconditionally and inlined.
    // The reader ($Name_ReadJsonMaybe) takes the same field, so read and print agree.
    amc::FField *GetJsonInlfld(amc::FCtype &ctype, amc::FCfmt &cfmt);

    // Refuse a Json cfmt CFMT with printfmt:Raw whose ctype CTYPE has no field to inline
    // (INLFLD, from amc::GetJsonInlfld, is NULL): Raw asks for the one field's value in
    // place of an object, so a ctype with no such field has no Raw form.  The print
    // generator calls it, or the read generator when the cfmt does not print.
    void CheckJsonRaw(amc::FCtype &ctype, amc::FCfmt &cfmt, amc::FField *inlfld);

    // True when FIELD is one of the fields a JSON print and a JSON read walk: a data
    // field (c_datafld) of its ctype other than the presence mask.  A fldfunc computes
    // its value, and a bitfield's bits travel in its source word.
    bool JsonWalkQ(amc::FField &field);

    // True when CTYPE has a Json cfmt with print:Y, so amc generates <Ctype>_FmtJson and a
    // JSON print of a field of this type calls it.  A Json cfmt with print:N gives no
    // FmtJson; a field of such a type prints its String form.
    bool JsonPrintQ(amc::FCtype &ctype);

    // Append to PRINT's body the code printing the fixed fields of message CTYPE as an
    // ssim tuple: the type tag, then each field that is not Varlen or Opt.  The code
    // reads the message from a variable named row and appends to a string named str, so
    // the caller declares both.  Return false, appending nothing, if CTYPE has no tuple
    // print format.
    bool GenPrintFixedTuple(amc::FCtype &ctype, amc::FFunc &print);

    // Create the print function for ctype PARENT based on CFMT.  The pair (strfmt,
    // printfmt) selects the body: Extern printfmt hands the body to the user for every
    // strfmt; String takes Tuple, Auto, Bitset, Sep or Raw; Argv and ArgvGnu take any
    // printfmt; Json takes any.  Every other pair (the Tuple strfmt, which has no print
    // path, and CompactSep under String) would leave an empty body, so reject it naming
    // both attributes.  test/amc/bad_cfmt_print.ssim pins the pairs.
    void GenPrint(amc::FCtype &parent, amc::FCfmt &cfmt);

    // -------------------------------------------------------------------
    // cpp/amc/proj.cpp
    //

    // Collect the projection: every ctype of each nslang row's namespace and of each
    // ctypelang row, closed over the ctypes they are made of, each marked with the row's
    // language.  The TypeScript emitter gets a record per projected ctype, and one per
    // namespace with anything to write, to assemble its module in.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_prep_proj(); // amcdb.gen:prep_proj

    // Return TRUE when CTYPE is projected into LANG.
    bool ProjCtypeQ(amc::FCtype &ctype, amc::FLang &lang);

    // Return TRUE when a displang row projects the messages of DISPATCH into LANG.
    bool ProjDispatchQ(amc::FDispatch &dispatch, amc::FLang &lang);

    // Return TRUE when namespace NS has anything to write in LANG: a projected ctype or
    // a dispatch a displang row projects.
    bool ProjNsQ(amc::FNs &ns, amc::FLang &lang);

    // Return TRUE when CTYPE is projected with a codec: a packed ctype is a wire form a
    // language encodes and decodes; any other projected ctype is a type alone.
    bool ProjCodecQ(amc::FCtype &ctype);

    // Return TRUE when unpacked CTYPE has a memory layout a projected language states: it
    // is plain data, every member is a scalar or a nested ctype that starts at its own
    // defaults, and sizing placed every member.  Its size and member offsets are then the
    // ones C++ is held to, so a foreign program can share a segment with a C++ one.
    bool ProjLayoutQ(amc::FCtype &ctype);

    // Return TRUE when the members of projected CTYPE start at their schema defaults: it
    // has a codec or a layout.  Other projected ctypes start members at their language's
    // zero.
    bool ProjDfltQ(amc::FCtype &ctype);

    // Return TRUE when a type-only projection declares FIELD as a string: a key into
    // another table, a pattern over one, an inline string or char array, or a value of a
    // string ctype.
    bool ProjStringQ(amc::FField &field);

    // Return TRUE when FIELD is a growable array of scalars, floats, strings or projected
    // ctypes, the list a JSON payload carries.  A language with no unpacked array form
    // refuses it (ProjCheckType).
    bool ProjArrayQ(amc::FField &field);

    // Return TRUE when namespace NS has anything to write in any language.
    bool ProjNsAnyQ(amc::FNs &ns);

    // Return TRUE when member FIELD is declared in a projected language as the projected
    // ctype of its arg: any non-builtin arg, except a string that a type-only projection
    // declares as the language's own string.
    bool ProjNestedQ(amc::FField &field);

    // Return TRUE when FIELD is a member of its ctype in a projected language.  A Base is
    // an injection point whose fields appear individually, a bitfield is an accessor over
    // its source word, a computed field (cppfunc, substr, alias) has no bytes, and a
    // message's type and length words are derived: the encoder writes them, and a decoded
    // value carrying them would restate what the caller had to know to decode.
    bool ProjMemberQ(amc::FField &field);

    // Return TRUE when FIELD's bytes are the frame's tail and not a fixed slot: a Varlen
    // or an Opt field.
    bool ProjTailQ(amc::FField &field);

    // Return TRUE when FIELD is an rpascal inline string: characters, a spare byte,
    // and the count in the byte after them.
    bool ProjRpascalQ(amc::FField &field);

    // Return the byte FIELD's rightpad inline string is padded with, read from its C++
    // expression: a decimal number or a one-character quoted char.  Return -1 when
    // FIELD is not a rightpad string or the expression is neither.
    int ProjPadByte(amc::FField &field);

    // Return TRUE when FIELD is a rightpad inline string a projected language
    // models: exactly its characters, padded on the right with a known byte.
    bool ProjRightpadQ(amc::FField &field);

    // Return TRUE when CTYPE has a tail: a Varlen or an Opt field.
    bool ProjAnyTailQ(amc::FCtype &ctype);

    // Return TRUE when builtin ARG is a scalar with a fixed wire form every projected
    // language reads: an integer of 8 to 64 bits, a char, or a bool.
    bool ProjScalarQ(amc::FCtype &arg);

    // Return TRUE when builtin ARG is a floating point number, which a type-only
    // projection declares as its language's float.
    bool ProjFloatQ(amc::FCtype &arg);

    // Return the bytes FIELD occupies in the fixed region of its ctype's wire form, or -1
    // when it has no wire form.  This one place decides a field's wire form, so an
    // encoder, a decoder and every language place a field at the same offset.  A Base, a
    // bitfield, a computed field and a tail occupy no fixed slot.  A Val field occupies
    // its ctype's size only while that ctype has no tail, since a nested tail would run
    // into the next slot.  An inline array occupies its elements only when fixed, as C++
    // lays out a bare element array.  An inline string occupies its characters, a spare
    // byte and its count when rpascal, and its characters alone when rightpad; these are
    // the string forms a projected language models.
    int ProjSlotBytes(amc::FField &field);

    // Return the default of FIELD as a projected language states it: a product of decimal
    // integers folded to its value, a negative default of an unsigned scalar folded to
    // the value its bits hold when FOLD is set, any other default as written.  The scalar
    // is the one ProjScalarArg names, so a nested member that wraps one scalar states its
    // default in that scalar's terms.
    //
    // An algo.SeqType, a u64, defaults to -1.  C++ converts that to the largest u64, while
    // Go refuses -1 for a uint64 and Python's struct refuses it for Q, so Go, Python and
    // Rust take the folded literal.  TypeScript writes an algo.SeqType through a signed
    // word, where -1 is the value it holds, so it passes FOLD false.
    tempstr ProjDflt(amc::FField &field, bool fold = true);

    // Return TRUE when TEXT is a default every projected language can state as a literal:
    // a decimal or hex integer, a decimal fraction, a product of decimal integers, true,
    // false, or a one-character quoted char.
    bool ProjLiteralQ(algo::strptr text);

    // Return TRUE when FIELD's default is its type's zero value, where every projected
    // language starts a member.
    bool ProjZeroDfltQ(amc::FField &field);

    // Return the ctype in which the value of FIELD is stated: its own type, or the one
    // field of that type when it wraps a single scalar.  A bitfield's value is read as
    // this ctype, and a nested member's default is stated in it.
    amc::FCtype &ProjScalarArg(amc::FField &field);

    // Return TRUE when FIELD is a nested member with a default of its own, which a
    // projection states on the one scalar its ctype wraps, as C++ does.
    bool ProjNestedDfltQ(amc::FField &field);

    // Return the member of nested member FIELD's ctype on which FIELD's default is
    // stated.  FIELD satisfies ProjNestedDfltQ and passed gen_check_proj, so its ctype
    // wraps one scalar.
    amc::FField &ProjNestedDfltField(amc::FField &field);

    // Return TRUE when a ctype of namespace NS projected into LANG has a member typed by
    // a ctype of namespace DEP, so NS's code in LANG imports DEP's.  A tail is the frame's
    // remaining bytes in every language whatever its arg, so a message whose only DEP-typed
    // member is a tail does not import DEP.
    bool ProjNsDepQ(amc::FNs &ns, amc::FNs &dep, amc::FLang &lang);

    // Return TRUE when CTYPE is projected into a language whose codec this file's wire
    // form describes: every language but TypeScript, whose codec admits more field forms
    // and is checked by gen_check_ts.
    bool ProjWireLangQ(amc::FCtype &ctype);

    // Check every projected ctype once, whatever languages it is projected into, and
    // every displang row, and fail the run when one does not hold.  A packed ctype needs
    // a byte-exact wire form in the languages this file describes, an unpacked one a type
    // in every language, and a projected dispatch may speak only projected messages.
    //
    // Each language emitter trusts that every field these checks admit has a form in its
    // language, so one that walked a packed ctype with a pointer member would crash.  The
    // run records, after the last check, whether any refused the schema, and every emitter
    // then writes nothing, as ns_write does after an error.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_proj(); // amcdb.gen:check_proj

    // -------------------------------------------------------------------
    // cpp/amc/protocol.cpp -- Protocol functions
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Ns(); // amcdb.tclass:Ns
    // void tfunc_Ns_StaticCheck(); // amcdb.tfunc:Ns.StaticCheck

    // -------------------------------------------------------------------
    // cpp/amc/ptr.cpp -- Ptr reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Ptr(); // amcdb.tclass:Ptr
    // void tfunc_Ptr_Init(); // amcdb.tfunc:Ptr.Init
    // void tfunc_Ptr_InsertMaybe(); // amcdb.tfunc:Ptr.InsertMaybe
    // void tfunc_Ptr_Remove(); // amcdb.tfunc:Ptr.Remove
    // void tfunc_Ptr_Cascdel(); // amcdb.tfunc:Ptr.Cascdel

    // -------------------------------------------------------------------
    // cpp/amc/ptrary.cpp -- Ptrary reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Ptrary(); // amcdb.tclass:Ptrary

    // Generate $name_Cascdel: delete the last row of the array until it is empty
    // void tfunc_Ptrary_Cascdel(); // amcdb.tfunc:Ptrary.Cascdel
    // void tfunc_Ptrary_EmptyQ(); // amcdb.tfunc:Ptrary.EmptyQ
    // void tfunc_Ptrary_Find(); // amcdb.tfunc:Ptrary.Find
    // void tfunc_Ptrary_InAryQ(); // amcdb.tfunc:Ptrary.InAryQ
    // void tfunc_Ptrary_qFind(); // amcdb.tfunc:Ptrary.qFind
    // void tfunc_Ptrary_qLast(); // amcdb.tfunc:Ptrary.qLast
    // void tfunc_Ptrary_Getary(); // amcdb.tfunc:Ptrary.Getary
    // void tfunc_Ptrary_Init(); // amcdb.tfunc:Ptrary.Init
    // void tfunc_Ptrary_Insert(); // amcdb.tfunc:Ptrary.Insert
    // void tfunc_Ptrary_InsertMaybe(); // amcdb.tfunc:Ptrary.InsertMaybe

    // Generate $name_ScanInsertMaybe of a non-unique Ptrary: a linear scan finds a row
    // already present; an absent row is appended through $name_Insert, which fires any
    // OnXref hook
    // void tfunc_Ptrary_ScanInsertMaybe(); // amcdb.tfunc:Ptrary.ScanInsertMaybe
    // void tfunc_Ptrary_N(); // amcdb.tfunc:Ptrary.N

    // Generate $name_Remove: unlink the row (an O(1) swap with the last element for a
    // heaplike array, a backward scan and shift for a unique one, a compacting sweep of
    // every occurrence otherwise), firing any OnUnref hook
    // void tfunc_Ptrary_Remove(); // amcdb.tfunc:Ptrary.Remove
    // void tfunc_Ptrary_RemoveFirst(); // amcdb.tfunc:Ptrary.RemoveFirst
    // void tfunc_Ptrary_First(); // amcdb.tfunc:Ptrary.First
    // void tfunc_Ptrary_RemoveLast(); // amcdb.tfunc:Ptrary.RemoveLast
    // void tfunc_Ptrary_Last(); // amcdb.tfunc:Ptrary.Last
    // void tfunc_Ptrary_RemoveAll(); // amcdb.tfunc:Ptrary.RemoveAll
    // void tfunc_Ptrary_Reserve(); // amcdb.tfunc:Ptrary.Reserve
    // void tfunc_Ptrary_Uninit(); // amcdb.tfunc:Ptrary.Uninit

    // Generate the Ptrary cursor: the struct plus Reset/ValidQ/Next/Access.  A ONCE
    // cursor detaches the captured run's membership at Reset (the array empties and each
    // element's membership flag clears), so a walk that exits early leaves no row claiming
    // membership.  The run stays in the parent's buffer, which the cursor aliases, so
    // inserting into the array during the walk is forbidden: it would overwrite the
    // unread tail.
    void Ptrary_curs(bool once);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ptrary_curs(); // amcdb.tfunc:Ptrary.curs
    // void tfunc_Ptrary_oncecurs(); // amcdb.tfunc:Ptrary.oncecurs

    // -------------------------------------------------------------------
    // cpp/amc/query.cpp -- Query mode
    //
    void Main_Querymode();

    // True if amc was invoked in query-only mode
    bool QueryModeQ();

    // -------------------------------------------------------------------
    // cpp/amc/read.cpp -- Read ctype from string, tuple or JSON
    //

    // Dispatach on field name, and read appropriate field
    //     (user-implemented function, prototype is in amc-generated header)
    // void tfunc_Ctype_ReadFieldMaybe(); // amcdb.tfunc:Ctype.ReadFieldMaybe

    // True when CTYPE has a Json cfmt with read:Y, so amc generates $Name_ReadJsonMaybe for it
    // (or the user writes it, for printfmt:Extern).
    bool JsonReadQ(amc::FCtype &ctype);
    void GenRead(amc::FCtype &ctype, amc::FCfmt &cfmt);

    // -------------------------------------------------------------------
    // cpp/amc/regx.cpp -- Small strings
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_RegxSql(); // amcdb.tclass:RegxSql
    // void tfunc_RegxSql_ReadStrptrMaybe(); // amcdb.tfunc:RegxSql.ReadStrptrMaybe
    // void tfunc_RegxSql_Print(); // amcdb.tfunc:RegxSql.Print
    // void tfunc_RegxSql_Init(); // amcdb.tfunc:RegxSql.Init
    // void tclass_Regx(); // amcdb.tclass:Regx
    // void tfunc_Regx_ReadStrptrMaybe(); // amcdb.tfunc:Regx.ReadStrptrMaybe
    // void tfunc_Regx_Print(); // amcdb.tfunc:Regx.Print
    // void tfunc_Regx_Init(); // amcdb.tfunc:Regx.Init

    // -------------------------------------------------------------------
    // cpp/amc/regxstyle.cpp -- Regx style translators, written as C++ and as TypeScript
    //

    // Write the regx style translators into algo_lib, which defines the RegxStyle enum,
    // and into ts/gen/algo_lib_regx.ts.  Each amcdb.regxstyle row needs a value of that
    // enum, which the C++ switch names.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_regxstyle(); // amcdb.gen:ns_regxstyle

    // -------------------------------------------------------------------
    // cpp/amc/sbrk.cpp -- Sbrk allocator
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Sbrk(); // amcdb.tclass:Sbrk

    // Emit the base allocator: it serves a block of a granule or more by mapping it,
    // preferring huge pages while the process is under its huge-page ceiling.
    //
    // The ceiling and the kernel's refusal are different answers.  If a process with a 4GB
    // ceiling asks for one 12GB block, that block is served on ordinary pages, and if
    // that also retired the huge route, every later two-megabyte pool block would map on
    // 4K pages too, because of one request the ceiling merely declined.
    //
    // So retire the route only when the huge route was taken and the kernel refused it
    // (no pages left in the pool, a cgroup allowance spent, or the verifying mlock
    // failing).  Those answers hold for the life of the process; a block too big to count
    // against the ceiling does not say so.
    // void tfunc_Sbrk_AllocMem(); // amcdb.tfunc:Sbrk.AllocMem
    // void tfunc_Sbrk_FreeMem(); // amcdb.tfunc:Sbrk.FreeMem

    // Emit $name_HugeQ: whether an address lies in a block the huge route mapped.
    // A huge-route block is MAP_HUGETLB and mlocked, and Linux 5.18 and later zaps its pages
    // on MADV_DONTNEED; the next write then takes a fresh page from a node pool that the deployment
    // sized to the procs' sum, and SIGBUSes when the pool is empty.  So algo_lib::ReleasePages
    // asks this before it advises a range.  The answer comes from the range AllocMem
    // recorded for the block itself, so a block past the huge-page ceiling, which takes
    // ordinary pages, reads false.
    // void tfunc_Sbrk_HugeQ(); // amcdb.tfunc:Sbrk.HugeQ
    // void tfunc_Sbrk_Init(); // amcdb.tfunc:Sbrk.Init

    // -------------------------------------------------------------------
    // cpp/amc/signature.cpp -- Signature calculation for protocols
    //

    // Compute all ctype dependencies recursively (the transitive, reflexive closure over
    // fields), to detect a change in a deep bottom type that alters the binary footprint
    // of the top type
    void SignatureVisit(amc::FCtype &ctype);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_prep_signature(); // amcdb.gen:prep_signature

    // compute the order-independent superposition of two signatures, so H(A,B) ==
    // H(B,A): sum byte-wise without carry; exception if the lengths differ
    void CombineSignaturesUnordered(algo::Signature &dst, algo::Signature src);

    // -------------------------------------------------------------------
    // cpp/amc/size.cpp -- Compute struct sizes
    //

    // Query whether CTYPE fields should be packed (field alignment=1)
    bool PackQ(amc::FCtype &ctype);

    // Determine which ctypes are cheap copy, passed to a function by value and not by
    // const reference.  A ctype is cheap copy when copying it is a memcpy (plaindata) and
    // small enough that the copy costs no more than a reference.  Both halves are
    // computed from the ctype's contents, so nothing asserts the property by hand.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_cheapcopy(); // amcdb.gen:cheapcopy

    // Place CTYPE's link block (the members that fields of other ctypes added, amc::InsVar) among its
    // own members: each link member goes before the first own member whose alignment is at most its
    // own, so 8-byte links lead and a 4-byte piece (a hash value, a heap index) lands where the own
    // members drop to 4 bytes or less.  The own members keep the order of their field rows, which
    // amc -fixpad sorts by alignment, so the struct packs with padding only at its end.
    void MergeLinkBody(amc::FCtype &ctype);

    // Bit width of a ctype's storage: builtins carry an explicit csize, other types a
    // computed totsize_byte.  Return 0 when the size is unknown in this run: neither value
    // is set, or the computation failed (size_unknown), when totsize_byte holds only a
    // partial sum and is not a width.  The result is i64 because the size cap
    // (NarrowSize) and the uncapped csize.size permit byte sizes whose bit count exceeds
    // i32, and a wrapped width would misfire every >0-gated width check.
    i64 Ctype_Nbit(amc::FCtype &ctype);

    // Recursively compute the sizes of all ctypes by scanning the generated struct of each,
    // and generate a per-namespace SizeCheck function asserting that amc's sizes equal
    // gcc's.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_compute_size(); // amcdb.gen:compute_size

    // Generate the symbol for the size of CTYPE.  SizeEnums exist only for occasional
    // ctypes, to avoid circular dependencies in headers.
    tempstr SizeEnum(amc::FCtype &ctype);

    // Generate compile-time constants for the sizes of certain ctypes accessed from
    // namespace NS, without including their headers.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_size_enums(); // amcdb.gen:ns_size_enums

    // With amc -fixpad: print the field rows of each in-memory ctype whose rows can move (FixpadQ)
    // in the order that packs its struct (FixpadCtype), for acr -merge -write.  Main_Gen ends the run
    // after this step, so amc writes no source.
    // void gen_fixpad(); // amcdb.gen:fixpad

    // -------------------------------------------------------------------
    // cpp/amc/smallstr.cpp -- Small strings
    //

    // The strtype pad character of SMALLSTR: a quoted pad ("'x'") carries the character
    // between the quotes; any other spelling is the NUL byte.  The pad is substituted into
    // the generated code as written, so it is a C++ character literal whose escapes name
    // the bytes the compiler sees: "'\0'" is NUL and "'\x30'" is the digit zero, not the
    // backslash.  Reading the second character verbatim judges an escaped pad against the
    // backslash, and scanning the whole spelling judges it against its escape digits, so
    // a NUL pad would be refused for the '0' that spells it.
    char PadChar(amc::FSmallstr &smallstr);
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Smallstr(); // amcdb.tclass:Smallstr
    // void tfunc_Smallstr_Init(); // amcdb.tfunc:Smallstr.Init
    // void tfunc_Smallstr_Getary(); // amcdb.tfunc:Smallstr.Getary
    // void tfunc_Smallstr_Add(); // amcdb.tfunc:Smallstr.Add
    // void tfunc_Smallstr_AddStrptr(); // amcdb.tfunc:Smallstr.AddStrptr
    // void tfunc_Smallstr_ReadStrptrMaybe(); // amcdb.tfunc:Smallstr.ReadStrptrMaybe
    // void tfunc_Smallstr_Print(); // amcdb.tfunc:Smallstr.Print

    // compute length
    // void tfunc_Smallstr_N(); // amcdb.tfunc:Smallstr.N

    // Max # of elements (constant)
    // void tfunc_Smallstr_Max(); // amcdb.tfunc:Smallstr.Max

    // Set the value as strptr.  A padded string's value may contain the pad character (a
    // space-padded field can hold "abc def"); its length comes from stripping the pad
    // from the appropriate end.
    // void tfunc_Smallstr_SetStrptr(); // amcdb.tfunc:Smallstr.SetStrptr

    // Assignment operator from strptr, generated only if the containing struct has one
    // field
    // void tfunc_Smallstr_AssignStrptr(); // amcdb.tfunc:Smallstr.AssignStrptr

    // Construct from strptr, generated only if the containing struct has one field
    // void tfunc_Smallstr_CtorStrptr(); // amcdb.tfunc:Smallstr.CtorStrptr

    // -------------------------------------------------------------------
    // cpp/amc/sort.cpp -- Comparison & Sorting routines
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Sort(); // amcdb.tclass:Sort
    // void tfunc_Sort_Swap(); // amcdb.tfunc:Sort.Swap
    // void tfunc_Sort_Rotleft(); // amcdb.tfunc:Sort.Rotleft
    // void tfunc_Sort_Lt(); // amcdb.tfunc:Sort.Lt
    // void tfunc_Sort_SortedQ(); // amcdb.tfunc:Sort.SortedQ
    // void tfunc_Sort_IntInsertionSort(); // amcdb.tfunc:Sort.IntInsertionSort
    // void tfunc_Sort_IntHeapSort(); // amcdb.tfunc:Sort.IntHeapSort
    // void tfunc_Sort_IntQuickSort(); // amcdb.tfunc:Sort.IntQuickSort
    // void tfunc_Sort_InsertionSort(); // amcdb.tfunc:Sort.InsertionSort
    // void tfunc_Sort_HeapSort(); // amcdb.tfunc:Sort.HeapSort
    // void tfunc_Sort_QuickSort(); // amcdb.tfunc:Sort.QuickSort

    // -------------------------------------------------------------------
    // cpp/amc/step.cpp -- Step functions
    //

    // Validate the fstep against the contract at the top of this file and add the step's
    // state fields (next/delay for InlineRecur, the time hook for TimeHook steps).  Report
    // each schema shape the Step tfuncs cannot serve as a generation error and continue,
    // so one pass names every defect; the error count withholds all output.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Step(); // amcdb.tclass:Step
    // void tfunc_Step_Step(); // amcdb.tfunc:Step.Step
    // void tfunc_Step_Init(); // amcdb.tfunc:Step.Init

    // Generate $name_Call: invoke $name_Step on the steptype's schedule: delay-gated for
    // InlineRecur, expiration-driven off the first row's sort field for the Once
    // steptypes, every pass for Inline, bare for the hook- and caller-driven steptypes.
    // An InlineRecur call pins next_loop to clock plus the delay while its condition holds,
    // so a zero delay spins the process at a full core.
    // void tfunc_Step_Call(); // amcdb.tfunc:Step.Call
    // void tfunc_Step_FirstChanged(); // amcdb.tfunc:Step.FirstChanged

    // Generate $name_Arm for an Armed step: set its bit in the armed mask of its band, so
    // the walk calls it every pass from the next one, and keep the loop from sleeping in
    // this pass.
    // void tfunc_Step_Arm(); // amcdb.tfunc:Step.Arm

    // Generate $name_Disarm for an Armed step: clear its bit, so the walk stops calling it,
    // including later in a walk under way.
    // void tfunc_Step_Disarm(); // amcdb.tfunc:Step.Disarm
    // void tfunc_Step_SetDelay(); // amcdb.tfunc:Step.SetDelay

    // Give every Armed step its bit in algo_lib's armed mask of its band.  A library is
    // compiled once and linked into executables with different libraries, so its bit
    // cannot depend on the executable.  Every library step gets a bit of its own across the
    // tree at the top of the mask, and each executable numbers its own steps from the
    // bottom, where no library bit collides.  An alias step takes the bit of the list it
    // overrides.
    // void gen_prep_armbit(); // amcdb.gen:prep_armbit

    // -------------------------------------------------------------------
    // cpp/amc/struct.cpp -- C++ struct output
    //

    // True if the field can be passed via constructor
    bool PassFieldViaArgQ(amc::FField &field, amc::FCtype &ctype);

    // Emit struct definition for CTYPE into NS's header
    void GenStruct(amc::FNs& ns, amc::FCtype& ctype);

    // -------------------------------------------------------------------
    // cpp/amc/substr.cpp -- Substr fields
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Substr(); // amcdb.tclass:Substr
    // void tfunc_Substr_Get(); // amcdb.tfunc:Substr.Get
    // void tfunc_Substr_Get2(); // amcdb.tfunc:Substr.Get2

    // -------------------------------------------------------------------
    // cpp/amc/tableid.cpp -- Per-namespace enum of tables
    //
    bool HasFinputQ(amc::FCtype &ctype);
    void GenTableId(amc::FNs &ns);

    // Create the TableId type: an enum of the tables in the in-memory database.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_tableenum(); // amcdb.gen:tableenum
    void GenFieldId(amc::FNs &ns);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_fieldid(); // amcdb.gen:fieldid

    // -------------------------------------------------------------------
    // cpp/amc/tary.cpp -- Tary (vector) reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Tary(); // amcdb.tclass:Tary
    // void tfunc_Tary_Addary(); // amcdb.tfunc:Tary.Addary
    // void tfunc_Tary_Alloc(); // amcdb.tfunc:Tary.Alloc
    // void tfunc_Tary_AllocAt(); // amcdb.tfunc:Tary.AllocAt
    // void tfunc_Tary_AllocN(); // amcdb.tfunc:Tary.AllocN
    // void tfunc_Tary_AllocNAt(); // amcdb.tfunc:Tary.AllocNAt
    // void tfunc_Tary_AllocNVal(); // amcdb.tfunc:Tary.AllocNVal
    // void tfunc_Tary_EmptyQ(); // amcdb.tfunc:Tary.EmptyQ
    // void tfunc_Tary_Find(); // amcdb.tfunc:Tary.Find
    // void tfunc_Tary_Getary(); // amcdb.tfunc:Tary.Getary
    // void tfunc_Tary_Init(); // amcdb.tfunc:Tary.Init
    // void tfunc_Tary_Last(); // amcdb.tfunc:Tary.Last
    // void tfunc_Tary_Max(); // amcdb.tfunc:Tary.Max
    // void tfunc_Tary_N(); // amcdb.tfunc:Tary.N
    // void tfunc_Tary_Remove(); // amcdb.tfunc:Tary.Remove
    // void tfunc_Tary_RemoveAll(); // amcdb.tfunc:Tary.RemoveAll
    // void tfunc_Tary_RemoveLast(); // amcdb.tfunc:Tary.RemoveLast
    // void tfunc_Tary_AbsReserve(); // amcdb.tfunc:Tary.AbsReserve
    // void tfunc_Tary_Reserve(); // amcdb.tfunc:Tary.Reserve
    // void tfunc_Tary_RowidFind(); // amcdb.tfunc:Tary.RowidFind
    // void tfunc_Tary_Setary(); // amcdb.tfunc:Tary.Setary
    // void tfunc_Tary_Setary2(); // amcdb.tfunc:Tary.Setary2
    // void tfunc_Tary_Uninit(); // amcdb.tfunc:Tary.Uninit
    // void tfunc_Tary_qFind(); // amcdb.tfunc:Tary.qFind
    // void tfunc_Tary_qLast(); // amcdb.tfunc:Tary.qLast
    // void tfunc_Tary_rowid_Get(); // amcdb.tfunc:Tary.rowid_Get
    // void tfunc_Tary_Eq(); // amcdb.tfunc:Tary.Eq
    // void tfunc_Tary_Cmp(); // amcdb.tfunc:Tary.Cmp
    // void tfunc_Tary_curs(); // amcdb.tfunc:Tary.curs

    // Read/Accumulate a Tary from a string.
    // - char and u8: flush the array, then copy the input.
    // - Other type with separator: flush, split the input on the separator and append each
    // element; return false if one cannot be read, keeping the values read so far.
    // - Other type without separator: read one element and append it without flushing;
    // when it cannot be read the array is unchanged.
    // void tfunc_Tary_ReadStrptrMaybe(); // amcdb.tfunc:Tary.ReadStrptrMaybe
    // void tfunc_Tary_Print(); // amcdb.tfunc:Tary.Print

    // Assignment operator from aryptr, generated only if the containing struct has one
    // field
    // void tfunc_Tary_AssignAryptr(); // amcdb.tfunc:Tary.AssignAryptr

    // Construct from aryptr, generated only if the containing struct has one field
    // void tfunc_Tary_CtorAryptr(); // amcdb.tfunc:Tary.CtorAryptr
    // void tfunc_Tary_Insary(); // amcdb.tfunc:Tary.Insary
    // void tfunc_Tary_GetAlloc(); // amcdb.tfunc:Tary.GetAlloc
    // void tfunc_Tary_BeginAlloc(); // amcdb.tfunc:Tary.BeginAlloc
    // void tfunc_Tary_GetAllocAppend(); // amcdb.tfunc:Tary.GetAllocAppend
    // void tfunc_Tary_BeginAllocAppend(); // amcdb.tfunc:Tary.BeginAllocAppend
    // void tfunc_Tary_RemRegion(); // amcdb.tfunc:Tary.RemRegion

    // -------------------------------------------------------------------
    // cpp/amc/tclass.cpp -- Driver for tfuncs
    //
    void ResetVars(amc::Genctx &ctx);

    // Call the tclass, tfunc and cursor generators for this template.  _db.genctx gives
    // the context: genctx.p_field (NULL for tclass, cursor and Ctype; set for individual
    // fields), genctx.p_ctype and genctx.p_tfunc (never NULL).  The tclass function runs
    // first, then each tfunc's function.  A tfunc may be a cursor generator (its tcurs
    // row, or its name when the row is absent from the input set), which gets a forward
    // declaration with $fcurs (cursor key) and $curstype (cursor type) set.
    void GenTclass(amc::FTclass &tclass);

    // A cursor generator's amcdb.tcurs row is part of its input set, so a universe that
    // reaches the generator without it is incomplete: report a generation error naming the
    // tfunc and field.  Generation continues, since the cursor name derives from the tfunc
    // name, and the error count withholds all output.  Called by the generators that
    // consume $curstype (Ptrary, Llist) before they emit anything.
    void RequireTcurs();

    // Get the pointer to the field's memory pool: its basepool row, else the namespace's
    // custom pool (the nsx table).
    amc::FField *GetBasepool(amc::FField &field);

    // TRUE when FIELD is a pool that marks each block it hands out, so a memory checker
    // accounts for the blocks one at a time and not for the pool's whole address space.
    //
    // Only a pool that carves may mark, and each block may be marked by exactly one pool.
    // An Lpool refilling from another Lpool would mark the 2MB block it lends while the
    // inner pool marks the records cut from it, so the checker holds two overlapping blocks
    // and memcheck aborts the leak search.  So a pool whose base pool appears here unmarks
    // the block it receives before carving it.
    //
    // Malloc and Sbrk are absent for opposite reasons.  Every malloc block is a heap chunk
    // the checker already holds and cannot forget, so a pool carving from malloc marks
    // nothing: a record at the block's first byte would share the chunk's address, and
    // freeing it would read as a mismatched free.  Sbrk hands out mappings the checker
    // never accounted for, so a pool on sbrk marks its records freely.
    bool MemcheckedPoolQ(amc::FField &field);

    // Call the tfunc generators for every field in this ctype.  Each field triggers zero or
    // more tclass generators (template classes, unrelated to the C++ notions) by its type
    // and records, and each tclass generates zero or more tfuncs.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_ns_tclass_field(); // amcdb.gen:ns_tclass_field

    // Call the tfunc generators without field context (Ctype generators).  Run after the
    // field-specific generators, since ctype sizes are computed by then.
    // void gen_ns_tclass_ctype(); // amcdb.gen:ns_tclass_ctype
    // void gen_ns_tclass_ns(); // amcdb.gen:ns_tclass_ns

    // -------------------------------------------------------------------
    // cpp/amc/thash.cpp -- Hash tables
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Thash(); // amcdb.tclass:Thash
    // void tfunc_Thash_Find(); // amcdb.tfunc:Thash.Find
    // void tfunc_Thash_FindX(); // amcdb.tfunc:Thash.FindX
    // void tfunc_Thash_Reserve(); // amcdb.tfunc:Thash.Reserve
    // void tfunc_Thash_AbsReserve(); // amcdb.tfunc:Thash.AbsReserve
    // void tfunc_Thash_GetOrCreate(); // amcdb.tfunc:Thash.GetOrCreate
    // void tfunc_Thash_N(); // amcdb.tfunc:Thash.N
    // void tfunc_Thash_EmptyQ(); // amcdb.tfunc:Thash.EmptyQ
    // void tfunc_Thash_InsertMaybe(); // amcdb.tfunc:Thash.InsertMaybe
    // void tfunc_Thash_Cascdel(); // amcdb.tfunc:Thash.Cascdel
    // void tfunc_Thash_Remove(); // amcdb.tfunc:Thash.Remove
    // void tfunc_Thash_FindRemove(); // amcdb.tfunc:Thash.FindRemove
    // void tfunc_Thash_Init(); // amcdb.tfunc:Thash.Init
    // void tfunc_Thash_Uninit(); // amcdb.tfunc:Thash.Uninit
    // void tfunc_Thash_curs(); // amcdb.tfunc:Thash.curs

    // -------------------------------------------------------------------
    // cpp/amc/thrift.cpp -- Thrift compact protocol codec
    //

    // Check the Thrift rows before any codec is generated.  An fthrift field needs a cthrift
    // row on its ctype, since no codec is generated without one.  Its id is a Thrift i16 that
    // the compact protocol reads as 1..32767.  Its shape must fit its Thrift type
    // (CheckThriftField).  The thrifttype itself is a strict reference that amc resolves as it
    // reads the row.
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_check_thrift(); // amcdb.gen:check_thrift

    // Generate $Name_ThriftEncode of a cthrift ctype: append PARENT to BUF as a Thrift struct
    // in the compact protocol, each fthrift field in ctype order (EmitEncodeField), then a stop
    // byte.
    // void tfunc_Ctype_ThriftEncode(); // amcdb.tfunc:Ctype.ThriftEncode

    // Generate $Name_ThriftDecode of a cthrift ctype: read PARENT from BUF, a Thrift struct in
    // the compact protocol, up to and including its stop byte, and advance BUF past it.  Each
    // field merges into PARENT (EmitDecodeField): a singular field takes the value read, a
    // list appends.  An unknown field id is skipped.  Return false for bytes that end before
    // the stop byte, a malformed header or value, or a decode past the nesting or allocation
    // bound of algo_lib::WireDecodeBegin.
    // void tfunc_Ctype_ThriftDecode(); // amcdb.tfunc:Ctype.ThriftDecode

    // -------------------------------------------------------------------
    // cpp/amc/tpool.cpp -- Tpool refetype (fixed-length freelist)
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Tpool(); // amcdb.tclass:Tpool
    // void tfunc_Tpool_ReserveMem(); // amcdb.tfunc:Tpool.ReserveMem
    // void tfunc_Tpool_Reserve(); // amcdb.tfunc:Tpool.Reserve
    // void tfunc_Tpool_AllocMem(); // amcdb.tfunc:Tpool.AllocMem
    // void tfunc_Tpool_FreeMem(); // amcdb.tfunc:Tpool.FreeMem
    // void tfunc_Tpool_Init(); // amcdb.tfunc:Tpool.Init

    // -------------------------------------------------------------------
    // cpp/amc/trace.cpp -- Generate trace code
    //

    // Return TRUE when DISPATCH counts its messages: it names a disptrace row and its
    // namespace has the global record whose trace holds the counts.  gen_trace declares the
    // fields and the dispatch code increments them, and both ask this, so no increment names
    // an undeclared field.  A dispatch with no message type of its own still counts the
    // unknown ones.
    bool DispTraceQ(amc::FDispatch &dispatch);
    //     (user-implemented function, prototype is in amc-generated header)
    // void gen_trace(); // amcdb.gen:trace

    // -------------------------------------------------------------------
    // cpp/amc/trie.cpp
    //

    // Declare the fields a Trie adds to its parent and the leaf and node structs, set the
    // substitutions every Trie tfunc uses, and check the dmmeta.trie row.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Trie(); // amcdb.tclass:Trie

    // Generate the initializer, which leaves the trie empty with no node allocated.
    // void tfunc_Trie_Init(); // amcdb.tfunc:Trie.Init

    // Generate the destructor, which frees every node of a trie on a record.
    // void tfunc_Trie_Uninit(); // amcdb.tfunc:Trie.Uninit

    // Generate N, which returns the number of values the trie holds.
    // void tfunc_Trie_N(); // amcdb.tfunc:Trie.N

    // Generate Bytes, the memory the trie holds: each leaf's header and value slots and
    // each interior node, from the resident counts the parent keeps.
    // void tfunc_Trie_Bytes(); // amcdb.tfunc:Trie.Bytes

    // Generate EmptyQ, which returns true when the trie holds no value.
    // void tfunc_Trie_EmptyQ(); // amcdb.tfunc:Trie.EmptyQ

    // Generate FindLeaf, which returns the leaf covering key K or NULL and caches it.  The
    // walk descends one level per nbit bits of K from the root, which covers keys below
    // 2^(nbit*(height+1)).
    // void tfunc_Trie_FindLeaf(); // amcdb.tfunc:Trie.FindLeaf

    // Generate Find, which returns the value at a key, or NULL when its slot is empty.
    // void tfunc_Trie_Find(); // amcdb.tfunc:Trie.Find

    // Generate Alloc, which returns the value at a key, constructing it in an empty slot.
    // A key beyond the root raises the root a level at a time, and a missing node or leaf
    // on the way down is allocated and linked in.
    // void tfunc_Trie_Alloc(); // amcdb.tfunc:Trie.Alloc

    // Generate FreeNode, which destroys every value under NODE at LEVEL and frees NODE with
    // its subtree.  Recursion depth is the trie's height, at most 64/nbit rounded up.
    // void tfunc_Trie_FreeNode(); // amcdb.tfunc:Trie.FreeNode

    // Generate RemoveAll, which destroys every value and frees every node.
    // void tfunc_Trie_RemoveAll(); // amcdb.tfunc:Trie.RemoveAll

    // Generate RemoveRange, which destroys the values at keys LO..HI-1, and its recursive
    // helper RemoveNode.  A leaf or subtree the range covers whole is freed at once without
    // visiting its slots.  An interior node left with no child is freed on the way back up;
    // it holds no count, so the test scans its children, and only for a node whose child
    // was just freed.
    // void tfunc_Trie_RemoveRange(); // amcdb.tfunc:Trie.RemoveRange

    // Generate Remove, which destroys the value at one key through RemoveNode.  The range
    // it passes ends one past the key, and at the largest key that end wraps to 0;
    // RemoveNode compares the range's last key (HI-1), which is the key again, so the
    // largest key is removed like any other.
    // void tfunc_Trie_Remove(); // amcdb.tfunc:Trie.Remove

    // Generate NextLeaf, which returns the first leaf at or past a key under a node,
    // descending only into children that exist, so an absent subtree costs one skipped
    // pointer.  The parent argument tells two tries of one name apart.
    // void tfunc_Trie_NextLeaf(); // amcdb.tfunc:Trie.NextLeaf

    // Generate PrevLeaf, the mirror of NextLeaf: the last leaf at or below a key.
    // void tfunc_Trie_PrevLeaf(); // amcdb.tfunc:Trie.PrevLeaf

    // Generate NextKey, which finds the lowest key at or above FROM that holds a value.  The
    // first leaf comes through FindLeaf, so a forward walk through dense keys stays on the
    // cached leaf, and a leaf finds its next occupied slot a 64-bit word at a time.
    // void tfunc_Trie_NextKey(); // amcdb.tfunc:Trie.NextKey

    // Generate PrevKey, the mirror of NextKey: the highest key at or below FROM that holds a
    // value.
    // void tfunc_Trie_PrevKey(); // amcdb.tfunc:Trie.PrevKey

    // Generate the cursor, which visits the values in key order, a leaf at a time through
    // NextLeaf.
    // void tfunc_Trie_curs(); // amcdb.tfunc:Trie.curs

    // -------------------------------------------------------------------
    // cpp/amc/upptr.cpp -- Upptr reftype
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Upptr(); // amcdb.tclass:Upptr
    // void tfunc_Upptr_Init(); // amcdb.tfunc:Upptr.Init

    // -------------------------------------------------------------------
    // cpp/amc/val.cpp -- Val reftype
    //

    // Emit the member variable for a Val field, with the field default retargeted from
    // *this to the instance expression; a fldfunc-computed field emits none.  Reject a
    // non-extern finput on a Val field and the fbigend+fldfunc combination.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Val(); // amcdb.tclass:Val
    // void tfunc_Val_Get(); // amcdb.tfunc:Val.Get
    // void tfunc_Val_Set(); // amcdb.tfunc:Val.Set
    // void tfunc_Val_Init(); // amcdb.tfunc:Val.Init
    // void tfunc_Val_RowidFind(); // amcdb.tfunc:Val.RowidFind
    // void tfunc_Val_N(); // amcdb.tfunc:Val.N

    // -------------------------------------------------------------------
    // cpp/amc/varlen.cpp -- Varlen reftype
    //
    amc::FField *LengthField(amc::FCtype &ctype);
    tempstr LengthType(amc::FCtype &ctype);
    tempstr VarlenEndName(amc::FField &field);
    tempstr VarlenEndExpr(strptr parname, amc::FField &field);
    tempstr VarlenEndAssign(strptr parname, amc::FField &field, strptr value);
    tempstr VarlenEndIncr(strptr parname, amc::FField &field, strptr incr);

    // C++ expression, true when every varlen end offset of a message of CTYPE lies inside
    // the message: each end is at or past the one before, and none is past the varlen area,
    // which is LENEXPR bytes less the fixed portion.  The message is reached through
    // PARNAME.  "true" for a ctype whose varlen fields need no end offsets, so a caller can
    // conjoin it unconditionally.
    //
    // The ends come off the wire, and every accessor of a later varlen field subtracts one
    // from another or from the length in unsigned arithmetic.  A message from a client of
    // another layout puts payload bytes where the ends sit, the subtraction wraps to
    // gigabytes, and the first read walks off the buffer.  So validate the ends at the cast
    // and the dispatch, before any accessor reads them, as the length is.
    tempstr VarlenBoundExpr(amc::FCtype &ctype, strptr parname, strptr lenexpr);

    // Set up the varlen field: declare its end-offset variable when a later varlen field
    // needs one, set the length expressions, ensure the parent pool can hold trailing data,
    // and fail the run when a non-varlen field follows.  gen_check_varlen rejects an
    // element type with a destructor.
    //     (user-implemented function, prototype is in amc-generated header)
    // void tclass_Varlen(); // amcdb.tclass:Varlen
    // void tfunc_Varlen_Addr(); // amcdb.tfunc:Varlen.Addr
    // void tfunc_Varlen_Getary(); // amcdb.tfunc:Varlen.Getary
    // void tfunc_Varlen_N(); // amcdb.tfunc:Varlen.N

    // Generate $name_ReadStrptrMaybe, appending one element parsed from the string to the
    // varlen buffer under construction: char/u8 bytes are copied raw, a typefld element
    // parses through the message dispatcher, and any other element parses in place.  A
    // nested varlen element collects its tail in a fresh buffer, stores its length through
    // its own lenfld, and splices in at the field's end offset.
    // void tfunc_Varlen_ReadStrptrMaybe(); // amcdb.tfunc:Varlen.ReadStrptrMaybe
    // void tfunc_Varlen_curs(); // amcdb.tfunc:Varlen.curs
    // void tfunc_Varlen_Print(); // amcdb.tfunc:Varlen.Print
    // void tfunc_Varlen_Init(); // amcdb.tfunc:Varlen.Init
}
