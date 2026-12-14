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
// Target: abt_md (exe) -- Tool to generate markdown documentation
// Exceptions: yes
// Source: cpp/abt_md/cmdpage.cpp
//
// Generated sections of a command namespace: a directory txt/protocol/<ns>/ whose README
// indexes the commands and whose page <name>.md documents one.  x2cmd's commands are
// x2db.cmd rows, which also give a page its REST endpoint and the output a comptest last
// produced; lltcmd's are the lltui -ui verbs, lltdb.uiverb rows.  mdsection.cpp prints the
// syntax block.

#include "include/algo.h"
#include "include/abt_md.h"

// -----------------------------------------------------------------------------

// The field whose type FIELD carries on the wire: follow a Pkey chain to the first field
// of the referenced table.
static abt_md::FField *ResolvePkey(abt_md::FField &field) {
    abt_md::FField *ret = &field;
    int guard = 8;
    while (guard > 0 && ret->reftype == dmmeta_Reftype_reftype_Pkey && ret->p_arg) {
        abt_md::FField *key = c_field_Find(*ret->p_arg, 0);
        if (key && key != ret) {
            ret = key;
            guard -= 1;
        } else {
            guard = 0;
        }
    }
    return ret;
}

// The type a person types for FIELD's option: every text ctype reads as `string`, others
// keep their ctype name.
static tempstr FieldType(abt_md::FField &field) {
    abt_md::FField &root = *ResolvePkey(field);
    tempstr ret;
    if (root.reftype == dmmeta_Reftype_reftype_Regx || root.reftype == dmmeta_Reftype_reftype_RegxSql) {
        ret << "string";
    } else if (root.p_arg && root.p_arg->c_cstr) {
        ret << "string";
    } else if (root.p_arg) {
        ret << name_Get(*root.p_arg);
    }
    return ret;
}

// Describe the options CTYPE declares in a three-column table (no reftype, no base row);
// a field matched as a pattern says so in its comment.
void abt_md::DescribeCmdCtype(abt_md::FCtype *ctype, cstring &out) {
    algo_lib::FTxttbl txttbl;
    AddRow(txttbl);
    AddCols(txttbl,"Field,Type,Default,Comment");
    ind_beg(ctype_c_field_curs,field,*ctype) {
        if (field.reftype != dmmeta_Reftype_reftype_Base) {
            tempstr comment;
            if (field.reftype == dmmeta_Reftype_reftype_Regx || field.reftype == dmmeta_Reftype_reftype_RegxSql) {
                comment << "(regx) ";
            }
            comment << field.comment;
            AddRow(txttbl);
            AddCol(txttbl,name_Get(field));
            AddCol(txttbl,Backticks(FieldType(field)));
            AddCol(txttbl,field.dflt.value);
            AddCol(txttbl,comment);
        }
    }ind_end;
    FTxttbl_Markdown(txttbl,out);
    out<<eol;
}

// Sentence naming the processes CMD is answered by: its `at` regx over process ids, or
// the receiving process when `at` is empty.
static tempstr Answerer(abt_md::FCmd &cmd) {
    tempstr ret;
    ret << "`" << cmd.cmd << "` is answered by ";
    if (cmd.at == "") {
        ret << "the process the request arrives at";
    } else {
        ret << "every process matching `" << cmd.at << "`";
    }
    if (cmd.office) {
        ret << ", narrowed to the office node";
    }
    ret << ".";
    return ret;
}

// Fill SECTION with how the command is reached over HTTP: one description of the query
// parameters, then URL, curl line and answer ctype per endpoint.  A command with no endpoint
// gets a sentence saying so, because abt_md deletes an empty section for good.
void abt_md::mdsection_Endpoint(abt_md::FFileSection &section) {
    abt_md::FCmd *cmd = _db.c_readmefile->p_cmd;
    if (cmd) {
        cstring out;
        abt_md::FCtype *req_ctype = NULL;
        ind_beg(cmd_c_apimethod_curs,apimethod,*cmd) {
            tempstr method(Pathcomp(apimethod.apimethod, ".RR"));
            tempstr endpoint(abt_md::EndpointPath(apimethod));
            abt_md::FCtype *rsp_ctype = apimethod.response != "" ? ind_ctype_Find(apimethod.response) : NULL;
            if (!req_ctype && apimethod.request != "") {
                req_ctype = ind_ctype_Find(apimethod.request);
            }
            out << "#### " << method << " " << endpoint << eol;
            out << eol;
            out << (apimethod.p_cmd ? strptr(apimethod.p_cmd->comment) : strptr()) << eol;
            out << eol;
            tempstr curl;
            curl << "curl -s -X " << method << " http://<gateway>:<httpport>" << endpoint;
            out << Preformatted(curl, "bash");
            out << eol;
            if (rsp_ctype && c_field_N(*rsp_ctype)) {
                out << "**Response** (" << LinkToCtype(*rsp_ctype) << "):" << eol;
                out << eol;
                DescribeCmdCtype(rsp_ctype, out);
            }
            out << eol;
        }ind_end;
        section.text = "";
        section.text << Answerer(*cmd) << eol;
        section.text << eol;
        if (out == "") {
            section.text << "It is reached from x2cli and answers no REST endpoint." << eol;
        } else {
            if (req_ctype && c_field_N(*req_ctype)) {
                section.text << "Every endpoint below takes these parameters, as URL query parameters:" << eol;
                section.text << eol;
                DescribeCmdCtype(req_ctype, section.text);
            }
            section.text << out;
        }
    }
}

