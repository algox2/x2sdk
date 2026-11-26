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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/disp/ref.cpp -- Fields of dispatch type: a pointer to one member and its case
//
// A value of a dispatch ctype refers to one member of the dispatch: its type field holds the
// case and its ptr field points at the member.  A field of dispatch type is a Val.  It owns
// its member with a cascdel, indexes its members with an xref, each member entering through
// its own Upptr to the parent, and otherwise refers back to a parent of one of several types,
// serving as the via of the members' own xrefs.  Each member is reached through its own
// typed accessor: per member, a Get that returns NULL when another case holds, a Remove, a
// Set for a field with no xref, an InsertMaybe for one with an xref, and a Cascdel through
// the member's own pool.
//

#include "include/algo.h"
#include "include/amc.h"

// -----------------------------------------------------------------------------

// True when FIELD is a Val whose arg is a dispatch ctype.
bool amc::DispRefQ(amc::FField &field) {
    return field.reftype == dmmeta_Reftype_reftype_Val && field.p_arg->c_dispatch;
}

// -----------------------------------------------------------------------------

// Expression for the integer case stored in the dispatch value EXPR, of the dispatch ctype
// of DISP.  The type field holds an integer, or a ctype whose one field holds it.
tempstr amc::DispCaseValExpr(amc::FDispatch &disp, algo::strptr expr) {
    amc::FField &typefld = *c_field_Find(*disp.p_dispatch,0);
    tempstr ret;
    ret << expr << "." << name_Get(typefld);
    if (c_field_N(*typefld.p_arg) > 0) {
        ret << "." << name_Get(*c_field_Find(*typefld.p_arg,0));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Set the variables naming member DISPMSG of the dispatch of the current field: $Mname, its
// ctype's name; $Mtype, its C++ type; $caseval, its case; and $refexpr, the dispatch value
// referring to ROW, a member of that type.
static void SetMemberVars(algo_lib::Replscope &R, amc::FDispatch &disp, amc::FDispatchmsg &dispmsg) {
    amc::FField &typefld = *c_field_Find(*disp.p_dispatch,0);
    Set(R, "$Mname", name_Get(*dispmsg.p_ctype));
    Set(R, "$Mtype", dispmsg.p_ctype->cpp_type);
    Set(R, "$caseval", dispmsg.selector);
    Set(R, "$refexpr", tempstr() << disp.p_dispatch->cpp_type << "(" << typefld.p_arg->cpp_type
        << "(" << dispmsg.selector << "), (u8*)&row)");
}

// -----------------------------------------------------------------------------

// The member's via for the xref of a dispatch-typed FIELD: the one Upptr of MEMBER to the
// ctype of FIELD, or NULL when MEMBER has none or several.
amc::FField *amc::DispMemberVia(amc::FField &field, amc::FCtype &member) {
    amc::FField *ret = NULL;
    int n = 0;
    ind_beg(amc::ctype_c_field_curs, upfld, member) {
        if (upfld.reftype == dmmeta_Reftype_reftype_Upptr && upfld.p_arg == field.p_ctype) {
            ret = &upfld;
            n++;
        }
    }ind_end;
    return n == 1 ? ret : NULL;
}

// -----------------------------------------------------------------------------

// True when XREF indexes the members of a dispatch through a field of dispatch type; each
// member then reaches the parent through its own via (DispMemberVia).
bool amc::DispXrefQ(amc::FXref &xref) {
    return DispRefQ(*xref.p_field);
}

// -----------------------------------------------------------------------------

// Check the fields of dispatch type, and list each one's xref on the dispatch's members
// (c_dispxref).  A field of dispatch type is a Val (amc.dispref_reftype).  Its xref names no
// via (amc.dispref_via): each member's via is its one Upptr to the parent ctype, which must
// exist and be unique.
void amc::Disp_CheckRef() {
    ind_beg(amc::_db_field_curs, field, amc::_db) if (field.p_arg->c_dispatch) {
        bool ref = field.reftype == dmmeta_Reftype_reftype_Ptr || field.reftype == dmmeta_Reftype_reftype_Upptr;
        if (ref) {
            prerr("amc.dispref_reftype"
                  <<Keyval("field",field.field)
                  <<Keyval("reftype",field.reftype)
                  <<Keyval("comment","A dispatch value holds the case and the pointer: make the field a Val"));
            algo_lib::_db.exit_code++;
        } else if (DispRefQ(field) && field.c_xref && field.c_xref->via != "") {
            prerr("amc.dispref_via"
                  <<Keyval("xref",field.field)
                  <<Keyval("via",field.c_xref->via)
                  <<Keyval("comment","Each member reaches the parent through its own Upptr; leave via empty"));
            algo_lib::_db.exit_code++;
        } else if (DispRefQ(field) && field.c_xref) {
            ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, *field.p_arg->c_dispatch) {
                if (DispMemberVia(field, *dispmsg.p_ctype)) {
                    c_dispxref_Insert(*dispmsg.p_ctype, *field.c_xref);
                } else {
                    prerr("amc.dispref_via"
                          <<Keyval("xref",field.field)
                          <<Keyval("member",ctype_Get(dispmsg))
                          <<Keyval("parent",field.p_ctype->ctype)
                          <<Keyval("comment","A member needs exactly one Upptr to the parent, its via"));
                    algo_lib::_db.exit_code++;
                }
            }ind_end;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Variables of a field of dispatch type.
void amc::tclass_Dispref() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    Set(R, "$getcase", DispCaseValExpr(disp, "$parname.$name"));
}

// -----------------------------------------------------------------------------

// Return true when the field holds no member.
void amc::tfunc_Dispref_EmptyQ() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FFunc &func = amc::CreateCurFunc();
    func.inl = true;
    Ins(&R, func.comment, "Return true when $name holds no member.");
    Ins(&R, func.ret, "bool", false);
    Ins(&R, func.proto, "$name_EmptyQ($Cparent)", false);
    Ins(&R, func.body, "return $parname.$name.ptr == NULL;");
}

// -----------------------------------------------------------------------------

// Per member: return the member the field holds, or NULL when it holds another or none.
void amc::tfunc_Dispref_Get() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, disp) {
        SetMemberVars(R, disp, dispmsg);
        amc::FFunc &func = amc::CreateCurFunc(false, Subst(R, "Get$Mname"));
        func.inl = true;
        Ins(&R, func.comment, "Return the $Mname that $name holds, or NULL when it holds another member or none.");
        Ins(&R, func.ret, "$Mtype*", false);
        Ins(&R, func.proto, "$name_Get$Mname($Cparent)", false);
        Ins(&R, func.body, "return $getcase == $caseval ? ($Mtype*)$parname.$name.ptr : NULL;");
    }ind_end;
}

