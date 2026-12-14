// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/line.cpp -- Line processing
//

#include "include/algo.h"

// -----------------------------------------------------------------------------

// Accept data block DATA as input for the line buffer.  LinebufNext returns pointers
// into DATA until it returns false, so DATA must stay valid until then.  IMPLIED_EOF
// marks the last call: LinebufNext then returns a partial line (no \n) and sets EOF.
void algo::LinebufBegin(LineBuf &L, memptr data, bool implied_eof) {
    L.incoming    = ToStrPtr(data);
    L.implied_eof = implied_eof;
    L.eof = false;
}

// -----------------------------------------------------------------------------

// Scan the memory from LinebufBegin for the line separator '\n'.  On FALSE, a
// remaining partial line is saved in LineBuf's BUF and recombined with incoming data,
// copying only when needed.  Usage:
// LinebufBegin(linebuf,data,true);
// for (strptr line; LinebufNext(linebuf,line); ) {
//     <process line>
// }
bool algo::LinebufNext(LineBuf &L, strptr &result) {
    // beg,end locate the eol in the incoming string; search for \n or the end
    char *incoming=L.incoming.elems;
    i64 beg=0,end=L.incoming.n_elems;
    for (; beg<end; beg++) {
        if (L.incoming.elems[beg]=='\n') {
            end=beg+1;
            break;
        }
    }
    // line is returned when \n is found, or when a non-empty partial line is found at the end
    bool ret = (end>beg) || (L.implied_eof && bool_Update(L.eof,true) && (beg + L.buf_n>0));
    if (!ret || L.buf_n) {
        buf_Addary(L, strptr(incoming,beg));
    }
    if (ret) {
        result = L.buf_n ? strptr(L.buf_elems, L.buf_n) : strptr(incoming,beg);
        result.n_elems -= (end>beg) && result.n_elems && result.elems[result.n_elems-1] == '\r';
        L.buf_n=0;
    }
    L.incoming = strptr(incoming+end,L.incoming.n_elems-end); // skip processed bytes
    return ret;
}

// -----------------------------------------------------------------------------

