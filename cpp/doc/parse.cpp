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
// Source: cpp/doc/parse.cpp
//
// Read markdown at both levels and hand the result to the device that asked.  A
// document is a sequence of blocks (heading, paragraph, fenced listing, table), each
// recognized from the first character or two of a line.  A block's text is carried
// through untouched, and the second half of this file reads the inline markup into
// spans of bold, emphasis, code and links.  Both levels are syntax, and the devices
// differ in what they make of a block and a span.  A file that is not markdown is one
// listing block.

#include "include/algo.h"
#include "include/doc.h"

// Return the number of leading spaces of LINE, counting a tab as four.
static int Indent(algo::strptr line) {
    int ret = 0;
    int i = 0;
    bool done = false;
    while (i < ch_N(line) && !done) {
        if (line.elems[i] == ' ') {
            ret += 1;
        } else if (line.elems[i] == '\t') {
            ret += 4;
        } else {
            done = true;
        }
        i += (done ? 0 : 1);
    }
    return ret;
}

// Return the heading level of LINE, or zero when LINE is not a heading.
// A heading is one to six hashes followed by a space, which is the only form
// the documents under txt/ use.
static int HeadingLevel(algo::strptr line) {
    int ret = 0;
    int i = 0;
    while (i < ch_N(line) && line.elems[i] == '#') {
        i++;
    }
    if (i >= 1 && i <= 6 && i < ch_N(line) && line.elems[i] == ' ') {
        ret = i;
    }
    return ret;
}

// Return the length of the fence marker opening or closing LINE, or zero when
// LINE is not a fence.  Both spellings abt_md recognizes count: three
// backticks for a listing, three tildes for a preformatted block.
static int FenceLen(algo::strptr line) {
    int ret = 0;
    algo::strptr trim = algo::TrimmedLeft(line);
    char ch = ch_N(trim) ? trim.elems[0] : ' ';
    if (ch == '`' || ch == '~') {
        int i = 0;
        while (i < ch_N(trim) && trim.elems[i] == ch) {
            i++;
        }
        if (i >= 3) {
            ret = i;
        }
    }
    return ret;
}

// Return true when LINE is a horizontal rule: three or more dashes, asterisks
// or underscores, alone on the line.
static bool RuleQ(algo::strptr line) {
    algo::strptr trim = algo::Trimmed(line);
    char ch = ch_N(trim) ? trim.elems[0] : ' ';
    bool ret = false;
    if (ch_N(trim) >= 3 && (ch == '-' || ch == '*' || ch == '_')) {
        int i = 0;
        while (i < ch_N(trim) && trim.elems[i] == ch) {
            i++;
        }
        ret = i == ch_N(trim);
    }
    return ret;
}

// Return true when LINE is a row of a pipe table.
static bool TableLineQ(algo::strptr line) {
    algo::strptr trim = algo::TrimmedLeft(line);
    return ch_N(trim) > 0 && trim.elems[0] == '|';
}

// Return true when LINE carries nothing a reader needs: an anchor abt_md planted
// for the web rendering, an html comment marking a generated region, or a Markdoc
// tag alone on its line, `{% callout %}` or `{% /callout %}`.  A tag tells the site
// what to draw around its content, and the content between the two lines is markdown.
static bool NoiseQ(algo::strptr line) {
    algo::strptr trim = algo::Trimmed(line);
    bool anchor = StartsWithQ(trim, "<a ") && EndsWithQ(trim, "</a>");
    bool comment = StartsWithQ(trim, "<!--");
    bool tag = StartsWithQ(trim, "{%") && EndsWithQ(trim, "%}");
    return anchor || comment || tag;
}

