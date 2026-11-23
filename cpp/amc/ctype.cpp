// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Source: cpp/amc/ctype.cpp -- Ctype code generators
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Validate the per-ctype attributes that the generators assume: a global ctype admits no
// ccmp, no chash and no second instance, and minmax requires a raw operator < (builtin,
// extrn ccmp, or genop:Y order:Y ccmp).
void amc::tclass_Ctype() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    // A global ctype has one instance, so comparing or hashing two instances compares the
    // singleton with itself; the generators would emit it silently.
    if (GlobalQ(ctype)) {
        if (ctype.c_ccmp) {
            prerr("amc.ccmp_global"
                  <<Keyval("ccmp",ctype.ctype)
                  <<Keyval("comment","ccmp on a global ctype: there is exactly one instance, nothing to compare"));
            algo_lib::_db.exit_code++;
        }
        if (ctype.c_chash) {
            prerr("amc.chash_global"
                  <<Keyval("chash",ctype.ctype)
                  <<Keyval("comment","chash on a global ctype: there is exactly one instance, nothing to hash"));
            algo_lib::_db.exit_code++;
        }
        // The same collapse makes a second instance unusable: a pooled row of a global ctype would
        // reach field accessors that take no parent and always read the global, so a hash index or
        // sort over the pool would compare the singleton with itself.
        if (zd_inst_N(ctype) != 1) {
            prerr("amc.global_inst"
                  <<Keyval("ctype",ctype.ctype)
                  <<Keyval("n_inst",zd_inst_N(ctype))
                  <<Keyval("comment","a Global instance must be the ctype's only instance: field accessors take no parent and read the global"));
            algo_lib::_db.exit_code++;
        }
    }
    // Min/Max/UpdateMin/UpdateMax compare records with a raw <, which exists for builtins
    // (native operator), for extrn:Y ccmp (user-supplied comparison), and for genop:Y order:Y
    // ccmp (generated operator); any other minmax:Y combination would ship non-compiling code.
    if (ctype.c_ccmp && ctype.c_ccmp->minmax
        && !(ctype.c_bltin || ctype.c_ccmp->extrn || (ctype.c_ccmp->genop && ctype.c_ccmp->order))) {
        prerr("amc.ccmp_minmax"
              <<Keyval("ccmp",ctype.ctype)
              <<Keyval("extrn",(ctype.c_ccmp->extrn ? "Y" : "N"))
              <<Keyval("genop",(ctype.c_ccmp->genop ? "Y" : "N"))
              <<Keyval("order",(ctype.c_ccmp->order ? "Y" : "N"))
              <<Keyval("comment","minmax:Y requires an operator < : a builtin type, extrn:Y, or genop:Y order:Y"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Return the expression that reads one row in index FIELD of ROW (a pointer
// expression), or NULL when the index is empty; return an empty string when
// FIELD's reftype gives no row in O(1) (Thash, Blkhash) or FIELD has accessors only.
static tempstr SelfCascdelFirstExpr(amc::FField &field, strptr row) {
    tempstr ret;
    tempstr name(name_Get(field));
    if (FldfuncQ(field)) {
    } else if (field.reftype == dmmeta_Reftype_reftype_Ptr) {
        ret << row << "->" << name;
    } else if (field.reftype == dmmeta_Reftype_reftype_Ptrary) {
        ret << "(" << row << "->" << name << "_n ? " << row << "->" << name << "_elems[" << row << "->" << name << "_n - 1] : NULL)";
    } else if (field.reftype == dmmeta_Reftype_reftype_Llist
               || field.reftype == dmmeta_Reftype_reftype_Bheap
               || field.reftype == dmmeta_Reftype_reftype_Atree) {
        ret << name << "_First(*" << row << ")";
    }
    return ret;
}

// Return the Upptr field on the child that names its parent row in index FIELD,
// when FIELD is a cascdel index of its own ctype that the subtree loop of
// Ctype.Uninit can walk; else NULL.
static amc::FField *SelfCascdelUpfld(amc::FField &field) {
    amc::FField *ret = NULL;
    amc::FXref *xref = field.c_xref;
    amc::FField *upfld = xref ? xref->p_viafld : NULL;
    bool ok = amc::DelchildQ(field) && field.p_arg == field.p_ctype && upfld
        && upfld == xref->p_keyfld
        && upfld->reftype == dmmeta_Reftype_reftype_Upptr
        && upfld->p_ctype == field.p_ctype && upfld->p_arg == field.p_ctype
        && ch_N(SelfCascdelFirstExpr(field, "row"));
    if (ok) {
        ret = upfld;
    }
    return ret;
}

// Emit into UNINIT, the Uninit of a ctype whose rows hold rows of the same
// ctype through cascdel indexes (lib_json.FNode.c_child, lib_x2.FPath.zd_child),
// a loop that deletes every row under REFNAME deepest first.  The loop steps
// down to a child through any such index, and climbs back through the child's
// Upptr after it deletes a row that holds no child, so the stack stays flat
// whatever the depth and the delete allocates nothing.  The cascdel calls that
// follow delete what the loop left: a child whose Upptr names another row (a Ptr
// set by hand), and the children in indexes with another Upptr or in Thash and
// Blkhash indexes, each with one more stack frame.
// Return true when the loop was emitted.
static bool EmitSelfCascdelLoop(amc::FCtype &ctype, amc::FFunc &uninit, strptr refname) {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField *upfld = NULL;
    amc::FField *delfld = NULL;
    tempstr names;
    tempstr probe;
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        amc::FField *fieldup = SelfCascdelUpfld(field);
        if (fieldup && (!upfld || fieldup == upfld)) {
            upfld = fieldup;
            delfld = delfld ? delfld : &field;
            names << (ch_N(names) ? ", " : "") << name_Get(field);
            probe << "    if (!child) {\n";
            probe << "        child = " << SelfCascdelFirstExpr(field, "row") << ";\n";
            probe << "        if (child && child->" << name_Get(*upfld) << " != row) {\n";
            probe << "            child = NULL;\n";
            probe << "        }\n";
            probe << "    }\n";
        }
    }ind_end;
    if (upfld) {
        Set(R, "$selfnames", names);
        Set(R, "$upname", name_Get(*upfld));
        Set(R, "$refname", refname);
        Set(R, "$Rowtype", ctype.cpp_type);
        Ins(&R, uninit.body, "// Delete the rows under $refname through $selfnames, deepest first, in a loop:");
        Ins(&R, uninit.body, "// the stack stays flat whatever the depth, and the delete allocates nothing.");
        Ins(&R, uninit.body, "for ($Rowtype *row = &$refname; row; ) {");
        Ins(&R, uninit.body, "    $Rowtype *child = NULL;");
        uninit.body << probe;
        Ins(&R, uninit.body, "    if (child) {");
        Ins(&R, uninit.body, "        row = child;");
        Ins(&R, uninit.body, "    } else if (row == &$refname) {");
        Ins(&R, uninit.body, "        row = NULL;");
        Ins(&R, uninit.body, "    } else {");
        Ins(&R, uninit.body, "        $Rowtype *up = row->$upname;");
        Ins(&R, uninit.body, tempstr()<<"        "<<DeleteExpr(*delfld,"*up","*row")<<";");
        Ins(&R, uninit.body, "        row = up;");
        Ins(&R, uninit.body, "    }");
        Ins(&R, uninit.body, "}");
        uninit.inl = false;
    }
    return upfld != NULL;
}

// -----------------------------------------------------------------------------

// Generate the part of UNINIT, the Uninit of child CTYPE, that removes the row from the index
// of XREF.
static void Uninit_Xref(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FXref &xref, amc::FFunc &uninit, amc::FGenXref &frame) {
    amc::FNs &ns = *ctype.p_ns;
    Set(R, "$xrefname", name_Get(xref));
    if (ns.c_globfld && xref.p_field->p_ctype == ns.c_globfld->p_ctype) {
        Ins(&R, uninit.body, "$xrefname_Remove($parname); // remove $name from index $xrefname");
    } else {
        amc::ComputeAccess(R,ctype,xref,uninit,frame,false,Subst(R,"$parname"));
        Ins(&R, uninit.body, "if (p_$parent)  {");
        Ins(&R, uninit.body, "    $xrefname_Remove(*p_$parent, $parname);// remove $name from index $xrefname");
        Ins(&R, uninit.body, "}");
    }
    uninit.inl=false;// the operation isn't fast anyway, so uninline the function
}

// -----------------------------------------------------------------------------

// Generate the de-initialization function, scanning all fields in reverse order: cascdel
// fields, remove the record from all indexes, run user-defined cleanup for all fields, and
// un-init fields (frees memory).
void amc::tfunc_Ctype_Uninit() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FField *inst = FirstInst(ctype);
    if (!ctype.c_cextern) {
        amc::FNs &ns = *ctype.p_ns;
        tempstr refname = amc::Refname(ctype);
        amc::FFunc& uninit = amc::CreateCurFunc(false);
        Ins(&R, uninit.proto, "$Name_Uninit()", false);
        AddProtoArg(uninit, Refto(ctype.cpp_type), refname, !GlobalQ(ctype));
        AddRetval(uninit, "void", "", "");
        uninit.inl = c_field_N(ctype)<10;
        int naction=0;

        // dmmeta.cascdel delparent:Y: a Ptr of another ctype holds this row, and the parent goes
        // with it.  Note the parent while the slot still holds this row, and delete it last, once
        // this row has left every index.  A parent deleting this row clears the slot first
        // (Ptr.Cascdel, Dispref.Cascdel), so the delete stops there.
        cstring delparent;
        ind_beg(amc::ctype_zs_xref_curs, xref, ctype) if (amc::DelparentQ(*xref.p_field)) {
            amc::FField &slot = *xref.p_field;
            amc::FField &upfld = *xref.p_viafld;
            Set(R, "$cascfield", slot.field);
            Set(R, "$Wholetype", slot.p_ctype->cpp_type);
            Set(R, "$var", tempstr()<<"delparent_"<<name_Get(slot));
            Set(R, "$up", tempstr()<<refname<<"."<<name_Get(upfld));
            Set(R, "$slotname", name_Get(slot));
            Ins(&R, uninit.body, "$Wholetype *$var = $up && $up->$slotname == &$parname ? $up : NULL; // dmmeta.cascdel:$cascfield delparent:Y");
            Set(R, "$delete", tempstr()<<name_Get(*FirstInst(*slot.p_ctype))<<"_Delete");
            Ins(&R, delparent, "if ($var) {");
            Ins(&R, delparent, "    $delete(*$var);");
            Ins(&R, delparent, "}");
            uninit.inl = false;
            naction++;
        }ind_end;
        // the same through a field of dispatch type: this row is one of its members, the slot
        // holds this row when the member getter returns it
        ind_beg(amc::ctype_c_dispxref_curs, xref, ctype) if (amc::DelparentQ(*xref.p_field)) {
            amc::FField &slot = *xref.p_field;
            amc::FField &upfld = *amc::DispMemberVia(slot, ctype);
            Set(R, "$cascfield", slot.field);
            Set(R, "$Wholetype", slot.p_ctype->cpp_type);
            Set(R, "$var", tempstr()<<"delparent_"<<name_Get(slot));
            Set(R, "$up", tempstr()<<refname<<"."<<name_Get(upfld));
            Set(R, "$slotname", name_Get(slot));
            Set(R, "$Mname", name_Get(ctype));
            Ins(&R, uninit.body, "$Wholetype *$var = $up && $slotname_Get$Mname(*$up) == &$parname ? $up : NULL; // dmmeta.cascdel:$cascfield delparent:Y");
            Set(R, "$delete", tempstr()<<name_Get(*FirstInst(*slot.p_ctype))<<"_Delete");
            Ins(&R, delparent, "if ($var) {");
            Ins(&R, delparent, "    $delete(*$var);");
            Ins(&R, delparent, "}");
            uninit.inl = false;
            naction++;
        }ind_end;

        // call user-defined cleanup
        rrep_(i, amc::c_field_N(ctype)) {
            amc::FField &field = *c_field_Find(ctype,i);
            if (amc::FindFfunc(field, amcdb_cbtype_Cleanup, true)) {
                Set(R, "$field", field.field);
                Set(R, "$name", name_Get(field));
                Ins(&R, uninit.body, "$name_Cleanup($pararg); // dmmeta.ffunc:$field/Cleanup");
                naction++;
            }
        }

        // rows of this ctype under this row, deepest first
        if (EmitSelfCascdelLoop(ctype, uninit, refname)) {
            naction++;
        }

        // cascdel fields
        rrep_(i, amc::c_field_N(ctype)) {
            amc::FField &field = *amc::c_field_Find(ctype,i);
            if (amc::DelchildQ(field)) {
                Set(R, "$field", field.field);
                Set(R, "$name", name_Get(field));
                Ins(&R, uninit.body, "$name_Cascdel($pararg); // dmmeta.cascdel:$field");
                naction++;
            }
        }

        // remove this record from all indexes
        if (inst && ns.c_globfld) {
            amc::FGenXref frame;
            Set(R, "$inst"  , inst->field);
            Set(R, "$name" , name_Get(*inst));
            ind_beg(amc::ctype_zs_xref_curs, xref, ctype) if (xref.p_field->reftype != dmmeta_Reftype_reftype_Upptr) {
                Uninit_Xref(R, ctype, xref, uninit, frame);
                naction++;
            }ind_end;
            ind_beg(amc::ctype_c_dispxref_curs, xref, ctype) {
                Uninit_Xref(R, ctype, xref, uninit, frame);
                naction++;
            }ind_end;
        }


        // uninit fields (release memory)
        rrep_(i, amc::c_field_N(ctype)) {
            amc::FField &field = *c_field_Find(ctype,i);
            if (amc::FFunc *func = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Uninit"))) {
                if (ch_N(func->body)) {
                    Set(R, "$field", field.field);
                    Set(R, "$comment", field.comment, false);
                    Ins(&R, uninit.body, "");
                    Ins(&R, uninit.body, tempstr()<<"// $field.Uninit ("<<field.reftype<<")  //$comment");
                    uninit.body << func->body;
                    uninit.inl = uninit.inl && func->inl;
                    naction++;
                }
            }
        }

        uninit.body << delparent;

        // Disable the function when nothing was generated, except for FDb.
        if (naction==0 && !GlobalQ(ctype)) {
            uninit.disable=true;
        }
    }
}

// -----------------------------------------------------------------------------

static void CheckSeen(amc::FGenXrefSeen &seen, amc::FXref &xref, amc::FCtype &ctype) {
    // The computed pointer is a function of the path, so check that the cached path is the
    // same.  The key is just a variable name (the xreffld name), but the actual path must be
    // considered: it consists of xreffld and via.
    amc::FField     *xreffld = XrefKeyfld(xref, ctype);
    amc::FField *viafld = GetViafld(xref);
    if (viafld && seen.via != viafld->field) {
        prerr("amc.badvia"
              <<Keyval("field",xref.field)
              <<Keyval("xreffld",strptr(xreffld->field))
              <<Keyval("via1",viafld->field)
              <<Keyval("via2",seen.via)
              <<Keyval("comment","Lookup of same target via 2 different paths is not allowed"));
    }
    if (seen.xreffld != xreffld->field) {
        prerr("amc.badxreffld"
              <<Keyval("field",xref.field)
              <<Keyval("xreffld",xreffld->field)
              <<Keyval("xreffld2",seen.xreffld)
              <<Keyval("comment","Lookup of same target via 2 different paths is not allowed"));
    }
}

// -----------------------------------------------------------------------------

// Generate null-acces check for xref function
static void ComputeAccess_CheckNull(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FXref &xref, amc::FFunc &func, algo::strptr rowname) {
    amc::FField     *xreffld = XrefKeyfld(xref, ctype);
    amc::FField *viafld = GetViafld(xref);
    if (xreffld->reftype == dmmeta_Reftype_reftype_Upptr) {
        Ins(&R, func.body, "if (UNLIKELY(!p_$parent)) {");
        Ins(&R, func.body, "    algo_lib::ResetErrtext() << \"$ns.null_ref  xref:$xrefkey\";");
        Ins(&R, func.body, "    return false;");
        Ins(&R, func.body, "}");
    } else if (viafld) {
        Set(R, "$via",viafld->field);
        Set(R, "$getrow", FieldvalExpr(&ctype, *xreffld, rowname));
        Ins(&R, func.body, "if (UNLIKELY(!p_$parent)) {");
        Ins(&R, func.body, "    algo_lib::ResetErrtext() << \"$ns.bad_xref  index:$via\" << Keyval(\"key\", $getrow);");
        Ins(&R, func.body, "    return false;");
        Ins(&R, func.body, "}");
    } else {
        prerr("amc.xref"
              <<Keyval("field",xref.field)
              <<Keyval("comment","xrefvia required"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// The key field of XREF in child CTYPE: the child's pointer to the parent.  The xref of a
// field of dispatch type has one per member, the member's own Upptr to the parent.
amc::FField *amc::XrefKeyfld(amc::FXref &xref, amc::FCtype &ctype) {
    return DispXrefQ(xref) ? DispMemberVia(*xref.p_field, ctype) : GetKeyfld(xref);
}

// -----------------------------------------------------------------------------

// True when the key field of XREF, the child's pointer to the parent, is of dispatch type.
bool amc::DispViaQ(amc::FXref &xref) {
    amc::FField *keyfld = GetKeyfld(xref);
    return keyfld && DispRefQ(*keyfld);
}

// -----------------------------------------------------------------------------

// Name of the local variable, after p_, that holds the parent of XREF in a function of child
// CTYPE: the key field's name, and for a key field of dispatch type the parent ctype's name
// too, since one such key field reaches parents of several types.
tempstr amc::XrefParentVar(amc::FXref &xref, amc::FCtype &ctype) {
    amc::FField *keyfld = XrefKeyfld(xref, ctype);
    amc::FCtype *parentrow = xref.p_field->p_ctype == &ctype ? xref.p_field->p_arg : xref.p_field->p_ctype;
    tempstr ret(keyfld ? strptr(name_Get(*keyfld)) : strptr());
    if (DispViaQ(xref)) {
        ret << "_" << name_Get(*parentrow);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Introduce a local variable that points to the parent side of XREF by evaluating the path
// given by the xref, xreffld and xrefvia records.
bool amc::ComputeAccess(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FXref &xref, amc::FFunc &func, amc::FGenXref &frame, bool check_null, algo::strptr rowname) {
    bool retval=false;
    amc::FField *keyfld = XrefKeyfld(xref, ctype);
    amc::FField *viafld = GetViafld(xref);
    if (keyfld) {
        amc::FCtype          *parentrow = xref.p_field->p_ctype == &ctype ? xref.p_field->p_arg : xref.p_field->p_ctype;
        dmmeta::FieldPkey xreffldname(XrefParentVar(xref, ctype));
        dmmeta::FieldPkey via(viafld ? strptr(viafld->field) : strptr());
        Set(R, "$parent", xreffldname);
        if (DispViaQ(xref)) {
            // a via of dispatch type reaches this parent only when it holds a member of this type
            Set(R, "$access", tempstr() << ns_Get(*keyfld->p_ctype) << "::" << name_Get(*keyfld) << "_Get" << name_Get(*parentrow) << "(" << rowname << ")");
        } else {
            Set(R, "$access", FieldvalExpr(&ctype, *keyfld, rowname));// execute early to allow more error checking
        }
        amc::FGenXrefSeen *seen = ind_seen_Find(frame,xreffldname);
        if (seen) {
            CheckSeen(*seen,xref,ctype);
        }
        if (!seen && !(xref.p_field->p_ctype == ctype.p_ns->c_globfld->p_ctype)) {// ignore global xrefs
            seen = &seen_Alloc(frame);
            seen->value = xreffldname;
            seen->via = via;
            seen->xreffld = keyfld->field;
            ind_seen_InsertMaybe(frame,*seen_Last(frame));
            if (!(keyfld->reftype == dmmeta_Reftype_reftype_Ptr || keyfld->reftype == dmmeta_Reftype_reftype_Upptr || DispRefQ(*keyfld))) {
                vrfy(viafld,"Missing xrefvia");
                Set(R, "$xrefvia", tempstr() << ns_Get(*viafld->p_ctype) << "::" << name_Get(*viafld));
                Set(R, "$access", "$xrefvia_Find($access)");
            }
            Set(R, "$ParType", parentrow->cpp_type);
            Ins(&R, func.body, "$ParType* p_$parent = $access;");
            if (check_null && !DispViaQ(xref)) {
                ComputeAccess_CheckNull(R,ctype,xref,func,rowname);
            }
            retval=true;
        }
    } else {
        Set(R,"$parent","");
    }
    return retval;
}

static bool ProcessXrefQ(amc::FXref &xref, int iter, bool sort_xrefs) {
    // If xrefs are sorted, process upptrs on the first iteration; otherwise process all fields
    // on the first iteration.
    return sort_xrefs ? (xref.p_field->reftype == dmmeta_Reftype_reftype_Upptr)==1-iter
        : iter==0;
}

// -----------------------------------------------------------------------------

// Generate the part of XREFMAYBE, the XrefMaybe of child CTYPE, that inserts the row into
// the index of XREF.
static void XrefMaybe_Xref(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FXref &xref, amc::FFunc &xrefmaybe, amc::FGenXref &frame) {
    amc::FNs &ns = *ctype.p_ns;
    amc::FField *keyfld = amc::XrefKeyfld(xref, ctype);
    bool upptr = xref.p_field->reftype == dmmeta_Reftype_reftype_Upptr;
    Set(R, "$xrefname", name_Get(xref));
    Set(R, "$xrefkey", xref.field);
    Set(R, "$ns"  , ns.ns);
    ComputeAccess(R,ctype,xref,xrefmaybe,frame,true,"row");
    // a NULL parent through a via of dispatch type is a parent of another type: skip it
    Set(R, "$inscond", DispViaQ(xref) ? tempstr() << "p_" << XrefParentVar(xref, ctype) << " && (" << xref.inscond.value << ")" : tempstr() << xref.inscond.value);
    bool glob2 = xref.p_field->p_ctype == ns.c_globfld->p_ctype;
    Set(R, "$thisparname", glob2 || !keyfld ? strptr() : strptr(tempstr() << "*p_"<<XrefParentVar(xref, ctype)));
    if (upptr) {
        Ins(&R, xrefmaybe.body    , "// $name: save pointer to $parent");
    } else {
        Ins(&R, xrefmaybe.body    , "// insert $name into index $xrefname");
    }
    Ins(&R, xrefmaybe.body    , "if ($inscond) { // user-defined insert condition");
    // check if reftype has an InsertMaybe function that checks for duplicates
    if (xref.p_field->reftype == dmmeta_Reftype_reftype_Thash || xref.p_field->reftype == dmmeta_Reftype_reftype_Blkhash || xref.p_field->reftype == dmmeta_Reftype_reftype_Ptr || DispRefQ(*xref.p_field)) {
        Ins(&R, xrefmaybe.body, "    bool success = $xrefname_InsertMaybe($thisparname, row);");
        Ins(&R, xrefmaybe.body, "    if (UNLIKELY(!success)) {");
        Ins(&R, xrefmaybe.body, "        ch_RemoveAll(algo_lib::_db.errtext);");
        Ins(&R, xrefmaybe.body, "        algo_lib::_db.errtext << \"$ns.duplicate_key  xref:$xrefkey\"; // check for duplicate key");
        Ins(&R, xrefmaybe.body, "        return false;");
        Ins(&R, xrefmaybe.body, "    }");
    } else if (upptr) {
        Ins(&R, xrefmaybe.body, "    row.$xrefname = p_$parent;");
    } else {
        Ins(&R, xrefmaybe.body, "    $xrefname_Insert($thisparname, row);");
    }
    Ins(&R, xrefmaybe.body    , "}");
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_XrefMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FNs &ns = *ctype.p_ns;

    if (FirstInst(ctype) && ns.c_globfld) {
        amc::FField &inst = *FirstInst(ctype);
        amc::FGenXref frame;
        Set(R, "$inst"  , inst.field);
        Set(R, "$name" , name_Get(inst));
        // xref function for parent field??
        amc::FFunc& xrefmaybe = amc::ind_func_GetOrCreate(Subst(R,"$inst.XrefMaybe"));
        Ins(&R, xrefmaybe.comment, "Insert row into all appropriate indices. If error occurs, store error");
        Ins(&R, xrefmaybe.comment, "in algo_lib::_db.errtext and return false. Caller must Delete or Unref such row.");
        AddRetval(xrefmaybe, "bool", "retval", "true");
        if (!GlobalQ(ctype)) {
            Ins(&R, xrefmaybe.body , "(void)row;");
        }
        Ins(&R, xrefmaybe.proto, (GlobalQ(ctype) ? "$name_XrefMaybe()" : "$name_XrefMaybe($Partype &row)"), false);
        bool sort_xrefs = ns.c_nsx && ns.c_nsx->sortxref;

        frep_(iter,2) {
            ind_beg(amc::ctype_zs_xref_curs, xref, ctype) if (xref.inscond.value != "false" && ProcessXrefQ(xref,iter,sort_xrefs)) {
                XrefMaybe_Xref(R, ctype, xref, xrefmaybe, frame);
            }ind_end;
            ind_beg(amc::ctype_c_dispxref_curs, xref, ctype) if (xref.inscond.value != "false" && ProcessXrefQ(xref,iter,sort_xrefs)) {
                XrefMaybe_Xref(R, ctype, xref, xrefmaybe, frame);
            }ind_end;
        }
        if (!GlobalQ(ctype)) {
            amc::AddFcondXrefMaybeBody(xrefmaybe, ctype);
        }
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_Unref() {
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_Hash() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FNs &ns = *ctype.p_ns;

    if (ctype.c_chash && ctype.c_chash->hashtype != dmmeta_Hashtype_hashtype_Linear) {
        vrfy(zd_varlenfld_EmptyQ(ctype),tempstr()<< "hash function of varlength records is not supported ("<<ctype.ctype<<")");
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype,true));
        ns.nhash++;

        amc::FFunc& hash = amc::CreateCurFunc();
        Ins(&R, hash.ret  , "u32", false);
        Ins(&R, hash.proto, "$Name_Hash(u32 prev, $ByvalArgtype rhs)", false);
        hash.extrn = ctype.c_chash->hashtype == dmmeta_Hashtype_hashtype_Extern;
        hash.inl = c_datafld_N(ctype) < 5;
        if (ctype.c_bltin) {
            vrfy(ctype.c_csize, tempstr()<<"csize record missing for bltin "<<ctype.ctype);
            Ins(&R, hash.body, "prev = algo::CRC32Step(prev, reinterpret_cast<const u8*>(&rhs), sizeof(rhs));");
        } else {
            ind_beg(amc::ctype_c_field_curs, field, ctype) {
                Set(R, "$name", name_Get(field));
                Set(R, "$Fldtype", name_Get(*field.p_arg));
                if (PadQ(field)) {
                } else if (FldfuncQ(field)) {
                } else if (field.c_smallstr) {
                    // Hash the valid characters only, so changing the string representation (leftpad to
                    // rightpad, RspaceStr10 to RspaceStr20) leaves the hash unchanged.
                    hash.inl=false;
                    Ins(&R, hash.body, "algo::strptr $name_strptr = $name_Getary(rhs);");
                    Ins(&R, hash.body, "prev = ::strptr_Hash(prev, $name_strptr);");
                } else if (field.reftype == dmmeta_Reftype_reftype_Ptr) {
                    Ins(&R, hash.body, "prev = u64_Hash(prev, u64(rhs.$name));");
                } else if (field.reftype == dmmeta_Reftype_reftype_Tary) {
                    if (field.p_arg->c_bltin && field.p_arg->c_csize && field.p_arg->c_csize->size < 8) {
                        // Hash builtin types as strings.  An array of 2 u32s does not hash to the same value as two
                        // u32 fields, and nothing expects it to.  For types over 8 bytes, computing element by
                        // element is better.
                        Ins(&R, hash.body, "prev = strptr_Hash(prev, algo::strptr((char*)rhs.$name_elems,rhs.$name_n));");
                    } else {
                        Ins(&R, hash.body, "ind_beg($Parname_$name_curs,elem,($Partype&)rhs) {");
                        Ins(&R, hash.body, "    prev = $Fldtype_Hash(prev,elem);");
                        Ins(&R, hash.body, "}ind_end;");
                    }
                } else if (field.reftype == dmmeta_Reftype_reftype_Upptr) {
                    Ins(&R, hash.body, "prev = u64_Hash(prev, u64(rhs.$name));");
                } else if (FixaryQ(field)) {
                    Set(R, "$width", tempstr() << WidthMin(field));
                    Ins(&R, hash.body, "frep_(i,$width) prev = $Fldtype_Hash(prev, rhs.$name_elems[i]);");
                } else if (ValQ(field)) {
                    Set(R, "$Fldtype", name_Get(*field.p_arg));
                    Set(R, "$gethashfld", FieldvalExpr(&ctype, field,"rhs"));
                    Ins(&R, hash.body, tempstr()<<"prev = $Fldtype_Hash(prev, $gethashfld);");
                }
            }ind_end;
        }
        Ins(&R, hash.body, "return prev;");
    }
}

// Comparison function for the ctype.  Equality is a property of a field as well as of a
// type: the same field (algo.Smallstr100) can be made case-insensitive for comparison within
// some ctype.  So the Cmp function for a ctype does not call out to the field type's own
// function.
void amc::tfunc_Ctype_Cmp() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp) {
        vrfy(zd_varlenfld_EmptyQ(ctype),tempstr()<< "comparison function of varlength records is not supported ("<<ctype.ctype<<")");
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));

        amc::FFunc& cmp = amc::CreateCurFunc();
        Ins(&R, cmp.ret  , "i32", false);
        Ins(&R, cmp.proto, "$Name_Cmp($ByvalArgtype lhs, $ByvalArgtype rhs)", false);
        cmp.extrn = ctype.c_ccmp->extrn;
        cmp.inl = c_datafld_N(ctype) < 4;
        AddRetval(cmp, "i32", "retval", "0");
        if (cmp.extrn) {
        } else if (ctype.c_bltin) {
            Ins(&R, cmp.body, "retval = lhs<rhs ? -1 : lhs>rhs;");
        } else {
            bool need_test = false;
            ind_beg(amc::ctype_c_datafld_curs, field,ctype) {
                tempstr test;
                if (PadQ(field)) {
                } else if (amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Cmp"))) {// check field-spsecific compare
                    Set(R, "$name", name_Get(field));
                    Ins(&R, test    , "retval = $name_Cmp(lhs,rhs);");
                } else if (field.reftype == dmmeta_Reftype_reftype_Upptr || field.reftype == dmmeta_Reftype_reftype_Ptr) {// default for pointers
                    Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
                    Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
                    Set(R, "$Fldtype", field.p_arg->cpp_type);
                    Ins(&R, test, "retval = u64_Cmp((u64)(void*)$a_val, (u64)(void*)$b_val);");
                } else if (field.reftype == dmmeta_Reftype_reftype_Smallstr) {// default for small strings
                    Set(R, "$name", name_Get(field));
                    Ins(&R, test, "retval = algo::strptr_Cmp($name_Getary(lhs), $name_Getary(rhs));");
                } else if (field.reftype == dmmeta_Reftype_reftype_Base) {
                    // base fields have been already copied over
                } else if (field.p_arg->c_ccmp) {// type-specific compare
                    Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
                    Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
                    Set(R, "$Fldtype", field.p_arg->cpp_type);
                    Ins(&R, test, "retval = $Fldtype_Cmp($a_val, $b_val);");
                } else {
                    prerr("amc.bad_cmp"
                          <<Keyval("field",field.field)
                          <<Keyval("offending_type",field.arg)
                          <<Keyval("comment","No comparison function defined for offending type"));
                    algo_lib::_db.exit_code=1;
                }
                if (ch_N(test) > 0) {
                    if (need_test) {
                        Ins(&R, cmp.body, "if (retval != 0) {");
                        Ins(&R, cmp.body, "    return retval;");
                        Ins(&R, cmp.body, "}");
                    }
                    cmp.body << test;
                    need_test = true;
                }
            }ind_end;
        }
    }
}

static void Ctype_Lt_SingleField(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FFunc &oplt) {
    ind_beg(amc::ctype_c_datafld_curs, field,ctype) {
        if (PadQ(field)) {
        } else if (amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Lt"))) {// check field-spsecific compare
            Set(R, "$name", name_Get(field));
            Ins(&R, oplt.body    , "return $name_Lt(lhs,rhs);");
        } else if (amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Cmp"))) {// check field-spsecific compare
            Set(R, "$name", name_Get(field));
            Ins(&R, oplt.body    , "return $name_Cmp(lhs,rhs) < 0;");
        } else if (field.reftype == dmmeta_Reftype_reftype_Upptr || field.reftype == dmmeta_Reftype_reftype_Ptr) {// default for pointers
            Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
            Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
            Set(R, "$Fldtype", field.p_arg->cpp_type);
            Ins(&R, oplt.body, "return (u64)(void*)$a_val < (u64)(void*)$b_val;");
        } else if (field.reftype == dmmeta_Reftype_reftype_Smallstr) {// default for small strings
            Set(R, "$name", name_Get(field));
            Ins(&R, oplt.body, "return algo::strptr_Lt($name_Getary(lhs), $name_Getary(rhs));");
        } else if (field.p_arg->c_ccmp) {// type-specific compare
            Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
            Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
            Set(R, "$Fldtype", field.p_arg->cpp_type);
            if (field.p_arg->c_ccmp->order) {
                Ins(&R, oplt.body, "return $Fldtype_Lt($a_val, $b_val);");
            } else {// order:N generates Cmp but no Lt
                Ins(&R, oplt.body, "return $Fldtype_Cmp($a_val, $b_val) < 0;");
            }
        } else {
            prerr("amc.bad_cmp"
                  <<Keyval("field",field.field)
                  <<Keyval("offending_type",field.arg)
                  <<Keyval("comment","No comparison function defined for offending type"));
            algo_lib::_db.exit_code=1;
        }
    }ind_end;
}

// Less-than function for ctype
void amc::tfunc_Ctype_Lt() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;

    if (ctype.c_ccmp && ctype.c_ccmp->order) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        Set(R, "$Name", name_Get(ctype));

        amc::FFunc& oplt = amc::CreateCurFunc();
        Ins(&R, oplt.ret  , "bool", false);
        Ins(&R, oplt.proto, "$Name_Lt($ByvalArgtype lhs, $ByvalArgtype rhs)", false);
        oplt.extrn = ctype.c_ccmp->extrn;
        oplt.inl = true;
        if (oplt.extrn) {
        } else if (ctype.c_bltin) {
            Ins(&R, oplt.body    , "return lhs < rhs;");
        } else if (c_datafld_N(ctype) == 1) { // special case -- single field.
            // Lt is faster than Cmp with one field.  With more than one field the advantage goes away,
            // because if a.x is not less than b.x, the code must check a.x==b.x before the next field.
            // So with several fields, revert to the generic Cmp.
            Ctype_Lt_SingleField(R,ctype,oplt);
        } else {
            Ins(&R, oplt.body    , "return $Name_Cmp(lhs,rhs) < 0;");
        }
    }
}

void amc::tfunc_Ctype_Init() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;

    tempstr text;
    bool glob = GlobalQ(ctype);
    ch_RemoveAll(text);
    bool inl = true;
    int nfield = 0;
    ind_beg(amc::ctype_c_field_curs, field,ctype) {
        nfield += field.reftype != dmmeta_Reftype_reftype_Base;
        if (amc::FFunc *func = amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Init"))) {
            if (ch_N(func->body)) {
                text << func->body;
                inl = inl && func->inl;
            }
        }
        if (amc::FindFfunc(field, amcdb_cbtype_Userinit, true)) {
            Set(R, "$field", field.field);
            if (field.reftype == dmmeta_Reftype_reftype_Global) {
                Ins(&R, text, "Userinit($pararg); // dmmeta.ffunc:$field/Userinit");
            } else {
                Set(R, "$name", name_Get(field));
                Ins(&R, text, "$name_Userinit($pararg); // dmmeta.ffunc:$field/Userinit");
            }
        }
    }ind_end;

    if (glob) {
        Ins(&R, text, "");
        Ins(&R, text, "$ns::InitReflection();");
        inl = false;
    }

    if (ch_N(text)) {
        amc::FFunc& init = *amc::init_GetOrCreate(ctype);
        text << init.body; // there may be something already
        init.body = text;  // put it after own init
        init.inl = inl && nfield < 10;
    }
}

void amc::tfunc_Ctype_Update() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->order) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "bool", false);
        Ins(&R, func.proto, "$Name_Update($Partype &lhs, $ByvalArgtype rhs)", false);
        Ins(&R, func.body, "bool ret = !$Name_Eq(lhs, rhs); // compare values");
        Ins(&R, func.body, "if (ret) {");
        Ins(&R, func.body, "    lhs = rhs; // update");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "return ret;");
    }
}

