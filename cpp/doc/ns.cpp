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
// Target: doc (exe) -- Render a markdown document to the terminal
// Exceptions: yes
// Source: cpp/doc/ns.cpp
//
// A namespace is the unit this tree is organized by, and what there is to say about
// one is spread over half a dozen tables: its types, its files, what it is built on
// and what is built on it, the tables it reads, its tests.  This page runs those
// queries and shows the answers together.  It is markdown handed to the document
// parser, so a table is a table on the glass and a <table> in a browser, and a link
// is followed as in a README.

#include "include/algo.h"
#include "include/doc.h"

// Append a heading reading TEXT, anchored at SLUG, to OUT.  The heading is the name
// of a section, which the pane lists and a link carries; the row count goes in the
// corner of the table under it.  The anchor is what a browser scrolls to and the pane
// hangs entries on, written as abt_md writes one under every heading.  The slug is
// fixed, so a link survives a count change in the heading.
void doc::PutSecthead(algo::cstring &out, algo::strptr slug, algo::strptr text) {
    out << "### " << text << eol;
    out << "<a href=\"#" << slug << "\"></a>" << eol << eol;
}

// Append TEXT to OUT as the contents of one cell of a markdown table.  A pipe in a
// comment would end the cell, so pipes are escaped.  An empty cell is written as a
// space, since a row of only separators reads as a rule.
void doc::PutTablecell(algo::cstring &out, algo::strptr text) {
    out << " ";
    ind_beg(algo::Line_curs, line, text) {
        frep_(i, ch_N(line)) {
            out << (line.elems[i] == '|' ? "\\" : "") << line.elems[i];
        }
    }ind_end;
    out << " |";
}

// Append the ctypes of the namespace NS to OUT, each leading to its own page.
static void PutNsctype(algo::cstring &out, algo::strptr ns) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_ctype_curs, ctype, doc::_db) {
        if (doc::ns_Get(ctype) == ns) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << ctype.ctype << "](ctype:" << ctype.ctype << ")");
            doc::PutTablecell(body, ctype.comment);
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "ctypes", "Ctypes");
        out << "| " << doc::Count(n, "ctype") << " | what it is |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Append the source files of the target NS to OUT, each leading to its listing.
static void PutNssrc(algo::cstring &out, algo::strptr ns) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_targsrc_curs, targsrc, doc::_db) {
        if (doc::target_Get(targsrc) == ns) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << doc::src_Get(targsrc) << "](/" << doc::src_Get(targsrc) << ")");
            doc::PutTablecell(body, targsrc.comment);
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "sources", "Sources");
        out << "| " << doc::Count(n, "source") << " | what it holds |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Append the targets NS is built on, and those built on NS, to OUT.  One table read
// two ways, written as a paragraph of links each, since a dependency has nothing to
// say beyond its name.
static void PutNsdep(algo::cstring &out, algo::strptr ns) {
    tempstr on;
    tempstr by;
    ind_beg(doc::_db_targdep_curs, targdep, doc::_db) {
        bool ours = doc::target_Get(targdep) == ns;
        bool theirs = doc::parent_Get(targdep) == ns;
        if (ours) {
            on << "[" << doc::parent_Get(targdep) << "](ns:" << doc::parent_Get(targdep) << ") ";
        }
        if (theirs) {
            by << "[" << doc::target_Get(targdep) << "](ns:" << doc::target_Get(targdep) << ") ";
        }
    }ind_end;
    if (ch_N(on) > 0) {
        doc::PutSecthead(out, "built-on", "Built on");
        out << on << eol << eol;
    }
    if (ch_N(by) > 0) {
        doc::PutSecthead(out, "built-into", "Built into");
        out << by << eol << eol;
    }
}

// Append the ssim tables the target NS reads to OUT, each leading to its records.  A
// finput names the field it fills, and the table behind it is what a reader wants.  A
// target holds a projection of the ssim rows, a ctype carrying the ssim ctype as its
// Base field, so the path is the finput's field, the projection's Base field, the
// ssim ctype, and its ssimfile.
static void PutNsinput(algo::cstring &out, algo::strptr ns) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_finput_curs, finput, doc::_db) {
        doc::FField *field = doc::ns_Get(finput) == ns ? doc::ind_field_Find(finput.field) : NULL;
        doc::FSsimfile *ssimfile = field ? doc::Basessimfile(field->arg) : NULL;
        if (ssimfile) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << ssimfile->ssimfile << "](" << ssimfile->ssimfile << ":%)");
            doc::PutTablecell(body, finput.field);
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "inputs", "Inputs");
        out << "| " << doc::Count(n, "input") << " | read into |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Append the messages the namespace NS consumes to OUT, one table per dispatch.  A