// Return the anchor LINE plants, without its leading hash, or the empty string
// when LINE plants none.  abt_md writes one under every heading it generates, as
// `<a href="#reading-a-document"></a>`, and its name is the exact target the table
// of contents links to.  Reading it avoids a second copy of abt_md's slug rule.
static algo::strptr AnchorName(algo::strptr line) {
    algo::strptr trim = algo::Trimmed(line);
    int open = doc::FindClose(trim, 0, "\"#");
    int close = open + 2 < ch_N(trim) ? doc::FindClose(trim, open + 2, "\"") : 0;
    algo::strptr ret;
    if (NoiseQ(line) && open + 2 <= close && close < ch_N(trim)) {
        ret = algo::strptr(trim.elems + open + 2, close - open - 2);
    }
    return ret;
}

// Return the byte offset just past the bullet marker of LINE, or zero when
// LINE does not begin a bullet item.
static int BulletLen(algo::strptr line) {
    int ret = 0;
    int i = Indent(line);
    char ch = i < ch_N(line) ? line.elems[i] : ' ';
    bool marker = ch == '-' || ch == '*' || ch == '+';
    if (marker && i + 1 < ch_N(line) && line.elems[i + 1] == ' ') {
        ret = i + 2;
    }
    return ret;
}

// Return the byte offset just past the number marker of LINE, or zero when
// LINE does not begin a numbered item.
static int NumberLen(algo::strptr line) {
    int ret = 0;
    int i = Indent(line);
    int digit = i;
    while (digit < ch_N(line) && algo_lib::DigitCharQ(line.elems[digit])) {
        digit++;
    }
    bool dot = digit > i && digit < ch_N(line) && (line.elems[digit] == '.' || line.elems[digit] == ')');
    if (dot && digit + 1 < ch_N(line) && line.elems[digit + 1] == ' ') {
        ret = digit + 2;
    }
    return ret;
}

// Start a new block of kind BLOCKTYPE at the end of the document.
static doc::FBlock &NewBlock(doc_BlocktypeEnum blocktype) {
    doc::FBlock &block = doc::block_Alloc();
    block.blocktype = blocktype;
    return block;
}

// Return the language the file at PATH is written in, spelled as a fence spells it,
// or the empty string when the extension has no lexer.  The empty string is what a
// bare fence carries, so an unknown language is colored as an unlabeled listing.
algo::strptr doc::FileLang(algo::strptr path) {
    algo::strptr ext = Pathcomp(path, ".RR");
    algo::strptr ret = "";
    if (ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "c" || ext == "h" || ext == "hpp" || ext == "inl") {
        ret = "c++";
    } else if (ext == "sh" || ext == "bash") {
        ret = "bash";
    }
    return ret;
}



// Read the file at PATH into a single listing block, colored as the language its
// extension names.  A reader following a citation to a source asks to read that
// file, whose lines are preformatted.  The markdown parser would fill paragraphs,
// emphasize underscores in names, and take an angle-bracketed include for a tag.  A
// listing survives that: the renderer pours it line for line.
static void ParseListing(algo::strptr path) {
    doc::FBlock &block = NewBlock(doc_Blocktype_code);
    block.lang = doc::FileLang(path);
    block.text << algo::FileToString(path, algo::FileFlags());
}

// Return the svg that LINE draws when the line is a markdown image of an svg and
// nothing else, `![caption](path.svg)`, and write its caption to CAPTION.  The empty
// string says the line is something else, such as two images.  Only an svg qualifies,
// because a page can carry one inline and color it from its tokens, so one drawing
// follows the light and dark themes.
static tempstr FigureSrc(algo::strptr line, algo::cstring &caption) {
    algo::strptr text = algo::Trimmed(line);
    int mid = algo::FindStr(text, "](");
    tempstr ret;
    bool one = mid > 1 && algo::FindStr(algo::RestFrom(text, mid + 2), "](") < 0;
    if (StartsWithQ(text, "![") && one && EndsWithQ(text, ".svg)")) {
        caption = algo::strptr(text.elems + 2, mid - 2);
        ret << algo::strptr(text.elems + mid + 2, ch_N(text) - mid - 3);
    }
    return ret;
}

