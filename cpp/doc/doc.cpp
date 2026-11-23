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
// Source: cpp/doc/doc.cpp
//
// Find the document a reader asked for, render it, and put it on the screen.  The
// argument is a key.  Every markdown file is a row of dev.readmefile and abt_md
// enforces the path conventions (txt/exe/<ns>/README.md, txt/rule/<ns>.md,
// txt/ssimdb/<ns>/<name>.md), so `doc acr` means the acr README, and a key matching
// several documents lists them.  A key with a colon is an ssim query that acr
// answers and acr.cpp lays out; no document path has a colon.  This file also
// decides the measure, whether output may carry color, and which acr flags a query
// starts under.  Output to a pipe is plain, so `doc acr | grep` works.

#include "include/algo.h"
#include "include/doc.h"

#include <sys/ioctl.h>
#include <unistd.h>

// Record the document at GITFILE as a match, if the tree holds such a file.
static void MatchFile(algo::strptr gitfile) {
    doc::FReadmefile *readmefile = doc::ind_readmefile_Find(gitfile);
    if (readmefile) {
        doc::c_match_InsertMaybe(*readmefile);
    }
}

// Fill _db.c_match with the documents KEY names, and return true when KEY matched
// a path convention and was not searched for.  The conventions are probed best
// first and the matches come out in that order, so `acr` lands on the tool's README
// before the rule file; the lower tiers follow in the list and the renderer names
// them at the end.  A key matching no convention becomes a substring search over
// the document paths, and the return value lets the caller show a document or list
// candidates.
bool doc::ResolveKey(algo::strptr key) {
    algo::strptr ns = Pathcomp(key, ".LL");
    algo::strptr name = Pathcomp(key, ".LR");
    bool dotted = ch_N(name) > 0 && name != key;
    // the README of the namespace KEY names sits under the directory its nstype
    // names -- txt/exe, txt/so, txt/lib, txt/ssimdb, txt/protocol
    doc::FNs *nsrec = doc::ind_ns_Find(key);
    if (nsrec) {
        MatchFile(algo::tempstr() << "txt/" << nsrec->nstype << "/" << key << "/README.md");
    }
    if (dotted) {
        MatchFile(algo::tempstr() << "txt/protocol/" << ns << "/" << name << ".md");
    }
    MatchFile(algo::tempstr() << "txt/rule/" << key << ".md");
    // a topic page, txt/<dir>/<key>.md at any depth
    ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
        bool topic = Pathcomp(readmefile.gitfile, "/LL") == "txt" && Pathcomp(readmefile.gitfile, "/RR") == tempstr() << key << ".md";
        if (topic) {
            doc::c_match_InsertMaybe(readmefile);
        }
    }ind_end;
    MatchFile(algo::tempstr() << "txt/" << key << ".md");
    MatchFile(algo::tempstr() << "txt/" << key << "/README.md");
    bool exact = doc::c_match_N() > 0;
    if (!exact) {
        algo_lib::Regx regx;
        algo_lib::Regx_ReadSql(regx, algo::tempstr() << "%" << key << "%", true);
        ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
            if (algo_lib::Regx_Match(regx, readmefile.gitfile)) {
                doc::c_match_InsertMaybe(readmefile);
            }
        }ind_end;
    }
    return exact;
}

// Return the query locations a key that named no document could have meant, one per
// line, and set NFOUND to how many there were even when NMAX cuts the list.  A
// table whose name carries the key leads to that table, and a ctype whose name
// carries it leads to its record, which is what `FCtype` is after.  A dotted key
// whose namespace exists also offers that namespace's ctypes, so the near miss
// `algo_lib.FCtype` gets the list its author was choosing from.
tempstr doc::GuessLoc(algo::strptr key, int nmax, int &nfound) {
    algo::strptr ns = Pathcomp(key, ".LL");
    bool dotted = ns != key && ch_N(ns) > 0;
    algo_lib::Regx regx;
    algo_lib::Regx_ReadSql(regx, algo::tempstr() << "%" << key << "%", true);
    tempstr ret;
    nfound = 0;
    if (ch_N(key) > 0) {
        ind_beg(doc::_db_ssimfile_curs, ssimfile, doc::_db) {
            if (algo_lib::Regx_Match(regx, ssimfile.ssimfile)) {
                nfound++;
                if (nfound <= nmax) {
                    ret << ssimfile.ssimfile << ":%" << eol;
                }
            }
        }ind_end;
        ind_beg(doc::_db_ctype_curs, ctype, doc::_db) {
            if (algo_lib::Regx_Match(regx, ctype.ctype)) {
                nfound++;
                if (nfound <= nmax) {
                    ret << "dmmeta.ctype:" << ctype.ctype << eol;
                }
            }
        }ind_end;
    }
    if (dotted && doc::ind_ns_Find(ns)) {
        nfound++;
        ret << "dmmeta.ctype:" << ns << ".%" << eol;
    }
    return ret;
}

