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
// Header: include/abt_md.h
//

#include "include/gen/abt_md_gen.h"
#include "include/gen/abt_md_gen.inl.h"

namespace abt_md { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/abt_md/apimethod.cpp
    //

    // URL path APIMETHOD is served at: key `v1.txn.cursor.GET` gives `/api/v1/txn/cursor`
    // (version first, method dropped).
    tempstr EndpointPath(abt_md::FApimethod &apimethod);

    // Fill SECTION with the index of every endpoint x2gw serves: URL, method, command and
    // answer ctype.  Comes back empty in a tree with no apimethod row.
    //     (user-implemented function, prototype is in amc-generated header)
    // void mdsection_ApiMethods(abt_md::FFileSection &section); // dev.mdsection:ApiMethods

    // -------------------------------------------------------------------
    // cpp/abt_md/cmdpage.cpp
    //

    // Describe the options CTYPE declares in a three-column table (no reftype, no base row);
    // a field matched as a pattern says so in its comment.
    void DescribeCmdCtype(abt_md::FCtype *ctype, cstring &out);

    // Fill SECTION with how the command is reached over HTTP: one description of the query
    // parameters, then URL, curl line and answer ctype per endpoint.  A command with no endpoint
    // gets a sentence saying so, because abt_md deletes an empty section for good.
    //     (user-implemented function, prototype is in amc-generated header)
    // void mdsection_Endpoint(abt_md::FFileSection &section); // dev.mdsection:Endpoint

    // Fill SECTION with the index of the commands of the README's command namespace (x2cmd
    // or lltcmd), each name linked to its page.
    // void mdsection_Commands(abt_md::FFileSection &section); // dev.mdsection:Commands

    // Fill SECTION with the output of the last comptest run of this command (x2db.cmdsample).
    // A command with no sample says so, as mdsection_Endpoint does.
    // void mdsection_Sample(abt_md::FFileSection &section); // dev.mdsection:Sample

    // Link protocol page ROW to the command its directory and file name name, and give the
    // page the command's title and help text.  amc calls this as each page loads, after the
    // command tables.  An x2cmd page documents an x2db.cmd row, and publishes exactly when the
    // SDK carries the command (x2db.cmd sdk), so the catalog x2ui embeds holds the pages of the
    // SDK's commands and no other.  An lltcmd page documents an lltdb.uiverb row and keeps its
    // own publish.
    // void zd_cmdpage_OnXref(abt_md::FReadmefile &row); // dmmeta.ffunc:abt_md.FDb.zd_cmdpage.OnXref

    // -------------------------------------------------------------------
    // cpp/abt_md/file_section.cpp -- Read and rewrite a file's marked sections
    //

    // Check that the section has no nested code blocks (~~~) inside preformatted blocks
    // (```), no unbalanced blocks, and no header of higher significance than its title
    // line (a ## inside a ### section).
    void CheckSection(abt_md::FFileSection &file_section);
    void RemoveHttpComments(abt_md::FFileSection &file_section);

    // Scan the section and save human-entered text into the hash ind_human_text.
    // dev.mdsection.genlist says where human text begins: a line that matches the
    // genlist header string starts a new text, keyed by Pathcomp(line,<key pathcomp>).
    void SaveHumanText(abt_md::FFileSection &file_section);

    // Scan the section and restore the human text saved earlier, so abt_md can
    // regenerate section headings and keep the hand-written annotations.
    // The text follows its heading's key: a key new to the list gets a bare heading.
    // ORIG is the section's body before the generator ran.  A heading of ORIG whose key the
    // generator no longer gives is a section without a row: one that holds prose is reported as
    // abt_md.genlist_orphan, and the error keeps the run from saving the document, so the prose
    // stays until a person moves or deletes it; a bare one is dropped.  Under -check, which
    // writes nothing, a bare one is reported too, and so is a generated heading that ORIG lacks
    // (abt_md.genlist_missing), a row without a section.
    void RestoreHumanText(abt_md::FFileSection &file_section, algo::strptr orig);

    // Insert an anchor in FILE_SECTION for each section and subsection (stripped when
    // the section loads for updating), and delete double blank lines outside code
    // blocks.  A body with no line but anchors is left empty, so it is not printed.
    void RewriteAnchors(abt_md::FFileSection &file_section);

    // Scan for links and anchors in section SECTION
    void ScanLinksAnchors();

    // Run the commands marked "inline-command: ..." in backtick blocks, and substitute
    // their output into the section text.
    void EvalInlineCommand(abt_md::FFileSection &file_section);

    // Queue every command line of the current readme (bash or unlabeled fences, inline spans)
    // for Main_RunBatchCheck.  Labeled fences of other languages are skipped.
    void CheckCommandLines();

