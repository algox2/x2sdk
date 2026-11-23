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
// Source: cpp/doc/acr.cpp -- Rendering an acr query as a page
//
// Read the ssim database the way the documents are read.  A record is a page:
// `doc dmmeta.ctype:dmmeta.Ctype` runs acr, puts the answer on the page, and links
// every attribute that names another record.  Following a link runs acr again on
// what it named.  The lines are copied as acr wrote them, keeping its column
// alignment and a tree's indentation, and the walk marks token boundaries for
// links.  What an attribute points at comes from the schema, because dmmeta.ssimfile
// and dmmeta.field are inputs of this tool.  The colors are four 256-color indices
// near the hex colors conf/emacs.el gives an ssimfile, which the eight-color
// palette cannot reach: type tag pale blue, attribute name sky blue, value amber,
// quoted value pale green.

#include "include/algo.h"
#include "include/doc.h"

// Return true when LOC is answered from the ssim database rather than from a
// document of the tree.  A query is written ssimfile:key, while no document path
// carries a colon.  NewLink refuses web addresses, which also carry one.
bool doc::QueryQ(algo::strptr loc) {
    return algo::FindChar(loc, ':') >= 0;
}

// Return the word LOC opens with when doc synthesizes a page for it, and the empty
// string otherwise.  The word before the colon says which answer: a word with no
// dot is not a table, so `func:dmmeta.ctype:amc.FCtype` is a page doc builds while
// `dmmeta.func:x` is a row acr answers.  dev.docpage names the vocabulary, so a
// page is a row and a function.  A bare word doc does not know is a table's short
// name, which ExpandQuery expands.
tempstr doc::ViewWord(algo::strptr loc) {
    algo::strptr word = Pathcomp(loc, ":LL");
    bool bare = ch_N(word) < ch_N(loc) && algo::FindChar(word, '.') < 0;
    doc::FDocpage *docpage = bare ? doc::ind_docpage_Find(word) : NULL;
    tempstr ret;
    if (docpage && docpage->word) {
        ret << word;
    }
    return ret;
}

// Return true when LOC names a view of the records its word is handed: the
// functions of a selection, its generated code, its gist.  The selection is what a
// link back from the word leads to and what an edit of the page edits.  `view` on
// the `dev.docpage` rows marks the view words.
bool doc::QueryviewQ(algo::strptr loc) {
    tempstr word(doc::ViewWord(loc));
    doc::FDocpage *docpage = ch_N(word) > 0 ? doc::ind_docpage_Find(word) : NULL;
    return docpage && docpage->view;
}

// Return the query the location LOC means when its word was handed a pattern, and
// the empty string otherwise.  A word answers about one thing: `ns:acr` is a
// namespace page.  A pattern names a set, so `ns:%` means the rows of `dmmeta.ns`
// as an ordinary page of records; without this it looks up a namespace called `%`.
// `bytable` on the `dev.docpage` rows says whether a word's table-name expansion
// is what a pattern means, which `func` is not: it expands to `dmmeta.func`.  A
// word with the mark off keeps its page, so `accesspath:acr.%` takes the regx.  The
// mark is a bool, because acr rejects an empty Pkey into a table with no empty row.  A
// word that is a location answering for all of them, such as `msg`, makes `msg:%`
// that word.
tempstr doc::Wordpattern(algo::strptr loc) {
    tempstr word(doc::ViewWord(loc));
    algo::strptr rest = Pathcomp(loc, ":LR");
    doc::FDocpage *docpage = ch_N(word) > 0 ? doc::ind_docpage_Find(word) : NULL;
    bool pattern = docpage && algo::FindChar(rest, '%') >= 0;
    tempstr ret;
    if (pattern && docpage->bytable) {
        ret << doc::ExpandQuery(loc);
    } else if (pattern && docpage->bare && rest == "%") {
        ret << word;
    }
    return ret;
}

// Return QUERY with a table's short name expanded to the full one, or QUERY
// unchanged when no single table answers to the name.  A page has one canonical
// text, so every location reaching a link, a history or a URL carries the full
// name.  A short name that several tables share (gitfile, target, user) stays as
// written, and acr chooses.
tempstr doc::ExpandQuery(algo::strptr query) {
    algo::strptr word = Pathcomp(query, ":LL");
    bool bare = ch_N(word) < ch_N(query) && algo::FindChar(word, '.') < 0;
    doc::FSsimfile *ssimfile = bare ? doc::Shortssimfile(word) : NULL;
    tempstr ret;
    if (ssimfile) {
        ret << ssimfile->ssimfile << ":" << Pathcomp(query, ":LR");
    } else {
        ret << query;
    }
    return ret;
}

// Return the one table whose short name is WORD, and NULL when no table or more
// than one answers to it.  The short name is the full name without the namespace,
// so `gen` names amcdb.gen.  A name two tables share names neither, so it falls
// through to the search.
doc::FSsimfile *doc::Shortssimfile(algo::strptr word) {
    int nmatch = 0;
    doc::FSsimfile *ret = NULL;
    ind_beg(doc::_db_ssimfile_curs, ssimfile, doc::_db) {
        if (doc::name_Get(ssimfile) == word) {
            nmatch++;
            ret = &ssimfile;
        }
    }ind_end;
    return nmatch == 1 ? ret : NULL;
}

// Return the table the key KEY names, by its full name or by its short name, and NULL when
// KEY names no table.
doc::FSsimfile *doc::Keyssimfile(algo::strptr key) {
    doc::FSsimfile *full = doc::ind_ssimfile_Find(key);
    return full ? full : doc::Shortssimfile(key);
}

