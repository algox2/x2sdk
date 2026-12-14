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
// Source: cpp/amc/thrift.cpp -- Thrift compact protocol codec
//
// A dmmeta.cthrift ctype is a Thrift struct, and each of its dmmeta.fthrift fields carries
// a Thrift field id and a Thrift type, a row of amcdb.thrifttype.  A Tary field is a Thrift
// list of that type.  A field in a presence mask is optional: the encoder writes it when its
// bit is set and the decoder sets the bit; the encoder writes every other field.  A union is
// a struct whose fields are all in its presence mask.  The encoder writes the fields in
// ctype order and then a stop byte; the decoder reads fields up to the stop byte, in any
// order, and skips a field id it does not know or a type the field does not declare.  The
// wire primitives are lib_thrift's (txt/exe/amc/thrift.md).

#include "include/algo.h"
#include "include/amc.h"

// -----------------------------------------------------------------------------

// True if CTYPE carries fields that belong on the wire: an fthrift field of its own, or a
// base that carries some.
static bool ThriftWirefldQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        if (field.c_fthrift) {
            ret = true;
        } else if (field.reftype == dmmeta_Reftype_reftype_Base && ThriftWirefldQ(*field.p_arg)) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// Return the earlier field of CTYPE that carries the Thrift field id of FIELD, or NULL.
static amc::FField *DupIdField(amc::FField &field, amc::FCtype &ctype) {
    amc::FField *ret = NULL;
    ind_beg(amc::ctype_c_field_curs,other,ctype) {
        if (&other == &field) {
            break;
        }
        if (other.c_fthrift && other.c_fthrift->id == field.c_fthrift->id) {
            ret = &other;
            break;
        }
    }ind_end;
    return ret;
}

