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
// Source: cpp/abt_md/apimethod.cpp
//

#include "include/algo.h"
#include "include/abt_md.h"

// -----------------------------------------------------------------------------

// URL path APIMETHOD is served at: key `v1.txn.cursor.GET` gives `/api/v1/txn/cursor`
// (version first, method dropped).
tempstr abt_md::EndpointPath(abt_md::FApimethod &apimethod) {
    tempstr version(Pathcomp(apimethod.apimethod, ".LL"));
    tempstr rest(Pathcomp(apimethod.apimethod, ".LR.RL"));
    tempstr ret;
    ret << "/api/" << version << "/";
    frep_(i,ch_N(rest)) {
        char ch = ch_qFind(rest, i);
        ret << (ch == '.' ? '/' : ch);
    }
    return ret;
}

// Fill SECTION with the index of every endpoint x2gw serves: URL, method, command and
// answer ctype.  Comes back empty in a tree with no apimethod row.
void abt_md::mdsection_ApiMethods(abt_md::FFileSection &section) {
    section.text = "";
    algo_lib::FTxttbl summary;
    AddRow(summary);
    AddCols(summary,"Endpoint,Command,Response,Comment");
    ind_beg(_db_apimethod_curs,apimethod,_db) {
        tempstr method(Pathcomp(apimethod.apimethod, ".RR"));
        abt_md::FCtype *req_ctype = apimethod.request != "" ? ind_ctype_Find(apimethod.request) : NULL;
        abt_md::FCtype *rsp_ctype = apimethod.response != "" ? ind_ctype_Find(apimethod.response) : NULL;
        AddRow(summary);
        AddCol(summary, tempstr() << Backticks(tempstr() << method << " " << abt_md::EndpointPath(apimethod)));
        if (req_ctype) {
            AddCol(summary, LinkToCtype(*req_ctype));
        } else {
            AddCol(summary, apimethod.request);
        }
        if (rsp_ctype) {
            AddCol(summary, LinkToCtype(*rsp_ctype));
        } else {
            AddCol(summary, apimethod.response);
        }
        AddCol(summary, apimethod.p_cmd ? strptr(apimethod.p_cmd->comment) : strptr());
    }ind_end;
    if (apimethod_N() > 0) {
        section.text << "Only an endpoint listed in `x2db.apimethod` is exposed."
                     << "  Each one runs the command named beside it, and that command's page"
                     << " carries its parameters, its response fields and a curl line." << eol;
        section.text << eol;
        FTxttbl_Markdown(summary, section.text);
    }
}
