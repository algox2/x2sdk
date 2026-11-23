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
// Source: cpp/amc/lang_go.cpp
//
// A dmmeta.displang row whose language is go names a dispatch whose messages a Go
// program speaks.  proj.cpp collects the projection; this file writes it.  Each
// projected ctype becomes a Go struct with Size, Encode, Decode and Init, laid out
// byte for byte as the C++ struct is.  A variable-length tail is a byte slice
// aliasing the frame; an rpascal inline string is a Go string.  One file is written
// per namespace, go/gen/<ns>/<ns>_gen.go, with the import path read from go/go.mod.
// The dispatch signature is emitted beside the dispatch's own namespace, so a
// gateway built from another schema refuses the client.

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Return the Go scalar type of builtin ctype ARG, or an empty string when ARG
// is not a builtin Go can declare.
static algo::strptr GoScalarType(amc::FCtype &arg) {
    algo::strptr ret;
    if (arg.ctype == "u8" || arg.ctype == "char") {
        ret = "uint8";
    } else if (arg.ctype == "u16") {
        ret = "uint16";
    } else if (arg.ctype == "u32") {
        ret = "uint32";
    } else if (arg.ctype == "u64") {
        ret = "uint64";
    } else if (arg.ctype == "i8") {
        ret = "int8";
    } else if (arg.ctype == "i16") {
        ret = "int16";
    } else if (arg.ctype == "i32") {
        ret = "int32";
    } else if (arg.ctype == "i64") {
        ret = "int64";
    } else if (arg.ctype == "bool") {
        ret = "bool";
    } else if (arg.ctype == "double") {
        ret = "float64";
    } else if (arg.ctype == "float") {
        ret = "float32";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the Go type naming ARG as seen from the package of namespace NS: a scalar
// for a builtin, the struct name for a ctype of NS, else qualified by its package.
static tempstr GoTypeRef(amc::FNs &ns, amc::FCtype &arg) {
    tempstr ret;
    if (arg.c_bltin) {
        ret << GoScalarType(arg);
    } else if (arg.p_ns == &ns) {
        ret << name_Get(arg);
    } else {
        ret << arg.p_ns->ns << "." << name_Get(arg);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the Go identifier of FIELD: its CamelCase name, with an underscore
// appended when it names a method of its ctype's codec.
static tempstr GoName(amc::FField &field) {
    tempstr ret;
    algo::strptr_PrintCamel(name_Get(field), ret);
    bool method = amc::ProjCodecQ(*field.p_ctype)
        && (ret == "Size" || ret == "Init" || ret == "Encode" || ret == "Decode");
    if (method) {
        ret << "_";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the statement writing scalar value $value of builtin ARG at
// buf[$off:], in the byte order BIGEND names.
static void GoPutScalar(algo_lib::Replscope &R, cstring &out, amc::FCtype &arg, bool bigend) {
    Set(R,"$order",bigend ? "BigEndian" : "LittleEndian");
    if (arg.ctype == "u8" || arg.ctype == "char" || arg.ctype == "i8") {
        Ins(&R,out,"    buf[$off] = uint8($value)");
    } else if (arg.ctype == "bool") {
        Ins(&R,out,"    buf[$off] = 0");
        Ins(&R,out,"    if $value {");
        Ins(&R,out,"        buf[$off] = 1");
        Ins(&R,out,"    }");
    } else if (arg.ctype == "u16" || arg.ctype == "i16") {
        Ins(&R,out,"    binary.$order.PutUint16(buf[$off:], uint16($value))");
    } else if (arg.ctype == "u32" || arg.ctype == "i32") {
        Ins(&R,out,"    binary.$order.PutUint32(buf[$off:], uint32($value))");
    } else {
        Ins(&R,out,"    binary.$order.PutUint64(buf[$off:], uint64($value))");
    }
}

// -----------------------------------------------------------------------------

// Return the Go expression reading a scalar of builtin ARG at buf[$off:], in
// the byte order BIGEND names, converted to ARG's Go type.
static tempstr GoGetScalarExpr(amc::FCtype &arg, bool bigend) {
    tempstr ret;
    algo::strptr order = bigend ? "BigEndian" : "LittleEndian";
    algo::strptr gotype = GoScalarType(arg);
    if (arg.ctype == "u8" || arg.ctype == "char" || arg.ctype == "i8") {
        ret << gotype << "(buf[$off])";
    } else if (arg.ctype == "bool") {
        ret << "buf[$off] != 0";
    } else if (arg.ctype == "u16" || arg.ctype == "i16") {
        ret << gotype << "(binary." << order << ".Uint16(buf[$off:]))";
    } else if (arg.ctype == "u32" || arg.ctype == "i32") {
        ret << gotype << "(binary." << order << ".Uint32(buf[$off:]))";
    } else {
        ret << gotype << "(binary." << order << ".Uint64(buf[$off:]))";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the struct declaring CTYPE's members in Go, for the package of
// namespace NS.  A type-only CTYPE declares a string member as a Go string.
static void GoGenStruct(algo_lib::Replscope &R, cstring &out, amc::FNs &ns, amc::FCtype &ctype) {
    Set(R,"$comment",ch_N(ctype.comment) ? tempstr() << ": " << ctype.comment : tempstr(),false);
    Ins(&R,out,"");
    Ins(&R,out,"// $Ctype is $ctypename$comment");
    Ins(&R,out,"type $Ctype struct {");
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjMemberQ(field)) {
        tempstr gotype;
        if (!amc::ProjCodecQ(ctype) && amc::ProjStringQ(field)) {
            gotype << "string";
        } else if (amc::ProjTailQ(field)) {
            gotype << "[]byte";
        } else if (amc::ProjRpascalQ(field) || amc::ProjRightpadQ(field)) {
            gotype << "string";
        } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
            gotype << "[" << field.c_inlary->max << "]" << GoTypeRef(ns, *field.p_arg);
        } else {
            gotype << GoTypeRef(ns, *field.p_arg);
        }
        Set(R,"$member",GoName(field));
        Set(R,"$gotype",gotype);
        Set(R,"$comment",ch_N(field.comment) ? tempstr() << "\t// " << field.comment : tempstr(),false);
        Ins(&R,out,"    $member\t$gotype$comment");
    }ind_end;
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Emit into OUT the Init function of CTYPE, which sets every member to its schema
// default: zero, the member's default, or the member ctype's own Init.
static void GoGenInit(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    Ins(&R,out,"");
    Ins(&R,out,"// Init sets every member of PARENT to its schema default.");
    Ins(&R,out,"func (parent *$Ctype) Init() {");
    Ins(&R,out,"    *parent = $Ctype{}");
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjMemberQ(field)) {
        Set(R,"$member",GoName(field));
        tempstr dflt = amc::ProjDflt(field);
        bool scalar = field.p_arg->c_bltin != NULL;
        if (amc::ProjRpascalQ(field) || amc::ProjRightpadQ(field)) {
            // an inline string starts empty, which is the zero value of a Go string
        } else if (field.reftype == dmmeta_Reftype_reftype_Val && !scalar) {
            Ins(&R,out,"    parent.$member.Init()");
            if (amc::ProjNestedDfltQ(field)) {
                Set(R,"$inner",GoName(amc::ProjNestedDfltField(field)));
                Set(R,"$dflt",dflt,false);
                Ins(&R,out,"    parent.$member.$inner = $dflt");
            }
        } else if (amc::ProjZeroDfltQ(field)) {
            // the zero value is the default
        } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
            Set(R,"$dflt",dflt,false);
            Ins(&R,out,"    parent.$member = $dflt");
        } else {
            // gen_check_proj admits a literal default only on a Val or an inline array
            Set(R,"$dflt",dflt,false);
            Ins(&R,out,"    for i := range parent.$member {");
            Ins(&R,out,"        parent.$member[i] = $dflt");
            Ins(&R,out,"    }");
        }
    }ind_end;
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Emit into OUT the memory layout of CTYPE: its size and the offset of each
// member, as C++ lays the struct out, so a Go program can share a segment with
// a C++ one.
static void GoGenLayout(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    Set(R,"$sizeof",tempstr() << ctype.totsize_byte);
    Ins(&R,out,"");
    Ins(&R,out,"// $Ctype_Sizeof is the size of $ctypename in memory, and each $Ctype_Off_ constant");
    Ins(&R,out,"// the offset of a member, as C++ lays the struct out.");
    Ins(&R,out,"const (");
    Ins(&R,out,"    $Ctype_Sizeof\t= $sizeof");
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjMemberQ(field)) {
        Set(R,"$fldname",name_Get(field));
        Set(R,"$fldoff",tempstr() << field.offset);
        Ins(&R,out,"    $Ctype_Off_$fldname\t= $fldoff");
    }ind_end;
    Ins(&R,out,")");
}

// -----------------------------------------------------------------------------

// Emit into OUT the Size function of CTYPE: the fixed region plus every tail's
// bytes, which is the frame length Encode writes.
static void GoGenSize(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    tempstr expr;
    expr << ctype.totsize_byte;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjTailQ(field)) {
        expr << " + len(parent." << GoName(field) << ")";
    }ind_end;
    Set(R,"$sizeexpr",expr);
    Ins(&R,out,"");
    Ins(&R,out,"// Size returns the bytes PARENT occupies on the wire.");
    Ins(&R,out,"func (parent *$Ctype) Size() int {");
    Ins(&R,out,"    return $sizeexpr");
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Emit into OUT the statement writing FIELD's fixed slot at buf[$off:], for the
// package of namespace NS.  A message's type word gets the message's type, its
// length word the frame length `length` through the length field's scale and extra.
static void GoEncodeSlot(algo_lib::Replscope &R, cstring &out, amc::FNs &ns, amc::FCtype &ctype, amc::FField &field) {
    bool bigend = field.c_fbigend != NULL;
    if (field.c_typefld && ctype.c_msgtype) {
        Set(R,"$value",tempstr() << ctype.c_msgtype->type);
        GoPutScalar(R, out, *field.p_arg, bigend);
    } else if (field.c_lenfld && ctype.c_msgtype) {
        amc::FLenfld &lenfld = *field.c_lenfld;
        u64 maxlen = u64_Min(amc::LenfldMaxLen(lenfld), amc::FrameLenMax());
        tempstr cond;
        tempstr stored("length");
        cond << "length > " << maxlen;
        if (amc::LenfldLowGuardNeededQ(lenfld)) {
            cond << " || length < " << -lenfld.extra;
        }
        if (lenfld.extra != 0) {
            stored = tempstr() << "(length + (" << lenfld.extra << "))";
        }
        if (lenfld.scale != 1) {
            cond << " || " << stored << "%" << lenfld.scale << " != 0";
            stored << "/" << lenfld.scale;
        }
        Set(R,"$cond",cond);
        Ins(&R,out,"    if $cond {");
        Ins(&R,out,"        panic(fmt.Sprintf(\"$ctypename: frame length %d is not representable in the length field\", length))");
        Ins(&R,out,"    }");
        Set(R,"$value",stored);
        GoPutScalar(R, out, *field.p_arg, bigend);
    } else if (amc::ProjRpascalQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Ins(&R,out,"    n$member := copy(buf[$off:$off+$nchar], parent.$member)");
        Ins(&R,out,"    clear(buf[$off+n$member : $off+$nchar+2])");
        Ins(&R,out,"    buf[$off+$nchar+1] = uint8(n$member)");
    } else if (amc::ProjRightpadQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Set(R,"$pad",tempstr() << amc::ProjPadByte(field));
        Ins(&R,out,"    n$member := copy(buf[$off:$off+$nchar], parent.$member)");
        Ins(&R,out,"    for i := $off + n$member; i < $off+$nchar; i++ {");
        Ins(&R,out,"        buf[i] = $pad");
        Ins(&R,out,"    }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val && field.p_arg->c_bltin) {
        Set(R,"$value","parent.$member");
        GoPutScalar(R, out, *field.p_arg, bigend);
    } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
        Ins(&R,out,"    parent.$member.Encode(buf[$off:])");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Set(R,"$off","$off+i*$elemsize");
        Set(R,"$value","parent.$member[i]");
        tempstr stmt;
        GoPutScalar(R, stmt, *field.p_arg, bigend);
        Ins(&R,out,"    for i := range parent.$member {");
        InsertIndent(out, stmt, 2);
        Ins(&R,out,"    }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Ins(&R,out,"    for i := range parent.$member {");
        Ins(&R,out,"        parent.$member[i].Encode(buf[$off+i*$elemsize:])");
        Ins(&R,out,"    }");
    }
    (void)ns;
}

// -----------------------------------------------------------------------------

// Emit into OUT the statement reading FIELD's fixed slot at buf[$off:].  A type
// word is checked against the message's type; a length word is expanded into the
// frame length `length` and checked against the fixed region and BUF's bytes.
static void GoDecodeSlot(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype, amc::FField &field) {
    bool bigend = field.c_fbigend != NULL;
    if (field.c_typefld && ctype.c_msgtype) {
        Set(R,"$type",tempstr() << ctype.c_msgtype->type);
        Set(R,"$get",GoGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"    if typ := $get; typ != $type {");
        Ins(&R,out,"        return fmt.Errorf(\"$ctypename: message type %d, want $type\", typ)");
        Ins(&R,out,"    }");
    } else if (field.c_lenfld && ctype.c_msgtype) {
        amc::FLenfld &lenfld = *field.c_lenfld;
        tempstr expand;
        expand << "int(" << GoGetScalarExpr(*field.p_arg, bigend) << ")";
        if (lenfld.scale != 1) {
            expand << "*" << lenfld.scale;
        }
        if (lenfld.extra != 0) {
            expand << " - (" << lenfld.extra << ")";
        }
        Set(R,"$get",expand);
        Ins(&R,out,"    length := $get");
        Ins(&R,out,"    if length < $csize || length > len(buf) {");
        Ins(&R,out,"        return fmt.Errorf(\"$ctypename: frame length %d outside [$csize,%d]\", length, len(buf))");
        Ins(&R,out,"    }");
    } else if (amc::ProjRpascalQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Ins(&R,out,"    n$member := int(buf[$off+$nchar+1])");
        Ins(&R,out,"    if n$member > $nchar {");
        Ins(&R,out,"        n$member = $nchar");
        Ins(&R,out,"    }");
        Ins(&R,out,"    parent.$member = string(buf[$off : $off+n$member])");
    } else if (amc::ProjRightpadQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Set(R,"$pad",tempstr() << amc::ProjPadByte(field));
        Ins(&R,out,"    n$member := $nchar");
        Ins(&R,out,"    for n$member > 0 && buf[$off+n$member-1] == $pad {");
        Ins(&R,out,"        n$member--");
        Ins(&R,out,"    }");
        Ins(&R,out,"    parent.$member = string(buf[$off : $off+n$member])");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val && field.p_arg->c_bltin) {
        Set(R,"$get",GoGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"    parent.$member = $get");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
        Ins(&R,out,"    parent.$member.Decode(buf[$off:])");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Set(R,"$off","$off+i*$elemsize");
        Set(R,"$get",GoGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"    for i := range parent.$member {");
        Ins(&R,out,"        parent.$member[i] = $get");
        Ins(&R,out,"    }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Ins(&R,out,"    for i := range parent.$member {");
        Ins(&R,out,"        parent.$member[i].Decode(buf[$off+i*$elemsize:])");
        Ins(&R,out,"    }");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the Encode function of CTYPE for the package of namespace NS.  The
// tails are copied first because the frame length and the end offsets depend on
// them; the fixed slots follow in schema order, then each tail's end offset but
// the last.
static void GoGenEncode(algo_lib::Replscope &R, cstring &out, amc::FNs &ns, amc::FCtype &ctype) {
    amc::FField *lenfield = amc::LengthField(ctype);
    Ins(&R,out,"");
    Ins(&R,out,"// Encode writes the wire form of PARENT at the head of BUF and returns the");
    Ins(&R,out,"// byte count, which is Size().  BUF must hold Size() bytes.");
    Ins(&R,out,"func (parent *$Ctype) Encode(buf []byte) int {");
    Ins(&R,out,"    length := parent.Size()");
    Ins(&R,out,"    _ = buf[length-1]");
    if (amc::ProjAnyTailQ(ctype)) {
        Ins(&R,out,"    pos := $csize");
    }
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$member",GoName(field));
        Ins(&R,out,"    pos += copy(buf[pos:], parent.$member)");
        if (amc::ctype_zd_varlenfld_Next(field)) {
            Set(R,"$name",name_Get(field));
            Ins(&R,out,"    $name_end := pos - $csize");
        }
    }ind_end;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.reftype == dmmeta_Reftype_reftype_Opt) {
        Set(R,"$member",GoName(field));
        Ins(&R,out,"    pos += copy(buf[pos:], parent.$member)");
    }ind_end;
    int offset = 0;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (!amc::FldfuncQ(field)) {
        Set(R,"$member",GoName(field));
        Set(R,"$off",tempstr() << offset);
        GoEncodeSlot(R, out, ns, ctype, field);
        offset += i32_Max(amc::ProjSlotBytes(field), 0);
    }ind_end;
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        if (amc::ctype_zd_varlenfld_Next(field) && lenfield) {
            Set(R,"$off",tempstr() << offset);
            Set(R,"$value",tempstr() << name_Get(field) << "_end");
            GoPutScalar(R, out, *lenfield->p_arg, lenfield->c_fbigend != NULL);
            offset += lenfield->p_arg->totsize_byte;
        }
    }ind_end;
    Ins(&R,out,"    return length");
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Emit into OUT the Decode function of CTYPE.  A message is framed by its length
// word, and an end offset outside the tail region or below the one before it is an
// error, so a frame of another layout never reads past its end.  A tail is a byte
// slice aliasing BUF, so decoding copies nothing.
static void GoGenDecode(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    amc::FField *lenfield = amc::LengthField(ctype);
    bool framed = ctype.c_msgtype && lenfield;
    Ins(&R,out,"");
    Ins(&R,out,"// Decode reads PARENT from the wire form at the head of BUF, and returns an");
    Ins(&R,out,"// error when BUF is too short or the frame is inconsistent.  A byte slice");
    Ins(&R,out,"// member aliases BUF.");
    Ins(&R,out,"func (parent *$Ctype) Decode(buf []byte) error {");
    Ins(&R,out,"    if len(buf) < $csize {");
    Ins(&R,out,"        return fmt.Errorf(\"$ctypename: %d bytes, want at least $csize\", len(buf))");
    Ins(&R,out,"    }");
    int offset = 0;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (!amc::FldfuncQ(field)) {
        Set(R,"$member",GoName(field));
        Set(R,"$off",tempstr() << offset);
        GoDecodeSlot(R, out, ctype, field);
        offset += i32_Max(amc::ProjSlotBytes(field), 0);
    }ind_end;
    Set(R,"$prev_end","0");
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$name",name_Get(field));
        Set(R,"$member",GoName(field));
        if (amc::ctype_zd_varlenfld_Next(field) && lenfield) {
            Set(R,"$off",tempstr() << offset);
            Set(R,"$get",GoGetScalarExpr(*lenfield->p_arg, lenfield->c_fbigend != NULL));
            Ins(&R,out,"    $name_end := int($get)");
            Ins(&R,out,"    if $name_end < $prev_end || $name_end > length-$csize {");
            Ins(&R,out,"        return fmt.Errorf(\"$ctypename: $name end %d outside the tail\", $name_end)");
            Ins(&R,out,"    }");
            offset += lenfield->p_arg->totsize_byte;
            Set(R,"$prev_end",tempstr() << name_Get(field) << "_end");
        }
    }ind_end;
    // gofmt pads the colons of a slice with a sum endpoint, and leaves those of a
    // plain slice.
    tempstr beg;
    beg << ctype.totsize_byte;
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$member",GoName(field));
        tempstr end("length");
        if (amc::ctype_zd_varlenfld_Next(field)) {
            end = tempstr() << ctype.totsize_byte << "+" << name_Get(field) << "_end";
        }
        bool sum = algo::FindChar(beg, '+') >= 0 || algo::FindChar(end, '+') >= 0;
        Set(R,"$beg",beg);
        Set(R,"$end",end);
        Set(R,"$colon",sum ? " : " : ":");
        Ins(&R,out,"    parent.$member = buf[$beg$colon$end]");
        beg = end;
    }ind_end;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.reftype == dmmeta_Reftype_reftype_Opt) {
        Set(R,"$member",GoName(field));
        Ins(&R,out,"    parent.$member = buf[$csize:length]");
    }ind_end;
    if (framed && !amc::ProjAnyTailQ(ctype)) {
        // a frame with no tail reads its length only to check it
        Ins(&R,out,"    _ = length");
    }
    Ins(&R,out,"    return nil");
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Emit into OUT the getter and setter of every bitfield of CTYPE.  The getter reads
// WIDTH bits at OFFSET as the bitfield's scalar type, or bool for a flag.
static void GoGenBitfld(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.c_bitfld) {
        amc::FBitfld &bitfld = *field.c_bitfld;
        amc::FField &src = *bitfld.p_srcfield;
        amc::FCtype &valarg = amc::ProjScalarArg(field);
        u64 mask = bitfld.width >= 64 ? ~u64(0) : (u64(1) << bitfld.width) - 1;
        Set(R,"$accessor",GoName(field));
        Set(R,"$bitname",name_Get(field));
        Set(R,"$word",GoName(src));
        Set(R,"$srcgotype",GoScalarType(*src.p_arg));
        Set(R,"$valtype",GoScalarType(valarg));
        Set(R,"$bitoffset",tempstr() << bitfld.offset);
        tempstr hexmask;
        algo::u64_PrintHex(mask, hexmask, 1, true);
        Set(R,"$mask",hexmask);
        Set(R,"$comment",ch_N(field.comment) ? tempstr() << ": " << field.comment : tempstr(),false);
        if (valarg.ctype == "bool") {
            Ins(&R,out,"");
            Ins(&R,out,"// $accessor returns bitfield $bitname of PARENT$comment");
            Ins(&R,out,"func (parent $Ctype) $accessor() bool {");
            Ins(&R,out,"    return (parent.$word>>$bitoffset)&$mask != 0");
            Ins(&R,out,"}");
            Ins(&R,out,"");
            Ins(&R,out,"// Set$accessor stores X into bitfield $bitname of PARENT.");
            Ins(&R,out,"func (parent *$Ctype) Set$accessor(x bool) {");
            Ins(&R,out,"    var v $srcgotype");
            Ins(&R,out,"    if x {");
            Ins(&R,out,"        v = 1");
            Ins(&R,out,"    }");
            Ins(&R,out,"    parent.$word = (parent.$word &^ ($mask << $bitoffset)) | (v << $bitoffset)");
            Ins(&R,out,"}");
        } else {
            Ins(&R,out,"");
            Ins(&R,out,"// $accessor returns bitfield $bitname of PARENT$comment");
            Ins(&R,out,"func (parent $Ctype) $accessor() $valtype {");
            Ins(&R,out,"    return $valtype((parent.$word >> $bitoffset) & $mask)");
            Ins(&R,out,"}");
            Ins(&R,out,"");
            Ins(&R,out,"// Set$accessor stores X into bitfield $bitname of PARENT.");
            Ins(&R,out,"func (parent *$Ctype) Set$accessor(x $valtype) {");
            Ins(&R,out,"    parent.$word = (parent.$word &^ ($mask << $bitoffset)) | (($srcgotype(x) & $mask) << $bitoffset)");
            Ins(&R,out,"}");
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit into OUT <PREFIX>_Print, which returns the text the C++ <field>_Print
// prints for FIELD: the fconst name, or the decimal value when none matches.
// PREFIX names FIELD's constants.  Shared values print as the first fconst; a
// bitset prints no names (tfunc_Fconst_ToCstr).
static void GoGenConstPrint(algo_lib::Replscope &R, cstring &out, amc::FField &field, algo::strptr prefix) {
    if (!amc::FieldBitsetQ(field)) {
        Set(R,"$prefix",prefix);
        Set(R,"$field",field.field);
        Ins(&R,out,"");
        Ins(&R,out,"// $prefix_Print returns the name of the $field constant VALUE, as the C++");
        Ins(&R,out,"// code prints it, or VALUE in decimal when no constant has it.");
        Ins(&R,out,"func $prefix_Print(value $gotype) string {");
        Ins(&R,out,"    switch value {");
        ind_beg(amc::field_c_fconst_curs, fconst, field) if (amc::FirstFconstQ(fconst)) {
            tempstr text;
            strptr_PrintCppQuoted(name_Get(fconst), text, '"');
            Set(R,"$fcname",tempstr() << prefix << "_" << amc::strptr_ToCppIdent(name_Get(fconst),true));
            Set(R,"$text",text,false);
            Ins(&R,out,"    case $fcname:");
            Ins(&R,out,"        return $text");
        }ind_end;
        Ins(&R,out,"    }");
        Ins(&R,out,"    return fmt.Sprint(value)");
        Ins(&R,out,"}");
    }
}

// Emit into OUT <PREFIX>_Value, which returns the value of the FIELD constant a
// name names, as C++ <field>_SetStrptrMaybe does, and false when none has the
// name.  PREFIX names FIELD's constants.  A bitset gets none.
static void GoGenConstValue(algo_lib::Replscope &R, cstring &out, amc::FField &field, algo::strptr prefix) {
    if (!amc::FieldBitsetQ(field)) {
        Set(R,"$prefix",prefix);
        Set(R,"$field",field.field);
        Ins(&R,out,"");
        Ins(&R,out,"// $prefix_Value returns the value of the $field constant NAME, as the");
        Ins(&R,out,"// C++ code reads its name, and false when no constant has the name.");
        Ins(&R,out,"func $prefix_Value(name string) ($gotype, bool) {");
        Ins(&R,out,"    switch name {");
        ind_beg(amc::field_c_fconst_curs, fconst, field) {
            tempstr text;
            strptr_PrintCppQuoted(name_Get(fconst), text, '"');
            Set(R,"$fcname",tempstr() << prefix << "_" << amc::strptr_ToCppIdent(name_Get(fconst),true));
            Set(R,"$text",text,false);
            Ins(&R,out,"    case $text:");
            Ins(&R,out,"        return $fcname, true");
        }ind_end;
        Ins(&R,out,"    }");
        Ins(&R,out,"    return 0, false");
        Ins(&R,out,"}");
    }
}

// Emit into OUT the constant <Ctype>_Openacr, the canonical text of the openacr
// layout of message CTYPE (GetOpenacrText).  A message whose layout amc could
// not derive gets none.
static void GoGenOpenacr(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    amc::FMsg *msg = ctype.c_msg;
    if (msg) {
        tempstr quoted;
        strptr_PrintCppQuoted(amc::GetOpenacrText(*msg), quoted, '"');
        Set(R,"$text",quoted,false);
        Ins(&R,out,"");
        Ins(&R,out,"// $Ctype_Openacr is the canonical text of the openacr layout of $ctypename,");
        Ins(&R,out,"// whose hash is the layout's id on /sys/schema.");
        Ins(&R,out,"const $Ctype_Openacr = $text");
    }
}

// Emit into OUT the named constants of CTYPE: its message type, and every fconst
// of a scalar member typed as that member.  A type word's fconsts are left out
// because each message states its own.
static void GoGenConst(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    if (ctype.c_msgtype) {
        Set(R,"$type",tempstr() << ctype.c_msgtype->type);
        Ins(&R,out,"");
        Ins(&R,out,"// $Ctype_Type is the message type of $ctypename.");
        Ins(&R,out,"const $Ctype_Type uint32 = $type");
    }
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        bool want = amc::ProjMemberQ(field) && !field.c_typefld && field.p_arg->c_bltin && amc::c_fconst_N(field) > 0;
        if (want) {
            tempstr prefix;
            prefix << name_Get(ctype);
            if (!field.c_anonfld) {
                prefix << "_" << name_Get(field);
            }
            Set(R,"$gotype",GoScalarType(*field.p_arg));
            Ins(&R,out,"");
            Ins(&R,out,"const (");
            ind_beg(amc::field_c_fconst_curs, fconst, field) {
                bool unsig = StartsWithQ(field.arg, "u");
                Set(R,"$fcname",tempstr() << prefix << "_" << amc::strptr_ToCppIdent(name_Get(fconst),true));
                Set(R,"$value",unsig ? tempstr() << u64(fconst.int_val) : tempstr() << fconst.int_val);
                Ins(&R,out,"    $fcname\t$gotype = $value");
            }ind_end;
            Ins(&R,out,")");
            GoGenConstPrint(R, out, field, prefix);
            GoGenConstValue(R, out, field, prefix);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return TEXT with the tab-separated cells of its lines padded into columns, as
// gofmt aligns struct members and const values.  A column is as wide as its widest
// cell over a run of consecutive lines that all have that cell; a line with fewer
// cells ends the run.  The last cell is followed by one space.
static tempstr GoAligned(algo::strptr text) {
    algo::StringAry line;
    ind_beg(algo::Line_curs, text_line, text) {
        ary_Alloc(line) << text_line;
    }ind_end;
    // One pass per column: pad the cell before the first tab left on a line and drop
    // the tab, so the next pass sees the next column.
    bool more = true;
    while (more) {
        more = false;
        for (i64 i = 0; i < ary_N(line); i++) {
            i64 end = i;
            i64 width = 0;
            while (end < ary_N(line) && algo::FindChar(ary_qFind(line, end), '\t') >= 0) {
                width = i64_Max(width, algo::FindChar(ary_qFind(line, end), '\t'));
                end++;
            }
            more = more || end > i;
            for (; i < end; i++) {
                cstring &text_line = ary_qFind(line, i);
                i64 at = algo::FindChar(text_line, '\t');
                tempstr padded;
                padded << ch_FirstN(text_line, at);
                char_PrintNTimes(' ', padded, width - at + 1);
                padded << ch_RestFrom(text_line, at + 1);
                text_line = padded;
            }
        }
    }
    tempstr ret;
    ind_beg(algo::StringAry_ary_curs, text_line, line) {
        ret << text_line << eol;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return TEXT with every leading run of four spaces turned into a tab, as gofmt
// indents, so `gofmt -l` reports nothing.  The emitter nests in spaces like the
// rest of amc.
static tempstr GoTabify(algo::strptr text) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        int space = 0;
        while (space < elems_N(line) && line[space] == ' ') {
            space++;
        }
        for (int i = 0; i < space / 4; i++) {
            ret << '\t';
        }
        ret << ch_RestFrom(line, space - space % 4) << eol;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the Go module path declared by go/go.mod, or an empty string when the
// file is absent or declares none.
static tempstr GoModulePath() {
    tempstr ret;
    ind_beg(algo::FileLine_curs, line, "go/go.mod") {
        algo::strptr trimmed = algo::Trimmed(line);
        if (StartsWithQ(trimmed, "module ")) {
            ret = algo::Trimmed(ch_RestFrom(trimmed, 7));
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Write go/gen/<ns>/<ns>_gen.go for the current namespace: a Go struct and codec
// per projected ctype, their constants, and each displang dispatch signature.
// A namespace with nothing to project writes nothing.
void amc::gen_lang_go() {
    amc::FNs &ns = *amc::_db.c_ns;
    amc::FLang *lang = amc::ind_lang_Find(amcdb_lang_go);
    if (!amc::_db.proj_refuse && lang && amc::ProjNsQ(ns, *lang)) {
        algo_lib::Replscope R;
        R.strict = 2;
        tempstr module = GoModulePath();
        if (!ch_N(module)) {
            prerr("amc.go_mod"
                  <<Keyval("ns",ns.ns)
                  <<Keyval("comment","go/go.mod declares no module; the Go packages have no import path"));
            algo_lib::_db.exit_code++;
        }
        cstring body;
        ind_beg(amc::ns_c_ctype_curs, ctype, ns) if (amc::ProjCtypeQ(ctype, *lang)) {
            Set(R,"$Ctype",name_Get(ctype));
            Set(R,"$ctypename",ctype.ctype);
            Set(R,"$csize",tempstr() << ctype.totsize_byte);
            GoGenConst(R, body, ctype);
            GoGenOpenacr(R, body, ctype);
            GoGenStruct(R, body, ns, ctype);
            if (amc::ProjDfltQ(ctype)) {
                GoGenInit(R, body, ctype);
            }
            if (amc::ProjCodecQ(ctype)) {
                GoGenSize(R, body, ctype);
                GoGenEncode(R, body, ns, ctype);
                GoGenDecode(R, body, ctype);
                GoGenBitfld(R, body, ctype);
            }
            if (amc::ProjLayoutQ(ctype)) {
                GoGenLayout(R, body, ctype);
            }
        }ind_end;
        ind_beg(amc::ns_c_dispatch_curs, dispatch, ns) if (amc::ProjDispatchQ(dispatch, *lang)) {
            tempstr bytes;
            algo::ListSep ls(", ");
            for (int i = 0; i < 20; i++) {
                bytes << ls;
                algo::u64_PrintHex(dispatch.signature.signature_elems[i], bytes, 2, true);
            }
            Set(R,"$name",name_Get(dispatch));
            Set(R,"$dispatch",dispatch.dispatch);
            Set(R,"$bytes",bytes);
            Ins(&R,body,"");
            Ins(&R,body,"// $name_Signature is the signature of dispatch $dispatch, which a peer");
            Ins(&R,body,"// built from the same schema presents and expects.");
            Ins(&R,body,"var $name_Signature = [20]uint8{$bytes}");
        }ind_end;
        if (ns.c_nsversion) {
            body << eol;
            body << "// Version of namespace " << ns.ns << ", from dmmeta.nsversion" << eol;
            body << "const Nsversion_major uint16 = " << ns.c_nsversion->major << eol;
            body << "const Nsversion_minor uint16 = " << ns.c_nsversion->minor << eol;
        }
        Set(R,"$ns",ns.ns);
        Set(R,"$module",module);
        // a new namespace has no directory yet, and the end-of-run write does not make one
        algo::CreateDirRecurse(Subst(R,"go/gen/$ns"));
        // gofmt sorts the import paths of a group, so collect and sort them
        algo::StringAry import_path;
        ary_Alloc(import_path) << "encoding/binary";
        ary_Alloc(import_path) << "fmt";
        ind_beg(amc::_db_ns_curs, dep, amc::_db) {
            if (amc::ProjNsDepQ(ns, dep, *lang)) {
                Set(R,"$dep",dep.ns);
                ary_Alloc(import_path) << Subst(R,"$module/gen/$dep");
            }
        }ind_end;
        for (i64 i = 1; i < ary_N(import_path); i++) {
            for (i64 j = i; j > 0 && ary_qFind(import_path, j) < ary_qFind(import_path, j - 1); j--) {
                tempstr held(ary_qFind(import_path, j));
                ary_qFind(import_path, j) = ary_qFind(import_path, j - 1);
                ary_qFind(import_path, j - 1) = held;
            }
        }
        cstring head;
        Ins(&R,head,"// Code generated by amc. DO NOT EDIT.");
        Ins(&R,head,"");
        Ins(&R,head,"package $ns");
        Ins(&R,head,"");
        Ins(&R,head,"import (");
        ind_beg(algo::StringAry_ary_curs, import_line, import_path) {
            Set(R,"$import",import_line);
            Ins(&R,head,"    \"$import\"");
        }ind_end;
        Ins(&R,head,")");
        Ins(&R,head,"");
        Ins(&R,head,"var _ = binary.LittleEndian");
        Ins(&R,head,"var _ = fmt.Errorf");
        cstring &out = amc::outfile_Create(ns, Subst(R,"go/gen/$ns/$ns_gen.go")).text;
        out << GoTabify(head) << GoTabify(GoAligned(body));
    }
}