    // Run the generator of FILE_SECTION's mdsection, which may generate content or replace section
    // fields; when the section has a genlist, the prose under each heading survives by its key
    // (SaveHumanText, RestoreHumanText).
    void GenerateSection(abt_md::FFileSection &file_section);

    // Under -check, which runs no generator to write, run the generator of FILE_SECTION in
    // memory when its mdsection has a genlist and reaches the document, so RestoreHumanText
    // reports each row without a heading and each heading without a row; the section's title
    // and body stay as loaded.
    void CheckGenlist(abt_md::FFileSection &file_section);

    // Update and evaluate one section:
    // 1. Run the generator when the mdsection's regx matches; SaveHumanText keeps human text.
    // 2. Evaluate the inline commands, in a sandbox when specified.
    // 3. Rescan, generate anchors and save links into the global tables.
    // 4. Check that the body has balanced backticks.
    void UpdateSection(abt_md::FFileSection &file_section);
    bool TitleQ(abt_md::FFileSection &section);

    // Load READMEFILE into FILE_SECTION records; only #, ## and ### lines outside fences start a
    // section, and the lines before the first one, such as a skill's front matter, go to
    // READMEFILE.preamble as written.  Return false on a git conflict marker defect, so the
    // caller does not rewrite.
    bool LoadSections(abt_md::FReadmefile &readmefile);

    // Print a single section to string
    void PrintSection(abt_md::FFileSection &file_section, cstring &out);

    // Print the current readme's preamble, then all sections to OUT, deleting empty ones
    // except the title and generated sections.  Pipe tables come out aligned (AlignTables).
    void PrintSections(cstring &out);

    // -------------------------------------------------------------------
    // cpp/abt_md/main.cpp -- Markdown linter and regenerator - main file
    //

    // True if README file READMEFILE auto-generates section MDSECTION.
    bool GenSectionQ(abt_md::FMdsection &mdsection, abt_md::FReadmefile &readmefile);

    // Extract the words of LINE up to the first dash, as other markdown processors do
    // for anchors, but keep '.'.  LineKey("#### Some Text - blah") -> "some-text".
    tempstr LineKey(algo::strptr line);

    // Translate STR into a markdown anchor: lowercase, skip ':', replace each
    // non-identifier character with '-', and collapse runs of '-' to one.  "A & B" and
    // "A: B" both anchor as "a-b"; "-link" stays "-link".
    tempstr MdAnchor(algo::strptr str);

    // Print anchor to OUT and add it to a global table
    void AddAnchor(algo::strptr name, cstring &out);
    tempstr Backticks(algo::strptr text);
    tempstr Preformatted(algo::strptr text, algo::strptr lang);
    tempstr CodeBlock(algo::strptr text);

    // Return a markdown link to URL with optional ANCHOR, displaying NAME.
    tempstr Link(algo::strptr name, algo::strptr url, algo::strptr anchor = "");

    // Link to a file in the repo; URL is a pathname relative to the root.
    tempstr LinkToFileAbs(algo::strptr name, algo::strptr url, algo::strptr anchor = "");

    // Link to the section that documents SSIMFILE, with NAME as the text; without one, link to
    // the namespace page unanchored.  ANCHOR is unused.
    tempstr LinkToSsimfile(algo::strptr name, algo::strptr ssimfile, algo::strptr anchor = "");

    // Mark every ssimfile that a namespace README has a section about; run once before any
    // document generates, because a document may link across namespaces.
    void Main_ScanSsimdoc();

    // Link to documentation for given namespace (could be lib,protocol,exe,ssimdb)
    tempstr LinkToNs(strptr ns, algo::strptr anchor = "");

    // Link to the page documenting REFTYPE, under txt/exe/amc/reftype.  The link goes
    // to the page, and skips the index txt/exe/amc/reftype.md, because a reader who
    // arrives from a field's reftype column already knows which reftype they want.
    tempstr LinkToReftype(algo::strptr reftype);

    // Link to whatever documents CTYPE (its ssimdb page, or its own file); otherwise write
    // the name as a code span, which doc turns into a link.
    tempstr LinkToCtype(abt_md::FCtype &ctype);

    // Compute base type, or return CTYPE if none
    abt_md::FCtype *GetBaseType(abt_md::FCtype &ctype);

    // Create an HTML comment
    tempstr MdComment(algo::strptr str);
    int Sortkey(abt_md::FMdsection &mdsection, int i);

    // Determine header depth level of current line by counting leading #'s
    int GetHeaderLevel(strptr line);

