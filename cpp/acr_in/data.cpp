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
// Target: acr_in (exe) -- ACR Input - compute set of ssimfiles or tuples used by a specific target
// Exceptions: yes
// Source: cpp/acr_in/data.cpp
//

#include "include/acr_in.h"

// -----------------------------------------------------------------------------

// Return the value of FIELD in TUPLE, a row of FIELD's ctype.  A field that a
// substring derives is computed from its source attribute.
tempstr acr_in::EvalAttr(algo::Tuple &tuple, acr_in::FField &field) {
    tempstr ret;
    acr_in::FSubstr *substr = field.c_substr;
    if (substr) {
        tempstr val(attr_GetString(tuple, StripNs("",substr->srcfield)));
        ret = Pathcomp(val, substr->expr.value);// ((a=Pathcomp(a,expr) would be an error)
    } else {
        ret = attr_GetString(tuple, name_Get(field));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Transitive closure filter:
// - select all records matching the $related regex, and call their ctypes related;
// - mark as related any table reachable from related ctypes;
// - select all records of related ctypes;
// - select non-related tables in entirety.
static void Main_Related() {
    // select all related records
    algo_lib::Regx regx_related;
    Regx_ReadSql(regx_related, acr_in::_db.cmdline.related, true);
    ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) {
        if (algo_lib::Regx_Match(regx_related, tuple.key)) {
            tuple.p_ctype->related = true;
            tuple.p_ctype->select = true;
            acr_in::zd_related_Insert(*tuple.p_ctype);
            acr_in::zd_select_Insert(tuple);
        }
    }ind_end;

    // Build list of related ctypes (all ctypes derived from initial selection)
    for (acr_in::FCtype *ctype = acr_in::zd_related_First(); ctype; ctype = zd_related_Next(*ctype)) {
        ind_beg(acr_in::ctype_c_ctype_curs, child, *ctype) {
            acr_in::zd_related_Insert(child);
            child.select = true;
            child.related = true;
        }ind_end;
    }

    // select any children of related records
    for (acr_in::FTuple *tuple = acr_in::zd_select_First(); tuple; tuple = zd_select_Next(*tuple)) {
        ind_beg(acr_in::tuple_c_child_curs, child, *tuple) {
            child.p_ctype->select = true;
            acr_in::zd_select_Insert(child);
        }ind_end;
    }

    // Select all records from tables that this algorithm did not mark.
    ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) if (tuple.p_ctype->parent_of_finput && !tuple.p_ctype->related) {
        acr_in::zd_select_Insert(tuple);
    }ind_end;
}

// -----------------------------------------------------------------------------

// True if given field is a pkey
static bool SsimfilePkeyQ(acr_in::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Pkey && field.p_arg->c_ssimfile;
}

// -----------------------------------------------------------------------------

// True if this run reads the rows of SSIMFILE: it is one of the target's inputs, and
// -ssimfile did not reduce it to a listed name.
static bool LoadedQ(acr_in::FSsimfile &ssimfile) {
    return acr_in::zd_ssimfile_InLlistQ(ssimfile) && (ssimfile.is_finput || !ssimfile.listed);
}

// -----------------------------------------------------------------------------

// Link TUPLE to the parent row each of its pkey fields names.  A parent in a table this
// run reads, and absent from it, breaks referential integrity: print
// acr_in.reference_error, set exit code 1, and go on, so that the output stays complete
// and the error lists every such row.  A parent in a table outside the run is no error.
static void VisitParents(acr_in::FTuple &tuple, Tuple &in_tuple, acr_in::FSsimfile &ssimfile) {
    ind_beg(acr_in::ctype_c_field_curs, field, *ssimfile.p_ctype) if (SsimfilePkeyQ(field)) {
        tempstr key;
        key << field.p_arg->c_ssimfile->ssimfile<<":"<<acr_in::EvalAttr(in_tuple,field);
        if (acr_in::FTuple *parent_tuple = acr_in::ind_tuple_Find(key)) {
            acr_in::c_parent_Insert(tuple,*parent_tuple); // Parents
            acr_in::c_child_Insert(*parent_tuple,tuple); // Children
        } else if (LoadedQ(*field.p_arg->c_ssimfile)) {
            algo_lib::_db.exit_code = 1;
            prerr("acr_in.reference_error"
                  <<Keyval("child_key",tuple.key)
                  <<Keyval("field",field.field)
                  <<Keyval("parent_key",key)
                  <<Keyval("comment","Referential integrity check failed"));
        }
    }ind_end;
}

