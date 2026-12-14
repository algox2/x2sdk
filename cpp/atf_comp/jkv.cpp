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
// Target: atf_comp (exe) -- Component test runner: spawn processes and diff the log against a reference
// Exceptions: yes
// Source: cpp/atf_comp/jkv.cpp
//

#include "include/algo.h"
#include "include/atf_comp.h"

void atf_comp::comptest_jkv_ArrayFill() {
    atf_comp::ProcStart("$bindir/jkv /dev/null -r -- a.b.c-0:true -10:false");
}

void atf_comp::comptest_jkv_ReverseSmoke() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/jkv - -r");
    atf_comp::ProcWrite(proc, "A.B::C");
    atf_comp::ProcWrite(proc, "A.D:true");
    atf_comp::ProcWrite(proc, "A.E:false");
    atf_comp::ProcWrite(proc, "A.F:null");
    atf_comp::ProcWrite(proc, "");
    atf_comp::ProcWrite(proc, "A.G-0:0.1");
    atf_comp::ProcWrite(proc, "A.G-1:0.2");
    atf_comp::ProcWrite(proc, "A.G-2:0.3");
    atf_comp::ProcWrite(proc, "A.H:{}");
    atf_comp::ProcWrite(proc, "A.I:0.33");
}

// Ask jkv to write $tempdir/notadir/out.json, where a regular file stands in place
// of the parent directory, and check that jkv names the file and the errno and exits
// non-zero.
// A tool that writes its output file has to check the write, or a full disk leaves no
// output while the tool reports success.  The blocking file fails the write under any
// filesystem state or privilege level.
void atf_comp::comptest_jkv_WriteFail() {
    algo::StringToFile("", atf_comp::TempPath("notadir"));
    atf_comp::ProcStart("$bindir/jkv -write -file:$tempdir/notadir/out.json -kv:a:1");
}

// Run jkv in the tempdir, which holds no data/ directory, and check that it
// converts a json file there to key-value lines and exits 0.
// jkv reads no ssim data, so it runs from any directory.
void atf_comp::comptest_jkv_AnyDir() {
    algo::StringToFile("{\"a\":{\"b\":1}}", atf_comp::TempPath("in.json"));
    atf_comp::ProcStart("cd $tempdir && $topdir/$bindir/jkv in.json");
}

// Give jkv key-values whose values are not json, and check that it refuses each:
// 1. Run jkv -r with a:blah, a bare word, on the command line, and check that it
//    exits 1 naming jkv.badval and the key-value.
// 2. Run jkv -r with a:1x, a number with text after it, and check the same.
// 3. Feed jkv -r a file whose second line has no colon, and check the same.
void atf_comp::comptest_jkv_BadValue() {
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r a:blah b:1"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r a:1x"), 1);
    algo::StringToFile("a:1\nb\n", atf_comp::TempPath("in.kv"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv -r $tempdir/in.kv"), 1);
}

// Print field names that hold path characters, and nested arrays, and read
// them back:
// 1. Write a json file with the field names Content-Type, x.y, a:b, q"r, -n
//    and the empty name, and an array nested in an array.
// 2. Run jkv on the file, and check that each such name prints as a json
//    string and the nested array prints one index per level.
// 3. Feed that output to jkv -r, and check that the json it prints equals the
//    file's own.
// 4. Run jkv -r on key-values that continue a quoted path with ., - and an
//    empty key, and check the json it builds.
// 5. Run jkv -r on a quoted name with a bad escape, one with text after its
//    closing quote, and one that no quote closes, and check that jkv refuses
//    each.
void atf_comp::comptest_jkv_FieldName() {
    algo::StringToFile("{\"h\":{\"Content-Type\":\"a/b\",\"x.y\":1,\"\":2,\"a:b\":[[1,2],{\"q\\\"r\":3}],\"-n\":null,\"plain\":\"s\"}}"
                       , atf_comp::TempPath("in.json"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv $tempdir/in.json"));
    tempstr orig = atf_comp::ProcEval("$bindir/jkv $tempdir/in.json -output:json -pretty:0");
    tempstr back = atf_comp::ProcEval("$bindir/jkv $tempdir/in.json | $bindir/jkv -r - -pretty:0");
    atf_comp::Check("round_trip", orig == back ? "same" : "differs");
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r -pretty:0 -- 'h.\"C-T\"-0-0:1' :2 -2::z '.\"x.y\":3'"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r -- 'h.\"\\q\":1'"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r -- 'h.\"a\"b:1'"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r -- 'h.\"x:1'"), 1);
}

void atf_comp::comptest_jkv_Smoke() {
    atf_comp::FProc &proc = atf_comp::ProcStart("$bindir/jkv -");
    atf_comp::ProcWrite(proc, "{ \"A\": { \"B\": \"C\", \"D\": true, \"E\": false, \"F\": null, \"G\": [0.1, 0.2, 0.3], \"H\": {}, \"I\": 0.33 } }");
}

// Print long multi-line strings as heredocs and read them back, and check
// which strings keep the escaped form:
// 1. Write a json file whose field a is a string of four lines over 500
//    bytes, one line being EOF and the last empty, field b a short string of
//    three lines, and field c a long string with a carriage return.
// 2. Run jkv on the file, and check that a prints as a heredoc ended by EOF1,
//    and b and c print escaped after ::.
// 3. Feed that output to jkv -r, and check that the json it prints equals the
//    file's own.
// 4. Feed jkv -r a heredoc that no line ends, and check that jkv refuses it.
// 5. Pass jkv a command-line string of two lines and a command-line heredoc,
//    and check that each keeps all its lines.
void atf_comp::comptest_jkv_Heredoc() {
    tempstr x(algo::strptr("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"));
    tempstr line_x;
    tempstr line_y;
    for (int i = 0; i < 6; i++) {
        line_x << x;
        line_y << "y" << x;
    }
    tempstr json;
    json << "{\"a\":\"" << line_x << "\\nEOF\\n" << line_y << "\\n\""
         << ",\"b\":\"one\\ntwo\\nthree\""
         << ",\"c\":\"" << line_x << "\\r\\n" << line_y << "\\r\\nz\"}";
    algo::StringToFile(json, atf_comp::TempPath("in.json"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv $tempdir/in.json"));
    tempstr orig = atf_comp::ProcEval("$bindir/jkv $tempdir/in.json -output:json -pretty:0");
    tempstr back = atf_comp::ProcEval("$bindir/jkv $tempdir/in.json | $bindir/jkv -r - -pretty:0");
    atf_comp::Check("round_trip", orig == back ? "same" : "differs");
    algo::StringToFile("a:<<EOF\nnever ended\n", atf_comp::TempPath("open.kv"));
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv -r $tempdir/open.kv"), 1);
    atf_comp::ProcWait(atf_comp::ProcStart("$bindir/jkv /dev/null -r -pretty:0 -- $$'f::line1\\nline2' $$'t:<<EOF\\nx\\ny\\nEOF'"));
}
