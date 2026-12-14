// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: abt_md (exe) -- Tool to generate markdown documentation
// Exceptions: yes
// Source: cpp/abt_md/main.cpp -- Markdown linter and regenerator - main file
//

#include "include/algo.h"
#include "include/abt_md.h"

// -----------------------------------------------------------------------------

// True if README file READMEFILE auto-generates section MDSECTION.
bool abt_md::GenSectionQ(abt_md::FMdsection &mdsection, abt_md::FReadmefile &readmefile) {
    return Regx_Match(mdsection.regx_path,readmefile.gitfile) && mdsection.path!="";
}

// Extract the words of LINE up to the first dash, as other markdown processors do
// for anchors, but keep '.'.  LineKey("#### Some Text - blah") -> "some-text".
tempstr abt_md::LineKey(algo::strptr line) {
    strptr str=Pathcomp(line," LR");
    int i=FindStr(str," - ");
    int j=FindStr(str," -- ");
    if (i==-1 || (j!=-1 && j<i)) {
        i=j;
    }
    if (i!=-1) {
        str=ch_FirstN(str,i);
    }
    str=Trimmed(str);
    return MdAnchor(str);
}

// Translate STR into a markdown anchor: lowercase, skip ':', replace each
// non-identifier character with '-', and collapse runs of '-' to one.  "A & B" and
// "A: B" both anchor as "a-b"; "-link" stays "-link".
tempstr abt_md::MdAnchor(algo::strptr str) {
    tempstr ret;
    bool prev_dash = false;
    for (int i=0; i < str.n_elems; i++) {
        char c = algo::ToLower(str.elems[i]);
        if (c != ':') {
            if (!algo_lib::IdentCharQ(c)) {
                if (!prev_dash) {
                    ret << '-';
                }
                prev_dash = true;
            } else {
                ret << c;
                prev_dash = false;
            }
        }
    }
    return ret;
}

// Print anchor to OUT and add it to a global table
void abt_md::AddAnchor(algo::strptr name, cstring &out) {
    out <<"<a href=\"#" << name << "\"></a>" << eol;
}

tempstr abt_md::Backticks(algo::strptr text) {
    return tempstr()<<"`"<<text<<"`";
}

tempstr abt_md::Preformatted(algo::strptr text, algo::strptr lang) {
    tempstr ret;
    ret << "```"<<lang<<"\n"<<text;
    if (!EndsWithQ(text,"\n")) {
        ret << "\n";
    }
    ret << "```\n";
    return ret;
}

tempstr abt_md::CodeBlock(algo::strptr text) {
    tempstr ret;
    ret << "```c++\n"<<text;
    if (!EndsWithQ(text,"\n")) {
        ret << "\n";
    }
    ret << "```\n";
    return ret;
}

// -----------------------------------------------------------------------------

// Return a markdown link to URL with optional ANCHOR, displaying NAME.
tempstr abt_md::Link(algo::strptr name, algo::strptr url, algo::strptr anchor DFLTVAL("")) {
    tempstr ret;
    ret<<"["<<name<<"]("<<url;
    if (anchor != "") {
        ret << "#"<<anchor;
    }
    ret<<")";
    return ret;
}

// Link to a file in the repo; URL is a pathname relative to the root.
tempstr abt_md::LinkToFileAbs(algo::strptr name, algo::strptr url, algo::strptr anchor DFLTVAL("")) {
    return Link(name, tempstr()<<"/"<<url, anchor);
}

// Link to the section that documents SSIMFILE, with NAME as the text; without one, link to
// the namespace page unanchored.  ANCHOR is unused.
tempstr abt_md::LinkToSsimfile(algo::strptr name, algo::strptr ssimfile, algo::strptr anchor DFLTVAL("")) {
    (void)anchor;
    abt_md::FSsimfile *file = abt_md::ind_ssimfile_Find(ssimfile);
    tempstr path;
    path << "txt/ssimdb/" << Pathcomp(ssimfile,".LL") << "/README.md";
    return LinkToFileAbs(name, path, file && file->prose ? MdAnchor(ssimfile) : tempstr());
}

// Mark every ssimfile that a namespace README has a section about; run once before any
// document generates, because a document may link across namespaces.
void abt_md::Main_ScanSsimdoc() {
    ind_beg(_db_ns_curs,ns,_db) if (ns.nstype == dmmeta_Nstype_ssimdb) {
        tempstr path;
        path << "txt/ssimdb/" << ns.ns << "/README.md";
        if (FileQ(path)) {
            ind_beg(algo::FileLine_curs,line,path) {
                if (StartsWithQ(line,"### ")) {
                    if (FSsimfile *file = ind_ssimfile_Find(Trimmed(RestFrom(line,4)))) {
                        file->prose = true;
                    }
                }
            }ind_end;
        }
    }ind_end;
}

