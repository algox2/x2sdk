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
// Target: apm (exe) -- Algo Package Manager
// Exceptions: yes
// Source: cpp/apm/keyword.cpp
//
// The words a package must not carry.  A reader of a published package has not seen
// this tree, so one of its names is noise or a dangling reference.  This file checks
// every record, file name and line against the words its relations forbid, and every
// document link against the files that ship.

#include "include/algo.h"
#include "include/apm.h"
#include "include/lib_git.h"


// TRUE when LINE carries a word REGX matches.  Test per word, not per line, because the
// forbidden words are prefixes and a substring search hits any word merely containing one;
// a word is letters, digits and underscore.
static bool MentionQ(algo_lib::Regx &regx, strptr line) {
    bool ret = false;
    int beg = 0;
    for (int i = 0; i <= line.n_elems; i++) {
        char c = i < line.n_elems ? line[i] : ' ';
        bool wordchar = (c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='_';
        if (!wordchar) {
            if (i > beg && Regx_Match(regx, strptr(line.elems + beg, i - beg))) {
                ret = true;
            }
            beg = i + 1;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Add to c_keyword the words PACKAGE must not contain, walking the packages that depend
// on it.  Identifying words (forbid:N) stay out of every package it builds on, not out of
// one it contains; forbidden words (forbid:Y) stay out of everything it carries.  FORBID
// true follows every edge, false skips contain edges.
static void CollectKeyword(apm::FPackage &package, bool forbid) {
    ind_beg(apm::package_c_pkgdep_parent_curs, pkgdep, package) {
        apm::FPackage &dependent = *pkgdep.p_package;
        bool contain = pkgdep.pkgdeptype == apm::dev_pkgdeptype_contain;
        if ((forbid || !contain) && !dependent.visited) {
            dependent.visited = true;
            ind_beg(apm::package_c_pkgkeyword_curs, pkgkeyword, dependent) if (pkgkeyword.forbid == forbid) {
                apm::c_keyword_Insert(pkgkeyword);
            }ind_end;
            CollectKeyword(dependent, forbid);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Add to c_keyword the words PACKAGE must not contain and those of every package it
// ships inside (apm inside openacr).  FORBID chooses the kind of word, as in CollectKeyword.
static void CollectShippedKeyword(apm::FPackage &package, bool forbid) {
    CollectKeyword(package, forbid);
    ind_beg(apm::package_c_pkgdep_curs, pkgdep, package) if (pkgdep.pkgdeptype == apm::dev_pkgdeptype_contain) {
        CollectShippedKeyword(*pkgdep.p_parent, forbid);
    }ind_end;
}

// -----------------------------------------------------------------------------

// TRUE when the published file FNAME is read for words.  Skip generated files
// (lib_git::FindGendir), data/ (checked as records), extern/, symlinks, and binary files
// (a NUL in the first 8K).
static bool ScanFileQ(strptr fname) {
    bool ret = false;
    StatStruct st;
    bool plain = lstat(Zeroterm(tempstr() << fname), &st) == 0 && S_ISREG(st.st_mode);
    if (plain && !lib_git::FindGendir(fname) && !StartsWithQ(fname, "data/") && !StartsWithQ(fname, "extern/")) {
        algo_lib::MmapFile file;
        MmapFile_Load(file, fname);
        ret = FindChar(FirstN(file.text, 8192), '\0') == -1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Print the first ten findings of PACKAGE, or all under -v.  WHERE names the record or
// file and line, TEXT carries the word; NBAD counts all findings and NSHOW those printed.
static void ReportKeyword(apm::FPackage &package, strptr where, strptr text, int &nbad, int &nshow) {
    nbad++;
    if (nshow < 10 || algo_lib::_db.cmdline.verbose > 0) {
        prerr("apm.keyword"
              <<Keyval("package",package.package)
              <<Keyval("where",where)
              <<Keyval("text",text));
        nshow++;
    }
}

// -----------------------------------------------------------------------------

// Report each line of published file FNAME on which REGX matches a word, counting into
// NBAD and NSHOW for PACKAGE.  Skip a copyright notice, lines the destination regenerates
// (update-hdr block, README usage block, a document's command output), and lines with
// ignore:pkgkeyword.  With STUB the stub's text is scanned.
static void ScanFile(apm::FPackage &package, algo_lib::Regx &regx, strptr fname, bool stub, int &nbad, int &nshow) {
    tempstr text(apm::GetPublishText(fname, stub));
    // only a header has an update-hdr block; a document naming the marker is scanned whole
    bool header = EndsWithQ(fname, ".h");
    bool hdr = false;
    bool fence = false;
    bool generated = false;
    ind_beg(algo::Line_curs, line, text) {
        // a fence whose first line is inline-command: holds that command's output
        bool fencehead = fence && !generated && StartsWithQ(line, "inline-command:");
        if (fencehead) {
            generated = true;
        }
        bool skip = hdr || generated
            || FindStr(line, "Copyright") != -1
            || FindStr(line, "ignore:pkgkeyword") != -1;
        if (header && FindStr(line, "// update-hdr") != -1) {
            hdr = true;
        } else if (hdr && StartsWithQ(line, "}")) {
            hdr = false;
        }
        if (fence && StartsWithQ(line, "```")) {
            fence = false;
            generated = false;
        } else if (StartsWithQ(line, "```")) {
            fence = true;
            generated = StartsWithQ(line, "```usage");
        }
        if (!skip && MentionQ(regx, line)) {
            ReportKeyword(package, tempstr() << fname << ":" << ind_curs(line).i+1, line, nbad, nshow);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Report every selected package that carries a word it must not contain, in a record, a
// file name or a published line; return the count.  Each package's identifying words
// are its dev.pkgkeyword rows, so openacr carries none of an extender's words, and
// forbid:Y rows hold for what it carries.  Check the package's evaluation and any mapped
// path.  Print only the first ten findings (-v prints all) and report the total beside
// the shown count.
int apm::CheckKeyword() {
    int ret = 0;
    ind_beg(_db_zd_sel_package_curs,package,_db) {
        c_keyword_RemoveAll();
        for (int forbid = 0; forbid <= 1; forbid++) {
            ind_beg(_db_package_curs,other,_db) {
                other.visited = false;
            }ind_end;
            if (forbid) {
                package.visited = true;
                ind_beg(package_c_pkgkeyword_curs, pkgkeyword, package) if (pkgkeyword.forbid) {
                    c_keyword_Insert(pkgkeyword);
                }ind_end;
            }
            CollectShippedKeyword(package, forbid);
        }
        ind_beg(_db_package_curs,other,_db) {
            other.visited = false;
        }ind_end;
        if (c_keyword_N() > 0) {
            algo::ListSep ls("|");
            tempstr expr;
            ind_beg(_db_c_keyword_curs,pkgkeyword,_db) {
                expr << ls << keyword_Get(pkgkeyword);
            }ind_end;
            algo_lib::Regx regx;
            Regx_ReadSql(regx, tempstr() << "(" << expr << ")", true);
            int nbad = 0;
            int nshow = 0;
            zd_selrec_RemoveAll();
            SelectPkgRecs(package);
            ind_beg(_db_zd_selrec_curs, rec, _db) {
                tempstr text;
                text << rec.tuple;
                // a copyright row names an owner, which the notice must name in every package carrying
                // the owner's code
                bool notice = rec.p_ssimfile->ssimfile == "dev.copyright";
                if (!notice && MentionQ(regx, text)) {
                    ReportKeyword(package, rec.rec, text, nbad, nshow);
                }
                bool file = rec.p_ssimfile->ssimfile == "dev.gitfile";
                if (file && ScanFileQ(Pathcomp(rec.rec, ":LR"))) {
                    ScanFile(package, regx, Pathcomp(rec.rec, ":LR"), apm::StubQ(rec, package), nbad, nshow);
                }
            }ind_end;
            // a mapped file goes out under the mapped name, and a source the package does not carry
            // goes out only there
            ind_beg(package_c_pkgfile_curs, pkgfile, package) {
                apm::FRec *src = ind_rec_Find(tempstr() << "dev.gitfile:" << pkgfile.gitfile);
                if (MentionQ(regx, dest_Get(pkgfile))) {
                    ReportKeyword(package, pkgfile.pkgfile, dest_Get(pkgfile), nbad, nshow);
                }
                if (src && !zd_selrec_InLlistQ(*src) && ScanFileQ(pkgfile.gitfile)) {
                    ScanFile(package, regx, pkgfile.gitfile, false, nbad, nshow);
                }
            }ind_end;
            zd_selrec_RemoveAll();
            if (nbad > 0) {
                prerr("apm.keyword"
                      <<Keyval("package",package.package)
                      <<Keyval("words",expr)
                      <<Keyval("n_bad",nbad)
                      <<Keyval("n_shown",nshow)
                      <<Keyval("comment","the package carries words it must not contain; exclude the keys, or rewrite the lines"));
            }
            ret += nbad;
        }
    }ind_end;
    c_keyword_RemoveAll();
    return ret;
}

// -----------------------------------------------------------------------------

// True when a package of the carrier set maps a file of this tree to PATH, so the
// projection holds a file at PATH whether or not this tree's own file is carried.
static bool MappedQ(algo::strptr path) {
    bool ret = false;
    ind_beg(apm::_db_package_curs, package, apm::_db) if (package.visited) {
        ind_beg(apm::package_c_pkgfile_curs, pkgfile, package) {
            ret = ret || apm::dest_Get(pkgfile) == path;
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Report the reference to record KEY at FNAME:LINENO and return 1 when the record exists
// here and PACKAGE does not carry it.  An unknown key is abt_md's, and a link to a path
// a mapping fills resolves downstream.
static int ReportLink(apm::FPackage &package, algo::strptr fname, int lineno, algo::strptr key) {
    int ret = 0;
    apm::FRec *rec = apm::ind_rec_Find(key);
    bool mapped = StartsWithQ(key, "dev.gitfile:") && MappedQ(Pathcomp(key, ":LR"));
    if (rec && !apm::CarriedQ(*rec) && !mapped) {
        prerr("apm.deadlink" << Keyval("package", package.package)
              << Keyval("file", tempstr() << fname << ":" << lineno)
              << Keyval("target", key)
              << Keyval("comment", "the document names a record the package does not carry"));
        ret = 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when the carrier set carries REC, and carries it only as a stub.
static bool CarriedStubQ(apm::FRec &rec) {
    bool carried = false;
    bool whole = false;
    ind_beg(apm::rec_zd_rec_pkgrec_curs, pkgrec, rec) if (pkgrec.p_package->visited) {
        carried = true;
        whole = whole || !pkgrec.stub;
    }ind_end;
    return carried && !whole;
}

// -----------------------------------------------------------------------------

// Report and return 1 for the link at FNAME:LINENO to section ANCHOR of PATH when PACKAGE
// carries PATH only as a stub lacking that anchor.  A stub keeps its title anchor alone;
// an empty ANCHOR links the page.
static int ReportStubAnchor(apm::FPackage &package, algo::strptr fname, int lineno, algo::strptr path, algo::strptr anchor) {
    int ret = 0;
    apm::FRec *rec = ch_N(anchor) > 0 ? apm::ind_rec_Find(tempstr() << "dev.gitfile:" << path) : NULL;
    if (rec && CarriedStubQ(*rec) && FindStr(apm::GetStubText(path), tempstr() << "<a href=\"#" << anchor << "\">") == -1) {
        prerr("apm.deadlink" << Keyval("package", package.package)
              << Keyval("file", tempstr() << fname << ":" << lineno)
              << Keyval("target", tempstr() << path << "#" << anchor)
              << Keyval("comment", "the link names a section of a page the package carries as a stub"));
        ret = 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Compile the heading and path patterns of every dev.mdsection row, which the
// link check matches against each heading and file it reads.
static void PrepMdsection() {
    ind_beg(apm::_db_mdsection_curs, mdsection, apm::_db) {
        Regx_ReadSql(mdsection.regx_match, mdsection.match, true);
        Regx_ReadSql(mdsection.regx_path, mdsection.path, true);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return TRUE when HEADING opens, in the published file FNAME, a section that
// abt_md writes whole from records and that the carrier set carries.
// The projection regenerates such a section from its own records, so a link in
// this tree's copy is the projection's to resolve: the command index here lists
// every command of this tree, and the projection's lists the commands it holds.
// A section whose path is empty applies to no file, as it does in abt_md.
static bool RegenSectionQ(algo::strptr fname, algo::strptr heading) {
    bool ret = false;
    ind_beg(apm::_db_mdsection_curs, mdsection, apm::_db) if (!ret && mdsection.gen && ch_N(mdsection.path) > 0) {
        apm::FRec *rec = apm::ind_rec_Find(tempstr() << "dev.mdsection:" << mdsection.mdsection);
        ret = rec && apm::CarriedQ(*rec)
            && Regx_Match(mdsection.regx_path, fname)
            && Regx_Match(mdsection.regx_match, heading);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Report each reference of the published markdown file FNAME to a record that
// PACKAGE does not carry, and return how many there are.  A document refers to
// a record in two ways.  A link `](/<path>)` names the file <path>, up to an
// anchor.  An inline span `<ns>.<table>:<key>` names a row, and abt_md resolves
// it against the tree it runs in; `ssimfile:<ns>.<table>` is the short form for
// a row of dmmeta.ssimfile.  A span carrying `%` or `<` is a query or a
// template, and spans inside a fence are skipped, the same as abt_md does.  A
// section that the projection regenerates is skipped too (RegenSectionQ).  With
// STUB the package carries the file as a stub, and only the stub's text is
// checked.
static int CheckLinkFile(apm::FPackage &package, algo::strptr fname, bool stub) {
    int ret = 0;
    bool fence = false;
    bool regen = false;
    tempstr text(apm::GetPublishText(fname, stub));
    ind_beg(algo::Line_curs, line, text) {
        int lineno = ind_curs(line).i + 1;
        fence = fence != StartsWithQ(algo::Trimmed(line), "```");
        if (!fence && (StartsWithQ(line, "## ") || StartsWithQ(line, "### "))) {
            regen = RegenSectionQ(fname, algo::Trimmed(line));
        }
        int i = regen ? -1 : FindStr(line, "](/");
        while (i != -1) {
            algo::strptr rest = ch_RestFrom(line, i + 3);
            int end = 0;
            while (end < rest.n_elems && rest[end] != ')' && rest[end] != '#' && rest[end] != ' ') {
                end++;
            }
            algo::strptr path = algo::ch_FirstN(rest, end);
            algo::strptr anchor;
            if (end < rest.n_elems && rest[end] == '#') {
                algo::strptr after = algo::ch_RestFrom(rest, end + 1);
                int len = 0;
                while (len < after.n_elems && after[len] != ')' && after[len] != ' ') {
                    len++;
                }
                anchor = algo::ch_FirstN(after, len);
            }
            ret += ReportLink(package, fname, lineno, tempstr() << "dev.gitfile:" << path);
            ret += ReportStubAnchor(package, fname, lineno, path, anchor);
            int next = FindStr(rest, "](/");
            i = next == -1 ? -1 : i + 3 + next;
        }
        algo::StringIter iter(line);
        while (!fence && !regen && !iter.EofQ()) {
            (void)algo::GetTokenChar(iter, '`');
            algo::strptr span = algo::GetTokenChar(iter, '`');
            algo::strptr table = algo::Pathcomp(span, ":LL");
            algo::strptr value = algo::Pathcomp(span, ":LR");
            bool keyshape = ch_N(table) > 0 && ch_N(value) > 0
                && algo::FindChar(span, ' ') == -1
                && algo::FindChar(value, '%') == -1
                && algo::FindChar(value, '<') == -1;
            if (keyshape && algo::FindChar(table, '.') != -1) {
                ret += ReportLink(package, fname, lineno, span);
            } else if (keyshape && table == "ssimfile") {
                ret += ReportLink(package, fname, lineno, tempstr() << "dmmeta." << span);
            }
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Report every link in a selected package's published markdown to a tracked file the
// package does not carry; return the count.  The carrier set is the package and those it
// carries, and every package is checked, so a link that would dangle fails the commit
// that writes it.
int apm::CheckLink() {
    int ret = 0;
    PrepMdsection();
    ind_beg(_db_zd_sel_package_curs, package, _db) {
        SetCarrier(&package);
        zd_selrec_RemoveAll();
        SelectPkgRecs(package);
        ind_beg(_db_zd_selrec_curs, rec, _db) if (rec.p_ssimfile->ssimfile == "dev.gitfile") {
            algo::strptr fname = Pathcomp(rec.rec, ":LR");
            if (EndsWithQ(fname, ".md") && ScanFileQ(fname)) {
                ret += CheckLinkFile(package, fname, apm::StubQ(rec, package));
            }
        }ind_end;
        // a source the package maps and does not carry goes out at the mapped path
        ind_beg(package_c_pkgfile_curs, pkgfile, package) {
            apm::FRec *src = ind_rec_Find(tempstr() << "dev.gitfile:" << pkgfile.gitfile);
            if (src && !zd_selrec_InLlistQ(*src) && EndsWithQ(pkgfile.gitfile, ".md") && ScanFileQ(pkgfile.gitfile)) {
                ret += CheckLinkFile(package, pkgfile.gitfile, false);
            }
        }ind_end;
        zd_selrec_RemoveAll();
    }ind_end;
    SetCarrier(NULL);
    return ret;
}
