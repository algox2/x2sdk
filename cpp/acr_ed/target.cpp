// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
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
// Target: acr_ed (exe) -- Script generator for common dev tasks
// Exceptions: yes
// Source: cpp/acr_ed/target.cpp -- Create, delete, rename target
//

#include "include/acr_ed.h"
#include "include/lib_git.h"


void acr_ed::edaction_Create_Target() {
    prlog("acr_ed.create_target  target:"<<acr_ed::_db.cmdline.target);
    algo_lib::Replscope R;
    Set(R, "$target", acr_ed::_db.cmdline.target);
    Set(R, "$nstype", acr_ed::_db.cmdline.nstype);

    // Replace _ with / in arg for composite names: "atf_comp" -> "atf/comp".
    strptr prefix = Pathcomp(acr_ed::_db.cmdline.target, "_LL");
    if (prefix == dmmeta_Nstype_lib) {
        acr_ed::_db.cmdline.nstype = dmmeta_Nstype_lib;
    }
    bool is_exe = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_exe;
    bool is_so = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_so;
    // An executable and a shared object are images: each links its closure and runs a
    // main loop, so each has a main.
    bool is_image = is_exe || is_so;
    bool is_lib = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_lib;
    bool is_protocol = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_protocol;
    bool is_ssimdb = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_ssimdb;
    // A namespace that its own toolchain builds, such as a Go library, has a target and
    // sources but no C++ for amc to generate.
    bool is_custom = acr_ed::_db.cmdline.nstype == dmmeta_Nstype_custom;
    bool gencpp = !is_custom;

    // namespace
    algo::strptr license = acr_ed::_db.cmdline.license != ""
        ? algo::strptr(acr_ed::_db.cmdline.license)
        : algo::strptr(dev_License_Apache);
    acr_ed::_db.out_ssim<< dmmeta::Ns(acr_ed::_db.cmdline.target
                                      , acr_ed::_db.cmdline.nstype
                                      , license
                                      , algo::Comment(acr_ed::_db.cmdline.comment)) << eol;

    if (is_protocol) {
        acr_ed::_db.out_ssim<< dmmeta::Nsproto(acr_ed::_db.cmdline.target
                                               , algo::Comment()) << eol;
    }
    if (is_image || is_lib) {
        acr_ed::_db.out_ssim<< dmmeta::Nsx(acr_ed::_db.cmdline.target
                                           , true/*genthrow*/
                                           , true/*correct_getorcreate*/
                                           , "algo_lib.FDb.malloc"
                                           , true/*sortxref*/
                                           , /*pack*/false
                                           , algo::Comment()) << eol;
    }
    // don't emit 'main' for libraries
    if (is_image) {
        acr_ed::_db.out_ssim<<dmmeta::Main(acr_ed::_db.cmdline.target, false/*ismodule*/)<<eol;
    }
    // generate C++ code
    if (gencpp) {
        acr_ed::_db.out_ssim<< dmmeta::Nscpp(acr_ed::_db.cmdline.target, 1/*ncpp*/, algo::Comment()) << eol;
    }

    // tuples for abt to build this executable
    if (is_image || is_lib || is_protocol || is_custom) {
        dev::Target target;
        target.target="$target";
        Ins(&R, acr_ed::_db.out_ssim, tempstr()<<target);
    }
    if (is_image || is_lib) {
        RegisterFile(Subst(R,"cpp/$target/$target.cpp"), "");
        RegisterFile(Subst(R,"include/$target.h"), "");
    }

    if (gencpp) {
        RegisterFile(Subst(R, "cpp/gen/$target_gen.cpp"), "");
        RegisterFile(Subst(R, "include/gen/$target_gen.h"), "");
        RegisterFile(Subst(R, "include/gen/$target_gen.inl.h"), "");
    }
    // The link abt -install makes to the image: bin/ for an executable, lib/ for a shared
    // object.
    Set(R, "$instdir", is_exe ? "bin" : "lib");
    Set(R, "$instname", is_exe ? "$target" : "$target.so");
    Set(R, "$instpath", "$instdir/$instname");
    if (is_image) {
        Ins(&R, acr_ed::_db.out_ssim, "dev.gitfile  gitfile:$instpath");
    }

    if (is_image || is_lib) {
        Ins(&R, acr_ed::_db.out_ssim, "dev.targsrc  targsrc:$target/cpp/$target/$target.cpp  comment:''");
        Ins(&R, acr_ed::_db.out_ssim, "dev.targsrc  targsrc:$target/include/$target.h  comment:''");
    }

    if (gencpp) {
        Set(R, "$gentarget", is_ssimdb ? "lib_prot" : "$target");
        Ins(&R, acr_ed::_db.out_ssim, "dev.targsrc  targsrc:$gentarget/cpp/gen/$target_gen.cpp  comment:''");
        Ins(&R, acr_ed::_db.out_ssim, "dev.targsrc  targsrc:$gentarget/include/gen/$target_gen.h  comment:''");
        Ins(&R, acr_ed::_db.out_ssim, "dev.targsrc  targsrc:$gentarget/include/gen/$target_gen.inl.h  comment:''");
    }

    if (is_image || is_lib) {
        Ins(&R, acr_ed::_db.out_ssim, "dev.targdep  targdep:$target.algo_lib  comment:''");
        Ins(&R, acr_ed::_db.out_ssim, "dev.targdep  targdep:$target.lib_prot  comment:''");
        // add FDb and a command line
        Ins(&R, acr_ed::_db.out_ssim, "dmmeta.ctype  ctype:$target.FDb  comment:''");
        Ins(&R, acr_ed::_db.out_ssim, "dmmeta.field  field:$target.FDb._db  arg:$target.FDb  reftype:Global  dflt:''  comment:''  ");
    }

    if (is_exe) {
        dmmeta::Ctype ctype;
        ctype.ctype = "command.$target";
        // Mirror ns.comment onto the cmdline ctype, so the description is reachable without
        // dmmeta.ns.
        ctype.comment.value = acr_ed::_db.cmdline.comment;
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << ctype);

        dmmeta::Cfmt cfmt;
        cfmt.cfmt = "command.$target.Argv";
        cfmt.printfmt = "Tuple";
        cfmt.print = true;
        cfmt.read = true;
        cfmt.genop = true;
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << cfmt);

        dmmeta::Field field;
        field.field = "$target.FDb.cmdline";
        field.arg = ctype.ctype;
        field.reftype = dmmeta_Reftype_reftype_Val;
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << field);

        dmmeta::Ccmdline ccmdline;
        ccmdline.ctype=field.arg;
        ccmdline.basecmdline="algo_lib.FDb.cmdline";
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << ccmdline);

        dmmeta::Field in;
        in.field="command.$target.in";
        in.arg="algo.cstring";
        in.reftype=dmmeta_Reftype_reftype_Val;
        in.dflt.value = "\"data\"";
        in.comment.value = "Input directory or filename, - for stdin";
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << in);

        dmmeta::Floadtuples floadtuples;
        floadtuples.field=in.field;
        Ins(&R, acr_ed::_db.out_ssim, tempstr() << floadtuples);
    }
    if (is_ssimdb) {
        dmmeta::Nsdb nsdb;
        nsdb.ns="$target";
        Ins(&R, acr_ed::_db.out_ssim, tempstr()<<nsdb);
    }
    if (is_image || is_lib) {
        // sample header
        Ins(&R, acr_ed::_db.script, "mkdir -p cpp/$target/");
        Ins(&R, acr_ed::_db.script, "cat > include/$target.h << EOF");
        Ins(&R, acr_ed::_db.script, "#include \"include/gen/$target_gen.h\"");
        Ins(&R, acr_ed::_db.script, "#include \"include/gen/$target_gen.inl.h\"");
        Ins(&R, acr_ed::_db.script, "");
        Ins(&R, acr_ed::_db.script, "namespace $target { // update-hdr");
        Ins(&R, acr_ed::_db.script, "}");
        Ins(&R, acr_ed::_db.script, "EOF");
        Ins(&R, acr_ed::_db.script, "");
    }
    if (is_ssimdb) {
        Ins(&R, acr_ed::_db.script, "mkdir -p data/$target/");
    }
    // sample source file
    if (is_image || is_lib) {
        Ins(&R, acr_ed::_db.script, "cat > cpp/$target/$target.cpp << EOF");
        Ins(&R, acr_ed::_db.script, "#include \"include/algo.h\"");
        InsertSrcfileInclude(R,false);
        if (is_exe) {
            Ins(&R, acr_ed::_db.script, "void $target::Main() {");
            Ins(&R, acr_ed::_db.script, "    prlog(\"Hello, World!\");");
            Ins(&R, acr_ed::_db.script, "    $target::MainLoop();");
            Ins(&R, acr_ed::_db.script, "}");
        }
        // the host of a shared object drives its main loop
        if (is_so) {
            Ins(&R, acr_ed::_db.script, "void $target::Main() {");
            Ins(&R, acr_ed::_db.script, "}");
        }
        Ins(&R, acr_ed::_db.script, "EOF");
        Ins(&R, acr_ed::_db.script, "");
    }

    Ins(&R, acr_ed::_db.script,"bin/amc  # make sure */gen/* files are created");
    acr_ed::_db.need_amc=false; // already did it
    if (is_image) {
        Ins(&R, acr_ed::_db.script,"mkdir -p $instdir");
        Ins(&R, acr_ed::_db.script,"ln -s ../build/release/$instname $instpath");
        Ins(&R, acr_ed::_db.script,"git add -f $instpath");
    }
    acr_ed::RegisterFile(Subst(R,"txt/$nstype/$target/README.md"), "");

    // write the headers of the target's files, with the default copyright, and its prototypes
    {
        command::src_ed src;
        command::where_Alloc(src) << Subst(R,"target:$target");
        src.copyright=true;
        src.proto=true;
        src.write=true;
        Ins(&R, acr_ed::_db.script,src_ed_ToCmdline(src));
    }
    // compile it
    if (is_exe || is_lib) {
        command::abt abt;
        abt.install=true;
        abt.target.expr=acr_ed::_db.cmdline.target;
        Ins(&R, acr_ed::_db.script,abt_ToCmdline(abt));
        Ins(&R, acr_ed::_db.script, "echo 'please execute $(acr_compl -install) to add completions support for new target'");
    }
    {// update documentation
        command::abt_md abt_md;
        abt_md.ns.expr=acr_ed::_db.cmdline.target;
        Ins(&R, acr_ed::_db.script,abt_md_ToCmdline(abt_md));
    }
}

