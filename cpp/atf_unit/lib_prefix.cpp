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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_prefix.cpp -- Unit tests of lib_prefix: segments, refs and prefixes
//

#include "include/algo.h"
#include "include/atf_unit.h"

#include "include/lib_prefix.h"

// Return the json text of a message of role ROLE that holds one text block
// with text TEXT.
static tempstr GetMessage(strptr role, strptr text) {
    tempstr ret;
    ret << "{\"role\":\"" << role << "\",\"content\":[{\"type\":\"text\",\"text\":\"" << text << "\"}]}";
    return ret;
}

// Write the turn of user text USER and reply REPLY, whose parent is PARENT,
// with its prefix index entry under BASE, and return its id.
static tempstr PutTurn(strptr parent, strptr base, strptr user, strptr reply) {
    algo::StringAry message;
    algo::ary_Alloc(message) = GetMessage("user", user);
    algo::ary_Alloc(message) = GetMessage("assistant", reply);
    tempstr body;
    lib_prefix::AppendTurnField("m1", message, body);
    tempstr ret;
    vrfy(lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_turn, parent, body, ret), "cannot write turn");
    vrfy(lib_prefix::WritePrefixMaybe(base, message, ret), "cannot write prefix");
    return ret;
}

// Make a repo for test NAME under temp, and write into it the root r, whose
// system prompt is S; the turn a, whose parent is r; and the turns b and c,
// whose parent is a.  Append the ids r, a, b, c to ID, in that order.
static void MakeStore(strptr name, algo::StringAry &id) {
    tempstr dir(tempstr() << "temp/atf_unit.lib_prefix." << name << "." << getpid());
    algo::RemDirRecurse(dir, true);
    lib_prefix::Init(dir);
    algo::StringAry none;
    tempstr root;
    vrfy(lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_root, "", ",\"system\":[{\"type\":\"text\",\"text\":\"S\"}]", root), "cannot write root");
    vrfy(lib_prefix::WritePrefixMaybe("", none, root), "cannot write prefix");
    algo::ary_Alloc(id) = root;
    algo::ary_Alloc(id) = PutTurn(root, root, "u1", "a1");
    tempstr base(lib_prefix::GetNextKey(lib_prefix::GetNextKey(root, GetMessage("user", "u1")), GetMessage("assistant", "a1")));
    tempstr seg_a(algo::ary_qFind(id, 1));
    algo::ary_Alloc(id) = PutTurn(seg_a, base, "u2", "a2");
    algo::ary_Alloc(id) = PutTurn(seg_a, base, "u3", "a3");
}

// Return the messages of the context of segment ID, each followed by a comma,
// as AppendContext builds them.
static tempstr GetContext(strptr id) {
    tempstr root;
    tempstr root_field;
    tempstr ret;
    lib_prefix::AppendContext(id, root, root_field, ret);
    return ret;
}

// Return the context of the turns whose user texts are the digits of USER,
// each with the reply a and the same digit: "12" gives u1, a1, u2, a2.
static tempstr GetTurnContext(strptr user) {
    tempstr ret;
    for (int i = 0; i < ch_N(user); i++) {
        ret << GetMessage("user", tempstr() << "u" << user[i]) << "," << GetMessage("assistant", tempstr() << "a" << user[i]) << ",";
    }
    return ret;
}

