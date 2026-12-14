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
// Target: llrule (exe) -- Select the agent rulesets of a path or target, print them, and load them into a session
// Exceptions: yes
// Source: cpp/llrule/llrule.cpp
//
// This file loads the llrule tables of a checkout, selects rulesets by name, path or
// target, orders a selection so that each ruleset follows the rulesets it depends on,
// and prints it in each output format.  A link maps a checkout path to the rulesets an
// edit of it loads: each dev.llrulepath prefix, each file dev.targsrc lists (its
// target's edit rulesets: those linked to the target, then those linked to each library
// it links directly), and <dir>/* (the edit rulesets that every target with a file in
// dir shares), which a file no target lists yet takes.

#include "include/algo.h"
#include "include/llrule.h"
#include "include/lib_git.h"

// Return the directory that holds PATH, without a trailing slash: /a/b gives /a, /a gives
// /, and a bare name gives "".
tempstr llrule::GetParentDir(strptr path) {
    strptr dir = algo::GetDirName(path);
    return tempstr(ch_N(dir) > 1 ? algo::ch_FirstN(dir, ch_N(dir) - 1) : dir);
}

// Return the checkout that holds directory DIR: the nearest directory at or above it with
// data/dev/llruleset.ssim, or FALLBACK when no directory above DIR has one.
tempstr llrule::FindTop(strptr dir, strptr fallback) {
    tempstr cur(dir);
    tempstr ret;
    bool root = false;
    while (ret == "" && !root) {
        root = cur == "/" || cur == "";
        if (algo::FileQ(algo::DirFileJoin(cur, "data/dev/llruleset.ssim"))) {
            ret = cur;
        }
        cur = llrule::GetParentDir(cur);
    }
    return ret == "" ? tempstr(fallback) : ret;
}

// Return the checkout whose rules -in names, relative to the current directory: the
// nearest directory at or above -in with data/dev/llruleset.ssim, else the directory that
// holds -in; "" when -in is empty, so the caller finds the checkout from its own input.
tempstr llrule::GetInTop() {
    strptr in(llrule::_db.cmdline.in);
    tempstr path(in != "" ? llrule::ResolvePath(in, algo::GetCurDir()) : tempstr());
    return path != "" ? llrule::FindTop(path, llrule::GetParentDir(path)) : tempstr();
}

// Return whether checkout path REL is a file that a generator writes, one below a
// directory a dev.gendir row names (lib_git::FindGendir).  Nobody edits one by hand, and
// amc rewrites one per target at a time, so a generated file selects no target.
bool llrule::GeneratedQ(strptr rel) {
    return lib_git::FindGendir(rel) != NULL;
}

// Add ruleset RS to the rulesets that link KEY loads, once.
static void AddLink(strptr key, llrule::FLlruleset &rs) {
    (void)llrule::c_llruleset_ScanInsertMaybe(llrule::ind_link_GetOrCreate(key), rs);
}

// Return whether an edit of a file of target TARGET loads ruleset RS.
static bool TargetEditsQ(llrule::FTarget &target, llrule::FLlruleset &rs) {
    bool ret = false;
    ind_beg(llrule::target_c_editrs_curs, linked, target) {
        ret = ret || &linked == &rs;
    }ind_end;
    return ret;
}

// Fill each target's edit rulesets: the rulesets linked to it, then those linked to each
// library it links directly (a dev.targdep row), so a rule about how a caller uses
// algo_lib reaches an edit of acr.  A library's own libraries stay out: the rules of a
// library its library links govern code the target does not call.
static void ComputeEditRulesets() {
    ind_beg(llrule::_db_target_curs, target, llrule::_db) {
        ind_beg(llrule::target_c_llruleset_curs, rs, target) {
            (void)llrule::c_editrs_ScanInsertMaybe(target, rs);
        }ind_end;
    }ind_end;
    ind_beg(llrule::_db_targdep_curs, targdep, llrule::_db) {
        llrule::FTarget *lib = llrule::ind_target_Find(parent_Get(targdep));
        if (lib) {
            llrule::FTarget &target = llrule::ind_target_GetOrCreate(target_Get(targdep));
            ind_beg(llrule::target_c_llruleset_curs, rs, *lib) {
                (void)llrule::c_editrs_ScanInsertMaybe(target, rs);
            }ind_end;
        }
    }ind_end;
}

