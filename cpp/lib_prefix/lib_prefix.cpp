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
// Source: cpp/lib_prefix/lib_prefix.cpp
//
// The segment store of an llt repo.  A segment is a json file named by the
// SHA1 of its text: its type, the ids of its parents, and the fields its type
// holds.  A root holds the system prompt and tools of a context; a turn holds
// the messages of one turn and the model that replied; a text holds a file's
// text as one user message.  A ref is a file that holds one segment id.  A
// revision names a segment by a ref, an id or a unique id prefix, followed by
// parent steps ^ and ~N, as in git.  A segment has at most one parent, so the
// segments form a tree.  An expression names one segment: operands joined by
// +, where A+B is a copy of B's messages whose parent is A, as a git
// cherry-pick makes.  A read action keeps the copies it builds in memory; a
// turn and -set store them.  The prefix index names, for the context of each
// segment, the segment, so a call finds the segment its messages continue.
// The parent index, index/parent, gives each segment's parent, so a walk up a
// chain reads one file in place of each segment's JSON.

#include "include/algo.h"
#include "include/lib_prefix.h"

#include "include/sha.h"

// Make the repo DIR and its segment, ref and index folders when they are
// missing, and make DIR the repo the other functions read and write.  The
// parent table and the names of the previous repo are dropped, so they are
// read again from DIR on first use.  A folder that cannot be made ends the run.
void lib_prefix::Init(strptr dir) {
    lib_prefix::_db.repo_dir = dir;
    algo::CreateDirRecurse(algo::DirFileJoin(dir, "segment"), true, 0700);
    algo::CreateDirRecurse(algo::DirFileJoin(dir, "ref"), true, 0700);
    algo::CreateDirRecurse(algo::DirFileJoin(dir, "index"), true, 0700);
    lib_prefix::parent_RemoveAll();
    lib_prefix::_db.parent_loaded = false;
    algo_lib::fd_Cleanup(lib_prefix::_db.parent_fd);
    lib_prefix::_db.segname_built = false;
    lib_prefix::_db.shortkey_built = false;
}

// Return the path of index NAME of the repo, <repo>/index/<name>.  An index is
// a file that llt derives from the segments, so a lost index is built again.
static tempstr GetIndexPath(strptr name) {
    tempstr ret(algo::DirFileJoin(algo::DirFileJoin(lib_prefix::_db.repo_dir, "index"), name));
    return ret;
}

// True when TEXT is one or more hex digits.
static bool HexStringQ(strptr text) {
    bool ret = ch_N(text) > 0;
    for (int i = 0; i < ch_N(text); i++) {
        ret = ret && algo_lib::HexCharQ(text[i]);
    }
    return ret;
}

// True when TEXT is a segment id: 40 hex digits, a SHA1.
static bool SegmentIdQ(strptr text) {
    return ch_N(text) == 40 && HexStringQ(text);
}

// Return the id of nil, the empty chain: forty zero digits.  No segment file
// holds it, so an id prefix never matches it, and no segment stores it as its
// parent.
strptr lib_prefix::GetNilId() {
    return "0000000000000000000000000000000000000000";
}

// True when ID is the id of nil, the empty chain.
bool lib_prefix::NilQ(strptr id) {
    return id == lib_prefix::GetNilId();
}

// Record in the parent table that segment ID has parent PARENT, empty for
// none.
static void SetParent(strptr id, strptr parent) {
    lib_prefix::FParent &row = lib_prefix::ind_parent_GetOrCreate(id);
    row.parent = parent;
}

// Read the parent index, <repo>/index/parent, into the parent table, once per
// repo.  A line is a segment id, then a space and its parent's id when it has
// a parent.  A line of another form is passed over, and a missing file reads
// as empty.
static void LoadParentIndex() {
    if (!lib_prefix::_db.parent_loaded) {
        ind_beg(algo::FileLine_curs, line, GetIndexPath("parent")) {
            int space = algo::FindChar(line, ' ');
            strptr id = space == -1 ? line : algo::FirstN(line, space);
            strptr parent = space == -1 ? strptr() : algo::RestFrom(line, space + 1);
            if (SegmentIdQ(id) && (parent == "" || SegmentIdQ(parent))) {
                SetParent(id, parent);
            }
        }ind_end;
        lib_prefix::_db.parent_loaded = true;
    }
}

// Append LINE, which ends in a newline, to index NAME of the repo, through
// FILDES, which the first append opens and later appends reuse.  The append
// holds an flock on the file, so two processes append whole lines.  A failed
// append is logged and passed over, because an index is derived from the
// segments: a lookup that misses reads the segment, and Reindex writes the
// index again.
static void AppendIndexLine(algo_lib::FFildes &fildes, strptr name, strptr line) {
    if (!algo::ValidQ(fildes.fd)) {
        fildes.fd = algo::OpenFile(GetIndexPath(name), algo_FileFlags_write | algo_FileFlags_append);
    }
    bool ok = algo::ValidQ(fildes.fd) && flock(fildes.fd.value, LOCK_EX) == 0;
    ok = ok && algo::WriteFile(fildes.fd, (u8*)line.elems, elems_N(line));
    if (algo::ValidQ(fildes.fd)) {
        (void)flock(fildes.fd.value, LOCK_UN);
    }
    if (!ok) {
        verblog("lib_prefix.index: cannot append" << Keyval("path", GetIndexPath(name)) << Keyval("comment", algo::FromErrno(errno)));
    }
}

// Append to the parent index the line of segment ID, whose parent is PARENT,
// empty for none.  A line the file holds already does no harm: it holds the
// same text.
static void AppendParentLine(strptr id, strptr parent) {
    tempstr line;
    line << id;
    if (parent != "") {
        line << " " << parent;
    }
    line << "\n";
    AppendIndexLine(lib_prefix::_db.parent_fd, "parent", line);
}

// Return the path of the file of segment ID in the repo.  The first byte of
// the id, two hex digits, names a folder, as in git's object store, so no
// folder holds more than a 256th of the segments.
tempstr lib_prefix::GetSegmentPath(strptr id) {
    tempstr ret;
    ret << algo::DirFileJoin(lib_prefix::_db.repo_dir, "segment") << "/" << algo::FirstN(id, 2) << "/" << algo::RestFrom(id, 2) << ".json";
    return ret;
}