// dispatch is a set of message types with the handler each reaches, and messages on
// the shared-memory dispatch and the network dispatch arrive by different means, so
// each dispatch has its own table named after it.  Every message leads to its ctype's
// page and every dispatch to its rows, where the handlers are.
static void PutNsdispatch(algo::cstring &out, algo::strptr ns) {
    bool head = false;
    ind_beg(doc::_db_dispatch_curs, dispatch, doc::_db) {
        if (Pathcomp(dispatch.dispatch, ".LL") == ns) {
            tempstr body;
            int n = 0;
            ind_beg(doc::_db_dispatch_msg_curs, dispatch_msg, doc::_db) {
                doc::FCtype *ctype = Pathcomp(dispatch_msg.dispatch_msg, "/LL") == algo::strptr(dispatch.dispatch)
                    ? doc::ind_ctype_Find(Pathcomp(dispatch_msg.dispatch_msg, "/RR")) : NULL;
                if (ctype) {
                    n++;
                    body << "|";
                    doc::PutTablecell(body, tempstr() << "[" << ctype->ctype << "](ctype:" << ctype->ctype << ")");
                    doc::PutTablecell(body, ch_N(dispatch_msg.comment) > 0 ? algo::strptr(dispatch_msg.comment) : algo::strptr(ctype->comment));
                    body << eol;
                }
            }ind_end;
            if (n > 0 && !head) {
                doc::PutSecthead(out, "input-messages", "Input Messages");
                head = true;
            }
            if (n > 0) {
                out << "| " << doc::Count(n, "message") << " via [" << dispatch.dispatch
                    << "](dispatch:" << dispatch.dispatch << ") | what it is |" << eol
                    << "|---|---|" << eol << body << eol;
            }
        }
    }ind_end;
}

// Append the comptests of the namespace NS to OUT, each leading to its own page.
static void PutNstest(algo::cstring &out, algo::strptr ns) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_comptest_curs, comptest, doc::_db) {
        if (doc::target_Get(comptest) == ns) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << comptest.comptest << "](comptest:" << comptest.comptest << ")");
            doc::PutTablecell(body, comptest.comment);
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "comptests", "Comptests");
        out << "| " << doc::Count(n, "comptest") << " | what it asserts |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Append to OUT a link to the rule file of the namespace NS, when the tree holds one.
// The rule file holds what the source cannot say: intended behavior, invariants and
// tried designs, and it is read before a change.  The link sits first under the title.
// dev.readmefile lists the documents, so txt/rule/<ns>.md is a row or is absent.
static void PutNsrule(algo::cstring &out, algo::strptr ns) {
    tempstr gitfile;
    gitfile << "txt/rule/" << ns << ".md";
    if (doc::ind_readmefile_Find(gitfile)) {
        out << "[" << doc::Doctitle(gitfile) << "](/" << gitfile << ")" << eol << eol;
    }
}

// Append to OUT the rules an AI coding agent follows when it changes the namespace NS,
// as llrule prints them for the target NS: the rulesets of the layers NS stands on first
// (C++, then OpenACR, then each layer above), then its own.  The rules are part of the scaffold of
// the source, so the reader of the internals meets them beside the sources.  A
// namespace that is no target (llrule.nomatch), or links no ruleset, gets no section;
// any other answer, such as a missing or failing llrule, shows in the section as text.
static void PutNsllrule(algo::cstring &out, algo::strptr ns) {
    command::llrule llrule;
    llrule.in = doc::_db.cmdline.in;
    llrule.f = command_llrule_f_md;
    (void)command::target_ReadStrptrMaybe(llrule, ns);
    tempstr text(doc::ToolOut(command::llrule_ToCmdline(llrule)));
    bool rules = algo::StartsWithQ(text, "#### ");
    bool none = algo::TrimmedRight(text) == "" || algo::FindStr(text, "llrule.nomatch") >= 0;
    if (rules || !none) {
        doc::PutSecthead(out, "rules", "Rules");
    }
    if (rules) {
        out << text << eol;
    } else if (!none) {
        out << "llrule gave no rules:" << eol << eol << "```text" << eol << algo::TrimmedRight(text) << eol << "```" << eol;
    }
}

// Return the page about the namespace NS, as markdown.  It opens with the
// namespace's purpose from dmmeta.ns, the link to its rule file, and the three
// answers that are pages of their own: its records, functions and access paths.  The
// sections follow, the agent rules last, each absent when the namespace has none of
// that kind, since a heading over an empty table says only that the generator did not
// check.
tempstr doc::NsText(algo::strptr ns) {
    doc::FNs *nsrec = doc::ind_ns_Find(ns);
    tempstr ret;
    if (nsrec) {
        ret << "## " << ns;
        if (ch_N(nsrec->comment) > 0) {
            ret << ": " << nsrec->comment;
        }
        ret << eol << "<a href=\"#" << ns << "\"></a>" << eol << eol;
        PutNsrule(ret, ns);
        PutNsctype(ret, ns);
        PutNssrc(ret, ns);
        PutNsdep(ret, ns);
        PutNsinput(ret, ns);
        PutNsdispatch(ret, ns);
        PutNstest(ret, ns);
        PutNsllrule(ret, ns);
    }
    return ret;
}

