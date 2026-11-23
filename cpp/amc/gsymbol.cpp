// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/gsymbol.cpp -- Generate strings from tables
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static tempstr ResolveGsymboltype(amc::FGsymbol &gsymbol) {
    tempstr ret;
    if (ch_N(gsymbol.symboltype)) {
        ret << amc::NsToCpp(gsymbol.p_symboltype->ctype);
    } else {
        ret << amc::NsToCpp(gsymbol.p_ssimfile->p_ctype->ctype)<<"Pkey";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Generate regular c++ symbols from tables
void amc::gen_ns_gsymbol() {
    amc::FNs &ns =*amc::_db.c_ns;
    amc::_db.genctx.p_field = NULL;
    ind_beg(amc::ns_c_gsymbol_curs, gsymbol,ns) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx, gsymbol.inc, true);
        algo::cstring text;
        algo::cstring fname;
        // The table's rows are the symbols that this namespace exports, so an unreadable table would emit
        // an empty symbol block and exit 0, leaving every reference to those symbols unresolved at link
        // time.  Report the file, fail the run, and skip this gsymbol, so one run reaches every other one.
        if (!SideloadRows(ssimfile_Get(gsymbol), "gsymbol table could not be read", text, fname)) {
            algo_lib::_db.exit_code++;
        } else {
            amc::BeginNsBlock(*ns.hdr, ns, "");
            amc::BeginNsBlock(*ns.cpp, ns, "");
            cstring symboltype = ResolveGsymboltype(gsymbol);
            int nline = 0;
            ind_beg(Line_curs,line,text) {
                Tuple tuple;
                nline++;
                bool readq = Tuple_ReadStrptrMaybe(tuple, line);
                bool empty = (attrs_N(tuple) == 0);
                tempstr value = empty ? tempstr() : tempstr(attrs_qFind(tuple, 0).value);
                // A line that does not parse as a tuple leaves no error text, so the diagnostic states its
                // own subject (file, line, text).  Skip the line, so every bad line is reported once.
                if (!readq) {
                    prerr("amc.bad_gsymbol"
                          <<Keyval("gsymbol",gsymbol.gsymbol)
                          <<Keyval("file",fname)
                          <<Keyval("line",nline)
                          <<Keyval("text",line)
                          <<Keyval("comment","gsymbol table line is not a tuple"));
                    algo_lib::_db.exit_code++;
                } else if (!empty && Regx_Match(regx, value)) {
                    tempstr name = strptr_ToCppIdent(tempstr()<<ssimfile_Get(gsymbol)<<"_"<<value,true);
                    amc::InsCppsym(tempstr() << ns.ns << "." << name, amc::GetTupleRec(tuple));
                    *ns.hdr << "    extern const "<< symboltype << " " << name;
                    *ns.hdr << "; // ";
                    strptr_PrintCppQuoted(value, *ns.hdr, '"');
                    *ns.hdr << eol;

                    *ns.cpp << "    const " << symboltype << " " << name << "(";
                    strptr_PrintCppQuoted(value, *ns.cpp, '"');
                    *ns.cpp << ");" << eol;
                }
            }ind_end;
            amc::EndNsBlock(*ns.hdr, ns, "");
            amc::EndNsBlock(*ns.cpp, ns, "");
        }
    }ind_end;
}