// -----------------------------------------------------------------------------

// The command namespace of page ROW: the directory under txt/protocol/ that holds it.
static algo::strptr CmdNs(abt_md::FReadmefile &row) {
    return algo::Pathcomp(row.gitfile, "/RL/RR");
}

// The index entry naming command NAME of command namespace NS: a link to its page
// txt/protocol/<ns>/<name>.md when that page is a readme, else the name in backticks.
static tempstr CmdIndexName(algo::strptr ns, algo::strptr name) {
    tempstr page;
    page << "txt/protocol/" << ns << "/" << name << ".md";
    tempstr ret;
    if (abt_md::ind_readmefile_Find(page)) {
        ret << abt_md::LinkToFileAbs(name, page);
    } else {
        ret << abt_md::Backticks(name);
    }
    return ret;
}

// TEXT for a markdown table cell: a `|` would end the cell, so it is escaped.
static tempstr CellText(algo::strptr text) {
    tempstr ret;
    for (int i = 0; i < ch_N(text); i++) {
        if (text.elems[i] == '|') {
            ret << "\\";
        }
        ret << text.elems[i];
    }
    return ret;
}

// Fill TBL with every command a cluster answers: its name, the endpoints it is reachable
// at, and what it does.  A hidden command, one that `help` lists only with -v, is indexed
// too.
static void X2cmdIndex(algo_lib::FTxttbl &tbl) {
    AddRow(tbl);
    AddCols(tbl,"Command,Endpoint,Comment");
    ind_beg(abt_md::_db_cmd_curs,cmd,abt_md::_db) {
        algo::ListSep ls("<br>");
        tempstr endpoint;
        ind_beg(abt_md::cmd_c_apimethod_curs,apimethod,cmd) {
            endpoint << ls << "`" << Pathcomp(apimethod.apimethod, ".RR") << " " << abt_md::EndpointPath(apimethod) << "`";
        }ind_end;
        AddRow(tbl);
        AddCol(tbl, CmdIndexName("x2cmd", cmd.cmd));
        AddCol(tbl, endpoint);
        AddCol(tbl, cmd.comment);
    }ind_end;
}

// Fill TBL with every lltui -ui verb a person or the model types, the ones whose line the
// session logs (log:Y): its name, the arguments it takes and what it does.
static void LltcmdIndex(algo_lib::FTxttbl &tbl) {
    AddRow(tbl);
    AddCols(tbl,"Verb,Args,Comment");
    ind_beg(abt_md::_db_uiverb_curs,uiverb,abt_md::_db) if (uiverb.log) {
        tempstr args;
        if (uiverb.args != "") {
            args << abt_md::Backticks(CellText(uiverb.args));
        }
        AddRow(tbl);
        AddCol(tbl, CmdIndexName("lltcmd", uiverb.uiverb));
        AddCol(tbl, args);
        AddCol(tbl, CellText(uiverb.comment));
    }ind_end;
}

// Fill SECTION with the index of the commands of the README's command namespace (x2cmd
// or lltcmd), each name linked to its page.
void abt_md::mdsection_Commands(abt_md::FFileSection &section) {
    algo::strptr ns = CmdNs(*_db.c_readmefile);
    section.text = "";
    algo_lib::FTxttbl tbl;
    if (ns == "lltcmd") {
        LltcmdIndex(tbl);
    } else {
        X2cmdIndex(tbl);
    }
    if (c_txtrow_N(tbl) > 1) {
        FTxttbl_Markdown(tbl, section.text);
    }
}

// -----------------------------------------------------------------------------

// Text of transcript line LINE after MARKER, or empty without the marker.  A marker
// preceded by a space belongs to the text.
static algo::strptr LineText(algo::strptr line, algo::strptr marker) {
    int at = FindStr(line, marker);
    algo::strptr name = at >= 0 ? algo::strptr(line.elems, at) : algo::strptr();
    algo::strptr ret;
    if (at >= 0 && FindStr(name, " ") == -1) {
        ret = ch_RestFrom(line, at + ch_N(marker));
    }
    return ret;
}

// The line x2cli echoes for TYPED: the line itself, unless it carries `-ssim` or
// `-count`, which x2cli removes before re-printing the rest as a tuple with two
// spaces between attrs.
static tempstr EchoOf(algo::strptr typed) {
    tempstr ret;
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple, typed);
    bool found = false;
    int i = algo::attrs_N(tuple);
    while (i > 0) {
        i -= 1;
        algo::Attr *attr = algo::attrs_Find(tuple, i);
        if (attr->name == "" && (attr->value == "-ssim" || attr->value == "-count")) {
            found = true;
            algo::attrs_Remove(tuple, i);
        }
    }
    if (found) {
        algo::Tuple_Print(tuple, ret);
    } else {
        ret << typed;
    }
    return ret;
}