// Return the first function the record the location LOC selects stands for, and
// NULL when none does.  amc binds each row of a dmmeta.gstatic table to one
// function per hook of the program's ctype, and a dmmeta.dispatch_msg record to
// its handler.  amc names each function after the record's key, and src_ed
// reports it with that key: comptest `doc.Fold` is `atf_comp.comptest_doc_Fold`.
// A row of a ctype with no hook is a compiled-in constant and has no function.  A
// row with several hooks answers with the first; its gist shows all.  A pattern
// answers NULL, because a page of forty tests has no reason to show one.
doc::FGist *doc::Recgist(algo::strptr loc) {
    tempstr query(doc::LocQuery(loc));
    algo::strptr table = Pathcomp(query, ":LL");
    algo::strptr key = Pathcomp(query, ":LR");
    bool one = ch_N(key) > 0 && algo::FindChar(key, '%') < 0;
    bool bound = one && (doc::Tablegstatic(table) || table == "dmmeta.dispatch_msg");
    if (bound && !doc::ind_gistrec_Find(query)) {
        doc::GistRead(query);
    }
    doc::FGistrec *gistrec = bound ? doc::ind_gistrec_Find(query) : NULL;
    return gistrec ? doc::zd_gist_First(*gistrec) : NULL;
}

// Return the name of the function the record the location LOC selects stands for, and the
// empty string when no function does.
tempstr doc::Recfunc(algo::strptr loc) {
    doc::FGist *gist = doc::Recgist(loc);
    tempstr ret;
    if (gist) {
        ret << gist->gist;
    }
    return ret;
}

// Return true when FIELD is the primary key of its ctype, the first field the ctype
// declares.
static bool PkeyQ(doc::FField &field) {
    doc::FField *first = NULL;
    ind_beg(doc::_db_field_curs, other, doc::_db) {
        if (!first && ctype_Get(other) == ctype_Get(field)) {
            first = &other;
        }
    }ind_end;
    return first == &field;
}

// Return the path of the source file holding the function of the record at LOC,
// when a dmmeta.ssimreq requires that file for the record, and the empty string
// otherwise.  A test often has a file of its own, whose comment says what the test
// proves.  A ssimreq whose child is a dev.gitfile spelled with the table's key,
// such as `cpp/<dir>/$<key>.cpp`, requires one file per record.  The key is
// substituted for the variable naming the table's primary key.  A requirement
// spelled with any other attribute answers nothing.
tempstr doc::Recfile(algo::strptr loc) {
    doc::FGist *gist = doc::Recgist(loc);
    tempstr query(doc::LocQuery(loc));
    doc::FSsimfile *ssimfile = gist ? doc::ind_ssimfile_Find(Pathcomp(query, ":LL")) : NULL;
    tempstr ret;
    if (ssimfile) {
        ind_beg(doc::_db_ssimreq_curs, ssimreq, doc::_db) {
            doc::FField *field = doc::ind_field_Find(parent_field_Get(ssimreq));
            bool fit = ch_N(ret) == 0 && parent_ctype_Get(ssimreq) == ssimfile->ctype
                && child_ssimfile_Get(ssimreq) == "dev.gitfile" && value_Get(ssimreq) == "%"
                && field && PkeyQ(*field);
            if (fit) {
                algo_lib::Replscope scope;
                Set(scope, tempstr() << "$" << name_Get(*field), Pathcomp(query, ":LR"));
                tempstr path(Subst(scope, child_key_Get(ssimreq)));
                if (path == gist->src) {
                    ret << path;
                }
            }
        }ind_end;
    }
    return ret;
}

// Return the heading of the section that shows the source of the record at LOC: the whole
// file when a ssimreq requires it for the record (Recfile), the function otherwise.
tempstr doc::Rechead(algo::strptr loc) {
    tempstr ret;
    ret << (ch_N(doc::Recfile(loc)) > 0 ? "As File" : "As Function");
    return ret;
}

// Return the anchor of the section Rechead names for the record at LOC.
tempstr doc::Recanchor(algo::strptr loc) {
    tempstr ret;
    ret << (ch_N(doc::Recfile(loc)) > 0 ? "as-file" : "as-function");
    return ret;
}

// Return the transcript the page at LOC is about, and the empty string when the
// page is about no single comptest.  A page selecting one atfdb.comptest row shows
// its transcript, whichever spelling reached it.  Reading the records, not the
// word, makes `comptest:doc.Fold` and `atfdb.comptest:doc.Fold` one page.  A
// pattern answers the empty string, like Recgist.
tempstr doc::Rectranscript(algo::strptr loc) {
    tempstr query(doc::LocQuery(loc));
    algo::strptr key = Pathcomp(query, ":LR");
    bool one = Pathcomp(query, ":LL") == "atfdb.comptest" && ch_N(key) > 0
        && algo::FindChar(key, '%') < 0;
    tempstr ret;
    if (one) {
        ret << doc::ComptestFile(key);
    }
    return ret;
}

// Return the path of the transcript the comptest COMPTEST is checked against.
tempstr doc::ComptestFile(algo::strptr comptest) {
    tempstr ret;
    ret << "test/atf_comp/" << comptest;
    return ret;
}

// Return the byte offset just past the word at POS in LINE, where a word is letters,
// digits, underscores and the dot between a namespace and a type.
int doc::WordEnd(algo::strptr line, int pos) {
    int i = pos;
    while (i < ch_N(line) && (algo_lib::AlphaCharQ(line.elems[i]) || algo_lib::DigitCharQ(line.elems[i])
                              || line.elems[i] == '_' || line.elems[i] == '.')) {
        i++;
    }
    return i;
}