// Read one line of a markdown document into the blocks.  The parser's memory is three
// values on FDb: whether the last block may be continued, which heading an anchor line
// belongs to, and the open fence.  They live there so one walk reads a file and a
// document this tool built.  The heading is named by index and the continued block is
// the last one added, so no pointer goes stale across lines.  Every block keeps its
// inline markup, because the renderer decides how it looks; the web-only anchors and
// region comments are dropped.  A fenced block is captured whole, so a markdown table
// shown in a listing is not rendered.  An `inline-command:` line in a fence is an
// abt_md instruction, so the block keeps it as its command for the box header.
static void ParseLine(algo::strptr line) {
    doc::FBlock *cur = doc::_db.parsecont ? doc::block_Last() : NULL;
    doc::FBlock *head = doc::block_Find(doc::_db.parsehead);
    int fence = doc::_db.parsefence;
    {
        int fencelen = FenceLen(line);
        int level = HeadingLevel(line);
        int bullet = BulletLen(line);
        int number = NumberLen(line);
        bool blank = ch_N(algo::Trimmed(line)) == 0;
        algo::cstring caption;
        tempstr figure(FigureSrc(line, caption));
        bool para = cur && (cur->blocktype == doc_Blocktype_para
                            || cur->blocktype == doc_Blocktype_bullet
                            || cur->blocktype == doc_Blocktype_number
                            || cur->blocktype == doc_Blocktype_quote);
        doc::FBlock *cont = para ? cur : NULL;
        bool incmd = fence > 0 && cur && StartsWithQ(algo::TrimmedLeft(line), "inline-command:");
        if (incmd) {
            cur->cmd << algo::Trimmed(doc::RestFrom(algo::TrimmedLeft(line), 15));
        } else if (fence > 0) {
            bool close = fencelen >= fence;
            fence = close ? 0 : fence;
            if (close) {
                cur = NULL;
            } else if (cur) {
                cur->text << line << eol;
            }
        } else if (fencelen > 0) {
            fence = fencelen;
            cur = &NewBlock(doc_Blocktype_code);
            cur->lang = algo::Trimmed(doc::RestFrom(algo::TrimmedLeft(line), fencelen));
        } else if (NoiseQ(line)) {
            // An anchor or a generated-region marker, which a reader does not see.  The anchor names
            // the table-of-contents target, so it belongs to the block just built.
            if (ch_N(AnchorName(line)) > 0 && head) {
                head->anchor = AnchorName(line);
            }
        } else if (blank) {
            cur = NULL;
        } else if (Indent(line) >= 4 && !cont && bullet == 0 && number == 0) {
            // Four-space-indented lines are a listing, as in markdown and the tutorials' transcripts.
            // A block opens only where no paragraph continues, and a bullet is asked first.
            if (!cur || cur->blocktype != doc_Blocktype_code) {
                cur = &NewBlock(doc_Blocktype_code);
            }
            cur->text << doc::RestFrom(line, 4) << eol;
        } else if (level > 0) {
            doc::FBlock &block = NewBlock(doc_Blocktype_heading);
            block.level = level;
            block.text << algo::Trimmed(doc::RestFrom(line, level + 1));
            doc::_db.parsehead = i32(doc::block_N()) - 1;
            cur = NULL;
        } else if (ch_N(figure) > 0 && !cont) {
            // A figure is a paragraph of its own, so an image inside a sentence's paragraph stays
            // that sentence's words.
            doc::FBlock &block = NewBlock(doc_Blocktype_figure);
            block.text << caption;
            block.src << figure;
            cur = NULL;
        } else if (RuleQ(line)) {
            NewBlock(doc_Blocktype_rule);
            cur = NULL;
        } else if (TableLineQ(line)) {
            if (!cur || cur->blocktype != doc_Blocktype_table) {
                cur = &NewBlock(doc_Blocktype_table);
            }
            cur->text << algo::Trimmed(line) << eol;
        } else if (StartsWithQ(algo::TrimmedLeft(line), ">")) {
            if (!cur || cur->blocktype != doc_Blocktype_quote) {
                cur = &NewBlock(doc_Blocktype_quote);
            }
            cur->text << algo::Trimmed(doc::RestFrom(algo::TrimmedLeft(line), 1)) << " ";
        } else if (bullet > 0) {
            cur = &NewBlock(doc_Blocktype_bullet);
            cur->level = Indent(line) / 2;
            cur->text << doc::RestFrom(line, bullet) << " ";
        } else if (number > 0) {
            cur = &NewBlock(doc_Blocktype_number);
            cur->level = Indent(line) / 2;
            cur->text << doc::RestFrom(line, number) << " ";
        } else if (cont) {
            cont->text << algo::Trimmed(line) << " ";
        } else {
            cur = &NewBlock(doc_Blocktype_para);
            cur->text << algo::Trimmed(line) << " ";
        }
    }
    vrfy(!cur || cur == doc::block_Last(),
         "doc.parsecont  comment:'a block being continued is always the last one added'");
    doc::_db.parsecont = cur != NULL;
    doc::_db.parsefence = fence;
}

