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
// Target: abt_md (exe) -- Tool to generate markdown documentation
// Exceptions: yes
// Source: cpp/abt_md/file_section.cpp -- Read and rewrite a file's marked sections
//

#include "include/algo.h"
#include "include/abt_md.h"

// -----------------------------------------------------------------------------

// Check that the section has no nested code blocks (~~~) inside preformatted blocks
// (```), no unbalanced blocks, and no header of higher significance than its title
// line (a ## inside a ### section).
void abt_md::CheckSection(abt_md::FFileSection &file_section) {
    int title_level=GetHeaderLevel(file_section.title);
    int backticks_start_line=0;
    int codeblock_start_line=0;
    ind_beg(algo::Line_curs,line,file_section.text) {
        int lineno = file_section.firstline + ind_curs(line).i;
        vrfy_(lineno>0);
        if (StartsWithQ(line,"```")) {
            backticks_start_line = backticks_start_line ? 0 : lineno;
        } else if (StartsWithQ(line,"~~~")) {
            codeblock_start_line = codeblock_start_line ? 0 : lineno;
        }
        if (codeblock_start_line && backticks_start_line) {
            prlog(_db.c_readmefile->gitfile<<":"<<lineno
                  <<": "<<"Interleaved code block & performatted block");
            prlog("    "<<line);
        }
        if (!backticks_start_line && !codeblock_start_line) {
            int level=GetHeaderLevel(line);
            if (level > 0 && level <= title_level) {
                prlog(_db.c_readmefile->gitfile<<":"<<lineno
                      <<": "<<"Bad title indentation "<<level<<"; header has "<<title_level);
                prlog("    "<<line);
                algo_lib::_db.exit_code++;
            }
        }
    }ind_end;
    if (backticks_start_line) {
        prlog(_db.c_readmefile->gitfile<<":"<<backticks_start_line<<": "<<"Unterminated preformatted block (```)");
        algo_lib::_db.exit_code++;
    }
    if (codeblock_start_line) {
        prlog(_db.c_readmefile->gitfile<<":"<<codeblock_start_line<<": "<<"Unterminated code block (~~~)");
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

void abt_md::RemoveHttpComments(abt_md::FFileSection &file_section) {
    tempstr text;
    ind_beg(Line_curs,line,file_section.text) {
        if (StartsWithQ(line,"<!-- dev.mdmark")){
            // old style, delete
        } else if (StartsWithQ(line,"<!-- abt_md.")){
            // new style, delete also
        } else {
            text<<line<<eol;
        }
    }ind_end;
    file_section.text=text;
}

// -----------------------------------------------------------------------------

// Scan the section and save human-entered text into the hash ind_human_text.
// dev.mdsection.genlist says where human text begins: a line that matches the
// genlist header string starts a new text, keyed by Pathcomp(line,<key pathcomp>).
void abt_md::SaveHumanText(abt_md::FFileSection &file_section) {
    abt_md::FMdsection &mdsection = *file_section.p_mdsection;
    ind_human_text_Cascdel();
    if (mdsection.genlist != "") {
        abt_md::FHumanText *cur_human_text=&abt_md::ind_human_text_GetOrCreate("");// initial text
        ind_beg(Line_curs,line,file_section.text) {
            if (StartsWithQ(line,mdsection.genlist)) {
                tempstr name=LineKey(line);
                abt_md::FHumanText &ht=abt_md::ind_human_text_GetOrCreate(name);
                cur_human_text=&ht;
            } else {
                cur_human_text->text << line << eol;
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// True when TEXT, the lines saved under one genlist heading, holds a line other than a blank
// line or an anchor abt_md writes.
static bool ProseQ(algo::strptr text) {
    bool ret=false;
    ind_beg(Line_curs,line,text) {
        if (Trimmed(line)!="" && !StartsWithQ(line,"<a href=\"#") && !StartsWithQ(line,"<a name=\"")) {
            ret=true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Scan the section and restore the human text saved earlier, so abt_md can
// regenerate section headings and keep the hand-written annotations.
// The text follows its heading's key: a key new to the list gets a bare heading.
// ORIG is the section's body before the generator ran.  A heading of ORIG whose key the
// generator no longer gives is a section without a row: one that holds prose is reported as
// abt_md.genlist_orphan, and the error keeps the run from saving the document, so the prose
// stays until a person moves or deletes it; a bare one is dropped.  Under -check, which
// writes nothing, a bare one is reported too, and so is a generated heading that ORIG lacks
// (abt_md.genlist_missing), a row without a section.
void abt_md::RestoreHumanText(abt_md::FFileSection &file_section, algo::strptr orig) {
    abt_md::FMdsection &mdsection = *file_section.p_mdsection;
    if (mdsection.genlist != "") {
        cstring newtext;
        if (abt_md::FHumanText *front=abt_md::ind_human_text_Find("")) {
            newtext << Trimmed(front->text) << eol;
        }
        ind_beg(Line_curs,line,file_section.text) {
            newtext << line << eol;
            if (StartsWithQ(line,mdsection.genlist)) {
                tempstr name=LineKey(line);
                if (abt_md::FHumanText *ht=abt_md::ind_human_text_Find(name)) {
                    newtext << Trimmed(ht->text) << eol << eol;
                    ht->used=true;
                } else if (_db.cmdline.check) {
                    prerr(_db.c_readmefile->gitfile<<": abt_md.genlist_missing"
                          <<Keyval("section",file_section.title)
                          <<Keyval("heading",line)
                          <<Keyval("comment","a row gives this heading and the document lacks it; run abt_md on the document and write its prose"));
                    algo_lib::_db.exit_code++;
                }
            }
        }ind_end;
        ind_beg(Line_curs,line,orig) {
            abt_md::FHumanText *ht = StartsWithQ(line,mdsection.genlist) ? abt_md::ind_human_text_Find(LineKey(line)) : NULL;
            bool prose = ht && ProseQ(ht->text);
            if (ht && !ht->used && (prose || _db.cmdline.check)) {
                prerr(_db.c_readmefile->gitfile<<": abt_md.genlist_orphan"
                      <<Keyval("section",file_section.title)
                      <<Keyval("heading",line)
                      <<Keyval("comment","no row gives this heading; add the row, or move or delete the heading and its prose"));
                algo_lib::_db.exit_code++;
            }
            if (ht) {
                ht->used=true;
            }
        }ind_end;
        file_section.text = newtext;
    }
}

// -----------------------------------------------------------------------------

// Insert an anchor in FILE_SECTION for each section and subsection (stripped when
// the section loads for updating), and delete double blank lines outside code
// blocks.  A body with no line but anchors is left empty, so it is not printed.
void abt_md::RewriteAnchors(abt_md::FFileSection &file_section) {
    cstring out;
    int nanchor=0;
    AddAnchor(LineKey(file_section.title),out);
    nanchor++;
    bool backticks=false;
    bool codeblock=false;
    int nlines=0;
    int n_conseq_empty=0;// run of empty lines
    ind_beg(algo::Line_curs,line,file_section.text) {
        int nbefore=out.ch_n;
        bool empty=Trimmed(line)=="";
        n_conseq_empty = !empty ? 0 : n_conseq_empty+1;// count empty lines
        out << line << eol;
        nlines += !empty;
        if (StartsWithQ(line,"```")) {
            backticks=!backticks;
        } else if (StartsWithQ(line,"~~~")) {
            codeblock=!codeblock;
        } else if (!backticks && !codeblock) {
            if (n_conseq_empty>1 || StartsWithQ(line, "<a href=\"#") || StartsWithQ(line,"<a name=\"")) {
                out.ch_n=nbefore;
                nlines -= !empty;
                // strip anchors -- we are regenerating them
            } else {
                int level=GetHeaderLevel(line);
                if (level>=1 && level<=4) {
                    AddAnchor(tempstr()<<LineKey(line), out);
                    nanchor++;
                }
            }
        }
    }ind_end;
    verblog("abt_md.rewrite_anchors"
            <<Keyval("title",file_section.title)
            <<Keyval("nlines",nlines)
            <<Keyval("nanchor",nanchor));
    file_section.text = nlines>0 ? out : cstring();
}

// -----------------------------------------------------------------------------

// Scan for links and anchors in section SECTION
void abt_md::ScanLinksAnchors() {
    ind_beg(abt_md::_db_file_section_curs,file_section,_db) {
        bool backticks=false;
        bool codeblock=false;
        ind_beg(algo::Line_curs,line,file_section.text) {
            if (StartsWithQ(line,"```")) {
                backticks=!backticks;
            } else if (StartsWithQ(line,"~~~")) {
                codeblock=!codeblock;
            } else if (!backticks && !codeblock) {
                tempstr link_text;
                tempstr link_target;
                u8 state(0);
                for (int i=0; i<line.n_elems; i++) {
                    char ch=line.elems[i];
                    switch (state) {
                    case 0: // start
                        if (ch == '[') {
                            state=1; // open bracket
                        }
                        break;
                    case 1: // open bracket
                        if (ch != ']') {
                            link_text<<ch;
                        } else {
                            state = 2; // close bracket
                        }
                        break;
                    case 2: // close bracket
                        if (ch == '(') {
                            state = 3; // open parenthesis
                        } else {
                            // reset, ]( condition is not met
                            state = 0; // start
                            link_text="";
                        }
                        break;
                    case 3: // open parenthesis
                        if (ch != ')' && i<line.n_elems-1) {
                            link_target << ch;
                        } else if (_db.c_readmefile->installed) {
                            // an installed readme's links name files of its origin, which checks them
                            link_text="";
                            link_target="";
                            state = 0; // start again
                        } else {
                            // Take action
                            abt_md::FLink &link = link_Alloc();
                            link.location << _db.c_readmefile->gitfile<<":"<<(file_section.firstline + 1 + ind_curs(line).i);
                            link.text=link_text;
                            link.target=link_target;
                            link_text="";
                            link_target="";
                            state = 0; // start again
                        }
                        break;
                    }
                }
                if (StartsWithQ(line,"<a href=\"")) {
                    strptr name=Pathcomp(line,"\"LR#LR\"LL");
                    abt_md::FAnchor &anchor=anchor_Alloc();
                    anchor.anchor << _db.c_readmefile->gitfile<<"#"<<name;
                    if (!anchor_XrefMaybe(anchor)) {
                        anchor_RemoveLast();
                    }
                }
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Run the commands marked "inline-command: ..." in backtick blocks, and substitute
// their output into the section text.
void abt_md::EvalInlineCommand(abt_md::FFileSection &file_section) {
    abt_md::FReadmefile &readmefile = *_db.c_readmefile;
    cstring out;
    bool inlinecommand=false;
    bool backticks=false;// inside backticks block
    bool codeblock=false;// inside code block
    bool leadempty=true;
    // expand inline-commands
    ind_beg(algo::Line_curs,line,file_section.text) {
        int lineno = file_section.firstline + ind_curs(line).i + 1/*skip title*/;
        if (line=="" && leadempty) {
            // ignore leading empty line
        } else if ((codeblock || backticks) && StartsWithQ(line,"inline-command: ")) {
            out << line << eol;
            verblog(readmefile.gitfile<<": eval "<<line);
            tempstr cmd(Pathcomp(line," LR"));
            int rc=0;
            algo::strptr tempfile("temp/abt_md.out");
            if (readmefile.sandbox) {
                command::sandbox_proc sandbox;
                sandbox.cmd.name.expr = dev_Sandbox_sandbox_abt_md;
                sandbox.cmd.q = true;
                cmd_Alloc(sandbox.cmd) << cmd;
                sandbox.proc.fstdout << ">" << tempfile;
                sandbox.proc.fstderr = ">&1";
                rc = sandbox_Exec(sandbox);
            } else {
                command::bash_proc bash;
                bash.cmd.c = cmd;
                bash.proc.fstdout << ">" << tempfile;
                bash.proc.fstderr = ">&1";
                rc = bash_Exec(bash);
            }
            if (rc) {
                // RC is the child's raw wait status: a command that exited 1 yields 256, and a
                // signal kill yields the signal number.  Every other diagnostic adds one error to
                // the exit code, so count the failure here and do not store RC.  The output
                // tail names the cause, since the rewritten doc stays only in this checkout.
                prerr(readmefile.gitfile<<":"<<lineno<<": command failed ("<<algo::DescribeWaitStatus(rc)<<"): "<<cmd
                      <<"; its output ends: "<<ch_LastN(algo::FileToString(tempfile,algo::FileFlags()),2000));
                algo_lib::_db.exit_code++;
            }
            // An empty filter takes the output as it comes, as cat does.  Read it as a default
            // and do not write it onto the record, which is the file's own dev.readmefile row
            // that this tool saves, so a written default would land in the ssimfile.
            algo::strptr filter(ch_N(readmefile.filter) > 0 ? algo::strptr(readmefile.filter) : algo::strptr("cat"));
            out << SysEval(tempstr()<<filter<<" <"<<tempfile,FailokQ(true));
            inlinecommand=true;
        } else if (StartsWithQ(line, "```")) {
            out << line << eol;
            inlinecommand=false;
            backticks = !backticks;
        } else if (StartsWithQ(line, "~~~")) {
            out << line << eol;
            inlinecommand=false;
            codeblock = !codeblock;
        } else {
            // Output a regular line unless it is part of command output being replaced.
            if (!inlinecommand) {
                out << line << eol;
            }
        }
        if (line != "") {
            leadempty =false;
        }
    }ind_end;
    file_section.text=out;
}

// Queue for batch validation each stage of command line TEXT (algo::GetShellStages) whose
// first word names an executable namespace, recording LINENO.  A line that holds a $ is
// skipped whole, as are fragments (comment, prompt, indented text, continuation), so of the
// substitutions only a backquoted one reaches the reader, whose commands and the command
// around it are both checked.
static void QueueCommandLine(algo::strptr text, u32 lineno) {
    abt_md::FReadmefile &readmefile = *abt_md::_db.c_readmefile;
    char first = ch_N(text) > 0 ? text.elems[0] : 0;
    bool skip = first == '#' || first == '$' || first == '>'
        || first == ' ' || first == '\t'
        || algo::FindStr(text, "$") != -1
        || StartsWithQ(text, "inline-command:")
        || EndsWithQ(text, "\\");
    if (ch_N(text) > 0 && !skip) {
        // Substitute placeholders before reading the stages, so a `<regex>` is one value
        // and its closing `>` reads as no redirection.
        tempstr subst_buf = algo::SubstPlaceholder(text);
        algo::strptr subst = subst_buf;
        // Check each stage of the line that runs a tool, as the llrecipe citest does: a
        // separator inside quotes is argument text (acr 'ctype:a|b'), a redirection is no
        // option, and the command around a backquoted substitution is checked as well as
        // the substitution's
        algo::StringAry stages;
        algo::GetShellStages(subst, stages);
        ind_beg(algo::StringAry_ary_curs, check_line, stages) {
            strptr first_word = Pathcomp(check_line, " LL");
            strptr basename = Pathcomp(first_word, "/RR");
            abt_md::FNs *ns = abt_md::ind_ns_Find(basename);
            if (ns && ns->nstype == dmmeta_Nstype_exe) {
                abt_md::FCheckReq &req = abt_md::checkreq_Alloc();
                req.id      = ++abt_md::_db.next_checkid;
                req.gitfile = readmefile.gitfile;
                req.lineno  = lineno;
                req.line    = check_line;
                (void)abt_md::ind_checkreq_InsertMaybe(req);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Queue TEXT for existence checking if it reads as a qualified acr key `<ns>.<ssimfile>:<pkey>`,
// recording LINENO.  Admit a short table name only when a table keyed by table names matches.
static bool ShortkeyQ(algo::strptr ssimfile) {
    abt_md::FSsimfile *only = NULL;
    int nfound = 0;
    ind_beg(abt_md::_db_ssimfile_curs, cand, abt_md::_db) {
        if (Pathcomp(cand.ssimfile, ".RR") == ssimfile) {
            only = nfound == 0 ? &cand : NULL;
            nfound++;
        }
    }ind_end;
    bool catalog = false;
    if (only) {
        abt_md::FField *p_field = only->p_ctype ? c_field_Find(*only->p_ctype, 0) : NULL;
        catalog = p_field
            && (only->ssimfile == "dmmeta.ssimfile" || p_field->arg == "dmmeta.Ssimfile");
    }
    return catalog;
}

static void QueueAcrKey(algo::strptr text, u32 lineno) {
    abt_md::FReadmefile &readmefile = *abt_md::_db.c_readmefile;
    int colon = algo::FindStr(text, ":");
    strptr ssimfile = colon == -1 ? strptr() : algo::FirstN(text, colon);
    strptr value = colon == -1 ? strptr() : algo::RestFrom(text, colon + 1);
    bool named = colon > 0 && ch_N(value) > 0
        && (algo::FindStr(ssimfile, ".") != -1 || ShortkeyQ(ssimfile));
    bool keyshape = named
        && algo::FindStr(value, "%") == -1
        && algo::FindStr(value, "<") == -1;
    // Queue the key only when its selecting tuple can be composed.  A span naming no
    // ssimfile is prose, and a span with no determinable pkey has no tuple to send.
    if (keyshape && ch_N(abt_md::AcrKeyTuple(text)) > 0) {
        abt_md::FCheckKey &checkkey = abt_md::ind_checkkey_GetOrCreate(text);
        if (!ch_N(checkkey.gitfile)) {
            checkkey.gitfile = readmefile.gitfile;
            checkkey.lineno  = lineno;
        }
    }
}

// -----------------------------------------------------------------------------

// Queue each inline `...` span on LINE for the check it answers to, taking spans in pairs;
// the text between two spans is not scanned.
static void QueueInlineSpan(algo::strptr line, u32 lineno) {
    int open = -1;
    for (int i = 0; i < line.n_elems; i++) {
        if (line.elems[i] == '`') {
            if (open == -1) {
                open = i;
            } else {
                strptr span(line.elems + open + 1, i - open - 1);
                QueueCommandLine(Trimmed(span), lineno);
                QueueAcrKey(Trimmed(span), lineno);
                open = -1;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Queue every command line of the current readme (bash or unlabeled fences, inline spans)
// for Main_RunBatchCheck.  Labeled fences of other languages are skipped.
void abt_md::CheckCommandLines() {
    ind_beg(abt_md::_db_file_section_curs,file_section,_db) {
        bool backticks = false;
        bool skip_block = false;
        ind_beg(algo::Line_curs, line, file_section.text) {
            int lineno = file_section.firstline + ind_curs(line).i + 1;
            if (StartsWithQ(line, "```")) {
                backticks = !backticks;
                if (backticks) {
                    strptr lang = Trimmed(RestFrom(line, 3));
                    skip_block = ch_N(lang) > 0
                        && lang != "bash"
                        && lang != "sh";
                }
            } else if (backticks) {
                if (!skip_block) {
                    QueueCommandLine(line, lineno);
                }
            } else {
                QueueInlineSpan(line, lineno);
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Run the generator of FILE_SECTION's mdsection, which may generate content or replace section
// fields; when the section has a genlist, the prose under each heading survives by its key
// (SaveHumanText, RestoreHumanText).
void abt_md::GenerateSection(abt_md::FFileSection &file_section) {
    algo::cstring orig;
    orig = file_section.text;
    SaveHumanText(file_section);
    file_section.p_mdsection->step(file_section);
    RestoreHumanText(file_section, orig);
}

// -----------------------------------------------------------------------------

// Under -check, which runs no generator to write, run the generator of FILE_SECTION in
// memory when its mdsection has a genlist and reaches the document, so RestoreHumanText
// reports each row without a heading and each heading without a row; the section's title
// and body stay as loaded.
void abt_md::CheckGenlist(abt_md::FFileSection &file_section) {
    if (file_section.p_mdsection->genlist != "" && GenSectionQ(*file_section.p_mdsection,*_db.c_readmefile)) {
        algo::cstring title;
        title = file_section.title;
        algo::cstring text;
        text = file_section.text;
        GenerateSection(file_section);
        file_section.title = title;
        file_section.text = text;
    }
}

// -----------------------------------------------------------------------------

// Update and evaluate one section:
// 1. Run the generator when the mdsection's regx matches; SaveHumanText keeps human text.
// 2. Evaluate the inline commands, in a sandbox when specified.
// 3. Rescan, generate anchors and save links into the global tables.
// 4. Check that the body has balanced backticks.
void abt_md::UpdateSection(abt_md::FFileSection &file_section) {
    // evaluate section content if it's not fully generated
    abt_md::FReadmefile &readmefile = *_db.c_readmefile;
    abt_md::FMdsection &mdsection = *file_section.p_mdsection;
    verblog("abt_md.update_section_begin"
            <<Keyval("mdsection",mdsection.mdsection)
            <<Keyval("title",file_section.title)
            <<Keyval("sortkey",file_section.sortkey)
            <<Keyval("length",ch_N(file_section.text)));
    RemoveHttpComments(file_section);
    if (GenSectionQ(mdsection,readmefile)) {
        // Run the generator, which may generate content or replace section fields.
        GenerateSection(file_section);
    }
    if (readmefile.evalcmd) {
        EvalInlineCommand(file_section);
    }
    RewriteAnchors(file_section);
    CheckSection(file_section);
    verblog("abt_md.update_section_end"
            <<Keyval("mdsection",mdsection.mdsection)
            <<Keyval("title",file_section.title)
            <<Keyval("length",ch_N(file_section.text)));
}

// -----------------------------------------------------------------------------

bool abt_md::TitleQ(abt_md::FFileSection &section) {
    return section.p_mdsection && section.p_mdsection->mdsection == abt_md_mdsection_Title.mdsection;
}

// -----------------------------------------------------------------------------

// Load READMEFILE into FILE_SECTION records; only #, ## and ### lines outside fences start a
// section, and the lines before the first one, such as a skill's front matter, go to
// READMEFILE.preamble as written.  Return false on a git conflict marker defect, so the
// caller does not rewrite.
bool abt_md::LoadSections(abt_md::FReadmefile &readmefile) {
    algo_lib::Reset(_db.R);// clean up
    if (readmefile.p_ns) {
        Set(_db.R,"$ns",readmefile.p_ns->ns);
    }
    file_section_RemoveAll();
    ch_RemoveAll(readmefile.preamble);
    abt_md::FFileSection *cur_section=NULL;
    bool backticks=false;// inside backticks block
    bool codeblock=false;// inside code block
    bool in_conflict=false;// between <<<<<<< and >>>>>>>
    bool region_has_header=false;// a real section header seen in the open region
    bool spans_header=false;// some region straddled a section header
    int open_lineno=0;// line of the unclosed <<<<<<<
    ind_beg(algo::FileLine_curs,line,readmefile.gitfile) {
        int lineno=ind_curs(line).i+1;
        bool is_begin = StartsWithQ(line,"<<<<<<< ") || line=="<<<<<<<";
        bool is_sep   = line=="=======" || StartsWithQ(line,"||||||| ") || line=="|||||||";
        bool is_end   = StartsWithQ(line,">>>>>>> ") || line==">>>>>>>";
        if ((is_begin && in_conflict) || ((is_sep || is_end) && !in_conflict)) {
            prerr(readmefile.gitfile<<":"<<lineno<<": "
                  <<Keyval("comment","orphaned git conflict marker baked into committed file; resolve by hand"));
            algo_lib::_db.exit_code++;
        }
        if (is_begin && !in_conflict) {
            in_conflict=true;
            region_has_header=false;
            open_lineno=lineno;
        } else if (is_end && in_conflict) {
            spans_header = spans_header || region_has_header;
            in_conflict=false;
        }
        bool skip=false;
        if (StartsWithQ(line,"```")) {
            backticks=!backticks;
        } else if (StartsWithQ(line,"~~~")) {
            codeblock=!codeblock;
        } else if (!backticks && !codeblock) {
            int level=GetHeaderLevel(line);
            if (level>=1 && level<=3) {
                if (in_conflict) {
                    region_has_header=true;
                }
                cur_section=&file_section_Alloc();
                cur_section->title=line;
                cur_section->p_mdsection = &abt_md_mdsection_Content;// generic content
                cur_section->firstline = lineno;
                ind_beg(_db_mdsection_curs,mdsection,_db) {
                    // don't match title unless it's the first ##
                    if (&mdsection == &abt_md_mdsection_Title && zd_file_section_N(abt_md_mdsection_Title)>0) {
                        continue;
                    }
                    if (Regx_Match(mdsection.regx_match,cur_section->title)) {
                        cur_section->p_mdsection=&mdsection;
                    }
                }ind_end;
                verblog(readmefile.gitfile<<":"<<cur_section->firstline
                        <<Keyval("section",line)
                        <<Keyval("mdsection",cur_section->p_mdsection->mdsection)
                        <<Keyval("gen",GenSectionQ(*cur_section->p_mdsection,readmefile))
                        );
                cur_section->sortkey=Sortkey(*cur_section->p_mdsection, file_section_N());
                cur_section->select=Regx_Match(_db.cmdline.section,line);
                vrfy_(file_section_XrefMaybe(*cur_section));// index by mdsection
                skip=true;
            }
        }
        if (!skip) {
            if (cur_section) {
                cur_section->text << line << eol;
            } else {
                readmefile.preamble << line << eol;
            }
        }
    }ind_end;
    if (in_conflict) {
        prerr(readmefile.gitfile<<":"<<open_lineno<<": "
              <<Keyval("comment","unterminated git conflict marker (no >>>>>>>); resolve by hand"));
        algo_lib::_db.exit_code++;
        spans_header=true;
    }
    return !spans_header;
}

// -----------------------------------------------------------------------------

// Print a single section to string
void abt_md::PrintSection(abt_md::FFileSection &file_section, cstring &out) {
    out << TrimmedRight(file_section.title) << eol;
    out << TrimmedRight(file_section.text) << eol;
}

// -----------------------------------------------------------------------------

// Print the current readme's preamble, then all sections to OUT, deleting empty ones
// except the title and generated sections.  Pipe tables come out aligned (AlignTables).
void abt_md::PrintSections(cstring &out) {
    algo::ListSep sep("\n");
    strptr preamble = _db.c_readmefile->preamble;
    if (Trimmed(preamble) != "") {
        out << sep << TrimmedRight(preamble) << eol;
    }
    ind_beg(abt_md::_db_bh_file_section_curs,file_section,_db) {
        bool select = file_section.select || !_db.cmdline.dry_run;
        select = select && (file_section.p_mdsection == &abt_md_mdsection_Title || Trimmed(file_section.text) != "");
        if (select) {
            out << sep;
            PrintSection(file_section,out);
        }
    }ind_end;
    out = AlignTables(out);
}