// Return the location the text of a code span names, or the empty string when it
// names nothing this tool can open.  A backtick word that names a table
// (`dmmeta.thash`), a ctype (`amc.FCtype`), a namespace (`amc`) or a selection
// (`dmmeta.ctype:doc.FSpan`) becomes a link, so a document needs no author-written
// target.  A table leads to its rows.  A directory of the documentation (`txt/rule`)
// is tried last, so a name that is also a table or namespace stays that.  Anything
// else stays plain text, held by three tests: a span with a space is prose or a
// command; a span with no colon must be a table, a ctype carrying its namespace or
// a namespace, which keeps `u32` from linking to the builtin page; a span with a
// colon must name a table or one of doc's words, which leaves `arg:u32` and
// `-color:N` alone.  A doc word wins over a table of the same name, so `msg` leads
// to the page, as at the command line.
tempstr doc::Codeloc(algo::strptr text) {
    bool spaced = algo::FindChar(text, ' ') >= 0 || ch_N(text) == 0;
    algo::strptr word = Pathcomp(text, ":LL");
    bool colon = !spaced && ch_N(word) < ch_N(text);
    bool own = colon && ch_N(doc::ViewWord(text)) > 0;
    tempstr full(colon && !own ? doc::ExpandQuery(text) : tempstr());
    algo::strptr name = colon ? Pathcomp(full, ":LL") : text;
    bool dotted = algo::FindChar(text, '.') >= 0;
    doc::FSsimfile *ssimfile = spaced ? NULL : doc::ind_ssimfile_Find(name);
    doc::FCtype *ctype = spaced || colon || !dotted ? NULL : doc::ind_ctype_Find(text);
    doc::FNs *ns = spaced || colon || dotted ? NULL : doc::ind_ns_Find(text);
    doc::FReadmedir *dir = spaced || colon ? NULL : doc::ind_readmedir_Find(text);
    tempstr ret;
    if (own) {
        ret << text;
    } else if (colon && ssimfile) {
        ret << full;
    } else if (ssimfile) {
        ret << ssimfile->ssimfile << ":%";
    } else if (ctype) {
        ret << "ctype:" << ctype->ctype;
    } else if (ns) {
        ret << "ns:" << ns->ns;
    } else if (dir) {
        ret << "/" << dir->readmedir << "/";
    }
    return ret;
}

// Record every directory the documentation has a document in, so a code span
// naming one is recognized.  The list is the directories of dev.readmefile with
// the file taken off, each kept once, built after the inputs are read.  Reading
// the table and not the tree offers what git tracks.
void doc::ReadmedirRead() {
    ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
        (void)doc::ind_readmedir_GetOrCreate(Pathcomp(readmefile.gitfile, "/RL"));
    }ind_end;
}

// Return true when LOC names the function view of a query: the C++ functions the
// query's records are about.  The history pushes and pops the view, so Backspace
// leaves it, and -links reaches its links without a terminal.
bool doc::FuncQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "func";
}

// Return the file LOC names when LOC is a file and a function name with a colon
// between them, and the empty string otherwise.  A link out of a file's own
// listing carries this spelling.  The text before the colon must be a file of the
// tree, which no query is.
tempstr doc::FuncsrcSrc(algo::strptr loc) {
    algo::strptr head = Pathcomp(loc, ":LL");
    tempstr ret;
    if (ch_N(head) < ch_N(loc) && algo::FileQ(head)) {
        ret << head;
    }
    return ret;
}

// Return the function LOC names, and the empty string when LOC names none.
// `func:` takes a selection of records (it has a colon), a ctype this tool knows,
// or a function's own key, so `func:dmmeta.Ctype` is every function about that
// ctype and `func:doc.HtmlNav` is one function's source.  A key with `%` is a
// pattern and a key that is a namespace names that namespace's functions; both are
// refused here, because a key is looked up by taking src_ed's first row and
// `algo_lib.%` would show one arbitrary function of thousands.
tempstr doc::FuncsrcName(algo::strptr loc) {
    algo::strptr rest = Pathcomp(loc, ":LR");
    bool set = algo::FindChar(rest, '%') >= 0 || doc::ind_ns_Find(rest) != NULL;
    bool bykey = doc::FuncQ(loc) && algo::FindChar(rest, ':') < 0 && !set
        && !doc::ind_ctype_Find(rest);
    tempstr ret;
    if (bykey || ch_N(doc::FuncsrcSrc(loc)) > 0) {
        ret << rest;
    }
    return ret;
}

// Return true when KEY is an amc key naming one function.  amc keys a ctype by a
// namespace and a name, a field by a ctype and a name, and a function by a field
// and a verb, so three dots mean a function: `doc.FDb.anchor.Alloc`, or
// `doc.FAnchor..Init` with an empty middle for the ctype's own constructor.
bool doc::AmckeyQ(algo::strptr key) {
    return StartsWithQ(doc::Funckeyloc(key), "func:");
}

// Return the amc key the marker line LINE names, and the empty string when LINE is
// not a marker.  amc opens the comment above each generated thing with `// --- <key>`.
tempstr doc::Funckey(algo::strptr line) {
    algo::strptr text = algo::Trimmed(line);
    tempstr ret;
    if (StartsWithQ(text, "// --- ")) {
        ret << doc::RestFrom(text, 7);
    }
    return ret;
}

// Return the location the amc key KEY leads to, and the empty string when it leads
// nowhere.  A key of three dots is a function and a key of one is a ctype; amc
// writes markers for no other kind.
tempstr doc::Funckeyloc(algo::strptr key) {
    int ndot = 0;
    frep_(i, ch_N(key)) {
        ndot += key.elems[i] == '.' ? 1 : 0;
    }
    tempstr ret;
    if (ndot == 3) {
        ret << "func:" << key;
    } else if (ndot == 1) {
        ret << "ctype:" << key;
    }
    return ret;
}

