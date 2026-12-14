// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Target: abt (exe) -- Algo Build Tool - build & link C++ targets
// Exceptions: NO
// Header: include/abt.h -- Main header
//

#include "include/algo.h"
#include "include/gen/abt_gen.h"
#include "include/gen/abt_gen.inl.h"

namespace abt { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/abt/build.cpp -- Build dag execution
    //
    abt::FSyscmd* NewCmd(abt::FSyscmd *start, abt::FSyscmd *end);

    // Run the commands of the build, at most -maxjobs at a time, and fail when one fails.
    // Among the ready commands abt starts the one with the highest rank first, so the
    // longest remaining path, such as the target holding the largest source, starts first.
    void Main_Build();

    // -------------------------------------------------------------------
    // cpp/abt/disas.cpp -- Disassemble
    //

    // Show the disassembly of functions matching _db.cmdline.disas in all selected
    // targets and build directories.
    void Main_Disas();

    // -------------------------------------------------------------------
    // cpp/abt/gitinfo.cpp
    //

    // Write build/gitinfo.ssim and build/gitinfo.h, the dev.gitinfo tuple that gitinfo_Get()
    // returns; run before the header scan.  SOURCE_DATE_EPOCH sets the build moment; -gitinfo prints only.
    void WriteGitinfo();

    // -------------------------------------------------------------------
    // cpp/abt/main.cpp -- Algo Build Tool - Main file
    //
    bool HeaderExtQ(strptr ext);

    // Access cached 'stat' results for FNAME
    abt::FFilestat &GetFilestat(strptr fname);

    // Return the dev.Syscmd heap key of CMD, nprereq then syscmd, which abt.FSyscmd
    // inherits from dev.Syscmd.  abt orders its heap by abt.FSyscmd.schedkey and never calls it.
    //     (user-implemented function, prototype is in amc-generated header)
    // i64 execkey_Get(abt::FSyscmd &cmd);

    // True when TARGSRC is a file that the compiler takes: a C or C++ source or a
    // Windows resource script.  A header reaches the compiler through an #include, and
    // a source in another language is built by its own toolchain.
    bool SourceQ(abt::FTargsrc &targsrc);

    // Return true when the pass BUILDDIR is running builds TARGET (Main_MarkPass).
    bool InPassQ(abt::FBuilddir &builddir, abt::FTarget &target);

    // Return the directory where the pass BUILDDIR is running writes its objects,
    // archives and links: the build directory, or its so/ for the so pass.
    tempstr GetPassDir(abt::FBuilddir &builddir);

    // Compute the object key of SOURCE by replacing path separators with '.', so
    // cpp/abt/main.cpp becomes cpp.abt.main.cpp.
    tempstr GetObjkey(strptr source);

    // Compute the object pathname from the path of BUILDDIR, the objkey of SRCFILE and
    // the extension.
    tempstr GetObjpath(abt::FBuilddir &builddir, abt::FSrcfile &srcfile);
    void DeleteFileV(strptr path);
    tempstr GetOutfile(abt::FBuilddir &builddir, abt::FTarget &target);
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:abt

    // -------------------------------------------------------------------
    // cpp/abt/ood.cpp
    //

    // Compute the cumulative modification timestamps SRCFILE.CUM_MODTIME and
    // TARGET.CUM_MODTIME.
    void ComputeTimestamps();

    // Recalculate SRCFILE.OOD, TARGET.OOD and TARGET.OUT_MODTIME for the pass of BUILDDIR,
    // and report how many of the pass's sources and targets are out of date.
    void ComputeOod(abt::FBuilddir &builddir);

    // -------------------------------------------------------------------
    // cpp/abt/opt.cpp -- Calculate compiler options
    //

    // Return the -D options, each with a leading space, that announce to the compiler every
    // optional need of TARGET, or a dependency, that the platform of BUILDDIR provides.
    tempstr GetSyslibDefines(abt::FBuilddir &builddir, abt::FTarget &target);

    // Return the compile options, each with a leading space, that pkg-config gave for every
    // system library that TARGET or a dependency needs on the platform of BUILDDIR.
    tempstr GetSyslibCflags(abt::FBuilddir &builddir, abt::FTarget &target);

    // Return the link directories, each with a leading space, that pkg-config gave for the
    // system libraries of TARGET on BUILDDIR's platform; the link command puts them first.
    // The linker takes the first library of a name it finds, so with a LINK row of
    // -L /opt/homebrew/lib ahead, libssl could come from another installation than its headers.
    tempstr GetSyslibLibdir(abt::FBuilddir &builddir, abt::FTarget &target);

    // Whether the dev.tool_opt row TOOL_OPT covers the compile of SRCFILE of TARGET in
    // BUILDDIR: its builddir part matches BUILDDIR, its type fits the file's language, and
    // its target part matches the name of TARGET or the path of SRCFILE.  A target name
    // holds no '/', so a part with one names source files (cpp/gen/command_gen%).  A PCH
    // row covers a C++ source in every cache mode; EvalSrcfileCmdline adds it only under
    // gcache, and the include scan counts its header always.
    bool ToolOptAppliesQ(abt::FBuilddir &builddir, abt::FTarget &target, abt::FSrcfile &srcfile, abt::FToolOpt &tool_opt);

    // Return the command line that compiles SRCFILE of TARGET in BUILDDIR: the compiler, then
    // each dev.tool_opt option that covers it (ToolOptAppliesQ).  A PCH option goes only on
    // a compile gcache runs, the one place its precompiled header pays; a build without
    // gcache (the bootstrap scripts, ccache, -cache:none) parses each source's own includes.
    tempstr EvalSrcfileCmdline(abt::FBuilddir &builddir, abt::FTarget &target, abt::FSrcfile &srcfile);

    // Return the dev.syslibuname row that says how BUILDDIR's platform provides the library
    // TARGSYSLIB names, or NULL when the platform or this host lacks it (FSyslibuname.missing).
    abt::FSyslibuname *FindSyslibuname(abt::FBuilddir &builddir, abt::FTargsyslib &targsyslib);

    // Return the object file and library pathnames of target TARGET in OBJS and LIBS.  A
    // system library that TARGET or a dependency needs is linked under the name the
    // platform of BUILDDIR gives it, and is skipped when the platform's C library holds it.
    // Every library dependency follows once more in topological order (TopoLibs).  A list
    // that holds algo_lib names it once more after every library archive and before
    // the system libraries: the generated code and algo_lib depend on each other, and an
    // algo_lib object that only this last copy supplies (algo's uuid.o) may need a system
    // library (uuid), which the linker resolves only to its right.
    void DepsObjList(abt::FBuilddir &builddir, abt::FTarget &target, cstring &objs, cstring &libs);
    tempstr EvalLinkCmdline(abt::FBuilddir &builddir, abt::FTarget &target);

    // -------------------------------------------------------------------
    // cpp/abt/scan.cpp
    //

    // This function always scans the entire graph of all sources
    void ScanSrcfile();
}