// Return the time llt stored segment ID: the mtime of its file, to the
// nanosecond the file system keeps, or 0 when the file is missing.  A
// segment is written once and never rewritten, so the time stays fixed, and a
// parent is written before its child, so a child's time is never less.  A
// segment built in memory has no file, and its time is now.
algo::UnTime lib_prefix::GetSegmentTime(strptr id) {
    tempstr path(lib_prefix::GetSegmentPath(id));
    struct stat st;
    algo::UnTime ret;
    if (lib_prefix::ind_memseg_Find(id)) {
        ret = algo::CurrUnTime();
    } else if (stat(Zeroterm(path), &st) == 0) {
#if defined(__MACH__)
        ret = algo::UnTime(i64(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec);
#else
        ret = algo::UnTime(i64(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec);
#endif
    }
    return ret;
}

// True when NAME is a valid ref name: path components separated by /, each
// non-empty, starting with no dot, and holding no ^ or ~, which a revision
// reads as a parent step, no .., which separates the ends of a range, and no
// +, which joins the operands of an expression, and no %, which ends a
// shortened component of a ref pattern.  A leading @ names a file in
// an expression, so a ref name starts with no @.  The name nil is the empty
// chain of an expression, so no ref takes it.  So cc/<session> names a ref in
// folder cc.
bool lib_prefix::RefNameQ(strptr name) {
    bool ret = name != "nil" && !algo::StartsWithQ(name, "@") && algo::FindChar(name, '+') == -1
        && algo::FindChar(name, '%') == -1;
    int start = 0;
    for (int i = 0; i <= ch_N(name); i++) {
        if (i == ch_N(name) || name[i] == '/') {
            ret = ret && i > start && name[start] != '.';
            start = i + 1;
        } else {
            ret = ret && name[i] != '^' && name[i] != '~';
        }
    }
    ret = ret && algo::FindStr(name, "..") == -1;
    return ret;
}

// End the run with a message naming NAME when NAME is not a valid ref name,
// as RefNameQ checks it.  Every action that writes a ref checks its name
// before it writes any file.
void lib_prefix::CheckRefName(strptr name) {
    vrfy(lib_prefix::RefNameQ(name), tempstr() << "llt.ref: a ref name is path components separated by /, each non-empty,"
         << " starting with no dot or @, holding no ^, ~, .. or +, and other than nil" << Keyval("ref", name));
}

// Return the path of the file of ref NAME.  The ref HEAD lives in
// FDb.head_path, a file of the worktree's own, so HEAD is the empty path when
// head_path is empty; every other ref lives in the repo's ref folder.  An
// invalid name ends the run.
tempstr lib_prefix::GetRefPath(strptr name) {
    lib_prefix::CheckRefName(name);
    tempstr ret;
    if (name == "HEAD") {
        ret = lib_prefix::_db.head_path;
    } else {
        ret << algo::DirFileJoin(lib_prefix::_db.repo_dir, "ref") << "/" << name;
    }
    return ret;
}

// Return the name of the ref that HEAD is attached to: the NAME of a HEAD file
// that holds "ref: NAME", where NAME is a valid ref name other than HEAD.  A
// detached HEAD, which holds a segment id, a missing HEAD file and a worktree
// with no HEAD give an empty string.
tempstr lib_prefix::GetHeadTarget() {
    strptr path = lib_prefix::_db.head_path;
    tempstr text(path != "" && algo::FileQ(path) ? algo::Trimmed(algo::FileToString(path, algo::FileFlags())) : tempstr());
    strptr name = algo::Trimmed(algo::RestFrom(strptr(text), 4));
    bool attached = algo::StartsWithQ(text, "ref:") && name != "HEAD" && lib_prefix::RefNameQ(name);
    tempstr ret(attached ? name : strptr());
    return ret;
}

// Return the segment id that ref NAME holds, or an empty string when the repo
// has no such ref.  A HEAD attached to a ref holds what that ref holds.
tempstr lib_prefix::ReadRef(strptr name) {
    tempstr target(name == "HEAD" ? lib_prefix::GetHeadTarget() : tempstr());
    tempstr path(lib_prefix::GetRefPath(target != "" ? strptr(target) : name));
    tempstr ret;
    if (algo::FileQ(path)) {
        ret << algo::Trimmed(algo::FileToString(path, algo::FileFlags()));
    }
    return ret;
}

// Replace the whole file at PATH with the line TEXT, making the folders of
// PATH.  Return false when PATH is empty or the file was not written.  The
// names GetName gives are built again on next use, since a ref may name
// other segments now.
static bool WriteRefFileMaybe(strptr path, strptr text) {
    bool ret = path != "";
    if (ret) {
        algo::CreateDirRecurse(algo::GetDirName(path), false, 0700);
        ret = algo::SafeStringToFile(tempstr() << text << "\n", path, 0600, false);
    }
    lib_prefix::_db.segname_built = false;
    lib_prefix::_db.shortkey_built = false;
    return ret;
}

// Make ref NAME hold segment ID, replacing the ref's whole file, and making
// the folders its name holds.  A HEAD attached to a ref moves that ref, and
// stays attached.  Return false when the file was not written, or when NAME
// is HEAD and the worktree has no HEAD file.  A ref that holds the id of nil
// is an unborn branch: a turn on it starts a new chain.  Each ref is its own
// file, so two runs that move two refs share no file; two runs that move one
// ref race, and the last write wins, as two unlocked git pushes would.
bool lib_prefix::WriteRefMaybe(strptr name, strptr id) {
    tempstr target(name == "HEAD" ? lib_prefix::GetHeadTarget() : tempstr());
    return WriteRefFileMaybe(lib_prefix::GetRefPath(target != "" ? strptr(target) : name), id);
}

// Write the worktree's HEAD file: attach HEAD to ref REF, so the file holds
// "ref: REF", when REF is non-empty; else detach it at segment ID.  Return
// false when the worktree has no HEAD or the file was not written.  An
// invalid REF, or REF HEAD, ends the run before any file is written.
bool lib_prefix::WriteHeadMaybe(strptr ref, strptr id) {
    if (ref != "") {
        lib_prefix::CheckRefName(ref);
        vrfy(ref != "HEAD", "llt.attach: HEAD attaches to a ref other than HEAD");
    }
    tempstr text;
    if (ref != "") {
        text << "ref: " << ref;
    } else {
        text << id;
    }
    return WriteRefFileMaybe(lib_prefix::_db.head_path, text);
}

// Append to ID the id of each segment whose id starts with PREFIX.  The walk
// reads the folders whose name starts with the prefix's first two digits, and
// in each the files whose name starts with the rest.  A prefix that is not hex
// matches no segment.
static void ListSegmentPrefix(strptr prefix, algo::StringAry &id) {
    if (HexStringQ(prefix)) {
        tempstr dir_pattern;
        dir_pattern << algo::DirFileJoin(lib_prefix::_db.repo_dir, "segment") << "/" << algo::FirstN(prefix, 2) << "*";
        ind_beg(algo::Dir_curs, dir, dir_pattern) {
            tempstr pattern;
            pattern << dir.pathname << "/" << algo::RestFrom(prefix, 2) << "*.json";
            ind_beg(algo::Dir_curs, entry, pattern) {
                ary_Alloc(id) << algo::GetFileName(dir.pathname) << algo::StripExt(algo::GetFileName(entry.pathname));
            }ind_end;
        }ind_end;
    }
}

// Return the id of the one segment whose id starts with PREFIX, the base of
// revision REV.  A prefix that matches no segment, or more than one, ends the
// run; for a PREFIX with a /, the message names the % of a short ref name.
static tempstr FindSegment(strptr prefix, strptr rev) {
    algo::StringAry id;
    ListSegmentPrefix(prefix, id);
    strptr none = algo::FindChar(prefix, '/') == -1 ? strptr("no ref or segment has this name")
        : strptr("no ref has this name; a shortened component ends in %, as -list prints it");
    vrfy(ary_N(id) == 1, tempstr() << "llt.rev" << Keyval("rev", rev)
         << Keyval("comment", ary_N(id) == 0 ? none : strptr("more than one segment has an id with this prefix")));
    tempstr ret(ary_qFind(id, 0));
    return ret;
}

// Add the key of text TEXT in group GROUP, GROUP and TEXT joined by a
// newline, to the keys IndexShortKey gives a length, unless it is there.
static void AddShortKey(strptr group, strptr text) {
    tempstr key;
    key << group << "\n" << text;
    if (!lib_prefix::ind_shortkey_Find(key)) {
        lib_prefix::FShortkey &shortkey = lib_prefix::shortkey_Alloc();
        shortkey.key = key;
        lib_prefix::shortkey_XrefMaybe(shortkey);
    }
}

// Give each key that AddShortKey added since the last call its length: one
// more than the longest common prefix of its text with the text of a
// neighbor in key order, the keys before and after it in its group.  No
// other text of the group starts with that many characters of its text,
// unless its whole text starts another, and a key alone in its group gets 1.
// The sort costs O(log n) per key.
static void IndexShortKey() {
    lib_prefix::FShortkey *prev = NULL;
    while (lib_prefix::bh_shortkey_N() > 0) {
        lib_prefix::FShortkey &shortkey = *lib_prefix::bh_shortkey_RemoveFirst();
        shortkey.len = i32_Max(shortkey.len, 1);
        int split = algo::FindChar(shortkey.key, '\n');
        bool same_group = prev && algo::StartsWithQ(prev->key, algo::FirstN(strptr(shortkey.key), split + 1));
        if (same_group) {
            strptr text = algo::RestFrom(strptr(shortkey.key), split + 1);
            strptr prev_text = algo::RestFrom(strptr(prev->key), split + 1);
            int common = 0;
            while (common < elems_N(text) && common < elems_N(prev_text) && text[common] == prev_text[common]) {
                common++;
            }
            prev->len = i32_Max(prev->len, common + 1);
            shortkey.len = i32_Max(shortkey.len, common + 1);
        }
        prev = &shortkey;
    }
}

// Return text TEXT of group GROUP cut to the length IndexShortKey gave its
// key, at least 8 characters, and a %, or TEXT when the cut and the % are no
// shorter than TEXT or TEXT has no key.
static tempstr GetShortText(strptr group, strptr text) {
    tempstr key;
    key << group << "\n" << text;
    lib_prefix::FShortkey *shortkey = lib_prefix::ind_shortkey_Find(key);
    int len = shortkey ? i32_Max(shortkey->len, 8) : elems_N(text);
    tempstr ret(len + 1 < elems_N(text) ? algo::FirstN(text, len) : text);
    ret << (len + 1 < elems_N(text) ? "%" : "");
    return ret;
}

// Make the short-name keys agree with the refs and segments on disk: after a
// write, forget every key, and add the key of each component of each ref,
// grouped by the components before it, so a ref is cut against the other
// names of its folder.
static void BuildShortKey() {
    if (!lib_prefix::_db.shortkey_built) {
        lib_prefix::shortkey_RemoveAll();
        algo::StringAry name;
        lib_prefix::ListRef(name);
        ind_beg(algo::StringAry_ary_curs, ref_name, name) {
            int start = 0;
            while (start <= ch_N(ref_name)) {
                int end = algo::FindChar(algo::RestFrom(strptr(ref_name), start), '/');
                end = end == -1 ? ch_N(ref_name) : start + end;
                AddShortKey(algo::FirstN(strptr(ref_name), start), algo::qGetRegion(strptr(ref_name), start, end - start));
                start = end + 1;
            }
        }ind_end;
        IndexShortKey();
        lib_prefix::_db.shortkey_built = true;
    }
}

// Return the short form of segment id ID: its shortest prefix of at least 8
// characters that no other segment's id starts with, followed by %, as git
// abbreviates a commit, so the short form names the segment in an
// expression.  The short form of nil is nil.  The first id of a segment
// folder reads that folder and sorts its ids, O(n log n); later ids of the
// folder are one lookup.
tempstr lib_prefix::GetShortId(strptr id) {
    BuildShortKey();
    strptr folder = algo::FirstN(id, 2);
    tempstr key;
    key << folder << "\n" << id;
    if (!lib_prefix::NilQ(id) && !lib_prefix::ind_shortkey_Find(key)) {
        algo::StringAry other;
        ListSegmentPrefix(folder, other);
        ind_beg(algo::StringAry_ary_curs, other_id, other) {
            AddShortKey(folder, other_id);
        }ind_end;
        IndexShortKey();
    }
    return lib_prefix::NilQ(id) ? tempstr("nil") : GetShortText(folder, id);
}

// True when PATTERN names ref NAME: both have one count of path components,
// and each component of PATTERN equals NAME's, or ends in % and the text
// before the % starts NAME's.  So cc/b996af8c% names
// cc/b996af8c-3c63-406e-aaa5-126c7a96d19a.
bool lib_prefix::RefPatternQ(strptr pattern, strptr name) {
    strptr rest_pattern = pattern;
    strptr rest_name = name;
    bool more = true;
    bool ret = true;
    while (ret && more) {
        int end_pattern = algo::FindChar(rest_pattern, '/');
        int end_name = algo::FindChar(rest_name, '/');
        strptr comp_pattern = end_pattern == -1 ? rest_pattern : algo::FirstN(rest_pattern, end_pattern);
        strptr comp_name = end_name == -1 ? rest_name : algo::FirstN(rest_name, end_name);
        bool prefix_q = algo::EndsWithQ(comp_pattern, "%");
        bool comp_ok = prefix_q ? algo::StartsWithQ(comp_name, algo::FirstN(comp_pattern, ch_N(comp_pattern) - 1))
            : comp_pattern == comp_name;
        ret = (end_pattern == -1) == (end_name == -1) && comp_ok;
        more = end_pattern != -1;
        rest_pattern = algo::RestFrom(rest_pattern, end_pattern + 1);
        rest_name = algo::RestFrom(rest_name, end_name + 1);
    }
    return ret;
}

// Return the segment id that revision base PATTERN names, a base that holds
// %: the segment of the one ref RefPatternQ matches, else, for a pattern of
// one component, the one segment whose id starts with the hex digits before
// the %.  No match, or more than one, ends the run with a message naming
// revision REV and, for several refs, the refs that match.  The search lists
// every ref, O(refs).
static tempstr FindRefPattern(strptr pattern, strptr rev) {
    tempstr match(lib_prefix::FindRefName(pattern));
    bool segment_q = match == "" && algo::FindChar(pattern, '/') == -1 && algo::EndsWithQ(pattern, "%");
    vrfy(match != "" || segment_q, tempstr() << "llt.rev" << Keyval("rev", rev)
         << Keyval("comment", "no ref or segment has this name"));
    return segment_q ? FindSegment(algo::FirstN(pattern, ch_N(pattern) - 1), rev) : lib_prefix::ReadRef(match);
}

// Return the name of the ref that revision base BASE names: BASE itself when
// a ref of that name exists, HEAD among them, or the one ref that a BASE
// holding % matches, as RefPatternQ reads it.  Any other BASE gives an empty
// string.  A pattern that more than one ref matches ends the run with a
// message naming the refs.  A pattern lists every ref, O(refs).
tempstr lib_prefix::FindRefName(strptr base) {
    tempstr ret;
    if (lib_prefix::RefNameQ(base) && algo::FileQ(lib_prefix::GetRefPath(base))) {
        ret = base;
    } else if (algo::FindChar(base, '%') != -1) {
        algo::StringAry name;
        lib_prefix::ListRef(name);
        tempstr list;
        int n = 0;
        ind_beg(algo::StringAry_ary_curs, ref_name, name) {
            if (lib_prefix::RefPatternQ(base, ref_name)) {
                ret = ref_name;
                list << (n > 0 ? "," : "") << ref_name;
                n++;
            }
        }ind_end;
        vrfy(n <= 1, tempstr() << "llt.rev" << Keyval("rev", base)
             << Keyval("comment", "more than one ref matches this pattern") << Keyval("refs", list));
    }
    return ret;
}

// True when TEXT has the form of a UUID: 36 characters, hex digits in groups
// of 8, 4, 4, 4 and 12 joined by dashes.  Claude Code names a session so.
static bool UuidQ(strptr text) {
    bool ret = ch_N(text) == 36;
    for (int i = 0; ret && i < 36; i++) {
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        ret = dash ? text[i] == '-' : algo_lib::HexCharQ(text[i]);
    }
    return ret;
}

// Return the first path component of ref NAME that has the form of a UUID,
// the session id of a ref such as cc/<session>, or an empty string.
tempstr lib_prefix::GetRefSession(strptr name) {
    tempstr ret;
    ind_beg(algo::Sep_curs, comp, name, '/') {
        if (ret == "" && UuidQ(comp)) {
            ret = comp;
        }
    }ind_end;
    return ret;
}

// Return the short form of ref NAME: NAME with each path component cut to
// its shortest prefix of at least 8 characters that no other name in its
// folder starts with, followed by %, when that is shorter.  Since each cut
// is unique in its folder, RefPatternQ matches the short form with NAME
// alone, so it names the ref in an expression:
// agent/5422d8e8-<rest>/a7d1265db94e7f843 shows as agent/5422d8e8%/a7d1265d%.
// The first call after a write sorts the components of every ref,
// O(n log n); later calls are a lookup per component.
tempstr lib_prefix::GetShortRef(strptr name) {
    BuildShortKey();
    tempstr ret;
    int start = 0;
    while (start <= elems_N(name)) {
        int end = algo::FindChar(algo::RestFrom(name, start), '/');
        end = end == -1 ? elems_N(name) : start + end;
        ret << (start > 0 ? "/" : "") << GetShortText(algo::FirstN(name, start), algo::qGetRegion(name, start, end - start));
        start = end + 1;
    }
    return ret;
}

// Parse segment ID into PARSER: the segment a read action built in memory, or
// else the segment's file.  Nil reads as a segment with no parent and no
// messages.  A file that is missing or does not parse ends the run.
void lib_prefix::ReadSegment(strptr id, lib_json::FParser &parser) {
    lib_prefix::FMemseg *memseg = lib_prefix::ind_memseg_Find(id);
    if (lib_prefix::NilQ(id)) {
        lib_json::JsonParse(parser, "{\"parents\":[],\"messages\":[]}");
    } else if (memseg) {
        lib_json::JsonParse(parser, memseg->text);
    } else {
        lib_json::JsonParse(parser, algo::FileToString(lib_prefix::GetSegmentPath(id), algo::FileFlags()));
    }
    lib_json::JsonParse(parser, "");
    vrfy(parser.root_node, tempstr() << "llt.segment: cannot parse" << Keyval("segment", id));
}

// Return the parent of the parsed segment SEGMENT: the first id its parents
// list holds, or an empty string for a segment with none.  A segment that an
// older llt wrote with several parents reads as the segment of its first
// parent; the further parents are ignored.
tempstr lib_prefix::GetParent(lib_json::FNode *segment) {
    lib_json::FNode *list = lib_json::node_GetArray(segment, "parents");
    lib_json::FNode *first = list ? lib_json::c_child_Find(*list, 0) : NULL;
    tempstr ret(first ? strptr(first->value) : strptr());
    return ret;
}

// Return the parent of segment ID, empty for a segment with none, as the
// parent index gives it, so a walk up a chain reads no segment's file.  A
// segment the index lacks is read, and its line is appended to the index, so
// a repo with no index builds one as walks reach its segments.  A segment
// built in memory gives the parent it was built with.  A segment and an index
// line that disagree are resolved by the segment: llt -reindex writes the
// index again.
tempstr lib_prefix::GetParentId(strptr id) {
    LoadParentIndex();
    lib_prefix::FParent *row = lib_prefix::ind_parent_Find(id);
    lib_prefix::FMemseg *memseg = row ? NULL : lib_prefix::ind_memseg_Find(id);
    tempstr ret;
    if (lib_prefix::NilQ(id)) {
    } else if (row) {
        ret = row->parent;
    } else if (memseg) {
        ret = memseg->parent;
    } else {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(id, parser);
        ret = lib_prefix::GetParent(parser.root_node);
        SetParent(id, ret);
        AppendParentLine(id, ret);
    }
    return ret;
}

// Write the indexes again from the segments: one line per segment of the
// repo in index/parent, and one line per snapshot segment in index/snapshot,
// each read from its file, replacing each whole file at once, and fill the
// parent table from the same lines.  This is the remedy for an index that
// disagrees with the segments.  An append that another process makes while a
// file is replaced may be lost; the next lookup of its segment appends it
// again.  Return false when a file was not written.
bool lib_prefix::Reindex() {
    algo::StringAry id;
    lib_prefix::ListSegment(id);
    lib_prefix::parent_RemoveAll();
    tempstr text;
    tempstr snapshot;
    ind_beg(algo::StringAry_ary_curs, segment_id, id) {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(segment_id, parser);
        tempstr parent(lib_prefix::GetParent(parser.root_node));
        SetParent(segment_id, parent);
        text << segment_id;
        if (parent != "") {
            text << " " << parent;
        }
        text << "\n";
        if (lib_json::strptr_Get(parser.root_node, "type") == strptr(value_ToCstr(lib_prefix_Segtype_snapshot))) {
            snapshot << parent << " " << segment_id << "\n";
        }
    }ind_end;
    lib_prefix::_db.parent_loaded = true;
    algo_lib::fd_Cleanup(lib_prefix::_db.parent_fd);
    bool ret = algo::SafeStringToFile(text, GetIndexPath("parent"), 0600, false);
    ret = algo::SafeStringToFile(snapshot, GetIndexPath("snapshot"), 0600, false) && ret;
    return ret;
}

// Return the parent of segment ID.  A segment with no parent, nil among them,
// ends the run with a message naming revision REV.
static tempstr GetParentOf(strptr id, strptr rev) {
    tempstr ret(lib_prefix::GetParentId(id));
    vrfy(ret != "", tempstr() << "llt.rev" << Keyval("rev", rev) << Keyval("segment", id)
         << Keyval("comment", lib_prefix::NilQ(id) ? "nil is the empty chain, so it has no parent" : "the segment has no parent"));
    return ret;
}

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
tempstr lib_prefix::ResolveRev(strptr rev) {
    int end = ch_N(rev);
    for (int i = ch_N(rev) - 1; i >= 0; i--) {
        if (rev[i] == '^' || rev[i] == '~') {
            end = i;
        }
    }
    strptr base = algo::FirstN(rev, end);
    tempstr ret(lib_prefix::RefNameQ(base) ? lib_prefix::ReadRef(base) : tempstr());
    if (base == "nil" || lib_prefix::NilQ(base)) {
        ret = lib_prefix::GetNilId();
    } else if (ret == "" && algo::FindChar(base, '%') != -1) {
        ret = FindRefPattern(base, rev);
    } else if (ret == "") {
        ret = FindSegment(base, rev);
    }
    int i = end;
    while (i < ch_N(rev)) {
        char op = rev[i];
        int digit = i + 1;
        i = digit;
        while (i < ch_N(rev) && algo_lib::DigitCharQ(rev[i])) {
            i++;
        }
        u32 n = 1;
        bool count_ok = i == digit || u32_ReadStrptrMaybe(n, algo::FirstN(algo::RestFrom(rev, digit), i - digit));
        vrfy(op == '^' || op == '~', tempstr() << "llt.rev: expected ^ or ~ after the base" << Keyval("rev", rev));
        vrfy(count_ok, tempstr() << "llt.rev" << Keyval("rev", rev)
             << Keyval("comment", "the count after ^ or ~ exceeds 4294967295"));
        vrfy(op == '~' || n <= 1, tempstr() << "llt.rev" << Keyval("rev", rev)
             << Keyval("comment", "a segment has at most one parent, so ^N takes N of 0 or 1"));
        for (u32 k = 0; k < n; k++) {
            ret = GetParentOf(ret, rev);
        }
    }
    return ret;
}

// Append to CHAIN the chain of segment ID: ID, its parent, and so on up to
// the root.  An empty ID or nil appends nothing.  The walk takes each parent from the
// parent index and keeps no stack.
void lib_prefix::AppendChain(strptr id, algo::StringAry &chain) {
    tempstr next(id);
    while (next != "" && !lib_prefix::NilQ(next)) {
        algo::ary_Alloc(chain) = next;
        tempstr parent(lib_prefix::GetParentId(next));
        next = parent;
    }
}

// Append to ID, oldest first, the segments that RANGE names.  A revision
// alone names its one segment, and nil none.  Nil as either end is the empty
// chain, so A..nil names none and nil..B is ..B.  A..B names the segments of B's chain that
// are not on A's: the turns after A when A is an ancestor of B, the turns of B
// after the fork point when the two forked, none when B is an ancestor of A.
// ..B names B's whole chain, from its root.  Two chains that share a segment share every segment from it to the root, so
// the walk compares the chains from the root end.  An empty B ends the run.
void lib_prefix::ResolveRange(strptr range, algo::StringAry &id) {
    int dot = algo::FindStr(range, "..");
    if (dot == -1) {
        tempstr one(lib_prefix::ResolveRev(range));
        if (!lib_prefix::NilQ(one)) {
            algo::ary_Alloc(id) = one;
        }
    } else {
        strptr from = algo::FirstN(range, dot);
        strptr to = algo::RestFrom(range, dot + 2);
        vrfy(to != "", tempstr() << "llt.range: a range names its newest end after .." << Keyval("range", range));
        algo::StringAry chain_from;
        algo::StringAry chain_to;
        if (from != "") {
            lib_prefix::AppendChain(lib_prefix::ResolveRev(from), chain_from);
        }
        lib_prefix::AppendChain(lib_prefix::ResolveRev(to), chain_to);
        i64 n_from = algo::ary_N(chain_from);
        i64 n_to = algo::ary_N(chain_to);
        i64 nshare = 0;
        while (nshare < n_from && nshare < n_to
               && algo::ary_qFind(chain_from, n_from - 1 - nshare) == algo::ary_qFind(chain_to, n_to - 1 - nshare)) {
            nshare++;
        }
        for (i64 i = n_to - 1 - nshare; i >= 0; i--) {
            algo::ary_Alloc(id) = algo::ary_qFind(chain_to, i);
        }
    }
}

// Append to OUT the messages of the parsed segment SEGMENT, each followed by
// a comma.
static void AppendMessage(lib_json::FNode *segment, cstring &out) {
    lib_json::FNode *messages = lib_json::node_GetArray(segment, "messages");
    if (messages) {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            lib_json::JsonSerialize(&message, out);
            out << ",";
        }ind_end;
    }
}

// Append to OUT the field NAME of OBJECT, as `,"name":value`, when OBJECT has
// it.
static void AppendField(lib_json::FNode *object, strptr name, cstring &out) {
    lib_json::FNode *value = lib_json::node_Find(object, name);
    if (value) {
        out << ",";
        lib_json::JsonSerializeString(name, out);
        out << ":";
        lib_json::JsonSerialize(value, out);
    }
}

// Append to OUT the fields of OBJECT, a request body or a root segment, that a
// root carries: system, then tools, each preceded by a comma.  So the text is
// the body of a root, and splices into a request after any field.  An object
// with neither appends nothing.
void lib_prefix::AppendRootField(lib_json::FNode *object, cstring &out) {
    AppendField(object, "system", out);
    AppendField(object, "tools", out);
}

// Append to OUT the body of a turn: the field model, which names MODEL, the
// model that replied, then the field messages, which lists the json text of
// each message of MESSAGE; each field preceded by a comma.
void lib_prefix::AppendTurnField(strptr model, algo::StringAry &message, cstring &out) {
    out << ",\"model\":";
    lib_json::JsonSerializeString(model, out);
    out << ",\"messages\":[";
    ind_beg(algo::StringAry_ary_curs, text, message) {
        out << (ind_curs(text).index > 0 ? "," : "") << text;
    }ind_end;
    out << "]";
}

// Append to OUT, each message followed by a comma, the context of segment
// PARENT: the messages of each segment of its chain, from the root on, so a
// parent's context is a prefix of its child's, and the prompt cache keeps
// hitting.  ROOT receives the id of the root of the chain, and ROOT_FIELD its
// system and tools fields as AppendRootField writes them; both stay empty
// when PARENT is.  The walk collects the chain newest first, then appends from
// the root on, so a chain of any length costs no stack.
void lib_prefix::AppendContext(strptr parent, cstring &root, cstring &root_field, cstring &out) {
    algo::StringAry chain;
    lib_prefix::AppendChain(parent, chain);
    for (i64 i = algo::ary_N(chain) - 1; i >= 0; i--) {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(algo::ary_qFind(chain, i), parser);
        if (i == algo::ary_N(chain) - 1) {
            root = algo::ary_qFind(chain, i);
            lib_prefix::AppendRootField(parser.root_node, root_field);
        }
        AppendMessage(parser.root_node, out);
    }
}

// Remove the cache_control field from each block of the array LIST, when LIST
// is an array.
static void DropCacheControl(lib_json::FNode *list) {
    if (list) {
        ind_beg(lib_json::node_c_child_curs, block, *list) {
            lib_json::FNode *value = lib_json::node_Find(&block, "cache_control");
            if (value) {
                lib_json::node_Delete(*value->p_parent);
            }
        }ind_end;
    }
}

// Bring the content value VALUE to its list form and return the list, or
// NULL when VALUE is neither a list nor a string.  The Messages API reads a
// string as a list that holds one text block with that text, so a string,
// the empty string included, becomes that list in place, and its key keeps
// its position in the object.  Each block of the list loses its cache_control
// field.  NOTE: the API's schema gives a text block's text a minimum length of
// one, so the API may refuse an -eval turn that sends such a block back.
static lib_json::FNode *NormalizeContent(lib_json::FNode *value) {
    if (value && value->type == lib_json_FNode_type_string) {
        tempstr text;
        text << value->value;
        value->type = lib_json_FNode_type_array;
        value->value = "";
        lib_json::FNode &block = lib_json::NewObjectNode(value);
        lib_json::NewStringNode(&block, "type", "text");
        lib_json::NewStringNode(&block, "text", text);
    }
    lib_json::FNode *ret = value && value->type == lib_json_FNode_type_array ? value : NULL;
    DropCacheControl(ret);
    return ret;
}

// Bring the request body BODY, in place, to the canonical form that the store
// hashes and keeps: the most general form the Messages API accepts.  Every
// content value takes its list form, as NormalizeContent gives it: the
// system prompt, the content of each message, and the content of each
// tool_result block.  Each tool loses its cache_control field.  Claude Code
// sends one message as a string on one call and as a list on the next, and
// moves the cache markers from call to call.  Either change would make the
// next call fork.  Every other byte of the request keeps its order, so a
// thinking block keeps the text its signature covers.
void lib_prefix::NormalizeRequest(lib_json::FNode *body) {
    NormalizeContent(lib_json::node_Find(body, "system"));
    DropCacheControl(lib_json::node_GetArray(body, "tools"));
    lib_json::FNode *list = lib_json::node_GetArray(body, "messages");
    if (list) {
        ind_beg(lib_json::node_c_child_curs, message, *list) {
            lib_json::FNode *content = NormalizeContent(lib_json::node_Find(&message, "content"));
            if (content) {
                ind_beg(lib_json::node_c_child_curs, block, *content) {
                    if (lib_json::strptr_Get(&block, "type") == "tool_result") {
                        NormalizeContent(lib_json::node_Find(&block, "content"));
                    }
                }ind_end;
            }
        }ind_end;
    }
}

// Return the SHA1 of TEXT, in hex.
static tempstr GetSha1(strptr text) {
    Sha1Ctx sha;
    Update(sha, strptr_ToMemptr(text));
    Finish(sha);
    algo::Signature digest = GetDigest(sha);
    tempstr ret;
    algo::Signature_Print(digest, ret);
    return ret;
}

// Return the prefix key of a context whose key is KEY and that gains the
// message whose json text is MESSAGE: the SHA1 of the two texts, in hex.  The
// key of a context starts as the id of its root and gains each message in
// turn, so two contexts share a key when they share a root and every message.
tempstr lib_prefix::GetNextKey(strptr key, strptr message) {
    tempstr ret(GetSha1(tempstr() << key << message));
    return ret;
}

// Return the path of the prefix index entry of KEY, a context's prefix key,
// fanned out by its first byte as a segment's file is.
static tempstr GetPrefixPath(strptr key) {
    tempstr ret;
    ret << algo::DirFileJoin(lib_prefix::_db.repo_dir, "prefix") << "/" << algo::FirstN(key, 2) << "/" << algo::RestFrom(key, 2);
    return ret;
}

// Return the id of the segment whose context has prefix key KEY, or an empty
// string when the prefix index has no such entry.
tempstr lib_prefix::ReadPrefix(strptr key) {
    tempstr path(GetPrefixPath(key));
    tempstr ret;
    if (algo::FileQ(path)) {
        ret << algo::Trimmed(algo::FileToString(path, algo::FileFlags()));
    }
    return ret;
}

// Return the text of a segment's file: the type TYPE, then the parents list,
// which holds PARENT or is empty when PARENT is, then BODY, the json text of
// the fields after the parents, each preceded by a comma.
static tempstr GetSegmentText(strptr type, strptr parent, strptr body) {
    tempstr ret;
    ret << "{\"type\":";
    lib_json::JsonSerializeString(type, ret);
    ret << ",\"parents\":[";
    if (parent != "" && !lib_prefix::NilQ(parent)) {
        lib_json::JsonSerializeString(parent, ret);
    }
    ret << "]" << body << "}\n";
    return ret;
}

// Put the segment whose file holds TEXT and whose parent is PARENT, empty for
// none, and set ID to its id, the SHA1 of TEXT.  A segment whose file exists
// is left as it is, since the file holds this text already.  Otherwise, with
// STORE the segment goes to its file, then its line to the parent index, and
// without STORE to FDb.memseg, where ReadSegment finds it until the run ends.
// Return false when the file was not written.
static bool PutSegmentMaybe(strptr text, strptr parent, bool store, cstring &id) {
    id = GetSha1(text);
    strptr stored_parent = lib_prefix::NilQ(parent) ? strptr() : parent;
    tempstr path(lib_prefix::GetSegmentPath(id));
    bool exist = algo::FileQ(path);
    bool ret = true;
    if (store && !exist) {
        algo::CreateDirRecurse(algo::GetDirName(path), false, 0700);
        ret = algo::SafeStringToFile(text, path, 0600, false);
        lib_prefix::_db.shortkey_built = false;
        if (ret) {
            SetParent(id, stored_parent);
            AppendParentLine(id, stored_parent);
        }
    } else if (!store && !exist && !lib_prefix::ind_memseg_Find(id)) {
        lib_prefix::FMemseg &memseg = lib_prefix::memseg_Alloc();
        memseg.segment = id;
        memseg.text = text;
        memseg.parent = stored_parent;
        lib_prefix::memseg_XrefMaybe(memseg);
    }
    return ret;
}

// Write a segment of type TYPE whose parent is PARENT, none when empty, and
// whose fields are BODY, and set ID to its id, the SHA1 of its file's text.
// BODY is the json text of the fields after the parents, each preceded by a
// comma, as AppendRootField and AppendTurnField write them.  The type and the
// parent lead the file, so they are part of the id.  A segment file that
// exists already holds this text, so it is left as it is.  Return false when
// the file was not written.
bool lib_prefix::WriteSegmentMaybe(lib_prefix::Segtype type, strptr parent, strptr body, cstring &id) {
    return PutSegmentMaybe(GetSegmentText(value_ToCstr(type), parent, body), parent, true, id);
}

// Write a segment of type snapshot whose parent is PARENT, the segment that
// ends the conversation at a prompt, and which names COMMIT, a git commit of
// the worktree at that prompt, and DIR, the top of that worktree; set ID to
// its id.  Then append the line `<parent> <id>` to index/snapshot, which
// finds the snapshot of a conversation's segment.  The snapshot holds no
// messages, so its context is its parent's.  Return false when the segment
// was not written.
bool lib_prefix::WriteSnapshotMaybe(strptr parent, strptr commit, strptr dir, cstring &id) {
    tempstr body;
    body << ",\"commit\":";
    lib_json::JsonSerializeString(commit, body);
    body << ",\"dir\":";
    lib_json::JsonSerializeString(dir, body);
    bool ret = lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_snapshot, parent, body, id);
    if (ret) {
        algo_lib::FFildes fildes;
        AppendIndexLine(fildes, "snapshot", tempstr() << parent << " " << id << "\n");
    }
    return ret;
}