// Return true when LOC names the source of one function.
bool doc::FuncsrcQ(algo::strptr loc) {
    return ch_N(doc::FuncsrcName(loc)) > 0;
}

// Return true when LOC is a `func:` whose argument is a regex over function names.
// A function's key depends on its ctype or namespace, so an argument with `%` goes
// to src_ed as written, without resolving to a record.  `algo.Smallstr100%` is
// a ctype's name and a prefix of thirty-one function keys, and resolving it either
// way answers a question the reader did not ask.  A colon marks a selection of
// records, which names its own subjects.
bool doc::FuncregxQ(algo::strptr loc) {
    algo::strptr rest = Pathcomp(loc, ":LR");
    return doc::FuncQ(loc) && algo::FindChar(rest, ':') < 0
        && algo::FindChar(rest, '%') >= 0;
}

// Return true when LOC names the generated-code view of a query: what amc emitted
// for the ctypes the query's records are about.
bool doc::CodeQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "code";
}

// Return true when LOC names one ctype's own page.
bool doc::CtypeQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "ctype";
}

// Return the acr query that selects the ctype NAME.
tempstr doc::CtypeQuery(algo::strptr name) {
    tempstr ret;
    ret << "dmmeta.ctype:" << name;
    return ret;
}

// Return the ctype page QUERY has one of, and the empty string when it selects
// anything but a single ctype.  A page selecting many has no one ctype to lead to.
tempstr doc::CtypeLoc(algo::strptr query) {
    algo::strptr table = Pathcomp(query, ":LL");
    algo::strptr key = Pathcomp(query, ":LR");
    bool one = table == "dmmeta.ctype" && ch_N(key) > 0 && algo::FindChar(key, '%') < 0;
    tempstr ret;
    if (one) {
        ret << "ctype:" << key;
    }
    return ret;
}

// Return true when the page at LOC selects records from the ssim database.  A
// document resolves to itself through LocQuery as a query does, so both tests
// together tell them apart.  Only record pages carry the schema and access-path flags.
bool doc::RecordsQ(algo::strptr loc) {
    return doc::QueryQ(loc) && ch_N(doc::LocQuery(loc)) > 0;
}

// Return the namespace whose ctypes the sections of the page at LOC are about, and
// the empty string when the page is about no whole namespace.  `ns:<name>` is the
// one such page; a namespace's README is prose and carries no sections.
tempstr doc::Sectionns(algo::strptr loc) {
    tempstr ret;
    if (doc::NsQ(loc)) {
        ret << Pathcomp(loc, ":LR");
    }
    return ret;
}

// Return true when the page at LOC carries the two sections that open under a
// triangle: the access paths of what it is about, and the code.  Only a ctype's
// page and a namespace's page carry them, because both sections are about ctypes.
// A view of a query is already one of those sections on a page of its own.
bool doc::SectionQ(algo::strptr loc) {
    return ch_N(doc::Sectionns(loc)) > 0 || doc::CtypeQ(loc);
}


// Return true when the page at LOC is a page of records: acr answered it, so the
// pane maps its rows.  A namespace's README carries the same sections but is a
// document, whose pane is the documents of its directory.
bool doc::RecpageQ(algo::strptr loc) {
    return doc::QueryQ(loc) && doc::FoldQ(loc);
}

// Return true when the page at LOC carries any section that opens under a heading of its
// own: the access paths and the code, the rows of a table, the function behind a record.
bool doc::FoldQ(algo::strptr loc) {
    return doc::SectionQ(loc) || ch_N(doc::Datassimfile(loc)) > 0 || ch_N(doc::Recfunc(loc)) > 0
        || ch_N(doc::Rectranscript(loc)) > 0
        || ch_N(doc::Wholetable(doc::LocQuery(loc))) > 0;
}

// Return the table whose rows the data section of the page at LOC shows, and the
// empty string when the page is about no single table.  A page selecting one row of
// dmmeta.ssimfile gets its table's rows as a section, closed until asked for
// because a table may hold ten thousand rows.
tempstr doc::Datassimfile(algo::strptr loc) {
    bool one = Pathcomp(loc, ":LL") == "dmmeta.ssimfile";
    doc::FSsimfile *ssimfile = one ? doc::ind_ssimfile_Find(Pathcomp(loc, ":LR")) : NULL;
    tempstr ret;
    if (ssimfile) {
        ret << ssimfile->ssimfile;
    }
    return ret;
}

// Return the selection the sections of the page at LOC are about.  A page of
// records is about what it selected; a namespace's page is about the one dmmeta.ns
// record naming it, which makes its code section the namespace's own functions.
tempstr doc::SectionQuery(algo::strptr loc) {
    tempstr ns(doc::Sectionns(loc));
    tempstr ret;
    if (ch_N(ns) > 0) {
        ret << "dmmeta.ns:" << ns;
    } else {
        ret << doc::LocQuery(loc);
    }
    return ret;
}

// Return true when LOC names an access path drawing.
bool doc::AccesspathQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "accesspath";
}

// Return true when LOC names one namespace's own page.
bool doc::NsQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "ns";
}

// Return true when LOC names one comptest's own page.
bool doc::ComptestQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "comptest";
}

// Return true when LOC is the page about one message.
bool doc::MsgQ(algo::strptr loc) {
    return doc::ViewWord(loc) == "msg";
}

