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
// Header: include/doc.h
//

#include "include/gen/doc_gen.h"
#include "include/gen/doc_gen.inl.h"

namespace doc { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/doc/acr.cpp -- Rendering an acr query as a page
    //

    // Return true when LOC is answered from the ssim database rather than from a
    // document of the tree.  A query is written ssimfile:key, while no document path
    // carries a colon.  NewLink refuses web addresses, which also carry one.
    bool QueryQ(algo::strptr loc);

    // Return the word LOC opens with when doc synthesizes a page for it, and the empty
    // string otherwise.  The word before the colon says which answer: a word with no
    // dot is not a table, so `func:dmmeta.ctype:amc.FCtype` is a page doc builds while
    // `dmmeta.func:x` is a row acr answers.  dev.docpage names the vocabulary, so a
    // page is a row and a function.  A bare word doc does not know is a table's short
    // name, which ExpandQuery expands.
    tempstr ViewWord(algo::strptr loc);

    // Return true when LOC names a view of the records its word is handed: the
    // functions of a selection, its generated code, its gist.  The selection is what a
    // link back from the word leads to and what an edit of the page edits.  `view` on
    // the `dev.docpage` rows marks the view words.
    bool QueryviewQ(algo::strptr loc);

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
    tempstr Wordpattern(algo::strptr loc);

    // Return QUERY with a table's short name expanded to the full one, or QUERY
    // unchanged when no single table answers to the name.  A page has one canonical
    // text, so every location reaching a link, a history or a URL carries the full
    // name.  A short name that several tables share (gitfile, target, user) stays as
    // written, and acr chooses.
    tempstr ExpandQuery(algo::strptr query);

    // Return the one table whose short name is WORD, and NULL when no table or more
    // than one answers to it.  The short name is the full name without the namespace,
    // so `gen` names amcdb.gen.  A name two tables share names neither, so it falls
    // through to the search.
    doc::FSsimfile *Shortssimfile(algo::strptr word);

    // Return the table the key KEY names, by its full name or by its short name, and NULL when
    // KEY names no table.
    doc::FSsimfile *Keyssimfile(algo::strptr key);

    // Return the first function the record the location LOC selects stands for, and
    // NULL when none does.  amc binds each row of a dmmeta.gstatic table to one
    // function per hook of the program's ctype, and a dmmeta.dispatch_msg record to
    // its handler.  amc names each function after the record's key, and src_ed
    // reports it with that key: comptest `doc.Fold` is `atf_comp.comptest_doc_Fold`.
    // A row of a ctype with no hook is a compiled-in constant and has no function.  A
    // row with several hooks answers with the first; its gist shows all.  A pattern
    // answers NULL, because a page of forty tests has no reason to show one.
    doc::FGist *Recgist(algo::strptr loc);

    // Return the name of the function the record the location LOC selects stands for, and the
    // empty string when no function does.
    tempstr Recfunc(algo::strptr loc);

    // Return the path of the source file holding the function of the record at LOC,
    // when a dmmeta.ssimreq requires that file for the record, and the empty string
    // otherwise.  A test often has a file of its own, whose comment says what the test
    // proves.  A ssimreq whose child is a dev.gitfile spelled with the table's key,
    // such as `cpp/<dir>/$<key>.cpp`, requires one file per record.  The key is
    // substituted for the variable naming the table's primary key.  A requirement
    // spelled with any other attribute answers nothing.
    tempstr Recfile(algo::strptr loc);

    // Return the heading of the section that shows the source of the record at LOC: the whole
    // file when a ssimreq requires it for the record (Recfile), the function otherwise.
    tempstr Rechead(algo::strptr loc);

    // Return the anchor of the section Rechead names for the record at LOC.
    tempstr Recanchor(algo::strptr loc);

    // Return the transcript the page at LOC is about, and the empty string when the
    // page is about no single comptest.  A page selecting one atfdb.comptest row shows
    // its transcript, whichever spelling reached it.  Reading the records, not the
    // word, makes `comptest:doc.Fold` and `atfdb.comptest:doc.Fold` one page.  A
    // pattern answers the empty string, like Recgist.
    tempstr Rectranscript(algo::strptr loc);

    // Return the path of the transcript the comptest COMPTEST is checked against.
    tempstr ComptestFile(algo::strptr comptest);

    // Return the byte offset just past the word at POS in LINE, where a word is letters,
    // digits, underscores and the dot between a namespace and a type.
    int WordEnd(algo::strptr line, int pos);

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
    tempstr Codeloc(algo::strptr text);

    // Record every directory the documentation has a document in, so a code span
    // naming one is recognized.  The list is the directories of dev.readmefile with
    // the file taken off, each kept once, built after the inputs are read.  Reading
    // the table and not the tree offers what git tracks.
    void ReadmedirRead();

    // Return true when LOC names the function view of a query: the C++ functions the
    // query's records are about.  The history pushes and pops the view, so Backspace
    // leaves it, and -links reaches its links without a terminal.
    bool FuncQ(algo::strptr loc);

    // Return the file LOC names when LOC is a file and a function name with a colon
    // between them, and the empty string otherwise.  A link out of a file's own
    // listing carries this spelling.  The text before the colon must be a file of the
    // tree, which no query is.
    tempstr FuncsrcSrc(algo::strptr loc);

    // Return the function LOC names, and the empty string when LOC names none.
    // `func:` takes a selection of records (it has a colon), a ctype this tool knows,
    // or a function's own key, so `func:dmmeta.Ctype` is every function about that
    // ctype and `func:doc.HtmlNav` is one function's source.  A key with `%` is a
    // pattern and a key that is a namespace names that namespace's functions; both are
    // refused here, because a key is looked up by taking src_ed's first row and
    // `algo_lib.%` would show one arbitrary function of thousands.
    tempstr FuncsrcName(algo::strptr loc);

    // Return true when KEY is an amc key naming one function.  amc keys a ctype by a
    // namespace and a name, a field by a ctype and a name, and a function by a field
    // and a verb, so three dots mean a function: `doc.FDb.anchor.Alloc`, or
    // `doc.FAnchor..Init` with an empty middle for the ctype's own constructor.
    bool AmckeyQ(algo::strptr key);

    // Return the amc key the marker line LINE names, and the empty string when LINE is
    // not a marker.  amc opens the comment above each generated thing with `// --- <key>`.
    tempstr Funckey(algo::strptr line);

    // Return the location the amc key KEY leads to, and the empty string when it leads
    // nowhere.  A key of three dots is a function and a key of one is a ctype; amc
    // writes markers for no other kind.
    tempstr Funckeyloc(algo::strptr key);

    // Return true when LOC names the source of one function.
    bool FuncsrcQ(algo::strptr loc);

    // Return true when LOC is a `func:` whose argument is a regex over function names.
    // A function's key depends on its ctype or namespace, so an argument with `%` goes
    // to src_ed as written, without resolving to a record.  `algo.Smallstr100%` is
    // a ctype's name and a prefix of thirty-one function keys, and resolving it either
    // way answers a question the reader did not ask.  A colon marks a selection of
    // records, which names its own subjects.
    bool FuncregxQ(algo::strptr loc);

    // Return true when LOC names the generated-code view of a query: what amc emitted
    // for the ctypes the query's records are about.
    bool CodeQ(algo::strptr loc);

    // Return true when LOC names one ctype's own page.
    bool CtypeQ(algo::strptr loc);

    // Return the acr query that selects the ctype NAME.
    tempstr CtypeQuery(algo::strptr name);

    // Return the ctype page QUERY has one of, and the empty string when it selects
    // anything but a single ctype.  A page selecting many has no one ctype to lead to.
    tempstr CtypeLoc(algo::strptr query);