// Fill the link table from the loaded rows (see the file comment): an edit of a target's
// file loads the rulesets linked to the target and to each library it links directly
// (see ComputeEditRulesets).
static void ComputeLinks() {
    ind_beg(llrule::_db_llruletarget_curs, llruletarget, llrule::_db) {
        llrule::FLlruleset &rs = llrule::ind_llruleset_FindX(llruleset_Get(llruletarget));
        (void)llrule::c_llruleset_ScanInsertMaybe(llrule::ind_target_GetOrCreate(target_Get(llruletarget)), rs);
    }ind_end;
    ComputeEditRulesets();
    ind_beg(llrule::_db_llrulepath_curs, llrulepath, llrule::_db) {
        AddLink(path_Get(llrulepath), llrule::ind_llruleset_FindX(llruleset_Get(llrulepath)));
    }ind_end;
    ind_beg(llrule::_db_targsrc_curs, targsrc, llrule::_db) {
        llrule::FLink &link = llrule::ind_link_GetOrCreate(src_Get(targsrc));
        llrule::FTarget &target = llrule::ind_target_GetOrCreate(target_Get(targsrc));
        if (!llrule::GeneratedQ(src_Get(targsrc))) {
            ind_beg(llrule::target_c_editrs_curs, rs, target) {
                (void)llrule::c_llruleset_ScanInsertMaybe(link, rs);
            }ind_end;
            tempstr dirkey(tempstr() << algo::GetDirName(src_Get(targsrc)) << "*");
            (void)llrule::c_target_ScanInsertMaybe(llrule::ind_link_GetOrCreate(dirkey), target);
        }
    }ind_end;
    ind_beg(llrule::_db_link_curs, link, llrule::_db) {
        if (c_target_N(link) > 0) {
            ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
                bool common = true;
                ind_beg(llrule::link_c_target_curs, target, link) {
                    common = common && TargetEditsQ(target, rs);
                }ind_end;
                if (common) {
                    llrule::c_llruleset_Insert(link, rs);
                }
            }ind_end;
        }
    }ind_end;
}

// Set the level of each ruleset, the length of the longest dev.llrulesetdep chain below
// it, and refuse a cycle, since no ruleset of a cycle loads after the rulesets it depends
// on.  Each round raises a level by one at most, so a chain settles within one round per
// ruleset, and a level that still moves after that lies on a cycle.
static void ComputeLevels() {
    bool changed = true;
    int round = 0;
    while (changed && round <= llrule::llruleset_N()) {
        changed = false;
        ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
            i32 level = 0;
            ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, rs) {
                level = i32_Max(level, dep.p_dep->level + 1);
            }ind_end;
            changed = changed || level != rs.level;
            rs.level = level;
        }ind_end;
        round++;
    }
    tempstr cycle;
    ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
        if (rs.level >= llrule::llruleset_N()) {
            cycle << " " << rs.llruleset;
        }
    }ind_end;
    vrfy(!changed, tempstr() << "dev.llrulesetdep holds a cycle through" << cycle);
}

// Load the llrule tables of checkout TOP, from TOP/data, then compute the links and the
// levels.  Set _db.top to TOP.  The load is recursive, so lib_git gets dev.gendir.
void llrule::LoadTables(strptr top) {
    llrule::_db.top = top;
    vrfy(llrule::LoadTuplesMaybe(algo::DirFileJoin(top, "data"), true), algo_lib::DetachBadTags());
    ComputeLinks();
    ComputeLevels();
}

// Select ruleset RS: the ordering step adds the rulesets it depends on.
void llrule::SelectRuleset(llrule::FLlruleset &rs) {
    llrule::c_sel_Insert(rs);
}

// Select the rulesets that link KEY loads; return whether the link exists.
static bool SelectLinkMaybe(strptr key) {
    llrule::FLink *link = llrule::ind_link_Find(key);
    if (link) {
        ind_beg(llrule::link_c_llruleset_curs, rs, *link) {
            llrule::SelectRuleset(rs);
        }ind_end;
    }
    return link != NULL;
}