// -----------------------------------------------------------------------------

// True when SRC, the path of a source, is C or C++: a header, or a source that abt
// compiles.  A rename moves such a file under the new target's directories and
// rewrites its namespace.
static bool CppSrcQ(strptr src) {
    return EndsWithQ(src,".h")
        || EndsWithQ(src,".cpp")
        || EndsWithQ(src,".c")
        || EndsWithQ(src,".cc");
}

// -----------------------------------------------------------------------------

void acr_ed::edaction_Rename_Target() {
    prlog("acr_ed.rename_target"
          <<Keyval("target",acr_ed::_db.cmdline.target)
          <<Keyval("rename",acr_ed::_db.cmdline.rename));
    acr_ed::FTarget *target = acr_ed::ind_target_Find(acr_ed::_db.cmdline.target);
    vrfy(target, tempstr()<<"acr_ed.invalid_target"
         <<Keyval("target",acr_ed::_db.cmdline.target));
    acr_ed::FNs *ns = target->p_ns;
    algo_lib::Replscope R;
    Set(R, "$oldtarg", acr_ed::_db.cmdline.target);
    Set(R, "$newtarg", acr_ed::_db.cmdline.rename);

    {
        command::acr acr;
        acr.query << "ns:"<<acr_ed::_db.cmdline.target;
        acr.rename << acr_ed::_db.cmdline.rename;
        acr.write=true;
        acr.report=false;
        acr.x=true;// ssimreqs
        Ins(&R, acr_ed::_db.script, acr_ToCmdline(acr));
    }

    // Create directories for the new target.  A namespace that its own toolchain builds
    // keeps its sources where they are.
    if (ns->nstype != dmmeta_Nstype_custom) {
        Ins(&R, acr_ed::_db.script, "mkdir -p cpp/$newtarg");
    }

    // Move all headers and source files into directories for the new target.
    // NOTE: `acr ns:$oldtarg -rename $newtarg` has already renamed the targsrcs, so they
    // are all registered under $newtarg.
    Ins(&R, acr_ed::_db.script, "# rename targsrc records");
    algo_lib::Regx generated;
    Regx_ReadSql(generated, "%/gen/%", false);
    cstring script2;
    ind_beg(acr_ed::target_zd_targsrc_curs,targsrc,*target) {
        cstring src(src_Get(targsrc));
        Set(R,"$src",src);
        cstring newsrc(src);

        // replace old target name with new target name in the filename portion of the newsrc
        tempstr newdir(GetDirName(src));
        tempstr newfname(StripDirName(src));
        Replace(newfname,_db.cmdline.target,_db.cmdline.rename);
        // Rewrite the directory: headers go into include, sources into cpp/$newtarg, and
        // generated files are already in place.  A source in another language (a Go package, a
        // Python module) keeps its path and text, because its own toolchain resolves them.
        bool header = EndsWithQ(src,".h");
        bool cpp = CppSrcQ(src);
        if (!Regx_Match(generated,src)) {
            newdir = tempstr() << (header  ? "include/":"cpp/$newtarg/");
        }
        newsrc = cpp ? tempstr(DirFileJoin(newdir,newfname)) : tempstr(src);
        Set(R,"$newsrc",newsrc);

        // rewrite #include's first
        if (header) {
            ind_beg(acr_ed::target_zd_targsrc_curs,thistargsrc,*target) if (CppSrcQ(src_Get(thistargsrc))) {
                Ins(&R, acr_ed::_db.script, tempstr()<<"perl -pi -e "<<algo::strptr_ToBash("s!#include \"$src\"!#include \"$newsrc\"!g")<<" "<<src_Get(thistargsrc));
            }ind_end;
        }
        // this goes into a temporary variable and gets added to the main script later
        if (src != newsrc) {
            Ins(&R, script2, "bin/acr targsrc:$newtarg/$src -rename $newtarg/$newsrc -write -report:N");
            Ins(&R, script2, "git mv $src $newsrc");
        }
        if (cpp) {
            Ins(&R, script2, "perl -pi -e 's/$oldtarg::/$newtarg::/g' $newsrc");
            Ins(&R, script2, "perl -pi -e 's/namespace $oldtarg/namespace $newtarg/g' $newsrc");
        }
    }ind_end;
    acr_ed::_db.script << script2;

    if (ns->nstype == dmmeta_Nstype_exe) {
        Ins(&R, acr_ed::_db.script, "ln -sf ../build/release/$newtarg bin/$oldtarg");
        if (_db.cmdline.target != _db.cmdline.rename) {
            Ins(&R, acr_ed::_db.script, "git mv bin/$oldtarg bin/$newtarg");
        }
    }
    Ins(&R, acr_ed::_db.script, "# update remaining gitfile records");
    Ins(&R, acr_ed::_db.script, "bin/update-gitfile");
    Ins(&R, acr_ed::_db.script, "bin/update-hdr");// update header contents
    acr_ed::NeedAmc();
    Ins(&R, acr_ed::_db.script, "echo 'please execute $(acr_compl -install) to update completions support for renamed target'");
}

// -----------------------------------------------------------------------------

void acr_ed::edaction_Delete_Target() {
    {
        command::acr acr;
        acr.query << "ns:"<<acr_ed::_db.cmdline.target;
        acr.del=true;
        acr.write=true;
        acr.tree=true;
        acr.x=true;// all related files
        acr.g=true;// issue 'git rm'
        acr_ed::_db.script << acr_ToCmdline(acr) << eol;
    }
    acr_ed::_db.script << "bin/src_ed -hdr -proto -write" << eol;
    acr_ed::_db.script << "bin/abt_md ''" << eol;
    acr_ed::_db.script << "echo 'please execute $(acr_compl -install) to remove completions support for deleted target'" << eol;
    acr_ed::NeedAmc();
}
