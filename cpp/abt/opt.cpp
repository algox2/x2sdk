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
// Source: cpp/abt/opt.cpp -- Calculate compiler options
//

#include "include/abt.h"

// -----------------------------------------------------------------------------

// Return the macro that announces SYSLIB to the compiler: rdmacm becomes
// ALGO_SYSLIB_RDMACM, with every character that is no letter or digit made an
// underscore.
static tempstr SyslibMacro(strptr syslib) {
    tempstr ret("ALGO_SYSLIB_");
    for (int i = 0; i < syslib.n_elems; i++) {
        char c = syslib[i];
        ret << char(isalnum(u8(c)) ? algo::ToUpper(c) : '_');
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the -D options, each with a leading space, that announce to the compiler every
// optional need of TARGET, or a dependency, that the platform of BUILDDIR provides.
tempstr abt::GetSyslibDefines(abt::FBuilddir &builddir, abt::FTarget &target) {
    tempstr ret;
    ind_beg(abt::target_c_alldep_curs, dep, target) {
        ind_beg(abt::target_c_targsyslib_curs, targsyslib, dep) if (targsyslib.optional && abt::FindSyslibuname(builddir, targsyslib)) {
            tempstr define;
            define << " -D" << SyslibMacro(syslib_Get(targsyslib));
            if (algo::FindStr(ret, tempstr() << define << " ") == -1 && !EndsWithQ(ret, define)) {
                ret << define;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the compile options, each with a leading space, that pkg-config gave for every
// system library that TARGET or a dependency needs on the platform of BUILDDIR.
tempstr abt::GetSyslibCflags(abt::FBuilddir &builddir, abt::FTarget &target) {
    tempstr ret;
    ind_beg(abt::target_c_alldep_curs, dep, target) {
        ind_beg(abt::target_c_targsyslib_curs, targsyslib, dep) {
            abt::FSyslibuname *syslibuname = abt::FindSyslibuname(builddir, targsyslib);
            if (syslibuname && ch_N(syslibuname->cflags) && algo::FindStr(ret, syslibuname->cflags) == -1) {
                ret << " " << syslibuname->cflags;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the link directories, each with a leading space, that pkg-config gave for the
// system libraries of TARGET on BUILDDIR's platform; the link command puts them first.
// The linker takes the first library of a name it finds, so with a LINK row of
// -L /opt/homebrew/lib ahead, libssl could come from another installation than its headers.
tempstr abt::GetSyslibLibdir(abt::FBuilddir &builddir, abt::FTarget &target) {
    tempstr ret;
    ind_beg(abt::target_c_alldep_curs, dep, target) {
        ind_beg(abt::target_c_targsyslib_curs, targsyslib, dep) {
            abt::FSyslibuname *syslibuname = abt::FindSyslibuname(builddir, targsyslib);
            if (syslibuname && syslibuname->lib != "" && ch_N(syslibuname->libdir) && algo::FindStr(ret, syslibuname->libdir) == -1) {
                ret << " " << syslibuname->libdir;
            }
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Whether the dev.tool_opt row TOOL_OPT covers the compile of SRCFILE of TARGET in
// BUILDDIR: its builddir part matches BUILDDIR, its type fits the file's language, and
// its target part matches the name of TARGET or the path of SRCFILE.  A target name
// holds no '/', so a part with one names source files (cpp/gen/command_gen%).  A PCH
// row covers a C++ source in every cache mode; EvalSrcfileCmdline adds it only under
// gcache, and the include scan counts its header always.
bool abt::ToolOptAppliesQ(abt::FBuilddir &builddir, abt::FTarget &target, abt::FSrcfile &srcfile, abt::FToolOpt &tool_opt) {
    bool c_file = ext_Get(srcfile) =="c";
    bool cpp_file = (ext_Get(srcfile) =="cpp" || ext_Get(srcfile) =="cc" )   ;
    bool hpp_file = ext_Get(srcfile) == "hpp";
    bool rc_file = ext_Get(srcfile) == "rc";
    bool scope = Regx_Match(tool_opt.regx_target,target.target)
        || Regx_Match(tool_opt.regx_target,srcfile.srcfile);
    bool ok = false;
    if (Regx_Match(tool_opt.regx_opt,builddir.builddir) && scope) {
        if (opt_type_Get(tool_opt) == dev_opt_type_CPP || opt_type_Get(tool_opt) == dev_opt_type_PCH) {
            ok = cpp_file;
        } else if (opt_type_Get(tool_opt) == dev_opt_type_C) {
            ok = c_file;
        } else if (opt_type_Get(tool_opt) == dev_opt_type_CC) {
            ok = cpp_file || c_file || hpp_file;
        } else if (opt_type_Get(tool_opt) == dev_opt_type_HPP) {
            ok = hpp_file;
        } else if (opt_type_Get(tool_opt) == dev_opt_type_RC) {
            ok = rc_file;
        } else if (opt_type_Get(tool_opt) == dev_opt_type_SOCC) {
            // an object of the so pass, which links into a shared object
            ok = builddir.so && (cpp_file || c_file || hpp_file);
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Return the command line that compiles SRCFILE of TARGET in BUILDDIR: the compiler, then
// each dev.tool_opt option that covers it (ToolOptAppliesQ).  A PCH option goes only on
// a compile gcache runs, the one place its precompiled header pays; a build without
// gcache (the bootstrap scripts, ccache, -cache:none) parses each source's own includes.
tempstr abt::EvalSrcfileCmdline(abt::FBuilddir &builddir, abt::FTarget &target, abt::FSrcfile &srcfile) {
    tempstr out;
    algo_lib::Replscope &R = builddir.R;
    // Detect source file language here
    bool c_file = ext_Get(srcfile) =="c";
    bool cpp_file = (ext_Get(srcfile) =="cpp" || ext_Get(srcfile) =="cc" )   ;
    bool hpp_file = ext_Get(srcfile) == "hpp";
    bool rc_file = ext_Get(srcfile) == "rc";
    if (rc_file) {
        out << builddir.p_compiler->rc;
    } else {
        if (abt::_db.gcache) {
            out << "gcache ";
            if (algo_lib::_db.cmdline.verbose>1) {
                out << " -v:"<<int(algo_lib::_db.cmdline.verbose-1);
            }
            if (cache_GetEnum(_db.cmdline) == command_abt_cache_gcache_force) {
                out << " -force";
            }
            out << " -- ";
        } else if (abt::_db.ccache) {
            out << "ccache ";
        }
        out << compiler_Get(builddir);
    }
    // Collect compiler options from the tool_opt table.  Ideally ALL options come from
    // tool_opt, but negative regexes are a problem.
    ind_beg(abt::_db_tool_opt_curs, tool_opt,abt::_db) if (abt::ToolOptAppliesQ(builddir,target,srcfile,tool_opt)
                                                           && (opt_type_Get(tool_opt) != dev_opt_type_PCH || abt::_db.gcache)) {
        out << " " << Subst(R,opt_Get(tool_opt));
    }ind_end;

    // the needs the platform meets, which a source with a second body tests
    if (c_file || cpp_file || hpp_file) {
        out << abt::GetSyslibDefines(builddir, target);
        out << abt::GetSyslibCflags(builddir, target);
    }

    // tool_opt cannot do this: re-enable color output, which a parallel build squashes
    // because output goes to a temp file.
    if (c_file || cpp_file || hpp_file) {
        if (compiler_Get(builddir) == dev_Compiler_compiler_gPP && _db.tty) {
            out << " -fdiagnostics-color=always";
        }
    }
    return out;
}

// -----------------------------------------------------------------------------

static void ComputeLibdepObjlist(abt::FBuilddir &builddir, abt::FTarget &origtarget, abt::FTarget &target, cstring &objs, cstring &libs) {
    // for lib dependencies, include the lib file as many time as needed
    if (&origtarget != &target && target.p_ns->nstype == dmmeta_Nstype_lib) {
        libs << " "<< GetOutfile(builddir,target);
    }
    if (bool_Update(target.libdep_visited,true)) {
        ind_beg(abt::target_c_targdep_curs,targdep,target) {
            ComputeLibdepObjlist(builddir,origtarget,*targdep.p_parent,objs,libs);
        }ind_end;
        if (&origtarget == &target || target.p_ns->nstype == dmmeta_Nstype_objlist) {
            ind_beg(abt::target_c_srcfile_curs, srcfile, target) {
                if (!abt::HeaderExtQ(GetFileExt(srcfile.srcfile))) {
                    objs << " "<< GetObjpath(builddir,srcfile);
                }
            }ind_end;
        }
    }
    // for lib dependencies, include the lib file as many time as needed
    if (&origtarget != &target && target.p_ns->nstype == dmmeta_Nstype_lib) {
        libs << " "<< GetOutfile(builddir,target);
    }
}

// -----------------------------------------------------------------------------

// Append to POST the library targets TARGET depends on, directly or not, each once and
// after every library it depends on (a postorder of the dev.targdep graph).  Read back
// to front, POST names each library before the libraries it needs, the order in which
// a linker resolves archives.
static void TopoLibs(abt::FTarget &target, algo::StringAry &post, abt::FBuilddir &builddir) {
    if (bool_Update(target.libdep_topo,true)) {
        ind_beg(abt::target_c_targdep_curs,targdep,target) {
            TopoLibs(*targdep.p_parent, post, builddir);
        }ind_end;
        if (target.p_ns->nstype == dmmeta_Nstype_lib) {
            ary_Alloc(post) = GetOutfile(builddir,target);
        }
    }
}

// Return the dev.syslibuname row that says how BUILDDIR's platform provides the library
// TARGSYSLIB names, or NULL when the platform or this host lacks it (FSyslibuname.missing).
abt::FSyslibuname *abt::FindSyslibuname(abt::FBuilddir &builddir, abt::FTargsyslib &targsyslib) {
    abt::FSyslibuname *ret = abt::ind_syslibuname_Find(dev::Syslibuname_Concat_syslib_uname(syslib_Get(targsyslib), uname_Get(builddir)));
    return ret && !ret->missing ? ret : NULL;
}

// -----------------------------------------------------------------------------

// Return the object file and library pathnames of target TARGET in OBJS and LIBS.  A
// system library that TARGET or a dependency needs is linked under the name the
// platform of BUILDDIR gives it, and is skipped when the platform's C library holds it.
// Every library dependency follows once more in topological order (TopoLibs).  A list
// that holds algo_lib names it once more after every library archive and before
// the system libraries: the generated code and algo_lib depend on each other, and an
// algo_lib object that only this last copy supplies (algo's uuid.o) may need a system
// library (uuid), which the linker resolves only to its right.
void abt::DepsObjList(abt::FBuilddir &builddir, abt::FTarget &target, cstring &objs, cstring &libs) {
    ind_beg(abt::_db_target_curs,tgt,abt::_db) {
        tgt.libdep_visited=false;
    }ind_end;
    ComputeLibdepObjlist(builddir,target,target,objs,libs);
    // The list above repeats a library but its dependencies only once, so an archive that
    // a later copy of a library needs can be missing after it; every library once more, in
    // topological order, closes that gap.
    ind_beg(abt::_db_target_curs,tgt,abt::_db) {
        tgt.libdep_topo=false;
    }ind_end;
    algo::StringAry post;
    TopoLibs(target, post, builddir);
    for (int i = ary_N(post) - 1; i >= 0; i--) {
        libs << " " << ary_qFind(post, i);
    }
    if (FindStr(libs,"/algo_lib-")!=-1) {
        libs << " " << abt::GetPassDir(builddir) << Subst(builddir.R,"/algo_lib-$arch$libext");
    }
    ind_beg(abt::target_c_alldep_curs, dep, target) {
        ind_beg(abt::target_c_targsyslib_curs, targsyslib, dep) {
            abt::FSyslibuname *syslibuname = abt::FindSyslibuname(builddir, targsyslib);
            if (syslibuname && syslibuname->lib != "") {
                libs << " -l" << syslibuname->lib;
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

tempstr abt::EvalLinkCmdline(abt::FBuilddir &builddir, abt::FTarget &target) {
    algo_lib::Replscope &R = builddir.R;
    cstring opts;
    // Collect link options: a shared object takes every option an executable does, and
    // the SOLINK ones besides.
    bool so = target.p_ns->nstype == dmmeta_Nstype_so;
    opts << abt::GetSyslibLibdir(builddir, target);
    ind_beg(abt::_db_tool_opt_curs, tool_opt,abt::_db) {
        if (Regx_Match(tool_opt.regx_opt,builddir.builddir)) {
            bool ok = opt_type_Get(tool_opt) == dev_opt_type_LINK
                || (so && opt_type_Get(tool_opt) == dev_opt_type_SOLINK);
            if (ok && Regx_Match(tool_opt.regx_target,target.target)) {
                opts << " " << Subst(R,opt_Get(tool_opt));
            }
        }
    }ind_end;
    Set(R,"$opts",opts);

    tempstr cmd;
    cmd << Subst(R,"$link $objs $opts $libs");
    return cmd;
}