// Select the rulesets an edit of checkout path REL loads: those of each prefix, root
// first, the way an ACL reads from the top: cpp/abt/main.cpp gives /, cpp/, cpp/abt/ and
// cpp/abt/main.cpp.  A file that no link names, such as a new source file no target lists
// yet, takes the rulesets every target with a file in its directory links, so a Write of
// cpp/amc/new.cpp loads amc's before acr_ed -create -srcfile lists it.  With ROOT
// false, the root's rulesets are left out.
void llrule::SelectPath(strptr rel, bool root) {
    if (root) {
        (void)SelectLinkMaybe("/");
    }
    int k = 0;
    while (k < rel.n_elems) {
        int end = k;
        while (end < rel.n_elems && rel.elems[end] != '/') {
            end++;
        }
        bool leaf = end == rel.n_elems;
        tempstr key(algo::ch_FirstN(rel, leaf ? end : end + 1));
        if (!SelectLinkMaybe(key) && leaf && !llrule::GeneratedQ(rel)) {
            (void)SelectLinkMaybe(tempstr() << algo::GetDirName(rel) << "*");
        }
        k = end + 1;
    }
}

// Return PATH relative to checkout TOP, or "" when it lies outside TOP or is TOP.
tempstr llrule::GetRelpath(strptr path, strptr top) {
    tempstr dir(tempstr() << top << "/");
    return algo::StartsWithQ(path, dir) ? tempstr(algo::ch_RestFrom(path, ch_N(dir))) : tempstr();
}

// Return PATH, relative to directory CWD unless absolute, with every link resolved,
// whether or not it exists (algo::GetFullPathMissing), so a Write of a new file through
// .claude/skills reaches .agents/skills, even under directories it creates; a path
// that a link loop leaves unresolved keeps its name.
tempstr llrule::ResolvePath(strptr path, strptr cwd) {
    tempstr full(algo::StartsWithQ(path, "/") ? tempstr(path) : algo::DirFileJoin(cwd, path));
    tempstr real(algo::GetFullPathMissing(full));
    return real != "" ? real : full;
}

// Return PATH, relative to directory CWD unless absolute, with . and .. removed and no
// link resolved: run/<dataset>/x.ssim keeps its name, though run/<dataset> links out of
// the checkout.
tempstr llrule::GetLexicalPath(strptr path, strptr cwd) {
    tempstr full(algo::StartsWithQ(path, "/") ? tempstr(path) : algo::DirFileJoin(cwd, path));
    algo::StringAry part;
    ind_beg(algo::Sep_curs, word, full, '/') {
        if (word == "..") {
            if (ary_N(part) > 0) {
                ary_RemoveLast(part);
            }
        } else if (word != "" && word != ".") {
            ary_Alloc(part) = word;
        }
    }ind_end;
    tempstr ret;
    ind_beg(algo::StringAry_ary_curs, word, part) {
        ret << "/" << word;
    }ind_end;
    return ret;
}

// Select the rulesets an edit of file PATH, relative to directory CWD, loads (see
// SelectPath), by its name with every link resolved, and by its name as written: an edit
// through .claude/skills loads the rulesets of .agents/skills, and an edit under
// run/<dataset>/, a link to a dataset outside the checkout, those linked to run/<dataset>/.
// The path is relative to the file's own checkout, _db.srctop, the nearest one that
// holds it, else _db.top, so a file of one worktree selects by its path the rows of
// the checkout whose tables loaded.  Set _db.src to the file's checkout path, links
// resolved, whose header comment the output carries (see GetHeaderComment).
void llrule::SelectFile(strptr path, strptr cwd) {
    tempstr real(llrule::ResolvePath(path, cwd));
    llrule::_db.srctop = llrule::FindTop(llrule::GetParentDir(real), llrule::_db.top);
    llrule::_db.src = llrule::GetRelpath(real, llrule::_db.srctop);
    llrule::SelectPath(llrule::_db.src, true);
    llrule::SelectPath(llrule::GetRelpath(llrule::GetLexicalPath(path, cwd), llrule::_db.srctop), false);
}

// Return the key under which the session file records the header comment of the
// selected file _db.src: its absolute path, so the same checkout path in two worktrees
// gives two keys.
tempstr llrule::GetSrcKey() {
    return algo::DirFileJoin(llrule::_db.srctop, llrule::_db.src);
}