// Return true when LOC names the page of keys.  It is a location like any other,
// so Enter opens it and Backspace leaves it, and `doc help` writes the table at a
// pipe.  The word has no colon and no document is named help.
bool doc::HelpQ(algo::strptr loc) {
    return loc == "help";
}

// Return true when the bare key LOC is the name of a page doc writes.  A page about
// the whole tree has nothing to put after a colon, so the word alone is the
// location.  dev.docpage says which words those are.
bool doc::BarepageQ(algo::strptr loc) {
    doc::FDocpage *docpage = algo::FindChar(loc, ':') < 0 ? doc::ind_docpage_Find(loc) : NULL;
    return docpage && docpage->bare;
}

// Return the acr query LOC selects its records with, and the empty string when LOC
// selects none.  A view carries its query after its word.  A ctype page carries a
// ctype name, so the word expands to the table it is the short name of.  A page
// showing one function or a drawing selects nothing.
tempstr doc::LocQuery(algo::strptr loc) {
    bool view = doc::QueryviewQ(loc);
    tempstr ret;
    if (doc::FuncsrcQ(loc) || doc::AccesspathQ(loc) || doc::NsQ(loc)) {
        ret << "";
    } else if (doc::CtypeQ(loc) || doc::MsgQ(loc)) {
        ret << doc::CtypeQuery(Pathcomp(loc, ":LR"));
    } else if (doc::ComptestQ(loc)) {
        ret << "atfdb.comptest:" << Pathcomp(loc, ":LR");
    } else if (view) {
        ret << Pathcomp(loc, ":LR");
    } else {
        ret << loc;
    }
    return ret;
}

// Return the table QUERY selects the whole of, and the empty string when it selects
// less.  `dmmeta.ns:%` is the whole table and `dmmeta.ns:dmmeta` is one row, which
// matters because the closure of every record is the database: `dmmeta.ns:%` with
// -xref answers with 53,071 records where the table has 199.
tempstr doc::Wholetable(algo::strptr query) {
    algo::strptr table = Pathcomp(query, ":LL");
    bool whole = Pathcomp(query, ":LR") == "%";
    doc::FSsimfile *ssimfile = whole ? doc::ind_ssimfile_Find(table) : NULL;
    tempstr ret;
    if (ssimfile) {
        ret << ssimfile->ssimfile;
    }
    return ret;
}

// Return true when the query QUERY is answered with its records and nothing around
// them.  A selection naming one record is fetched as its pkey cross-reference
// closure drawn as a tree, so the page shows the ctype and arg of a field row.  The
// full closure of a common ctype runs to several hundred rows.  A selection naming
// a set, marked by `%`, is fetched flat, because a set's closure is the database
// (`dmmeta.ns:abt%` reaches 629 rows from five) and would bury the columns.  Flags
// for the three parts would make eight pages, six of them unwanted, so none exist.
bool doc::FlatQ(algo::strptr query) {
    return algo::FindChar(Pathcomp(query, ":LR"), '%') >= 0;
}

// Return the flags acr answers the query QUERY under, spelled the way acr takes
// them.  They follow from the selection, so a reader can paste the line into a shell.
tempstr doc::AcrFlag(algo::strptr query) {
    tempstr ret;
    if (!doc::FlatQ(query)) {
        ret << " -xref -l -tree";
    }
    if (doc::_db.meta) {
        ret << " -meta";
    }
    return ret;
}

// Return the options the page at LOC carries: the sections it has open, and the
// tab.  They use acr's own spelling because the box holds a command line a reader
// copies and runs.  The closure is not among them, because it follows from the
// selection.  A location carries only the flags it honors, tested as the emitter
// tests them: tabs for a page acr answered, the two folds for a ctype's or a
// namespace's page, the data fold for one table, the directory fold for a document.
// Otherwise `ns:abt` draws an Access Paths fold whose link has no `-vis`.
tempstr doc::PageFlag(algo::strptr loc) {
    bool tab = doc::RecordsQ(loc);
    bool section = doc::SectionQ(loc);
    bool data = ch_N(doc::Datassimfile(loc)) > 0;
    tempstr ret;
    if (tab && doc::_db.meta) {
        ret << " -meta";
    }
    if (tab && doc::_db.showcmd) {
        ret << " -showcmd";
    }
    if (section && doc::_db.vis) {
        ret << " -vis";
    }
    if (section && doc::_db.code) {
        ret << " -code";
    }
    if (data && doc::_db.data) {
        ret << " -data";
    }
    if (doc::DocpageQ(loc) && doc::_db.dir) {
        ret << " -dir";
    }
    return ret;
}

// Return the canonical text of the page showing LOC: the flags in force, then the
// location.  The text says the whole page, so a reader sees the state and can type
// it back.  The flags use acr's spelling.  The status line and the browser's
// search box show the same text.
tempstr doc::PageText(algo::strptr loc) {
    tempstr flag(doc::PageFlag(loc));
    tempstr ret;
    if (ch_N(flag) > 0) {
        ret << algo::Trimmed(flag) << " ";
    }
    ret << loc;
    return ret;
}