// Lay the page about the namespace NS onto the page.
void doc::RenderNs(algo::strptr ns) {
    tempstr text(doc::NsText(ns));
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        doc::RenderDoc();
    } else {
        doc::PutNote(tempstr() << "the tree holds no namespace " << ns);
    }
}

// Append one row of a directory listing to OUT: the child at CHILD, shown as NAME and
// named by its title.  DIRQ says the child is a directory, drawn with the separator it
// is reached by and named by the title of the README it holds.  A directory with no
// README is named by its own name.
static void PutDirrow(algo::cstring &out, algo::strptr name, algo::strptr child, bool dirq) {
    tempstr at;
    at << child;
    if (dirq) {
        at << "README.md";
    }
    out << "|";
    doc::PutTablecell(out, tempstr() << "[" << name << (dirq ? "/" : "") << "](/" << child << ")");
    doc::PutTablecell(out, doc::Doctitle(at));
    out << eol;
}

// Return the namespace whose tables the directory DIR holds the writing about, and the
// empty string when DIR is not one of those directories.  txt/ssimdb/<ns>/ holds the
// prose, and the directory's name says the namespace.  Reading the path lets a
// namespace with no prose have a page.
tempstr doc::Ssimdbns(algo::strptr dir) {
    algo::strptr ns = Pathcomp(dir, "/RL/RR");
    algo::strptr up = Pathcomp(dir, "/RL/RL");
    doc::FNs *nsrec = up == "txt/ssimdb" ? doc::ind_ns_Find(ns) : NULL;
    tempstr ret;
    if (nsrec && nsrec->nstype == "ssimdb") {
        ret << nsrec->ns;
    }
    return ret;
}

// Return how many tables the namespace NS declares.
static int NSsimfile(algo::strptr ns) {
    int ret = 0;
    ind_beg(doc::_db_ssimfile_curs, ssimfile, doc::_db) {
        ret += Pathcomp(ssimfile.ssimfile, ".LL") == ns ? 1 : 0;
    }ind_end;
    return ret;
}

// Append the ssim databases to OUT, each leading to the tables it holds.  dmmeta.ns
// says which namespaces are databases, and a list read off the tree would miss
// kafkadb, which has rows and no directory under txt/ssimdb.
static void PutSsimdb(algo::cstring &out) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_ns_curs, ns, doc::_db) {
        if (ns.nstype == "ssimdb") {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << ns.ns << "](/txt/ssimdb/" << ns.ns << "/)");
            doc::PutTablecell(body, ns.comment);
            doc::PutTablecell(body, tempstr() << NSsimfile(ns.ns));
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "databases", "Databases");
        out << "| " << doc::Count(n, "database") << " | what it holds | tables |" << eol
            << "|---|---|---|" << eol << body << eol;
    }
}

// Append the tables of the namespace NS to OUT, each leading to its own page.  A
// table is named as a reader types it, the ssimfile's lower-case name, and leads to
// the page about its ctype, whose declaration and prose come first.
static void PutSsimdbtable(algo::cstring &out, algo::strptr ns) {
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_ssimfile_curs, ssimfile, doc::_db) {
        doc::FCtype *ctype = Pathcomp(ssimfile.ssimfile, ".LL") == ns ? doc::ind_ctype_Find(ssimfile.ctype) : NULL;
        if (ctype) {
            n++;
            body << "|";
            doc::PutTablecell(body, tempstr() << "[" << ssimfile.ssimfile << "](ctype:" << ctype->ctype << ")");
            doc::PutTablecell(body, ctype->comment);
            body << eol;
        }
    }ind_end;
    if (n > 0) {
        doc::PutSecthead(out, "tables", "Tables");
        out << "| " << doc::Count(n, "table") << " | what it holds |" << eol
            << "|---|---|" << eol << body << eol;
    }
}

// Append the children of the directory DIR to OUT, leaving out the child SKIP.  The
// walk goes over dev.gitfile, so it shows what git tracks, as the server does.  The
// children come out in path order, each named by its own title.
static void PutDirchild(algo::cstring &out, algo::strptr dir, algo::strptr skip) {
    tempstr last;
    tempstr body;
    int n = 0;
    ind_beg(doc::_db_gitfile_curs, gitfile, doc::_db) {
        if (StartsWithQ(gitfile.gitfile, dir)) {
            algo::strptr rest = doc::RestFrom(gitfile.gitfile, ch_N(dir));
            int slash = algo::FindChar(rest, '/');
            algo::strptr name = slash >= 0 ? algo::strptr(rest.elems, slash) : rest;
            tempstr child;
            child << dir << name << (slash >= 0 ? "/" : "");
            if (child != last && child != skip) {
                n++;
                PutDirrow(body, name, child, slash >= 0);
                ch_RemoveAll(last);
                last << child;
            }
        }
    }ind_end;
    if (n > 0 && ch_N(skip) > 0) {
        doc::PutSecthead(out, "in-this-directory", tempstr() << "In " << dir);
    }
    if (n > 0) {
        out << "| name | what it is |" << eol << "|---|---|" << eol << body << eol;
    }
}