// Write segments, write one again, and read each back:
// 1. Make the store of MakeStore.
// 2. Write turn b again, and check that its id is the same.
// 3. Write a root with the body of turn b and b's parent, and check that its
//    id differs from b's.
// 4. Read r and b, and check that r's type is root, with no parent, and its
//    system prompt; and that b's type is turn, with parent a, model m1 and two
//    messages.
void atf_unit::unittest_lib_prefix_PutGet() {
    algo::StringAry id;
    MakeStore("PutGet", id);
    tempstr parent(algo::ary_qFind(id, 1));
    TESTCMP(PutTurn(parent, "", "u2", "a2"), algo::ary_qFind(id, 2));
    algo::StringAry message;
    algo::ary_Alloc(message) = GetMessage("user", "u2");
    algo::ary_Alloc(message) = GetMessage("assistant", "a2");
    tempstr body;
    lib_prefix::AppendTurnField("m1", message, body);
    tempstr other;
    TESTCMP(lib_prefix::WriteSegmentMaybe(lib_prefix_Segtype_root, parent, body, other), true);
    TESTCMP(other != algo::ary_qFind(id, 2), true);
    lib_json::FParser root;
    lib_prefix::ReadSegment(algo::ary_qFind(id, 0), root);
    TESTCMP(lib_json::strptr_Get(root.root_node, "type"), "root");
    TESTCMP(lib_prefix::GetParent(root.root_node), "");
    tempstr root_field;
    lib_prefix::AppendRootField(root.root_node, root_field);
    TESTCMP(root_field, ",\"system\":[{\"type\":\"text\",\"text\":\"S\"}]");
    lib_json::FParser turn;
    lib_prefix::ReadSegment(algo::ary_qFind(id, 2), turn);
    TESTCMP(lib_json::strptr_Get(turn.root_node, "type"), "turn");
    TESTCMP(lib_prefix::GetParent(turn.root_node), algo::ary_qFind(id, 1));
    TESTCMP(lib_json::strptr_Get(turn.root_node, "model"), "m1");
    lib_json::FNode *list = lib_json::node_GetArray(turn.root_node, "messages");
    TESTCMP(list ? lib_json::c_child_N(*list) : 0, 2);
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}

// Return the error text that resolving revision REV ends with, or an empty
// string when it resolves.
static tempstr GetRevError(strptr rev) {
    tempstr ret;
    try {
        lib_prefix::ResolveRev(rev);
    } catch (algo_lib::ErrorX &x) {
        ret << x.str;
    }
    return ret;
}

// Name segments by refs, ids, id prefixes and parent steps:
// 1. Make the store of MakeStore, and write the turn d, whose parent is c.
//    Move ref x/demo to d.
// 2. Check that x/demo reads d, and that a name with ^ or .. is no ref name.
// 3. Check that x/demo, x/demo^0, x/demo^, x/demo~2 and x/demo~3 resolve to
//    d, d, c, a and r, and that x/demo^2 is refused, since a segment has one
//    parent, as are a ^ and a ~ count past 4294967295.
// 4. Check that the full id of a and its first eight digits resolve to a.
void atf_unit::unittest_lib_prefix_Resolve() {
    algo::StringAry id;
    MakeStore("Resolve", id);
    tempstr seg_d(PutTurn(algo::ary_qFind(id, 3), "", "u4", "a4"));
    TESTCMP(lib_prefix::WriteRefMaybe("x/demo", seg_d), true);
    TESTCMP(lib_prefix::ReadRef("x/demo"), seg_d);
    TESTCMP(lib_prefix::RefNameQ("x/demo^"), false);
    TESTCMP(lib_prefix::RefNameQ("x/a..b"), false);
    TESTCMP(lib_prefix::RefNameQ("x/a.b"), true);
    TESTCMP(lib_prefix::ResolveRev("x/demo"), seg_d);
    TESTCMP(lib_prefix::ResolveRev("x/demo^0"), seg_d);
    TESTCMP(lib_prefix::ResolveRev("x/demo^"), algo::ary_qFind(id, 3));
    TESTCMP(lib_prefix::ResolveRev("x/demo~2"), algo::ary_qFind(id, 1));
    TESTCMP(lib_prefix::ResolveRev("x/demo~3"), algo::ary_qFind(id, 0));
    TESTCMP(algo::StartsWithQ(GetRevError("x/demo^2"), "llt.rev"), true);
    TESTCMP(algo::StartsWithQ(GetRevError("x/demo^4294967296"), "llt.rev"), true);
    TESTCMP(algo::StartsWithQ(GetRevError("x/demo~4294967296"), "llt.rev"), true);
    TESTCMP(lib_prefix::ResolveRev(algo::ary_qFind(id, 1)), algo::ary_qFind(id, 1));
    TESTCMP(lib_prefix::ResolveRev(algo::FirstN(strptr(algo::ary_qFind(id, 1)), 8)), algo::ary_qFind(id, 1));
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}