// Return the header comment of the selected file _db.src, read by src from its checkout:
// the line "<path>:", then the comment lines, each indented four spaces, a blank line left
// blank.  A file header holds the rules that govern that one file.  Return "" when no file
// is selected, its header has no comment, or src_ed fails (a new file, which no dev.gitfile
// row lists); with SKIPLOADED, also when the session file holds the file.  The src_ed that
// runs is the one of checkout _db.home; it reads the tables and the file of _db.srctop and
// writes nothing, so an edit in a foreign checkout runs none of that checkout's code.  The
// command line quotes the program's path as it quotes the arguments, since a checkout path
// may hold a blank.
tempstr llrule::GetHeaderComment(bool skiploaded) {
    strptr rel = llrule::_db.src;
    bool want = rel != "" && !(skiploaded && llrule::ind_sesssrc_Find(llrule::GetSrcKey()));
    command::src_ed src;
    src.in = algo::DirFileJoin(llrule::_db.srctop, "data");
    (void)command::gitfile_ReadStrptrMaybe(src, rel);
    command::where_Alloc(src) << "srcblocktype:srccomment";
    command::field_Alloc(src) << "comment";
    src.text = true;
    tempstr cmd(algo::strptr_ToBash(algo::DirFileJoin(llrule::_db.home, "bin/src_ed")));
    cmd << " ";
    command::src_ed_PrintArgv(src, cmd);
    tempstr comment(want ? llrule::RunInTop(llrule::_db.srctop, cmd) : tempstr());
    tempstr ret;
    if (ch_N(Trimmed(comment))) {
        ret << rel << ":" << eol;
        strptr text = TrimmedRight(comment);
        ind_beg(algo::Line_curs, line, text) {
            ret << (ch_N(line) ? strptr("    ") : strptr()) << line << eol;
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Prepare the process to run tools, once _db.home is known and before the first
// RunInTop: set PATH to _db.home's bin and the system directories alone, and move to /,
// since algo::SysEval finds bash in the current directory before PATH.  So neither the
// PATH llrule got, whose relative entry such as bin names a directory of whichever
// checkout the session stands in, nor the directory llrule started in, nor the checkout
// of the edit chooses a program the hook runs.  Every path llrule reads after this call
// is absolute.
void llrule::SetToolEnv() {
    tempstr path;
    if (llrule::_db.home != "") {
        path << llrule::_db.home << "/bin:";
    }
    path << "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    vrfy(setenv("PATH", Zeroterm(path), 1) == 0, "llrule: PATH could not be set");
    vrfy(chdir("/") == 0, "llrule: the directory of the tools could not be set");
}

// Run shell command CMD in checkout TOP, for _db.timeout
// seconds at most, and return what it prints on stdout, up to 1 MB; its stderr is
// dropped.  The limit reaches every process CMD starts, so a child that hangs ends, and
// the hook, which holds the session file's lock, answers in time.  A command that fails
// or times out returns what it printed, often "", as does a tool missing from the
// checkout.  Each program that runs, the bash around CMD among them, resolves through the
// PATH that SetToolEnv set, and GNU timeout runs by its path (algo::GnuTimeoutPath).
// With no _db.home, a binary that places no checkout of its own, nothing runs and the
// result is "", since a relative tool path would name the program of checkout TOP.
tempstr llrule::RunInTop(strptr top, strptr cmd) {
    tempstr line;
    line << "cd " << algo::strptr_ToBash(top) << " && " << algo::GnuTimeoutPath() << " -k 1 " << llrule::_db.timeout
         << " bash -c " << algo::strptr_ToBash(cmd) << " 2>/dev/null";
    return llrule::_db.home != "" ? tempstr(algo::SysEval(line, algo::FailokQ(true), 1024 * 1024)) : tempstr();
}

// Return the output of each recipe with run:Y, its $ns bound to the key of ruleset RS,
// when RS names a target: the namespace's map, such as its Steps function.  Return ""
// for a ruleset that names no target, such as cpp or writing, and when the tables come
// from a checkout other than _db.home: a hook event in a foreign checkout runs none of
// that checkout's recipes.
static tempstr GetRunRecipes(llrule::FLlruleset &rs) {
    tempstr out;
    if (llrule::ind_target_Find(rs.llruleset) && llrule::_db.top == llrule::_db.home) {
        algo_lib::Replscope R;
        Set(R, "$ns", rs.llruleset);
        ind_beg(llrule::_db_llrecipe_curs, llrecipe, llrule::_db) {
            if (llrecipe.run) {
                out << llrule::RunInTop(llrule::_db.top, Subst(R, llrecipe.cmd));
            }
        }ind_end;
    }
    return out;
}

// Order the selection into c_want: add the rulesets each selected ruleset depends on,
// then list them by level, each level in selection order, so a ruleset follows every
// ruleset it depends on: cpp, openacr, then amc.  With SKIPLOADED, leave out
// the rulesets the session file holds as loaded.
void llrule::OrderSelection(bool skiploaded) {
    // c_sel grows while it is read, so read it by index
    for (i64 k = 0; k < c_sel_N(); k++) {
        ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, *c_sel_Find(k)) {
            llrule::c_sel_Insert(*dep.p_dep);
        }ind_end;
    }
    i32 maxlevel = 0;
    ind_beg(llrule::_db_c_sel_curs, rs, llrule::_db) {
        maxlevel = i32_Max(maxlevel, rs.level);
    }ind_end;
    for (i32 level = 0; level <= maxlevel; level++) {
        ind_beg(llrule::_db_c_sel_curs, rs, llrule::_db) {
            if (rs.level == level && !(skiploaded && rs.loaded)) {
                llrule::c_want_Insert(rs);
            }
        }ind_end;
    }
}

// Return the display name of ruleset RS: its title, else its key.
static strptr GetTitle(llrule::FLlruleset &rs) {
    return ch_N(rs.title) > 0 ? strptr(rs.title) : strptr(rs.llruleset);
}

// Return the markdown file of ruleset RS, or "" when it has none.
static strptr GetRulefile(llrule::FLlruleset &rs) {
    return rs.c_llrulefile ? strptr(rs.c_llrulefile->gitfile) : strptr();
}

// Return the text of markdown file GITFILE of checkout _db.top, or "" when the path,
// its links resolved, leaves the checkout or names no regular file.  A hook event in a
// foreign checkout loads that checkout's tables, so a row there could otherwise name
// any file the user can read (a gitfile of ../ steps or a link out) and hand it to the model.
static tempstr ReadRulefile(strptr gitfile) {
    tempstr top(algo::GetFullPath(llrule::_db.top));
    tempstr path(algo::GetFullPath(algo::DirFileJoin(llrule::_db.top, gitfile)));
    bool inside = top != "" && algo::StartsWithQ(path, tempstr() << top << "/") && algo::FileQ(path);
    return inside ? algo::FileToString(path) : tempstr();
}

// Append to OUT the line PREFIX followed by VALUE, when VALUE is not empty.
static void PutAttrLine(strptr prefix, strptr value, algo::cstring &out) {
    if (value != "") {
        out << prefix << value << eol;
    }
}

// Append to OUT the lines that head ruleset RS in pc form: the ruleset line, then a line
// each for its paths, targets and dependencies.
static void PutHead(llrule::FLlruleset &rs, algo::cstring &out) {
    strptr comment = ch_N(rs.comment) > 0 ? strptr(rs.comment) : GetRulefile(rs);
    out << "ruleset " << rs.llruleset << ": " << comment << eol;
    tempstr paths;
    tempstr targets;
    tempstr deps;
    ind_beg(llrule::llruleset_c_llrulepath_curs, llrulepath, rs) {
        paths << " " << path_Get(llrulepath);
    }ind_end;
    ind_beg(llrule::llruleset_c_llruletarget_curs, llruletarget, rs) {
        targets << " " << target_Get(llruletarget);
    }ind_end;
    ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, rs) {
        deps << " " << dep.p_dep->llruleset;
    }ind_end;
    PutAttrLine("path:", paths, out);
    PutAttrLine("target:", targets, out);
    PutAttrLine("dep:", deps, out);
}

// Return the level of markdown heading LINE (## gives 2), or 0 when LINE is no heading.
static int GetHeadingLevel(strptr line) {
    int k = 0;
    while (k < line.n_elems && line.elems[k] == '#') {
        k++;
    }
    return k > 0 && k < line.n_elems && line.elems[k] == ' ' ? k : 0;
}

// Append to OUT markdown file TEXT of ruleset RS, shown at path GITFILE, as a ruleset
// loads it after its rules: whole when the ruleset has no rules and the head HEADLEN and
// the file fit the cap; else its headings with line numbers, and its Invariants section
// when the ruleset has no rules to state them.
static void PutRulefile(llrule::FLlruleset &rs, strptr gitfile, strptr text, int headlen, algo::cstring &out) {
    bool norule = c_llrule_N(rs) == 0;
    int nline = 0;
    frep_(k, ch_N(text)) {
        nline += text.elems[k] == '\n' ? 1 : 0;
    }
    if (norule && ch_N(text) + headlen <= llrule::_db.cap) {
        out << text;
    } else {
        out << gitfile << " " << (norule ? "has" : "explains these rules in") << " " << nline
            << " lines; its headings follow, with line numbers.  Read the sections the change touches." << eol;
        tempstr inv;
        int invlevel = 0;
        int lineno = 0;
        ind_beg(algo::Line_curs, line, text) {
            int level = GetHeadingLevel(line);
            lineno++;
            invlevel = level > 0 && level <= invlevel ? 0 : invlevel;
            if (invlevel > 0) {
                inv << line << eol;
            }
            if (level > 0) {
                out << lineno << ": " << line << eol;
            }
            if (level > 0 && norule && algo::FindStr(line, "Invariants") >= 0) {
                invlevel = level;
            }
        }ind_end;
        PutAttrLine("Invariants:\n", inv, out);
    }
}

// Append ruleset RS to OUT in pc form, the text a session gets: its head (see PutHead),
// a line `rule <name>: <text>` per rule, a line `recipe <name>: <cmd>  # <comment>` per
// recipe, the output of the recipes that run for a namespace (see GetRunRecipes) when
// RUN is set, then its markdown file (see PutRulefile).
void llrule::PutPc(llrule::FLlruleset &rs, bool run, algo::cstring &out) {
    tempstr head;
    PutHead(rs, head);
    out << head;
    ind_beg(llrule::llruleset_c_llrule_curs, llrule, rs) {
        out << "rule " << name_Get(llrule) << ": " << llrule.text << eol;
    }ind_end;
    ind_beg(llrule::llruleset_c_llrecipe_curs, llrecipe, rs) {
        out << "recipe " << name_Get(llrecipe) << ": " << llrecipe.cmd
            << (ch_N(llrecipe.comment) > 0 ? "  # " : "") << llrecipe.comment << eol;
    }ind_end;
    out << (run ? GetRunRecipes(rs) : tempstr());
    strptr gitfile = GetRulefile(rs);
    if (gitfile != "") {
        PutRulefile(rs, gitfile, ReadRulefile(gitfile), ch_N(head), out);
    }
}

// Append ruleset RS to OUT as markdown: a heading with its title and key, its comment, a
// bullet per rule, a Recipes list with a bullet per recipe, and a link to its markdown
// file.
static void PutMd(llrule::FLlruleset &rs, algo::cstring &out) {
    out << "#### " << GetTitle(rs) << " (`" << rs.llruleset << "`)" << eol << eol;
    tempstr rules;
    ind_beg(llrule::llruleset_c_llrule_curs, llrule, rs) {
        rules << "- `" << name_Get(llrule) << "`: " << llrule.text << eol;
    }ind_end;
    tempstr recipes;
    ind_beg(llrule::llruleset_c_llrecipe_curs, llrecipe, rs) {
        recipes << "- `" << name_Get(llrecipe) << "`: `" << llrecipe.cmd << "`"
                << (ch_N(llrecipe.comment) > 0 ? ": " : "") << llrecipe.comment << eol;
    }ind_end;
    strptr gitfile = GetRulefile(rs);
    PutAttrLine("", tempstr() << rs.comment << (ch_N(rs.comment) > 0 ? "\n" : ""), out);
    PutAttrLine("", tempstr() << rules << (rules != "" ? "\n" : ""), out);
    PutAttrLine("Recipes:\n\n", tempstr() << recipes << (recipes != "" ? "\n" : ""), out);
    if (gitfile != "") {
        out << "Explained in [" << gitfile << "](/" << gitfile << ")" << eol << eol;
    }
}

// Append ruleset RS to OUT as a paragraph: its title with its key and comment, a line per
// rule, the rulesets it follows, and its markdown file.  With BOLD, the title and each
// rule's name are bold.
static void PutStyled(llrule::FLlruleset &rs, bool bold, algo::cstring &out) {
    strptr on(bold ? "\033[1m" : "");
    strptr off(bold ? "\033[0m" : "");
    out << on << GetTitle(rs) << off << " (" << rs.llruleset << ")  " << rs.comment << eol;
    tempstr deps;
    ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, rs) {
        deps << " " << GetTitle(*dep.p_dep);
    }ind_end;
    PutAttrLine("  after:", deps, out);
    ind_beg(llrule::llruleset_c_llrule_curs, llrule, rs) {
        out << "  " << on << name_Get(llrule) << off << "  " << llrule.text << eol;
    }ind_end;
    PutAttrLine("  see ", GetRulefile(rs), out);
    out << eol;
}

