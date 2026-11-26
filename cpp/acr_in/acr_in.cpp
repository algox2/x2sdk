// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Target: acr_in (exe) -- ACR Input - compute set of ssimfiles or tuples used by a specific target
// Exceptions: yes
// Source: cpp/acr_in/acr_in.cpp
//
// Print the ssim tuples that a specified process wants, or the names of ssim files.

#include "include/acr_in.h"

// -----------------------------------------------------------------------------

// Find or create an nsssimfile entry, ns/ssimfile, the finput relation between ns and
// ssimfile.
acr_in::FNsssimfile &acr_in::ind_nsssimfile_GetOrCreate(algo::strptr ns, algo::strptr ssimfile) {
    tempstr key = tempstr() << ns << "/" << ssimfile;
    acr_in::FNsssimfile *ret = acr_in::ind_nsssimfile_Find(key);
    // create nssimfile entry
    if (!ret) {
        ret = &acr_in::nsssimfile_Alloc();
        ret->nsssimfile = key;
        vrfy_(nsssimfile_XrefMaybe(*ret));
    }
    return *ret;
}

// True for a reverse lookup of namespaces by ssimfile, false for a forward lookup of
// ssimfiles by namespace.
bool acr_in::ReverseLookupQ() {
    return acr_in::_db.cmdline.r.expr != "";
}

// -----------------------------------------------------------------------------