void amc::tfunc_Ctype_Min() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->minmax) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "$Partype", false);
        Ins(&R, func.proto, "$Name_Min($ByvalArgtype lhs, $ByvalArgtype rhs)", false);
        Ins(&R, func.body, "return lhs < rhs ? lhs : rhs;");
    }
}

void amc::tfunc_Ctype_Max() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->minmax) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "$Partype", false);
        Ins(&R, func.proto, "$Name_Max($ByvalArgtype lhs, $ByvalArgtype rhs)", false);
        Ins(&R, func.body, "return rhs < lhs ? lhs : rhs;");
    }
}

void amc::tfunc_Ctype_UpdateMin() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->minmax) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "bool", false);
        Ins(&R, func.proto, "$Name_UpdateMin($Partype &lhs, $ByvalArgtype rhs)", false);
        Ins(&R, func.body, "bool retval = rhs < lhs;");
        Ins(&R, func.body, "if (retval) {");
        Ins(&R, func.body, "    lhs = rhs;");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "return retval;");
    }
}

void amc::tfunc_Ctype_UpdateMax() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->minmax) {
        Set(R, "$ByvalArgtype", ByvalArgtype(ctype));
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.ret  , "bool", false);
        Ins(&R, func.proto, "$Name_UpdateMax($Partype &lhs, $ByvalArgtype rhs)", false);
        Ins(&R, func.body, "bool retval = lhs < rhs;");
        Ins(&R, func.body, "if (retval) {");
        Ins(&R, func.body, "    lhs = rhs;");
        Ins(&R, func.body, "}");
        Ins(&R, func.body, "return retval;");
    }
}