// Append to OUT the rows of ruleset RS: the ruleset, its rules, file, paths, targets and
// dependencies.
static void PutSsim(llrule::FLlruleset &rs, algo::cstring &out) {
    dev::Llruleset llruleset;
    llrule::llruleset_CopyOut(rs, llruleset);
    out << llruleset << eol;
    ind_beg(llrule::llruleset_c_llrule_curs, llrule, rs) {
        dev::Llrule row;
        llrule::llrule_CopyOut(llrule, row);
        out << row << eol;
    }ind_end;
    ind_beg(llrule::llruleset_c_llrecipe_curs, llrecipe, rs) {
        dev::Llrecipe row;
        llrule::llrecipe_CopyOut(llrecipe, row);
        out << row << eol;
    }ind_end;
    if (rs.c_llrulefile) {
        dev::Llrulefile row;
        llrule::llrulefile_CopyOut(*rs.c_llrulefile, row);
        out << row << eol;
    }
    ind_beg(llrule::llruleset_c_llrulepath_curs, llrulepath, rs) {
        dev::Llrulepath row;
        llrule::llrulepath_CopyOut(llrulepath, row);
        out << row << eol;
    }ind_end;
    ind_beg(llrule::llruleset_c_llruletarget_curs, llruletarget, rs) {
        dev::Llruletarget row;
        llrule::llruletarget_CopyOut(llruletarget, row);
        out << row << eol;
    }ind_end;
    ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, rs) {
        dev::Llrulesetdep row;
        llrule::llrulesetdep_CopyOut(dep, row);
        out << row << eol;
    }ind_end;
}