// Append VALUE to OUT as the text of a table cell, its pipes escaped.
static void PutFrontCell(algo::cstring &out, algo::strptr value) {
    for (int i = 0; i < ch_N(value); i++) {
        out << (value.elems[i] == '|' ? "\\" : "") << value.elems[i];
    }
}

// Return the markdown the front matter FRONT stands for, the lines from the opening
// dashes to the closing ones (algo::GetFrontMatterEnd), or the empty string for empty
// FRONT.  The title becomes the page's heading, since a Markdoc page carries its title
// only there, and every other key becomes a row of a table of fields.  An indented or
// dashed line continues the value above it, which is how YAML writes a list.
static tempstr FrontMatterMarkdown(algo::strptr front) {
    tempstr title;
    tempstr rows;
    ind_beg(algo::Line_curs, line, front) {
        algo::strptr trim = algo::Trimmed(line);
        algo::strptr name;
        algo::strptr value;
        bool key = algo::ReadFrontMatterFieldMaybe(line, name, value);
        if (trim == "---") {
            // The opening and closing lines draw nothing.
        } else if (key && name == "title") {
            title << value;
        } else if (key) {
            rows << (ch_N(rows) > 0 ? " |\n" : "") << "| " << name << " | ";
            PutFrontCell(rows, value);
        } else if (ch_N(trim) > 0 && ch_N(rows) > 0) {
            rows << " ";
            PutFrontCell(rows, trim);
        }
    }ind_end;
    tempstr ret;
    if (ch_N(title) > 0) {
        ret << "# " << title << "\n\n";
    }
    if (ch_N(rows) > 0) {
        ret << "| Field | Value |\n|---|---|\n" << rows << " |\n\n";
    }
    return ret;
}

// Parse the markdown TEXT and fill _db.block with its blocks in document order,
// dropping blocks from a previous document, so the pool describes one document.
// Every block keeps its inline markup, because the renderer decides how it looks; the
// web-only anchors and region comments are dropped.  A fenced block is captured
// whole, so a markdown table shown in a listing is not rendered.  The text need not
// come from a file: the page of keys is written by this tool and reaches both devices
// through here.
void doc::ParseText(algo::strptr text) {
    doc::block_RemoveAll();
    doc::_db.parsecont = false;
    doc::_db.parsehead = -1;
    doc::_db.parsefence = 0;
    int body = algo::GetFrontMatterEnd(text);
    tempstr markdown(FrontMatterMarkdown(algo::ch_FirstN(text, body)));
    markdown << doc::RestFrom(text, body);
    ind_beg(algo::Line_curs, line, markdown) {
        ParseLine(line);
    }ind_end;
}

