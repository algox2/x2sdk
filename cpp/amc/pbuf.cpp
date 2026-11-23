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

// True if CTYPE has the shape the pb_type enum codec compiles against: an
// fconst-carrying i32 'value' field.  The codec substitutes $fldval.value into the
// lib_pb varint calls, whose only overload binds i32&, so another integer type
// generates code that does not compile.
static bool PbufEnumQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        if (name_Get(field) == "value" && c_fconst_N(field) > 0 && field.arg == "i32") {
            ret = true;
        }
    }ind_end;
    return ret;
}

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

// True if the decoder's store into FIELD names a function amc generates.  A
// singular field whose value lives behind an accessor is stored through its Set,
// and only three shapes have one: an fbigend, a bitfld, and a cppfunc with set:Y.  A
// substr, a falias and a cppfunc with set:N have a Get and no Set.  A repeated field
// is always storable, because the decoder appends through Alloc.  Pinned by comptest
// amc.BadPbufStore.
static bool PbufStorableQ(amc::FField &field) {
    bool no_set = field.c_substr
        || field.c_falias
        || (field.c_cppfunc && !field.c_cppfunc->set);
    return field.reftype == dmmeta_Reftype_reftype_Tary || !no_set;
}

// True if a store through FIELD's generated Set already marks the field present in
// every pmask it belongs to.  Only the Val Set updates the pmask, and only for a
// field with a member of its own: a Bitfld's Set writes a slice of its source word
// and a fldfunc's Set goes through an accessor, neither of which touches a presence
// bit.
static bool SetMarksPresentQ(amc::FField &field) {
    return c_pmaskfld_member_N(field) > 0
        && field.reftype == dmmeta_Reftype_reftype_Val
        && !amc::FldfuncQ(field);
}