// Link to documentation for given namespace (could be lib,protocol,exe,ssimdb)
tempstr abt_md::LinkToNs(strptr ns, algo::strptr anchor DFLTVAL("")) {
    abt_md::FNs &fns = ind_ns_FindX(ns);
    return LinkToFileAbs(ns, tempstr()<<"txt/"<<fns.nstype<<"/"<<ns<<"/README.md", anchor);
}

// Link to the page documenting REFTYPE, under txt/exe/amc/reftype.  The link goes
// to the page, and skips the index txt/exe/amc/reftype.md, because a reader who
// arrives from a field's reftype column already knows which reftype they want.
tempstr abt_md::LinkToReftype(algo::strptr reftype) {
    return LinkToFileAbs(reftype, tempstr() << "txt/exe/amc/reftype/" << reftype << ".md");
}

// Link to whatever documents CTYPE (its ssimdb page, or its own file); otherwise write
// the name as a code span, which doc turns into a link.
tempstr abt_md::LinkToCtype(abt_md::FCtype &ctype) {
    abt_md::FNs &ns=*ctype.p_ns;
    tempstr ret;
    ret << "`" << ctype.ctype << "`";
    // global namespace doesn't have a readme yet
    if (ctype.c_ssimfile) {
        ret = LinkToSsimfile(ctype.ctype, ctype.c_ssimfile->ssimfile);
    } else if (ns.ns != "") {
        tempstr fname = tempstr()<<"txt/"<<ns.nstype<<"/"<<ns.ns<<"/"<<name_Get(ctype)<<".md";
        if (FileQ(fname)) {
            ret = LinkToFileAbs(ctype.ctype, fname);
        }
    }
    return ret;
}
// -----------------------------------------------------------------------------