// Return the acr query the key KEY selects records with, or nothing when it selects
// none.  A key that is a query is one; otherwise it names a ctype, a namespace, or a
// table, whose whole content is the selection.  A pattern handed to `code:` selects
// ctypes.  `func:` with a regex argument is not resolved, because a function's name
// is arbitrary and the regex goes to src_ed as written.  A view prefers records
// where a bare key prefers documents: `func:algo_lib` is the library's functions and
// `algo_lib` is its README.
tempstr doc::KeyQuery(algo::strptr key) {
    tempstr ret;
    if (doc::QueryQ(key)) {
        ret << key;
    } else if (doc::ind_ctype_Find(key)) {
        ret << "dmmeta.ctype:" << key;
    } else if (doc::ind_ns_Find(key)) {
        ret << "dmmeta.ns:" << key;
    } else if (doc::Keyssimfile(key)) {
        ret << doc::Keyssimfile(key)->ssimfile << ":%";
    } else if (algo::FindChar(key, '%') >= 0) {
        ret << "dmmeta.ctype:" << key;
    }
    return ret;
}

// Return true when KEY names a directory git tracks a file under.  A location
// spells a directory with a trailing slash, and a reader often omits it, so
// dev.gitfile decides: a directory is the prefix of a tracked path.  A bare word is
// tried as a directory last, because `apm` is a tool as well, so the path
// conventions, tables and ctypes answer first.  With the slash it is a directory
// outright.
static bool TreedirQ(algo::strptr key) {
    tempstr want;
    want << key << "/";
    bool ret = false;
    ind_beg(doc::_db_gitfile_curs, gitfile, doc::_db) {
        ret = ret || StartsWithQ(gitfile.gitfile, want);
    }ind_end;
    return ret;
}

// Return true when a flag in force asks for a view of records: their schema, the command
// behind them, their access paths, their code or their data.  A table's name opens its gist
// only when no such flag does.
static bool RecflagQ() {
    return doc::_db.meta || doc::_db.showcmd || doc::_db.vis || doc::_db.code || doc::_db.data;
}