// Return true when PATH names a markdown document, the one kind of file whose
// lines mean something other than themselves: `.md`, or `.mdoc`, a Markdoc page,
// which is markdown with front matter and tags.
static bool MarkdownQ(algo::strptr path) {
    algo::strptr ext = Pathcomp(path, ".RR");
    return ext == "md" || ext == "mdoc";
}

// Return the title of the markdown document at PATH: the title key of its front matter,
// else the text of its first heading (algo::GetMarkdownTitle), and the empty string when
// the file is not markdown or has neither.  A listing names documents by their title,
// since `txt/openacr/build.md` is "Build and Test".  The title is an attribute of the
// `dev.readmefile` row that `abt_md` puts there, so a listing of sixty files opens none.
// A row without one is read from the file.
tempstr doc::Doctitle(algo::strptr path) {
    doc::FReadmefile *readmefile = doc::ind_readmefile_Find(path);
    tempstr ret;
    if (readmefile) {
        ret << readmefile->comment;
    }
    if (ch_N(ret) == 0 && MarkdownQ(path) && algo::FileQ(path)) {
        ret << algo::GetMarkdownTitle(algo::FileToString(path));
    }
    return ret;
}

// Fill the blocks with one listing holding TEXT, colored as the language LANG names.
// A function's source means itself at its column, as a whole file does, so it gets the
// block a file becomes.
void doc::ParseListingText(algo::strptr text, algo::strptr lang) {
    doc::block_RemoveAll();
    doc::FBlock &block = NewBlock(doc_Blocktype_code);
    block.lang = lang;
    block.text << text;
}

// Read the file at PATH and fill _db.block with its blocks in document order.
// Markdown is parsed into blocks; anything else is a listing carried unexamined, because
// a source file means itself at its column and paragraph filling would destroy it.
void doc::ParseFile(algo::strptr path) {
    if (MarkdownQ(path)) {
        doc::ParseText(algo::FileToString(path, algo::FileFlags()));
    } else {
        doc::block_RemoveAll();
        ParseListing(path);
    }
}

// Return true when the character before IN[POS] cannot be part of an identifier.
// An underscore opens emphasis only at a word boundary, which keeps names such as
// acr_ed and src_ed readable.
static bool WordEdgeQ(algo::strptr in, int pos) {
    char prev = pos > 0 ? in.elems[pos - 1] : ' ';
    return !(algo_lib::AlphaCharQ(prev) || algo_lib::DigitCharQ(prev) || prev == '_');
}

// Return the text the html entity starting at IN[POS] stands for, and set END to the
// byte offset just past it, or to POS when it is no entity this knows.  Generated
// tables of contents arrive full of &nbsp;, &bull; and numeric references such as
// &#128196;, which would read as ampersand-soup.
static tempstr EntityText(algo::strptr in, int pos, int &end) {
    int stop = pos + 1;
    while (stop < ch_N(in) && stop < pos + 12 && in.elems[stop] != ';') {
        stop++;
    }
    tempstr ret;
    end = pos;
    if (stop < ch_N(in) && in.elems[stop] == ';') {
        algo::strptr name(in.elems + pos + 1, stop - pos - 1);
        u32 code = 0;
        bool numeric = ch_N(name) > 1 && name.elems[0] == '#';
        bool decoded = numeric && u32_ReadStrptrMaybe(code, algo::strptr(name.elems + 1, ch_N(name) - 1));
        if (name == "nbsp") {
            ret << " ";
        } else if (name == "amp") {
            ret << "&";
        } else if (name == "lt") {
            ret << "<";
        } else if (name == "gt") {
            ret << ">";
        } else if (name == "quot") {
            ret << "\"";
        } else if (name == "bull") {
            ret << "\u2022";
        } else if (name == "mdash") {
            ret << "\u2014";
        } else if (decoded && code > 0 && code < 0x110000) {
            doc::PrintUtf8(code, ret);
        }
        end = ch_N(ret) > 0 ? stop + 1 : pos;
    }
    return ret;
}