// Take the flags the canonical text TEXT spells and return the location that
// follows them.  A flag absent from the text is off.  acr's `-meta:N` spelling is
// accepted too, and a leading word this tool does not take is stepped over.
tempstr doc::ReadText(algo::strptr text) {
    int i = doc::SkipSpace(text, 0);
    bool flag = true;
    doc::_db.meta = false;
    doc::_db.showcmd = false;
    doc::_db.vis = false;
    doc::_db.code = false;
    doc::_db.data = false;
    doc::_db.dir = false;
    while (flag && i < ch_N(text)) {
        int end = i;
        while (end < ch_N(text) && text.elems[end] != ' ') {
            end++;
        }
        algo::strptr word(text.elems + i, end - i);
        algo::strptr name = Pathcomp(word, ":LL");
        bool on = algo::FindChar(word, ':') < 0 || Pathcomp(word, ":LR") != "N";
        flag = ch_N(word) > 0 && word.elems[0] == '-';
        if (flag) {
            doc::_db.meta = name == "-meta" ? on : doc::_db.meta;
            doc::_db.showcmd = name == "-showcmd" ? on : doc::_db.showcmd;
            doc::_db.vis = name == "-vis" ? on : doc::_db.vis;
            doc::_db.code = name == "-code" ? on : doc::_db.code;
            doc::_db.data = name == "-data" ? on : doc::_db.data;
            doc::_db.dir = name == "-dir" ? on : doc::_db.dir;
            i = doc::SkipSpace(text, end);
        }
    }
    tempstr ret;
    ret << doc::RestFrom(text, i);
    return ret;
}

// Return the acr command line that answers QUERY in the shape its selection asks
// for (`FlatQ`).  With EDIT the line carries -e, which opens the selected records in
// an editor and writes back the result.
tempstr doc::AcrCmdline(algo::strptr query, bool edit DFLTVAL(false)) {
    bool flat = doc::FlatQ(query);
    command::acr acr;
    acr.query = query;
    acr.in = doc::_db.cmdline.in;
    acr.xref = !flat;
    acr.l = !flat;
    acr.tree = !flat;
    acr.loose = !flat;
    acr.meta = doc::_db.meta;
    acr.report = false;
    acr.e = edit;
    return command::acr_ToCmdline(acr);
}

// Return the byte offset just past the token of LINE that begins at POS.  A token
// runs to the next space, but acr quotes a value with spaces, as in
// comment:"File with ssim tuples", so a quote suspends the rule until its partner.
// Both quote characters occur: comments use double, c++ defaults such as
// dflt:'"data"' use single.
int doc::TokenEnd(algo::strptr line, int pos) {
    int i = pos;
    char quote = 0;
    while (i < ch_N(line) && (quote != 0 || line.elems[i] != ' ')) {
        bool open = quote == 0 && (line.elems[i] == '"' || line.elems[i] == '\'');
        bool close = quote != 0 && line.elems[i] == quote;
        quote = open ? line.elems[i] : quote;
        quote = close ? 0 : quote;
        i++;
    }
    return i;
}

// Return TEXT without the pair of quotes acr wrapped it in, or TEXT itself when it
// carries none.
algo::strptr doc::Unquote(algo::strptr text) {
    int n = ch_N(text);
    char first = n > 0 ? text.elems[0] : 0;
    bool quoted = n >= 2 && (first == '"' || first == '\'') && text.elems[n - 1] == first;
    return quoted ? algo::strptr(text.elems + 1, n - 2) : text;
}

// Return the location that shows the record VALUE of the table SSIMFILE.  A ctype
// has a page of its own, so an attribute naming one leads there and not to the bare
// row.
tempstr doc::TableLoc(algo::strptr ssimfile, algo::strptr value) {
    tempstr ret;
    ret << (ssimfile == "dmmeta.ctype" ? algo::strptr("ctype") : ssimfile) << ":" << value;
    return ret;
}

// Return the query that retrieves what the attribute NAME:VALUE of a record of
// SSIMFILE points at, or the empty string when it points at nothing.  A field's
// arg names a ctype; when that ctype has a table, the value is a key into it.  A
// scalar arg refers to no record.  The field and table come from the typed
// dmmeta.field and dmmeta.ssimfile records, so no second acr run is parsed.
static tempstr AttrQuery(algo::strptr ssimfile, algo::strptr name, algo::strptr value) {
    doc::FSsimfile *file = doc::ind_ssimfile_Find(ssimfile);
    doc::FField *field = file ? doc::ind_field_Find(dmmeta::Field_Concat_ctype_name(file->ctype, name)) : NULL;
    doc::FSsimfile *argfile = field ? doc::ind_ssimfile_ctype_Find(field->arg) : NULL;
    tempstr ret;
    if (argfile && ch_N(value) > 0) {
        ret << doc::TableLoc(argfile->ssimfile, value);
    }
    return ret;
}

// Return the query the attribute TEXT of a record of SSIMFILE leads to, or the empty
// string when it leads nowhere.  PKEY says TEXT is the record's primary key, the
// first attribute of its line.  An attribute referring to another record leads to
// it (AttrQuery).  The record's own key leads to a query narrowing the page to that
// record.  The first sense wins where a key is also a reference.  This is the rule
// apart from the drawing, so a browser anchor and a terminal underline agree.
tempstr doc::AttrTarget(algo::strptr ssimfile, algo::strptr text, bool pkey) {
    int colon = algo::FindChar(text, ':');
    algo::strptr name = colon >= 0 ? algo::strptr(text.elems, colon) : text;
    algo::strptr shown = colon >= 0 ? doc::RestFrom(text, colon + 1) : algo::strptr();
    algo::strptr value = doc::Unquote(shown);
    tempstr ret(AttrQuery(ssimfile, name, value));
    bool own = ch_N(ret) == 0 && pkey && ch_N(ssimfile) > 0 && ch_N(value) > 0;
    if (own) {
        ret << doc::TableLoc(ssimfile, value);
    }
    return ret;
}