// Return the location the key KEY names, or the empty string when it names no one thing.
// The candidate documents stay in c_match either way.  One function answers the command
// line and the page's search box, so they agree.  In order of resolution:
// - a path, a query or the page of keys is that location;
// - a leading slash and a fragment come off (targets read as paths from the repository
//   top, so an absolute filesystem path never reaches a file test); the fragment goes
//   back onto the result;
// - a path convention gives that document;
// - a directory gives its README, or its listing (with the slash) when it has none;
//   with the slash or without it is one page, so a link carries one location;
// - a table's name gives its rows, schema and own row; txt/ssimdb prose opens by path;
// - a table whose rows a program binds to functions gives its gist;
// - a short table name names the table after the path conventions;
// - `ssimfile:dmmeta.ctype` and `dmmeta.ssimfile:dmmeta.ctype` are one page;
// - a key of three dots is an amc key naming one function's source;
// - a word with a pattern argument is the query over its table: `ns:acr` is the page and
//   `ns:%` the rows of `dmmeta.ns`, by the `ssimfile` of its `dev.docpage` row;
// - a view's inner key resolves to records, spelled in full because a page has one
//   canonical text;
// - a ctype's name is its record, and nothing at all is the index.
tempstr doc::ResolveLoc(algo::strptr want) {
    algo::strptr bare = StartsWithQ(want, "/") ? doc::RestFrom(want, 1) : want;
    algo::strptr typed = Pathcomp(bare, "#LL");
    algo::strptr frag = Pathcomp(bare, "#LR");
    bool anchored = frag != bare && ch_N(frag) > 0;
    tempstr pattern(doc::Wordpattern(typed));
    tempstr key;
    if (ch_N(pattern) > 0) {
        key << pattern;
    } else if (ch_N(doc::ViewWord(typed)) > 0) {
        key << typed;
    } else {
        key << doc::ExpandQuery(typed);
    }
    bool funcsrc = doc::FuncsrcQ(key);
    bool view = !funcsrc && !doc::FuncregxQ(key) && doc::QueryviewQ(key);
    tempstr inner(view ? doc::ExpandQuery(doc::KeyQuery(doc::LocQuery(key))) : tempstr());
    tempstr readme;
    readme << key << (doc::DirQ(key) ? "" : "/") << "README.md";
    bool literal = !view && ch_N(key) > 0
        && (algo::FileQ(key) || doc::QueryQ(key) || doc::BarepageQ(key));
    bool index = !view && !literal && algo::FileQ(readme);
    bool listing = !view && !literal && !index && doc::DirQ(key);
    bool open = !view && !literal && !index && !listing;
    doc::FSsimfile *full = open ? doc::ind_ssimfile_Find(key) : NULL;
    doc::c_match_RemoveAll();
    bool named = open && !full && doc::ResolveKey(key);
    doc::FSsimfile *table = full ? full : (open && !named ? doc::Shortssimfile(key) : NULL);
    doc::FCtype *ctype = open && !table && !named ? doc::ind_ctype_Find(key) : NULL;
    bool amckey = open && !table && !named && !ctype && doc::AmckeyQ(key);
    bool tree = open && !table && !named && !ctype && !amckey && ch_N(key) > 0 && TreedirQ(key);
    tempstr ret;
    if (view && ch_N(inner) > 0) {
        ret << doc::ViewWord(key) << ":" << inner;
    } else if (view) {
        ret << "";
    } else if (literal) {
        ret << key;
    } else if (index) {
        ret << readme;
    } else if (listing) {
        ret << key;
    } else if (table && table->p_gstatic && !RecflagQ()) {
        ret << "gist:" << table->ssimfile << ":%";
    } else if (table) {
        ret << table->ssimfile << ":%";
    } else if (ch_N(key) == 0) {
        ret << "txt/README.md";
    } else if (named) {
        ret << doc::c_match_qFind(0).gitfile;
    } else if (ctype) {
        ret << "dmmeta.ctype:" << key;
    } else if (amckey) {
        ret << "func:" << key;
    } else if (tree) {
        ret << key << "/";
    }
    if (anchored && ch_N(ret) > 0) {
        ret << "#" << frag;
    }
    return ret;
}

// Print what the key could have meant, one location per line, so a reader can pick
// one: the documents whose path carries it, then the records.
static void ListMatch(algo::strptr key) {
    int nguess = 0;
    tempstr guess(doc::GuessLoc(key, 20, nguess));
    ind_beg(doc::_db_c_match_curs, readmefile, doc::_db) {
        prlog(readmefile.gitfile);
    }ind_end;
    ind_beg(algo::Line_curs, loc, guess) {
        prlog(loc);
    }ind_end;
    prlog("report.doc  n_match:" << doc::c_match_N() << Keyval("n_guess", nguess));
}

// Return the number of columns the terminal offers, or zero when stdout is
// not a terminal.
static int TerminalWidth() {
    int ret = 0;
    if (isatty(STDOUT_FILENO)) {
        struct winsize winsize;
        winsize.ws_col = 0;
        ioctl(STDOUT_FILENO, TIOCGWINSZ, &winsize);
        ret = winsize.ws_col;
    }
    return ret;
}

// Take the reader's starting view of a query from the command line: which sections
// sit beside acr's answer and which of the three tabs opens.  The reader toggles
// each with a keystroke, so the flags only set where it starts.
static void ResolveView() {
    doc::_db.meta = doc::_db.cmdline.meta;
    doc::_db.showcmd = doc::_db.cmdline.showcmd;
    doc::_db.vis = doc::_db.cmdline.vis;
    doc::_db.code = doc::_db.cmdline.code;
    doc::_db.data = doc::_db.cmdline.data;
    doc::_db.dir = doc::_db.cmdline.dir;
}