// -----------------------------------------------------------------------------

// Emit optimal padded string comparison code to OUT, comparing FIELD in "lhs" and "rhs".
// The result goes to "retval", which must be initially true.
static bool GenSmallstrEq(algo_lib::Replscope &R, amc::FField &field, cstring &out) {
    bool ret=false;
    amc::FSmallstr *smallstr = field.c_smallstr;
    // compare small strings bytewise
    if (smallstr && (smallstr->strtype == dmmeta_Strtype_strtype_rightpad || smallstr->strtype == dmmeta_Strtype_strtype_leftpad)) {
        int len = smallstr->length;
        // for big strings
        if (len>128) {
            int niter=(len/8);
            Set(R, "$niter", tempstr()<<niter);
            Ins(&R, out, "for (int i=0; i<$niter && retval; i++) {");
            Ins(&R, out, "    retval = ((u64*)lhs.$name)[i] == ((u64*)rhs.$name)[i];");
            Ins(&R, out, "}");
            len -= niter*8;
        }
        // remainder
        if (len>0) {
            Ins(&R, out, "retval = retval ",false);
            while (len>0) {
                Set(R, "$offset", tempstr()<< smallstr->length - len);
                if (len>=8) {
                    Ins(&R, out, "\n &&*(u64*)(lhs.$name+$offset) == *(u64*)(rhs.$name+$offset)",false);
                    len-=8;
                } else if (len >=4) {
                    Ins(&R, out, "\n &&*(u32*)(lhs.$name+$offset) == *(u32*)(rhs.$name+$offset)",false);
                    len-=4;
                } else if (len >=2) {
                    Ins(&R, out, "\n &&*(u16*)(lhs.$name+$offset) == *(u16*)(rhs.$name+$offset)",false);
                    len-=2;
                } else if (len >=1) {
                    Ins(&R, out, "\n &&*(u8*)(lhs.$name+$offset) == *(u8*)(rhs.$name+$offset)",false);
                    len--;
                }
            }
            Ins(&R,out,";");
        }
        ret=true;
    }
    return ret;
}

