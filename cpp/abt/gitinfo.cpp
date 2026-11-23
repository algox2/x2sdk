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
// Target: abt (exe) -- Algo Build Tool - build & link C++ targets
// Exceptions: NO
// Source: cpp/abt/gitinfo.cpp
//
// abt stamps each binary with its commit and build moment as build/gitinfo.h.  The files
// are rewritten only when the identity fields change, read back from build/gitinfo.ssim.

#include "include/algo.h"
#include "include/abt.h"
#include "include/lib_git.h"

// Write build/gitinfo.ssim and build/gitinfo.h, the dev.gitinfo tuple that gitinfo_Get()
// returns; run before the header scan.  SOURCE_DATE_EPOCH sets the build moment; -gitinfo prints only.
void abt::WriteGitinfo() {
    dev::Gitinfo tree = lib_git::GetTreeGitinfo(abt::_db.cmdline.in);
    dev::Gitinfo gitinfo;
    gitinfo.gitinfo = ch_N(tree.gitinfo) ? tempstr() << tree.gitinfo << ".abt" : tempstr("unversioned");
    gitinfo.gitref  = tree.gitref;
    gitinfo.commitdate = tree.commitdate;
    gitinfo.package = abt::_db.cmdline.package;
    tempstr ssimpath("build/gitinfo.ssim");
    dev::Gitinfo prev;
    bool same = dev::Gitinfo_ReadStrptrMaybe(prev, FileToString(ssimpath, algo::FileFlags()))
        && prev.gitinfo == gitinfo.gitinfo
        && prev.gitref == gitinfo.gitref
        && prev.commitdate == gitinfo.commitdate
        && prev.package == gitinfo.package;
    if (abt::_db.cmdline.gitinfo) {
        cstring row;
        dev::Gitinfo_Print(gitinfo, row);
        prlog(row);
    } else if (!same) {
        // Round to the second, because the nanoseconds of a build's start are noise.  A
        // build that must come out the same twice names its moment in SOURCE_DATE_EPOCH, in
        // unix seconds.
        strptr epoch(getenv(algo_lib::dev_envvar_SOURCE_DATE_EPOCH));
        algo::UnTime now(algo::CurrUnTime());
        i64 sec = 0;
        algo::StringIter iter(epoch);
        // a malformed value would stamp 1970 or a cut time, so it stops the build
        vrfy(elems_N(epoch) == 0 || (algo::TryParseI64(iter, sec) && iter.EofQ() && sec >= 0), tempstr()<<"abt.bad_source_date_epoch"
             <<Keyval("SOURCE_DATE_EPOCH",epoch)
             <<Keyval("comment","SOURCE_DATE_EPOCH must be unix seconds"));
        gitinfo.builddate = elems_N(epoch) > 0
            ? algo::UnTime(sec * algo::UNTIME_PER_SEC)
            : algo::UnTime(now.value / algo::UNTIME_PER_SEC * algo::UNTIME_PER_SEC);
        cstring tuple;
        dev::Gitinfo_Print(gitinfo, tuple);
        // -package accepts any tag, so write the tuple as a quoted C++ literal.
        cstring literal;
        strptr_PrintCpp(tuple, literal);
        cstring text;
        algo_lib::Replscope R;
        Set(R, "$literal", literal);
        Ins(&R, text, "// Build identity stamped by abt.  A build product, not a source file.");
        Ins(&R, text, "#define ALGO_GITINFO $literal");
        tempstr hdrpath("build/gitinfo.h");
        algo::CreateDirRecurse("build", false);
        StringToFile(tempstr() << tuple << eol, ssimpath, algo::FileFlags());
        StringToFile(text, hdrpath, algo::FileFlags());
        if (FileToString(hdrpath, algo::FileFlags()) != text) {
            prerr("abt.gitinfo_write"<<Keyval("path",hdrpath)<<Keyval("comment","cannot stamp the build identity"));
            algo_lib::_db.exit_code = 1;
        }
    }
}