// Lay the type tag that opens a line of acr's answer onto the page, and return the
// table it names.  The tag is colored but not a link, because the attribute to its
// right already leads where the reader wants to go.  A line that opens with a word
// naming no table (acr's report, a complaint) is drawn dim and uncolored, so the
// color down the left edge marks records.
static tempstr PutHead(algo::strptr text) {
    doc::FSsimfile *file = doc::ind_ssimfile_Find(text);
    doc::Attr attr(file ? doc_Attr_plain : doc_Attr_dim);
    doc::PutText(text, attr, doc::Color(file ? doc_Color_paleblue : doc_Color_default));
    tempstr ret;
    if (file) {
        ret << text;
    }
    return ret;
}

// Lay one attribute of a record onto the page, as its name, a colon and its value,
// underlined as a whole when it names a record the reader can reach.  PKEY says this
// is the first attribute of the line, the record's primary key.  Following a
// reference shows its record; following a primary key narrows the page to that
// record; the first sense wins.  The colors match the tree's emacs mode: name sky
// blue, value amber, quoted value pale green.  The value is carried as printed and
// unquoted, so the quotes tell a string from a bare token.
static void PutAttr(algo::strptr ssimfile, algo::strptr text, bool pkey) {
    int colon = algo::FindChar(text, ':');
    algo::strptr name = colon >= 0 ? algo::strptr(text.elems, colon) : text;
    algo::strptr shown = colon >= 0 ? doc::RestFrom(text, colon + 1) : algo::strptr();
    algo::strptr value = doc::Unquote(shown);
    int link = doc::NewLink(doc::AttrTarget(ssimfile, text, pkey));
    doc::Attr attr(doc_Attr_plain);
    if (link > 0) {
        attr.value |= doc_Attr_underline;
    }
    doc::Color keycolor(colon >= 0 ? doc_Color_skyblue : doc_Color_default);
    doc::Color valcolor(ch_N(shown) > ch_N(value) ? doc_Color_palegreen : doc_Color_amber);
    doc::PutText(name, attr, keycolor, link);
    doc::PutText(colon >= 0 ? ":" : "", attr, doc::Color(doc_Color_default), link);
    doc::PutText(shown, attr, valcolor, link);
}

// Lay one line of acr's answer onto the page, copied as acr wrote it so columns
// and a tree's indentation stay aligned.  The walk finds each token: the first is
// the table name, and each later one is an attribute that becomes a link.
static void PutLine(algo::strptr line) {
    tempstr ssimfile;
    int i = 0;
    int itok = 0;
    while (i < ch_N(line)) {
        bool space = line.elems[i] == ' ';
        int end = space ? i + 1 : doc::TokenEnd(line, i);
        algo::strptr text(line.elems + i, end - i);
        if (space) {
            doc::PutText(text, doc::Attr(doc_Attr_plain), doc::Color(doc_Color_default));
        } else if (itok == 0) {
            ssimfile = PutHead(text);
        } else {
            PutAttr(ssimfile, text, itok == 1);
        }
        itok += space ? 0 : 1;
        i = end;
    }
    doc::EndRow();
}

// Return the noun NOUN with the count N after it in parentheses.  The noun stays
// singular, because a word names one element of a set and the set itself.
tempstr doc::Count(int n, algo::strptr noun) {
    tempstr ret;
    ret << noun << " (" << n << ")";
    return ret;
}

// Return the number of records the acr answer ANSWER carries.  A record is a line
// opening with a table name, so the count is right under a closure.  The count
// belongs at the head, so an empty page reads as an empty table and not as a dead
// link.
int doc::NRecord(algo::strptr answer) {
    int ret = 0;
    ind_beg(algo::Line_curs, line, answer) {
        int beg = doc::SkipSpace(line, 0);
        algo::strptr tag(line.elems + beg, doc::TokenEnd(line, beg) - beg);
        ret += doc::ind_ssimfile_Find(tag) ? 1 : 0;
    }ind_end;
    return ret;
}

// Return the acr command line that answers with the declaration of the ctype NAME.
// The flags are the reader's, as on any acr page, so the page's canonical text
// describes it.
tempstr doc::CtypeCmdline(algo::strptr name) {
    return doc::AcrCmdline(doc::CtypeQuery(name));
}

// Lay the ctype NAME onto the page: its declaration, what amc made of it, what acts
// on it, and where it sits.  The declaration is the pkey closure of the ctype's
// row, which gives its fields, types, defaults and purposes.  The generated code and
// the functions follow when their flags are set.  Then come the tables that build
// their key from it, the tables that mention it, the command lines that take it as
// an option, and the named values its fields carry.
void doc::RenderCtype(algo::strptr name) {
    tempstr cmd(doc::CtypeCmdline(name));
    tempstr out(doc::ToolOut(cmd));
    doc::PutAnchor("records");
    doc::PutNote(tempstr() << doc::Count(doc::NRecord(out), "record") << "   " << doc::Querytext(cmd));
    ind_beg(algo::Line_curs, line, out) {
        PutLine(line);
    }ind_end;
    doc::EndRow();
    doc::SubjectOne(name);
    tempstr prose(doc::Ssimdoc(doc::CtypeSsimfile(name)));
    if (ch_N(prose) > 0) {
        doc::ParseText(prose);
        doc::RenderDoc();
        doc::EndRow();
    }
    tempstr text(doc::CtypeText(name));
    if (ch_N(text) > 0) {
        doc::EndRow();
        doc::ParseText(text);
        doc::RenderDoc();
    }
}

// Run acr for QUERY and lay its answer on the page.  The page opens with the record
// count, so an empty table is not a broken link, and the command line, because the
// key does not say which flags were in force and the line can be pasted into a
// shell.  Then comes acr's output, one page row per line.  acr's diagnostics share
// the stream, so a query naming a missing table shows the complaint.
void doc::RenderQuery(algo::strptr query) {
    tempstr out(doc::AcrOut(query));
    tempstr cmd;
    cmd << "acr " << query << doc::AcrFlag(query);
    doc::PutAnchor("records");
    doc::PutNote(tempstr() << doc::Count(doc::NRecord(out), "record") << "   " << doc::Querytext(cmd));
    ind_beg(algo::Line_curs, line, out) {
        PutLine(line);
    }ind_end;
}