// Return the page of what the key KEY could have meant, as markdown.  The documents
// whose path carries the key are one answer and the tables and ctypes whose name
// carries it are another, and a key may be both: `target` names two tables, and the
// reader chooses.  The second list is headed Disambiguation, and every entry is a
// link.
tempstr doc::MatchText(algo::strptr key) {
    int nguess = 0;
    tempstr guess(doc::GuessLoc(key, 50, nguess));
    int nshown = i32_Min(nguess, 50);
    tempstr ret;
    ret << "## " << key << eol << eol;
    if (doc::c_match_N() == 0 && nguess == 0) {
        ret << "no document, table or ctype of the tree is named that" << eol << eol;
    }
    if (doc::c_match_N() > 0) {
        doc::PutSecthead(ret, "documents", "Documents");
        ind_beg(doc::_db_c_match_curs, readmefile, doc::_db) {
            ret << "* [" << readmefile.gitfile << "](/" << readmefile.gitfile << ")" << eol;
        }ind_end;
        ret << eol;
    }
    if (nguess > 0) {
        doc::PutSecthead(ret, "disambiguation", "Disambiguation");
        ind_beg(algo::Line_curs, loc, guess) {
            ret << "* [" << loc << "](" << loc << ")" << eol;
        }ind_end;
        ret << eol;
    }
    if (nguess > nshown) {
        ret << nshown << " of " << nguess << " shown" << eol << eol;
    }
    return ret;
}

// Return the page listing what the directory DIR holds, as markdown.  A document is
// named by its title, since the path is what the author had to call the file, and a
// subdirectory by itself.  Under txt/ssimdb it lists tables instead, read from the
// database, which knows every table whether or not anybody wrote about it.  SKIP is
// the one child to leave out.  Empty, the listing is the directory's own page and
// opens with the directory's name.  Named, the listing is appended to that document of
// the directory, a README, and the document itself is not offered.
tempstr doc::DirText(algo::strptr dir, algo::strptr skip) {
    tempstr ns(doc::Ssimdbns(dir));
    doc::FNs *nsrec = ch_N(ns) > 0 ? doc::ind_ns_Find(ns) : NULL;
    bool database = dir == "txt/ssimdb/";
    tempstr title;
    tempstr body;
    if (database) {
        title << "Ssim databases";
        PutSsimdb(body);
    } else if (nsrec) {
        title << nsrec->ns << " - " << nsrec->comment;
        PutSsimdbtable(body, nsrec->ns);
    } else {
        title << dir;
        PutDirchild(body, dir, skip);
    }
    tempstr ret;
    if (ch_N(skip) == 0) {
        ret << "## " << title << eol << eol;
    }
    ret << body;
    return ret;
}

// Lay the listing of the directory DIR onto the page, leaving out the child SKIP.
void doc::RenderDir(algo::strptr dir, algo::strptr skip) {
    doc::ParseText(doc::DirText(dir, skip));
    doc::RenderDoc();
}

// Return TEXT with INTRO inserted after its title.  A document opens by saying what
// it is, so what doc generates about it goes under that.  The insertion follows the
// first heading and the anchor line under it, since the anchor belongs to the heading.
tempstr doc::Withintro(algo::strptr text, algo::strptr intro) {
    int nline = 0;
    int at = -1;
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        bool head = at < 0 && ch_N(line) > 0 && line.elems[0] == '#';
        bool mark = at == nline - 1 && StartsWithQ(line, "<a href=");
        at = head || mark ? nline : at;
        nline++;
    }ind_end;
    nline = 0;
    ind_beg(algo::Line_curs, line, text) {
        ret << line << eol;
        if (nline == at) {
            ret << eol << intro;
        }
        nline++;
    }ind_end;
    if (at < 0) {
        ch_RemoveAll(ret);
        ret << intro << eol << text;
    }
    return ret;
}


// Return true when the document at PATH is where a namespace's tables are written about.
static bool SsimdbreadmeQ(algo::strptr path) {
    tempstr dir;
    dir << Pathcomp(path, "/RL") << "/";
    return EndsWithQ(path, "/README.md") && ch_N(doc::Ssimdbns(dir)) > 0;
}

// Return true when the page for the document at PATH ends with the listing of its own
// directory.  A README does.  A README under txt/ssimdb does not, because its
// directory holds the tables, which already sit under the title.
bool doc::FootdirQ(algo::strptr path) {
    return EndsWithQ(path, "/README.md") && !SsimdbreadmeQ(path);
}

// Return what doc generates about the document at PATH to go under its title, as
// markdown.  A document under txt/ssimdb gets its namespace's tables, and one under
// txt/protocol gets its ctypes, computed from the database and not pasted by a
// generator.  Every other document has nothing above its first paragraph.  The
// headings are in the pane, because a list in the body would scroll away and repeat it.
tempstr doc::IntroText(algo::strptr path) {
    tempstr dir;
    dir << Pathcomp(path, "/RL") << "/";
    tempstr ns(doc::Docns(path));
    doc::FNs *nsrec = ch_N(ns) > 0 ? doc::ind_ns_Find(ns) : NULL;
    tempstr ret(SsimdbreadmeQ(path) ? doc::DirText(dir, path) : tempstr());
    if (nsrec && nsrec->nstype == dmmeta_Nstype_protocol) {
        PutNsctype(ret, ns);
    }
    return ret;
}

