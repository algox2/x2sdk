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
// Target: lib_prefix (lib) -- Manage prefixes: segments that name their parents, refs, and the context a chain yields
// Exceptions: yes
// Header: include/lib_prefix.h
//

#include "include/gen/lib_prefix_gen.h"
#include "include/gen/lib_prefix_gen.inl.h"
#include "include/lib_json.h"

namespace lib_prefix { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_prefix/lib_prefix.cpp
    //

    // Make the repo DIR and its segment, ref and index folders when they are
    // missing, and make DIR the repo the other functions read and write.  The
    // parent table and the names of the previous repo are dropped, so they are
    // read again from DIR on first use.  A folder that cannot be made ends the run.
    void Init(strptr dir);

    // Return the id of nil, the empty chain: forty zero digits.  No segment file
    // holds it, so an id prefix never matches it, and no segment stores it as its
    // parent.
    strptr GetNilId();

    // True when ID is the id of nil, the empty chain.
    bool NilQ(strptr id);

    // Return the path of the file of segment ID in the repo.  The first byte of
    // the id, two hex digits, names a folder, as in git's object store, so no
    // folder holds more than a 256th of the segments.
    tempstr GetSegmentPath(strptr id);

    // Return the time llt stored segment ID: the mtime of its file, to the
    // nanosecond the file system keeps, or 0 when the file is missing.  A
    // segment is written once and never rewritten, so the time stays fixed, and a
    // parent is written before its child, so a child's time is never less.  A
    // segment built in memory has no file, and its time is now.
    algo::UnTime GetSegmentTime(strptr id);

    // True when NAME is a valid ref name: path components separated by /, each
    // non-empty, starting with no dot, and holding no ^ or ~, which a revision
    // reads as a parent step, no .., which separates the ends of a range, and no
    // +, which joins the operands of an expression, and no %, which ends a
    // shortened component of a ref pattern.  A leading @ names a file in
    // an expression, so a ref name starts with no @.  The name nil is the empty
    // chain of an expression, so no ref takes it.  So cc/<session> names a ref in
    // folder cc.
    bool RefNameQ(strptr name);

    // End the run with a message naming NAME when NAME is not a valid ref name,
    // as RefNameQ checks it.  Every action that writes a ref checks its name
    // before it writes any file.
    void CheckRefName(strptr name);

    // Return the path of the file of ref NAME.  The ref HEAD lives in
    // FDb.head_path, a file of the worktree's own, so HEAD is the empty path when
    // head_path is empty; every other ref lives in the repo's ref folder.  An
    // invalid name ends the run.
    tempstr GetRefPath(strptr name);

    // Return the name of the ref that HEAD is attached to: the NAME of a HEAD file
    // that holds "ref: NAME", where NAME is a valid ref name other than HEAD.  A
    // detached HEAD, which holds a segment id, a missing HEAD file and a worktree
    // with no HEAD give an empty string.
    tempstr GetHeadTarget();

    // Return the segment id that ref NAME holds, or an empty string when the repo
    // has no such ref.  A HEAD attached to a ref holds what that ref holds.
    tempstr ReadRef(strptr name);

    // Make ref NAME hold segment ID, replacing the ref's whole file, and making
    // the folders its name holds.  A HEAD attached to a ref moves that ref, and
    // stays attached.  Return false when the file was not written, or when NAME
    // is HEAD and the worktree has no HEAD file.  A ref that holds the id of nil
    // is an unborn branch: a turn on it starts a new chain.  Each ref is its own
    // file, so two runs that move two refs share no file; two runs that move one
    // ref race, and the last write wins, as two unlocked git pushes would.
    bool WriteRefMaybe(strptr name, strptr id);

    // Write the worktree's HEAD file: attach HEAD to ref REF, so the file holds
    // "ref: REF", when REF is non-empty; else detach it at segment ID.  Return
    // false when the worktree has no HEAD or the file was not written.  An
    // invalid REF, or REF HEAD, ends the run before any file is written.
    bool WriteHeadMaybe(strptr ref, strptr id);

