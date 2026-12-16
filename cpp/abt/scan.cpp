// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Source: cpp/abt/scan.cpp
//

#include "include/algo.h"
#include "include/abt.h"

// -----------------------------------------------------------------------------

static tempstr RemoveDots(strptr path_) {
    tempstr path(path_);
    int i=-1;
    while ((i = FindStr(path,"/../")) !=-1) {
        path = DirFileJoin(Pathcomp(ch_FirstN(path,i),"/RL"), ch_RestFrom(path,i+4));
    }
    return path;
}

// -----------------------------------------------------------------------------

// Locate the file INCL for source file SRCFILE and return its record, possibly NULL.
// IS_SYS says the file was included with <>, so the system include path applies.
static abt::FInclude *FindInclude(abt::FSrcfile &srcfile, strptr incl, bool is_sys) {
    strptr dir = GetDirName(srcfile.srcfile);
    tempstr fname(incl);
    bool existed = abt::ind_srcfile_Find(incl);
    bool found = existed || abt::GetFilestat(incl).exists;

    // try path relative to source file
    if (!found) {
        fname = RemoveDots(DirFileJoin(dir,incl));
        found = abt::GetFilestat(fname).exists;
    }
    if (!found && is_sys) {
        ind_beg(algo::StringAry_ary_curs,sysincl,abt::_db.sysincl) {
            fname = tempstr() << sysincl << algo::MaybeDirSep << incl;
            found = abt::GetFilestat(fname).exists;
            if (found) {
                break;
            }
        }ind_end;
    }
    tempstr include_key =tempstr()<<srcfile.srcfile<<":"<<fname;
    abt::FInclude *include = abt::ind_include_Find(include_key);// include -- relation on two srcfiles
    if (found && !include) {
        abt::ind_srcfile_GetOrCreate(fname); // create missing srcfile
        include          = &abt::include_Alloc();
        include->include = include_key;
        include->sys     = is_sys;
        include_XrefMaybe(*include);
    }
    return include;
}

// -----------------------------------------------------------------------------

// Build a global list of system include paths from the first selected builddir.
// Different builddirs could have different sysincls, which has not mattered in
// practice.
static void ComputeSysincl() {
    bool success=false;
    ind_beg(abt::_db_builddir_curs,builddir,abt::_db) if (builddir.select) {
        // The command line that returns this machine's system include paths.
        tempstr text;
        if (compiler_Get(builddir) == dev_Compiler_compiler_cl) {
            text = tempstr() << "#include <...>\n"
                             << algo::SysEval("cygpath -u -p \"\\$INCLUDE\"",FailokQ(true))
                             << "\n"
                             << "End of search list\n";
        } else {
            tempstr cmd;
            cmd << compiler_Get(builddir) << " -x c++ -E -v - </dev/null 2>&1";
            text = SysEval(cmd,FailokQ(true));
        }
        // parse it for the paths...
        bool inside = false;
        ind_beg(Line_curs,line,text) {
            if (StartsWithQ(line, "#include <...>")) {
                inside = true;
            }
            if (StartsWithQ(line, "End of search list")) {
                inside = false;
                success = true;
            }
            strptr path = Trimmed(line);
            if (inside && abt::
                GetFilestat(path).isdir) {
                ary_Alloc(abt::_db.sysincl) = Trimmed(path);
            }
        }ind_end;
        vrfy(success,
             tempstr("abt.sysincl_warning")
             <<Keyval("compiler",compiler_Get(builddir))
             <<Keyval("comment", "cannot compute list of system include paths"));
        // #AL# compute the system includes once!
        break;
    }ind_end;
}

// -----------------------------------------------------------------------------