    // Return true when the page at LOC selects records from the ssim database.  A
    // document resolves to itself through LocQuery as a query does, so both tests
    // together tell them apart.  Only record pages carry the schema and access-path flags.
    bool RecordsQ(algo::strptr loc);

    // Return the namespace whose ctypes the sections of the page at LOC are about, and
    // the empty string when the page is about no whole namespace.  `ns:<name>` is the
    // one such page; a namespace's README is prose and carries no sections.
    tempstr Sectionns(algo::strptr loc);

    // Return true when the page at LOC carries the two sections that open under a
    // triangle: the access paths of what it is about, and the code.  Only a ctype's
    // page and a namespace's page carry them, because both sections are about ctypes.
    // A view of a query is already one of those sections on a page of its own.
    bool SectionQ(algo::strptr loc);

    // Return true when the page at LOC is a page of records: acr answered it, so the
    // pane maps its rows.  A namespace's README carries the same sections but is a
    // document, whose pane is the documents of its directory.
    bool RecpageQ(algo::strptr loc);

    // Return true when the page at LOC carries any section that opens under a heading of its
    // own: the access paths and the code, the rows of a table, the function behind a record.
    bool FoldQ(algo::strptr loc);

    // Return the table whose rows the data section of the page at LOC shows, and the
    // empty string when the page is about no single table.  A page selecting one row of
    // dmmeta.ssimfile gets its table's rows as a section, closed until asked for
    // because a table may hold ten thousand rows.
    tempstr Datassimfile(algo::strptr loc);

    // Return the selection the sections of the page at LOC are about.  A page of
    // records is about what it selected; a namespace's page is about the one dmmeta.ns
    // record naming it, which makes its code section the namespace's own functions.
    tempstr SectionQuery(algo::strptr loc);

    // Return true when LOC names an access path drawing.
    bool AccesspathQ(algo::strptr loc);

    // Return true when LOC names one namespace's own page.
    bool NsQ(algo::strptr loc);

    // Return true when LOC names one comptest's own page.
    bool ComptestQ(algo::strptr loc);

    // Return true when LOC is the page about one message.
    bool MsgQ(algo::strptr loc);

    // Return true when LOC names the page of keys.  It is a location like any other,
    // so Enter opens it and Backspace leaves it, and `doc help` writes the table at a
    // pipe.  The word has no colon and no document is named help.
    bool HelpQ(algo::strptr loc);

    // Return true when the bare key LOC is the name of a page doc writes.  A page about
    // the whole tree has nothing to put after a colon, so the word alone is the
    // location.  dev.docpage says which words those are.
    bool BarepageQ(algo::strptr loc);

    // Return the acr query LOC selects its records with, and the empty string when LOC
    // selects none.  A view carries its query after its word.  A ctype page carries a
    // ctype name, so the word expands to the table it is the short name of.  A page
    // showing one function or a drawing selects nothing.
    tempstr LocQuery(algo::strptr loc);

    // Return the table QUERY selects the whole of, and the empty string when it selects
    // less.  `dmmeta.ns:%` is the whole table and `dmmeta.ns:dmmeta` is one row, which
    // matters because the closure of every record is the database: `dmmeta.ns:%` with
    // -xref answers with 53,071 records where the table has 199.
    tempstr Wholetable(algo::strptr query);

    // Return true when the query QUERY is answered with its records and nothing around
    // them.  A selection naming one record is fetched as its pkey cross-reference
    // closure drawn as a tree, so the page shows the ctype and arg of a field row.  The
    // full closure of a common ctype runs to several hundred rows.  A selection naming
    // a set, marked by `%`, is fetched flat, because a set's closure is the database
    // (`dmmeta.ns:abt%` reaches 629 rows from five) and would bury the columns.  Flags
    // for the three parts would make eight pages, six of them unwanted, so none exist.
    bool FlatQ(algo::strptr query);

    // Return the flags acr answers the query QUERY under, spelled the way acr takes
    // them.  They follow from the selection, so a reader can paste the line into a shell.
    tempstr AcrFlag(algo::strptr query);

    // Return the options the page at LOC carries: the sections it has open, and the
    // tab.  They use acr's own spelling because the box holds a command line a reader
    // copies and runs.  The closure is not among them, because it follows from the
    // selection.  A location carries only the flags it honors, tested as the emitter
    // tests them: tabs for a page acr answered, the two folds for a ctype's or a
    // namespace's page, the data fold for one table, the directory fold for a document.
    // Otherwise `ns:abt` draws an Access Paths fold whose link has no `-vis`.
    tempstr PageFlag(algo::strptr loc);

    // Return the canonical text of the page showing LOC: the flags in force, then the
    // location.  The text says the whole page, so a reader sees the state and can type
    // it back.  The flags use acr's spelling.  The status line and the browser's
    // search box show the same text.
    tempstr PageText(algo::strptr loc);

    // Take the flags the canonical text TEXT spells and return the location that
    // follows them.  A flag absent from the text is off.  acr's `-meta:N` spelling is
    // accepted too, and a leading word this tool does not take is stepped over.
    tempstr ReadText(algo::strptr text);

    // Return the acr command line that answers QUERY in the shape its selection asks
    // for (`FlatQ`).  With EDIT the line carries -e, which opens the selected records in
    // an editor and writes back the result.
    tempstr AcrCmdline(algo::strptr query, bool edit = false);

    // Return the byte offset just past the token of LINE that begins at POS.  A token
    // runs to the next space, but acr quotes a value with spaces, as in
    // comment:"File with ssim tuples", so a quote suspends the rule until its partner.
    // Both quote characters occur: comments use double, c++ defaults such as
    // dflt:'"data"' use single.
    int TokenEnd(algo::strptr line, int pos);

    // Return TEXT without the pair of quotes acr wrapped it in, or TEXT itself when it
    // carries none.
    algo::strptr Unquote(algo::strptr text);

    // Return the location that shows the record VALUE of the table SSIMFILE.  A ctype
    // has a page of its own, so an attribute naming one leads there and not to the bare
    // row.
    tempstr TableLoc(algo::strptr ssimfile, algo::strptr value);

    // Return the query the attribute TEXT of a record of SSIMFILE leads to, or the empty
    // string when it leads nowhere.  PKEY says TEXT is the record's primary key, the
    // first attribute of its line.  An attribute referring to another record leads to
    // it (AttrQuery).  The record's own key leads to a query narrowing the page to that
    // record.  The first sense wins where a key is also a reference.  This is the rule
    // apart from the drawing, so a browser anchor and a terminal underline agree.
    tempstr AttrTarget(algo::strptr ssimfile, algo::strptr text, bool pkey);

    // Return the noun NOUN with the count N after it in parentheses.  The noun stays
    // singular, because a word names one element of a set and the set itself.
    tempstr Count(int n, algo::strptr noun);

    // Return the number of records the acr answer ANSWER carries.  A record is a line
    // opening with a table name, so the count is right under a closure.  The count
    // belongs at the head, so an empty page reads as an empty table and not as a dead
    // link.
    int NRecord(algo::strptr answer);

    // Return the acr command line that answers with the declaration of the ctype NAME.
    // The flags are the reader's, as on any acr page, so the page's canonical text
    // describes it.
    tempstr CtypeCmdline(algo::strptr name);

    // Lay the ctype NAME onto the page: its declaration, what amc made of it, what acts
    // on it, and where it sits.  The declaration is the pkey closure of the ctype's
    // row, which gives its fields, types, defaults and purposes.  The generated code and
    // the functions follow when their flags are set.  Then come the tables that build
    // their key from it, the tables that mention it, the command lines that take it as
    // an option, and the named values its fields carry.
    void RenderCtype(algo::strptr name);