// Load row LINE of SSIMFILE into the tuple table.
// A key that two layers both carry stops the run, and the refusal names the table and
// the key.  ind_tuple is a unique hash, so the second row cannot enter, and a later
// layer overriding an earlier one is a property of the layer set that acr_in does not
// decide.  The caller acts on the key, so the refusal carries it.
static void LoadTuple(acr_in::FSsimfile &ssimfile, strptr line) {
    Tuple in_tuple;
    vrfy(Tuple_ReadStrptrMaybe(in_tuple, line), algo_lib::_db.errtext);
    if (attrs_N(in_tuple)){
        acr_in::FTuple &tuple = acr_in::tuple_Alloc();
        tuple.key           = tempstr()<<in_tuple.head.value<<":"<<attrs_qFind(in_tuple,0).value;
        tuple.str              = line;
        tuple.p_ctype = ssimfile.p_ctype;
        if (!tuple_XrefMaybe(tuple)) {
            prerr("acr_in.duplicate_key"
                  <<Keyval("ssimfile",ssimfile.ssimfile)
                  <<Keyval("key",tuple.key)
                  <<Keyval("comment","two -data_dir layers carry this key, and which one wins is undecided")
                  <<Keyval("hint","drop the row from one layer, or name one -data_dir"));
            vrfy(false, algo_lib::_db.errtext);
        }
    }
}

// -----------------------------------------------------------------------------

// Load into the tuple table the rows of SSIMFILE that the directory DATA_DIR holds.  A
// layer carries only some tables, so an absent file reads as no rows.
static void LoadLayer(acr_in::FSsimfile &ssimfile, algo::strptr data_dir) {
    tempstr fname;
    fname << SsimFname(data_dir, ssimfile.ssimfile);
    algo_lib::MmapFile fmap;
    algo_lib::MmapFile_Load(fmap, fname);
    ind_beg(algo::Line_curs, line, fmap.text) {
        LoadTuple(ssimfile,line);
    }ind_end;
}

// -----------------------------------------------------------------------------

static void MaybeDeselectChildren(acr_in::FTuple &parent) {
    if (!zd_select_InLlistQ(parent)) {
        ind_beg(acr_in::tuple_c_child_curs, child, parent) if (zd_select_InLlistQ(child)) {
            zd_select_Remove(child);
            MaybeDeselectChildren(child);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Create table acr_in::_db.tuple with all tuples to print for this run.
void acr_in::Main_Data() {
    bool dag = ch_N(acr_in::_db.cmdline.related) > 0;

    if (dag) {
        ind_beg(acr_in::_db_zd_ssimfile_curs, ssimfile, acr_in::_db) {
            acr_in::FCtype &ctype = *ssimfile.p_ctype;
            ind_beg(acr_in::ctype_c_field_curs, field, ctype) if (SsimfilePkeyQ(field)) {
                acr_in::c_ctype_Insert(*field.p_arg, ctype); // Children
            }ind_end;
        }ind_end;
    }

    // Load all ssimfiles, and build the database of tuples with parent/child links.  A
    // ssimfile that is only listed (-ssimfile) has its place in the order and no rows.
    ind_beg(acr_in::_db_zd_ssimfile_curs, ssimfile, acr_in::_db) if (ssimfile.is_finput || !ssimfile.listed) {
        ind_beg(command::acr_in_data_dir_curs, data_dir, acr_in::_db.cmdline) {
            LoadLayer(ssimfile,data_dir);
        }ind_end;
    }ind_end;

    // Link each row to its parents once every layer is in, so that a parent later in
    // the load order, or later in its own table, is found.
    if (dag) {
        ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) {
            Tuple in_tuple;
            (void)Tuple_ReadStrptrMaybe(in_tuple, tuple.str);// LoadTuple read it once
            VisitParents(tuple, in_tuple, *tuple.p_ctype->c_ssimfile);
        }ind_end;
    }

    // Perform transitive closure on data using selected algorithm
    if (ch_N(acr_in::_db.cmdline.related) > 0) {
        Main_Related();
    } else {
        // just select all records
        ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) {
            zd_select_Insert(tuple);
        }ind_end;
    }

    // Deselect the children of deselected parents, iterating until none change.
    if (dag) {
        ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) {
            MaybeDeselectChildren(tuple);
        }ind_end;
    }
}