// Equality function for the ctype, field by field:
// - ignore pad bytes;
// - call a field's Eq function if it has one (usually a custom fcmp record);
// - compare pointers and big-endian fields bitwise;
// - compare string fields as regular strings;
// - use the field type's Eq function if the field has none;
// - otherwise use C++ operator "==", which must be defined.
void amc::tfunc_Ctype_Eq() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;

    if (ctype.c_ccmp) {
        vrfy(zd_varlenfld_EmptyQ(ctype),tempstr()<< "comparison function of varlength records is not supported ("<<ctype.ctype<<")");
        amc::FFunc& opeq = amc::CreateCurFunc(true);
        AddRetval(opeq,"bool","retval","true");
        AddProtoArg(opeq, ByvalArgtype(ctype,false), "lhs");
        AddProtoArg(opeq, ByvalArgtype(ctype,false), "rhs");
        opeq.extrn = ctype.c_ccmp->extrn;
        opeq.inl = c_datafld_N(ctype) < 4;
        bool need_test = false;
        if (ctype.c_bltin) {
            Ins(&R, opeq.body, "retval = lhs == rhs;");
        } else {
            ind_beg(amc::ctype_c_datafld_curs, field,ctype) {
                tempstr test;
                if (PadQ(field)) {
                } else if (amc::ind_func_Find(dmmeta::Func_Concat_field_name(field.field,"Eq"))) {
                    Set(R, "$name", name_Get(field));
                    Ins(&R, test, "retval = $name_Eq(lhs,rhs);");
                } else if (field.reftype == dmmeta_Reftype_reftype_Upptr || field.reftype == dmmeta_Reftype_reftype_Ptr) {// default for pointers
                    Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
                    Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
                    Set(R, "$Fldtype", field.p_arg->cpp_type);
                    Ins(&R, test, "retval = u64_Eq((u64)(void*)$a_val, (u64)(void*)$b_val);");
                } else if (field.reftype == dmmeta_Reftype_reftype_Smallstr) {// default for small strings
                    Set(R, "$name", name_Get(field));
                    if (!GenSmallstrEq(R, field, test)) {
                        Ins(&R, test, "retval = algo::strptr_Eq($name_Getary(lhs), $name_Getary(rhs));");
                    }
                } else if (field.reftype == dmmeta_Reftype_reftype_Base) {
                    // fields have already been imported, ignore
                } else if (field.p_arg->c_ccmp) {// type-specific compare
                    Set(R, "$a_val", FieldvalExpr(&ctype, field, "lhs"));
                    Set(R, "$b_val", FieldvalExpr(&ctype, field, "rhs"));
                    Set(R, "$Fldtype", field.p_arg->cpp_type);
                    Ins(&R, test, "retval = $Fldtype_Eq($a_val, $b_val);");
                } else {
                    Set(R, "$name", name_Get(field));
                    Set(R,"$suffix",field.c_fbigend?"_be":"");
                    // hack: bigend fields do not need swapping to compare
                    Ins(&R, test, "retval = lhs.$name$suffix==rhs.$name$suffix;");
                }
                if (ch_N(test) > 0) {
                    if (need_test) {
                        Ins(&R, opeq.body, "if (!retval) {");
                        Ins(&R, opeq.body, "    return false;");
                        Ins(&R, opeq.body, "}");
                    }
                    opeq.body << test;
                    need_test = true;
                }
            }ind_end;
        }
    }
}

