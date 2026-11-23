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
// Target: acr_in (exe) -- ACR Input - compute set of ssimfiles or tuples used by a specific target
// Exceptions: yes
// Source: cpp/acr_in/standalone.cpp
//
// The schema rows of a -standalone run.
//
// Say a release ships the data that its programs read, and a tool of that
// release runs acr_in and acr over the same directory as the schema.  The rows
// alone are not enough: acr_in finds a program's tables through its namespace,
// its targets and its input fields, and acr reads a row through its ctype and
// its fields.  Copying the whole schema serves both, and it also ships the
// description of every ctype of the tree, in-memory ones included.
//
// The rows a reader needs are the ones the run itself walked.  So -standalone
// prints, beside the data, the rows of the schema that this run of acr_in
// visited: each selected namespace and target, each input field and the base
// type it reads, every ctype the dependency walk visited with all its fields,
// and the rows of a schema table whose first field is a Pkey naming one of
// those fields, ctypes or ssimfiles.  A table keyed some other way, such as
// dmmeta.cfmt or dmmeta.fconst, gives no row.  A
// schema table is a table of the dmmeta namespace, or one that acr or acr_in
// reads.  A selected program that reads one, acr or ssimfilt for example, gets
// these rows of it and no others.
//

#include "include/algo.h"
#include "include/acr_in.h"


// -----------------------------------------------------------------------------

// Mark FIELD, the ctype that holds it and the ctype it holds for the
// -standalone output.
static void MarkField(acr_in::FField &field) {
    field.standalone = true;
    field.p_ctype->standalone = true;
    field.p_arg->standalone = true;
}

// -----------------------------------------------------------------------------