// Append the rulesets of c_want to OUT in format F.  f:auto prints the same paragraphs to
// a terminal and to a pipe, and only bold differs: -force_color, or -color at a terminal.
void llrule::PutWant(command_llrule_f_Enum f, algo::cstring &out) {
    command::llrule &cmdline = llrule::_db.cmdline;
    bool bold = cmdline.force_color || (cmdline.color && algo::SaneTerminalQ());
    ind_beg(llrule::_db_c_want_curs, rs, llrule::_db) {
        if (f == command_llrule_f_name) {
            out << rs.llruleset << eol;
        } else if (f == command_llrule_f_ssim) {
            PutSsim(rs, out);
        } else if (f == command_llrule_f_md) {
            PutMd(rs, out);
        } else if (f == command_llrule_f_auto) {
            PutStyled(rs, bold, out);
        } else {
            llrule::PutPc(rs, true, out);
        }
    }ind_end;
}

// Return rule RULE printed alone in format F, one line ending in a newline: its key
// (name), its dev.llrule row (ssim), a list item (md), or `rule <key>: <text>` (pc, auto).
static tempstr GetRuleText(llrule::FLlrule &rule, command_llrule_f_Enum f) {
    dev::Llrule row;
    llrule::llrule_CopyOut(rule, row);
    tempstr ret;
    if (f == command_llrule_f_name) {
        ret << rule.llrule << eol;
    } else if (f == command_llrule_f_ssim) {
        ret << row << eol;
    } else if (f == command_llrule_f_md) {
        ret << "- `" << rule.llrule << "`: " << rule.text << eol;
    } else {
        ret << "rule " << rule.llrule << ": " << rule.text << eol;
    }
    return ret;
}