// Skip the html tag that starts at IN[POS] and return the byte offset just past it, or
// POS when what follows is not a tag.  Every tag these documents carry is decoration
// for the web rendering, so dropping them loses nothing.
static int TagEnd(algo::strptr in, int pos) {
    int end = pos + 1;
    while (end < ch_N(in) && in.elems[end] != '>' && in.elems[end] != '\n') {
        end++;
    }
    bool tagged = end < ch_N(in) && in.elems[end] == '>';
    return tagged ? end + 1 : pos;
}

// Return true when CH can open a markdown inline span.  Everything else is literal
// text and is copied a run at a time, which keeps a multi-byte character together
// for the decoder.
static bool SpecialQ(char ch) {
    return ch == '\\' || ch == '&' || ch == '<' || ch == '`' || ch == '*' || ch == '_' || ch == '[';
}

// Append TEXT to OUT as markdown that the parser reads back as TEXT, one markdown line
// per line of TEXT.  A comment is plain text: `1K*scale` is a number and a word, `<ns>`
// a name, and a line opening with `#` or `|` a line about a flag or a column.  So every
// character that opens an inline span is escaped, and so is a line's first character
// when it is not a letter.  The backquote stays inside a line, because authors write it
// to mean a name.  A line indented four spaces that no prose leads into is a listing
// and is copied as it stands.
void doc::PutPlain(algo::cstring &out, algo::strptr text) {
    bool prose = false;
    ind_beg(algo::Line_curs, line, text) {
        bool blank = ch_N(algo::Trimmed(line)) == 0;
        bool listing = !prose && Indent(line) >= 4;
        int first = doc::SkipSpace(line, 0);
        frep_(i, ch_N(line)) {
            char ch = line.elems[i];
            bool lead = i == first && !algo_lib::AlphaCharQ(ch) && (ch != '`' || FenceLen(line) > 0);
            bool markup = ch != '`' && SpecialQ(ch);
            out << (!listing && (lead || markup) ? "\\" : "") << ch;
        }
        out << eol;
        prose = !blank && !listing;
    }ind_end;
}

// Return how many links the spans read so far belong to.  It is read off the spans, so
// it cannot disagree with them; markdown does not nest links, so the largest number
// seen is the count.
static int NSpanlink() {
    int ret = 0;
    ind_beg(doc::_db_span_curs, span, doc::_db) {
        ret = i32_Max(ret, span.ilink);
    }ind_end;
    return ret;
}

// Append TEXT to _db.span as a run carrying BOLD, ITALIC, CODE and the link TARGET,
// which is link ILINK of the string.  BREAK says the run is a line break and not
// text.  A run whose style matches the one before it extends that run, because the
// scanner reaches an escape or entity one character at a time and would leave a span
// per character.
static void PutSpan(algo::strptr text, bool bold, bool italic, bool code, algo::strptr target, int ilink, bool brk) {
    doc::FSpan *last = doc::span_N() > 0 ? &doc::span_qFind(u64(doc::span_N() - 1)) : NULL;
    bool same = last && !brk && !last->br && last->bold == bold && last->italic == italic
        && last->code == code && last->ilink == ilink;
    doc::FSpan &span = same ? *last : doc::span_Alloc();
    span.bold = bold;
    span.italic = italic;
    span.code = code;
    span.br = brk;
    span.ilink = ilink;
    span.target = target;
    span.text << text;
}