// Mark the schema tables, and the rows of them that acr_in and acr need to
// compute this run's output again from the output alone.
//
// A schema table is one that acr or acr_in reads.  Each input field of a
// selected namespace is marked with the Base field of the type it holds, since
// that is the path from a program to its table.  Each ctype that the dependency
// walk visited is marked whole, since acr reads every attribute of its rows and
// the walk follows every Pkey of it.  A marked field's argument is marked as a
// ctype row alone.
static void MarkSchema() {
    ind_beg(acr_in::_db_finput_curs, finput, acr_in::_db) {
        acr_in::FSsimfile *ssimfile = acr_in::GetBasetype(*finput.p_field->p_arg)->c_ssimfile;
        if (ssimfile && (finput.p_ns->ns == dmmeta_Ns_ns_acr || finput.p_ns->ns == dmmeta_Ns_ns_acr_in)) {
            ssimfile->schema = true;
        }
        if (finput.p_ns->select) {
            MarkField(*finput.p_field);
            ind_beg(acr_in::ctype_c_field_curs, field, *finput.p_field->p_arg) if (field.reftype == dmmeta_Reftype_reftype_Base) {
                MarkField(field);
            }ind_end;
        }
    }ind_end;
    ind_beg(acr_in::_db_ctype_curs, ctype, acr_in::_db) if (ctype.visit) {
        ind_beg(acr_in::ctype_c_field_curs, field, ctype) {
            MarkField(field);
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Mark the namespace of every marked ctype and target, and every selected
// namespace.
static void MarkNs() {
    ind_beg(acr_in::_db_ctype_curs, ctype, acr_in::_db) if (ctype.standalone) {
        ctype.p_ns->standalone = true;
    }ind_end;
    ind_beg(acr_in::_db_target_curs, target, acr_in::_db) if (target.standalone) {
        target.p_ns->standalone = true;
    }ind_end;
    ind_beg(acr_in::_db_ns_curs, ns, acr_in::_db) if (ns.select) {
        ns.standalone = true;
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when SSIMFILE is a schema table: a table of the dmmeta namespace, or
// one that acr or acr_in reads.
static bool SchemaTableQ(acr_in::FSsimfile &ssimfile) {
    return ssimfile.schema || ssimfile.p_ctype->p_ns->ns == dmmeta_Ns_ns_dmmeta;
}

// -----------------------------------------------------------------------------

// Mark the schema row that KEY names in the schema table PARENT, when it is a
// namespace, a target, a ctype, a field or a ssimfile.  A ssimfile marks its
// ctype too, since its row names it.
static void MarkKey(acr_in::FSsimfile &parent, algo::strptr key) {
    acr_in::FField *field = parent.ssimfile == dmmeta_Ssimfile_ssimfile_dmmeta_field ? acr_in::ind_field_Find(key) : NULL;
    acr_in::FCtype *ctype = parent.ssimfile == dmmeta_Ssimfile_ssimfile_dmmeta_ctype ? acr_in::ind_ctype_Find(key) : NULL;
    acr_in::FNs *ns = parent.ssimfile == dmmeta_Ssimfile_ssimfile_dmmeta_ns ? acr_in::ind_ns_Find(key) : NULL;
    acr_in::FTarget *target = parent.ssimfile == dmmeta_Ssimfile_ssimfile_dev_target ? acr_in::ind_target_Find(key) : NULL;
    acr_in::FSsimfile *ssimfile = parent.ssimfile == dmmeta_Ssimfile_ssimfile_dmmeta_ssimfile ? acr_in::ind_ssimfile_Find(key) : NULL;
    if (field) {
        MarkField(*field);
    }
    if (ctype) {
        ctype->standalone = true;
    }
    if (ns) {
        ns->standalone = true;
    }
    if (target) {
        target->standalone = true;
    }
    if (ssimfile) {
        ssimfile->standalone = true;
        ssimfile->p_ctype->standalone = true;
    }
}

// -----------------------------------------------------------------------------

// Mark the schema rows that the data rows of a selected program name, where the
// program reads the named table as well.
//
// Say ssimfilt reads dev.unstablefld, whose rows name fields of programs this
// run does not select, and it reads dmmeta.field too.  It checks each name as
// it loads the row, and a field that the output leaves out stops it.  A program
// that reads gendb.msg and no dmmeta.ctype checks nothing of the kind, so its
// rows mark nothing, and the ctypes they name stay out of the output.  So acr
// -check over a -standalone directory reports those names as dangling, while
// every selected program reads the directory as it reads the tree.
static void MarkReference() {
    ind_beg(acr_in::_db_nsssimfile_curs, nsssimfile, acr_in::_db) if (nsssimfile.p_ns->select && !SchemaTableQ(*nsssimfile.p_ssimfile)) {
        ind_beg(acr_in::ctype_c_field_curs, field, *nsssimfile.p_ssimfile->p_ctype) {
            acr_in::FSsimfile *parent = field.reftype == dmmeta_Reftype_reftype_Pkey ? field.p_arg->c_ssimfile : NULL;
            if (parent && SchemaTableQ(*parent)
                && acr_in::ind_nsssimfile_Find(tempstr() << nsssimfile.p_ns->ns << "/" << parent->ssimfile)) {
                field.markref = true;
            }
        }ind_end;
    }ind_end;
    ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) if (zd_select_InLlistQ(tuple)) {
        algo::Tuple row;
        bool parsed = false;
        ind_beg(acr_in::ctype_c_field_curs, field, *tuple.p_ctype) if (field.markref) {
            if (!parsed) {
                parsed = algo::Tuple_ReadStrptrMaybe(row, tuple.str);
            }
            MarkKey(*field.p_arg->c_ssimfile, acr_in::EvalAttr(row, field));
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when a row of a table keyed by KEYFIELD, whose key is KEY, describes a
// marked field, a marked ctype or the ssimfile of a ctype the walk visited.  A
// table keyed by anything else describes no part of the output.
static bool StandaloneKeyQ(acr_in::FField &keyfield, algo::strptr key) {
    bool ret = false;
    acr_in::FSsimfile *parent = keyfield.reftype == dmmeta_Reftype_reftype_Pkey ? keyfield.p_arg->c_ssimfile : NULL;
    algo::strptr parentname = parent ? algo::strptr(parent->ssimfile) : algo::strptr();
    if (parentname == dmmeta_Ssimfile_ssimfile_dmmeta_field) {
        acr_in::FField *field = acr_in::ind_field_Find(key);
        ret = field && field->standalone;
    } else if (parentname == dmmeta_Ssimfile_ssimfile_dmmeta_ctype) {
        acr_in::FCtype *ctype = acr_in::ind_ctype_Find(key);
        ret = ctype && ctype->standalone;
    } else if (parentname == dmmeta_Ssimfile_ssimfile_dmmeta_ssimfile) {
        acr_in::FSsimfile *ssimfile = acr_in::ind_ssimfile_Find(key);
        ret = ssimfile && ssimfile->p_ctype->visit;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Print the rows of SSIMFILE, a schema table keyed by another table's row, that
// describe a marked field, ctype or ssimfile.  The rows come from the -schema
// directory, as the rest of the schema does.
static void PrintKeyedRow(acr_in::FSsimfile &ssimfile) {
    acr_in::FField *keyfield = acr_in::c_field_Find(*ssimfile.p_ctype, 0);
    if (keyfield) {
        algo_lib::MmapFile fmap;
        algo_lib::MmapFile_Load(fmap, algo::SsimFname(acr_in::_db.cmdline.schema, ssimfile.ssimfile));
        ind_beg(algo::Line_curs, line, fmap.text) {
            algo::Tuple tuple;
            if (algo::Tuple_ReadStrptrMaybe(tuple, line) && attrs_N(tuple) > 0
                && StandaloneKeyQ(*keyfield, attrs_qFind(tuple, 0).value)) {
                prlog(line);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Print the schema rows that a reader of this run's output needs, so the output
// written to a directory serves acr_in and acr as both -in and -schema, and
// withdraw the rows of the schema tables from the data this run prints.
//
// The tables keyed by their own rows come from acr_in's tables: the selected
// namespaces and targets and the dependencies among them, the marked ctypes and
// fields, the ssimfiles of the visited ctypes and the dispatch signatures of the
// selected namespaces.  The schema tables keyed by another table's row, such as
// the input fields and the substrings, are copied from the -schema directory,
// when acr or acr_in reads them or a selected program does.
void acr_in::Main_Standalone() {
    MarkSchema();
    MarkReference();
    MarkNs();
    ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) if (SchemaTableQ(*tuple.p_ctype->c_ssimfile)) {
        acr_in::zd_select_Remove(tuple);
    }ind_end;
    ind_beg(acr_in::_db_ns_curs, ns, acr_in::_db) if (ns.standalone) {
        dmmeta::Ns out;
        ns_CopyOut(ns, out);
        prlog(out);
    }ind_end;
    ind_beg(acr_in::_db_target_curs, target, acr_in::_db) if (zd_targ_visit_InLlistQ(target) || target.standalone) {
        dev::Target out;
        target_CopyOut(target, out);
        prlog(out);
        ind_beg(acr_in::target_c_targdep_curs, targdep, target) if (zd_targ_visit_InLlistQ(*targdep.p_parent)) {
            dev::Targdep dep;
            targdep_CopyOut(targdep, dep);
            prlog(dep);
        }ind_end;
    }ind_end;
    ind_beg(acr_in::_db_ctype_curs, ctype, acr_in::_db) if (ctype.standalone) {
        dmmeta::Ctype out;
        ctype_CopyOut(ctype, out);
        prlog(out);
    }ind_end;
    ind_beg(acr_in::_db_field_curs, field, acr_in::_db) if (field.standalone) {
        dmmeta::Field out;
        field_CopyOut(field, out);
        prlog(out);
    }ind_end;
    ind_beg(acr_in::_db_ssimfile_curs, ssimfile, acr_in::_db) if (ssimfile.p_ctype->visit || ssimfile.standalone) {
        dmmeta::Ssimfile out;
        ssimfile_CopyOut(ssimfile, out);
        prlog(out);
    }ind_end;
    ind_beg(acr_in::_db_dispsig_curs, dispsig, acr_in::_db) if (dispsig.p_ns->select) {
        gendb::Dispsig out;
        dispsig_CopyOut(dispsig, out);
        prlog(out);
    }ind_end;
    ind_beg(acr_in::_db_ssimfile_curs, ssimfile, acr_in::_db) if (ssimfile.schema || (ssimfile.is_finput && SchemaTableQ(ssimfile))) {
        PrintKeyedRow(ssimfile);
    }ind_end;
}