// Report FIELD of cthrift ctype CTYPE when the codec of its Thrift type cannot read or
// write it: an inherited base with wire fields, a repeated id, a reftype other than Val,
// Tary or Bitfld, a singular field with no store (WireStorableQ), or an arg the type's
// lib_thrift functions do not take (thrifttype.argtype; a cthrift arg for struct; the
// WireEnumQ shape for enum).  Each such field generates code that does not compile, or
// that drops the field on the wire.
static void CheckThriftField(amc::FField &field, amc::FCtype &ctype) {
    amc::FFthrift *fthrift = field.c_fthrift;
    amc::FThrifttype *thrifttype = fthrift ? fthrift->p_thrifttype : NULL;
    strptr type = thrifttype ? strptr(thrifttype->thrifttype) : strptr();
    amc::FField *dup = fthrift ? DupIdField(field,ctype) : NULL;
    if (!fthrift && field.reftype == dmmeta_Reftype_reftype_Base && ThriftWirefldQ(*field.p_arg)) {
        prerr("amc.thrift_base"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("comment","a cthrift ctype cannot inherit wire fields; repeat them on this ctype"));
        algo_lib::_db.exit_code++;
    } else if (!fthrift) {
        // a field with no fthrift row stays off the wire
    } else if (dup) {
        prerr("amc.thrift_id"
              <<Keyval("field",field.field)
              <<Keyval("id",fthrift->id)
              <<Keyval("dup",dup->field)
              <<Keyval("comment","each fthrift field of a ctype needs its own Thrift field id"));
        algo_lib::_db.exit_code++;
    } else if (field.reftype != dmmeta_Reftype_reftype_Val && field.reftype != dmmeta_Reftype_reftype_Tary && field.reftype != dmmeta_Reftype_reftype_Bitfld) {
        prerr("amc.thrift_reftype"
              <<Keyval("field",field.field)
              <<Keyval("reftype",field.reftype)
              <<Keyval("comment","fthrift requires a Val, Tary or Bitfld field"));
        algo_lib::_db.exit_code++;
    } else if (!amc::WireStorableQ(field)) {
        prerr("amc.thrift_store"
              <<Keyval("field",field.field)
              <<Keyval("comment","fthrift on a singular field with no generated Set; a substr, a falias or a cppfunc with set:N has a Get only"));
        algo_lib::_db.exit_code++;
    } else if (ch_N(thrifttype->argtype) && field.arg != thrifttype->argtype) {
        prerr("amc.thrift_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("thrifttype",type)
              <<Keyval("argtype",thrifttype->argtype)
              <<Keyval("comment","the field's arg must be the argtype of its Thrift type"));
        algo_lib::_db.exit_code++;
    } else if (type == "struct" && !field.p_arg->c_cthrift) {
        prerr("amc.thrift_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("thrifttype",type)
              <<Keyval("comment","thrifttype struct requires an arg with a dmmeta.cthrift row"));
        algo_lib::_db.exit_code++;
    } else if (type == "enum" && !amc::WireEnumQ(*field.p_arg)) {
        prerr("amc.thrift_arg"
              <<Keyval("field",field.field)
              <<Keyval("arg",field.arg)
              <<Keyval("thrifttype",type)
              <<Keyval("comment","thrifttype enum requires an arg with an fconst-carrying i32 value field"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

// Check the Thrift rows before any codec is generated.  An fthrift field needs a cthrift
// row on its ctype, since no codec is generated without one.  Its id is a Thrift i16 that
// the compact protocol reads as 1..32767.  Its shape must fit its Thrift type
// (CheckThriftField).  The thrifttype itself is a strict reference that amc resolves as it
// reads the row.
void amc::gen_check_thrift() {
    ind_beg(amc::_db_fthrift_curs,fthrift,amc::_db) {
        if (fthrift.id < 1 || fthrift.id > 32767) {
            prerr("amc.thrift_id"
                  <<Keyval("field",fthrift.field)
                  <<Keyval("id",fthrift.id)
                  <<Keyval("comment","a Thrift field id must be in 1..32767"));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
    ind_beg(amc::_db_ctype_curs,ctype,amc::_db) {
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            if (field.c_fthrift && !ctype.c_cthrift) {
                prerr("amc.thrift_ctype"
                      <<Keyval("field",field.field)
                      <<Keyval("ctype",ctype.ctype)
                      <<Keyval("comment","fthrift requires a cthrift row on the field's ctype; without one no codec is generated"));
                algo_lib::_db.exit_code++;
            } else if (ctype.c_cthrift) {
                CheckThriftField(field,ctype);
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit the encode of one value $fldval of Thrift type THRIFTTYPE into $buf, after its
// field or list header.  A struct writes its own fields and stop byte; a bool here is a
// list element, since a bool field carries its value in its header (EmitEncodeField).
static void EmitEncodeValue(algo_lib::Replscope &R, amc::FFunc &func, amc::FThrifttype &thrifttype) {
    if (thrifttype.thrifttype == "struct") {
        Ins(&R,func.body,"$Argtype_ThriftEncode($fldval,$buf);");
    } else {
        Set(R,"$Suffix",thrifttype.suffix);
        Set(R,"$valexpr",thrifttype.valexpr);
        Ins(&R,func.body,"lib_thrift::Encode$Suffix($buf,$valexpr);");
    }
}

// Emit the decode of one value of Thrift type THRIFTTYPE from $buf into $fldval.  A struct
// merges into the value $fldval holds, as a second occurrence of the field does.
static void EmitDecodeValue(algo_lib::Replscope &R, amc::FFunc &func, amc::FThrifttype &thrifttype) {
    if (thrifttype.thrifttype == "struct") {
        Ins(&R,func.body,"ok = ok && $Argtype_ThriftDecode($fldval,$buf);");
    } else {
        Set(R,"$Suffix",thrifttype.suffix);
        Set(R,"$valexpr",thrifttype.valexpr);
        Ins(&R,func.body,"ok = ok && lib_thrift::Decode$Suffix($buf,$valexpr);");
    }
}

// Return the C++ test that the compact type in variable VAR names a value of THRIFTTYPE:
// a bool field carries true or false as its type, and a bool list holds either as its
// element type.
static tempstr TypeMatchExpr(amc::FThrifttype &thrifttype, strptr var) {
    tempstr ret;
    if (thrifttype.thrifttype == "bool") {
        ret << "(" << var << " == lib_thrift_Type_value_true || " << var << " == lib_thrift_Type_value_false)";
    } else {
        ret << var << " == " << int(thrifttype.typecode);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit the encode of FIELD of a cthrift ctype into FUNC: its header and value, guarded by
// its present bit when it is in a presence mask.  A Tary field is a list header and its
// elements.  R must set $buf.
static void EmitEncodeField(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field) {
    amc::FThrifttype &thrifttype = *field.c_fthrift->p_thrifttype;
    bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
    bool guard = c_pmaskfld_member_N(field) > 0;
    Set(R,"$Argtype",field.p_arg->cpp_type);
    Set(R,"$fldname",name_Get(field));
    Set(R,"$id",tempstr() << field.c_fthrift->id);
    Set(R,"$typecode",tempstr() << int(thrifttype.typecode));
    if (guard) {
        Set(R,"$present",PresentQExpr(field,"parent"));
        Ins(&R,func.body,"if ($present) {");
    }
    if (repeated) {
        Ins(&R,func.body,"lib_thrift::EncodeFieldHead($buf,th_last,$id,lib_thrift_Type_value_list);");
        Ins(&R,func.body,"lib_thrift::EncodeListHead($buf,$typecode,$fldname_N(parent));");
        Ins(&R,func.body,"ind_beg($Cpptype_$fldname_curs,$fldname,parent) {");
        Set(R,"$fldval","$fldname");
        EmitEncodeValue(R,func,thrifttype);
        Ins(&R,func.body,"}ind_end;");
    } else if (thrifttype.thrifttype == "bool") {
        Set(R,"$fldval",FieldvalExpr(field.p_ctype,field,"parent"));
        Ins(&R,func.body,"lib_thrift::EncodeBoolField($buf,th_last,$id,$fldval);");
    } else {
        Set(R,"$fldval",FieldvalExpr(field.p_ctype,field,"parent"));
        Ins(&R,func.body,"lib_thrift::EncodeFieldHead($buf,th_last,$id,$typecode);");
        EmitEncodeValue(R,func,thrifttype);
    }
    if (guard) {
        Ins(&R,func.body,"}");
    }
}

// Emit the store of one value of singular FIELD read from the field header type th_type
// and $buf: into the member of 'parent', or, for a field whose store goes through its Set
// (StoreViaSetQ), into a temporary that a struct fills from the value the field holds, and
// then through the Set.  A field in a presence mask is then marked present.
static void EmitStoreField(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field, amc::FThrifttype &thrifttype) {
    bool need_set = amc::StoreViaSetQ(field);
    bool set_marks_present = need_set && amc::SetMarksPresentQ(field);
    if (need_set && thrifttype.thrifttype == "struct") {
        Set(R,"$curval",FieldvalExpr(field.p_ctype,field,"parent"));
        Ins(&R,func.body,"$Argtype $fldname_tmp($curval);");
        Set(R,"$fldval","$fldname_tmp");
    } else if (need_set) {
        Ins(&R,func.body,"$Argtype $fldname_tmp = $Argtype();");
        Set(R,"$fldval","$fldname_tmp");
    } else {
        Set(R,"$fldval",tempstr() << "parent." << name_Get(field));
    }
    if (thrifttype.thrifttype == "bool") {
        Ins(&R,func.body,"$fldval = th_type == lib_thrift_Type_value_true;");
    } else {
        EmitDecodeValue(R,func,thrifttype);
    }
    if (need_set) {
        Set(R,"$assign",AssignExpr(field,"parent",Subst(R,"$fldname_tmp"),false));
        Ins(&R,func.body,"$assign;");
    }
    if (c_pmaskfld_member_N(field) > 0 && !set_marks_present) {
        SetPresent(func,"parent",field);
    }
}

// Emit the case of FIELD in the decoder's switch over the field id th_id.  A header type
// the field does not declare skips the value by that type, as an unknown field is skipped.
// A list appends each element, counting the capacity its array reserved with
// algo_lib::WireDecodeAlloc; a list whose element type the field does not declare is skipped.
static void EmitDecodeField(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field) {
    amc::FThrifttype &thrifttype = *field.c_fthrift->p_thrifttype;
    bool repeated = field.reftype == dmmeta_Reftype_reftype_Tary;
    Set(R,"$Argtype",field.p_arg->cpp_type);
    Set(R,"$fldname",name_Get(field));
    Set(R,"$id",tempstr() << field.c_fthrift->id);
    Ins(&R,func.body,"case $id: {");
    if (repeated) {
        Set(R,"$typematch",TypeMatchExpr(thrifttype,Subst(R,"$fldname_et")));
        Ins(&R,func.body,"if (th_type == lib_thrift_Type_value_list) {");
        Ins(&R,func.body,"u8 $fldname_et(0);");
        Ins(&R,func.body,"i32 $fldname_n(0);");
        Ins(&R,func.body,"ok = lib_thrift::DecodeListHead($buf,$fldname_et,$fldname_n);");
        Ins(&R,func.body,"if (ok && $typematch) {");
        Ins(&R,func.body,"for (i32 $fldname_i = 0; ok && $fldname_i < $fldname_n; $fldname_i++) {");
        Ins(&R,func.body,"u64 $fldname_max0 = parent.$fldname_max;");
        Ins(&R,func.body,"$Argtype &$fldname_elem = $fldname_Alloc(parent);");
        Set(R,"$fldval","$fldname_elem");
        EmitDecodeValue(R,func,thrifttype);
        Ins(&R,func.body,"ok = ok && algo_lib::WireDecodeAlloc(i64(parent.$fldname_max - $fldname_max0) * i64(sizeof($Argtype)));");
        Ins(&R,func.body,"}");
        if (c_pmaskfld_member_N(field) > 0) {
            SetPresent(func,"parent",field);
        }
        Ins(&R,func.body,"} else if (ok) {");
        Ins(&R,func.body,"ok = lib_thrift::SkipElems($buf,$fldname_et,$fldname_n);");
        Ins(&R,func.body,"}");
    } else {
        Set(R,"$typematch",TypeMatchExpr(thrifttype,"th_type"));
        Ins(&R,func.body,"if ($typematch) {");
        EmitStoreField(R,func,field,thrifttype);
    }
    Ins(&R,func.body,"} else {");
    Ins(&R,func.body,"ok = lib_thrift::Skip($buf,th_type,false);");
    Ins(&R,func.body,"}");
    Ins(&R,func.body,"} break;");
}

// True if CTYPE has a field on the Thrift wire.
static bool ThriftFieldQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        ret = ret || field.c_fthrift != NULL;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Generate $Name_ThriftEncode of a cthrift ctype: append PARENT to BUF as a Thrift struct
// in the compact protocol, each fthrift field in ctype order (EmitEncodeField), then a stop
// byte.
void amc::tfunc_Ctype_ThriftEncode() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_cthrift) {
        Set(R,"$Cpptype",ctype.cpp_type);
        Set(R,"$buf","buf");
        amc::FFunc &func = amc::CreateCurFunc(true);
        Ins(&R,func.ret,"void",false);
        AddProtoArg(func,Refto(ctype.cpp_type),"parent");
        AddProtoArg(func,Refto("algo::ByteAry"),"buf");
        if (ThriftFieldQ(ctype)) {
            Ins(&R,func.body,"i32 th_last = 0;");
        } else {
            Ins(&R,func.body,"(void)parent;");
        }
        ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.c_fthrift) {
            EmitEncodeField(R,func,field);
        }ind_end;
        Ins(&R,func.body,"lib_thrift::EncodeStop($buf);");
    }
}

// Generate $Name_ThriftDecode of a cthrift ctype: read PARENT from BUF, a Thrift struct in
// the compact protocol, up to and including its stop byte, and advance BUF past it.  Each
// field merges into PARENT (EmitDecodeField): a singular field takes the value read, a
// list appends.  An unknown field id is skipped.  Return false for bytes that end before
// the stop byte, a malformed header or value, or a decode past the nesting or allocation
// bound of algo_lib::WireDecodeBegin.
void amc::tfunc_Ctype_ThriftDecode() {
    algo_lib::Replscope R;
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    if (ctype.c_cthrift) {
        Set(R,"$Cpptype",ctype.cpp_type);
        Set(R,"$buf","buf");
        amc::FFunc &func = amc::CreateCurFunc(true);
        AddRetval(func,"bool","ok","true");
        AddProtoArg(func,Refto(ctype.cpp_type),"parent");
        AddProtoArg(func,Refto("algo::memptr"),"buf");
        if (!ThriftFieldQ(ctype)) {
            Ins(&R,func.body,"(void)parent;");
        }
        Ins(&R,func.body,"ok = algo_lib::WireDecodeBegin();");
        Ins(&R,func.body,"i32 th_last = 0;");
        Ins(&R,func.body,"while (ok) {");
        Ins(&R,func.body,"i32 th_id(0);");
        Ins(&R,func.body,"u8 th_type(0);");
        Ins(&R,func.body,"ok = lib_thrift::DecodeFieldHead($buf,th_last,th_id,th_type);");
        Ins(&R,func.body,"if (!ok || th_type == lib_thrift_Type_value_stop) {");
        Ins(&R,func.body,"    break;");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"switch (th_id) {");
        ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.c_fthrift) {
            EmitDecodeField(R,func,field);
        }ind_end;
        Ins(&R,func.body,"default:");
        Ins(&R,func.body,"ok = lib_thrift::Skip($buf,th_type,false);");
        Ins(&R,func.body,"break;");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"}");
        Ins(&R,func.body,"algo_lib::WireDecodeEnd();");
    }
}
