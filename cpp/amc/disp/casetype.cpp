// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Source: cpp/amc/disp/casetype.cpp -- Dispatch case: the dispatch ctype and its type field
//
// Every dispatch is a ctype of the same key, and a value of it refers to one member: the
// declared anonfld type holds the case, which member it is, and amc adds the field ptr,
// which points at it.  The type field's arg says how the case is stored.  When
// the members share a message header, the arg is the arg of the header's typefld, and the
// case of a member is its msgtype value.  Otherwise the arg is an integer, and the case of a
// member is its index in the dispatch plus one; zero is the case of no member.  An integer
// type field gets one fconst per member, so the dispatch ctype is the enum of its members.

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Make the dispatch ctype an enum of the members: one fconst per member on the type field,
// read and printed by name.
static void Casetype_Enum(amc::FDispatch &dispatch, amc::FField &typefld) {
    amc::FCtype &ctype = *dispatch.p_dispatch;
    dmmeta::Cfmt cfmt(tempstr() << ctype.ctype << "." << dmmeta_Strfmt_strfmt_String
                      , dmmeta_Printfmt_printfmt_Raw
                      , true // read
                      , false // print
                      , "" // separator
                      , true // genop
                      , algo::Comment());
    amc::cfmt_InsertMaybe(cfmt);
    amc::fcast_InsertMaybe(dmmeta::Fcast(typefld.field, "", algo::Comment()));
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, dispatch) {
        dmmeta::Fconst fconst;
        fconst.fconst      = tempstr() << typefld.field << "/" << ctype_Get(dispmsg);
        fconst.value.value = dispmsg.selector;
        amc::fconst_InsertMaybe(fconst);
        // be able to read lowercase name as well as the actual ctype name
        if (dispmsg.p_ctype->c_ssimfile) {
            fconst.fconst      = tempstr() << typefld.field << "/" << dispmsg.p_ctype->c_ssimfile->ssimfile;
            amc::fconst_InsertMaybe(fconst);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Look for the earliest base type that defines a type field and is no specific message.
// That is the header.
static amc::FCtype *GuessMsgHeader(amc::FCtype *ctype) {
    amc::FCtype *ret=NULL;
    amc::FCtype *hdr = GetBaseType(*ctype,NULL);
    if (hdr) {
        ret = GuessMsgHeader(hdr);
    }
    if (!ret && ctype->c_typefld && !ctype->c_msgtype) {
        ret=ctype;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Check the dispatch ctype against the members, compute P_CTYPE_HDR, P_CASETYPE and each
// member's selector, and add the field ptr.  P_CTYPE_HDR is non-NULL if all members share one message header.
// P_CASETYPE is the ctype holding the case constants: the dispatch ctype when its type
// field is an integer, or the header's type ctype.  A type field whose arg differs from the
// shared header's typefld arg, a ctype type field over members without one header, and two
// members of one case are errors.
void amc::Disp_PrepCtype(amc::FDispatch &dispatch) {
    amc::FCtype &ctype = *dispatch.p_dispatch;
    amc::FField *typefld = c_field_N(ctype) == 1 ? c_field_Find(ctype,0) : NULL;
    vrfy(typefld && typefld->c_anonfld && name_Get(*typefld) == "type"
         , tempstr()<<"amc.dispatch_type"
         <<Keyval("dispatch",dispatch.dispatch)
         <<Keyval("comment","A dispatch ctype has exactly one field, the anonfld type"));
    amc::FCtype *common_base=NULL;
    bool multiheader = false;
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispatch_msg, dispatch) {
        amc::FCtype *base = GuessMsgHeader(dispatch_msg.p_ctype);
        if (!common_base) {
            common_base = base;
        } else if (common_base != base) {
            multiheader=true;
        }
    }ind_end;
    dispatch.p_ctype_hdr = multiheader ? NULL : common_base;
    amc::FCtype *hdr = dispatch.p_ctype_hdr;
    if (hdr) {
        amc::FCtype *hdrarg = hdr->c_typefld->p_field->p_arg;
        vrfy(typefld->p_arg == hdrarg
             , tempstr()<<"amc.dispatch_type"
             <<Keyval("dispatch",dispatch.dispatch)
             <<Keyval("arg",typefld->p_arg->ctype)
             <<Keyval("expect",hdrarg->ctype)
             <<Keyval("comment","The members share a header: the type field's arg must be the arg of the header's typefld"));
    } else {
        vrfy(c_field_N(*typefld->p_arg) == 0
             , tempstr()<<"amc.dispatch_type"
             <<Keyval("dispatch",dispatch.dispatch)
             <<Keyval("arg",typefld->p_arg->ctype)
             <<Keyval("comment","The members share no header: the type field's arg must be an integer"));
    }
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, dispatch) {
        if (hdr) {
            vrfy(dispmsg.p_ctype->c_msgtype,
                 tempstr()<<"amc.bad_dispatch_msg"
                 <<Keyval("dispatch_msg",dispmsg.dispatch_msg)
                 <<Keyval("ctype",ctype_Get(dispmsg))
                 <<Keyval("comment","Ctype is missing a msgtype field"));
            dispmsg.selector << dispmsg.p_ctype->c_msgtype->type.value;
        } else {
            dispmsg.selector << ind_curs(dispmsg).index+1;
        }
    }ind_end;
    ind_beg(amc::dispatch_c_dispatch_msg_curs, dispmsg, dispatch) {
        ind_beg(amc::dispatch_c_dispatch_msg_curs, other, dispatch) {
            vrfy(ind_curs(other).index >= ind_curs(dispmsg).index || other.selector != dispmsg.selector
                 , tempstr()<<"amc.dispatch_dupcase"
                 <<Keyval("dispatch",dispatch.dispatch)
                 <<Keyval("member",ctype_Get(dispmsg))
                 <<Keyval("other",ctype_Get(other))
                 <<Keyval("case",dispmsg.selector)
                 <<Keyval("comment","Two members of a dispatch have one case"));
        }ind_end;
    }ind_end;
    if (c_field_N(*typefld->p_arg) == 0) {
        Casetype_Enum(dispatch, *typefld);
        dispatch.p_casetype = &ctype;
    } else {
        dispatch.p_casetype = typefld->p_arg;
    }
    // a packed namespace packs every ctype (gen_ns_check_pack); elsewhere the pointer is aligned
    amc::FNs &ns = *ctype.p_ns;
    if (ns.c_nsx && ns.c_nsx->pack) {
        amc::pack_InsertMaybe(dmmeta::Pack(ctype.ctype, algo::Comment()));
    }
    // a value is built from its case and pointer: Dispatch(type, ptr)
    dmmeta::Cpptype cpptype;
    cpptype.ctype = ctype.ctype;
    cpptype.ctor = true;
    amc::cpptype_InsertMaybe(cpptype);
    amc::InsField(dmmeta::Field(tempstr() << ctype.ctype << ".ptr"
                                , "u8"
                                , dmmeta_Reftype_reftype_Ptr
                                , algo::CppExpr()
                                , algo::Comment("The member, or NULL")));
}