static void ScanHeaders(abt::FSrcfile *srcfile) {
    algo_lib::MmapFile file;
    MmapFile_Load(file,srcfile->srcfile);
    u64 bytes_not_scanned = 0;
    u64 bytes_total = file.text.n_elems;
    ind_beg(Line_curs, curs, file.text) {
        algo::StringIter line(curs);
        if (SkipChar(line, '#')) {
            bool is_include = SkipStrptr(line.Ws(), "include");
            bool is_quote = SkipChar(line.Ws(), '\"');
            bool is_sys   = SkipChar(line.Ws(), '<');
            is_include = is_include && (is_quote || is_sys);
            if (is_include && !is_sys) {
                strptr incl(GetTokenChar(line, is_quote ? '\"' : '>'));
                int lineno = ind_curs(curs).i + 1;
                abt::FInclude *include = FindInclude(*srcfile,incl,is_sys);
                if (!include && !is_sys) {
                    prerr(srcfile->srcfile<<":"<<lineno<<": abt can't find "<<incl);
                    algo_lib::_db.exit_code++;
                }
            }
        } else if (SkipStrptr(line, "//#pragma endinclude")) {
            bytes_not_scanned += file.text.n_elems - (curs.elems-file.text.elems);
            // Stop at a hint that no further includes will occur, which saves page faults.  Only
            // headers can do this, because otherwise the line count is off.
            break;
        }
    }ind_end;
    verblog("abt.scanfile"
            <<Keyval("srcfile",srcfile->srcfile)
            <<Keyval("bytes_n", bytes_total)
            <<Keyval("bytes_not_scanned", bytes_not_scanned));
}

// -----------------------------------------------------------------------------

// Record each forced include, a dev.tool_opt option -include <header>, as an include of
// every source the option reaches under the first selected builddir, as ComputeSysincl
// does, so an object dates against the header and abt -listincl names the site.
static void ScanForcedInclude() {
    abt::FBuilddir *builddir = NULL;
    ind_beg(abt::_db_builddir_curs,cur,abt::_db) if (cur.select) {
        builddir = &cur;
        break;
    }ind_end;
    ind_beg(abt::_db_tool_opt_curs, tool_opt, abt::_db) if (builddir && StartsWithQ(opt_Get(tool_opt),"-include ")) {
        strptr incl = Trimmed(ch_RestFrom(opt_Get(tool_opt),ch_N(strptr("-include "))));
        ind_beg(abt::_db_targsrc_curs, targsrc, abt::_db) if (abt::SourceQ(targsrc)) {
            abt::FSrcfile *srcfile = abt::ind_srcfile_Find(src_Get(targsrc));
            if (srcfile && abt::ToolOptAppliesQ(*builddir,*targsrc.p_target,*srcfile,tool_opt)) {
                abt::FInclude *include = FindInclude(*srcfile,incl,false);
                if (!include) {
                    prerr("abt.forced_include"
                          <<Keyval("tool_opt",tool_opt.tool_opt)
                          <<Keyval("srcfile",srcfile->srcfile)
                          <<Keyval("comment","the header of -include does not exist"));
                    algo_lib::_db.exit_code++;
                }
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// This function always scans the entire graph of all sources
void abt::ScanSrcfile() {
    if (abt::_db.cmdline.printcmd || abt::_db.cmdline.jcdb!="") {
        // A bootstrap file does not need the target compiler to be present.
    } else {
        ComputeSysincl();
    }

    // walk over target sources; each file corresponds to a single file; create Srcfile records
    ind_beg(abt::_db_targsrc_curs, targsrc, abt::_db) {
        if (SourceQ(targsrc)) {
            tempstr pathname(src_Get(targsrc));
            vrfy(abt::GetFilestat(pathname).exists, tempstr()
                 <<Keyval("src",src_Get(targsrc))
                 <<Keyval("comment","file not found"));
            abt::FSrcfile& src_rec = abt::ind_srcfile_GetOrCreate(pathname);
            src_rec.p_target = targsrc.p_target;
            c_srcfile_Insert(*targsrc.p_target, src_rec);
        }
    }ind_end;

    ScanForcedInclude();

    // Read headers recursively for each srcfile; they become Srcfiles unconnected to the
    // target.  Compute the mod time of each srcfile.
    while(abt::FSrcfile *srcfile = abt::zs_srcfile_read_First()) {
        srcfile->objkey = abt::GetObjkey(srcfile->srcfile);
        // read file, scan includes
        ScanHeaders(srcfile);
        abt::zs_srcfile_read_RemoveFirst();
    }
}
