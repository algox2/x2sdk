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
// Source: cpp/doc/hilite.cpp
//
// Color the contents of a fenced code block.  Three languages have a lexer: c++,
// bash and ssim, which are most of the fenced blocks under txt/.  Any other language
// prints uncolored, because a wrong color reads as a claim about the code.  The
// lexers are shallow: they find comments, strings, numbers, keywords and command
// flags, which is what a reader's eye separates in a listing.

#include "include/algo.h"
#include "include/doc.h"

// Return true when WORD appears in the comma-separated list CSV.
static bool KeywordQ(algo::strptr word, algo::strptr csv) {
    bool ret = false;
    ind_beg(algo::Sep_curs, token, csv, ',') {
        ret = ret || token == word;
    }ind_end;
    return ret;
}

// Return true when CH can appear inside an identifier.
static bool WordCharQ(char ch) {
    return algo_lib::AlphaCharQ(ch) || algo_lib::DigitCharQ(ch) || ch == '_';
}

// Append the run of TEXT from BEGIN to END to RUN as cells carrying ATTR and
// COLOR.  Every colored run in this file goes through here.
static void Run(algo::strptr text, int begin, int end, doc::Attr attr, doc::Color color, doc::FRun &run) {
    doc::PutRunText(run, algo::strptr(text.elems + begin, i32_Max(0, end - begin)), attr, color, 0);
}

// Append the span of TEXT from BEGIN to END to RUN as a flag, leading to the heading
// that documents it when the page has one.  A README opens with the tool's usage and
// writes about each option under a heading of its own.  The heading's anchor is the
// flag, so the block links to it without either half knowing the other.
static void Flagrun(algo::strptr text, int begin, int end, doc::Color color, doc::FRun &run) {
    algo::strptr flag(text.elems + begin, i32_Max(0, end - begin));
    doc::PutRunText(run, flag, doc::Attr(doc_Attr_plain), color, doc::NewLink(doc::Headanchor(flag)));
}

// Return the offset just past the string literal that opens at TEXT[POS] with the
// quote character QUOTE.  A backslash escapes the next character.  A quote not
// closed before the line ends opens nothing and POS comes back, because most of what
// these lexers see is prose full of apostrophes ("don't", "the tool's own README"),
// and scanning on would paint every later line as a string.
static int StringEnd(algo::strptr text, int pos, char quote) {
    int i = pos + 1;
    bool closed = false;
    bool done = false;
    while (i < ch_N(text) && !done) {
        if (text.elems[i] == '\n') {
            done = true;
        } else if (text.elems[i] == '\\') {
            i += 2;
        } else if (text.elems[i] == quote) {
            closed = true;
            done = true;
            i++;
        } else {
            i++;
        }
    }
    return closed ? i32_Min(i, ch_N(text)) : pos;
}

// Return the offset just past the identifier that starts at TEXT[POS].
static int WordEnd(algo::strptr text, int pos) {
    int i = pos;
    while (i < ch_N(text) && WordCharQ(text.elems[i])) {
        i++;
    }
    return i;
}