    // Run acr for QUERY and lay its answer on the page.  The page opens with the record
    // count, so an empty table is not a broken link, and the command line, because the
    // key does not say which flags were in force and the line can be pasted into a
    // shell.  Then comes acr's output, one page row per line.  acr's diagnostics share
    // the stream, so a query naming a missing table shows the complaint.
    void RenderQuery(algo::strptr query);

    // Lay the records QUERY selects onto the page, with no closure around them.  The
    // note above them is the plain command line that ran.
    void RenderFlat(algo::strptr query);

    // Return everything the command line CMD wrote, its diagnostics with it.  Every
    // answer comes from another tool (acr, src, amc_vis) that writes complaints to
    // the error stream, so the streams are joined and a non-zero exit is not an error.
    // The cap is one size for every caller, because the largest answer is a namespace's
    // generated code.  An answer already fetched is handed over and dropped, so a run of
    // ten thousand pages never holds ten thousand answers.  A site fetches the command
    // lines ahead in parallel.  The command line comes from a generated printer, which
    // bash-quotes every value, so request text arrives as one argument.
    tempstr ToolOut(algo::strptr cmd);

    // Hold OUT as the answer to CMD, for the page that is about to ask.  A site runs
    // its pages' command lines earlier and several at a time, and the page asks ToolOut
    // as before.  A stash that missed costs one wasted subprocess, never a wrong page.
    void ToolStash(algo::strptr cmd, algo::strptr out);

    // Return true when the answer to CMD is already held.
    bool ToolstashQ(algo::strptr cmd);

    // Return the command line that selects QUERY and nothing around it.  The flags in
    // force describe the reader's query, so another box is asked plainly: a table's
    // ssimfile record is wanted without its schema closure.  A section beside the
    // records is computed from the same plain answer, because a closure that runs to
    // the schema makes src_ed or amc_vis scan far more than was asked.
    tempstr AcrFlatCmdline(algo::strptr query);

    // Run acr for QUERY with no flags at all and return everything it wrote.
    tempstr AcrFlat(algo::strptr query);

    // Run acr for QUERY under the view now in force and return everything it wrote.
    // The diagnostics share the stream, so a query naming a missing table shows the
    // complaint where the records would have been.
    tempstr AcrOut(algo::strptr query);

    // Lay one dim row of plain text onto the page: the command line the rows below it
    // came from, or a note saying why there are none.  The command line lets a reader
    // paste it into a shell.
    // Return what to show in place of the command line CMD: the line itself, or the word
    // `query` when it is too long to read.  Past eighty characters a line goes behind
    // the word, which a browser opens on a click and the terminal shows alone; `e`
    // reruns the line.
    tempstr Querytext(algo::strptr cmd);

    // Lay one dim row of plain text onto the page: the command line the rows below it came
    // from, or a note saying why there are none.
    void PutNote(algo::strptr text);

    // Lay the heading of a section that opens and closes onto the page: NAME, anchored at
    // SLUG, drawn open when ON, and turning the option OPT the other way when followed.
    // The heading is drawn open or shut, so a reader sees the section exists.  It is a
    // link, and following it flips OPT as doc's command line spells it.  The link carries
    // the anchor, so the reader stays on the section.  A section that cannot close names
    // no option and has no triangle.
    void PutFoldhead(algo::strptr name, algo::strptr slug, algo::strptr opt, bool on);

    // -------------------------------------------------------------------
    // cpp/doc/browse.cpp
    //

    // Return the page of keys, as markdown.  The tool writes it for itself and both
    // devices parse it, so the key list exists once.  It sits beside PageKey, so a key
    // added to the reader and not here shows up as half a diff.
    tempstr HelpText();

    // Lay the page of keys onto the page.
    void RenderHelp();

    // Read the page on screen until the reader quits.  The terminal is restored on every
    // path out, including a failed setup, because a terminal left raw with no cursor
    // needs a manual reset.  The key e leaves raw mode, runs the editor, which expects
    // to own the screen, and lays the page out again.
    void Browse();

    // -------------------------------------------------------------------
    // cpp/doc/canvas.cpp
    //

    // Drop the page: its cells, its rows and its links.
    void CanvasClear();

    // Append one cell to the row being built.
    void PutCell(u32 ch, doc::Attr attr, doc::Color color, int link);

    // Close the row being built and start the next one.  Trailing blanks are dropped,
    // because table padding would otherwise leave trailing whitespace in a capture and a
    // wide selection on screen.
    void EndRow();

    // Return the number of cells already in the row being built.
    int RowWidth();

    // Append N blank cells to the row being built.
    void PutSpace(int n);

    // Append blanks until the row being built is COL cells wide.
    void PadTo(int col);

    // Decode the utf-8 sequence of TEXT at POS into CH and return the offset just past
    // it.  A byte that starts no valid sequence passes through as itself, so malformed
    // input garbles one character and keeps the scan in step.
    int Utf8Get(algo::strptr text, int pos, u32 &ch);

    // Append the characters of TEXT to RUN, all carrying the same style.
    void PutRunText(doc::FRun &run, algo::strptr text, doc::Attr attr, doc::Color color, int link);

    // Append cells BEGIN through BEGIN+N of RUN to the row being built.
    void PutRun(doc::FRun &run, int begin, int n);

    // Encode the code point CH as utf-8 and append it to OUT.
    void PrintUtf8(u32 ch, algo::cstring &out);

    // Append the characters of TEXT to the row being built, all carrying the same
    // style and all belonging to LINK, which defaults to no link at all.
    void PutText(algo::strptr text, doc::Attr attr, doc::Color color, int link = 0);

    // Record where each link's first cell landed, so the reader can reach a link
    // without searching the page.  Position is unknown while a link renders, because
    // wrapping moves text and table cells are wrapped one at a time then printed by
    // column.  Reading the finished page settles both.
    void LocateLink();

    // Return true when an occurrence of the searched text begins at column ICOL of row
    // IROW.  The reader steps by this test, and HitQ is the painter's, which wants
    // every covered cell.
    bool HitStartQ(int irow, int icol);

    // Return true when the cell at column ICOL of row IROW falls inside an occurrence of
    // the searched text.  It compares the row's characters, not the painted output, so a
    // match that straddles two styles is one match.
    bool HitQ(int irow, int icol);

    // Paint row IROW into OUT, drawing every cell of link SELECT and every search hit
    // in reverse.  NCOL is the number of cells there is room for, or zero for all.
    // SELECT is the one-based index of the selected link, or zero.  The hit the reader
    // stands on is also bold, so four highlights show which one the arrows leave.  The
    // overlay is applied here and modifies no cell, so a selection move is a repaint.
    // Only the painter makes escape sequences, so no code upstream reasons about nesting.
    // NCOL cuts a row at the window's edge, because a wider row wraps and a frame taller
    // than the window scrolls on every paint.  The plain-text path passes zero.
    void PaintRow(int irow, int select, algo::cstring &out, int ncol = 0);