// Build the context of a turn, and find segments by prefix key:
// 1. Make the store of MakeStore.
// 2. Build the context of c.  Check that the root is r, that the root fields
//    are r's system prompt, and that the messages are a's, then c's, each
//    followed by a comma.
// 3. Check that the prefix key of r reads r, and the key of r with u1 and a1
//    reads a.  Check that a key nobody wrote reads empty.
void atf_unit::unittest_lib_prefix_Prefix() {
    algo::StringAry id;
    MakeStore("Prefix", id);
    tempstr root;
    tempstr root_field;
    tempstr out;
    lib_prefix::AppendContext(algo::ary_qFind(id, 3), root, root_field, out);
    TESTCMP(root, algo::ary_qFind(id, 0));
    TESTCMP(root_field, ",\"system\":[{\"type\":\"text\",\"text\":\"S\"}]");
    TESTCMP(out, GetTurnContext("13"));
    TESTCMP(lib_prefix::ReadPrefix(algo::ary_qFind(id, 0)), algo::ary_qFind(id, 0));
    tempstr key(lib_prefix::GetNextKey(lib_prefix::GetNextKey(algo::ary_qFind(id, 0), GetMessage("user", "u1")), GetMessage("assistant", "a1")));
    TESTCMP(lib_prefix::ReadPrefix(key), algo::ary_qFind(id, 1));
    TESTCMP(lib_prefix::ReadPrefix(lib_prefix::GetNextKey(key, "x")), "");
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}

// Resolve expression EXPR without storing, and return the error text it ends
// with, or an empty string when it resolves.
static tempstr GetExprError(strptr expr) {
    tempstr ret;
    try {
        lib_prefix::ResolveExpr(expr, false);
    } catch (algo_lib::ErrorX &x) {
        ret << x.str;
    }
    return ret;
}