void amc::tfunc_Ctype_ToCmdline() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;

    bool has_print = false;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) if (cfmt.print && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Argv) {
        has_print=true;
    }ind_end;

    if (has_print) {
        amc::FFunc& func = amc::CreateCurFunc(true);
        AddRetval(func, "tempstr", "ret", "");
        AddProtoArg(func, ByvalArgtype(ctype), "row");
        Ins(&R, func.comment, "Convenience function that returns a full command line");
        Ins(&R, func.comment, "Assume command is in a directory called bin");
        Ins(&R, func.body   , "ret << \"bin/$Name \";");
        Ins(&R, func.body   , "$Name_PrintArgv(row, ret);");
        Ins(&R, func.body   , "// inherit less intense verbose, debug options");
        Ins(&R, func.body   , "for (int i = 1; i < algo_lib::_db.cmdline.verbose; i++) {");
        Ins(&R, func.body   , "    ret << \" -verbose\";");
        Ins(&R, func.body   , "}");
        Ins(&R, func.body   , "for (int i = 1; i < algo_lib::_db.cmdline.debug; i++) {");
        Ins(&R, func.body   , "    ret << \" -debug\";");
        Ins(&R, func.body   , "}");
        Ins(&R, func.body   , "// a trace expression names categories, so the child receives it whole");
        Ins(&R, func.body   , "if (algo_lib::_db.cmdline.trace != \"\") {");
        Ins(&R, func.body   , "    ret << \" -trace:\";");
        Ins(&R, func.body   , "    strptr_PrintBash(algo_lib::_db.cmdline.trace, ret);");
        Ins(&R, func.body   , "}");
    }
}