// -----------------------------------------------------------------------------

// Per member, for a field with no xref: make the field hold ROW.  A field with an xref is
// filled only through each member's own xref (InsertMaybe), so that the member's Upptr and
// the field agree; a Set there would replace the member without unlinking it.
void amc::tfunc_Dispref_Set() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    if (!field.c_xref) {
        ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, disp) {
            SetMemberVars(R, disp, dispmsg);
            amc::FFunc &func = amc::CreateCurFunc(false, Subst(R, "Set$Mname"));
            func.inl = true;
            Ins(&R, func.comment, "Make $name hold ROW, a $Mname.");
            Ins(&R, func.ret, "void", false);
            Ins(&R, func.proto, "$name_Set($Parent, $Mtype& row)", false);
            Ins(&R, func.body, "$parname.$name = $refexpr;");
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Per member: make the field hold nothing when it holds ROW.
void amc::tfunc_Dispref_Remove() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    bool onunref = field.c_xref && amc::FindFfunc(field, amcdb_cbtype_OnUnref, true);
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, disp) {
        SetMemberVars(R, disp, dispmsg);
        amc::FFunc &func = amc::CreateCurFunc(false, Subst(R, "Remove$Mname"));
        func.inl = true;
        Ins(&R, func.comment, "Make $name hold nothing when it holds ROW, a $Mname.");
        Ins(&R, func.ret, "void", false);
        Ins(&R, func.proto, "$name_Remove($Parent, $Mtype& row)", false);
        Ins(&R, func.body, "if ($parname.$name.ptr == (u8*)&row) {");
        Ins(&R, func.body, "    $parname.$name = $Cpptype();");
        if (onunref) {
            Ins(&R, func.body, "    $name_OnUnref($pararg, row); // dmmeta.ffunc:$field/OnUnref");
        }
        Ins(&R, func.body, "}");
    }ind_end;
}

// -----------------------------------------------------------------------------

// Per member, for a field with an xref: make the field hold ROW unless it holds another row,
// and return whether it holds ROW.  The member's XrefMaybe calls it.
void amc::tfunc_Dispref_InsertMaybe() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    if (field.c_xref) {
        bool onxref = amc::FindFfunc(field, amcdb_cbtype_OnXref, true);
        ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, disp) {
            SetMemberVars(R, disp, dispmsg);
            amc::FFunc &func = amc::CreateCurFunc(false, Subst(R, "InsertMaybe$Mname"));
            func.inl = true;
            Ins(&R, func.comment, "Make $name hold ROW, a $Mname, unless it holds another row.  Return final membership status.");
            Ins(&R, func.ret, "bool", false);
            Ins(&R, func.proto, "$name_InsertMaybe($Parent, $Mtype& row)", false);
            Ins(&R, func.body, "u8 *ptr = $parname.$name.ptr;");
            Ins(&R, func.body, "bool retval = (ptr == NULL) | (ptr == (u8*)&row);");
            Ins(&R, func.body, "if (retval) {");
            Ins(&R, func.body, "    $parname.$name = $refexpr;");
            if (onxref) {
                Ins(&R, func.body, "    if (ptr == NULL) {");
                Ins(&R, func.body, "        $name_OnXref($pararg, row); // dmmeta.ffunc:$field/OnXref");
                Ins(&R, func.body, "    }");
            }
            Ins(&R, func.body, "}");
            Ins(&R, func.body, "return retval;");
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// For a cascdel field: delete the member the field holds, through the pool of the member's
// ctype.
void amc::tfunc_Dispref_Cascdel() {
    algo_lib::Replscope &R = amc::_db.genctx.R;
    amc::FField &field = *amc::_db.genctx.p_field;
    amc::FDispatch &disp = *field.p_arg->c_dispatch;
    if (amc::DelchildQ(field)) {
        amc::FFunc &cascdel = amc::CreateCurFunc();
        Ins(&R, cascdel.comment, "Delete the member $name holds.");
        Ins(&R, cascdel.body, "u8 *ptr = $parname.$name.ptr;");
        Ins(&R, cascdel.body, "u64 cur = u64($getcase);");
        Ins(&R, cascdel.body, "$parname.$name = $Cpptype();");
        ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, disp) {
            SetMemberVars(R, disp, dispmsg);
            Ins(&R, cascdel.body, "if (ptr && cur == u64($caseval)) {");
            Ins(&R, cascdel.body, tempstr() << "    " << DeleteCtypeExpr(*dispmsg.p_ctype, "$pararg", "*($Mtype*)ptr") << ";");
            Ins(&R, cascdel.body, "}");
        }ind_end;
    }
}