// Put a segment of type text that holds TEXT as one user message, whose
// content is one text block, and set ID to its id: to its file with STORE, in
// memory without.  The segment has no parent, so one text always gets one id.
// Return false when the file was not written.
bool lib_prefix::PutTextMaybe(strptr text, bool store, cstring &id) {
    tempstr body;
    body << ",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":";
    lib_json::JsonSerializeString(text, body);
    body << "}]}]";
    return PutSegmentMaybe(GetSegmentText(value_ToCstr(lib_prefix_Segtype_text), "", body), "", store, id);
}

// Put the copy of segment SOURCE onto segment PARENT, as git cherry-pick
// copies a commit, and set ID to its id: to its file with STORE, in memory
// without.  The copy has SOURCE's type and every field of SOURCE after its
// parents, with PARENT as its parent and the field from, which holds SOURCE's
// id, first.  So the context of the copy is PARENT's context, then SOURCE's
// messages, and one pick always gets one id.  A SOURCE with no messages to
// pick, a root or a snapshot, ends the run.  Return false when the file
// was not written.
bool lib_prefix::PickMaybe(strptr parent, strptr source, bool store, cstring &id) {
    lib_json::FParser parser;
    lib_prefix::ReadSegment(source, parser);
    tempstr type(lib_json::strptr_Get(parser.root_node, "type"));
    vrfy(type != strptr(value_ToCstr(lib_prefix_Segtype_root)) && lib_json::node_GetArray(parser.root_node, "messages"), tempstr()
         << "llt.expr: the segment holds no messages, as a root or a snapshot; + picks messages" << Keyval("segment", source));
    tempstr body;
    body << ",\"from\":";
    lib_json::JsonSerializeString(source, body);
    ind_beg(lib_json::node_c_child_curs, field, *parser.root_node) {
        if (field.value != "type" && field.value != "parents" && field.value != "from") {
            body << ",";
            lib_json::JsonSerialize(&field, body);
        }
    }ind_end;
    return PutSegmentMaybe(GetSegmentText(type, parent, body), parent, store, id);
}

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
tempstr lib_prefix::ResolveExpr(strptr expr, bool store) {
    tempstr ret;
    if (expr != "") {
        ret = lib_prefix::GetNilId();
        ind_beg(algo::Sep_curs, operand, expr, '+') {
            bool first = ind_curs(operand).index == 0;
            vrfy(operand != "", tempstr() << "llt.expr: an operand is empty; + joins two operands" << Keyval("expr", expr));
            bool file = algo::StartsWithQ(operand, "@");
            vrfy(!first || file || algo::FindStr(operand, "..") == -1, tempstr() << "llt.expr: the first operand is the start and names"
                 << " one segment; a range names several" << Keyval("expr", expr));
            algo::StringAry pick;
            if (file) {
                strptr path = algo::RestFrom(operand, 1);
                vrfy(algo::FileQ(path), tempstr() << "llt.expr: no file has this path" << Keyval("path", path) << Keyval("expr", expr));
                tempstr text_id;
                bool ok = lib_prefix::PutTextMaybe(algo::FileToString(path, algo::FileFlags(algo_FileFlags__throw)), store, text_id);
                vrfy(ok, tempstr() << "llt.segment: cannot write" << Keyval("segment", text_id) << Keyval("comment", algo::FromErrno(errno)));
                algo::ary_Alloc(pick) = text_id;
            } else {
                lib_prefix::ResolveRange(operand, pick);
            }
            ind_beg(algo::StringAry_ary_curs, source, pick) {
                if (first) {
                    ret = source;
                } else {
                    tempstr next;
                    bool ok = lib_prefix::PickMaybe(ret, source, store, next);
                    vrfy(ok, tempstr() << "llt.segment: cannot write" << Keyval("segment", next) << Keyval("comment", algo::FromErrno(errno)));
                    ret = next;
                }
            }ind_end;
        }ind_end;
    }
    return ret;
}

