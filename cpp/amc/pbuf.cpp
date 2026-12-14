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
// Source: cpp/amc/pbuf.cpp -- Protobuf wire codec
//

#include "include/amc.h"

// True if CTYPE carries fields that belong on the wire: an fpbuf field of its
// own, or a base that carries some.
static bool PbufWirefldQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        if (field.c_fpbuf) {
            ret = true;
        } else if (field.reftype == dmmeta_Reftype_reftype_Base && PbufWirefldQ(*field.p_arg)) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Shape checks for one field of cpbuf ctype CTYPE (gen_check_pbuf): duplicate field
// numbers, an inherited base, the reftype, the store the decoder needs, arg against
// the declared pb_type, and the packed flag.
// The store check covers accessor-routed shapes: the decoder of a singular field
// with no member calls its generated Set, and a substr, a falias or a cppfunc with
// set:N generates none, so the emitted call names a missing function.  fbigend,
// bitfld, cppfunc with set:Y and any repeated field are accepted.
// Emission walks the ctype's own fields, so a derived message whose base carries
// wire fields would encode and decode none of them, losing them silently.  Reject
// inherited wire fields.
// Packed encoding exists only for a repeated field of varint or fixed-width
// elements, since a length-delimited element carries its own length.  Emission reads
// the flag in that branch only, so packed elsewhere would be silently ignored.
static void CheckPbufField(amc::FField &field, amc::FCtype &ctype) {
    // one report per duplicate pair: the earlier field in ctype order stays silent, the
    // later one names it
    amc::FField *dup = NULL;
    if (field.c_fpbuf) {
        ind_beg(amc::ctype_c_field_curs,other,ctype) {
            if (&other == &field) {
                break;
            }
            if (other.c_fpbuf && other.c_fpbuf->field_number == field.c_fpbuf->field_number) {
                dup = &other;
                break;
            }
        }ind_end;
    }
    if (dup) {
        prerr("amc.pbuf_field_number"
              <<Keyval("field",field.field)
              <<Keyval("field_number",field.c_fpbuf->field_number)
              <<Keyval("dup",dup->field)
              <<Keyval("comment","duplicate protobuf field number within one ctype"));
        algo_lib::_db.exit_code++;
    }
    if (!field.c_fpbuf && field.reftype == dmmeta_Reftype_reftype_Base && PbufWirefldQ(*field.p_arg)) {
        prerr("amc.pbuf_base"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("comment","a cpbuf ctype cannot inherit wire fields; the base's fields would be absent from this message"));
        algo_lib::_db.exit_code++;
    }
    amc::FPbtype *pbtype = field.c_fpbuf ? amc::ind_pbtype_Find(field.c_fpbuf->pb_type) : NULL;
    bool wirefld = field.c_fpbuf != NULL;
    if (wirefld && field.reftype != dmmeta_Reftype_reftype_Val && field.reftype != dmmeta_Reftype_reftype_Tary && field.reftype != dmmeta_Reftype_reftype_Bitfld) {
        prerr("amc.pbuf_reftype"
              <<Keyval("field",field.field)
              <<Keyval("reftype",field.reftype)
              <<Keyval("comment","fpbuf requires a Val, Tary or Bitfld field; this reftype has no wire mapping"));
        algo_lib::_db.exit_code++;
    } else if (wirefld && !amc::WireStorableQ(field)) {
        prerr("amc.pbuf_store"
              <<Keyval("field",field.field)
              <<Keyval("reftype",field.reftype)
              <<Keyval("comment","fpbuf on a singular field with no generated Set; a substr, a falias or a cppfunc with set:N has a Get only"));
        algo_lib::_db.exit_code++;
    } else if (wirefld && pbtype && ch_N(pbtype->argtype) && field.arg != pbtype->argtype) {
        prerr("amc.pbuf_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("pb_type",pbtype->pbtype)
              <<Keyval("argtype",pbtype->argtype)
              <<Keyval("comment","field arg incompatible with pb_type; the lib_pb codec accepts only argtype"));
        algo_lib::_db.exit_code++;
    } else if (wirefld && pbtype && pbtype->pbtype == "message" && !field.p_arg->c_cpbuf) {
        prerr("amc.pbuf_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("pb_type",pbtype->pbtype)
              <<Keyval("comment","pb_type message requires a cpbuf arg with its own codec"));
        algo_lib::_db.exit_code++;
    } else if (wirefld && pbtype && pbtype->pbtype == "enum" && !amc::WireEnumQ(*field.p_arg)) {
        prerr("amc.pbuf_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("pb_type",pbtype->pbtype)
              <<Keyval("comment","pb_type enum requires an arg with an fconst-carrying i32 value field"));
        algo_lib::_db.exit_code++;
    } else if (wirefld && pbtype && field.c_fpbuf->packed && (field.reftype != dmmeta_Reftype_reftype_Tary || pbtype->wire_type == 2)) {
        prerr("amc.pbuf_packed"
              <<Keyval("field",field.field)
              <<Keyval("reftype",field.reftype)
              <<Keyval("pb_type",pbtype->pbtype)
              <<Keyval("comment","packed applies only to a repeated field of a varint or fixed pb_type"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Check that every fpbuf field names a known protobuf type: pb_type needs an
// amcdb.pbtype row binding it to its wire type and lib_pb codec functions.  An
// unknown pb_type emits an encoder that writes a tag with no payload.
// The field number is bounded by the wire tag: a number at or above 2^29 aliases
// another field, 0 is an illegal tag, and 19000..19999 is reserved for protobuf
// itself.  Duplicate numbers in one ctype emit two identical case labels.
// The field's shape must fit pb_type, because the codec substitutes the field access
// into lib_pb calls: a wrong arg, a non-cpbuf arg under message, an arg without the
// enum shape (WireEnumQ) under enum, or a reftype other than Val, Tary or Bitfld
// generates code that does not compile, as does a singular field that only a Set amc
// never generates could store.
// An fpbuf row on a ctype with no cpbuf row generates nothing, so reject it.
// cpbuf.syntax must name a dmmeta.pbsyntax row (implicit presence or not); acr -check
// rejects it too, but amc also reads a schema from -in_dir.  A dmmeta.fpbufalways row must
// name a singular field outside any oneof.
void amc::gen_check_pbuf() {
    ind_beg(amc::_db_cpbuf_curs,cpbuf,amc::_db) {
        if (!amc::ind_pbsyntax_Find(cpbuf.syntax)) {
            prerr("amc.pbuf_syntax"
                  <<Keyval("ctype",cpbuf.ctype)
                  <<Keyval("syntax",cpbuf.syntax)
                  <<Keyval("comment","unknown cpbuf syntax, expected a dmmeta.pbsyntax value"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
    ind_beg(amc::_db_fpbuf_curs,fpbuf,amc::_db) {
        if (!amc::ind_pbtype_Find(fpbuf.pb_type)) {
            prerr("amc.pbuf_type"
                  <<Keyval("field",fpbuf.field)
                  <<Keyval("pb_type",fpbuf.pb_type)
                  <<Keyval("comment","unknown pb_type, expected an amcdb.pbtype value"));
            algo_lib::_db.exit_code++;
        }
        if (fpbuf.field_number == 0 || fpbuf.field_number >= (u32(1) << 29)) {
            prerr("amc.pbuf_field_number"
                  <<Keyval("field",fpbuf.field)
                  <<Keyval("field_number",fpbuf.field_number)
                  <<Keyval("comment","protobuf field number must be in [1, 2^29-1] to fit the wire tag"));
            algo_lib::_db.exit_code++;
        } else if (fpbuf.field_number >= 19000 && fpbuf.field_number <= 19999) {
            prerr("amc.pbuf_field_number"
                  <<Keyval("field",fpbuf.field)
                  <<Keyval("field_number",fpbuf.field_number)
                  <<Keyval("comment","protobuf reserves field numbers 19000..19999 for its own implementation"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
    // always-write drops the presence guard of a singular field; a repeated field has no
    // guard to drop, and a oneof member written unguarded overwrites the member that is set
    ind_beg(amc::_db_fpbufalways_curs,fpbufalways,amc::_db) {
        amc::FField *field = amc::ind_field_Find(fpbufalways.field);
        if (field && (field->reftype == dmmeta_Reftype_reftype_Tary || field->c_fpbufcase)) {
            prerr("amc.pbuf_always"
                  <<Keyval("field",fpbufalways.field)
                  <<Keyval("comment","dmmeta.fpbufalways names a singular field outside any oneof"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
    ind_beg(amc::_db_ctype_curs,ctype,amc::_db) {
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            if (field.c_fpbuf && !ctype.c_cpbuf) {
                prerr("amc.pbuf_ctype"
                      <<Keyval("field",field.field)
                      <<Keyval("ctype",ctype.ctype)
                      <<Keyval("comment","fpbuf requires a cpbuf row on the field's ctype; without one no codec is generated"));
                algo_lib::_db.exit_code++;
            } else if (ctype.c_cpbuf) {
                CheckPbufField(field,ctype);
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// True if FPBUFCASE is the first variant of its oneof in ctype order.  The oneof is
// checked as a group and reported on this variant, so a malformed oneof draws one
// diagnostic.
static bool FirstCaseQ(amc::FFpbufcase &fpbufcase) {
    bool ret = true;
    ind_beg(amc::ctype_c_fpbufcase_curs,other,*fpbufcase.p_field->p_ctype) {
        if (&other == &fpbufcase) {
            break;
        }
        if (oneof_Get(other) == oneof_Get(fpbufcase)) {
            ret = false;
            break;
        }
    }ind_end;
    return ret;
}

// True if every variant of FPBUFCASE's oneof is a member of PMASKFLD.
static bool AllCaseMemberQ(amc::FFpbufcase &fpbufcase, amc::FPmaskfld &pmaskfld) {
    bool ret = true;
    ind_beg(amc::ctype_c_fpbufcase_curs,other,*fpbufcase.p_field->p_ctype) {
        if (oneof_Get(other) == oneof_Get(fpbufcase) && !amc::FindMember(*other.p_field,&pmaskfld)) {
            ret = false;
        }
    }ind_end;
    return ret;
}

// True if some presence mask has every variant of FPBUFCASE's oneof as a member.
static bool SharedPmaskQ(amc::FFpbufcase &fpbufcase) {
    bool ret = false;
    ind_beg(amc::field_c_pmaskfld_member_curs,member,*fpbufcase.p_field) {
        if (AllCaseMemberQ(fpbufcase,*member.p_pmaskfld)) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Check that the variants of every oneof share one presence mask.  A oneof is a
// union: at most one variant may be set, and the encoder must write at most one.
// With variants a and b and no mask, the encoder guards each field with the proto3
// default test, so a record with both nonzero writes both field numbers and the peer
// keeps the last.  Variants on two different masks fail the same way, because the
// sibling bits a store clears live on the mask it writes.
// So the mutual exclusion lives in one mask: a store sets the variant's bit and
// clears every sibling's bit on that mask, and the encoder's presence guard is true
// for at most one.  This runs after gen_pmask, which derives the mask's member set
// (a pmaskfld with no member rows takes every field of the ctype).
void amc::gen_check_pbufcase() {
    ind_beg(amc::_db_fpbufcase_curs,fpbufcase,amc::_db) {
        if (FirstCaseQ(fpbufcase) && !SharedPmaskQ(fpbufcase)) {
            prerr("amc.pbuf_oneof"
                  <<Keyval("fpbufcase",fpbufcase.fpbufcase)
                  <<Keyval("ctype",fpbufcase.p_field->p_ctype->ctype)
                  <<Keyval("comment","every variant of a oneof must be a member of one shared pmask; without it the encoder writes every non-default variant"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the C++ condition under which singular FIELD of record 'parent' is written, by
// the encoder and the JSON printer alike, or an empty string when it is always written.
// R must set $fldval.  A field with a presence bit is written when the bit is set; under
// implicit presence a scalar equal to its zero value is not written (an empty submessage
// is still bytes).
static tempstr GuardExpr(algo_lib::Replscope &R, amc::FField &field, amc::FPbtype &pbtype, bool implicit_presence) {
    tempstr ret;
    if (c_pmaskfld_member_N(field) > 0) {
        ret << PresentQExpr(field,"parent");
    } else if (implicit_presence && pbtype.pbtype != "message") {
        ret << Subst(R,pbtype.nondflt);
    }
    return ret;
}

// Return the suffix of the functions of FIELD's JSON form (lib_json::JsonForm<Form>,
// lib_pb::JsonRead<Form>, lib_pb::TreeText<Form>): the dmmeta.jsonform row its
// dmmeta.fpbufjson row names, or else its pb_type's, in CamelCase (real -> Real).
static tempstr JsonForm(amc::FField &field, amc::FPbtype &pbtype) {
    tempstr ret;
    algo::strptr_PrintCamel(field.c_fpbufjson ? strptr(field.c_fpbufjson->json) : strptr(pbtype.json), ret);
    return ret;
}

// Return the proto3 JSON name of FIELD: its name in lowerCamelCase, each underscore
// dropped and the letter after it raised.
static tempstr JsonName(amc::FField &field) {
    tempstr ret;
    strptr name = name_Get(field);
    for (int i = 0; i < elems_N(name); i++) {
        if (name[i] == '_' && i + 1 < elems_N(name)) {
            i++;
            ret << char(toupper(name[i]));
        } else if (name[i] != '_') {
            ret << name[i];
        }
    }
    return ret;
}

// Emit the encode call for a single scalar value.  R must set $buf, $fldval,
// $fldname and $Argtype.
static void EmitEncode(algo_lib::Replscope &R, amc::FFunc &func, amc::FPbtype &pbtype) {
    if (pbtype.pbtype == "message") {
        // the child goes into $buf in place behind its length (lib_pb::EndSubmsg)
        Ins(&R,func.body,"i64 $fldname_at = lib_pb::BeginSubmsg($buf);");
        Ins(&R,func.body,"$Argtype_PbufEncode($buf,$fldval);");
        Ins(&R,func.body,"lib_pb::EndSubmsg($buf,$fldname_at);");
    } else {
        Set(R,"$Suffix",pbtype.suffix);
        Set(R,"$encval",pbtype.encval);
        Ins(&R,func.body,"lib_pb::Encode$Suffix($buf,$encval);");
    }
}

// Emit the decode call for a single scalar value.  R must set $buf, $fldval,
// $fldname and $Argtype.
static void EmitDecode(algo_lib::Replscope &R, amc::FFunc &func, amc::FPbtype &pbtype) {
    if (pbtype.pbtype == "message") {
        Ins(&R,func.body,"algo::memptr $fldname_sub;");
        Ins(&R,func.body,"ok = ok && lib_pb::DecodeSubmsg($buf,$fldname_sub);");
        Ins(&R,func.body,"ok = ok && $Argtype_PbufDecode($fldname_sub,$fldval);");
    } else {
        Set(R,"$Suffix",pbtype.suffix);
        Set(R,"$decval",pbtype.decval);
        Ins(&R,func.body,"ok = ok && lib_pb::Decode$Suffix($buf,$decval);");
    }
}

// Emit the read of one value of FIELD into its record 'parent': from the wire when JSON
// is false, from the lib_json node $node when it is true.  A repeated field allocates an
// element and counts the bytes its array reserved for it, which grow by doubling from four
// elements (algo_lib::WireDecodeAlloc); a singular field with no member of its
// own, or one whose Set does more than store, is read into a temporary and stored through
// its Set, a message merging into the value it held; a field with a presence bit is
// marked present.  R must set $buf or $node, $fldname and $Argtype.
static void EmitStore(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field, amc::FPbtype &pbtype, bool json) {
    bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
    bool need_set = !repeated && amc::StoreViaSetQ(field);
    bool set_marks_present = need_set && amc::SetMarksPresentQ(field);
    if (repeated) {
        Set(R,"$fldval",tempstr() << name_Get(field) << "_Alloc(parent)");
        Ins(&R,func.body,"u64 $fldname_max0 = parent.$fldname_max;");
    } else if (need_set) {
        tempstr decl;
        decl << Subst(R,"$Argtype $fldname_tmp");
        if (pbtype.pbtype == "message") {
            decl << "(" << FieldvalExpr(field.p_ctype,field,"parent") << ")";
        } else {
            decl << Subst(R," = $Argtype()");
        }
        Ins(&R,func.body,tempstr() << decl << ";");
        Set(R,"$fldval","$fldname_tmp");
    } else {
        Set(R,"$fldval",tempstr() << "parent." << name_Get(field));
    }
    if (!json) {
        EmitDecode(R,func,pbtype);
    } else if (pbtype.pbtype == "message") {
        Ins(&R,func.body,"ok = ok && $Argtype_JsonDecode($node,$fldval);");
    } else {
        Set(R,"$Form",JsonForm(field,pbtype));
        Set(R,"$decval",pbtype.decval);
        Ins(&R,func.body,"ok = ok && lib_pb::JsonRead$Form($node,$decval);");
    }
    if (repeated) {
        Ins(&R,func.body,"ok = ok && algo_lib::WireDecodeAlloc(i64(parent.$fldname_max - $fldname_max0) * i64(sizeof($Argtype)));");
    }
    if (need_set) {
        Ins(&R,func.body,tempstr() << AssignExpr(field,"parent",Subst(R,"$fldname_tmp"),false) << ";");
    }
    if (c_pmaskfld_member_N(field) > 0 && !set_marks_present) {
        SetPresent(func,"parent",field);
    }
}

// Emit the encoder of FIELD, a field of a protobuf message with codec type PBTYPE, into FUNC:
// its tag and value, guarded by its presence unless dmmeta.fpbufalways names it.
static void EmitEncodeField(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field, amc::FPbtype &pbtype, bool implicit_presence) {
    bool packed = field.c_fpbuf->packed;
    bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
    int wire_type = pbtype.wire_type;
    Set(R, "$Argtype", field.p_arg->cpp_type);
    Set(R, "$fldname", name_Get(field));
    Set(R, "$fldnum", tempstr() << field.c_fpbuf->field_number);
    Set(R, "$wiretype", tempstr() << wire_type);
    Set(R, "$buf", "buf");
    if (repeated) {
        if (packed && wire_type != 2) {
            // Packed repeated: encode all values into temp buf, emit as length-delimited
            Ins(&R,func.body,"if ($fldname_N(parent) > 0) {");
            Ins(&R,func.body,"algo::ByteAry $fldname_packed;");
            Set(R,"$buf","$fldname_packed");
            Ins(&R,func.body,"ind_beg($Cpptype_$fldname_curs,$fldname,parent) {");
            Set(R,"$fldval","$fldname");
            EmitEncode(R,func,pbtype);
            Ins(&R,func.body,"}ind_end;");
            Set(R,"$buf","buf");
            Ins(&R,func.body,"lib_pb::EncodeTag($buf,$fldnum,2);");
            Ins(&R,func.body,"lib_pb::EncodeBytes($buf,ary_Getary($fldname_packed));");
            Ins(&R,func.body,"}");
        } else {
            // Non-packed repeated: emit tag+value per element
            Ins(&R,func.body,"ind_beg($Cpptype_$fldname_curs,$fldname,parent) {");
            Ins(&R,func.body,"lib_pb::EncodeTag($buf,$fldnum,$wiretype);");
            Set(R,"$fldval","$fldname");
            EmitEncode(R,func,pbtype);
            Ins(&R,func.body,"}ind_end;");
        }
    } else {
        // Singular field: read through FieldvalExpr, which routes bitfld/fbigend/fldfunc
        // fields through their Get accessor
        Set(R,"$fldval",FieldvalExpr(field.p_ctype,field,"parent"));
        tempstr guard = field.c_fpbufalways ? tempstr() : GuardExpr(R,field,pbtype,implicit_presence);
        if (ch_N(guard)) {
            Ins(&R,func.body,tempstr() << "if (" << guard << ") {");
        }
        Ins(&R,func.body,"lib_pb::EncodeTag($buf,$fldnum,$wiretype);");
        EmitEncode(R,func,pbtype);
        if (ch_N(guard)) {
            Ins(&R,func.body,"}");
        }
    }
}

// Generate the protobuf codec of a cpbuf ctype: the encoder (write each fpbuf field
// to a byte array, in field order, or in reverse field order for a dmmeta.cpbufrev message,
// as the Collector's pdata writes) when DIR is 0, the decoder (a tag-driven switch reading a
// memptr) when DIR is 1.
void amc::PbufCodec(int dir) {
    bool encode = dir == 0;
    bool decode = !encode;
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    bool rev = ctype.c_cpbufrev != NULL;
    if (ctype.c_cpbuf) {
        // gen_check_pbuf rejects an unknown syntax and withholds output; the emission below
        // reads it as explicit presence
        amc::FPbsyntax *pbsyntax = amc::ind_pbsyntax_Find(ctype.c_cpbuf->syntax);
        bool implicit_presence = pbsyntax && pbsyntax->implicit_presence;
        Set(R, "$Cpptype", ctype.cpp_type);
        Set(R, "$Name", name_Get(ctype));
        amc::FFunc &func = amc::CreateCurFunc(true);
        if (encode) {
            Ins(&R, func.ret, "void", false);
            AddProtoArg(func, Refto("algo::ByteAry"), "buf");
        }
        if (decode) {
            AddRetval(func, "bool", "ok", "true");
            AddProtoArg(func, Refto("algo::memptr"), "buf");
        }
        AddProtoArg(func, Refto(ctype.cpp_type), "parent");
        if (decode) {
            // Tag-driven decode loop
            Ins(&R,func.body,"ok = algo_lib::WireDecodeBegin();");
            Ins(&R,func.body,"while (ok && elems_N(buf) > 0) {");
            Ins(&R,func.body,"u32 pb_field_number(0);");
            Ins(&R,func.body,"u8 pb_wire_type(0);");
            Ins(&R,func.body,"ok = lib_pb::DecodeTag(buf,pb_field_number,pb_wire_type);");
            Ins(&R,func.body,"if (!ok) {");
            Ins(&R,func.body,"    break;");
            Ins(&R,func.body,"}");
            Ins(&R,func.body,"switch (pb_field_number) {");
        }
        Set(R, "$buf", "buf");
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            bool pbfld = field.c_fpbuf && field.reftype != dmmeta_Reftype_reftype_Base;
            amc::FPbtype *pbtype = pbfld ? amc::ind_pbtype_Find(field.c_fpbuf->pb_type) : NULL;
            if (pbtype) {// unknown pb_type: rejected by gen_check_pbuf, emit nothing
                u32 field_number = field.c_fpbuf->field_number;
                bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
                int wire_type = pbtype->wire_type;
                bool has_pmask = c_pmaskfld_member_N(field) > 0;
                Set(R, "$Argtype", field.p_arg->cpp_type);
                Set(R, "$fldname", name_Get(field));
                Set(R, "$fldnum", tempstr() << field_number);
                Set(R, "$wiretype", tempstr() << wire_type);
                if (decode) {
                    // a known field number with a wire type other than the declared one is skipped by
                    // its own wire type, like an unknown field, and not decoded as the declared type
                    Ins(&R,func.body,"case $fldnum: {");
                    if (repeated && wire_type != 2) {
                        // Repeated primitive: parsers accept both the packed (length-delimited) and the
                        // one-element-per-tag form, whatever the declared packed flag
                        Ins(&R,func.body,"if (pb_wire_type == 2) {");
                        Ins(&R,func.body,"algo::memptr $fldname_packed;");
                        Ins(&R,func.body,"ok = ok && lib_pb::DecodeSubmsg($buf,$fldname_packed);");
                        Set(R,"$buf","$fldname_packed");
                        Ins(&R,func.body,"while (ok && elems_N($buf) > 0) {");
                        Set(R,"$fldval",tempstr() << name_Get(field) << "_Alloc(parent)");
                        Ins(&R,func.body,"u64 $fldname_max0 = parent.$fldname_max;");
                        EmitDecode(R,func,*pbtype);
                        Ins(&R,func.body,"ok = ok && algo_lib::WireDecodeAlloc(i64(parent.$fldname_max - $fldname_max0) * i64(sizeof($Argtype)));");
                        Ins(&R,func.body,"}");
                        Set(R,"$buf","buf");
                        if (has_pmask) {
                            SetPresent(func,"parent",field);
                        }
                        Ins(&R,func.body,"} else if (pb_wire_type == $wiretype) {");
                        EmitStore(R,func,field,*pbtype,false);
                    } else {
                        Ins(&R,func.body,"if (pb_wire_type == $wiretype) {");
                        EmitStore(R,func,field,*pbtype,false);
                    }
                    Ins(&R,func.body,"} else {");
                    Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
                    Ins(&R,func.body,"}");
                    Ins(&R,func.body,"} break;");
                }
            }
        }ind_end;
        // the encoder writes the fields in field order, or in reverse for a cpbufrev message
        for (i64 i = 0; encode && i < c_field_N(ctype); i++) {
            amc::FField &field = c_field_qFind(ctype, rev ? c_field_N(ctype) - 1 - i : i);
            bool pbfld = field.c_fpbuf && field.reftype != dmmeta_Reftype_reftype_Base;
            if (amc::FPbtype *pbtype = pbfld ? amc::ind_pbtype_Find(field.c_fpbuf->pb_type) : NULL) {
                EmitEncodeField(R, func, field, *pbtype, implicit_presence);
            }
        }
        if (decode) {
            // Default case: skip unknown fields
            Ins(&R,func.body,"default:");
            Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
            Ins(&R,func.body,"break;");
            Ins(&R,func.body,"}"); // switch
            Ins(&R,func.body,"}"); // while
            Ins(&R,func.body,"algo_lib::WireDecodeEnd();");
        }
    }
}

// Emit the JSON print of one value $fldval of FIELD into 'out': a message recurses, and
// any other value is written by lib_json::JsonForm<Form> and stops the print past 'max'.
static void EmitJsonPrint(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field, amc::FPbtype &pbtype) {
    if (pbtype.pbtype == "message") {
        Ins(&R,func.body,"ok = $Argtype_PbufJson($fldval,out,max);");
    } else {
        Set(R,"$Form",JsonForm(field,pbtype));
        Set(R,"$encval",pbtype.encval);
        Ins(&R,func.body,"lib_json::JsonForm$Form(out,$encval);");
        Ins(&R,func.body,"ok = ch_N(out) <= max;");
    }
}

// Generate $Name_PbufJson of a cpbuf ctype: append the record as a proto3 JSON object
// to OUT, each field under its JSON name (JsonName) in the form its pb_type or its
// dmmeta.fpbufjson row gives.  A singular field prints when the encoder would write it
// (GuardExpr), a repeated one as an array when it has an element.  Return false once
// OUT passes MAX bytes; OUT then holds a partial object.
void amc::tfunc_Ctype_PbufJson() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FPbsyntax *pbsyntax = ctype.c_cpbuf ? amc::ind_pbsyntax_Find(ctype.c_cpbuf->syntax) : NULL;
    if (pbsyntax) {
        Set(R,"$Cpptype",ctype.cpp_type);
        amc::FFunc &func = amc::CreateCurFunc(true);
        AddRetval(func,"bool","ok","true");
        AddProtoArg(func,Refto(ctype.cpp_type),"parent");
        AddProtoArg(func,Refto("algo::cstring"),"out");
        AddProtoArg(func,"i64","max");
        Ins(&R,func.body,"algo::ListSep pb_ls(\",\");");
        Ins(&R,func.body,"out << '{';");
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            amc::FPbtype *pbtype = field.c_fpbuf ? amc::ind_pbtype_Find(field.c_fpbuf->pb_type) : NULL;
            if (pbtype) {
                Set(R,"$Argtype",field.p_arg->cpp_type);
                Set(R,"$fldname",name_Get(field));
                Set(R,"$jsonname",JsonName(field));
                if (field.reftype == dmmeta_Reftype_reftype_Tary) {
                    Ins(&R,func.body,"if (ok && $fldname_N(parent) > 0) {");
                    Ins(&R,func.body,"out << pb_ls << \"\\\"$jsonname\\\":[\";");
                    Ins(&R,func.body,"algo::ListSep $fldname_ls(\",\");");
                    Ins(&R,func.body,"ind_beg($Cpptype_$fldname_curs,$fldname,parent) {");
                    Ins(&R,func.body,"if (ok) {");
                    Ins(&R,func.body,"out << $fldname_ls;");
                    Set(R,"$fldval","$fldname");
                    EmitJsonPrint(R,func,field,*pbtype);
                    Ins(&R,func.body,"}");
                    Ins(&R,func.body,"}ind_end;");
                    Ins(&R,func.body,"out << ']';");
                    Ins(&R,func.body,"}");
                } else {
                    Set(R,"$fldval",FieldvalExpr(field.p_ctype,field,"parent"));
                    tempstr guard = GuardExpr(R,field,*pbtype,pbsyntax->implicit_presence);
                    Ins(&R,func.body,tempstr() << "if (ok" << (ch_N(guard) ? " && " : "") << guard << ") {");
                    Ins(&R,func.body,"out << pb_ls << \"\\\"$jsonname\\\":\";");
                    EmitJsonPrint(R,func,field,*pbtype);
                    Ins(&R,func.body,"}");
                }
            }
        }ind_end;
        Ins(&R,func.body,"out << '}';");
        Ins(&R,func.body,"ok = ok && ch_N(out) <= max;");
    }
}

// Emit, for PbufTree, the read of one value of FIELD from $buf into the local 'v' and the
// expression the tree writer takes; set $treeval to that expression and $nondflt to the test
// that it differs from the proto3 default.  A string or bytes value stays a view of the wire.
static void EmitTreeValue(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field, amc::FPbtype &pbtype) {
    tempstr form(JsonForm(field,pbtype));
    if (pbtype.pbtype == "string" || pbtype.pbtype == "bytes") {
        Ins(&R,func.body,"algo::memptr v;");
        Ins(&R,func.body,"ok = ok && lib_pb::DecodeSubmsg($buf,v);");
        Set(R,"$treeval",form == "String" ? "algo::memptr_ToStrptr(v)" : "v");
        Set(R,"$nondflt","elems_N(v) > 0");
    } else {
        strptr argtype = pbtype.pbtype == "enum" ? strptr("i32") : strptr(Pathcomp(pbtype.argtype,".RR"));
        Set(R,"$vtype",argtype);
        Set(R,"$Suffix",pbtype.suffix);
        Ins(&R,func.body,"$vtype v = $vtype();");
        Ins(&R,func.body,"ok = ok && lib_pb::Decode$Suffix($buf,v);");
        Set(R,"$treeval","v");
        Set(R,"$nondflt",pbtype.pbtype == "bool" ? "v" : "v != 0");
    }
    Set(R,"$Form",form);
}

// Emit, for PbufTree, the append of the value $treeval as a new element of the array
// $fldname_node, written by lib_pb::TreeText$Form.
static void EmitTreeElem(algo_lib::Replscope &R, amc::FFunc &func) {
    Ins(&R,func.body,"if (ok) {");
    Ins(&R,func.body,"    lib_json::FNode &elem = lib_json::NewFieldVal($fldname_node,lib_json_FNode_type_null,algo::strptr());");
    Ins(&R,func.body,"    elem.type = lib_pb::TreeText$Form(elem.value,$treeval);");
    Ins(&R,func.body,"}");
}

// Emit, for PbufTree, the delete of the nodes of the other members of FIELD's oneof, so the
// member the wire sets last is the one the object holds, as protobuf reads a oneof.  In a
// merge (pb_merge) a member's node is found by name.
static void EmitTreeOneofClear(algo_lib::Replscope &R, amc::FFunc &func, amc::FCtype &ctype, amc::FField &field) {
    if (field.c_fpbufcase) {
        ind_beg(amc::ctype_c_field_curs,other,ctype) {
            bool sibling = &other != &field && other.c_fpbufcase && oneof_Get(*other.c_fpbufcase) == oneof_Get(*field.c_fpbufcase);
            if (sibling) {
                Set(R,"$othername",name_Get(other));
                Set(R,"$otherjson",JsonName(other));
                Ins(&R,func.body,"if (pb_merge && !$othername_node) {");
                Ins(&R,func.body,"    $othername_node = lib_json::FindMapValue(&obj,\"$otherjson\");");
                Ins(&R,func.body,"}");
                Ins(&R,func.body,"if ($othername_node) {");
                Ins(&R,func.body,"    lib_json::node_Delete(*$othername_node->p_parent);");
                Ins(&R,func.body,"    $othername_node = NULL;");
                Ins(&R,func.body,"}");
            }
        }ind_end;
    }
}

// Generate $Name_PbufTree of a cpbuf ctype: read the protobuf bytes BUF straight into OBJ, a
// lib_json object, as the nodes a parse of the record's PbufJson text makes, with no record
// and no text in between.  A field becomes its node in wire order; a singular field the wire
// repeats takes its last value, as protobuf reads it, a message merging into its object and a
// list growing, a scalar rewritten in its node in O(1), its default included; a call on an
// object that already holds nodes finds them by name.  A singular field at its proto3 default,
// with no presence bit, makes no node when the wire sends it once,
// as PbufJson prints none.  Strings and bytes are read as views of BUF.  Return false for
// bytes that do not decode, past lib_pb's decode depth, or past the nodes lib_pb::TreeBegin
// allowed (lib_pb::TreeRoomQ, checked after each field); OBJ then holds a partial object.
void amc::tfunc_Ctype_PbufTree() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    amc::FPbsyntax *pbsyntax = ctype.c_cpbuf ? amc::ind_pbsyntax_Find(ctype.c_cpbuf->syntax) : NULL;
    if (pbsyntax) {
        amc::FFunc &func = amc::CreateCurFunc(true);
        AddRetval(func,"bool","ok","true");
        AddProtoArg(func,Refto("algo::memptr"),"buf");
        AddProtoArg(func,Refto("lib_json::FNode"),"obj");
        ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.c_fpbuf && amc::ind_pbtype_Find(field.c_fpbuf->pb_type)) {
            Set(R,"$fldname",name_Get(field));
            Ins(&R,func.body,"lib_json::FNode *$fldname_node = NULL;");
        }ind_end;
        // an object that holds nodes at entry is a message the wire repeated: its nodes are found
        Ins(&R,func.body,"bool pb_merge = lib_json::c_child_N(obj) > 0;");
        Ins(&R,func.body,"ok = algo_lib::WireDecodeBegin();");
        Ins(&R,func.body,"while (ok && elems_N(buf) > 0) {");
        Ins(&R,func.body,"u32 pb_field_number(0);");
        Ins(&R,func.body,"u8 pb_wire_type(0);");
        Ins(&R,func.body,"ok = lib_pb::DecodeTag(buf,pb_field_number,pb_wire_type);");
        Ins(&R,func.body,"if (!ok) {");
        Ins(&R,func.body,"    break;");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"switch (pb_field_number) {");
        ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.c_fpbuf) {
            amc::FPbtype *pbtype = amc::ind_pbtype_Find(field.c_fpbuf->pb_type);
            if (pbtype) {
                bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
                bool message = pbtype->pbtype == "message";
                bool present = c_pmaskfld_member_N(field) > 0 || !pbsyntax->implicit_presence;
                Set(R,"$Argtype",field.p_arg->cpp_type);
                Set(R,"$fldname",name_Get(field));
                Set(R,"$fldnum",tempstr() << field.c_fpbuf->field_number);
                Set(R,"$wiretype",tempstr() << int(pbtype->wire_type));
                Set(R,"$jsonname",JsonName(field));
                Set(R,"$buf","buf");
                Ins(&R,func.body,"case $fldnum: {");
                Ins(&R,func.body,"if (pb_merge && !$fldname_node) {");
                Ins(&R,func.body,"    $fldname_node = lib_json::FindMapValue(&obj,\"$jsonname\");");
                Ins(&R,func.body,"}");
                Ins(&R,func.body,"if (pb_wire_type == $wiretype) {");
                EmitTreeOneofClear(R,func,ctype,field);
                if (message) {
                    Ins(&R,func.body,"algo::memptr sub;");
                    Ins(&R,func.body,"ok = ok && lib_pb::DecodeSubmsg(buf,sub);");
                    if (repeated) {
                        Ins(&R,func.body,"$fldname_node = $fldname_node ? $fldname_node : &lib_json::NewArrayNode(&obj,\"$jsonname\");");
                        Ins(&R,func.body,"ok = ok && $Argtype_PbufTree(sub,lib_json::NewObjectNode($fldname_node));");
                    } else {
                        Ins(&R,func.body,"$fldname_node = $fldname_node ? $fldname_node : &lib_json::NewObjectNode(&obj,\"$jsonname\");");
                        Ins(&R,func.body,"ok = ok && $Argtype_PbufTree(sub,*$fldname_node);");
                    }
                } else if (repeated) {
                    EmitTreeValue(R,func,field,*pbtype);
                    Ins(&R,func.body,"$fldname_node = $fldname_node ? $fldname_node : &lib_json::NewArrayNode(&obj,\"$jsonname\");");
                    EmitTreeElem(R,func);
                } else {
                    EmitTreeValue(R,func,field,*pbtype);
                    // the wire's last value of a singular field wins, written into its node
                    Ins(&R,func.body,present ? "if (ok) {" : "if (ok && ($fldname_node || $nondflt)) {");
                    Ins(&R,func.body,"    $fldname_node = $fldname_node ? $fldname_node : &lib_json::NewFieldVal(&obj,lib_json_FNode_type_null,\"$jsonname\");");
                    Ins(&R,func.body,"    ch_RemoveAll($fldname_node->value);");
                    Ins(&R,func.body,"    $fldname_node->type = lib_pb::TreeText$Form($fldname_node->value,$treeval);");
                    Ins(&R,func.body,"}");
                }
                if (repeated && !message && pbtype->wire_type != 2) {
                    // a repeated scalar comes packed (length-delimited) or one per tag
                    Ins(&R,func.body,"} else if (pb_wire_type == 2) {");
                    Ins(&R,func.body,"algo::memptr packed;");
                    Ins(&R,func.body,"ok = ok && lib_pb::DecodeSubmsg(buf,packed);");
                    Ins(&R,func.body,"while (ok && elems_N(packed) > 0) {");
                    Set(R,"$buf","packed");
                    EmitTreeValue(R,func,field,*pbtype);
                    // the list is made at its first element, as PbufJson prints no empty list
                    Ins(&R,func.body,"$fldname_node = $fldname_node ? $fldname_node : &lib_json::NewArrayNode(&obj,\"$jsonname\");");
                    EmitTreeElem(R,func);
                    Ins(&R,func.body,"ok = ok && lib_pb::TreeRoomQ();");
                    Ins(&R,func.body,"}");
                }
                Ins(&R,func.body,"} else {");
                Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
                Ins(&R,func.body,"}");
                Ins(&R,func.body,"} break;");
            }
        }ind_end;
        Ins(&R,func.body,"default:");
        Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
        Ins(&R,func.body,"break;");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"ok = ok && lib_pb::TreeRoomQ();");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"algo_lib::WireDecodeEnd();");
    }
}

// Generate $Name_JsonDecode of a cpbuf ctype: read the record from OBJ, a lib_json
// object of proto3 JSON, by the JSON names and forms PbufJson prints, and store each
// value as PbufDecode does (EmitStore).  A key no field names is skipped, as is a key
// holding null; a value of the wrong JSON type, or an enum by name (pbapi keeps no proto
// enum names), fails the read.  The depth and allocation bounds are PbufDecode's.
void amc::tfunc_Ctype_JsonDecode() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_cpbuf) {
        amc::FFunc &func = amc::CreateCurFunc(true);
        AddRetval(func,"bool","ok","true");
        AddProtoArg(func,Refto("lib_json::FNode"),"obj");
        AddProtoArg(func,Refto(ctype.cpp_type),"parent");
        Ins(&R,func.body,"ok = algo_lib::WireDecodeBegin() && obj.type == lib_json_FNode_type_object;");
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            amc::FPbtype *pbtype = field.c_fpbuf ? amc::ind_pbtype_Find(field.c_fpbuf->pb_type) : NULL;
            if (pbtype) {
                Set(R,"$Argtype",field.p_arg->cpp_type);
                Set(R,"$fldname",name_Get(field));
                Set(R,"$jsonname",JsonName(field));
                Ins(&R,func.body,"lib_json::FNode *$fldname_node = lib_pb::JsonField(obj,\"$jsonname\");");
                Ins(&R,func.body,"if (ok && $fldname_node) {");
                if (field.reftype == dmmeta_Reftype_reftype_Tary) {
                    Ins(&R,func.body,"ok = $fldname_node->type == lib_json_FNode_type_array;");
                    Ins(&R,func.body,"ind_beg(lib_json::node_c_child_curs,$fldname_elem,*$fldname_node) {");
                    Ins(&R,func.body,"if (ok) {");
                    Set(R,"$node","$fldname_elem");
                    EmitStore(R,func,field,*pbtype,true);
                    Ins(&R,func.body,"}");
                    Ins(&R,func.body,"}ind_end;");
                } else {
                    Set(R,"$node","*$fldname_node");
                    EmitStore(R,func,field,*pbtype,true);
                }
                Ins(&R,func.body,"}");
            }
        }ind_end;
        Ins(&R,func.body,"algo_lib::WireDecodeEnd();");
    }
}

void amc::tfunc_Ctype_PbufEncode() {
    PbufCodec(0);
}

void amc::tfunc_Ctype_PbufDecode() {
    PbufCodec(1);
}

// True if CTYPE is a protobuf message that the by-name functions select: it has a codec and
// reads and prints as a tuple.
static bool PbufTupleMsgQ(amc::FCtype &ctype) {
    return ctype.c_cpbuf && amc::HasStringReadQ(ctype) && amc::HasStringPrintQ(ctype);
}

// Emit into FUNC a switch over the hash of the name KEY (algo::strptr_Hash, which amc computes
// for each message at generation time) that runs BODY, with $Ctype, $Cpptype and $Name set,
// for the protobuf message of NS that KEY names: one hash and one string compare per call,
// whatever the count of messages.  Messages whose names share a hash share a case.
static void EmitByNameSwitch(algo_lib::Replscope &R, amc::FFunc &func, amc::FNs &ns, strptr key, strptr body) {
    Set(R, "$key", key);
    Ins(&R, func.body, "switch (algo::strptr_Hash(0, $key)) {");
    ind_beg(amc::ns_c_ctype_curs, ctype, ns) if (PbufTupleMsgQ(ctype)) {
        u32 hash = algo::strptr_Hash(0, ctype.ctype);
        // a message sharing a hash with an earlier one is emitted in that one's case
        bool first = true;
        bool before = true;
        ind_beg(amc::ns_c_ctype_curs, prior, ns) {
            before = before && &prior != &ctype;
            first = first && !(before && PbufTupleMsgQ(prior) && algo::strptr_Hash(0, prior.ctype) == hash);
        }ind_end;
        if (first) {
            Ins(&R, func.body, tempstr() << "case " << hash << "u: {");
            ind_beg(amc::ns_c_ctype_curs, member, ns) if (PbufTupleMsgQ(member) && algo::strptr_Hash(0, member.ctype) == hash) {
                Set(R, "$Ctype", member.ctype);
                Set(R, "$Cpptype", member.cpp_type);
                Set(R, "$Name", name_Get(member));
                Ins(&R, func.body, "if ($key == \"$Ctype\") {");
                Ins(&R, func.body, body);
                Ins(&R, func.body, "}");
            }ind_end;
            Ins(&R, func.body, "} break;");
        }
    }ind_end;
    Ins(&R, func.body, "default: break;");
    Ins(&R, func.body, "}");
}

// True if NS holds a protobuf message that the by-name functions select.
static bool PbufTupleNsQ(amc::FNs &ns) {
    bool ret = false;
    ind_beg(amc::ns_c_ctype_curs, ctype, ns) {
        ret = ret || PbufTupleMsgQ(ctype);
    }ind_end;
    return ret;
}

// Emit the by-name encoder of a protobuf namespace: read a tuple of any of its messages,
// selected by the tuple's head, and encode it.  A tool that takes messages as text (pbapi
// -encode) then needs no list of the namespace's messages.
void amc::tfunc_Ns_PbufEncodeTuple() {
    amc::FNs &ns = *amc::_db.genctx.p_ns;
    if (PbufTupleNsQ(ns)) {
        algo_lib::Replscope R;
        amc::FFunc &func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Read TUPLE, a tuple of a protobuf message of this namespace that its head names,");
        Ins(&R, func.comment, "and append its protobuf encoding to BUF.");
        Ins(&R, func.comment, "Return false, with BUF unchanged, for a head that names no message or a tuple that does not read.");
        Ins(&R, func.proto, "PbufEncodeTuple()", false);
        AddRetval(func, "bool", "ok", "false");
        AddProtoArg(func, "algo::ByteAry&", "buf");
        AddProtoArg(func, "algo::strptr", "tuple");
        Ins(&R, func.body, "algo::strptr head = algo::Pathcomp(tuple, \" LL\");");
        EmitByNameSwitch(R, func, ns, "head",
                         "    $Cpptype msg;\n"
                         "    ok = $Name_ReadStrptrMaybe(msg, tuple);\n"
                         "    if (ok) {\n"
                         "        $Name_PbufEncode(buf, msg);\n"
                         "    }");
    }
}

// Emit the by-name decoder of a protobuf namespace: decode bytes as the message a name
// selects and print it as a tuple, the inverse of PbufEncodeTuple.
void amc::tfunc_Ns_PbufDecodeTuple() {
    amc::FNs &ns = *amc::_db.genctx.p_ns;
    if (PbufTupleNsQ(ns)) {
        algo_lib::Replscope R;
        amc::FFunc &func = amc::CreateCurFunc();
        Ins(&R, func.comment, "Decode IN as the protobuf message of this namespace named CTYPE and append it to OUT");
        Ins(&R, func.comment, "as a tuple.  Return false for a name that names no message or bytes that do not decode.");
        Ins(&R, func.proto, "PbufDecodeTuple()", false);
        AddRetval(func, "bool", "ok", "false");
        AddProtoArg(func, "algo::strptr", "ctype");
        AddProtoArg(func, "algo::memptr", "in");
        AddProtoArg(func, "algo::cstring&", "out");
        EmitByNameSwitch(R, func, ns, "ctype",
                         "    $Cpptype msg;\n"
                         "    ok = $Name_PbufDecode(in, msg);\n"
                         "    if (ok) {\n"
                         "        $Name_Print(msg, out);\n"
                         "    }");
    }
}