    // Return the short form of segment id ID: its shortest prefix of at least 8
    // characters that no other segment's id starts with, followed by %, as git
    // abbreviates a commit, so the short form names the segment in an
    // expression.  The short form of nil is nil.  The first id of a segment
    // folder reads that folder and sorts its ids, O(n log n); later ids of the
    // folder are one lookup.
    tempstr GetShortId(strptr id);

    // True when PATTERN names ref NAME: both have one count of path components,
    // and each component of PATTERN equals NAME's, or ends in % and the text
    // before the % starts NAME's.  So cc/b996af8c% names
    // cc/b996af8c-3c63-406e-aaa5-126c7a96d19a.
    bool RefPatternQ(strptr pattern, strptr name);

    // Return the name of the ref that revision base BASE names: BASE itself when
    // a ref of that name exists, HEAD among them, or the one ref that a BASE
    // holding % matches, as RefPatternQ reads it.  Any other BASE gives an empty
    // string.  A pattern that more than one ref matches ends the run with a
    // message naming the refs.  A pattern lists every ref, O(refs).
    tempstr FindRefName(strptr base);

    // Return the first path component of ref NAME that has the form of a UUID,
    // the session id of a ref such as cc/<session>, or an empty string.
    tempstr GetRefSession(strptr name);

    // Return the short form of ref NAME: NAME with each path component cut to
    // its shortest prefix of at least 8 characters that no other name in its
    // folder starts with, followed by %, when that is shorter.  Since each cut
    // is unique in its folder, RefPatternQ matches the short form with NAME
    // alone, so it names the ref in an expression:
    // agent/5422d8e8-<rest>/a7d1265db94e7f843 shows as agent/5422d8e8%/a7d1265d%.
    // The first call after a write sorts the components of every ref,
    // O(n log n); later calls are a lookup per component.
    tempstr GetShortRef(strptr name);

    // Parse segment ID into PARSER: the segment a read action built in memory, or
    // else the segment's file.  Nil reads as a segment with no parent and no
    // messages.  A file that is missing or does not parse ends the run.
    void ReadSegment(strptr id, lib_json::FParser &parser);

    // Return the parent of the parsed segment SEGMENT: the first id its parents
    // list holds, or an empty string for a segment with none.  A segment that an
    // older llt wrote with several parents reads as the segment of its first
    // parent; the further parents are ignored.
    tempstr GetParent(lib_json::FNode *segment);

    // Return the parent of segment ID, empty for a segment with none, as the
    // parent index gives it, so a walk up a chain reads no segment's file.  A
    // segment the index lacks is read, and its line is appended to the index, so
    // a repo with no index builds one as walks reach its segments.  A segment
    // built in memory gives the parent it was built with.  A segment and an index
    // line that disagree are resolved by the segment: llt -reindex writes the
    // index again.
    tempstr GetParentId(strptr id);

    // Write the indexes again from the segments: one line per segment of the
    // repo in index/parent, and one line per snapshot segment in index/snapshot,
    // each read from its file, replacing each whole file at once, and fill the
    // parent table from the same lines.  This is the remedy for an index that
    // disagrees with the segments.  An append that another process makes while a
    // file is replaced may be lost; the next lookup of its segment appends it
    // again.  Return false when a file was not written.
    bool Reindex();

    // Return the segment id that revision REV names.  The base, up to the first ^
    // or ~, is nil, the empty chain, whose id GetNilId gives; or a ref name, a
    // full segment id or a unique id prefix, where a ref of that name wins.  A
    // base with a % is a pattern, as -list prints a short name: the one ref
    // RefPatternQ matches, so cc/b996af8c% names a session's ref, else the one
    // segment whose id starts with the digits before a lone trailing %.  The
    // full id of nil names nil too.  Each suffix then steps back: ^ or ^1 to the parent, ^0 to the
    // segment itself, ~N N times to the parent (~ alone is ~1), so demo~3 is the
    // segment three turns before demo.  ^N with N above 1 names no segment, since
    // a segment has at most one parent, and a count above 4294967295 is refused.  A
    // step to a parent that does not exist ends the run.
    tempstr ResolveRev(strptr rev);