// Write the prefix index entry of segment ID, whose own messages are the json
// texts of MESSAGE.  The entry is named by the prefix key of the segment's
// context: BASE, the key of the context before it, or the segment's id for a
// root (empty BASE), gaining each message of MESSAGE.  Two segments with one
// context, which differ by model, share one entry, and the last write wins.
// Return false when the file was not written.
bool lib_prefix::WritePrefixMaybe(strptr base, algo::StringAry &message, strptr id) {
    tempstr key(base != "" ? base : id);
    ind_beg(algo::StringAry_ary_curs, text, message) {
        tempstr next(lib_prefix::GetNextKey(key, text));
        key = next;
    }ind_end;
    tempstr path(GetPrefixPath(key));
    algo::CreateDirRecurse(algo::GetDirName(path), false, 0700);
    return algo::SafeStringToFile(tempstr() << id << "\n", path, 0600, true);
}

// Append to ID the id of each segment of the repo, in the order the folders
// list them.
void lib_prefix::ListSegment(algo::StringAry &id) {
    tempstr dir_pattern;
    dir_pattern << algo::DirFileJoin(lib_prefix::_db.repo_dir, "segment") << "/*";
    ind_beg(algo::Dir_curs, dir, dir_pattern) {
        if (dir.is_dir) {
            ind_beg(algo::Dir_curs, entry, tempstr() << dir.pathname << "/*.json") {
                algo::ary_Alloc(id) << algo::GetFileName(dir.pathname) << algo::StripExt(algo::GetFileName(entry.pathname));
            }ind_end;
        }
    }ind_end;
}