// Read the markdown inline markup of IN into _db.span, under the style this level was
// entered with: BOLD, ITALIC, and the link TARGET, which is link ILINK of the string.
// It reads the four spans the documents use: a code span in backticks, bold in double
// asterisks, emphasis in single asterisks or underscores, and a link in brackets.  A
// span carries its style outright, so a style inside a link is one span that is both
// and nothing downstream works out what closing an inner span leaves.  A link keeps its
// text and drops its target from the run, which rides on the span for each device.  A
// code span that names something this tool can open becomes a link, as `Codeloc`
// decides, unless it is already inside a link, whose author-written target wins.
static void ReadSpan(algo::strptr in, bool bold, bool italic, algo::strptr target, int ilink) {
    int i = 0;
    while (i < ch_N(in)) {
        char ch = in.elems[i];
        char next = i + 1 < ch_N(in) ? in.elems[i + 1] : '\0';
        int entity = i;
        tempstr text;
        if (ch == '&') {
            text << EntityText(in, i, entity);
        }
        if (ch == '\\' && next != '\0') {
            PutSpan(algo::strptr(in.elems + i + 1, 1), bold, italic, false, target, ilink, false);
            i += 2;
        } else if (entity > i) {
            PutSpan(text, bold, italic, false, target, ilink, false);
            i = entity;
        } else if (ch == '<' && (StartsWithQ(doc::RestFrom(in, i), "<br>") || StartsWithQ(doc::RestFrom(in, i), "<br/>"))) {
            PutSpan("", bold, italic, false, target, ilink, true);
            i = TagEnd(in, i);
        } else if (ch == '<' && TagEnd(in, i) > i) {
            i = TagEnd(in, i);
        } else if (ch == '`') {
            int end = doc::FindClose(in, i + 1, "`");
            algo::strptr code(in.elems + i + 1, i32_Max(0, end - i - 1));
            tempstr named(ch_N(target) > 0 ? tempstr() : doc::Codeloc(code));
            bool link = ch_N(named) > 0;
            PutSpan(code, bold, italic, true, link ? algo::strptr(named) : target,
                    link ? NSpanlink() + 1 : ilink, false);
            i = end < ch_N(in) ? end + 1 : ch_N(in);
        } else if (ch == '*' && next == '*') {
            int end = doc::FindClose(in, i + 2, "**");
            ReadSpan(algo::strptr(in.elems + i + 2, end - i - 2), true, italic, target, ilink);
            i = end + 2;
        } else if (ch == '_' && WordEdgeQ(in, i) && next != ' ' && next != '\0') {
            int end = doc::FindClose(in, i + 1, "_");
            ReadSpan(algo::strptr(in.elems + i + 1, end - i - 1), bold, true, target, ilink);
            i = end + 1;
        } else if (ch == '*' && next != ' ' && next != '\0') {
            int end = doc::FindClose(in, i + 1, "*");
            ReadSpan(algo::strptr(in.elems + i + 1, end - i - 1), bold, true, target, ilink);
            i = end + 1;
        } else if (ch == '[') {
            int close = doc::FindClose(in, i + 1, "]");
            bool linked = close + 1 < ch_N(in) && in.elems[close + 1] == '(';
            int paren = linked ? doc::FindClose(in, close + 2, ")") : 0;
            if (linked) {
                ReadSpan(algo::strptr(in.elems + i + 1, close - i - 1), bold, italic,
                         algo::strptr(in.elems + close + 2, paren - close - 2), NSpanlink() + 1);
                i = paren + 1;
            } else {
                PutSpan(algo::strptr(in.elems + i, 1), bold, italic, false, target, ilink, false);
                i++;
            }
        } else {
            int end = i + 1;
            while (end < ch_N(in) && !SpecialQ(in.elems[end])) {
                end++;
            }
            PutSpan(algo::strptr(in.elems + i, end - i), bold, italic, false, target, ilink, false);
            i = end;
        }
    }
}

// Read the markdown inline markup of IN into _db.span, one span per run of text that
// carries one style.  Both devices share this reading: the terminal makes cells of a
// span and the browser wraps it in tags.  Each call replaces the spans, so a caller
// walks them before asking for the next string.
void doc::ReadInline(algo::strptr in) {
    doc::span_RemoveAll();
    ReadSpan(in, false, false, "", 0);
}