// Return the link to the internals of the namespace the document at PATH is about, as
// markdown, and the empty string when the document is about no namespace.  A README
// under txt/exe, txt/so, txt/lib, txt/protocol or txt/ssimdb sits in a directory named
// after its namespace.  The link opens the namespace page doc computes, which shows
// what the tree holds now.  It goes at the foot, under the directory listing and above
// the see also, because the reader comes for the writing first.
tempstr doc::InternalsText(algo::strptr path) {
    tempstr ns(doc::Docns(path));
    tempstr ret;
    if (ch_N(ns) > 0) {
        doc::PutSecthead(ret, "internals", "Internals");
        ret << "[what " << ns << " is made of](ns:" << ns << ")" << eol << eol;
    }
    return ret;
}

// Return the namespace the document at PATH is about, and the empty string when it is
// about none.  A namespace's README is txt/<nstype>/<ns>/README.md, and the path says
// which.  Reading the path lets a namespace with no prose carry the same page.
tempstr doc::Docns(algo::strptr path) {
    algo::strptr dir = Pathcomp(path, "/RL");
    algo::strptr kind = Pathcomp(Pathcomp(dir, "/RL"), "/RR");
    algo::strptr name = Pathcomp(dir, "/RR");
    bool under = StartsWithQ(path, "txt/") && EndsWithQ(path, "/README.md");
    doc::FNs *nsrec = under ? doc::ind_ns_Find(name) : NULL;
    tempstr ret;
    if (nsrec && algo::strptr(nsrec->nstype) == kind) {
        ret << nsrec->ns;
    }
    return ret;
}

// Return the ssimfile whose prose the heading anchored at FRAG opens, or the empty
// string when FRAG anchors no such heading.  A table's prose is anchored at its own
// name, the one spelling of a synthesized page a file can carry, because a markdown
// link has a path and a fragment: `txt/ssimdb/dmmeta/README.md#dmmeta-bitfld`.  The
// anchor is built from each ssimfile and matched, because the transformation that made
// it throws characters away.
tempstr doc::Ssimanchor(algo::strptr frag) {
    tempstr ret;
    ind_beg(doc::_db_ssimfile_curs, ssimfile, doc::_db) {
        tempstr want;
        algo::strptr name = ssimfile.ssimfile;
        frep_(i, ch_N(name)) {
            want << (algo_lib::IdentCharQ(name.elems[i]) ? name.elems[i] : '-');
        }
        if (want == frag) {
            ret << ssimfile.ctype;
        }
    }ind_end;
    return ret;
}

// Return the prose somebody wrote about the ssimfile SSIMFILE, as markdown, and the
// empty string when nobody wrote any.  A namespace's tables are written about in one
// file, txt/ssimdb/<ns>/README.md, and each table's prose sits under a heading naming
// it.  The prose is everything down to the next heading of the same level or
// shallower, without the heading and its anchor line, which the page already says.
tempstr doc::Ssimdoc(algo::strptr ssimfile) {
    tempstr path;
    path << "txt/ssimdb/" << Pathcomp(ssimfile, ".LL") << "/README.md";
    tempstr want;
    want << "### " << ssimfile;
    tempstr ret;
    bool in = false;
    if (algo::FileQ(path)) {
        ind_beg(algo::FileLine_curs, line, path) {
            bool head = ch_N(line) > 0 && line.elems[0] == '#';
            bool open = head && algo::Trimmed(line) == algo::strptr(want);
            bool mark = in && ch_N(ret) == 0 && StartsWithQ(line, "<a href=");
            in = open || (in && !head);
            if (in && !open && !mark) {
                ret << line << eol;
            }
        }ind_end;
    }
    return algo::Trimmed(ret) == "" ? tempstr() : ret;
}

// Return the ssimfile that holds the records of the ctype NAME, or the empty string
// when the ctype is not a table.
tempstr doc::CtypeSsimfile(algo::strptr name) {
    doc::FSsimfile *ssimfile = doc::ind_ssimfile_ctype_Find(name);
    tempstr ret;
    if (ssimfile) {
        ret << ssimfile->ssimfile;
    }
    return ret;
}