// Populate ns.select: select the namespaces that match the "-ns" argument, then
// extend the selection to all dependent namespaces via targdep.  A -ns that matches no
// namespace is refused: its empty output would read as a program with no inputs, as a
// tree whose package lacks the namespace showed.
static void Main_Ns() {
    // Select initial set of namespaces
    int n_select = 0;
    ind_beg(acr_in::_db_ns_curs, ns, acr_in::_db) {
        ns.select = Regx_Match(acr_in::_db.cmdline.ns, ns.ns);
        n_select += ns.select;
        if (ns.select && ns.c_target) {
            zd_targ_visit_Insert(*ns.c_target);
        }
    }ind_end;
    vrfy(n_select > 0 || acr_in::_db.cmdline.ns.expr == "", tempstr()<<"acr_in.nons"
         <<Keyval("ns",acr_in::_db.cmdline.ns.expr)
         <<Keyval("comment","no namespace of the tree matches -ns; list them with acr dmmeta.ns"));

    // Extend namespace selection to include all dependent targets
    for (acr_in::FTarget *target = acr_in::zd_targ_visit_First(); target; target=zd_targ_visit_Next(*target)) {
        ind_beg(acr_in::target_c_targdep_curs,targdep,*target) {
            acr_in::FTarget *parent = targdep.p_parent;
            if ((parent->p_ns->nstype == dmmeta_Nstype_exe) || (parent->p_ns->nstype == dmmeta_Nstype_lib)) {
                zd_targ_visit_Insert(*parent);
            }
        }ind_end;
    }

    // Select namespaces matching selected targets
    ind_beg(acr_in::_db_target_curs, target, acr_in::_db) if (zd_targ_visit_InLlistQ(target)) {
        if (!target.p_ns->select) {
            verblog("acr_in.ns  select:"<<target.target);
            target.p_ns->select = true;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the base type of CTYPE, the ctype of the ssimfile it is loaded from,
// which its Base field names; a ctype with no Base field is its own base type.
acr_in::FCtype *acr_in::GetBasetype(acr_in::FCtype &ctype) {
    acr_in::FCtype *retval = &ctype;
    ind_beg(acr_in::ctype_c_field_curs,field,ctype) if (field.reftype == dmmeta_Reftype_reftype_Base) {
        retval = field.p_arg;
    }ind_end;
    return retval;
}

// -----------------------------------------------------------------------------

static bool SelectCtypeQ(acr_in::FCtype *ctype) {
    // checkable: include all parents of selected ssimfiles.
    // non-checkable: include only actual inputs.
    bool follow_parent=acr_in::_db.cmdline.checkable
        || ch_N(acr_in::_db.cmdline.related)>0;
    return ctype->c_ssimfile
        && (follow_parent || ctype->c_ssimfile->is_finput || ctype->c_ssimfile->listed)
        && !Regx_Match(acr_in::_db.cmdline.notssimfile, ctype->c_ssimfile->ssimfile);
}

// -----------------------------------------------------------------------------

// Select the ssimfiles that selected namespaces load.  A ssimfile is selected when
// - it is a finput to a selected namespace;
// - it matches the "-r" argument;
// - it matches the "-ssimfile" argument, which names tables a process applies by hand
//   and not through a finput; such a ssimfile is "listed": it takes its place in the
//   order, and its rows are neither loaded nor printed.
// A ssimfile selected as an input is marked "is_finput", and its ctype goes on the
// temporary "zd_todo" list.  That list topologically orders the selected ssimfiles by
// dependence, and fills the global "zd_ssimfile" list in print order.
static void Main_SelectSsimfile() {
    // Select ssimfiles by namespace, or directly via -r.
    ind_beg(acr_in::_db_finput_curs, finput, acr_in::_db) {
        acr_in::FCtype *ctype = acr_in::GetBasetype(*finput.p_field->p_arg);// prefer base
        bool add = finput.p_ns->select || (ctype->c_ssimfile && Regx_Match(acr_in::_db.cmdline.r,ctype->c_ssimfile->ssimfile));
        if (add) {
            if (ctype->c_ssimfile) {
                ctype->c_ssimfile->is_finput = true;
                acr_in::ind_nsssimfile_GetOrCreate(finput.p_ns->ns,ctype->c_ssimfile->ssimfile);
            }
            zd_todo_Insert(*ctype);
        }
    }ind_end;
    ind_beg(acr_in::_db_ssimfile_curs, ssimfile, acr_in::_db) {
        if (Regx_Match(acr_in::_db.cmdline.ssimfile, ssimfile.ssimfile) && ssimfile.p_ctype) {
            ssimfile.listed = true;
            zd_todo_Insert(*ssimfile.p_ctype);
        }
    }ind_end;
    // Topologically sort the ctypes that have ssimfiles.  zd_todo is a stack, and the sort
    // fills the global list zd_ssimfile in dependency order.
    while (acr_in::FCtype *ctype = acr_in::zd_todo_Last()) {
        if (bool_Update(ctype->visit,true)) {
            // A field naming the ctype's own table (a tree, whose row names its parent
            // row) orders nothing; moving the ctype back to the top would put it before
            // the parents pushed ahead of it.
            ind_beg(acr_in::ctype_c_field_curs, field, *ctype) if (field.reftype == dmmeta_Reftype_reftype_Pkey && field.p_arg != ctype) {
                acr_in::zd_todo_Remove(*field.p_arg);
                acr_in::zd_todo_Insert(*field.p_arg);
            }ind_end;
        } else {
            if (SelectCtypeQ(ctype)) {
                ctype->parent_of_finput = true;
                acr_in::zd_ssimfile_Insert(*ctype->c_ssimfile);
            }
            acr_in::zd_todo_Remove(*ctype);
        }
    }
}

// -----------------------------------------------------------------------------

static bool PrintTupleQ(acr_in::FTuple &tuple) {
    bool ret=zd_select_InLlistQ(tuple);
    bool print_all = acr_in::_db.cmdline.checkable;
    if (!print_all) {// restrict
        ret = ret && tuple.p_ctype->c_ssimfile->is_finput;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Propagate nsssimfile entries to all dependents
static void Main_PropagateNsSsimfile() {
    int nold=0;
    do {
        nold=acr_in::nsssimfile_N();
        ind_beg(acr_in::_db_nsssimfile_curs,nsssimfile,acr_in::_db) {
            acr_in::FNs *ns=nsssimfile.p_ns;
            if (ns->c_target) {
                ind_beg(acr_in::target_c_targdep_child_curs,child,*ns->c_target) {
                    acr_in::ind_nsssimfile_GetOrCreate(target_Get(child),ssimfile_Get(nsssimfile));
                }ind_end;
            }
        }ind_end;
    } while (acr_in::nsssimfile_N()>nold);
    // Select additional namespaces only in -r (reverse lookup) mode; otherwise show only
    // the selected ones.
    if (acr_in::ReverseLookupQ()) {
        ind_beg(acr_in::_db_nsssimfile_curs,nsssimfile,acr_in::_db) {
            nsssimfile.p_ns->select=true;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Main output function, in 3 modes: tree mode (both kinds of lookup), ssimfile lookup
// mode (-r), and ns lookup mode (-ns).
static void Main_List() {
    ind_beg(acr_in::_db_zd_ssimfile_curs, ssimfile, acr_in::_db) {
        ind_beg(acr_in::ssimfile_zd_nsssimfile_ssimfile_curs,nsssimfile,ssimfile) {
            nsssimfile.show=true;
        }ind_end;
    }ind_end;
    if (acr_in::_db.cmdline.t) {
        // show tree
        ind_beg(acr_in::_db_ns_curs, ns, acr_in::_db) if (ns.select) {
            int nshow=0;
            ind_beg(acr_in::ns_zd_nsssimfile_ns_curs, nsssimfile, ns) if (nsssimfile.show) {
                nshow++;
            }ind_end;
            if (nshow) {
                prlog(ns.ns<<":");
                ind_beg(acr_in::ns_zd_nsssimfile_ns_curs, nsssimfile, ns) if (nsssimfile.show) {
                    prlog("    dmmeta.ssimfile"
                          <<Keyval("ssimfile",ssimfile_Get(nsssimfile))
                          <<Keyval("ctype",nsssimfile.p_ssimfile->ctype));
                }ind_end;
            }
        }ind_end;
    } else if (acr_in::ReverseLookupQ()) {
        // show list of ns <-> ssimfile pairs
        ind_beg(acr_in::_db_nsssimfile_curs, nsssimfile, acr_in::_db) if (nsssimfile.show) {
            prlog("acr_in.nsssimfile"
                  //<<Keyval("nsssimfile",nsssimfile.nsssimfile)
                  <<Keyval("ns",ns_Get(nsssimfile))
                  <<Keyval("ssimfile",ssimfile_Get(nsssimfile)));
        }ind_end;
    } else {
        // show ssimfiles
        ind_beg(acr_in::_db_zd_ssimfile_curs, ssimfile, acr_in::_db) {
            dmmeta::Ssimfile out;
            ssimfile_CopyOut(ssimfile, out);
            prlog(out);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

void acr_in::Main() {
    // pick reasonable default
    if (!acr_in::_db.cmdline.data && !acr_in::_db.cmdline.list) {
        acr_in::_db.cmdline.list = true;
    }
    // Without -data_dir read the repo's own ssimfiles.  A repeated -data_dir stacks layers;
    // each is searched for every table, so a later layer fills what an earlier one lacks.
    if (data_dir_N(acr_in::_db.cmdline) == 0) {
        data_dir_Alloc(acr_in::_db.cmdline) = "data";
    }
    if (ReverseLookupQ()) {
        acr_in::_db.cmdline.sigcheck=false;
    }
    if (acr_in::_db.cmdline.ns.expr != "" && acr_in::_db.cmdline.r.expr != "") {
        vrfy(0,"acr_in: please choose either [-ns] or -r options, but not both");
    }

    Main_Ns();

    Main_SelectSsimfile();

    // a -standalone run asks which tables each program reads with its libraries
    if (ReverseLookupQ() || acr_in::_db.cmdline.standalone) {
        Main_PropagateNsSsimfile();
    }

    // output dispsigcheck records for all selected namespaces
    if (acr_in::_db.cmdline.sigcheck) {
        ind_beg(acr_in::_db_dispsig_curs, dispsig, acr_in::_db) if (dispsig.p_ns->select) {
            prlog(dmmeta::Dispsigcheck(dispsig.dispsig, dispsig.signature));
        }ind_end;
    }

    // list ssimfiles
    if (acr_in::_db.cmdline.list) {
        Main_List();
    }

    // Build parent/child relationships between ctypes
    if (acr_in::_db.cmdline.data) {
        Main_Data();
    }

    // the schema rows that a reader of this output needs
    if (acr_in::_db.cmdline.standalone) {
        Main_Standalone();
    }

    // print resulting ssim strings
    ind_beg(acr_in::_db_tuple_curs, tuple, acr_in::_db) if (PrintTupleQ(tuple)) {
        prlog(tuple.str);
    }ind_end;
}