// Settle the measure and the color decision, which the renderer reads off _db.  The
// measure is the window capped at a hundred columns, because prose at two hundred
// columns makes the eye travel back across the screen; a table lays out in the same
// measure.  Output that is not a terminal is somebody's input, so -force_color alone
// puts escapes in it.
static void ResolveOutput() {
    int width = TerminalWidth();
    bool html = doc::_db.cmdline.html || ch_N(doc::_db.cmdline.bind) > 0;
    doc::_db.width = doc::_db.cmdline.width > 0 ? doc::_db.cmdline.width : i32_Min(100, width > 0 ? width : 80);
    doc::_db.color = !html && (doc::_db.cmdline.force_color || (doc::_db.cmdline.color && width > 0));
}

// Write TEXT to stdout as it stands.
static void EmitOutput(algo::strptr text) {
    prlog_(text);
}

// Return the location a link TARGET written on the page at BASE leads to, or the
// empty string when this tool cannot open it.  Five forms occur:
// - a link into a namespace's ssimdb documentation anchored at a table's name is
//   that table's page, because a markdown link can spell a synthesized page no
//   other way;
// - a target with a colon is an ssim query and is its own location;
// - a leading slash is a path from the repository top;
// - a leading hash is a heading in the document being read;
// - anything else is a path relative to the citing document's directory.
tempstr doc::ResolveTarget(algo::strptr base, algo::strptr target) {
    algo::strptr path = Pathcomp(target, "#LL");
    algo::strptr frag = Pathcomp(target, "#LR");
    bool anchored = frag != target && ch_N(frag) > 0;
    tempstr table(anchored && StartsWithQ(path, "/txt/ssimdb/") && EndsWithQ(path, "/README.md")
                  ? doc::Ssimanchor(frag) : tempstr());
    tempstr ret;
    if (ch_N(table) > 0) {
        ret << "ctype:" << table;
    } else if (doc::QueryQ(target)) {
        ret << target;
    } else if (StartsWithQ(path, "/")) {
        ret << doc::RestFrom(path, 1);
    } else if (ch_N(path) > 0) {
        ret << DirFileJoin(Pathcomp(base, "/RL"), path);
    }
    return ret;
}

// Flip the display option the link target TARGET names, and return true when it
// names none.  A fold heading is the link that carries one.  Following it is no
// navigation: the location stays, the option rides along every later link, and the
// history is untouched, so Backspace brings back the page with the code still open.
// The target is the option as doc's command line spells it, so following `-code`
// gives the page `doc -code` prints.
bool doc::Foldflip(algo::strptr target) {
    bool ret = true;
    if (target == "-vis") {
        doc::_db.vis = !doc::_db.vis;
    } else if (target == "-code") {
        doc::_db.code = !doc::_db.code;
    } else if (target == "-data") {
        doc::_db.data = !doc::_db.data;
    } else if (target == "-dir") {
        doc::_db.dir = !doc::_db.dir;
    } else {
        ret = false;
    }
    return ret;
}

// Print the page's links, one per line, numbered so -follow can name one, with
// where each sits and where following it would land.  `anchor` is the row a target
// naming a heading of this page resolves to, and -1 when it names none.  It is the
// only view of the anchor table from outside the reader, which needs a terminal.
static void ListLink() {
    int i = 0;
    ind_beg(doc::_db_link_curs, link, doc::_db) {
        i++;
        algo::strptr name = Pathcomp(link.target, "#LR");
        bool named = name != algo::strptr(link.target) && ch_N(name) > 0;
        prlog("doc.link"
              << Keyval("n", i)
              << Keyval("row", link.row)
              << Keyval("anchor", named ? doc::AnchorRow(name) : -1)
              << Keyval("target", link.target));
    }ind_end;
    prlog("report.doc  n_link:" << doc::link_N());
}