// Read up to newline (\n or \r\n) or end of file and return the substring without it.
// memchr finds the newline, a word at a time.
strptr algo::GetLine(StringIter &S) {
    strptr ret(S.Rest());
    const char *nl = ret.n_elems > 0 ? (const char*)memchr(ret.elems, '\n', size_t(ret.n_elems)) : NULL;
    if (nl) {
        i64 i = nl - ret.elems;
        S.index += i + 1;
        ret.n_elems = i - (i > 0 && ret[i-1] == '\r');
    } else {
        S.index += ret.n_elems;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return how many lines TEXT holds, as Line_curs counts them: a last line with no line end
// is a line, and an empty TEXT holds none.
int algo::NLine(strptr text) {
    int ret = 0;
    int i = 0;
    while (i < elems_N(text)) {
        const char *eol = (const char*)memchr(text.elems+i, '\n', elems_N(text)-i);
        i = eol ? int(eol-text.elems)+1 : elems_N(text);
        ret++;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Line_curs holds the scanned string as a strptr to avoid copying a huge string; the
// "strptr&" parameter prevents passing a temporary.  Newlines are handled as in
// FileLine_curs.
void algo::Line_curs_Reset(Line_curs &curs, algo::strptr &text) {
    curs.contents.expr = text;
    curs.contents.index = 0;
    curs.i = -1; // line number
    Line_curs_Next(curs);
}

// -----------------------------------------------------------------------------

void algo::Line_curs_Reset(Line_curs &curs, algo::cstring &text) {
    strptr temps(text);
    Line_curs_Reset(curs,temps);
}

// -----------------------------------------------------------------------------

// Scan for next line.
void algo::Line_curs_Next(Line_curs &curs) {
    curs.eof=curs.contents.EofQ();
    curs.line=GetLine(curs.contents);
    curs.i++;
}

// -----------------------------------------------------------------------------

// Read the next line from FILE into RESULT.  Return FALSE at end of file or on a read
// error.  A partial line at the end of the file is returned.  Usage:
// for (strptr line; ReadLine(file,line); ) {
//     <do something with LINE>
// }
bool algo_lib::ReadLine(algo_lib::InTextFile &file, algo::strptr &result) {
    // attempt to grab a line from in-memory buffer
    bool ret = false;
    if (algo::ValidQ(file.file.fd)) {
        ret = LinebufNext(file.line_buf,result);
        while (!ret && !file.line_buf.eof) {
            ssize_t len = read(file.file.fd.value, file.temp_buf_data, ssizeof(file.temp_buf_data));
            // pipes return a few bytes at a time, so keep reading until a full line or end of
            // file.  A non-blocking descriptor keeps going and wastes CPU, which is the caller's problem.
            if (len >= 0) {
                bool implied_eof = len==0;
                LinebufBegin(file.line_buf, algo::memptr(file.temp_buf_data,len), implied_eof);
                ret = LinebufNext(file.line_buf, result);
            } else if (errno != EAGAIN) {
                ret = false;
                break;
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

static void _FileLine_curs_Reset(algo::FileLine_curs &curs, algo::Fildes fd, bool own) {
    curs.file.file.fd = fd;
    curs.file.own_fd = own;
    curs.line = strptr();
    curs.i=0;// first line is zero, buyer beware
    curs.eof.value = !ReadLine(curs.file, curs.line);
}

// -----------------------------------------------------------------------------

void algo::FileLine_curs_Reset(algo::FileLine_curs &curs, strptr filename) {
    _FileLine_curs_Reset(curs,OpenRead(filename),true);
}

// -----------------------------------------------------------------------------

void algo::FileLine_curs_Reset(algo::FileLine_curs &curs, algo::Fildes fd) {
    _FileLine_curs_Reset(curs,fd,false);
}

// -----------------------------------------------------------------------------

void algo::FileLine_curs_Next(algo::FileLine_curs &curs) {
    curs.eof.value = !ReadLine(curs.file, curs.line);
    curs.i++;
}

// -----------------------------------------------------------------------------

// Wait until file FILENAME holds a line that starts with PREFIX, and return whether
// it does.  The call blocks, reading the file every 100 ms for at most TIMEOUT.  A
// missing file reads as empty, so the wait may start before the writer creates it.
// A program uses it to wait for the line that a started server prints once it can
// serve.  TIMEOUT bounds a failed start; start time depends on the host.
bool algo::WaitFileLine(strptr filename, strptr prefix, algo::UnDiff timeout) {
    algo::UnTime deadline = algo::CurrUnTime() + timeout;
    bool found = false;
    while (!found && algo::CurrUnTime() < deadline) {
        ind_beg(algo::FileLine_curs, line, filename) {
            if (algo::StartsWithQ(line, prefix)) {
                found = true;
                break;
            }
        }ind_end;
        if (!found) {
            algo::SleepMsec(100);
        }
    }
    return found;
}

// -----------------------------------------------------------------------------

// Return the trimmed shell statement of TEXT that starts at the line beginning with
// PREFIX: that line, the lines it continues with a trailing backslash or pipe, and
// for a <<EOF here-document the lines up to EOF.  Empty when no line begins with
// PREFIX.
tempstr algo::GetShellStatement(strptr text, strptr prefix) {
    tempstr ret;
    bool in = false;
    bool more = false;
    bool heredoc = false;
    ind_beg(algo::Line_curs, line, text) {
        bool start = !in && algo::StartsWithQ(line, prefix);
        if (start) {
            in = true;
            more = true;
            heredoc = algo::FindStr(line, "<<EOF") >= 0;
        }
        if (in && more) {
            ret << line << eol;
            if (heredoc) {
                more = start || line != "EOF";
            } else {
                more = algo::EndsWithQ(line, "\\") || algo::EndsWithQ(line, "|");
            }
        }
    }ind_end;
    tempstr trimmed(algo::Trimmed(ret));
    return trimmed;
}

// -----------------------------------------------------------------------------

// Read LINE as a `key: value` line of front matter, the YAML block that opens a Markdoc
// page or a skill file.  On success set NAME to the key and VALUE to the trimmed value
// without the double or single quotes YAML writes around a string, and return true.
// A key starts the line, holds no space, and is followed by a colon that ends the line
// or precedes a space, so a URL such as http://host is no key.
bool algo::ReadFrontMatterFieldMaybe(strptr line, strptr &name, strptr &value) {
    int colon = FindStr(line, ":");
    strptr key = colon > 0 ? FirstN(line, colon) : strptr();
    bool ok = ch_N(key) > 0 && FindChar(key, ' ') < 0 && FindChar(key, '\t') < 0
        && key.elems[0] != '-' && key.elems[0] != '#'
        && (colon + 1 == ch_N(line) || line.elems[colon + 1] == ' ');
    if (ok) {
        strptr rest = Trimmed(RestFrom(line, colon + 1));
        bool quoted = ch_N(rest) >= 2 && (rest.elems[0] == '"' || rest.elems[0] == '\'')
            && rest.elems[ch_N(rest) - 1] == rest.elems[0];
        name = key;
        value = quoted ? qGetRegion(rest, 1, ch_N(rest) - 2) : rest;
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Return the offset just past the front matter that opens the markdown TEXT, or 0 when
// it opens with none.  Front matter is a block between two lines of three dashes at the
// very top, holding at least one `key: value` line (ReadFrontMatterFieldMaybe), where every
// other line is blank or continues the value above it, indented or dashed as YAML writes
// a list.  Any other top line of dashes is a horizontal rule, and the text after it stays
// text.  Every tool that reads front matter reads it through here alone.
int algo::GetFrontMatterEnd(strptr text) {
    bool open = StartsWithQ(text, "---\n");
    int ret = 0;
    int nkey = 0;
    int pos = 4;
    // Each pass reads the line at POS; the loop ends at the closing line, a line that
    // is no front matter, or the text's end.
    while (open && ret == 0 && pos < ch_N(text)) {
        int eol = pos;
        while (eol < ch_N(text) && text.elems[eol] != '\n') {
            eol++;
        }
        strptr line = qGetRegion(text, pos, eol - pos);
        strptr name;
        strptr value;
        bool cont = ch_N(line) > 0
            && (line.elems[0] == ' ' || line.elems[0] == '\t' || line.elems[0] == '-');
        if (Trimmed(line) == "---") {
            ret = nkey == 0 ? 0 : eol < ch_N(text) ? eol + 1 : eol;
            open = false;
        } else if (ReadFrontMatterFieldMaybe(line, name, value)) {
            nkey++;
        } else if (ch_N(Trimmed(line)) == 0 || (cont && nkey > 0)) {
            // a blank line or a continued value keeps the block open
        } else {
            open = false;
        }
        pos = eol + 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the title of the markdown TEXT: the title key of its front matter, else the
// text of its first heading after the front matter, else the empty string.  A Markdoc
// page carries its title only in the front matter, and a plain markdown page only in
// its heading.
tempstr algo::GetMarkdownTitle(strptr text) {
    int body = GetFrontMatterEnd(text);
    strptr front = FirstN(text, body);
    strptr rest = RestFrom(text, body);
    tempstr ret;
    ind_beg(algo::Line_curs, line, front) {
        strptr name;
        strptr value;
        if (ReadFrontMatterFieldMaybe(line, name, value) && name == "title") {
            ret = value;
        }
    }ind_end;
    ind_beg(algo::Line_curs, line, rest) {
        strptr trim = Trimmed(line);
        int level = 0;
        while (level < ch_N(trim) && trim.elems[level] == '#') {
            level++;
        }
        if (ch_N(ret) == 0 && level > 0) {
            ret = Trimmed(RestFrom(trim, level));
        }
    }ind_end;
    return ret;
}