// Append to OUT the tables whose key is built out of the ctype NAME, and the tables
// that name it some other way.  A field whose arg is this ctype references it, and
// the reftype says how: a Pkey puts this key inside the referring table's key (a
// subset); a Base is a program holding a projection of these rows in memory, so it
// says who reads the table; anything else merely mentions it; and a field in the
// `command` namespace is a command line that takes it as an option.  One walk of the
// field table answers all four.
static void PutCtyperef(algo::cstring &out, algo::strptr name) {
    tempstr subset;
    tempstr related;
    tempstr command;
    tempstr used;
    ind_beg(doc::_db_field_curs, field, doc::_db) {
        algo::strptr owner = Pathcomp(field.field, ".RL");
        algo::strptr ns = Pathcomp(owner, ".LL");
        doc::FNs *nsrec = field.arg == name ? doc::ind_ns_Find(ns) : NULL;
        bool built = nsrec && (nsrec->nstype == "exe" || nsrec->nstype == "so" || nsrec->nstype == "lib");
        tempstr table(field.arg == name ? doc::CtypeSsimfile(owner) : tempstr());
        bool cmd = field.arg == name && ns == "command";
        if (built && field.reftype == "Base") {
            used << "- [" << ns << "](ns:" << ns << ") as [" << owner << "](ctype:" << owner
                 << ")" << eol;
        }
        if (ch_N(table) > 0 && field.reftype == "Pkey") {
            subset << "- [" << table << " via " << Pathcomp(field.field, ".RR") << "](ctype:"
                   << owner << ")" << eol;
        } else if (ch_N(table) > 0) {
            related << "- [" << table << " via " << Pathcomp(field.field, ".RR") << "](ctype:"
                    << owner << ")" << eol;
        }
        if (cmd) {
            command << "- [" << Pathcomp(owner, ".RR") << " -" << Pathcomp(field.field, ".RR")
                    << "](/txt/exe/" << Pathcomp(owner, ".RR") << "/README.md) &mdash; "
                    << algo::Trimmed(field.comment) << eol;
        }
    }ind_end;
    if (ch_N(subset) > 0) {
        doc::PutSecthead(out, "subsets", "Subsets");
        out << subset << eol;
    }
    if (ch_N(related) > 0) {
        doc::PutSecthead(out, "related", "Related");
        out << related << eol;
    }
    if (ch_N(command) > 0) {
        doc::PutSecthead(out, "used-in-commands", "Used in commands");
        out << command << eol;
    }
    if (ch_N(used) > 0) {
        doc::PutSecthead(out, "read-by", "Read by");
        out << used << eol;
    }
}

// Append to OUT the named constants declared for the fields of the ctype NAME.
static void PutCtypeconst(algo::cstring &out, algo::strptr name) {
    tempstr body;
    ind_beg(doc::_db_fconst_curs, fconst, doc::_db) {
        algo::strptr field = Pathcomp(fconst.fconst, ".RL");
        if (Pathcomp(field, ".RL") == name) {
            body << "|";
            doc::PutTablecell(body, Pathcomp(field, ".RR"));
            doc::PutTablecell(body, Pathcomp(fconst.fconst, ".RR"));
            doc::PutTablecell(body, fconst.value.value);
            doc::PutTablecell(body, fconst.comment);
            body << eol;
        }
    }ind_end;
    if (ch_N(body) > 0) {
        doc::PutSecthead(out, "constants", "Constants");
        out << "| field | fconst | value | what it means |" << eol
            << "|---|---|---|---|" << eol << body << eol;
    }
}

// Return what the ssim database says about the ctype NAME beyond its own declaration,
// as markdown: the tables that build their key from it, the tables that mention it,
// the command lines that take it as an option, and the named values its fields carry.
// Each is a walk of a table doc holds, and none shows in the ctype's own rows.
tempstr doc::CtypeText(algo::strptr name) {
    tempstr ret;
    PutCtyperef(ret, name);
    PutCtypeconst(ret, name);
    return ret;
}

// Return the name of the function the prototype PROTO declares, or nothing when PROTO
// declares none.  The namespace before the name comes off, since every entry on a
// file's page shares it.
tempstr doc::Funcname(algo::strptr proto) {
    int open = algo::FindChar(proto, '(');
    int end = open;
    while (end > 0 && (proto.elems[end - 1] == ' ' || proto.elems[end - 1] == '\t')) {
        end--;
    }
    int beg = end;
    while (beg > 0 && (algo_lib::AlphaCharQ(proto.elems[beg - 1]) || algo_lib::DigitCharQ(proto.elems[beg - 1])
                       || proto.elems[beg - 1] == '_' || proto.elems[beg - 1] == '~')) {
        beg--;
    }
    tempstr ret;
    if (open > 0 && end > beg) {
        ret << algo::strptr(proto.elems + beg, end - beg);
    }
    return ret;
}

// Append one entry of the pane to OUT: TEXT, leading to TARGET, indented DEPTH steps
// under the entry above it.
static void PutNaventry(algo::cstring &out, algo::strptr target, algo::strptr text, int depth) {
    frep_(i, depth) {
        out << "  ";
    }
    out << "- [" << text << "](" << target << ")" << eol;
}