// Colour TEXT as c++ into RUN.
static void HighlightCpp(algo::strptr text, doc::FRun &run) {
    doc::Attr none(doc_Attr_plain);
    doc::Attr dim(doc_Attr_dim);
    doc::Color plain(doc_Color_default);
    doc::Color green(doc_Color_green);
    doc::Color amber(doc_Color_amber);
    doc::Color blue(doc_Color_blue);
    doc::Color cyan(doc_Color_cyan);
    doc::Color yellow(doc_Color_yellow);
    doc::Color magenta(doc_Color_magenta);
    algo::strptr keyword = "alignas,auto,bool,break,case,catch,char,class,const,constexpr,continue"
        ",default,delete,do,double,else,enum,explicit,extern,false,float,for,friend,goto,if"
        ",inline,int,long,namespace,new,nullptr,operator,private,protected,public,return"
        ",short,signed,sizeof,static,struct,switch,template,this,throw,true,try,typedef"
        ",typename,union,unsigned,using,virtual,void,volatile,while,i8,i16,i32,i64,u8,u16"
        ",u32,u64,strptr,tempstr,cstring,NULL";
    int i = 0;
    while (i < ch_N(text)) {
        char ch = text.elems[i];
        char next = i + 1 < ch_N(text) ? text.elems[i + 1] : '\0';
        int bol = i == 0 || text.elems[i - 1] == '\n' ? i : -1;
        int strend = ch == '"' || ch == '\'' ? StringEnd(text, i, ch) : i;
        if (ch == '/' && next == '/') {
            int end = doc::FindClose(text, i, "\n");
            Run(text, i, end, none, green, run);
            i = end;
        } else if (ch == '/' && next == '*') {
            int end = i32_Min(ch_N(text), doc::FindClose(text, i + 2, "*/") + 2);
            Run(text, i, end, none, green, run);
            i = end;
        } else if (strend > i) {
            Run(text, i, strend, none, amber, run);
            i = strend;
        } else if (bol >= 0 && ch == '#') {
            int end = doc::FindClose(text, i, "\n");
            Run(text, i, end, none, magenta, run);
            i = end;
        } else if (algo_lib::DigitCharQ(ch)) {
            int end = WordEnd(text, i);
            Run(text, i, end, none, cyan, run);
            i = end;
        } else if (WordCharQ(ch)) {
            int end = WordEnd(text, i);
            algo::strptr word(text.elems + i, end - i);
            Run(text, i, end, none, KeywordQ(word, keyword) ? blue : plain, run);
            i = end;
        } else {
            Run(text, i, i + 1, none, plain, run);
            i++;
        }
    }
}

// Return true when a command flag starts at TEXT[POS]: one or two dashes at a word
// boundary, with a word character after them.  That keeps the dash in "filename, -
// for stdin" plain, because a lone dash is punctuation.
static bool FlagQ(algo::strptr text, int pos) {
    char prev = pos > 0 ? text.elems[pos - 1] : ' ';
    bool edge = prev == ' ' || prev == '\n' || prev == '\t';
    int dash = pos + 1 < ch_N(text) && text.elems[pos + 1] == '-' ? pos + 2 : pos + 1;
    return text.elems[pos] == '-' && edge && dash < ch_N(text) && WordCharQ(text.elems[dash]);
}

// Color TEXT as bash into RUN.  There is no keyword list.  Shell keywords are
// English words (for, in, done, exit, echo, read, set), and most fenced blocks here
// are help output, tuples and captured runs that reach this lexer by default, so
// coloring "for" in "- for stdin" would be false on far more lines than it is
// right.  A comment is green and a string amber, as in every editor a reader has
// used.  A comment, a quoted string, a variable and a flag cannot be mistaken for
// prose.  The flag earns its place because a reader scanning how a tool is invoked
// looks for options.
static void HighlightBash(algo::strptr text, doc::FRun &run) {
    doc::Attr none(doc_Attr_plain);
    doc::Attr dim(doc_Attr_dim);
    doc::Color plain(doc_Color_default);
    doc::Color green(doc_Color_green);
    doc::Color amber(doc_Color_amber);
    doc::Color cyan(doc_Color_cyan);
    doc::Color yellow(doc_Color_yellow);
    doc::Color magenta(doc_Color_magenta);
    int i = 0;
    while (i < ch_N(text)) {
        char ch = text.elems[i];
        char prev = i > 0 ? text.elems[i - 1] : ' ';
        int strend = ch == '"' || ch == '\'' ? StringEnd(text, i, ch) : i;
        if (ch == '#' && (i == 0 || prev == ' ' || prev == '\n' || prev == '\t')) {
            int end = doc::FindClose(text, i, "\n");
            Run(text, i, end, none, green, run);
            i = end;
        } else if (strend > i) {
            Run(text, i, strend, none, amber, run);
            i = strend;
        } else if (ch == '$') {
            int end = i + 1 < ch_N(text) && text.elems[i + 1] == '{' ? doc::FindClose(text, i, "}") + 1 : WordEnd(text, i + 1);
            Run(text, i, i32_Min(end, ch_N(text)), none, cyan, run);
            i = i32_Min(end, ch_N(text));
        } else if (FlagQ(text, i)) {
            int dash = i + 1 < ch_N(text) && text.elems[i + 1] == '-' ? i + 2 : i + 1;
            int end = WordEnd(text, dash);
            Flagrun(text, i, end, yellow, run);
            i = end;
        } else {
            int end = WordCharQ(ch) ? WordEnd(text, i) : i + 1;
            Run(text, i, end, none, plain, run);
            i = end;
        }
    }
}