// Select the rulesets the command line names: by -llruleset, -target and -path, every
// ruleset when it names none.  Refuse a -llruleset that matches neither a ruleset
// nor a rule key, and a -target that matches no target, so a misspelled name fails and
// names itself.  A rule key under -sess is refused, since a session
// records rulesets.
static void SelectCmdline() {
    command::llrule &cmdline = llrule::_db.cmdline;
    bool any = cmdline.llruleset.expr != "" || cmdline.target.expr != "" || cmdline.path != "";
    bool rs_found = false;
    ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
        bool match = algo_lib::Regx_Match(cmdline.llruleset, rs.llruleset);
        rs_found = rs_found || match;
        if (!any || match) {
            llrule::SelectRuleset(rs);
        }
    }ind_end;
    // A name that matches no ruleset but matches rule keys (llrule cpp.hook) prints
    // those rules alone, in the -f form, and selects no ruleset.
    if (cmdline.llruleset.expr != "" && !rs_found) {
        ind_beg(llrule::_db_llrule_curs, rule, llrule::_db) {
            if (algo_lib::Regx_Match(cmdline.llruleset, rule.llrule)) {
                vrfy(cmdline.sess == "", tempstr() << "llrule.rulekey_sess" << Keyval("llrule", rule.llrule)
                     << Keyval("comment", "a session records rulesets; name the ruleset, or drop -sess"));
                prlog_(GetRuleText(rule, command_llrule_f_Enum(cmdline.f)));
                rs_found = true;
            }
        }ind_end;
    }
    bool target_found = false;
    ind_beg(llrule::_db_target_curs, target, llrule::_db) {
        bool match = algo_lib::Regx_Match(cmdline.target, target.target);
        target_found = target_found || match;
        if (match) {
            ind_beg(llrule::target_c_llruleset_curs, rs, target) {
                llrule::SelectRuleset(rs);
            }ind_end;
        }
    }ind_end;
    vrfy(cmdline.llruleset.expr == "" || rs_found, tempstr() << "llrule.nomatch" << Keyval("llruleset", cmdline.llruleset.expr)
         << Keyval("comment", "no ruleset or rule key matches; llrule -f:name lists the rulesets"));
    vrfy(cmdline.target.expr == "" || target_found, tempstr() << "llrule.nomatch" << Keyval("target", cmdline.target.expr)
         << Keyval("comment", "no target matches"));
    if (cmdline.path != "") {
        llrule::SelectFile(cmdline.path, algo::GetCurDir());
    }
}