// Pick segments with expressions, in memory and stored, and refuse the bad
// ones:
// 1. Make the store of MakeStore, and move ref x/c to c.
// 2. Check that an empty expression names no segment, and that x/c names c.
// 3. Resolve b+x/c without storing.  Check that it names a copy whose file is
//    missing, of type turn, with parent b and from c, and that its context is
//    a's, b's, then c's messages.
// 4. Resolve b+x/c twice with storing.  Check that both give the copy's id,
//    and that its file exists.
// 5. Resolve b+x/c+x/c.  Check that its parent is the copy of step 3, and
//    that its context ends with c's messages twice.
// 6. Resolve b+r..x/c, a range operand.  Check that its context is a's and
//    b's messages, then a's and c's, the range picked oldest first.
// 7. Write a file that holds goal, and resolve b+@file.  Check that the copy
//    is of type text, with parent b, that its from is a text segment with no
//    parent, and that its context ends with goal as one user message.
// 8. Check that picking the root, b+r or b+..x/c, is refused, and that a
//    range as the first operand, an empty operand, and a ref name with + or a
//    leading @ are each refused.
// 9. Check that nil, nil+nil, nil^0 and the full id of nil name nil, whose
//    name is nil and whose segment has no parent and no context; that the
//    range x/c..nil names no segment; that x/c+nil names c; and that nil^,
//    an id prefix of zeros, and a ref named nil are refused.
// 10. Resolve nil+x/c with storing.  Check that it names a copy of c with no
//    parent and from c, whose context is c's messages alone, and that no
//    segment file and no parent index line holds the id of nil.
// 11. Move ref x/u to nil, an unborn branch.  Check that x/u names nil and
//    that x/u+x/c names the copy of step 10.
void atf_unit::unittest_lib_prefix_Expr() {
    algo::StringAry id;
    MakeStore("Expr", id);
    strptr seg_r = algo::ary_qFind(id, 0);
    strptr seg_b = algo::ary_qFind(id, 2);
    strptr seg_c = algo::ary_qFind(id, 3);
    TESTCMP(lib_prefix::WriteRefMaybe("x/c", seg_c), true);
    TESTCMP(lib_prefix::ResolveExpr("", false), "");
    TESTCMP(lib_prefix::ResolveExpr("x/c", false), seg_c);
    tempstr pick(lib_prefix::ResolveExpr(tempstr() << seg_b << "+x/c", false));
    TESTCMP(algo::FileQ(lib_prefix::GetSegmentPath(pick)), false);
    lib_json::FParser copy;
    lib_prefix::ReadSegment(pick, copy);
    TESTCMP(lib_json::strptr_Get(copy.root_node, "type"), "turn");
    TESTCMP(lib_prefix::GetParent(copy.root_node), seg_b);
    TESTCMP(lib_json::strptr_Get(copy.root_node, "from"), seg_c);
    TESTCMP(GetContext(pick), GetTurnContext("123"));
    TESTCMP(lib_prefix::ResolveExpr(tempstr() << seg_b << "+x/c", true), pick);
    TESTCMP(lib_prefix::ResolveExpr(tempstr() << seg_b << "+x/c", true), pick);
    TESTCMP(algo::FileQ(lib_prefix::GetSegmentPath(pick)), true);
    tempstr twice(lib_prefix::ResolveExpr(tempstr() << seg_b << "+x/c+x/c", false));
    lib_json::FParser second;
    lib_prefix::ReadSegment(twice, second);
    TESTCMP(lib_prefix::GetParent(second.root_node), pick);
    TESTCMP(GetContext(twice), GetTurnContext("1233"));
    tempstr range(lib_prefix::ResolveExpr(tempstr() << seg_b << "+" << seg_r << "..x/c", false));
    TESTCMP(GetContext(range), GetTurnContext("1213"));
    tempstr file(algo::DirFileJoin(lib_prefix::_db.repo_dir, "goal.md"));
    algo::StringToFile("goal", file);
    tempstr goal(lib_prefix::ResolveExpr(tempstr() << seg_b << "+@" << file, false));
    lib_json::FParser goal_copy;
    lib_prefix::ReadSegment(goal, goal_copy);
    TESTCMP(lib_json::strptr_Get(goal_copy.root_node, "type"), "text");
    TESTCMP(lib_prefix::GetParent(goal_copy.root_node), seg_b);
    lib_json::FParser text;
    lib_prefix::ReadSegment(lib_json::strptr_Get(goal_copy.root_node, "from"), text);
    TESTCMP(lib_json::strptr_Get(text.root_node, "type"), "text");
    TESTCMP(lib_prefix::GetParent(text.root_node), "");
    TESTCMP(GetContext(goal), tempstr() << GetTurnContext("12") << GetMessage("user", "goal") << ",");
    TESTCMP(algo::StartsWithQ(GetExprError(tempstr() << seg_b << "+" << seg_r), "llt.expr"), true);
    TESTCMP(algo::StartsWithQ(GetExprError(tempstr() << seg_b << "+..x/c"), "llt.expr"), true);
    TESTCMP(algo::StartsWithQ(GetExprError("..x/c+x/c"), "llt.expr"), true);
    TESTCMP(algo::StartsWithQ(GetExprError("x/c+"), "llt.expr"), true);
    TESTCMP(lib_prefix::RefNameQ("x/a+b"), false);
    TESTCMP(lib_prefix::RefNameQ("@x"), false);
    TESTCMP(lib_prefix::RefNameQ("x/a@b"), true);
    strptr nil = lib_prefix::GetNilId();
    TESTCMP(lib_prefix::ResolveExpr("nil", false), nil);
    TESTCMP(lib_prefix::ResolveExpr("nil+nil", false), nil);
    TESTCMP(lib_prefix::ResolveExpr("nil^0", false), nil);
    TESTCMP(lib_prefix::ResolveExpr(nil, false), nil);
    TESTCMP(lib_prefix::GetName(nil), "nil");
    TESTCMP(lib_prefix::GetParentId(nil), "");
    TESTCMP(GetContext(nil), "");
    algo::StringAry range_nil;
    lib_prefix::ResolveRange("x/c..nil", range_nil);
    TESTCMP(algo::ary_N(range_nil), 0);
    TESTCMP(lib_prefix::ResolveExpr("x/c+nil", false), seg_c);
    TESTCMP(algo::StartsWithQ(GetExprError("nil^"), "llt.rev"), true);
    TESTCMP(algo::StartsWithQ(GetExprError("0000"), "llt.rev"), true);
    TESTCMP(lib_prefix::RefNameQ("nil"), false);
    TESTCMP(lib_prefix::RefNameQ("x/nil"), true);
    tempstr fresh(lib_prefix::ResolveExpr("nil+x/c", true));
    lib_json::FParser fresh_copy;
    lib_prefix::ReadSegment(fresh, fresh_copy);
    TESTCMP(lib_prefix::GetParent(fresh_copy.root_node), "");
    TESTCMP(lib_json::strptr_Get(fresh_copy.root_node, "from"), seg_c);
    TESTCMP(GetContext(fresh), GetTurnContext("3"));
    TESTCMP(algo::FindStr(algo::FileToString(lib_prefix::GetSegmentPath(fresh), algo::FileFlags()), nil), -1);
    TESTCMP(algo::FindStr(algo::FileToString(algo::DirFileJoin(lib_prefix::_db.repo_dir, "index/parent"), algo::FileFlags()), nil), -1);
    TESTCMP(lib_prefix::WriteRefMaybe("x/u", nil), true);
    TESTCMP(lib_prefix::ResolveExpr("x/u", false), nil);
    TESTCMP(lib_prefix::ResolveExpr("x/u+x/c", false), fresh);
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}