// Append the headings of the blocks now parsed to OUT, each an entry leading to
// itself, indented DEPTH steps under whatever it is listed below.  TITLE says the
// first heading is already an entry and is left out.  It reads the blocks and not the
// file, because a generated page has headings and no file.  Each heading is indented
// by its depth below the shallowest, so the pane shows section depth.  A fourth level
// is left out, being a paragraph with a name, and a heading with no anchor too, since
// an entry leading nowhere is worse than none.  An entry names the fragment alone, so
// following it moves inside the page.
static void PutNavsect(algo::cstring &out, int depth, bool title) {
    int top = 9;
    int nhead = 0;
    ind_beg(doc::_db_block_curs, block, doc::_db) {
        bool listed = block.blocktype == doc_Blocktype_heading && ch_N(block.anchor) > 0
            && block.level <= 3;
        top = listed ? i32_Min(top, i32(block.level)) : top;
    }ind_end;
    ind_beg(doc::_db_block_curs, block, doc::_db) {
        bool head = block.blocktype == doc_Blocktype_heading;
        bool listed = head && ch_N(block.anchor) > 0 && block.level <= 3
            && !(title && nhead == 0);
        nhead += head ? 1 : 0;
        if (listed) {
            PutNaventry(out, tempstr() << "#" << block.anchor, block.text,
                        depth + i32(block.level) - top);
        }
    }ind_end;
}

// Append the entries for the sections of the page at LOC to OUT, and for the functions
// the code section named when it is open.  The sections are entries open or shut,
// because the pane is what says the page has a code section.  The functions are the
// ones the body just listed, since asking src_ed again would double the page's
// slowest question.  A page of records and the README of a namespace carry these
// sections, so the entries live here and not in either pane.  A section that opens
// and closes gets the heading's link in the pane: the option, then the anchor.  An
// anchor alone lands on a closed heading.  The sections that never close stay plain
// anchors.
static void PutNavfold(algo::cstring &out, algo::strptr loc) {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    if (site && doc::SectionQ(loc)) {
        PutNaventry(out, "#access-paths", "Access Paths", 0);
        if (ch_N(doc::Sectionns(loc)) > 0) {
            PutNaventry(out, "#code", "Functions", 0);
            ind_beg(algo::Line_curs, name, doc::_db.navfunc) {
                PutNaventry(out, tempstr() << "#fn-" << name, name, 1);
            }ind_end;
        }
    }
    if (!site && doc::SectionQ(loc)) {
        PutNaventry(out, "-vis#access-paths", "Access Paths", 0);
        PutNaventry(out, "-code#code", ch_N(doc::Sectionns(loc)) > 0 ? "Functions" : "Code", 0);
        ind_beg(algo::Line_curs, name, doc::_db.navfunc) {
            PutNaventry(out, tempstr() << "#fn-" << name, name, 1);
        }ind_end;
    }
    if (!site && ch_N(doc::Datassimfile(loc)) > 0) {
        PutNaventry(out, "-data#data", "Data", 0);
    }
    if (ch_N(doc::Rectranscript(loc)) > 0) {
        PutNaventry(out, "#transcript", "Transcript", 0);
    }
    if (ch_N(doc::Recfunc(loc)) > 0) {
        PutNaventry(out, tempstr() << "#" << doc::Recanchor(loc), doc::Rechead(loc), 0);
    }
    if (ch_N(doc::Wholetable(doc::LocQuery(loc))) > 0) {
        PutNaventry(out, "#ssimfile", "Ssimfile", 0);
    }
    tempstr gistloc(site ? tempstr() : doc::Gistloc(doc::LocQuery(loc)));
    if (ch_N(gistloc) > 0) {
        PutNaventry(out, gistloc, "Gist", 0);
    }
}

// Return true when the page at LOC is a markdown document of the tree, whose pane lists
// the documents of its directory (PutNavdoc).
bool doc::DocpageQ(algo::strptr loc) {
    return !doc::QueryQ(loc) && !doc::DirQ(loc) && EndsWithQ(loc, ".md") && algo::FileQ(loc);
}

// Append the documents of the directory holding PATH to OUT, with the headings of
// PATH nested under its own entry.  BESIDE says the pane is drawn beside the page, as
// a browser does, and not above it, as the terminal does.  The directory and the page
// together are the pane: the other documents are where a reader goes next, in the
// directory's order, and the page keeps its place so the pane keeps one shape.  Above
// the page the directory is a fold closed until opened (-dir), because txt/rule holds
// ninety documents that would sit between the reader and the first line; its entry
// flips -dir, and while closed the list holds the document alone.  A directory with no
// other document has nothing to fold.  Documents are named by title, and
// subdirectories are left out.  The documents are the rows of dev.readmefile; a
// markdown file with no row, such as a fixture under test/, gets its own headings.  The
// document is parsed here, because a browser builds the pane after the body, whose
// last block is the directory listing.  It is parsed with doc's additions, since the
// tables of an ssimdb namespace and the ctypes of a protocol are headings of the page.
// The entries follow the page's order, so the internals come last.
static void PutNavdoc(algo::cstring &out, algo::strptr path, bool beside) {
    tempstr intro(doc::IntroText(path));
    tempstr foot(doc::InternalsText(path));
    doc::ParseFile(path);
    if (ch_N(intro) > 0) {
        doc::ParseText(doc::Withintro(algo::FileToString(path, algo::FileFlags()), intro));
    }
    tempstr dir;
    dir << Pathcomp(path, "/RL") << "/";
    bool open = beside || doc::_db.dir;
    bool listed = false;
    bool other = false;
    tempstr list;
    ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
        algo::strptr rest = doc::RestFrom(readmefile.gitfile, ch_N(dir));
        bool under = StartsWithQ(readmefile.gitfile, dir) && algo::FindChar(rest, '/') < 0;
        bool here = under && algo::strptr(readmefile.gitfile) == path;
        tempstr title(under ? doc::Doctitle(readmefile.gitfile) : tempstr());
        other = other || (under && !here);
        if (under && (open || here)) {
            PutNaventry(list, tempstr() << "/" << readmefile.gitfile,
                        ch_N(title) > 0 ? algo::strptr(title) : rest, 0);
        }
        if (here) {
            listed = true;
            PutNavsect(list, 1, true);
        }
    }ind_end;
    if (!beside && listed && other) {
        PutNaventry(out, "-dir", tempstr() << (doc::_db.dir ? "\u25be " : "\u25b8 ") << dir, 0);
    }
    out << list;
    if (!listed) {
        PutNavsect(out, 0, false);
    }
    PutNavfold(out, path);
    if (ch_N(foot) > 0) {
        doc::ParseText(foot);
        PutNavsect(out, 0, false);
    }
}