    // Append to CHAIN the chain of segment ID: ID, its parent, and so on up to
    // the root.  An empty ID or nil appends nothing.  The walk takes each parent from the
    // parent index and keeps no stack.
    void AppendChain(strptr id, algo::StringAry &chain);

    // Append to ID, oldest first, the segments that RANGE names.  A revision
    // alone names its one segment, and nil none.  Nil as either end is the empty
    // chain, so A..nil names none and nil..B is ..B.  A..B names the segments of B's chain that
    // are not on A's: the turns after A when A is an ancestor of B, the turns of B
    // after the fork point when the two forked, none when B is an ancestor of A.
    // ..B names B's whole chain, from its root.  Two chains that share a segment share every segment from it to the root, so
    // the walk compares the chains from the root end.  An empty B ends the run.
    void ResolveRange(strptr range, algo::StringAry &id);

    // Append to OUT the fields of OBJECT, a request body or a root segment, that a
    // root carries: system, then tools, each preceded by a comma.  So the text is
    // the body of a root, and splices into a request after any field.  An object
    // with neither appends nothing.
    void AppendRootField(lib_json::FNode *object, cstring &out);

    // Append to OUT the body of a turn: the field model, which names MODEL, the
    // model that replied, then the field messages, which lists the json text of
    // each message of MESSAGE; each field preceded by a comma.
    void AppendTurnField(strptr model, algo::StringAry &message, cstring &out);

    // Append to OUT, each message followed by a comma, the context of segment
    // PARENT: the messages of each segment of its chain, from the root on, so a
    // parent's context is a prefix of its child's, and the prompt cache keeps
    // hitting.  ROOT receives the id of the root of the chain, and ROOT_FIELD its
    // system and tools fields as AppendRootField writes them; both stay empty
    // when PARENT is.  The walk collects the chain newest first, then appends from
    // the root on, so a chain of any length costs no stack.
    void AppendContext(strptr parent, cstring &root, cstring &root_field, cstring &out);

    // Bring the request body BODY, in place, to the canonical form that the store
    // hashes and keeps: the most general form the Messages API accepts.  Every
    // content value takes its list form, as NormalizeContent gives it: the
    // system prompt, the content of each message, and the content of each
    // tool_result block.  Each tool loses its cache_control field.  Claude Code
    // sends one message as a string on one call and as a list on the next, and
    // moves the cache markers from call to call.  Either change would make the
    // next call fork.  Every other byte of the request keeps its order, so a
    // thinking block keeps the text its signature covers.
    void NormalizeRequest(lib_json::FNode *body);

    // Return the prefix key of a context whose key is KEY and that gains the
    // message whose json text is MESSAGE: the SHA1 of the two texts, in hex.  The
    // key of a context starts as the id of its root and gains each message in
    // turn, so two contexts share a key when they share a root and every message.
    tempstr GetNextKey(strptr key, strptr message);

    // Return the id of the segment whose context has prefix key KEY, or an empty
    // string when the prefix index has no such entry.
    tempstr ReadPrefix(strptr key);

    // Write a segment of type TYPE whose parent is PARENT, none when empty, and
    // whose fields are BODY, and set ID to its id, the SHA1 of its file's text.
    // BODY is the json text of the fields after the parents, each preceded by a
    // comma, as AppendRootField and AppendTurnField write them.  The type and the
    // parent lead the file, so they are part of the id.  A segment file that
    // exists already holds this text, so it is left as it is.  Return false when
    // the file was not written.
    bool WriteSegmentMaybe(lib_prefix::Segtype type, strptr parent, strptr body, cstring &id);