// Select rulesets from the command line or, with -event or -hook, from the Claude Code
// hook event on stdin, and print them.  With -hook, answer the event as its hook (see
// RunHook).  In pc and auto formats, the header comment of the file -path or the event's
// edit names follows the rulesets.  With -sess, print only the rulesets and the header
// comment the session file lacks, and record them in it as loaded.
void llrule::Main() {
    command::llrule &cmdline = llrule::_db.cmdline;
    if (cmdline.hook) {
        llrule::RunHook();
    } else {
        lib_json::FParser parser;
        if (cmdline.event) {
            llrule::ParseEvent(parser);
            llrule::SelectEvent(parser.root_node);
        } else {
            // -in names any path in the checkout (data, a file of it, a subdirectory)
            tempstr intop(llrule::GetInTop());
            llrule::_db.home = intop != "" ? intop : llrule::FindTop(algo::GetCurDir(), algo::GetCurDir());
            llrule::LoadTables(llrule::_db.home);
            SelectCmdline();
        }
        llrule::FSessfile sessfile;
        if (cmdline.sess != "") {
            llrule::OpenSessfile(sessfile, cmdline.sess);
        }
        llrule::SetToolEnv();
        llrule::OrderSelection(cmdline.sess != "");
        tempstr out;
        llrule::PutWant(command_llrule_f_Enum(cmdline.f), out);
        bool pc = cmdline.f == command_llrule_f_pc || cmdline.f == command_llrule_f_auto;
        tempstr header(pc ? llrule::GetHeaderComment(cmdline.sess != "") : tempstr());
        out << header;
        if (cmdline.sess != "") {
            ind_beg(llrule::_db_c_want_curs, rs, llrule::_db) {
                rs.loaded = true;
            }ind_end;
            if (header != "") {
                llrule::ind_sesssrc_GetOrCreate(llrule::GetSrcKey());
            }
            llrule::WriteSessfile(sessfile);
        }
        if (out != "") {
            prlog(algo::TrimmedRight(out));
        }
    }
}
