// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Target: acr (exe) -- Algo Cross-Reference - ssimfile database & update tool
// Exceptions: NO
// Source: cpp/acr/select.cpp -- Selection of records
//

#include "include/acr.h"

// -----------------------------------------------------------------------------

// Remove REC from the per-ctype selected set and the global selected set.  If it was
// the last selected record of its ctype, remove the ctype from the selected list.
void acr::Rec_Deselect(acr::FRec& rec) {
    acr::zd_selrec_Remove(*rec.p_ctype, rec);
    acr::zd_all_selrec_Remove(rec);
    if (zd_selrec_EmptyQ(*rec.p_ctype)) {
        acr::zd_sel_ctype_Remove(*rec.p_ctype);
    }
}

// -----------------------------------------------------------------------------

// De-select all records: clear zd_all_selrec, zd_ctype_selrec of each ctype, and
// zd_sel_ctype.
void acr::Rec_DeselectAll() {
    acr::zd_all_selrec_RemoveAll();
    while(acr::FCtype *ctype=acr::zd_sel_ctype_First()) {
        acr::zd_selrec_RemoveAll(*ctype);
        acr::zd_sel_ctype_RemoveFirst();
    }
}

// -----------------------------------------------------------------------------

// Select all records from all files
void acr::Rec_SelectAll() {
    Rec_DeselectAll();
    ind_beg(acr::_db_file_curs, file, acr::_db) {
        ind_beg(acr::file_zd_frec_curs, rec, file) {
            Rec_Select(rec);
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Select all records that were modified or deleted, including those both inserted and
// deleted during this run.
void acr::SelectModified() {
    ind_beg(acr::_db_file_curs, file, acr::_db) {
        ind_beg(acr::file_zd_frec_curs, rec, file) {
            if (rec.mod || rec.del || rec.isnew) {
                Rec_Select(rec);
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Insert REC into the selection set if it is not in it: add it to zd_ctype_selrec of
// its ctype and to the global zd_all_selrec, and add its ctype to zd_sel_ctype.
bool acr::Rec_Select(acr::FRec& rec) {
    bool add = !acr::zd_all_selrec_InLlistQ(rec);
    if (add) {
        rec.seldist = 0;
        acr::zd_all_selrec_Insert(rec);
        acr::zd_selrec_Insert(*rec.p_ctype,rec);
        acr::zd_sel_ctype_Insert(*rec.p_ctype);
    }
    return add;
}