    // Paint every row of the page into OUT, one line each.
    void PaintPage(algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/doc/doc.cpp
    //

    // Fill _db.c_match with the documents KEY names, and return true when KEY matched
    // a path convention and was not searched for.  The conventions are probed best
    // first and the matches come out in that order, so `acr` lands on the tool's README
    // before the rule file; the lower tiers follow in the list and the renderer names
    // them at the end.  A key matching no convention becomes a substring search over
    // the document paths, and the return value lets the caller show a document or list
    // candidates.
    bool ResolveKey(algo::strptr key);

    // Return the query locations a key that named no document could have meant, one per
    // line, and set NFOUND to how many there were even when NMAX cuts the list.  A
    // table whose name carries the key leads to that table, and a ctype whose name
    // carries it leads to its record, which is what `FCtype` is after.  A dotted key
    // whose namespace exists also offers that namespace's ctypes, so the near miss
    // `algo_lib.FCtype` gets the list its author was choosing from.
    tempstr GuessLoc(algo::strptr key, int nmax, int &nfound);

    // Return the acr query the key KEY selects records with, or nothing when it selects
    // none.  A key that is a query is one; otherwise it names a ctype, a namespace, or a
    // table, whose whole content is the selection.  A pattern handed to `code:` selects
    // ctypes.  `func:` with a regex argument is not resolved, because a function's name
    // is arbitrary and the regex goes to src_ed as written.  A view prefers records
    // where a bare key prefers documents: `func:algo_lib` is the library's functions and
    // `algo_lib` is its README.
    tempstr KeyQuery(algo::strptr key);

    // Return the location the key KEY names, or the empty string when it names no one thing.
    // The candidate documents stay in c_match either way.  One function answers the command
    // line and the page's search box, so they agree.  In order of resolution:
    // - a path, a query or the page of keys is that location;
    // - a leading slash and a fragment come off (targets read as paths from the repository
    // top, so an absolute filesystem path never reaches a file test); the fragment goes
    // back onto the result;
    // - a path convention gives that document;
    // - a directory gives its README, or its listing (with the slash) when it has none;
    // with the slash or without it is one page, so a link carries one location;
    // - a table's name gives its rows, schema and own row; txt/ssimdb prose opens by path;
    // - a table whose rows a program binds to functions gives its gist;
    // - a short table name names the table after the path conventions;
    // - `ssimfile:dmmeta.ctype` and `dmmeta.ssimfile:dmmeta.ctype` are one page;
    // - a key of three dots is an amc key naming one function's source;
    // - a word with a pattern argument is the query over its table: `ns:acr` is the page and
    // `ns:%` the rows of `dmmeta.ns`, by the `ssimfile` of its `dev.docpage` row;
    // - a view's inner key resolves to records, spelled in full because a page has one
    // canonical text;
    // - a ctype's name is its record, and nothing at all is the index.
    tempstr ResolveLoc(algo::strptr want);

    // Return the location a link TARGET written on the page at BASE leads to, or the
    // empty string when this tool cannot open it.  Five forms occur:
    // - a link into a namespace's ssimdb documentation anchored at a table's name is
    // that table's page, because a markdown link can spell a synthesized page no
    // other way;
    // - a target with a colon is an ssim query and is its own location;
    // - a leading slash is a path from the repository top;
    // - a leading hash is a heading in the document being read;
    // - anything else is a path relative to the citing document's directory.
    tempstr ResolveTarget(algo::strptr base, algo::strptr target);

    // Flip the display option the link target TARGET names, and return true when it
    // names none.  A fold heading is the link that carries one.  Following it is no
    // navigation: the location stays, the option rides along every later link, and the
    // history is untouched, so Backspace brings back the page with the code still open.
    // The target is the option as doc's command line spells it, so following `-code`
    // gives the page `doc -code` prints.
    bool Foldflip(algo::strptr target);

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
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:doc

    // -------------------------------------------------------------------
    // cpp/doc/docpage.cpp
    //

    // Lay the access paths of the ctypes the location names onto the page.
    //     (user-implemented function, prototype is in amc-generated header)
    // void docpage_accesspath(); // dev.docpage:accesspath

    // Lay what amc generated for the ctypes of a selection onto the page.
    // void docpage_code(); // dev.docpage:code

    // Lay one ctype onto the page: its declaration, the prose about its table, where it sits.
    // void docpage_ctype(); // dev.docpage:ctype

    // Lay the functions a selection is about, or one function's source, onto the page.
    // void docpage_func(); // dev.docpage:func

    // Lay a gstatic table onto the page as a document: each record and the function it stands for.
    // void docpage_gist(); // dev.docpage:gist

    // Lay the page of keys onto the page.
    // void docpage_help(); // dev.docpage:help

    // Lay one namespace onto the page: its ctypes, sources, dependencies, inputs, tests.
    // void docpage_ns(); // dev.docpage:ns

    // Lay the message roots, or one message, onto the page.
    // void docpage_msg(); // dev.docpage:msg

    // Lay the records a query selects onto the page.
    // void docpage_query(); // dev.docpage:query

    // Return the page the location LOC asks for, or NULL when no generated page answers
    // for it.  The word before the first colon names the page.  A location with no such
    // word is the records of a query.  A bare key is a page about the whole tree, whose
    // own name is the location.  A function's source such as `cpp/doc/ns.cpp:NavText`
    // has a path before its colon and answers to the row of `func:`.
    doc::FDocpage *Docpage(algo::strptr loc);

    // -------------------------------------------------------------------
    // cpp/doc/func.cpp -- The functions and the generated code of a selection
    //

    // Return the offset of the first byte of LINE at or after POS that is not blank.
    int SkipSpace(algo::strptr line, int pos);

    // Make the ctype NAME the one thing the page is about.  Reading subjects off the
    // records would widen the question, because a ctype row's closure reaches the FDb
    // field that holds a pool of it, and the module's two thousand functions answer
    // nothing.
    void SubjectOne(algo::strptr name);

    // Read off the records of the acr answer OUT the things the page is about.  A page
    // names ctypes or namespaces, never a mix: namespaces are collected only when no
    // ctype was found, because a ctype page's closure carries the ctype's namespace row
    // and the page would otherwise be about the whole library.  The namespace pass
    // serves a page that names no ctype, such as dmmeta.ns records.
    void SubjectRead(algo::strptr out);

    // Return the src_ed command line that lists the functions of the page's subjects,
    // spelled so a reader can paste it into a shell.  A ctype's functions are those
    // whose prototype names it (`-where:proto:`).  No filter on a function's own name,
    // because accessors are named after fields and the filter cut the list to a
    // fraction.  No filter by target, because a namespace's sources may sit in a target
    // of another name (`algo` lives in `cpp/lib/algo`), so a path filter matched
    // nothing.  The comment above each function comes back too (doc::FuncAnswer).  A ctype's scan
    // includes generated functions, which are its interface; a namespace's excludes
    // them, since they are fifteen thousand functions nobody asked to read.  A regex is
    // passed as written with the generated sources scanned, because
    // `algo.Smallstr100%` matches only generated functions.  Either way the scan stays
    // in the subject's own namespace, because a prototype match alone answers with
    // every function that takes the type: six hundred across a dozen namespaces for a
    // message header, and the box has no selector to widen or narrow it.
    tempstr FuncCmdline(algo::strptr query);

    // Run CMD, a src_ed command line from doc::FuncCmdline, and return its answer as the
    // page reads it: for each function, its comment as // lines, then the line
    // `path:line: prototype`, the prototype cut before its {.
    tempstr FuncAnswer(algo::strptr cmd);

    // Return the byte offset of the colon that closes the file position src_ed's
    // answer LINE opens with, the second colon of `path:line: prototype`, or -1 when
    // the line has no position.  Both emitters cut at the same place, so a browser
    // anchors the text a terminal underlines.  A path of this tree has no space, which
    // keeps a comment such as `// in algo_lib::_db.errtext` from reading as a file.
    int LocEnd(algo::strptr line);

    // Return the number of functions the src_ed answer ANSWER lists.  A line carrying a
    // file position is one function; anything else src_ed said is not.
    int NFunc(algo::strptr answer);

    // Run acr for QUERY, read off what its records are about, and lay src_ed's
    // answer for those subjects on the page.  The page opens with the src_ed line,
    // which names every subject in its regx, so a reader can paste it into a shell.  The
    // selection is asked plainly, because the closure of a ctype row reaches twenty
    // types the reader did not name.
    void RenderFunc(algo::strptr query);

    // Lay src_ed's answer about the subjects already recorded onto the page.  QUERY
    // names them, and is on the page so a page about nothing can say what it asked.
    void RenderFuncset(algo::strptr query);

    // Return the chunk of a generated header that declares CTYPE, with PATH set to the
    // header and AT to the line it begins at.  The chunk is empty when the header
    // declares no such ctype, and PATH is empty too for a builtin type, which has no
    // namespace.  amc opens each section with a comment naming it, so the span from
    // `// --- amc.FCtype` is that ctype's generated code: where the records live, the
    // struct, and the accessor of every field.  The chunk ends where the struct does,
    // because the functions belong in the src_ed list, where each is a link.
    tempstr CodeChunk(algo::strptr ctype, algo::cstring &path, int &at);

    // Lay the generated declaration of CTYPE onto the page, or one row saying that its
    // namespace's generated header carries none.  The span from `// --- amc.FCtype` to
    // the next section comment is the ctype's generated code.  Reading amc's own
    // boundary keeps the extraction one rule, where matching the struct would list the
    // shapes amc emits.
    void RenderCodeOne(algo::strptr ctype);

    // Run acr for QUERY, read off which ctypes its records are about, and lay what amc
    // generated for each onto the page.  A reader of a field record wants its accessor,
    // a chunk of a generated header that acr cannot answer.  The chunks are separated
    // by a blank row, and each opens with a link to the file and line it came from.
    void RenderCode(algo::strptr query);

    // Return the line of TEXT the comment block ending just above line AT begins at, or
    // AT itself when the line above is not a comment.  Every function here has an
    // introducing comment, which src_ed places above the line it reports.  The run
    // ends at the first non-comment line, so the function above is not dragged in.
    int CommentTop(algo::strptr text, int at);

    // Return the lines FIRST through LAST of TEXT, both included.
    tempstr Lines(algo::strptr text, int first, int last);

    // Ask src_ed where the function NAME lives and read its source into _db.funcsrc.
    // NAME is the function's name or the line it starts on; a link from a listing
    // carries the line, which src_ed already reported.  SRC narrows the question to
    // one file and is empty when the location named the function alone: a key (a target
    // and a name with a dot) is unique, a bare name is not, so a file says which of two
    // static helpers is meant.  The record is empty when no function answers.
    // Otherwise it holds the introducing comment, the prototype and the body, not the
    // rest of the file.
    void ReadFuncsrc(algo::strptr name, algo::strptr src);

    // Read the source of the function the record at LOC stands for into _db.funcsrc,
    // and return true when one answered.  The record's gist already asked src, so
    // src_ed runs once per page.  When a dmmeta.ssimreq requires the function's file
    // for the record (Recfile), the listing is the whole file below its header, because
    // the file comment and static helpers document the record.
    bool ReadRecfunc(algo::strptr loc);

    // Lay the source held in _db.funcsrc onto the page, under a link to the file at the
    // line the function starts on.  The listing keeps the file's line numbers, so a link
    // naming L and a number lands as on the whole file's page.
    void RenderFuncsrcText();

    // Lay the source of the function NAME onto the page, under a link to the file at the
    // line the function starts on.  SRC narrows the search to one file, as ReadFuncsrc says.
    void RenderFuncsrc(algo::strptr name, algo::strptr src);

    // Read what the page at LOC is about and return amc_vis's drawing of the access
    // paths of those ctypes, with CMD set to the command line that produced it.  A word
    // naming a ctype is a link to its page, so the graph is a way in.  The drawing is
    // empty when the records name no ctype or namespace, which says there are no access
    // paths to show.
    tempstr VisOut(algo::strptr loc, algo::cstring &cmd);

    // Lay the access paths of the ctypes the page at LOC is about onto the page.  The
    // drawing is preformatted, so it is poured line for line without wrapping.  A page
    // about no ctype says so, because an empty drawing and an unasked one look alike.
    void RenderVis(algo::strptr loc);

    // Lay the two sections every page of records carries onto the page: the access paths
    // of the ctypes it is about, and the code amc generated for them.  They are laid out
    // once after every body that selects records.  A heading is drawn open or shut,
    // because a reader who cannot see the code has no reason to open it.  A comptest's
    // row brings its transcript, the file the test is checked against, beside the row
    // (when it runs and costs) and the function (what it does).  A page of a whole table
    // ends with the table and then its ctype, because the reader asked what is in the
    // table and reaches for the schema second.  The prose a person wrote about the
    // table opens the first of the two, then the table's ssimfile record, asked plainly because its
    // closure would drag in the namespace, license and nstype.  Both folds start closed,
    // because amc_vis and src_ed are the slow questions on a page of records.
    void RenderSection(algo::strptr loc);

    // Lay the access paths of the ctypes REGX names onto the page.  It is a page of its
    // own, because a reader sometimes wants the drawing alone, such as a whole
    // namespace's paths.
    void RenderAccesspath(algo::strptr regx);

    // -------------------------------------------------------------------
    // cpp/doc/gist.cpp
    //

    // Return true when LOC names the gist of a selection.
    bool GistQ(algo::strptr loc);

    // Point every ctype at its field of reftype Base, the one naming the ctype it
    // projects.  A program's ctype carries the table's ctype as its Base field, whose
    // name its author chose (amc.FBasepool calls it msghdr), so the reftype identifies it.
    void BaseRead();

    // Return the table whose rows the program ctype CTYPE holds a projection of, and NULL when
    // CTYPE projects no table.
    doc::FSsimfile *Basessimfile(algo::strptr ctype);

    // Record, for every table whose rows a program binds to functions, the gstatic that
    // binds them, and on each gstatic the hook fields of its ctype.  amc gives each row
    // one function per hook field, so a table with no hook is a list of constants.  A
    // gstatic names a field whose ctype is the program's projection of the table.  A
    // table compiled into two programs is bound by the one with hooks.
    void GstaticRead();

    // Return the gstatic binding the rows of the table TABLE to functions, and NULL when no
    // program does.
    doc::FGstatic *Tablegstatic(algo::strptr table);

    // Return the gist location of the selection QUERY, and the empty string when QUERY selects
    // rows of no table that a program binds to functions.
    tempstr Gistloc(algo::strptr query);

    // Ask src_ed for the functions the records QUERY selects stand for, and hold each
    // in doc.FDb.gist under its record, replacing an earlier selection, with the command
    // line in doc.FDb.gistcmd.  src_ed reports each function with the acr key that
    // caused it (`amcdb.gen:prep_ctype`), so one question answers for the whole
    // selection.  A row with several hooks has several functions under one key.
    void GistRead(algo::strptr query);

    // Return the gist of the selection QUERY as markdown, and the empty string when QUERY
    // selects rows of no table that a program binds to functions.  The title is the table
    // and what its ctype says it is; the sections follow in the table's row order.
    tempstr GistText(algo::strptr query);

    // Lay the gist at the location LOC onto the page.
    void RenderGist(algo::strptr loc);

    // -------------------------------------------------------------------
    // cpp/doc/hilite.cpp
    //

    // Color the fenced block TEXT, whose fence named the language LANG, into RUN.  A
    // language with no lexer prints uncolored.  `usage` is a program's own help and
    // reaches the shell lexer, because a usage block holds only flags.
    void Highlight(algo::strptr lang, algo::strptr text, doc::FRun &run);

    // -------------------------------------------------------------------
    // cpp/doc/html.cpp -- The same locations, laid out for a browser
    //

    // Return the URL the prefix itself names, which is where a visitor who typed the
    // host and nothing else belongs.
    tempstr UrlRoot();

    // Return the path a request for the URL prefix carries, which the server matches an
    // arriving path against.  A prefix such as http://localhost:8080/doc names a host,
    // and only the path reaches the server, so the host comes off.
    tempstr UrlPath();

    // Return the URL of location LOC under the tab TAB names, which is the empty string
    // for the records themselves.  A tab is the one part of a page's state that a link
    // does not carry, so this joins the tab to the sticky flags the location carries.
    tempstr Tabhref(algo::strptr loc, algo::strptr tab);

    // Return the URL of location LOC: UrlLeaf's path, the flags in force, and the
    // fragment.  The fragment stays last because it names a heading inside the page; the
    // server never sees it and the script puts it into the box.
    tempstr Href(algo::strptr loc);

    // Return the location the URL path PATH names, the prefix already off it.
    // Naming nothing is the documentation index, which the home button leads to.
    tempstr UrlLoc(algo::strptr path);

    // Return true when LOC names a directory of the tree.  A breadcrumb links every
    // component of a path, so each must answer, and a directory answers with what it
    // holds.  The trailing slash is the test and is what a browser sends for a crumb.
    bool DirQ(algo::strptr loc);

    // Append the markdown inline markup of IN to OUT as HTML, resolving every link
    // against the document at BASE.  The markup is read into spans first, so a span's
    // style is the tags around its text and a link is an anchor.  The text is escaped,
    // and an html tag written into the document was dropped when it was read.  A link
    // whose target this tool will not open renders as its text alone.  One anchor covers
    // a link however many spans its text has, and the span's own number marks a new link,
    // so two adjacent links to one target stay two anchors.
    void HtmlInline(algo::cstring &out, algo::strptr in, algo::strptr base);

    // Append the file at PATH to OUT: a markdown document as its blocks, anything else
    // as one colored listing.
    void PutFile(algo::cstring &out, algo::strptr path);

    // Return the tab the page is showing: the schema, the command line, or the records,
    // which is the tab a location carries no parameter for.
    tempstr Curtab();

    // Append the records QUERY selects to OUT.
    void PutQuery(algo::cstring &out, algo::strptr query);

    // Append the functions the records of QUERY are about to OUT.
    void PutFunc(algo::cstring &out, algo::strptr query);

    // Append what amc generated for the ctypes the records of QUERY are about to OUT,
    // one chunk of one generated header each.
    void PutCodeHtml(algo::cstring &out, algo::strptr query);

    // Append the listing of the directory DIR to OUT.  The markdown goes through the
    // document parser, so the listing is the same table on both devices.
    void PutDir(algo::cstring &out, algo::strptr dir);

    // Append the page of keys to OUT.  The keys belong to the terminal reader, but a
    // visitor reading the manual in a browser wants them.  It is the same markdown, so
    // its tables become HTML tables without a second copy.
    void PutHelp(algo::cstring &out);

    // Append the location LOC to OUT as the body of a page.  The dispatch matches the
    // terminal renderer's: a location is a document, a query, a view of a query, a
    // directory or the page of keys.
    // Append the page about the namespace NS to OUT.  The text is markdown and goes
    // through the document parser, so a table in it is a real table and a link in it is
    // followed like any other.
    void PutNs(algo::cstring &out, algo::strptr ns);

    // Append the gist at the location LOC to OUT: the tab strip, then the document.  The
    // text goes through the document parser, so its headings are the pane's entries.
    void PutGist(algo::cstring &out, algo::strptr loc);

    // Append the page about the message location LOC to OUT: the roots of every protocol when
    // LOC names none, and otherwise one message -- its declaration, then what begins with it
    // or where it is received.
    void PutMsg(algo::cstring &out, algo::strptr loc);

    // Append the ctype NAME to OUT: its declaration, the prose written about the table it
    // holds, and where it sits.  The access paths and code sections follow every body
    // that selects records, so they are written elsewhere.
    void PutCtype(algo::cstring &out, algo::strptr name);

    // Append the source of the function LOC names to OUT, under the two tabs such a page
    // carries: the source itself, and the command line that found it.  The listing keeps
    // the file's line numbers, so a link naming L and a number lands as on the file's page.
    void PutFuncsrc(algo::cstring &out, algo::strptr loc);

    // Append the access path drawing of the ctypes REGX names to OUT.  The drawing is
    // placed in columns, so it goes in a pre unreformatted, as acr's answer does.
    void PutAccesspath(algo::cstring &out, algo::strptr regx);

    // Every branch reads a file, a table or a subprocess, so LOC must be a location
    // already allowed.  Content that a visitor typed is reached through HtmlFind, which
    // takes a key, so no request text is dispatched on.  Falling through to the candidate
    // list served `?q=/etc/passwd` twice, once by resolution and once by a file test.
    // The functions the code section named are cleared here, because -bind keeps FDb
    // across requests and the next page would list them too.
    void HtmlBody(algo::cstring &out, algo::strptr loc);

    // Return the page for location LOC.
    tempstr HtmlPage(algo::strptr loc);

    // Return the page for a location LOC this server does not answer for.  A reader
    // following a stale link gets the usual header, search box and buttons, with a body
    // saying this thing is not there, so the next try is a keystroke away.  The location
    // is taken as text and dispatched on by nothing, like the candidate page.
    tempstr HtmlMiss(algo::strptr loc);

    // Return the page offering what the key KEY could have meant.  It takes a key and
    // not a location, because a key is what a visitor typed and every body branch reads
    // something.  The body is the candidate list and its breadcrumb is the key as text.
    tempstr HtmlFind(algo::strptr key);

    // Admit location LOC into the site being written.  Every link on every page reaches
    // this, so the site holds what its pages cite.  An admitted location is left alone,
    // so each page is read once and the walk ends.  A leaf's citations are refused here,
    // the one place that knows which page the link is written on.
    void SiteRef(algo::strptr loc);

    // Put location LOC into the site whether the closure rule would have admitted it or
    // not.  SiteAdmitQ decides what a site reaches, and the caller decides what it starts
    // from: `doc dmmeta.ctype:doc.FSitepage -site:<dir>` asks for that page, and an empty
    // directory would refuse the request.  The rule governs only what a seed leads to.
    void SiteSeed(algo::strptr loc);

    // Return true when a page of the site may link to location LOC.  The site is written
    // as the walk goes, so a page cites locations the walk has not reached.  The test is
    // the predicate and not the set, because a location the site admits will be written
    // before the run ends.  The citing page decides too: a page of records admits
    // nothing, so none of its locations may be a link.  That page comes from a field the
    // writer sets and not from the location being drawn, because a comptest's page draws
    // its driver function's source inside itself, and a leaf would stop being one
    // halfway down.
    bool SiteciteQ(algo::strptr loc);

    // Draw every location named in the file LIST, and print the locations they link.  A
    // site is thousands of pages, each running acr, src_ed or amc_vis, so drawing
    // several at once uses the idle cores.  A child is doc drawing the page the ordinary
    // way, because a page's tools are its own business, and it owes the parent the
    // locations its pages named.  A child gets many locations, so the tables it resolves
    // keys against load once per process.
    void WriteSitelist(algo::strptr dir, algo::strptr list);

    // Write the site rooted at DIR, seeded from SEED, or from every document of the tree
    // when SEED is empty, with the two stylesheets its pages link.  A static host resolves
    // no keys, so a site is a closed set where every link names a file that is here.  The
    // set is found by reading a page and admitting the locations it links until nothing
    // new turns up.  A page is written as it is read, because SiteciteQ decides from the
    // location alone whether a page may link to it.  The walk keeps a list, so a citation
    // chain of any length costs no stack.  A seed of one document tests the walk
    // affordably, since the whole tree is thousands of pages that fork acr.  The page a
    // server answers a missing location with is written as 404.html at the root, so a
    // typed key the site lacks, such as a tool's bare name, lands on this tool's page with
    // the box in front.
    void WriteSite(algo::strptr dir, algo::strptr seed);

    // Write the published documents as two TypeScript modules: the path and title of
    // each at PATH, and its rendered body at PATH with `.ts` replaced by `_body.ts`.
    // The interface asks on every tile whether a document exists, and draws a body only
    // when a reader opens one, so the bodies are a module it loads on demand.  The
    // interface shows the same documents as this tool, and rendering them once here
    // avoids a second parser giving a plainer page without the frame, line numbers and
    // stripes.  The markup carries doc's class names and the interface's stylesheet
    // supplies the color.  dev.readmefile.publish chooses the documents, since schema
    // references and rule files are of no use to an operator.  A body starts after the
    // title heading (CatalogBody).
    void WriteCatalog(algo::strptr path);

    // -------------------------------------------------------------------
    // cpp/doc/msg.cpp
    //

    // Return the roots of every protocol in the tree, as markdown.  A root is a ctype
    // carrying a type field, which tells a reader of the wire which message they hold.
    // Each entry opens its protocol.
    tempstr MsgrootText();

    // Return what the page about the message NAME says beyond its declaration, as
    // markdown.  A header answers what begins with it, the protocol it heads.  A message
    // answers where it is read, every dispatch carrying it.  A ctype that is neither
    // yields the empty string and the page is its declaration alone.
    tempstr MsgText(algo::strptr name);

    // Lay the page about the message location LOC onto the page at the terminal.
    void RenderMsg(algo::strptr loc);

    // -------------------------------------------------------------------
    // cpp/doc/ns.cpp
    //

    // Append a heading reading TEXT, anchored at SLUG, to OUT.  The heading is the name
    // of a section, which the pane lists and a link carries; the row count goes in the
    // corner of the table under it.  The anchor is what a browser scrolls to and the pane
    // hangs entries on, written as abt_md writes one under every heading.  The slug is
    // fixed, so a link survives a count change in the heading.
    void PutSecthead(algo::cstring &out, algo::strptr slug, algo::strptr text);

    // Append TEXT to OUT as the contents of one cell of a markdown table.  A pipe in a
    // comment would end the cell, so pipes are escaped.  An empty cell is written as a
    // space, since a row of only separators reads as a rule.
    void PutTablecell(algo::cstring &out, algo::strptr text);

    // Return the page about the namespace NS, as markdown.  It opens with the
    // namespace's purpose from dmmeta.ns, the link to its rule file, and the three
    // answers that are pages of their own: its records, functions and access paths.  The
    // sections follow, the agent rules last, each absent when the namespace has none of
    // that kind, since a heading over an empty table says only that the generator did not
    // check.
    tempstr NsText(algo::strptr ns);

    // Lay the page about the namespace NS onto the page.
    void RenderNs(algo::strptr ns);

    // Return the namespace whose tables the directory DIR holds the writing about, and the
    // empty string when DIR is not one of those directories.  txt/ssimdb/<ns>/ holds the
    // prose, and the directory's name says the namespace.  Reading the path lets a
    // namespace with no prose have a page.
    tempstr Ssimdbns(algo::strptr dir);

    // Return the page of what the key KEY could have meant, as markdown.  The documents
    // whose path carries the key are one answer and the tables and ctypes whose name
    // carries it are another, and a key may be both: `target` names two tables, and the
    // reader chooses.  The second list is headed Disambiguation, and every entry is a
    // link.
    tempstr MatchText(algo::strptr key);

    // Return the page listing what the directory DIR holds, as markdown.  A document is
    // named by its title, since the path is what the author had to call the file, and a
    // subdirectory by itself.  Under txt/ssimdb it lists tables instead, read from the
    // database, which knows every table whether or not anybody wrote about it.  SKIP is
    // the one child to leave out.  Empty, the listing is the directory's own page and
    // opens with the directory's name.  Named, the listing is appended to that document of
    // the directory, a README, and the document itself is not offered.
    tempstr DirText(algo::strptr dir, algo::strptr skip);

    // Lay the listing of the directory DIR onto the page, leaving out the child SKIP.
    void RenderDir(algo::strptr dir, algo::strptr skip);

    // Return TEXT with INTRO inserted after its title.  A document opens by saying what
    // it is, so what doc generates about it goes under that.  The insertion follows the
    // first heading and the anchor line under it, since the anchor belongs to the heading.
    tempstr Withintro(algo::strptr text, algo::strptr intro);

    // Return true when the page for the document at PATH ends with the listing of its own
    // directory.  A README does.  A README under txt/ssimdb does not, because its
    // directory holds the tables, which already sit under the title.
    bool FootdirQ(algo::strptr path);

    // Return what doc generates about the document at PATH to go under its title, as
    // markdown.  A document under txt/ssimdb gets its namespace's tables, and one under
    // txt/protocol gets its ctypes, computed from the database and not pasted by a
    // generator.  Every other document has nothing above its first paragraph.  The
    // headings are in the pane, because a list in the body would scroll away and repeat it.
    tempstr IntroText(algo::strptr path);

    // Return the link to the internals of the namespace the document at PATH is about, as
    // markdown, and the empty string when the document is about no namespace.  A README
    // under txt/exe, txt/so, txt/lib, txt/protocol or txt/ssimdb sits in a directory named
    // after its namespace.  The link opens the namespace page doc computes, which shows
    // what the tree holds now.  It goes at the foot, under the directory listing and above
    // the see also, because the reader comes for the writing first.
    tempstr InternalsText(algo::strptr path);

    // Return the namespace the document at PATH is about, and the empty string when it is
    // about none.  A namespace's README is txt/<nstype>/<ns>/README.md, and the path says
    // which.  Reading the path lets a namespace with no prose carry the same page.
    tempstr Docns(algo::strptr path);

    // Return the ssimfile whose prose the heading anchored at FRAG opens, or the empty
    // string when FRAG anchors no such heading.  A table's prose is anchored at its own
    // name, the one spelling of a synthesized page a file can carry, because a markdown
    // link has a path and a fragment: `txt/ssimdb/dmmeta/README.md#dmmeta-bitfld`.  The
    // anchor is built from each ssimfile and matched, because the transformation that made
    // it throws characters away.
    tempstr Ssimanchor(algo::strptr frag);

    // Return the prose somebody wrote about the ssimfile SSIMFILE, as markdown, and the
    // empty string when nobody wrote any.  A namespace's tables are written about in one
    // file, txt/ssimdb/<ns>/README.md, and each table's prose sits under a heading naming
    // it.  The prose is everything down to the next heading of the same level or
    // shallower, without the heading and its anchor line, which the page already says.
    tempstr Ssimdoc(algo::strptr ssimfile);

    // Return the ssimfile that holds the records of the ctype NAME, or the empty string
    // when the ctype is not a table.
    tempstr CtypeSsimfile(algo::strptr name);

    // Return what the ssim database says about the ctype NAME beyond its own declaration,
    // as markdown: the tables that build their key from it, the tables that mention it,
    // the command lines that take it as an option, and the named values its fields carry.
    // Each is a walk of a table doc holds, and none shows in the ctype's own rows.
    tempstr CtypeText(algo::strptr name);

    // Return the name of the function the prototype PROTO declares, or nothing when PROTO
    // declares none.  The namespace before the name comes off, since every entry on a
    // file's page shares it.
    tempstr Funcname(algo::strptr proto);

    // Return true when the page at LOC is a markdown document of the tree, whose pane lists
    // the documents of its directory (PutNavdoc).
    bool DocpageQ(algo::strptr loc);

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
    tempstr NavText(algo::strptr loc, bool beside);

    // -------------------------------------------------------------------
    // cpp/doc/parse.cpp
    //

    // Return the language the file at PATH is written in, spelled as a fence spells it,
    // or the empty string when the extension has no lexer.  The empty string is what a
    // bare fence carries, so an unknown language is colored as an unlabeled listing.
    algo::strptr FileLang(algo::strptr path);

    // Parse the markdown TEXT and fill _db.block with its blocks in document order,
    // dropping blocks from a previous document, so the pool describes one document.
    // Every block keeps its inline markup, because the renderer decides how it looks; the
    // web-only anchors and region comments are dropped.  A fenced block is captured
    // whole, so a markdown table shown in a listing is not rendered.  The text need not
    // come from a file: the page of keys is written by this tool and reaches both devices
    // through here.
    void ParseText(algo::strptr text);

    // Return the title of the markdown document at PATH: the title key of its front matter,
    // else the text of its first heading (algo::GetMarkdownTitle), and the empty string when
    // the file is not markdown or has neither.  A listing names documents by their title,
    // since `txt/openacr/build.md` is "Build and Test".  The title is an attribute of the
    // `dev.readmefile` row that `abt_md` puts there, so a listing of sixty files opens none.
    // A row without one is read from the file.
    tempstr Doctitle(algo::strptr path);

    // Fill the blocks with one listing holding TEXT, colored as the language LANG names.
    // A function's source means itself at its column, as a whole file does, so it gets the
    // block a file becomes.
    void ParseListingText(algo::strptr text, algo::strptr lang);

    // Read the file at PATH and fill _db.block with its blocks in document order.
    // Markdown is parsed into blocks; anything else is a listing carried unexamined, because
    // a source file means itself at its column and paragraph filling would destroy it.
    void ParseFile(algo::strptr path);

    // Append TEXT to OUT as markdown that the parser reads back as TEXT, one markdown line
    // per line of TEXT.  A comment is plain text: `1K*scale` is a number and a word, `<ns>`
    // a name, and a line opening with `#` or `|` a line about a flag or a column.  So every
    // character that opens an inline span is escaped, and so is a line's first character
    // when it is not a letter.  The backquote stays inside a line, because authors write it
    // to mean a name.  A line indented four spaces that no prose leads into is a listing
    // and is copied as it stands.
    void PutPlain(algo::cstring &out, algo::strptr text);

    // Read the markdown inline markup of IN into _db.span, one span per run of text that
    // carries one style.  Both devices share this reading: the terminal makes cells of a
    // span and the browser wraps it in tags.  Each call replaces the spans, so a caller
    // walks them before asking for the next string.
    void ReadInline(algo::strptr in);

    // -------------------------------------------------------------------
    // cpp/doc/render.cpp
    //

    // Return the substring of TEXT beginning at byte POS.
    algo::strptr RestFrom(algo::strptr text, int pos);

    // Return the byte offset of the next MARK in IN at or after POS, or the length of IN
    // when there is none, so an unterminated span renders as plain text to the end of the
    // block and swallows no more of the document.
    int FindClose(algo::strptr in, int pos, algo::strptr mark);

    // Record a link on TARGET and return its one-based index, or zero when a reader at a
    // terminal cannot be taken to the target.  An http target is not recorded, because
    // following it would launch a browser from a documentation reader.
    int NewLink(algo::strptr target);

    // Render the markdown inline markup of IN into RUN, every cell carrying ATTR, COLOR and
    // LINK unless the markup changes them.  The terminal's vocabulary applies: bold and
    // emphasis are attributes, a code span is cyan, and a link is underlined text pointing
    // at a record the reader can follow.  A link is one record however many spans its text
    // has, and the span's own number marks a new link, which two adjacent links to the
    // same target would not.
    void RenderInline(algo::strptr in, doc::Attr attr, doc::Color color, int link, doc::FRun &run);

    // Work out where RUN breaks into lines of at most WIDTH cells, recording each line's
    // first cell in RUN's break array.  A newline cell is an author's break and is always
    // taken.  Other breaks go at a blank, and a word longer than the measure, a path or a
    // long option, overhangs so a reader can still copy it.
    void WrapCompute(doc::FRun &run, int width);

    // Lay RUN onto the page wrapped to WIDTH, with MARKER at INDENT on the first line and
    // later lines starting under the marker's text.  With REPEAT the marker is drawn on
    // every line.  A list bullet names the item once and continuation lines hang under
    // its words.  A quotation's bar is an edge, and one that stopped after the first line
    // would leave the rest looking like the prose around it.
    void WrapRun(doc::FRun &run, int indent, algo::strptr marker, int width, bool repeat = false);

    // Put the plain text MARKER onto the page as unstyled cells.
    void PutRunOwn(algo::strptr marker);

    // Return the number of cells the plain text MARKER occupies.
    int MarkerWidth(algo::strptr marker);

    // Lay RUN onto the page at column INDENT, breaking only where the run itself carries a
    // newline.  A code listing is poured and not wrapped, because rewrapping would change
    // what the code means.
    // Return the target of the heading of this page anchored at NAME, and the empty string
    // when no heading of it is.  It answers about the page being drawn and not the tree, so
    // a page documenting its flags under flag anchors links its usage block to them, and
    // says nothing about a word that merely looks like a flag.
    tempstr Headanchor(algo::strptr name);
    void PourRun(doc::FRun &run, int indent);

    // Return the byte offset of the first cell of the table row LINE, past the pipe
    // that opens it when the author wrote one.
    int RowBegin(algo::strptr line);

    // Return the byte offset just past the last cell of the table row LINE, before the
    // pipe that closes it when the author wrote one.
    int RowEnd(algo::strptr line);

    // Return true when byte offset I of the table row LINE ends a cell: the row's end,
    // or a pipe that no backslash escapes.
    bool CellEndQ(algo::strptr line, int i);

    // Return the text of the table cell CELL as the reader sees it: trimmed, and each
    // escaped pipe a plain pipe.  GFM unescapes a pipe in a cell before any inline
    // parsing, so the rule holds inside a code span too.
    tempstr CellText(algo::strptr cell);

    // Return true when every cell of the pipe table row LINE is a separator, which
    // marks the row above as the header.  The row is dropped after that.
    bool SepRowQ(algo::strptr line);

    // Lay the pipe table TEXT onto the page, indented by INDENT and fitted to the
    // measure.  The header separator row is dropped.
    void RenderTable(algo::strptr text, int indent);

    // Lay every parsed block onto the page, indented as a man page is: headings at the
    // margin or inset two, body inset three, listings one step further.  Ordered items
    // number from a running count, since the typed digits go stale on edits.
    void RenderDoc();

    // Record the anchor SLUG at the row about to be laid out, so a link naming it can be
    // followed here.  A document's headings and a generated section's pane entries both
    // arrive here.
    void PutAnchor(algo::strptr slug);

    // Return the row the anchor NAME was laid out on, or -1 when the page carries no
    // such anchor.  An `L` and a number names a line of a listing, as `listbase` says.  A
    // partial match is not a number, so the anchor `2-the-thing` stays a heading.
    int AnchorRow(algo::strptr name);

    // Lay the page of what the key KEY could have meant onto the page, and record the key
    // as the location the reader is on.  The reader picks a candidate with Enter.
    void RenderMatch(algo::strptr key);

    // Lay the location LOC onto the page, and record it as the one the reader is on.
    // dev.docpage rows bind a word before the colon to the function that draws it.  The
    // links are located after the layout, because wrapping moves text.  LOC may point
    // into doc.FDb.page, when the reader draws the page it shows, so the function copies
    // it first: a cstring assigned from a view of itself aborts with algo.tary_alias.
    void RenderPage(algo::strptr loc);

    // -------------------------------------------------------------------
    // cpp/doc/serve.cpp -- Answering one location per request
    //

    // Bind the address -bind names and answer requests there until the process is
    // killed.  The listening address is printed before the first request, so a caller
    // knows the server is up.
    void Serve();
}