// Color one attribute of a tuple, TEXT, into RUN: its name in sky blue, the colon
// uncolored, its value in amber, and a quoted value in pale green.  These are the
// colors a page of records uses, so a record reads the same in a quotation as in
// acr's answer.
static void SsimAttr(algo::strptr text, doc::FRun &run) {
    int colon = algo::FindChar(text, ':');
    algo::strptr name = colon >= 0 ? algo::strptr(text.elems, colon) : text;
    algo::strptr shown = colon >= 0 ? doc::RestFrom(text, colon + 1) : algo::strptr();
    bool quoted = ch_N(shown) > ch_N(doc::Unquote(shown));
    doc::Attr none(doc_Attr_plain);
    doc::Color keycolor(colon >= 0 ? doc_Color_skyblue : doc_Color_default);
    doc::Color valcolor(quoted ? doc_Color_palegreen : doc_Color_amber);
    Run(name, 0, ch_N(name), none, keycolor, run);
    if (colon >= 0) {
        Run(text, colon, colon + 1, none, doc::Color(doc_Color_default), run);
        Run(shown, 0, ch_N(shown), none, valcolor, run);
    }
}

// Color the ssim tuples TEXT into RUN, one line per tuple.  A tutorial quotes tuples
// that acr printed or the reader will type, so the block takes the colors of a page
// of records: the table name in pale blue when the tree has such a table, and each
// attribute as SsimAttr paints it.  A quotation is not a query, so tokens are
// colored and not linked.  The walk goes a line at a time, because a quoted value
// may carry spaces.
static void HighlightSsim(algo::strptr text, doc::FRun &run) {
    doc::Attr none(doc_Attr_plain);
    doc::Color plain(doc_Color_default);
    doc::Color paleblue(doc_Color_paleblue);
    int i = 0;
    while (i < ch_N(text)) {
        int nl = algo::FindChar(doc::RestFrom(text, i), '\n');
        int lineend = nl < 0 ? ch_N(text) : i + nl;
        algo::strptr line(text.elems + i, lineend - i);
        int j = 0;
        int itok = 0;
        while (j < ch_N(line)) {
            bool space = line.elems[j] == ' ';
            int end = space ? j + 1 : doc::TokenEnd(line, j);
            algo::strptr token(line.elems + j, end - j);
            if (space) {
                Run(line, j, end, none, plain, run);
            } else if (itok == 0) {
                Run(line, j, end, none, doc::ind_ssimfile_Find(token) ? paleblue : plain, run);
            } else {
                SsimAttr(token, run);
            }
            itok += space ? 0 : 1;
            j = end;
        }
        if (nl >= 0) {
            Run(text, lineend, lineend + 1, none, plain, run);
        }
        i = nl < 0 ? ch_N(text) : lineend + 1;
    }
}

// Color the fenced block TEXT, whose fence named the language LANG, into RUN.  A
// language with no lexer prints uncolored.  `usage` is a program's own help and
// reaches the shell lexer, because a usage block holds only flags.
void doc::Highlight(algo::strptr lang, algo::strptr text, doc::FRun &run) {
    bool cpp = lang == "c++" || lang == "cpp" || lang == "c";
    bool bash = lang == "bash" || lang == "sh" || lang == "shell" || lang == "usage" || lang == "";
    bool ssim = lang == "ssim";
    doc::Attr plain(doc_Attr_plain);
    if (cpp) {
        HighlightCpp(text, run);
    } else if (bash) {
        HighlightBash(text, run);
    } else if (ssim) {
        HighlightSsim(text, run);
    } else {
        doc::PutRunText(run, text, plain, doc::Color(doc_Color_default), 0);
    }
}
