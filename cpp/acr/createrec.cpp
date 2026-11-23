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
// Source: cpp/acr/createrec.cpp -- Create record
//

#include "include/acr.h"

// -----------------------------------------------------------------------------

// Find ctype from tuple
static acr::FCtype *FindCtype(Tuple &tuple) {
    acr::FCtype *ctype = NULL;
    strptr head = tuple.head.value;
    if (head.n_elems) {
        // try a couple of paths to get this tuple recognized
        acr::FSsimfile *ssimfile = acr::ind_ssimfile_Find(head);
        if (ssimfile) {
            ctype = ssimfile->p_ctype;
        } else {
            ctype = acr::ind_ctype_Find(head);
            if (ctype) {
                ssimfile = ctype->c_ssimfile;
            }
        }
    }
    return ctype;
}

// -----------------------------------------------------------------------------

// Insert a record in ACR's database.  The first access of an ssimfile loads it from
// disk.  With -trunc, mark all records for deletion.
acr::FRec* acr::ReadTuple(Tuple &tuple, acr::FFile &file, acr::ReadMode read_mode) {
    acr::FCtype *ctype = FindCtype(tuple);
    acr::FRec *ret = NULL;
    if (ctype) {
        LoadRecords(*ctype);
        // truncate table on first insertion
        if (!file.autoloaded && ctype->n_insert == 0 && acr::_db.cmdline.trunc) {
            ind_beg(acr::ctype_zd_rec_curs,rec,*ctype) {
                rec.del=true;
            }ind_end;
        }
        algo::Smallstr50 attr_pkey;
        if (c_field_N(*ctype) > 0) {
            attr_pkey = name_Get(*c_field_Find(*ctype, 0));
        }
        algo::Attr *attr = attr_Find(tuple, strptr(attr_pkey));
        if (!attr) {
            prerr(file.file<<":"<<file.lineno<<": acr.insert"
                  <<Keyval("ctype",ctype->ctype)
                  <<Keyval("attr",attr_pkey)
                  <<Keyval("warning","missing primary key attribute"));
        } else {
            ret = acr::CreateRec(file,ctype,tuple,attr,read_mode);
        }
    } else if (read_mode_SetStrptrMaybe(read_mode, tuple.head.value)) {// override mode from input
        // one of acr.insert, acr.replace, acr.delete, acr.merge, acr.update
        if (attrs_N(tuple) > 0) {
            tuple.head = attrs_qFind(tuple,0);
            attrs_Remove(tuple,0);
            ret = ReadTuple(tuple, file, read_mode);
        }
    } else {
        // A tuple whose head names no known ctype belongs to no table, so a -write would drop it;
        // on stdin it stays a counted ignore.  An empty head is a blank or comment line.
        if (tuple.head.value != "") {
            if (file.stdin) {
                _db.report.n_ignore++;
            } else {
                acr::ReportBadLine(file, tempstr() << tuple, "unknown ctype");
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Calculate the SORTKEY of record REC from the value of its SSIMSORT attribute and
// the new ROWID.  A file orders by four parts compared in turn: the ctype, a number, a
// string and an arrival counter.  The string is the record's dmmeta.ssimsort sort field,
// empty without an ssimsort row, so such a table sorts by arrival and a new row lands at
// the end.  A sort field of a builtin type reads into the number and clears the string,
// so 10 follows 9.  The arrival counter is per distinct key, so equal sort fields keep
// read order.
void acr::UpdateSortkey(acr::FRec &rec, float rowid) {
    rec.sortkey.ctype=rec.p_ctype->ctype;
    rec.sortkey.num=0;
    ch_RemoveAll(rec.sortkey.str);
    // update sort key for new record.
    acr::FSsimfile *ssimfile = rec.p_ctype->c_ssimfile;
    if (ssimfile && ssimfile->c_ssimsort) {
        acr::FField *sortfld = acr::ind_field_Find(ssimfile->c_ssimsort->sortfld);
        if (sortfld) {
            rec.sortkey.str = acr::EvalAttr(rec.tuple, *sortfld);
        }
        if (sortfld && sortfld->p_arg->c_bltin) {// numeric check
            double_ReadStrptrMaybe(rec.sortkey.num, rec.sortkey.str);
            ch_RemoveAll(rec.sortkey.str);
        }
    }
    acr::FSortkey &sortkey = acr::ind_sortkey_GetOrCreate(rec.sortkey);
    if (rowid==-1) {
        rowid = sortkey.next_rowid;
    }
    double_Update(sortkey.next_rowid,rowid+1);
    rec.sortkey.rowid = rowid;
}

// -----------------------------------------------------------------------------

// Determine the output file for ctype CTYPE loaded from input file INFILE.  A file
// with flag "STICKY" keeps the record; otherwise the record goes to the ssimfile for
// its type.
static acr::FFile *PickOutfile(acr::FFile &infile, acr::FCtype *ctype) {
    acr::FFile *ret = &infile;
    if (!infile.sticky) {
        acr::FSsimfile *ssimfile = ctype->c_ssimfile;
        if (ssimfile && ssimfile->c_file) {
            ret = ssimfile->c_file;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Create a record from TUPLE with PKEY_ATTR and CTYPE; INSERT inserts, else deletes.
// CMDLINE.REPLACE allows replacing a record; CMDLINE.MERGE merges attributes.
acr::FRec *acr::CreateRec(acr::FFile &file, acr::FCtype *ctype, algo::Tuple &tuple, algo::Attr *pkey_attr, acr::ReadMode read_mode) {
    strptr pkey     = pkey_attr->value;
    acr::FRec *ret  = acr::ind_ctype_rec_Find(*ctype, pkey);
    // Row id for this tuple; -1 if unspecified, to be calculated in UpdateSortkey.
    float rowid   = ret ? ret->sortkey.rowid : -1;
    if (read_mode == acr_ReadMode_acr_select) {
        if (ret) {
            // explicit select
            Rec_Select(*ret);
        }
    } else if (read_mode == acr_ReadMode_acr_delete) {
        if (ret) {
            ret->del = true;
            // select record so that cascade delete picks it up
            Rec_Select(*ret);
        } else {
            _db.report.n_ignore++;
        }
    } else {
        // Take the rowid from the first acr.rowid, which places a record inside an unsorted file,
        // and remove every copy.  acr_dm -rowid appends its merge position to a row read with -rowid.
        algo::Attr *rowid_attr = attr_Find(tuple, "acr.rowid");
        if (rowid_attr) {
            (void)float_ReadStrptrMaybe(rowid, rowid_attr->value);
        }
        while (rowid_attr) {
            attrs_Remove(tuple, attrs_rowid_Get(tuple, *rowid_attr));
            rowid_attr = attr_Find(tuple, "acr.rowid");
        }
        if (read_mode == acr_ReadMode_acr_insert) {// insert of existing record -> ignore
            if (ret && !ret->del) {
                _db.report.n_ignore++;
                return NULL;
            }
        } else if (read_mode == acr_ReadMode_acr_update) {// update of non-existent record -> ignore
            if (!(ret && !ret->del)) {
                _db.report.n_ignore++;
                return NULL;
            }
        }
        if (!ret || ret->del) {
            ctype->n_insert += !file.autoloaded;
        }
        if (!ret) {
            ret             = &acr::rec_Alloc();
            ret->lineno     = file.lineno;
            ret->p_ctype    = ctype;
            ret->p_infile   = &file;
            ret->p_outfile  = PickOutfile(file, ctype);
            ret->pkey       = pkey;
            ret->isnew      = !file.autoloaded;
            (void)acr::rec_XrefMaybe(*ret);
        }
        // save old tuple
        algo::Tuple prev;
        prev.head=ret->tuple.head;
        attrs_Addary(prev,attrs_Getary(ret->tuple));
        // if the record was scheduled for deletion, cancel that!
        ret->del = false;
        ret->tuple.head.value = tuple.head.value;
        // reset existing tuple if replace or insert
        if (read_mode == acr_ReadMode_acr_replace || read_mode == acr_ReadMode_acr_insert) {
            attrs_RemoveAll(ret->tuple);
        }
        // Merge the incoming tuple into the existing tuple.  The incoming tuple may repeat an
        // attribute (a:b a:c), so iterate and merge instead of copying.
        ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
            algo::Attr *attr2=attr_Find(ret->tuple,attr.name);
            if (attr2) {
                attr2->value = attr.value;
            } else {
                attr_Add(ret->tuple,attr.name,attr.value);
            }
        }ind_end;
        // mark record as modified if something changed
        if (!file.autoloaded && !ret->isnew && !Tuple_Eq(prev,ret->tuple)) {
            ret->mod = true;
        }
        UpdateSortkey(*ret,rowid);
    }
    return ret;
}