// -----------------------------------------------------------------------------

// Used with command lines
void amc::tfunc_Ctype_NArgs() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;

    bool has_read = false;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        if (cfmt.read && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Argv) {
            has_read=true;
            break;
        }
    }ind_end;
    if (has_read) {
        amc::FFunc& func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Return # of command-line arguments that must follow this argument");
        Ins(&R, func.comment, "If FIELD is invalid, return -1");
        Ins(&R, func.proto  , Subst(R,"$Name_NArgs()"),false);
        AddRetval(func, "i32", "retval", "1");
        AddProtoArg(func, Subst(R,"$ns::FieldId"), "field");
        AddProtoArg(func, "algo::strptr&", "out_dflt");
        AddProtoArg(func, "bool*", "out_anon");
        Ins(&R, func.body   , "switch (field) {");
        ind_beg(ctype_c_field_curs,field,ctype) {
            int nargs=1;
            amc::FField *actualfield = &field;
            tempstr comment;
            if (field.c_falias) {
                actualfield=field.c_falias->p_srcfield;
            }
            Set(R, "$name", name_Get(field));
            Set(R, "$isanon", (field.c_anonfld ? "true" : "false"));
            if (actualfield->arg=="bool") {
                nargs=0;
                Set(R,"$emptyval","\"Y\"");
                comment<<"bool: no argument required but value may be specified as $name:Y";
            } else if (actualfield->c_fflag && actualfield->c_fflag->emptyval != "\"\"") {
                nargs=0;
                Set(R, "$emptyval",actualfield->c_fflag->emptyval);
                comment<<"dmmeta.fflag: emptyval specified; no argument required but value may be specified as $name:value";
            }
            Set(R,"$comment",comment);
            Ins(&R, func.body, "case $ns_FieldId_$name: { // $comment");
            Ins(&R, func.body, "    *out_anon = $isanon;");
            if (nargs==0) {
                Ins(&R, func.body, "    retval=0;");
                Ins(&R, func.body, "    out_dflt=$emptyval;");
            }
            Ins(&R, func.body, "} break;");
        }ind_end;
        Ins(&R, func.body   , "default:");
        Ins(&R, func.body   , "    retval=-1; // unrecognized");
        Ins(&R, func.body   , "}");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_Print() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        if (cfmt.print) {
            GenPrint(ctype,cfmt);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_Read() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    ind_beg(amc::ctype_zs_cfmt_curs,cfmt,ctype) {
        if (cfmt.read) {
            GenRead(ctype,cfmt);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_EqEnum() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FField *field = c_datafld_N(ctype) == 1 ? c_datafld_Find(ctype,0) : NULL;
    bool doit = field
        && c_fconst_N(*field)
        && !amc::FieldStringQ(*field)
        && (ctype.c_ccmp && ctype.c_ccmp->genop);
    if (doit) {
        algo_lib::Replscope &R = amc::_db.genctx.R;
        Set(R, "$Get", FieldvalExpr(&ctype,*field,""));
        Set(R, "$Enumtype", Enumtype(*c_datafld_Find(ctype,0)));
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl = true;
        func.member=true;
        func.comment = "define enum comparison operator to avoid ambiguity";
        Ins(&R, func.ret  , "bool", false);
        Ins(&R, func.proto, "operator ==($Enumtype rhs) const", false);
        // The field type may be unsigned, in which case the signed<>unsigned comparison warning
        // fires, so insert an extra cast to Enumtype.
        Ins(&R, func.body, "return $Enumtype($Get) == rhs;");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_GetAnon() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    bool need_anon = false;
    ind_beg(amc::ctype_zs_cfmt_curs,cfmt,ctype) if (cfmt.read
                                                    && !(cfmt.printfmt == dmmeta_Printfmt_printfmt_Raw
                                                         || cfmt.printfmt == dmmeta_Printfmt_printfmt_Extern)) {
        need_anon = true;
    }ind_end;

    int n_anon = c_anonfld_N(ctype);
    if (need_anon && n_anon > 0) {
        algo_lib::Replscope &R = amc::_db.genctx.R;
        amc::FFunc& getanon = amc::CreateCurFunc();
        Ins(&R, getanon.ret  , "algo::strptr", false);
        Ins(&R, getanon.proto, "$Name_GetAnon($Partype &parent, i32 idx)",false);
        MaybeUnused(getanon, "parent");//must call before "return"
        Ins(&R, getanon.body   , "switch(idx) {");
        int idx=0;
        Set(R,"$dfltanon","algo::strptr()");
        ind_beg(amc::ctype_c_field_curs, field,ctype) if (field.c_anonfld) {
            Set(R, "$fstr"   , strptr(tempstr() << "strptr(\"" << name_Get(field) << "\", "<<ch_N(name_Get(field))<<")"));
            Set(R, "$idx"   , tempstr()<<idx);
            // Tary must be last arg
            if (field.reftype == dmmeta_Reftype_reftype_Tary) {
                Set(R,"$dfltanon","$fstr");
                break;
            } else {
                Ins(&R, getanon.body, "case($idx): return $fstr;");
            }
            idx++;
        }ind_end;
        Ins(&R, getanon.body    , "default: return $dfltanon;");
        Ins(&R, getanon.body    , "}");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_GetMsgLength() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_lenfld) {
        amc::FFunc& func = amc::CreateCurFunc(true, "GetMsgLength");
        AddProtoArg(func, amc::ConstRefto(ctype.cpp_type)<<" ", "parent");
        AddRetval(func, "i32", "", "");
        func.glob = true;
        Set(R, "$LenExpr", LengthExpr(ctype,"const_cast<$Partype&>(parent)"));
        Ins(&R, func.body , "return $LenExpr;");
    }
}

// -----------------------------------------------------------------------------

void amc::tfunc_Ctype_GetMsgMemptr() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_lenfld) {
        amc::FFunc& func = amc::CreateCurFunc(true, "GetMsgMemptr"); {
            AddProtoArg(func, amc::ConstRefto(ctype.cpp_type)<<" ", "row");
            AddRetval(func, "algo::memptr", "", "");
            func.glob = true;
            Set(R, "$LenExpr", LengthExpr(ctype,"const_cast<$Partype&>(row)"));
            Ins(&R, func.body , "return algo::memptr((u8*)&row, $LenExpr);");
        }
    }
}

// -----------------------------------------------------------------------------

void amc::tclass_Ctype2() {
}

// -----------------------------------------------------------------------------

// Generate constructor.
void amc::tfunc_Ctype2_Ctor() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    // Global variables are initialized separately, in a controlled order.
    if (!GlobalQ(ctype) && !ctype.c_cextern) {
        amc::FFunc *init = amc::ind_func_Find(tempstr() << ctype.ctype << "..Init");
        amc::FFunc &ctor = amc::CreateCurFunc();
        ctor.member=true;
        ctor.isprivate = FindPool(ctype)!=NULL;
        ctor.inl=true;

        Ins(&R, ctor.proto, "$Name()", false);
        // call init function
        if (init) {
            Ins(&R, ctor.body, "$ns::$Name_Init(*this);");
        }
        // produce coverity annotation for intentionally uninitialized fields
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            bool has_uninitfld = false;
            has_uninitfld     |= field.reftype == dmmeta_Reftype_reftype_Fbuf;
            has_uninitfld     |= field.reftype == dmmeta_Reftype_reftype_Inlary
                && field.c_inlary->max > field.c_inlary->min;
            if (has_uninitfld) {
                Set(R,"$field",field.field);
                Set(R,"$reftype",field.reftype);
                Ins(&R, ctor.body, "    // added because $field ($reftype) does not need initialization");
                Ins(&R, ctor.body, "    // coverity[uninit_member]"); // applies to '}', should be last
                break;
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// True when the ctype gets a fieldwise constructor: a cpptype row asks for a constructor,
// over at least one field that the constructor can take an argument for.
bool amc::FieldwiseCtorQ(amc::FCtype &ctype) {
    int nfield = 0;
    ind_beg(amc::ctype_c_field_curs, field,ctype) if (PassFieldViaArgQ(field,ctype)) {
        nfield++;
    }ind_end;
    return nfield > 0 && ctype.c_cpptype && ctype.c_cpptype->ctor;
}

// Generate the fieldwise constructor: one argument per constructor-passable field, each
// member initialized from its argument.
void amc::tfunc_Ctype2_FieldwiseCtor() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (amc::FieldwiseCtorQ(ctype)) {
        int n_args = 0;
        amc::FFunc &func = amc::CreateCurFunc();
        Ins(&R, func.proto, "$Name()", false);
        func.isexplicit=true;
        func.member=true;
        func.inl=true;
        ind_beg(amc::ctype_c_field_curs, field,ctype) if (PassFieldViaArgQ(field,ctype)) {
            AddProtoArg(func, Argtype(field), tempstr()<<"in_"<<name_Get(field));
            ++n_args;
            if (!FixaryQ(field) && !field.c_fbigend) {
                Set(R, "$name", name_Get(field));
                ary_Alloc(func.initializer) << Subst(R,"$name(in_$name)");
            }
        }ind_end;
        ind_beg(amc::ctype_c_field_curs, fld,ctype) {
            bool val = ValQ(fld);
            amc::FLenfld *lenfld=GetLenfld(fld);
            if (val && (FixaryQ(fld) || fld.c_tary) && !PadQ(fld)) {
                // An fbigend fixary/tary field is a schema error that gen_check_bigend reports.  Generation
                // continues past it and the nonzero exit code discards the output, so the field needs no
                // special case.
                Set(R, "$name", name_Get(fld));
                Ins(&R, func.body, "    $name_Setary(*this, in_$name);");
            } else if (val && fld.c_typefld && ctype.c_msgtype) {
                Set(R, "$Msgtype", ctype.c_msgtype->type.value);
                Set(R, "$assign", amc::AssignExpr(fld, "*this", "$Msgtype", true));
                Ins(&R, func.body, "    $assign;");
            } else if (val && lenfld && ctype.c_msgtype) {
                Set(R, "$assign", amc::AssignExpr(fld, "*this", LenfldStoreExpr(*lenfld, "ssizeof(*this)"), true));
                Ins(&R, func.body, "    $assign;");
            } else if (fld.c_fbigend) {
                Set(R, "$name", name_Get(fld));
                Ins(&R, func.body, "    $name_Set(*this,in_$name);");
            }
        }ind_end;
    }
}

void amc::tfunc_Ctype2_EnumCtor() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    int n_args = 0;
    amc::FField *single_arg=NULL;
    ind_beg(amc::ctype_c_field_curs, field,ctype) if (PassFieldViaArgQ(field,ctype)) {
        ++n_args;
        single_arg = &field;
    }ind_end;
    if (n_args == 1 && c_fconst_N(*single_arg) && !FieldStringQ(*single_arg)) {
        amc::FFunc &func = amc::CreateCurFunc();
        Ins(&R, func.proto, "$Name()", false);
        AddProtoArg(func, Enumtype(*single_arg), "arg");
        func.member=true;
        func.inl=true;
        Ins(&R, func.body, tempstr() << AssignExpr(*single_arg, "*this", "arg", true) << ";");
    }
}

// Generate the copy constructor or assignment operator (the two are very similar).
void amc::GenCopyCtorOrAssignOp(bool copyctor) {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (!ctype.c_cextern) {
        bool cancopy = !GlobalQ(ctype) && !ctype.c_cextern && ctype.n_xref==0;
        bool needcopy = ctype.n_xref>0;
        bool hasholes = false;
        int n_tary = 0;
        cstring reason;
        ind_beg(amc::ctype_c_field_curs, fld,ctype) {
            if ((fld.c_inlary && fld.c_inlary->min < fld.c_inlary->max)) {
                hasholes=true;
            }
            if (fld.c_smallstr) {
                needcopy=true;
            }
            if (fld.c_smallstr && fld.c_smallstr->strtype == dmmeta_Strtype_strtype_rpascal) {
                hasholes=true;
            }
            if (fld.c_tary) {
                n_tary++;
            }
            // only need copy the struct if it has arrays
            if (!amc::FixaryQ(fld) && (fld.reftype == dmmeta_Reftype_reftype_Tary || fld.reftype == dmmeta_Reftype_reftype_Inlary)) {
                needcopy=true;
            }
            if (fld.c_fbuf != NULL || fld.reftype == dmmeta_Reftype_reftype_Varlen || fld.reftype == dmmeta_Reftype_reftype_Opt || fld.reftype == dmmeta_Reftype_reftype_Trie) {
                cancopy=false;
                reason<<"field "<<fld.field<<" prevents copy" << eol;
            } else if (DispRefQ(fld) && (fld.c_xref || amc::DelchildQ(fld))) {
                cancopy=false;
                reason<<"dispatch field "<<fld.field<<" owns or indexes its member" << eol;
            } else if (fld.p_reftype->isval) {
                if (CopyPrivQ(*fld.p_arg)) {
                    cancopy=false;
                    reason <<"value field "<<fld.field<<" is not copiable"<<eol;
                }
            } else if (fld.reftype == dmmeta_Reftype_reftype_Regx || fld.reftype == dmmeta_Reftype_reftype_RegxSql) {
            } else if (!fld.p_reftype->cancopy) {
                cancopy = false;
                reason<<"reftype "<<fld.reftype<<" of "<<fld.field<<" prohibits copy" << eol;
            } else if (fld.c_xref != NULL) {
                cancopy=false;
                reason<<"x-reference on "<<fld.field<<" prevents copy" << eol;
            } else if (amc::DelchildQ(fld)) {
                cancopy=false;;
                reason<<"cascdel on "<<fld.field<<" prevents copy" << eol;
            } else if (amc::FindFfunc(fld, amcdb_cbtype_Cleanup) != NULL) {
                cancopy=false;
                reason<<"user-defined fcb/Cleanup on "<<fld.field<<" prevents copy" << eol;
            } else if (amc::FindFfunc(fld, amcdb_cbtype_Userinit) != NULL) {
                cancopy = false;
                reason<<"user-defined fcb/Userinit on "<<fld.field<<" prevents copy" << eol;
            }
        }ind_end;
        // don't memcpy large structs with holes in them
        if (hasholes) {
            needcopy=true;
        }
        if (needcopy) {
            amc::FFunc &func = amc::CreateCurFunc();
            func.member=true;
            func.inl=c_field_N(ctype)<10 && n_tary==0;
            if (copyctor) {
                Ins(&R, func.proto, "$Name(const $Partype &rhs)", false);
            } else {
                Ins(&R, func.proto, "operator =(const $Partype &rhs)", false);
                AddRetval(func, Subst(R,"$Partype&"), "", "");
            }
            if (!cancopy) {
                if (!GlobalQ(ctype)) {
                    func.comment << reason;
                }
                func.deleted=true;
            } else if (ctype.plaindata && !hasholes) {
                Ins(&R, func.body, "// type is plaindata, with no holes, copying as memory");
                Ins(&R, func.body, "memcpy(this,&rhs,sizeof($Partype));");
            } else {
                ind_beg(amc::ctype_c_field_curs, fld,ctype) if (!FldfuncQ(fld)) {
                    Set(R, "$name", name_Get(fld));
                    if (PadQ(fld)) {
                        // ignore
                    } else if (fld.reftype == dmmeta_Reftype_reftype_Base) {
                        // nothing to do
                    } else if (fld.c_fbigend) {
                        if (copyctor) {
                            Ins(&R, ary_Alloc(func.initializer), "$name_be(rhs.$name_be)",false);
                        } else {
                            Ins(&R, func.body, "$name = rhs.$name;");
                        }
                    } else if (fld.reftype == dmmeta_Reftype_reftype_Val
                               || fld.reftype == dmmeta_Reftype_reftype_Ptr
                               || fld.reftype == dmmeta_Reftype_reftype_Upptr
                               || fld.reftype == dmmeta_Reftype_reftype_Regx
                               || fld.reftype == dmmeta_Reftype_reftype_RegxSql) {
                        if (copyctor) {
                            Ins(&R, ary_Alloc(func.initializer), "$name(rhs.$name)",false);
                        } else {
                            Ins(&R, func.body, "$name = rhs.$name;");
                        }
                    } else if (fld.c_smallstr) {
                        if (fld.c_smallstr->strtype == dmmeta_Strtype_strtype_rpascal) {
                            // the count byte of RHS may come from the wire: copy at most the capacity
                            Set(R,"$max_length",tempstr()<<fld.c_smallstr->length);
                            Ins(&R, func.body, "n_$name = u8(i32_Min(rhs.n_$name, $max_length));");
                            Ins(&R, func.body, "memcpy($name, rhs.$name, n_$name);");
                        } else {
                            Set(R,"$max_length",tempstr()<<fld.c_smallstr->length);
                            Ins(&R, func.body, "memcpy($name, rhs.$name, $max_length);");
                        }
                    } else if (fld.c_inlary || fld.c_tary) {
                        // use field's Init function to initialize it before copying
                        if (copyctor) {
                            if (amc::FFunc *init = amc::ind_func_Find(tempstr() << fld.field << ".Init")) {
                                if (init->ismacro) {
                                    // Mark whole-identifier occurrences of the argument name first, so a longer name such as
                                    // gparent.n survives; then rewrite $parname.x to direct access and ($parname) to (*this).
                                    cstring body = init->body;
                                    strptr mark("\x01");
                                    algo::ReplaceIdent(body, Subst(R,"$parname"), mark);
                                    // A marked name reached through a member operator names a member of another record, and the
                                    // member-access rewrite below would take the operator with it.  Report such a body and do
                                    // not guess.
                                    bool inlinable = FindStr(body, tempstr()<<"."<<mark) == -1 && FindStr(body, tempstr()<<">"<<mark) == -1;
                                    Replace(body, tempstr()<<mark<<".", "");
                                    Replace(body, tempstr()<<"("<<mark<<")", "(*this)");
                                    // any other shape would leak the mark into the emitted body
                                    inlinable = inlinable && FindStr(body, mark) == -1;
                                    if (inlinable) {
                                        func.body << body;
                                    } else {
                                        prerr("amc.copyctor_init"
                                              <<Keyval("field",fld.field)
                                              <<Keyval("name",Subst(R,"$parname"))
                                              <<Keyval("comment","field Init names the record in a shape the copy constructor cannot inline; rewrite the field default"));
                                        algo_lib::_db.exit_code++;
                                    }
                                } else {
                                    Ins(&R, func.body, "$name_Init(*this);");
                                }
                            }
                        }
                        Ins(&R, func.body, "$name_Setary(*this, $name_Getary(const_cast<$Partype&>(rhs)));");
                    } else {
                        vrfy(0,tempstr()<<"failed to generate copy constructor, field="<<fld.field);
                    }
                }ind_end;
            }
            if (!copyctor) {
                Ins(&R, func.body, "return *this;");
            }
            MaybeUnused(func, "rhs");
        }
    }
}

void amc::tfunc_Ctype2_CopyCtor() {
    GenCopyCtorOrAssignOp(true);
}

void amc::tfunc_Ctype_AssignOp() {
    GenCopyCtorOrAssignOp(false);
}

void amc::tfunc_Ctype2_Dtor() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FFunc *uninit = amc::ind_func_Find(tempstr()<<ctype.ctype<<"..Uninit");
    // Global variables are initialized separately, in a controlled order.
    if (!GlobalQ(ctype) && !ctype.c_cextern && uninit && !uninit->disable) {
        amc::FFunc &func = amc::CreateCurFunc();
        func.member=true;
        func.isprivate = FindPool(ctype)!=0;
        func.inl=true;

        Ins(&R, func.proto, "~$Name()", false);
        Ins(&R, func.body, "$ns::$Name_Uninit(*this);");
    }
}

void amc::tfunc_Ctype_EqOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator ==(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return $Partype_Eq(const_cast<$Partype&>(*this),const_cast<$Partype&>(rhs));");
    }
}