    // Write a segment of type snapshot whose parent is PARENT, the segment that
    // ends the conversation at a prompt, and which names COMMIT, a git commit of
    // the worktree at that prompt, and DIR, the top of that worktree; set ID to
    // its id.  Then append the line `<parent> <id>` to index/snapshot, which
    // finds the snapshot of a conversation's segment.  The snapshot holds no
    // messages, so its context is its parent's.  Return false when the segment
    // was not written.
    bool WriteSnapshotMaybe(strptr parent, strptr commit, strptr dir, cstring &id);

    // Put a segment of type text that holds TEXT as one user message, whose
    // content is one text block, and set ID to its id: to its file with STORE, in
    // memory without.  The segment has no parent, so one text always gets one id.
    // Return false when the file was not written.
    bool PutTextMaybe(strptr text, bool store, cstring &id);

    // Put the copy of segment SOURCE onto segment PARENT, as git cherry-pick
    // copies a commit, and set ID to its id: to its file with STORE, in memory
    // without.  The copy has SOURCE's type and every field of SOURCE after its
    // parents, with PARENT as its parent and the field from, which holds SOURCE's
    // id, first.  So the context of the copy is PARENT's context, then SOURCE's
    // messages, and one pick always gets one id.  A SOURCE with no messages to
    // pick, a root or a snapshot, ends the run.  Return false when the file
    // was not written.
    bool PickMaybe(strptr parent, strptr source, bool store, cstring &id);

    // Return the one segment that expression EXPR names, or an empty string when
    // EXPR is empty.  An expression is operands joined by +, read left to right:
    // A+B is a copy of B's messages whose parent is A, as PickMaybe makes it, so
    // A+B+C is (A+B)+C.  An operand is a revision, which names one segment or
    // nil, the empty chain; nil is the identity of +, so nil+B is a copy of B with
    // no parent and A+nil is A; a range A..B or ..B, whose segments, oldest first, are each picked onto the
    // result in turn, as git rebase --onto copies them; or @FILE, a segment of
    // type text that holds the file's text, whatever its path holds; a file that
    // cannot be read ends the run.  The first operand is the start, so a range
    // there ends the run, and so does an empty operand.  STORE writes each
    // segment the expression builds to its file, as a turn and -set need; without
    // STORE the segments stay in memory, so a read action leaves the repo as it
    // was.
    tempstr ResolveExpr(strptr expr, bool store);

    // Write the prefix index entry of segment ID, whose own messages are the json
    // texts of MESSAGE.  The entry is named by the prefix key of the segment's
    // context: BASE, the key of the context before it, or the segment's id for a
    // root (empty BASE), gaining each message of MESSAGE.  Two segments with one
    // context, which differ by model, share one entry, and the last write wins.
    // Return false when the file was not written.
    bool WritePrefixMaybe(strptr base, algo::StringAry &message, strptr id);

    // Append to ID the id of each segment of the repo, in the order the folders
    // list them.
    void ListSegment(algo::StringAry &id);

    // Append to NAME the name of each ref of the repo, in the order the folders
    // list them.  A file or folder whose path makes no ref name, as RefNameQ
    // reads it, is passed over.  The walk keeps the folders still to read in an
    // array, each as the name prefix its refs share, so a ref name of any depth
    // costs no stack.
    void ListRef(algo::StringAry &name);

    // Return the symbolic name of segment ID: REF when a ref holds it, REF~N when
    // it lies N parent steps below the segment of the nearest ref, as
    // ResolveRev reads it back to ID, and nil for the id of nil.  Every ref of the
    // repo counts, and HEAD when it is detached; an attached HEAD names its ref's
    // segments by that ref.  An
    // id that no ref reaches comes back as it is.  The first call after a ref
    // write names every segment the refs reach, O(those segments); later calls
    // are one lookup.
    tempstr GetName(strptr id);
}
