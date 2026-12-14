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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Source: cpp/x2cli/render.cpp
//
// A command's reply is a stream of ssim tuples, printed verbatim in ssim mode and
// otherwise as aligned tables scaled by x2db.fldformat and styled by x2db.fldstyle.
// A tuple of an x2db.ctlctype row is a control tuple the client acts on.

#include "include/algo.h"
#include "include/x2cli.h"

// True if S is a whole decimal integer (optionally signed), parsed into OUT.  A
// partial parse ("1.50K", "abc") is not whole.
static bool WholeI64Q(strptr s, i64 &out) {
    bool ret = false;
    if (elems_N(s) > 0) {
        algo::StringIter iter(s);
        if (algo::TryParseI64(iter, out)) {
            ret = iter.Rest() == "";
        }
    }
    return ret;
}

// Find the fldformat row for a fully-qualified field key (<ctype>.<attr>), or NULL.
static x2cli::FFldformat *FindFldformat(strptr fieldkey) {
    x2cli::FFldformat *ret = NULL;
    ind_beg(x2cli::_db_fldformat_curs, fmt, x2cli::_db) {
        if (fmt.field == fieldkey) {
            ret = &fmt;
            break;
        }
    }ind_end;
    return ret;
}

// Format one cell for the human table: comma-group integers, and show values at or
// above the (1<<62) sequence sentinel as "inf" (as lib_x2::SeqToStr does).  A field
// whose fldformat unit is `id` prints raw, and one whose gate reads N in TUP prints "-".
static void FormatCell(strptr fieldkey, strptr value, algo::Tuple &tup, cstring &out) {
    x2cli::FFldformat *fmt = FindFldformat(fieldkey);
    i64 ival = 0;
    bool isint = WholeI64Q(value, ival);
    if (fmt && ch_N(fmt->gate) > 0 && algo::attr_GetString(tup, fmt->gate) == "N") {
        out << "-";
    } else if (fmt && fmt->unit == x2cli::x2db_unit_id) {
        out << value;
    } else if (isint && ival >= (i64(1)<<62)) {
        out << "inf";
    } else if (isint) {
        algo::strptr_PrintWithCommas(value, out);
    } else {
        out << value;
    }
}

// A column right-aligns only with an explicit fldformat unit entry; inferred
// integers and proc columns stay left.
static bool NumericColQ(strptr fieldkey, strptr) {
    x2cli::FFldformat *fmt = FindFldformat(fieldkey);
    return fmt && fmt->unit != "" && !(fmt->unit == x2cli::x2db_unit_proc);
}

// True when NODEIDX appears in the reply footer's upnode range list ("0-3",
// "0,2-5"; "" = no node is up).
static bool NodeUpQ(int nodeidx) {
    bool ret = false;
    ind_beg(algo::Sep_curs, tok, x2cli::_db.cmdstat.upnode, ',') {
        i64 lo = algo::ParseI64(Pathcomp(tok, "-LL"), -1);
        strptr hi_str = Pathcomp(tok, "-LR");
        i64 hi = hi_str == "" ? lo : algo::ParseI64(hi_str, -1);
        ret = ret || (lo >= 0 && nodeidx >= lo && nodeidx <= hi);
    }ind_end;
    return ret;
}

// Paint a proc-id cell red when its node is not recorded up in the reply's footer
// (Cmdstat.upnode); a footer without the attr paints nothing.
static void StyleProcCell(algo_lib::FTxtcell &cell, strptr fieldkey, strptr value, bool color) {
    x2cli::FFldformat *fmt = FindFldformat(fieldkey);
    ams::ProcId proc_id;
    if (color && ch_N(x2cli::_db.cmdstat.upnode) > 0
        && fmt && fmt->unit == x2cli::x2db_unit_proc
        && ams::ProcId_ReadStrptrMaybe(proc_id, value)
        && !NodeUpQ(nodeidx_Get(proc_id))) {
        cell.style = algo::TermStyle(algo_TermStyle_red);
    }
}