// True if the decoder's store into singular field FIELD must go through the
// generated Set and not into a member of the parent.  Two shapes need it.  A field
// with no member of its own (NoDirectMemberQ) offers only its accessor pair.  A
// field with fcond rows has a Set that moves the parent record between the lists its
// value selects, and a store into the member would leave that membership behind.
// A pmask membership also generates a Set, but the decoder marks presence itself
// through SetPresent (SetPresentForMember writes both, sibling-variant clear
// included), so such a field decodes into its member and is marked present after.
// Comptests amc.PbufStore and pbapi.DecodeOneof pin both halves.
static bool StoreViaSetQ(amc::FField &field) {
    return amc::NoDirectMemberQ(field) || c_fcond_N(field) > 0;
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
    } else if (wirefld && !PbufStorableQ(field)) {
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
    } else if (wirefld && pbtype && pbtype->pbtype == "enum" && !PbufEnumQ(*field.p_arg)) {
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
// enum shape (PbufEnumQ) under enum, or a reftype other than Val, Tary or Bitfld
// generates code that does not compile, as does a singular field that only a Set amc
// never generates could store.
// An fpbuf row on a ctype with no cpbuf row generates nothing, so reject it.
// cpbuf.syntax must name a dmmeta.pbsyntax row (implicit presence or not); acr -check
// rejects it too, but amc also reads a schema from -in_dir.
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

// Emit the encode call for a single scalar value.  R must set $buf, $fldval,
// $fldname and $Argtype.
static void EmitEncode(algo_lib::Replscope &R, amc::FFunc &func, amc::FPbtype &pbtype) {
    if (pbtype.pbtype == "message") {
        Ins(&R,func.body,"algo::ByteAry $fldname_buf;");
        Ins(&R,func.body,"$Argtype_PbufEncode($fldname_buf,$fldval);");
        Ins(&R,func.body,"lib_pb::EncodeBytes($buf,ary_Getary($fldname_buf));");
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

// Generate the protobuf codec of a cpbuf ctype: the encoder (write each fpbuf field
// to a byte array) when DIR is 0, the decoder (a tag-driven switch reading a memptr)
// when DIR is 1.
void amc::PbufCodec(int dir) {
    bool encode = dir == 0;
    bool decode = !encode;
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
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
                bool packed = field.c_fpbuf->packed;
                bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
                int wire_type = pbtype->wire_type;
                bool has_pmask = c_pmaskfld_member_N(field) > 0;
                Set(R, "$Argtype", field.p_arg->cpp_type);
                Set(R, "$fldname", name_Get(field));
                Set(R, "$fldnum", tempstr() << field_number);
                Set(R, "$wiretype", tempstr() << wire_type);
                if (encode) {
                    if (repeated) {
                        if (packed && wire_type != 2) {
                            // Packed repeated: encode all values into temp buf, emit as length-delimited
                            Ins(&R,func.body,"if ($fldname_N(parent) > 0) {");
                            Ins(&R,func.body,"algo::ByteAry $fldname_packed;");
                            Set(R,"$buf","$fldname_packed");
                            Ins(&R,func.body,"ind_beg($Cpptype_$fldname_curs,$fldname,parent) {");
                            Set(R,"$fldval","$fldname");
                            EmitEncode(R,func,*pbtype);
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
                            EmitEncode(R,func,*pbtype);
                            Ins(&R,func.body,"}ind_end;");
                        }
                    } else {
                        // Singular field: read through FieldvalExpr, which routes bitfld/fbigend/fldfunc
                        // fields through their Get accessor
                        Set(R,"$fldval",FieldvalExpr(field.p_ctype,field,"parent"));
                        bool has_guard = false;
                        if (has_pmask) {
                            // Optional with presence: emit only when the present bit is set
                            Ins(&R,func.body,tempstr() << "if (" << PresentQExpr(field,"parent") << ") {");
                            has_guard = true;
                        } else if (implicit_presence && pbtype->pbtype != "message") {
                            // Implicit presence: a scalar equal to its zero value is not written (an empty
                            // submessage is still bytes)
                            tempstr chk = Subst(R,pbtype->nondflt);
                            Ins(&R,func.body,tempstr() << "if (" << chk << ") {");
                            has_guard = true;
                        }
                        Ins(&R,func.body,"lib_pb::EncodeTag($buf,$fldnum,$wiretype);");
                        EmitEncode(R,func,*pbtype);
                        if (has_guard) {
                            Ins(&R,func.body,"}");
                        }
                    }
                }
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
                        EmitDecode(R,func,*pbtype);
                        Ins(&R,func.body,"}");
                        Set(R,"$buf","buf");
                        if (has_pmask) {
                            SetPresent(func,"parent",field);
                        }
                        Ins(&R,func.body,"} else if (pb_wire_type == $wiretype) {");
                        Set(R,"$fldval",tempstr() << name_Get(field) << "_Alloc(parent)");
                        EmitDecode(R,func,*pbtype);
                        if (has_pmask) {
                            SetPresent(func,"parent",field);
                        }
                    } else {
                        // One value per tag: decode into the record's own destination; a repeated
                        // field allocates per occurrence and a message merges.
                        bool need_set = !repeated && StoreViaSetQ(field);
                        bool set_marks_present = need_set && SetMarksPresentQ(field);
                        bool merge_tmp = need_set && pbtype->pbtype == "message";
                        Ins(&R,func.body,"if (pb_wire_type == $wiretype) {");
                        if (repeated) {
                            Set(R,"$fldval",tempstr() << name_Get(field) << "_Alloc(parent)");
                        } else if (need_set) {
                            tempstr decl;
                            decl << Subst(R,"$Argtype $fldname_tmp");
                            if (merge_tmp) {
                                decl << "(" << FieldvalExpr(field.p_ctype,field,"parent") << ")";
                            } else {
                                decl << Subst(R," = $Argtype()");
                            }
                            Ins(&R,func.body,tempstr() << decl << ";");
                            Set(R,"$fldval","$fldname_tmp");
                        } else {
                            Set(R,"$fldval",tempstr() << "parent." << name_Get(field));
                        }
                        EmitDecode(R,func,*pbtype);
                        if (need_set) {
                            Ins(&R,func.body,tempstr() << AssignExpr(field,"parent",Subst(R,"$fldname_tmp"),false) << ";");
                        }
                        if (has_pmask && !set_marks_present) {
                            SetPresent(func,"parent",field);
                        }
                    }
                    Ins(&R,func.body,"} else {");
                    Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
                    Ins(&R,func.body,"}");
                    Ins(&R,func.body,"} break;");
                }
            }
        }ind_end;
        if (decode) {
            // Default case: skip unknown fields
            Ins(&R,func.body,"default:");
            Ins(&R,func.body,"ok = lib_pb::SkipField(buf,pb_wire_type);");
            Ins(&R,func.body,"break;");
            Ins(&R,func.body,"}"); // switch
            Ins(&R,func.body,"}"); // while
        }
    }
}

void amc::tfunc_Ctype_PbufEncode() {
    PbufCodec(0);
}

void amc::tfunc_Ctype_PbufDecode() {
    PbufCodec(1);
}