    // Update the loaded readme: generate missing sections, evaluate commands in the sandbox,
    // record the title on its dev.readmefile row, save to disk.
    void UpdateReadme();

    // Enforce the structure of files under txt: txt/{nstype}/xyz.md needs namespace xyz;
    // txt/script/xyz.md needs bin/xyz.  Skip README.md indexes.
    void Main_XrefNs();
    void CheckLinks();
    void ProcessReadme(abt_md::FReadmefile& readmefile);

    // Flush queued FCheckReq rows through `acr_compl -check_batch` in one fork; report each
    // failure as `<gitfile>:<lineno>: <err>` and set the exit code.
    // Then write the recorded titles back through acr, with the run's -in; a dry run, a check
    // or a single-file -in records nothing.
    void Main_SaveReadmetitle();

    // Mark each readme that a package this tree installs ships (FReadmefile.installed), so a
    // pass leaves it as the package shipped it: its generated sections print rows of the tree
    // the package comes from, which this tree lacks.  The files come from apm -installed -t
    // -showfile, and apm runs only when a dev.pkgupstream row says install:Y.
    void Main_MarkInstalled();
    void Main_RunBatchCheck();

    // Fail for each dev.mdsection whose non-empty path matches no readmefile, because it
    // claims to generate a section it never reaches.  Needs a directory -in, the whole tree.
    void Main_CheckMdsection();

    // The ssim tuple `<ssimfile>  <attr>:<pkey>` that selects KEY, with attr the ctype's first
    // field; empty when KEY names no known ssimfile or pkey.
    tempstr AcrKeyTuple(algo::strptr key);

    // Resolve the queued FCheckKey rows with one `acr -sel` fork and report each key without a
    // record.  Read the reply, because acr exits 0 for a missing key.
    void Main_RunKeyCheck();

    // Select readme files by regex or namespace, process each (generate sections,
    // evaluate inline commands, save), then check links and flush the batched acr_compl
    // validations.  Failed readme writes fail the run.
    // A run without -tut still processes every tutorial and leaves only its output blocks,
    // because the link check reads the anchors of every readme at once.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:abt_md

    // -------------------------------------------------------------------
    // cpp/abt_md/mdsection.cpp -- Markdown section handlers - toc, inline command, links
    //
    void DescribeCtype(abt_md::FCtype *ctype, cstring &out);
    //     (user-implemented function, prototype is in amc-generated header)
    // void mdsection_Options(abt_md::FFileSection &section); // dev.mdsection:Options

    // Update the document's title: a title set by the page's subject wins, then the ns or
    // scriptfile comment; otherwise it stays.
    // void mdsection_Title(abt_md::FFileSection &section); // dev.mdsection:Title

    // Return the help text amc generated for NAME in C++ namespace QUALIFIER, or empty.  The
    // first ask reads cpp/gen/<QUALIFIER>_gen.cpp, then cpp/gen/<QUALIFIER>_gen_2.cpp and on
    // while dev.gitfile lists the next one: amc splits a namespace with dmmeta.nscpp.ncpp above 1
    // into files numbered from 2 without a gap.
    algo::strptr GetHelp(algo::strptr qualifier, algo::strptr name);

    // Update the syntax section from the subject's help text in cpp/gen/command_gen*.cpp, or the
    // text the subject set; the generated files, not the binary, are the source.
    //     (user-implemented function, prototype is in amc-generated header)
    // void mdsection_Syntax(abt_md::FFileSection &section); // dev.mdsection:Syntax

    // A Description is prose somebody wrote, and nothing here generates one.
    // void mdsection_Description(abt_md::FFileSection &); // dev.mdsection:Description
    // void mdsection_Content(abt_md::FFileSection &); // dev.mdsection:Content
    // void mdsection_Limitations(abt_md::FFileSection &); // dev.mdsection:Limitations
    // void mdsection_Example(abt_md::FFileSection &); // dev.mdsection:Example

    // Caveats are written by hand; the row exists so they sort after the examples.
    // void mdsection_Caveats(abt_md::FFileSection &); // dev.mdsection:Caveats

    // Update copyright section
    // void mdsection_Copyright(abt_md::FFileSection &); // dev.mdsection:Copyright

    // -------------------------------------------------------------------
    // cpp/abt_md/table.cpp
    //

    // Return TEXT with every pipe table aligned (PrintTable).  A table is a run of rows at one
    // indent whose second row is a delimiter row; fenced blocks stay as they are.
    tempstr AlignTables(algo::strptr text);

    // Check every readme marked narrow for tables wider than 120 characters (CheckTableWidth),
    // as rule 29 of the writing style asks.
    void Main_CheckTableWidth();
}