// Append to NAME the name of each ref of the repo, in the order the folders
// list them.  A file or folder whose path makes no ref name, as RefNameQ
// reads it, is passed over.  The walk keeps the folders still to read in an
// array, each as the name prefix its refs share, so a ref name of any depth
// costs no stack.
void lib_prefix::ListRef(algo::StringAry &name) {
    algo::StringAry folder;
    algo::ary_Alloc(folder) = "";
    tempstr top(algo::DirFileJoin(lib_prefix::_db.repo_dir, "ref"));
    for (i64 i = 0; i < algo::ary_N(folder); i++) {
        tempstr prefix(algo::ary_qFind(folder, i));
        ind_beg(algo::Dir_curs, entry, tempstr() << top << "/" << prefix << "*") {
            tempstr ref;
            ref << prefix << entry.filename;
            if (!lib_prefix::RefNameQ(ref)) {
                verblog("lib_prefix.ref_skip" << Keyval("path", entry.pathname));
            } else if (entry.is_dir) {
                algo::ary_Alloc(folder) << ref << "/";
            } else {
                algo::ary_Alloc(name) = ref;
            }
        }ind_end;
    }
}

// True when ref A, NSTEP_A steps above a segment, names it better than ref
// B, NSTEP_B steps above it: fewer steps win, then HEAD, then the lesser
// name, so each segment gets one name whatever order the refs come in.
static bool BetterNameQ(strptr a, u32 nstep_a, strptr b, u32 nstep_b) {
    bool head_a = a == "HEAD";
    bool head_b = b == "HEAD";
    bool ret = nstep_a < nstep_b;
    ret = ret || (nstep_a == nstep_b && head_a && !head_b);
    ret = ret || (nstep_a == nstep_b && head_a == head_b && algo::strptr_Lt(a, b));
    return ret;
}