// Return the query the key KEY means under -q.  A table's name opens its gist when
// its rows stand for functions, but under -q the reader asked for records, so a
// table's name, full or short, is every row of it.  Any other key expands as
// ExpandQuery does.
static tempstr Qkey(algo::strptr key) {
    doc::FSsimfile *ssimfile = algo::FindChar(key, ':') < 0 ? doc::Keyssimfile(key) : NULL;
    tempstr ret;
    if (ssimfile) {
        ret << ssimfile->ssimfile << ":%";
    } else {
        ret << doc::ExpandQuery(key);
    }
    return ret;
}

// Show one document, answer one query, or say which documents the key could have
// meant.  A key with a colon is a query over the ssim database, so
// `doc dmmeta.ctype:dmmeta.Ctype` puts that record on the page with its attributes
// as links.  A terminal gets the reader; a pipe or a file gets the page once as plain
// text, so `doc acr | grep` and a comptest see the same page.  -html asks for the
// same location as HTML, built from the blocks without the cell grid, which -links
// or -follow still builds.  -bind answers a location per request until killed and
// ignores the key.  No key opens the index txt/README.md, because the copy at the
// repository top is generated and tells the reader not to edit it; `-list` with no
// key still lists every document.  A key that names no document may name a ctype,
// and `doc amc.FCtype` opens its record.  `help` is the page of keys that ? opens,
// and a pipe can write it out.
void doc::Main() {
    ResolveOutput();
    ResolveView();
    doc::ReadmedirRead();
    doc::BaseRead();
    doc::GstaticRead();
    tempstr key;
    if (doc::_db.cmdline.q) {
        key << Qkey(doc::_db.cmdline.key);
    } else {
        key << doc::_db.cmdline.key;
    }
    tempstr path(doc::ResolveLoc(key));
    bool exact = ch_N(path) > 0 && !(doc::_db.cmdline.list && doc::c_match_N() > 0);
    bool html = doc::_db.cmdline.html;
    bool serving = ch_N(doc::_db.cmdline.bind) > 0;
    bool siting = ch_N(doc::_db.cmdline.site) > 0;
    bool grid = !html && !serving && !siting;
    bool listing = doc::_db.cmdline.list;
    if (exact && (grid || doc::_db.cmdline.links || doc::_db.cmdline.follow > 0)) {
        doc::RenderPage(path);
    } else if (!exact && !listing && !html) {
        doc::RenderMatch(key);
    }
    doc::FLink *follow = exact && doc::_db.cmdline.follow > 0 ? doc::link_Find(doc::_db.cmdline.follow - 1) : NULL;
    tempstr target(follow ? algo::strptr(follow->target) : algo::strptr());
    bool fold = doc::Foldflip(Pathcomp(target, "#LL"));
    tempstr here(doc::_db.page);
    tempstr next = fold ? tempstr() : doc::ResolveTarget(here, target);
    if (fold) {
        doc::RenderPage(here);
    } else if (ch_N(next) > 0) {
        doc::RenderPage(next);
    }
    bool interactive = doc::_db.cmdline.pager && !html && isatty(STDOUT_FILENO) && isatty(STDIN_FILENO);
    if (ch_N(doc::_db.cmdline.bind) > 0) {
        doc::Serve();
    } else if (listing) {
        ListMatch(key);
    } else if (doc::_db.cmdline.links) {
        ListLink();
    } else if (ch_N(doc::_db.cmdline.catalog) > 0) {
        doc::WriteCatalog(doc::_db.cmdline.catalog);
    } else if (siting && ch_N(doc::_db.cmdline.sitelist) > 0) {
        doc::WriteSitelist(doc::_db.cmdline.site, doc::_db.cmdline.sitelist);
    } else if (siting) {
        tempstr seed;
        if (ch_N(doc::_db.cmdline.key) > 0) {
            seed << path;
        }
        doc::WriteSite(doc::_db.cmdline.site, seed);
    } else if (html && exact && doc::_db.cmdline.body) {
        cstring body;
        doc::HtmlBody(body, path);
        EmitOutput(body);
    } else if (html && exact) {
        EmitOutput(doc::HtmlPage(path));
    } else if (html) {
        EmitOutput(doc::HtmlFind(key));
    } else if (interactive) {
        doc::Browse();
    } else {
        algo::tempstr out;
        doc::PaintPage(out);
        EmitOutput(out);
    }
}