// Evaluate fldstyle condition COND against a cell's raw VALUE: Y, =~<regx>,
// !~<regx>, or a numeric comparison (>N <N >=N <=N ==N !=N) on integer cells.
static bool CondMatchQ(strptr cond, strptr value, bool isint, i64 ival) {
    bool ret = false;
    if (cond == "Y") {
        ret = true;
    } else if (StartsWithQ(cond, "=~") || StartsWithQ(cond, "!~")) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx, ch_RestFrom(cond, 2), true);
        bool match = Regx_Match(regx, value);
        ret = StartsWithQ(cond, "=~") ? match : !match;
    } else if (isint) {
        strptr op;
        strptr numstr;
        if (StartsWithQ(cond, ">=") || StartsWithQ(cond, "<=") || StartsWithQ(cond, "==") || StartsWithQ(cond, "!=")) {
            op = FirstN(cond, 2);
            numstr = ch_RestFrom(cond, 2);
        } else if (StartsWithQ(cond, ">") || StartsWithQ(cond, "<")) {
            op = FirstN(cond, 1);
            numstr = ch_RestFrom(cond, 1);
        }
        i64 thr = algo::ParseI64(numstr, 0);
        if (op == ">") {
            ret = ival > thr;
        } else if (op == "<") {
            ret = ival < thr;
        } else if (op == ">=") {
            ret = ival >= thr;
        } else if (op == "<=") {
            ret = ival <= thr;
        } else if (op == "==") {
            ret = ival == thr;
        } else if (op == "!=") {
            ret = ival != thr;
        }
    }
    return ret;
}

// Apply the first matching fldstyle rule to CELL for FIELDKEY with raw VALUE.
// `omit` blanks the cell in every mode; colors apply only when COLOR is on.
static void StyleCell(algo_lib::FTxtcell &cell, strptr fieldkey, strptr value, bool color) {
    i64 ival = 0;
    bool isint = WholeI64Q(value, ival);
    ind_beg(x2cli::_db_fldstyle_curs, fs, x2cli::_db) {
        if (fs.field == fieldkey && CondMatchQ(fs.cond, value, isint, ival)) {
            if (fs.style.value & algo_TermStyle_omit) {
                cell.text = "";
            } else if (color) {
                cell.style = fs.style;
            }
            break;
        }
    }ind_end;
}

// Return the ctype that a reply tuple's type tag TAG names: the ssimfile's ctype
// when TAG names an ssimfile (x2db.alarm), else TAG itself.
static algo::strptr GetTupleCtype(algo::strptr tag) {
    x2cli::FSsimfile *ssimfile = x2cli::ind_ssimfile_Find(tag);
    return ssimfile ? algo::strptr(ssimfile->ctype) : tag;
}

// Add the header row, right-justified for numeric columns; data cells inherit its
// justification.
static void AddHeaderRow(algo_lib::FTxttbl &txttbl, algo::Tuple &tup) {
    algo_lib::FTxtrow &row = algo_lib::AddRow(txttbl);
    algo::strptr ctype = GetTupleCtype(tup.head.value);
    ind_beg(algo::Tuple_attrs_curs, attr, tup) {
        tempstr fieldkey;
        fieldkey << ctype << "." << attr.name;
        algo_TextJustEnum just = NumericColQ(fieldkey, attr.value) ? algo_TextJust_j_right : algo_TextJust_j_left;
        algo_lib::AddCell(row, attr.name, just);
    }ind_end;
}

// Add one data row, passing each cell's justification from the header row
// explicitly to avoid the off-by-one in AddCellEx.
static void AddDataRow(algo_lib::FTxttbl &txttbl, algo::Tuple &tup, bool color) {
    algo_lib::FTxtrow &row = algo_lib::AddRow(txttbl);
    algo::strptr ctype = GetTupleCtype(tup.head.value);
    int col = 0;
    ind_beg(algo::Tuple_attrs_curs, attr, tup) {
        tempstr fieldkey;
        fieldkey << ctype << "." << attr.name;
        tempstr text;
        FormatCell(fieldkey, attr.value, tup, text);
        algo_TextJustEnum just = algo_TextJust_j_left;
        if (algo_lib::FTxtcell *hcell = algo_lib::FindCell(txttbl, 0, col)) {
            just = algo_TextJustEnum(hcell->justify.value);
        }
        algo_lib::FTxtcell &cell = algo_lib::AddCell(row, text, just);
        StyleCell(cell, fieldkey, attr.value, color);
        StyleProcCell(cell, fieldkey, attr.value, color);
        col++;
    }ind_end;
}

// Record the side-effect verdict of an x2rest.Cmdstat control tuple in LINE.  An
// unparseable footer leaves benign false.  In -async mode a reply cannot be paired
// to its command, so no remote verdict is accepted.  The footer's status also sets
// the exit code, sticky across commands, so a batch caller sees any failure.
static void RecordCmdstat(strptr line) {
    x2rest::Cmdstat cmdstat;
    if (x2rest::Cmdstat_ReadStrptrMaybe(cmdstat, line)) {
        x2cli::RecordBenign(cmdstat.benign && !x2cli::_db.cmdline.async);
        if (cmdstat.status >= 400) {
            algo_lib::_db.exit_code = 1;
        }
    }
}