// Read a segment that an older llt wrote with two parents:
// 1. Make the store of MakeStore, and write the file of a segment d whose
//    parents are b and c, as an older llt's join wrote it.  Move ref x/d to d.
// 2. Check that d's parent reads as b, that x/d^ names b, and that x/d^2 is
//    refused.
// 3. Check that d's context is a's, b's, then d's own messages, c ignored, and
//    that b's name is x/d~1.
void atf_unit::unittest_lib_prefix_Legacy() {
    algo::StringAry id;
    MakeStore("Legacy", id);
    tempstr seg_d("dddddddddddddddddddddddddddddddddddddddd");
    tempstr text;
    text << "{\"type\":\"turn\",\"parents\":[\"" << algo::ary_qFind(id, 2) << "\",\"" << algo::ary_qFind(id, 3) << "\"]"
         << ",\"model\":\"m1\",\"messages\":[" << GetMessage("user", "u4") << "," << GetMessage("assistant", "a4") << "]}\n";
    tempstr path(lib_prefix::GetSegmentPath(seg_d));
    algo::CreateDirRecurse(algo::GetDirName(path), true, 0700);
    algo::StringToFile(text, path);
    TESTCMP(lib_prefix::WriteRefMaybe("x/d", seg_d), true);
    lib_json::FParser legacy;
    lib_prefix::ReadSegment(seg_d, legacy);
    TESTCMP(lib_prefix::GetParent(legacy.root_node), algo::ary_qFind(id, 2));
    TESTCMP(lib_prefix::ResolveRev("x/d^"), algo::ary_qFind(id, 2));
    TESTCMP(algo::StartsWithQ(GetRevError("x/d^2"), "llt.rev"), true);
    TESTCMP(GetContext(seg_d), GetTurnContext("124"));
    TESTCMP(lib_prefix::GetName(algo::ary_qFind(id, 2)), "x/d~1");
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}