// True if TEXT is a control tuple: an ssim tuple whose ctype is a row of
// x2db.ctlctype.
static bool CtlTupleQ(algo::strptr text) {
    algo::Tuple tuple;
    bool ret = false;
    if (algo::Tuple_ReadStrptrMaybe(tuple, text)) {
        ret = abt_md::ind_ctlctype_Find(tuple.head.value) != NULL;
    }
    return ret;
}

// Fill OUT with the lines a comptest's x2cli session printed for CMDLINE; return whether
// TRANSCRIPT records that line.  Drop control tuples (CtlTupleQ); match echoes by EchoOf.
static bool SampleOutputMaybe(algo::strptr transcript, algo::strptr cmdline, cstring &out) {
    algo::StringAry typed;
    ind_beg(algo::FileLine_curs, line, transcript) {
        algo::strptr text = LineText(line, " <- ");
        if (text != "") {
            ary_Alloc(typed) = text;
        }
    }ind_end;
    bool found = false;
    int next = 0;
    bool inside = false;
    ind_beg(algo::FileLine_curs, line, transcript) {
        algo::strptr text = LineText(line, " -> ");
        bool echo = text != "" && next < ary_N(typed) && EchoOf(ary_qFind(typed, next)) == text;
        if (echo) {
            inside = ary_qFind(typed, next) == cmdline && !found;
            found = found || inside;
            next += 1;
        } else if (inside && text != "" && !CtlTupleQ(text)) {
            out << text << eol;
        }
    }ind_end;
    return found;
}

// Fill SECTION with the output of the last comptest run of this command (x2db.cmdsample).
// A command with no sample says so, as mdsection_Endpoint does.
void abt_md::mdsection_Sample(abt_md::FFileSection &section) {
    abt_md::FCmd *cmd = _db.c_readmefile->p_cmd;
    if (cmd) {
        cstring out;
        ind_beg(cmd_c_cmdsample_curs,cmdsample,*cmd) {
            tempstr transcript;
            transcript << "test/atf_comp/" << cmdsample.comptest;
            cstring output;
            bool found = algo::FileQ(transcript) && SampleOutputMaybe(transcript, cmdsample.cmdline, output);
            if (!found) {
                prerr("abt_md.nosample"
                      <<Keyval("cmdsample",cmdsample.cmdsample)
                      <<Keyval("transcript",transcript)
                      <<Keyval("cmdline",cmdsample.cmdline)
                      <<Keyval("comment","the transcript never types this line"));
                algo_lib::_db.exit_code++;
            }
            if (cmdsample.comment != "") {
                out << cmdsample.comment << eol;
                out << eol;
            }
            tempstr shown;
            shown << cmdsample.cmdline << eol << output;
            out << Preformatted(shown, "");
            out << eol;
        }ind_end;
        section.text = "";
        if (out == "") {
            section.text << "No sample is recorded for `" << cmd->cmd << "`." << eol;
        } else {
            section.text << out;
        }
    }
}

// -----------------------------------------------------------------------------

// The syntax block of verb VERB, as /help <verb> says it: the verb line and summary of
// its lltdb.uiverb row, then the option table amc generated from ctype lltcmd.<verb>, less
// its own two title lines and its positional rows, which the verb line names.
static tempstr VerbSyntax(abt_md::FUiverb &verb) {
    tempstr ret;
    ret << "/" << verb.uiverb << " " << verb.args << eol;
    ret << "    " << verb.comment << eol;
    algo::strptr help = abt_md::GetHelp("lltcmd", verb.uiverb);
    int idx = 0;
    ind_beg(algo::Line_curs, line, help) {
        if (idx >= 2 && !StartsWithQ(line, "    [")) {
            ret << line << eol;
        }
        idx++;
    }ind_end;
    return ret;
}

// Link protocol page ROW to the command its directory and file name name, and give the
// page the command's title and help text.  amc calls this as each page loads, after the
// command tables.  An x2cmd page documents an x2db.cmd row, and publishes exactly when the
// SDK carries the command (x2db.cmd sdk), so the catalog x2ui embeds holds the pages of the
// SDK's commands and no other.  An lltcmd page documents an lltdb.uiverb row and keeps its
// own publish.
void abt_md::zd_cmdpage_OnXref(abt_md::FReadmefile &row) {
    algo::strptr ns = CmdNs(row);
    algo::strptr name = algo::Pathcomp(row.gitfile, "/RR.RL");
    abt_md::FCmd *cmd = ns == "x2cmd" ? abt_md::ind_cmd_Find(name) : NULL;
    abt_md::FUiverb *uiverb = ns == "lltcmd" ? abt_md::ind_uiverb_Find(name) : NULL;
    if (cmd) {
        row.p_cmd = cmd;
        row.title = tempstr() << cmd->cmd << " - " << cmd->comment;
        row.help = abt_md::GetHelp("x2cmd", cmd->cmd);
        row.publish = cmd->sdk;
    } else if (uiverb) {
        row.title = tempstr() << uiverb->uiverb << " - " << uiverb->comment;
        row.help = VerbSyntax(*uiverb);
    }
}