// Act on a control tuple.  x2rest.Cwd updates the prompt; x2rest.Cmdstat records the
// verdict that gates the Enter-repeat, and prints lines:N under -count.
static void HandleControl(algo::Tuple &tup, strptr line) {
    if (tup.head.value == "x2rest.Cwd") {
        x2cli::_db.cwd = algo::attr_GetString(tup, "cwd");
        // a cached listing of an unqualified directory described the old cwd
        x2cli::ComplClear();
        x2cli::RefreshPrompt();
        strptr disp = ch_N(x2cli::_db.cwd) > 0 ? strptr(x2cli::_db.cwd) : strptr("/");
        prlog("Current directory: " << disp);
    } else if (tup.head.value == "x2rest.Cmdstat") {
        RecordCmdstat(line);
        if (x2cli::_db.render_count) {
            prlog("lines:" << algo::attr_GetString(tup, "lines"));
        }
    }
}

// Render BLOCK, consecutive ssim tuples of one ctype, as an aligned table, then
// clear it.
static void FlushBlock(cstring &block, bool color, bool force_color) {
    if (ch_N(block) > 0) {
        algo_lib::FTxttbl txttbl;
        txttbl.style = force_color;
        algo::Tuple tup;
        bool header = false;
        ind_beg(algo::Line_curs, line, block) if (algo::Tuple_ReadStrptrMaybe(tup, line)) {
            if (!header) {
                AddHeaderRow(txttbl, tup);
                header = true;
            }
            AddDataRow(txttbl, tup, color);
        }ind_end;
        cstring out;
        algo_lib::FTxttbl_Print(txttbl, out);
        ind_beg(algo::Line_curs, oline, out) {
            prlog(oline);
        }ind_end;
    }
    block = "";
}

// Walk the buffered reply: group same-ctype data tuples into tables, route control
// tuples, and pass other lines through.  A tuple counts only if its head contains a
// dot (the ns.Ctype invariant), so bare words print as text.
static void RenderTables(strptr text, bool color, bool force_color) {
    cstring block;
    tempstr curtype;
    algo::Tuple tup;
    ind_beg(algo::Line_curs, line, text) {
        bool istuple = algo::Tuple_ReadStrptrMaybe(tup, line) && FindChar(tup.head.value, '.') >= 0;
        bool data = istuple && !x2cli::ind_ctlctype_Find(tup.head.value);
        bool sametype = data && tup.head.value == curtype;
        if (!sametype) {
            FlushBlock(block, color, force_color);
            curtype = data ? tempstr(tup.head.value) : tempstr();
        }
        if (data) {
            block << line << eol;
        } else if (istuple) {
            HandleControl(tup, line);
        } else {
            prlog(line);
        }
    }ind_end;
    FlushBlock(block, color, force_color);
}

// Capture the reply footer into _db.cmdstat before tables render, because the footer
// follows the data rows and StyleProcCell needs its upnode list.
static void ScanCmdstat(strptr text) {
    x2cli::_db.cmdstat = x2rest::Cmdstat();
    algo::Tuple tup;
    ind_beg(algo::Line_curs, line, text) {
        if (algo::Tuple_ReadStrptrMaybe(tup, line) && tup.head.value == "x2rest.Cmdstat") {
            (void)x2rest::Cmdstat_ReadStrptrMaybe(x2cli::_db.cmdstat, line);
        }
    }ind_end;
}

// Render the buffered reply of the completed command: raw tuples under -ssim,
// else tables colored as -color says.
void x2cli::RenderOutput() {
    bool ssim = _db.render_ssim || _db.cmdline.ssim;
    if (ssim) {
        // raw mode prints every line verbatim but still captures the status footer's verdict
        algo::Tuple tup;
        ind_beg(algo::Line_curs, line, _db.outbuf) {
            if (algo::Tuple_ReadStrptrMaybe(tup, line) && tup.head.value == "x2rest.Cmdstat") {
                RecordCmdstat(line);
            }
            prlog(line);
        }ind_end;
    } else {
        bool color = _db.cmdline.color != command_x2cli_color_never;
        bool force_color = _db.cmdline.color == command_x2cli_color_always;
        ScanCmdstat(_db.outbuf);
        RenderTables(_db.outbuf, color, force_color);
    }
    _db.outbuf = "";
}
