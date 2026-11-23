// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/amc/checkxref.cpp -- X-reference checker
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

// An xref of a deletable ctype states both lifetimes in a dmmeta.cascdel row
static void CheckXref_Needcascdel(amc::FXref &xref) {
    if (xref.p_field->reftype != dmmeta_Reftype_reftype_Upptr
        && xref.p_field->reftype != dmmeta_Reftype_reftype_Count
        && CanDeleteQ(*xref.p_field->p_ctype)
        && !xref.p_field->c_cascdel) {
        prerr("amc.need_cascdel"
              <<Keyval("xref",xref.field)
              <<Keyval("comment","An xref needs a dmmeta.cascdel row; delchild:N keeps the rows when the parent goes"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static void CheckXref_Cascdel(amc::FXref &xref) {
    int ninst =0;
    // a field of dispatch type deletes its member through the member's pool (Field.Cascdel)
    ind_beg(amc::ctype_zd_access_curs,access,*xref.p_field->p_arg) if (!DispRefQ(*xref.p_field)) {
        ninst += access.p_reftype->isval || access.reftype == dmmeta_Reftype_reftype_Val;
    }ind_end;
    if (ninst > 1) {
        prerr("amc.too_many_inst"
              <<Keyval("field",xref.field)
              <<Keyval("comment","Unclear which instance of field to delete on cascdel"));
        ind_beg(amc::ctype_zd_access_curs,access,*xref.p_field->p_arg) if (access.p_reftype->isval) {
            prerr("#  "
                  <<Keyval("field",access.field)
                  <<Keyval("comment","Could be this one"));
        }ind_end;
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// True when a row of CHILD's ctype could outlive the PARENT row it points at: some xref
// field of PARENT reaching that ctype has no dmmeta.cascdel row, so nothing states what
// happens to the referrer when its target goes away.  SHOW
// names each such field, which is the fix the caller prints.
//
// Two kinds of field are not candidates.  A field whose cascdel row says delchild:N has
// answered the other way: the two lifetimes are independent by design, as a stream's are from those of
// the names that reach it.  And CHILD itself is never its own cascade: a tree's parent
// pointer, an Upptr whose ctype is also its target, would be asked to cascdel itself,
// which is refused, because a pointer up the hierarchy states where a row belongs and
// taking the row down with its parent is the inverse collection's job.  So the walk looks
// for that inverse, the parent's own child list, and reports it when it is the one left
// undeclared.
static bool HasNoncascdelRefs(amc::FCtype &parent, amc::FField &child, bool show) {
    bool retval=false;
    ind_beg(amc::ctype_c_field_curs,field,parent) {
        bool declared = field.c_cascdel != NULL;
        if (&field != &child && field.p_arg==child.p_ctype && field.c_xref && !declared) {
            if (show) {
                prerr("dmmeta.cascdel"
                      <<Keyval("field",field.field));
            }
            retval=true;
        }
    }ind_end;
    return retval;
}

// -----------------------------------------------------------------------------

static void CheckXref_DanglingUpref(amc::FXref &xref) {
    amc::FField &field     = *xref.p_field;
    amc::FField *xreffld   = GetKeyfld(xref);
    amc::FField *tgtinst = FirstInst(*field.p_arg);
    bool isupptr = xreffld && field.reftype == dmmeta_Reftype_reftype_Upptr;
    if (tgtinst && isupptr && CanDeleteQ(*field.p_arg) && HasNoncascdelRefs(*field.p_arg,field,false)) {
        prerr("amc.dangling_pointer  "
              <<Keyval("field",field.field)
              <<Keyval("target",field.arg)
              <<Keyval("target_inst",tgtinst->field)
              <<Keyval("comment","Upptr reference to a deletable type requires cascdel xrefs"));
        HasNoncascdelRefs(*field.p_arg,field,true);
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static void CheckXref_Xreffld(amc::FXref &xref) {
    amc::FField &field     = *xref.p_field;
    amc::FCtype &ctype     = *field.p_ctype;
    amc::FField *xreffld   = GetKeyfld(xref);
    amc::FField *viafld = GetViafld(xref);
    bool glob2 = field.p_ctype == ctype.p_ns->c_globfld->p_ctype;
    if (glob2 && xreffld) {
        prerr("amc.extra_xreffld"
              <<Keyval("field",xref.field)
              <<Keyval("comment","extraneous xreffld for global xref"));
        algo_lib::_db.exit_code++;
    }
    if (!glob2 && !xreffld) {
        prerr("amc.missing_xreffld"
              <<Keyval("field",xref.field)
              <<Keyval("comment","xreffld is required for non-global xref"));
        algo_lib::_db.exit_code++;
    }
    bool isptr = xreffld && (PtrQ(*xreffld) || DispRefQ(*xreffld));// a dispatch value holds a pointer
    if (!glob2 && isptr && viafld) {
        prerr("amc.badvia"
              <<Keyval("xref",xref.field)
              <<Keyval("xreffld",xreffld->field)
              <<Keyval("comment","Use xreffld instead of xrefvia here"));
        prerr("dmmeta.xreffld"
              <<Keyval("xref",xref.field)
              <<Keyval("field",viafld->field));
        prerr("acr  "
              <<Keyval("dmmeta.xrefvia",xref.field)<<"  -del -write");
        algo_lib::_db.exit_code++;
    }
    if (!glob2 && !isptr && !viafld) {
        prerr("amc.missing_xrefvia  "
              <<Keyval("comment","Xrefvia record must be specified for non-pointer xreffld."));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static void CheckXref_Via(amc::FXref &xref) {
    amc::FField     &field = *xref.p_field;
    amc::FCtype     *parent = xref.p_field->reftype==dmmeta_Reftype_reftype_Upptr ? field.p_arg : field.p_ctype;
    amc::FField *via   = GetViafld(xref);
    // Check that xrefvia's 'via' is an index that can look up xref.p_field->arg, as in
    // dmmeta.xref field:ssim2odb.FSsimfile.p_ctype via:ssim2odb.FDb.ind_ctype/dmmeta.Ssimfile.ctype.
    if (via && via->p_arg != parent) {
        prerr("amc.checkxref_via"
              <<Keyval("xrefvia",xref.field)
              <<Keyval("via_target",via->arg)// potentially reachable ctype
              <<Keyval("needed_target",parent->ctype)
              <<Keyval("comment","Xrefvia index is unrelated"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static bool SsimVolatileQ(amc::FCtype &ctype) {
    return ctype.c_ssimfile && ctype.c_ssimfile->c_ssimvolatile;
}

static void CheckXref_Volatile(amc::FXref &xref) {
    amc::FField     &field = *xref.p_field;
    amc::FCtype     *parent = xref.p_field->reftype==dmmeta_Reftype_reftype_Upptr ? field.p_arg : field.p_ctype;
    amc::FCtype     *child = field.p_ctype == parent ? field.p_arg : field.p_ctype;
    amc::FCtype *baseparent = GetBaseType(*parent,NULL);
    amc::FCtype *basechild = GetBaseType(*child,NULL);
    if (baseparent && basechild && SsimVolatileQ(*baseparent) && basechild->c_ssimfile && !SsimVolatileQ(*basechild)) {
        prerr("amc.checkxref_volatile"
              <<Keyval("xref",xref.field)
              <<Keyval("ssimfile",basechild->c_ssimfile->ssimfile)
              <<Keyval("refers_to",baseparent->c_ssimfile->ssimfile)
              <<Keyval("comment","X-ref dependency error on a table marked ssimvolatile is not allowed"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static void CheckXref_Double(amc::FXref &xref) {
    amc::FField &field = *xref.p_field;
    amc::FNs &ns = *field.p_ctype->p_ns;
    amc::FField *keyfld = GetKeyfld(xref);
    // The only allowed dependency between xrefs must involve Upptr.
    if (keyfld && keyfld->c_xref) {
        bool ok =
            // true x-reference (not a dependency between 2 x-refs from same source)
            (xref.p_field->p_ctype != keyfld->p_ctype)
            // sortxref + upptr
            || (ns.c_nsx && ns.c_nsx->sortxref && keyfld->reftype == dmmeta_Reftype_reftype_Upptr);
        if (!ok) {
            prerr("amc.xref_dependency"
                  <<Keyval("xref",xref.field)
                  <<Keyval("xreffld",keyfld->field)
                  <<Keyval("comment","dependency between xref is not allowed"));
            algo_lib::_db.exit_code++;
        }
    }
}

// -----------------------------------------------------------------------------

static void CheckXref_Impossible(amc::FXref &xref) {
    amc::FField     &field = *xref.p_field;
    // X-refs across namespaces were allowed temporarily and proved a bad idea (Upptr is an
    // exception).
    if (field.reftype != dmmeta_Reftype_reftype_Upptr
        && field.reftype != dmmeta_Reftype_reftype_Ptr
        && !(amc::ns_Get(*field.p_ctype) == amc::ns_Get(*field.p_arg))) {
        prerr("amc.xref_across_namespace"
              <<Keyval("xref",xref.field)
              <<Keyval("comment","xref across namespaces is not supported: parent and child must be in the same ns"));
        algo_lib::_db.exit_code++;
    }
    if (keyfld_Get(xref) == xref.field) {
        prerr("amc.meaningless_key"
              <<Keyval("xref",xref.field)
              <<Keyval("comment","keyfld cannot be the same as the xref itself."));
        algo_lib::_db.exit_code++;
    }
    if (xref.p_field->c_cppfunc) {
        prerr("amc.noxref_cppfunc"
              <<Keyval("xref",xref.field)
              <<Keyval("comment","Xref using cppfunc field is not allowed (unsafe)"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

void amc::gen_check_xref() {
    ind_beg(amc::_db_xref_curs,xref,amc::_db) {
        if (!xref.p_field->p_ctype->p_ns->c_globfld) {
            prerr("amc.missing_glob"
                  <<Keyval("field",xref.field)
                  <<Keyval("comment","namespace is missing a Global field required to process x-refs"));
            algo_lib::_db.exit_code++;
        }
        if (algo_lib::_db.exit_code == 0) {
            CheckXref_Via(xref);
            CheckXref_Volatile(xref);
            CheckXref_Double(xref);
            CheckXref_Impossible(xref);
            if (!DispXrefQ(xref)) {// Disp_CheckRef checks each member's via
                CheckXref_Xreffld(xref);
            }
            if (amc::DelchildQ(*xref.p_field)) {
                CheckXref_Cascdel(xref);
            }
            CheckXref_Needcascdel(xref);
            CheckXref_DanglingUpref(xref);
        }
    }ind_end;
}