// Lay the records QUERY selects onto the page, with no closure around them.  The
// note above them is the plain command line that ran.
void doc::RenderFlat(algo::strptr query) {
    tempstr out(doc::AcrFlat(query));
    tempstr cmd;
    cmd << "acr " << query;
    doc::PutNote(tempstr() << doc::Count(doc::NRecord(out), "record") << "   " << doc::Querytext(cmd));
    ind_beg(algo::Line_curs, line, out) {
        PutLine(line);
    }ind_end;
}

// Return everything the command line CMD wrote, its diagnostics with it.  Every
// answer comes from another tool (acr, src, amc_vis) that writes complaints to
// the error stream, so the streams are joined and a non-zero exit is not an error.
// The cap is one size for every caller, because the largest answer is a namespace's
// generated code.  An answer already fetched is handed over and dropped, so a run of
// ten thousand pages never holds ten thousand answers.  A site fetches the command
// lines ahead in parallel.  The command line comes from a generated printer, which
// bash-quotes every value, so request text arrives as one argument.
tempstr doc::ToolOut(algo::strptr cmd) {
    doc::FToolout *toolout = doc::ind_toolout_Find(cmd);
    verblog("doc.toolout" << Keyval("hit", toolout != NULL) << Keyval("cmd", cmd));
    tempstr ret;
    if (toolout) {
        ret << toolout->out;
        doc::ind_toolout_Remove(*toolout);
        doc::zd_toolout_Remove(*toolout);
        ch_RemoveAll(toolout->out);
    } else {
        ret << algo::SysEval(tempstr() << cmd << " 2>&1", algo::FailokQ(true), 64 * 1024 * 1024);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Hold OUT as the answer to CMD, for the page that is about to ask.  A site runs
// its pages' command lines earlier and several at a time, and the page asks ToolOut
// as before.  A stash that missed costs one wasted subprocess, never a wrong page.
void doc::ToolStash(algo::strptr cmd, algo::strptr out) {
    if (!doc::ind_toolout_Find(cmd)) {
        doc::FToolout &toolout = doc::toolout_Alloc();
        toolout.cmd = cmd;
        toolout.out = out;
        (void)doc::toolout_XrefMaybe(toolout);
    }
}

// -----------------------------------------------------------------------------

// Return true when the answer to CMD is already held.
bool doc::ToolstashQ(algo::strptr cmd) {
    return doc::ind_toolout_Find(cmd) != NULL;
}

// Return the command line that selects QUERY and nothing around it.  The flags in
// force describe the reader's query, so another box is asked plainly: a table's
// ssimfile record is wanted without its schema closure.  A section beside the
// records is computed from the same plain answer, because a closure that runs to
// the schema makes src_ed or amc_vis scan far more than was asked.
tempstr doc::AcrFlatCmdline(algo::strptr query) {
    command::acr acr;
    acr.query = query;
    acr.in = doc::_db.cmdline.in;
    acr.report = false;
    return command::acr_ToCmdline(acr);
}

// Run acr for QUERY with no flags at all and return everything it wrote.
tempstr doc::AcrFlat(algo::strptr query) {
    return doc::ToolOut(doc::AcrFlatCmdline(query));
}

// Run acr for QUERY under the view now in force and return everything it wrote.
// The diagnostics share the stream, so a query naming a missing table shows the
// complaint where the records would have been.
tempstr doc::AcrOut(algo::strptr query) {
    tempstr cmd(doc::AcrCmdline(query));
    return doc::ToolOut(cmd);
}

// Lay one dim row of plain text onto the page: the command line the rows below it
// came from, or a note saying why there are none.  The command line lets a reader
// paste it into a shell.
// Return what to show in place of the command line CMD: the line itself, or the word
// `query` when it is too long to read.  Past eighty characters a line goes behind
// the word, which a browser opens on a click and the terminal shows alone; `e`
// reruns the line.
tempstr doc::Querytext(algo::strptr cmd) {
    tempstr ret;
    ret << (ch_N(cmd) > 80 ? algo::strptr("query") : cmd);
    return ret;
}

// Lay one dim row of plain text onto the page: the command line the rows below it came
// from, or a note saying why there are none.
void doc::PutNote(algo::strptr text) {
    doc::PutText(text, doc::Attr(doc_Attr_dim), doc::Color(doc_Color_default));
    doc::EndRow();
}

// Lay the heading of a section that opens and closes onto the page: NAME, anchored at
// SLUG, drawn open when ON, and turning the option OPT the other way when followed.
// The heading is drawn open or shut, so a reader sees the section exists.  It is a
// link, and following it flips OPT as doc's command line spells it.  The link carries
// the anchor, so the reader stays on the section.  A section that cannot close names
// no option and has no triangle.
void doc::PutFoldhead(algo::strptr name, algo::strptr slug, algo::strptr opt, bool on) {
    tempstr target;
    if (ch_N(opt) > 0) {
        target << opt << "#" << slug;
    }
    int link = doc::NewLink(target);
    doc::PutAnchor(slug);
    if (ch_N(opt) > 0) {
        doc::PutText(on ? "\u25be " : "\u25b8 ", doc::Attr(doc_Attr_bold), doc::Color(doc_Color_default), link);
    }
    doc::PutText(name, doc::Attr(doc_Attr_bold), doc::Color(doc_Color_amber), link);
    doc::EndRow();
}