void amc::tfunc_Ctype_NeOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator !=(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return !$Partype_Eq(const_cast<$Partype&>(*this),const_cast<$Partype&>(rhs));");
    }
}

void amc::tfunc_Ctype_LtOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop && ctype.c_ccmp->order) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator <(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return $Partype_Lt(const_cast<$Partype&>(*this),const_cast<$Partype&>(rhs));");
    }
}

void amc::tfunc_Ctype_GtOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop && ctype.c_ccmp->order) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator >(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return $Partype_Lt(const_cast<$Partype&>(rhs),const_cast<$Partype&>(*this));");
    }
}

void amc::tfunc_Ctype_LeOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop && ctype.c_ccmp->order) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator <=(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return !$Partype_Lt(const_cast<$Partype&>(rhs),const_cast<$Partype&>(*this));");
    }
}

void amc::tfunc_Ctype_GeOp() {
    algo_lib::Replscope &R          = amc::_db.genctx.R;
    amc::FCtype &ctype      = *amc::_db.genctx.p_ctype;
    if (ctype.c_ccmp && ctype.c_ccmp->genop && ctype.c_ccmp->order) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        Ins(&R, func.proto, "operator >=(const $Partype &rhs) const", false);
        AddRetval(func, "bool", "", "");
        Ins(&R, func.body, "return !$Partype_Lt(const_cast<$Partype&>(*this),const_cast<$Partype&>(rhs));");
    }
}

void amc::tfunc_Ctype_EqOpAryptr() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    bool single_smallstr = c_datafld_N(ctype)==1 && c_datafld_Find(ctype,0)->reftype==dmmeta_Reftype_reftype_Smallstr;
    // C++20 requires a same-type operator== for the aryptr comparison, to avoid ambiguity.
    // Generate it only if genop is set, which also generates the same-type operator==.
    if (ctype.c_ccmp && ctype.c_ccmp->genop && single_smallstr) {
        amc::FFunc& func = amc::CreateCurFunc();
        func.inl=true;
        func.member=true;
        AddRetval(func,"bool","","");
        Ins(&R, func.proto, "operator ==(const algo::aryptr<char> &rhs) const", false);
        ind_beg(amc::ctype_c_datafld_curs, field,ctype) {
            if (field.reftype == dmmeta_Reftype_reftype_Smallstr) {
                Set(R, "$name", name_Get(field));
                Ins(&R, func.body, "return algo::strptr_Eq($name_Getary(*this), rhs);");
            }
        }ind_end;
    }
}