// Compute base type, or return CTYPE if none
abt_md::FCtype *abt_md::GetBaseType(abt_md::FCtype &ctype) {
    abt_md::FCtype *ret=&ctype;
    ind_beg(abt_md::ctype_c_field_curs,field,ctype){
        if (field.reftype == dmmeta_Reftype_reftype_Base) {
            ret=field.p_arg;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Create an HTML comment
tempstr abt_md::MdComment(algo::strptr str){
    return tempstr()<<"<!-- "<<str<<" -->";
}
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

int abt_md::Sortkey(abt_md::FMdsection &mdsection, int i) {
    return mdsection.rowid * 10000 + i;
}

// -----------------------------------------------------------------------------

// Determine header depth level of current line by counting leading #'s
int abt_md::GetHeaderLevel(strptr line) {
    strptr word=Pathcomp(line," LL");
    bool hdr=true;
    for (int i=0; i<word.n_elems; i++) {
        if (word.elems[i]!='#') {
            hdr=false;
            break;
        }
    }
    return hdr ? word.n_elems : 0;
}

// -----------------------------------------------------------------------------

// Update the loaded readme: generate missing sections, evaluate commands in the sandbox,
// record the title on its dev.readmefile row, save to disk.
void abt_md::UpdateReadme() {
    abt_md::FReadmefile &readmefile = *_db.c_readmefile;
    // create missing file sections
    ind_beg(abt_md::_db_mdsection_curs,mdsection,_db) {
        if (zd_file_section_EmptyQ(mdsection) && GenSectionQ(mdsection,readmefile)) {
            abt_md::FFileSection &section=file_section_Alloc();
            section.firstline=1;
            section.p_mdsection=&mdsection;
            section.title = mdsection.match;
            Replace(section.title,"%","");
            section.select=Regx_Match(_db.cmdline.section,section.title);
            section.sortkey = Sortkey(mdsection,1);
            file_section_XrefMaybe(section);
        }
    }ind_end;

    // A tutorial can take minutes, so each tutorial announces itself as it begins, and
    // the log's timestamps give each duration.
    if (readmefile.tut && readmefile.evalcmd) {
        prlog("abt_md.tut"
              <<Keyval("readme",readmefile.gitfile));
    }
    if (readmefile.sandbox && readmefile.evalcmd) {
        command::sandbox_proc sandbox;
        sandbox.cmd.name.expr = dev_Sandbox_sandbox_abt_md;
        sandbox.cmd.reset = true;
        sandbox.cmd.q = true;
        sandbox_ExecX(sandbox);
    }

    ind_beg(abt_md::_db_file_section_curs,file_section,_db) {
        if (file_section.select) {
            UpdateSection(file_section);
        }
    }ind_end;

    // A listing names a document by its title, and finding the title means opening the
    // file.  So record the title on the document's row, and let listings read the row.
    ind_beg(abt_md::_db_file_section_curs,file_section,_db) {
        if (TitleQ(file_section)) {
            strptr line = file_section.title;
            readmefile.comment = Trimmed(RestFrom(line,GetHeaderLevel(line)));
        }
    }ind_end;

    cstring out;
    PrintSections(out);
    if (!_db.cmdline.dry_run && algo_lib::_db.exit_code==0) {
        verblog("save "<<readmefile.gitfile<<eol);
        // The save gate above reads exit_code as "generation failed", so a write failure
        // must not feed it, or the first failed write suppresses every later save.  Count
        // failed writes on n_writefail, report each, and fail the run at the end of Main.
        bool saved = algo::SaveFile(out,readmefile.gitfile,"abt_md.file_write","readme file could not be written");
        if (!saved) {
            _db.n_writefail++;
        }
        // README.md at the tree top is a file copy of the current package's readmefile (GitLab
        // does not render symlinks).  Skip it when the save failed.
        abt_md::FPackage *current = c_current_Find(0);
        if (saved && current && readmefile.gitfile == current->readmefile) {
            tempstr out_readme;
            out_readme<<"<!-- This file is a copy of "<<readmefile.gitfile<<" -->"<<eol;
            out_readme<<"<!-- Don't edit this file, edit "<<readmefile.gitfile<<" -->"<<eol;
            out_readme<<out;
            if (!algo::SaveFile(out_readme,"README.md","abt_md.file_write","readme file could not be written")) {
                _db.n_writefail++;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Enforce the structure of files under txt: txt/{nstype}/xyz.md needs namespace xyz;
// txt/script/xyz.md needs bin/xyz.  Skip README.md indexes.
void abt_md::Main_XrefNs() {
    ind_beg(_db_readmefile_curs,readmefile,_db) {
        // PATHNAME                              DIR1     DIR2     FILENAME
        // txt/exe/acr/main.md                   exe      ""       main
        tempstr gitfile(readmefile.gitfile);
        algo::strptr dir1=Pathcomp(gitfile, "/LR/LL");
        algo::strptr dir2=Pathcomp(gitfile, "/LR/LR/LL");
        algo::strptr filename = Pathcomp(gitfile, "/RR.RL");
        tempstr stray_error;
        if (dir1 == "script" && filename != "README") {// manually check script existence
            // txt/script/<name>.md documents the script bin/<name>, or the script of that file
            // name in another directory, where a package ships its scripts.
            tempstr scriptfile_key(DirFileJoin("bin",filename));
            abt_md::FScriptfile *scriptfile=ind_scriptfile_Find(scriptfile_key);
            ind_beg(abt_md::_db_scriptfile_curs, other, abt_md::_db) if (!scriptfile && Pathcomp(other.gitfile, "/RR") == filename) {
                scriptfile = &other;
            }ind_end;
            if (scriptfile) {
                readmefile.p_scriptfile=scriptfile;
            } else {
                stray_error<<Keyval("no such script",scriptfile_key);
            }
        } else if (dir1 == "gen" && ind_ns_Find(dir2)) {
            abt_md::FNs *ns = ind_ns_Find(dir2);
            bool genns = ns->nstype == dmmeta_Nstype_exe
                || ns->nstype == dmmeta_Nstype_so
                || ns->nstype == dmmeta_Nstype_lib;
            if (genns && ns->ns != "") {
                readmefile.p_ns = ns;
                // don't set ns->c_readmefile: that should point to README.md, not internals
            }
        } else if (abt_md::FNs *ns=ind_ns_Find(dir2)) {
            if (dir1 == dmmeta_Nstype_exe) {
                if (ns->ns != "") {
                    readmefile.p_ns=ns;
                    ns->c_readmefile=&readmefile;
                }
            } else if (dir1==dmmeta_Nstype_ssimdb) {
                tempstr ssimfile_key(tempstr()<<dir2<<"."<<filename);
                if (filename == "README") {
                    readmefile.p_ns = ns;
                    ns->c_readmefile=&readmefile;
                } else if (abt_md::FSsimfile *ssimfile =ind_ssimfile_Find(ssimfile_key)) {
                    readmefile.p_ssimfile=ssimfile;
                    readmefile.p_ctype=ssimfile->p_ctype;
                } else {
                    stray_error<<Keyval("no such ssimfile",ssimfile_key);
                }
            } else if (dir1==dmmeta_Nstype_lib || dir1==dmmeta_Nstype_so || dir1==dmmeta_Nstype_protocol) {
                tempstr ctype_key(tempstr()<<dir2<<"."<<filename);
                if (filename == "README") {
                    readmefile.p_ns = ns;
                    ns->c_readmefile=&readmefile;
                } else {
                    // A page under a protocol namespace documents the ctype its filename names; a page whose
                    // subject set a title is exempt, so only a page with neither is a stray.
                    readmefile.p_ctype=ind_ctype_Find(ctype_key);
                    if (!readmefile.p_ctype && !ch_N(readmefile.title)) {
                        stray_error<<Keyval("no such ctype",ctype_key);
                    }
                }
            } else if (dir1 == dmmeta_Nstype_custom && filename == "README") {
                // A namespace that its own toolchain builds has no ctypes, so its README is its only
                // page.
                readmefile.p_ns = ns;
                ns->c_readmefile=&readmefile;
            } else {
                // other file such as txt/exe/amc/xyz.md
            }
        }

        if (stray_error!="") {
            prerr("abt_md.unrecognized_readme"
                  <<Keyval("readmefile",readmefile.gitfile)
                  <<Keyval("dir1",dir1)
                  <<Keyval("dir2",dir2)
                  <<Keyval("comment",stray_error));
            algo_lib::_db.exit_code++;
        }
        if (readmefile.select) {
            if (readmefile.p_scriptfile) {
                verblog("abt_md.readme_scriptfile"
                        <<Keyval("readmefile",readmefile.gitfile)
                        <<Keyval("scriptfile",readmefile.p_scriptfile->gitfile));
            } else if (readmefile.p_ns) {
                verblog("abt_md.readme_ns"
                        <<Keyval("readmefile",readmefile.gitfile)
                        <<Keyval("ns",readmefile.p_ns->ns));
            } else if (readmefile.p_ssimfile) {
                verblog("abt_md.readme_ssimfile"
                        <<Keyval("readmefile",readmefile.gitfile)
                        <<Keyval("ssimfile",readmefile.p_ssimfile->ssimfile));
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Collapse '.' and '..' components of PATH lexically ('sub/../c.md' -> 'c.md'),
// because the file and anchor tables are keyed by canonical repo-relative gitfile.
// Leading '..' components that reach above the starting directory are kept.
static tempstr CollapseDots(strptr path) {
    tempstr ret;
    ind_beg(algo::Sep_curs, comp, path, '/') {
        if (comp == "" || comp == ".") {
            // skip empty and current-directory components
        } else if (comp == ".." && ch_N(ret) && Pathcomp(ret,"/RR") != "..") {
            ret.ch_n = TRevFind(ret,'/').beg;
        } else {
            if (ch_N(ret)) {
                ret << "/";
            }
            ret << comp;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

void abt_md::CheckLinks() {
    ind_beg(_db_link_curs,link,_db) {
        bool good=true;
        // link.target is #abcd, file.md#abcd, or /txt/file.md#abcd.  An empty target path
        // refers to the same file.  A relative path is relative to the directory of the
        // document containing the link; a path starting with / is relative to the repo root.
        tempstr path;
        tempstr relpath(Pathcomp(link.target,"#LL"));
        if (StartsWithQ(link.target,"https://") || StartsWithQ(link.target,"http://")) {
            if (_db.cmdline.external) {
                verblog("checking "<<link.target);
                tempstr cmd = tempstr() << "curl --output /dev/null --silent --head --fail " << strptr_ToBash(link.target);
                good=SysCmd(cmd) == 0;
            }
        } else if (StartsWithQ(link.target,"/")) {
            // /txt/file.md#abcd -> txt/file.md
            path=Pathcomp(link.target,"/LR#LL");
        } else if (algo::FindChar(Pathcomp(link.target,"/LL#LL"),':') >= 0) {
            // A colon in the first path component marks a scheme-qualified URI (mailto:, ftp:,
            // ssh:), which is no repo file.  Of the external targets only http(s) is checkable
            // (above, with -external).
        } else if (relpath =="") {
            // link.location is filename.md:22, this yields filename.md
            path=Pathcomp(link.location,":RL");
        } else {
            // link.location txt/file.md:22 with link.target anotherfile.md#anchor gives path
            // txt/anotherfile.md.
            path=DirFileJoin(GetDirName(link.location),relpath);
        }
        if (path != "") {
            path = CollapseDots(path);
            if (path == ".." || StartsWithQ(path,"../")) {
                // A collapsed target with a leading '..' points above the repo root, so the link is
                // broken on any host that serves just the repo.  Report it without checking the local
                // filesystem, whose verdict would depend on what sits outside the checkout.
                good=false;
                prlog(link.location<<": "
                      <<Keyval("target",link.target)
                      <<Keyval("path",path)
                      <<Keyval("comment","target outside repository"));
            } else {
                if (!ind_gitfile_Find(path)) {
                    good=false;
                    prlog(link.location<<": "
                          <<Keyval("target",link.target)
                          <<Keyval("path",path)
                          <<Keyval("comment","target is not a file the repo tracks"));
                }
                tempstr anchor(Pathcomp(link.target,"#LR"));
                tempstr fullanchor = tempstr() << path << "#"<<anchor;
                if (good && anchor!="" && !ind_anchor_Find(fullanchor)) {
                    good=false;
                    prlog(link.location<<": "
                          <<Keyval("target",link.target)
                          <<Keyval("anchor",anchor)
                          <<Keyval("fullanchor",fullanchor)
                          <<Keyval("comment","link path is OK, but the anchor doesn't exist"));
                }
            }
        }
        if (!good) {
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

void abt_md::ProcessReadme(abt_md::FReadmefile& readmefile) {
    _db.c_readmefile = &readmefile;
    // Create the global table file_section, x-referenced with mdsection.  LoadSections
    // also validates conflict markers; a region straddling section headers corrupts the
    // split, so refuse to rewrite the file.
    bool safe = LoadSections(readmefile);
    if (!safe) {
        prerr(readmefile.gitfile<<": "
              <<Keyval("comment","conflict markers span section headers; refusing to process -- resolve by hand"));
        algo_lib::_db.exit_code++;
    } else {
        // After a generation error every later save is gated off, so skip regeneration for the
        // remaining readmes and leave the error as the run's report.  An installed readme stays
        // as shipped, and gives only its anchors, which this tree's links may name.
        if (_db.cmdline.update && algo_lib::_db.exit_code==0 && !readmefile.installed) {
            UpdateReadme();
        }
        // -check regenerates nothing, so it runs each genlist generator in memory to compare
        // the document's headings with the rows.
        if (_db.cmdline.check && !readmefile.installed) {
            ind_beg(abt_md::_db_file_section_curs,file_section,_db) {
                CheckGenlist(file_section);
            }ind_end;
        }
        // scan sections for links and anchors
        ScanLinksAnchors();
        // Queue the command lines for Main_RunBatchCheck here, not during regeneration, so -check
        // also reports a wrong command.
        if ((_db.cmdline.check || _db.cmdline.update) && !readmefile.installed) {
            CheckCommandLines();
        }
        if (_db.cmdline.print && !_db.cmdline.link && !_db.cmdline.anchor) {
            cstring out;
            PrintSections(out);
            prlog(out);
        }
    }
}

// -----------------------------------------------------------------------------

// Write CONTENT, the tuples an acr child reads on stdin, to TEMPFILE, a new file that
// TempfileInitX makes with mkstemp under the checkout's temp/abt_md, named for PREFIX.
// The checkout's own directory and an exclusive create keep another account from
// naming the file first or swapping it.
// The file goes away with TEMPFILE.
static void StageInput(algo_lib::FTempfile &tempfile, strptr prefix, strptr content) {
    algo_lib::TempfileInitX(tempfile, prefix);
    vrfy(WriteFile(tempfile.fildes.fd, (u8*)content.elems, content.n_elems),
         tempstr() << "abt_md.tmpfile" << Keyval("path", tempfile.filename));
}

// -----------------------------------------------------------------------------

// Flush queued FCheckReq rows through `acr_compl -check_batch` in one fork; report each
// failure as `<gitfile>:<lineno>: <err>` and set the exit code.
// Then write the recorded titles back through acr, with the run's -in; a dry run, a check
// or a single-file -in records nothing.
void abt_md::Main_SaveReadmetitle() {
    cstring content;
    int nrow = 0;
    ind_beg(_db_readmefile_curs,readmefile,_db) {
        if (readmefile.select) {
            dev::Readmefile out;
            readmefile_CopyOut(readmefile,out);
            content << out << eol;
            nrow++;
        }
    }ind_end;
    if (nrow && _db.cmdline.update && !_db.cmdline.dry_run && DirectoryQ(_db.cmdline.in)) {
        algo_lib::FTempfile tempfile;
        StageInput(tempfile, "readmetitle", content);
        command::acr_proc proc;
        proc.cmd.in = _db.cmdline.in;
        proc.cmd.update = true;
        proc.cmd.write = true;
        proc.proc.fstdin = tempfile.filename;
        acr_ExecX(proc);
    }
}

// Mark each readme that a package this tree installs ships (FReadmefile.installed), so a
// pass leaves it as the package shipped it: its generated sections print rows of the tree
// the package comes from, which this tree lacks.  The files come from apm -installed -t
// -showfile, and apm runs only when a dev.pkgupstream row says install:Y.
void abt_md::Main_MarkInstalled() {
    bool install = false;
    ind_beg(_db_pkgupstream_curs, pkgupstream, _db) {
        install = install || pkgupstream.install;
    }ind_end;
    if (install) {
        command::apm_proc apm;
        apm.cmd.in = _db.cmdline.in;
        apm.cmd.installed = true;
        apm.cmd.t = true;
        apm.cmd.showfile = true;
        apm.proc.fstdout = "|";
        apm_Start(apm);
        ind_beg(algo::FileLine_curs, line, apm.proc.from_stdout) {
            dev::Gitfile gitfile;
            abt_md::FReadmefile *readmefile = dev::Gitfile_ReadStrptrMaybe(gitfile, line) ? ind_readmefile_Find(gitfile.gitfile) : NULL;
            if (readmefile) {
                readmefile->installed = true;
            }
        }ind_end;
        algo_lib::ProcWait(apm.proc);
        vrfy(apm.proc.status == 0, tempstr() << "abt_md.installed_fail" << Keyval("status", apm.proc.status)
             << Keyval("comment", "apm -installed -t -showfile failed, so abt_md cannot tell the installed files; build apm"));
    }
}

void abt_md::Main_RunBatchCheck() {
    if (checkreq_N()) {
        cstring content;
        ind_beg(_db_checkreq_curs, req, _db) {
            content << "acr_compl.checkreq  "
                    << Keyval("id", req.id)
                    << "  "
                    << Keyval("line", req.line)
                    << eol;
        }ind_end;
        algo_lib::FTempfile tempfile;
        StageInput(tempfile, "checkreq", content);

        command::acr_compl_proc proc;
        proc.cmd.check_batch = true;
        proc.proc.fstdin          = tempfile.filename;
        proc.proc.fstdout         = "|";
        proc.proc.fstderr         = ">&1";
        acr_compl_Start(proc);
        bool any_checkerr = false;
        ind_beg(algo::FileLine_curs, line, proc.proc.from_stdout) {
            algo::Tuple tup;
            if (algo::Tuple_ReadStrptrMaybe(tup, line)
                && tup.head.value == "acr_compl.checkerr") {
                any_checkerr = true;
                u32 id     = 0;
                strptr err = strptr();
                ind_beg(algo::Tuple_attrs_curs, attr, tup) {
                    if (attr.name == "id") {
                        (void)u32_ReadStrptrMaybe(id, attr.value);
                    } else if (attr.name == "err") {
                        err = attr.value;
                    }
                }ind_end;
                // A checkerr that maps to no queued request (garbled output, a version-skewed
                // acr_compl) is still a reported failure, because dropping it would pass a run whose
                // validation failed.
                abt_md::FCheckReq *req = ind_checkreq_Find(id);
                tempstr report;
                if (req) {
                    report << req->gitfile << ":" << req->lineno << ": " << err;
                } else {
                    report << "abt_md.check_batch"
                           << Keyval("id", id)
                           << Keyval("err", err)
                           << Keyval("comment", "checkerr does not match any queued request");
                }
                prerr(report);
                algo_lib::_db.exit_code++;
            } else if (ch_N(algo::Trimmed(line))) {
                // A line other than a checkerr (such as acr_compl.badreq) has no request id; pass it to
                // stderr without adding to the exit code.
                prerr(line);
            }
        }ind_end;
        algo_lib::ProcWait(proc.proc);
        // acr_compl exits nonzero when it finds failing requests, reported above one line
        // per request.  A nonzero status with no checkerr means the subprocess died before
        // it ran the queued validations, and silence would pass unchecked commands.
        if (proc.proc.status != 0 && !any_checkerr) {
            prerr("abt_md.check_batch"
                  <<Keyval("status",algo::DescribeWaitStatus(proc.proc.status))
                  <<Keyval("comment","acr_compl -check_batch failed; queued command validations were not performed"));
            algo_lib::_db.exit_code++;
        }
    }
}

// -----------------------------------------------------------------------------

// Fail for each dev.mdsection whose non-empty path matches no readmefile, because it
// claims to generate a section it never reaches.  Needs a directory -in, the whole tree.
void abt_md::Main_CheckMdsection() {
    if (DirectoryQ(_db.cmdline.in)) {
        ind_beg(_db_mdsection_curs,mdsection,_db) {
            if (mdsection.path != "") {
                int nmatch=0;
                ind_beg(_db_readmefile_curs,readmefile,_db) {
                    nmatch += Regx_Match(mdsection.regx_path,readmefile.gitfile);
                }ind_end;
                if (nmatch==0) {
                    prerr("abt_md.mdsection_nomatch"
                          <<Keyval("mdsection",mdsection.mdsection)
                          <<Keyval("path",mdsection.path)
                          <<Keyval("comment","non-empty path matches no dev.readmefile, so this section is never generated"));
                    algo_lib::_db.exit_code++;
                }
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// The ssim tuple `<ssimfile>  <attr>:<pkey>` that selects KEY, with attr the ctype's first
// field; empty when KEY names no known ssimfile or pkey.
tempstr abt_md::AcrKeyTuple(algo::strptr key) {
    tempstr ret;
    strptr ssimfile = Pathcomp(key, ":LL");
    strptr value    = Pathcomp(key, ":LR");
    abt_md::FSsimfile *p_ssimfile = ind_ssimfile_Find(ssimfile);
    ind_beg(abt_md::_db_ssimfile_curs, cand, abt_md::_db) {
        if (!p_ssimfile && Pathcomp(cand.ssimfile, ".RR") == ssimfile) {
            p_ssimfile = &cand;
        }
    }ind_end;
    abt_md::FCtype *p_ctype = p_ssimfile ? p_ssimfile->p_ctype : NULL;
    abt_md::FField *p_field = p_ctype ? c_field_Find(*p_ctype, 0) : NULL;
    if (p_field && ch_N(value) > 0) {
        ret << p_ssimfile->ssimfile
            << "  "
            << Keyval(Pathcomp(p_field->field, ".RR"), value);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Resolve the queued FCheckKey rows with one `acr -sel` fork and report each key without a
// record.  Read the reply, because acr exits 0 for a missing key.
void abt_md::Main_RunKeyCheck() {
    if (checkkey_N()) {
        cstring content;
        ind_beg(_db_checkkey_curs, checkkey, _db) {
            content << AcrKeyTuple(checkkey.key) << eol;
        }ind_end;
        algo_lib::FTempfile tempfile;
        StageInput(tempfile, "checkkey", content);

        command::acr_proc proc;
        proc.cmd.sel    = true;
        proc.cmd.report = false;
        proc.proc.fstdin     = tempfile.filename;
        proc.proc.fstdout    = "|";
        acr_Start(proc);
        ind_beg(algo::FileLine_curs, line, proc.proc.from_stdout) {
            algo::Tuple tup;
            if (algo::Tuple_ReadStrptrMaybe(tup, line) && attrs_N(tup) > 0) {
                tempstr key;
                key << tup.head.value << ":" << attrs_qFind(tup, 0).value;
                tempstr shortkey;
                shortkey << Pathcomp(tup.head.value, ".RR")
                         << ":" << attrs_qFind(tup, 0).value;
                // acr answers with the table's full name, so mark the key under both the full and the
                // short name.
                abt_md::FCheckKey *full = ind_checkkey_Find(key);
                abt_md::FCheckKey *shrt = ind_checkkey_Find(shortkey);
                if (full) {
                    full->found = true;
                }
                if (shrt) {
                    shrt->found = true;
                }
            }
        }ind_end;
        algo_lib::ProcWait(proc.proc);
        // A subprocess that died returned no records, so every queued key reads as missing.
        // Fail the run with the status and report no key, to avoid blaming the docs for a
        // failure of the check.
        if (proc.proc.status != 0) {
            prerr("abt_md.check_key"
                  <<Keyval("status",algo::DescribeWaitStatus(proc.proc.status))
                  <<Keyval("comment","acr -sel failed; queued acr keys were not checked"));
            algo_lib::_db.exit_code++;
        } else {
            ind_beg(_db_checkkey_curs, checkkey, _db) {
                if (!checkkey.found) {
                    prerr(checkkey.gitfile <<":"<< checkkey.lineno
                          <<": acr.nokey"
                          <<Keyval("key",checkkey.key)
                          <<Keyval("comment","no record has this key"));
                    algo_lib::_db.exit_code++;
                }
            }ind_end;
        }
    }
}

// -----------------------------------------------------------------------------

// Select readme files by regex or namespace, process each (generate sections,
// evaluate inline commands, save), then check links and flush the batched acr_compl
// validations.  Failed readme writes fail the run.
// A run without -tut still processes every tutorial and leaves only its output blocks,
// because the link check reads the anchors of every readme at once.
void abt_md::Main() {
    if (_db.cmdline.check || _db.cmdline.print) {
        _db.cmdline.update=false;
    }
    // initialize regx for mdsection
    ind_beg(_db_mdsection_curs,mdsection,_db) {
        Regx_ReadSql(mdsection.regx_match,mdsection.match,true);
        Regx_ReadSql(mdsection.regx_path,mdsection.path,true);
    }ind_end;

    // x-reference readme and ns
    Main_XrefNs();

    // which tables the ssimdb readmes write about, read before any document is generated
    Main_ScanSsimdoc();

    // select md files by regex or by namespace; a file an installed package ships is read for
    // its anchors and stays as shipped (ProcessReadme)
    Main_MarkInstalled();
    ind_beg(_db_readmefile_curs,readmefile,_db) {
        readmefile.select = _db.cmdline.ns.expr != ""
            ? (readmefile.p_ns && Regx_Match(_db.cmdline.ns,readmefile.p_ns->ns))
            : Regx_Match(_db.cmdline.readmefile,readmefile.gitfile);
        // A tutorial builds a sample program with acr_ed -write or starts a server, and
        // evaluating tutorials takes most of a whole-tree pass.  A plain run regenerates
        // their sections and leaves their output blocks as they are.
        readmefile.evalcmd = _db.cmdline.evalcmd && (_db.cmdline.tut || !readmefile.tut);

        if (readmefile.select) {
            verblog("abt_md: select "<<readmefile.gitfile);
        }
    }ind_end;

    ind_beg(_db_ctype_curs,ctype,_db) {
        if (abt_md::FField *field=c_field_Find(ctype,0)) {
            field->ispkey=true;
        }
    }ind_end;

    // count number of selected md files
    int nselect=0;
    ind_beg(_db_readmefile_curs,readmefile,_db) {
        nselect += readmefile.select;
    }ind_end;

    // A link check covers the whole graph, so refuse a narrowed -check before any readme is
    // processed; -update on a selection says it checked no links.
    bool wholetree = nselect == readmefile_N();
    if (_db.cmdline.check && !wholetree) {
        prerr("abt_md.narrow_check"
              <<Keyval("nselect",nselect)
              <<Keyval("nreadmefile",readmefile_N())
              <<Keyval("comment","-check reads every readme; drop -readmefile and -ns, or use -update to regenerate a selection"));
        algo_lib::_db.exit_code++;
    }

    // README.md copies the readmefile of the one package the tree marks current; none writes no
    // README.md, and two are refused.
    if (c_current_N() > 1) {
        prerr("abt_md.current"
              <<Keyval("ncurrent",c_current_N())
              <<Keyval("comment","at most one dev.package row may say current:Y; its readmefile is copied to README.md"));
        algo_lib::_db.exit_code++;
    }

    // Process the selected readmes.  An empty selection is an error, unless the
    // selection string was empty, which updates the top-level readme alone.
    if (algo_lib::_db.exit_code==0 && (_db.cmdline.readmefile.expr != "" || _db.cmdline.ns.expr != "")) {
        int nmatch=0;
        // Make two passes: first every file except README.md, then the files named
        // README.md, because a README.md holds table-of-contents references that extract
        // data from files in the same directory.
        for (int pass=0; pass<2; pass++) {
            ind_beg(_db_readmefile_curs,readmefile,_db) {
                algo::strptr name=Pathcomp(readmefile.gitfile,"/RR");
                if (readmefile.select && ((name=="README.md") == (pass==1))) {
                    nmatch++;
                    ProcessReadme(readmefile);
                }
            }ind_end;
        }
        if (!nmatch) {
            prlog("abt_md.nomatch"
                  <<Keyval("comment","no readmes matched selection. see `acr readme` for the full list"));
            algo_lib::_db.exit_code++;
        }
    }
    // carry the titles recorded above into data/dev/readmefile.ssim.
    Main_SaveReadmetitle();
    // Flush the batched acr_compl validation requests; one fork covers every queued
    // command line.
    Main_RunBatchCheck();
    // Resolve the collected acr keys; one fork covers every queued key.
    Main_RunKeyCheck();
    // -update implies -check
    if (_db.cmdline.check || _db.cmdline.update) {
        // the width check reads the rule files as written, after this run saved them
        Main_CheckTableWidth();
        if (wholetree) {
            // The mdsection check compares the section table with the whole readmefile pool, so run it
            // with the link check on the whole-tree pass only.
            Main_CheckMdsection();
            CheckLinks();
        } else {
            // -check refused a selection above, so this is a regeneration, which asked for no
            // check.  acr_ed regenerates one namespace's documents when it creates a target, and a
            // line about links would be noise there.
            verblog("abt_md: link checking needs every readme; this run checked none");
        }
    }
    // print anchors out
    if (_db.cmdline.print && _db.cmdline.anchor) {
        ind_beg(_db_anchor_curs,anchor,_db) {
            prlog("abt_md.anchor"
                  <<Keyval("anchor",anchor.anchor));
        }ind_end;
    }
    // print links out
    if (_db.cmdline.print && _db.cmdline.link) {
        ind_beg(_db_link_curs,link,_db) {
            prlog("abt_md.link"
                  <<Keyval("location",link.location)
                  <<Keyval("text",link.text)
                  <<Keyval("target",link.target));
        }ind_end;
    }
    // Failed readme writes fail the run.  Count them apart from exit_code during the run,
    // so the per-readme save gate reads exit_code as generation status.
    algo_lib::_db.exit_code += _db.n_writefail;
}