// Return the text of the parent index of the current repo, or an empty string
// when the file is missing.
static tempstr ReadParentIndex() {
    tempstr ret;
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "index/parent"));
    if (algo::FileQ(path)) {
        ret = algo::FileToString(path, algo::FileFlags());
    }
    return ret;
}

// Build the parent index as segments are written, heal a lost one, and write
// it again from the segments:
// 1. Make the store of MakeStore.  Check that index/parent holds one line per
//    segment, in the order of the writes: r alone, then a r, b a and c a.
// 2. Build the copy of c onto b in memory.  Check that its parent is b and
//    that the index holds no line for it.
// 3. Remove the index folder and open the repo again.  Check that the parent
//    of c is a, and that the index now holds c's line alone.
// 4. Write the index again from the segments, and open the repo again.  Check
//    that the index holds four lines and gives each segment its parent.
void atf_unit::unittest_lib_prefix_Index() {
    algo::StringAry id;
    MakeStore("Index", id);
    tempstr seg_r(algo::ary_qFind(id, 0));
    tempstr seg_a(algo::ary_qFind(id, 1));
    tempstr seg_b(algo::ary_qFind(id, 2));
    tempstr seg_c(algo::ary_qFind(id, 3));
    tempstr written;
    written << seg_r << "\n" << seg_a << " " << seg_r << "\n" << seg_b << " " << seg_a << "\n" << seg_c << " " << seg_a << "\n";
    TESTCMP(ReadParentIndex(), written);
    tempstr copy(lib_prefix::ResolveExpr(tempstr() << seg_b << "+" << seg_c, false));
    TESTCMP(lib_prefix::GetParentId(copy), seg_b);
    TESTCMP(ReadParentIndex(), written);
    tempstr dir(lib_prefix::_db.repo_dir);
    algo::RemDirRecurse(algo::DirFileJoin(dir, "index"), true);
    lib_prefix::Init(dir);
    TESTCMP(lib_prefix::GetParentId(seg_c), seg_a);
    TESTCMP(ReadParentIndex(), tempstr() << seg_c << " " << seg_a << "\n");
    TESTCMP(lib_prefix::Reindex(), true);
    lib_prefix::Init(dir);
    tempstr reindex(ReadParentIndex());
    int nline = 0;
    ind_beg(algo::Line_curs, line, reindex) {
        nline += line != "";
    }ind_end;
    TESTCMP(nline, 4);
    TESTCMP(lib_prefix::GetParentId(seg_r), "");
    TESTCMP(lib_prefix::GetParentId(seg_a), seg_r);
    TESTCMP(lib_prefix::GetParentId(seg_b), seg_a);
    TESTCMP(lib_prefix::GetParentId(seg_c), seg_a);
    algo::RemDirRecurse(dir, true);
}