// Append the functions of the file at PATH to OUT as entries, at most NMAX of them,
// each leading to the line the function starts on.  A source file runs to thousands
// of lines and a reader wants its shape first.  src_ed knows that shape, at the
// cost a query page already pays.
static void PutNavfunc(algo::cstring &out, algo::strptr path, int nmax) {
    command::src_ed src;
    src.in = doc::_db.cmdline.in;
    (void)command::gitfile_ReadStrptrMaybe(src, path);
    (void)command::origin_ReadStrptrMaybe(src, "%");
    command::where_Alloc(src) << "srcblocktype:func";
    src.loc = true;
    tempstr answer(doc::ToolOut(command::src_ed_ToCmdline(src)));
    int nfunc = 0;
    ind_beg(algo::Line_curs, line, answer) {
        int end = doc::LocEnd(line);
        int colon = algo::FindChar(line, ':');
        tempstr name(end >= 0 ? doc::Funcname(doc::RestFrom(line, doc::SkipSpace(line, end + 1))) : tempstr());
        if (ch_N(name) > 0) {
            nfunc++;
            if (nfunc <= nmax) {
                tempstr at;
                at << "#L" << algo::strptr(line.elems + colon + 1, end - colon - 1);
                PutNaventry(out, at, name, 0);
            }
        }
    }ind_end;
}


// Append the entries of the page of records at LOC to OUT.  A namespace's page has
// headings of its own (ctypes, sources, tests), which are its entries; any other page
// of records has one section, the page itself.  The namespace's text is parsed here
// for its headings.  That is safe on both devices: the terminal draws the pane before
// the body parses again, and a browser builds the pane after the body is written.
static void PutNavrec(algo::cstring &out, algo::strptr loc) {
    if (doc::NsQ(loc)) {
        doc::ParseText(doc::NsText(Pathcomp(loc, ":LR")));
        PutNavsect(out, 0, false);
    } else {
        PutNaventry(out, "#records", "Records", 0);
    }
    PutNavfold(out, loc);
}

// Return the pane of the page at LOC, as markdown, and the empty string when the page
// has no map worth drawing.  The pane shows the shape of what is read: a document's
// headings, a page of records' sections, a listing's functions.  One markdown text
// draws above the page at the terminal and beside it in a browser.  The headings are
// not a list in the body, because that would scroll away and repeat the pane.  The pane
// is the page's own anchors, plus the sections of a page of records, the functions of
// a listing, or the documents beside a document.  A page with no anchor, such as a
// directory listing or one function's source, has no pane.  A fourth-level heading
// keeps its anchor for links and gets no entry.  BESIDE says where the pane goes; the
// map is the same except that above the page a document's directory is a fold
// (PutNavdoc).
tempstr doc::NavText(algo::strptr loc, bool beside) {
    bool leaf = !doc::QueryQ(loc) && !doc::DirQ(loc) && algo::FileQ(loc);
    bool listing = leaf && !EndsWithQ(loc, ".md");
    tempstr ret;
    if (doc::ComptestQ(loc)) {
        PutNaventry(ret, "#records", "Records", 0);
        PutNaventry(ret, "#transcript", "Transcript", 0);
        PutNavfold(ret, loc);
    } else if (doc::GistQ(loc)) {
        doc::ParseText(doc::GistText(doc::LocQuery(loc)));
        PutNavsect(ret, 0, false);
    } else if (doc::RecpageQ(loc)) {
        PutNavrec(ret, loc);
    } else if (leaf && !listing) {
        PutNavdoc(ret, loc, beside);
    } else {
        PutNavsect(ret, 0, false);
    }
    if (listing) {
        PutNavfunc(ret, loc, 200);
    }
    return ret;
}