// Name the segments that ref NAME reaches by parents: the ref's own
// segment is NAME, the one below it NAME~1, and so on.  A segment that holds
// a name at least as good keeps it, and the walk stops there, because the
// chains below a shared segment are shared too, and keep their names the
// same way.
static void NameChain(strptr name) {
    tempstr id(lib_prefix::ReadRef(name));
    u32 nstep = 0;
    bool more = id != "" && !lib_prefix::NilQ(id);
    while (more) {
        lib_prefix::FSegname *segname = lib_prefix::ind_segname_Find(id);
        more = !segname || BetterNameQ(name, nstep, segname->ref, segname->nstep);
        if (more) {
            if (!segname) {
                segname = &lib_prefix::segname_Alloc();
                segname->segment = id;
                lib_prefix::segname_XrefMaybe(*segname);
            }
            segname->ref = name;
            segname->nstep = nstep;
            tempstr parent(lib_prefix::GetParentId(id));
            id = parent;
            nstep++;
            more = id != "";
        }
    }
}

// Return the symbolic name of segment ID: REF when a ref holds it, REF~N when
// it lies N parent steps below the segment of the nearest ref, as
// ResolveRev reads it back to ID, and nil for the id of nil.  Every ref of the
// repo counts, and HEAD when it is detached; an attached HEAD names its ref's
// segments by that ref.  An
// id that no ref reaches comes back as it is.  The first call after a ref
// write names every segment the refs reach, O(those segments); later calls
// are one lookup.
tempstr lib_prefix::GetName(strptr id) {
    if (!lib_prefix::_db.segname_built) {
        lib_prefix::segname_RemoveAll();
        algo::StringAry name;
        lib_prefix::ListRef(name);
        if (lib_prefix::GetHeadTarget() == "") {
            algo::ary_Alloc(name) = "HEAD";
        }
        ind_beg(algo::StringAry_ary_curs, ref, name) {
            NameChain(ref);
        }ind_end;
        lib_prefix::_db.segname_built = true;
    }
    lib_prefix::FSegname *segname = lib_prefix::ind_segname_Find(id);
    tempstr ret;
    if (lib_prefix::NilQ(id)) {
        ret << "nil";
    } else if (!segname) {
        ret << id;
    } else if (segname->nstep == 0) {
        ret << segname->ref;
    } else {
        ret << segname->ref << "~" << segname->nstep;
    }
    return ret;
}