// Write a snapshot segment on a turn, and write its index again from the
// segments:
// 1. Make the store of MakeStore, and write a snapshot whose parent is b,
//    with commit C and dir D.
// 2. Check that the snapshot's type is snapshot, its parent b, and that it
//    names C and D; that index/snapshot holds the line `b <snapshot>`; and
//    that the snapshot's context is b's.
// 3. Remove the index folder and write the indexes again.  Check that
//    index/snapshot holds the same line.
void atf_unit::unittest_lib_prefix_Snapshot() {
    algo::StringAry id;
    MakeStore("Snapshot", id);
    tempstr seg_b(algo::ary_qFind(id, 2));
    tempstr snap;
    TESTCMP(lib_prefix::WriteSnapshotMaybe(seg_b, "C", "D", snap), true);
    lib_json::FParser parser;
    lib_prefix::ReadSegment(snap, parser);
    TESTCMP(lib_json::strptr_Get(parser.root_node, "type"), "snapshot");
    TESTCMP(lib_prefix::GetParent(parser.root_node), seg_b);
    TESTCMP(lib_json::strptr_Get(parser.root_node, "commit"), "C");
    TESTCMP(lib_json::strptr_Get(parser.root_node, "dir"), "D");
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "index/snapshot"));
    tempstr line(tempstr() << seg_b << " " << snap << "\n");
    TESTCMP(algo::FileToString(path, algo::FileFlags()), line);
    TESTCMP(GetContext(snap), GetContext(seg_b));
    tempstr dir(lib_prefix::_db.repo_dir);
    algo::RemDirRecurse(algo::DirFileJoin(dir, "index"), true);
    lib_prefix::Init(dir);
    TESTCMP(lib_prefix::Reindex(), true);
    TESTCMP(algo::FileToString(path, algo::FileFlags()), line);
    algo::RemDirRecurse(dir, true);
}

// Name refs and segments by their short forms, among folders whose names
// share long prefixes:
// 1. Make a store, and set refs a/1234567890abcdef, a/1234567890abXXXX,
//    a/12345678901, a/123456789012, b/1234567890abcdef, c/123456789,
//    x/1111111111aaaa/zzzzzzzzzzzz1 and x/1111111111bbbb/zzzzzzzzzzzz1 to the
//    root.
// 2. Check the short form of each ref: a component is cut past the
//    characters it shares with a sibling, never below 8, and only when the cut
//    and the % are shorter; a name that starts a sibling's stays whole; b's
//    component is cut to 8, since it has no sibling.  Check that RefPatternQ
//    matches each short form with its own ref alone.
// 3. Set ref a/1234567890abXYYY.  Check that a/1234567890abXXXX is now cut
//    past abXX, where it was cut past abX, so a ref write rebuilds the index.
// 4. Check that the root's short id is 8 characters and a %, and that nil's
//    short form is nil.
void atf_unit::unittest_lib_prefix_ShortName() {
    algo::StringAry id;
    MakeStore("ShortName", id);
    tempstr root(algo::ary_qFind(id, 0));
    strptr name[] = {"a/1234567890abcdef", "a/1234567890abXXXX", "a/12345678901", "a/123456789012",
                     "b/1234567890abcdef", "c/123456789", "x/1111111111aaaa/zzzzzzzzzzzz1", "x/1111111111bbbb/zzzzzzzzzzzz1"};
    strptr shortname[] = {"a/1234567890abc%", "a/1234567890abX%", "a/12345678901", "a/123456789012",
                          "b/12345678%", "c/123456789", "x/1111111111a%/zzzzzzzz%", "x/1111111111b%/zzzzzzzz%"};
    for (int i = 0; i < 8; i++) {
        TESTCMP(lib_prefix::WriteRefMaybe(name[i], root), true);
    }
    algo::StringAry all;
    lib_prefix::ListRef(all);
    for (int i = 0; i < 8; i++) {
        tempstr got(lib_prefix::GetShortRef(name[i]));
        TESTCMP(got, shortname[i]);
        int nmatch = 0;
        ind_beg(algo::StringAry_ary_curs, other, all) {
            nmatch += lib_prefix::RefPatternQ(got, other);
        }ind_end;
        TESTCMP(nmatch, 1);
    }
    TESTCMP(lib_prefix::WriteRefMaybe("a/1234567890abXYYY", root), true);
    TESTCMP(lib_prefix::GetShortRef("a/1234567890abXXXX"), "a/1234567890abXX%");
    TESTCMP(lib_prefix::GetShortId(root), tempstr() << algo::FirstN(strptr(root), 8) << "%");
    TESTCMP(lib_prefix::GetShortId(lib_prefix::GetNilId()), "nil");
    algo::RemDirRecurse(lib_prefix::_db.repo_dir, true);
}
