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
// Source: cpp/amc/lang_java.cpp -- Java class per namespace, with codecs
//
// A dmmeta.nslang or dmmeta.ctypelang row whose language is java projects ctypes
// into Java.  proj.cpp collects the projection; this file writes it.  Each
// namespace becomes one class, java/gen/<ns>.java, holding a static nested class
// per ctype with size, encode and decode, laid out byte for byte as the C++ struct
// is.  Every class with a codec implements gen.Encode (java/gen/Encode.java).
// Java has no unsigned integers, so an unsigned member is held in the next wider
// signed type and a u64 in a long.  A byte array or tail is copied out of the
// frame; an rpascal inline string is a String; a bitfield is a getter and setter.

#include "include/amc.h"

// -----------------------------------------------------------------------------

// Return the Java type that holds builtin ctype ARG, or an empty string when ARG
// is not a builtin Java can declare.
static algo::strptr JavaScalarType(amc::FCtype &arg) {
    algo::strptr ret;
    if (arg.ctype == "u8" || arg.ctype == "char" || arg.ctype == "i8" || arg.ctype == "u16" || arg.ctype == "i16" || arg.ctype == "i32") {
        ret = "int";
    } else if (arg.ctype == "u32" || arg.ctype == "u64" || arg.ctype == "i64") {
        ret = "long";
    } else if (arg.ctype == "bool") {
        ret = "boolean";
    } else if (arg.ctype == "double") {
        ret = "double";
    } else if (arg.ctype == "float") {
        ret = "float";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return TRUE when FIELD is an inline array of one-byte integers (u8, char or i8),
// which Java holds as a byte[] so that code can compare, copy and hash it.  An
// element above 127 reads back negative, with the same eight bits.
static bool JavaByteArrayQ(amc::FField &field) {
    algo::strptr arg = field.p_arg->ctype;
    return field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin
        && (arg == "u8" || arg == "char" || arg == "i8");
}

// -----------------------------------------------------------------------------

// Return the width in bytes of builtin ARG on the wire.
static int JavaWidth(amc::FCtype &arg) {
    return arg.totsize_byte;
}

// -----------------------------------------------------------------------------

// Return the Java type naming ARG as seen from the class of namespace NS: a scalar
// for a builtin, the nested class name for a ctype of NS, else qualified by class.
static tempstr JavaTypeRef(amc::FNs &ns, amc::FCtype &arg) {
    tempstr ret;
    if (arg.c_bltin) {
        ret << JavaScalarType(arg);
    } else if (arg.p_ns == &ns) {
        ret << name_Get(arg);
    } else {
        ret << arg.p_ns->ns << "." << name_Get(arg);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return NAME as a Java identifier, with an underscore appended when it is a Java
// keyword, a literal or the lone underscore.
static tempstr JavaIdent(algo::strptr name) {
    tempstr ret(name);
    bool reserved = ret == "_" || ret == "abstract" || ret == "assert" || ret == "boolean" || ret == "break"
        || ret == "byte" || ret == "case" || ret == "catch" || ret == "char" || ret == "class" || ret == "const"
        || ret == "continue" || ret == "default" || ret == "do" || ret == "double" || ret == "else" || ret == "enum"
        || ret == "extends" || ret == "final" || ret == "finally" || ret == "float" || ret == "for" || ret == "goto"
        || ret == "if" || ret == "implements" || ret == "import" || ret == "instanceof" || ret == "int"
        || ret == "interface" || ret == "long" || ret == "native" || ret == "new" || ret == "package"
        || ret == "private" || ret == "protected" || ret == "public" || ret == "return" || ret == "short"
        || ret == "static" || ret == "strictfp" || ret == "super" || ret == "switch" || ret == "synchronized"
        || ret == "this" || ret == "throw" || ret == "throws" || ret == "transient" || ret == "try" || ret == "void"
        || ret == "volatile" || ret == "while" || ret == "true" || ret == "false" || ret == "null";
    if (reserved) {
        ret << "_";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the Java identifier of FIELD: its name as JavaIdent gives it, with an
// underscore appended when it names a method its class carries.
static tempstr JavaName(amc::FField &field) {
    tempstr ret(JavaIdent(name_Get(field)));
    if (ret == "size" || ret == "encode" || ret == "decode") {
        ret << "_";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the statement writing scalar value $value of builtin ARG at
// buf[$off], in the byte order BIGEND names.
static void JavaPutScalar(algo_lib::Replscope &R, cstring &out, amc::FCtype &arg, bool bigend) {
    Set(R,"$order",bigend ? "true" : "false");
    Set(R,"$width",tempstr() << JavaWidth(arg));
    if (arg.ctype == "bool") {
        Ins(&R,out,"        buf[$off] = (byte)($value ? 1 : 0);");
    } else if (arg.ctype == "double") {
        Ins(&R,out,"        put(buf, $off, 8, $order, Double.doubleToRawLongBits($value));");
    } else if (arg.ctype == "float") {
        Ins(&R,out,"        put(buf, $off, 4, $order, Float.floatToRawIntBits($value));");
    } else {
        Ins(&R,out,"        put(buf, $off, $width, $order, $value);");
    }
}

// -----------------------------------------------------------------------------

// Return the Java expression reading a scalar of builtin ARG at buf[$off], in
// the byte order BIGEND names, as ARG's Java type.  A signed member is
// sign-extended; an unsigned one is not.
static tempstr JavaGetScalarExpr(amc::FCtype &arg, bool bigend) {
    tempstr ret;
    algo::strptr be = bigend ? "true" : "false";
    int width = JavaWidth(arg);
    bool sign = arg.ctype == "i8" || arg.ctype == "i16" || arg.ctype == "i32" || arg.ctype == "i64";
    if (arg.ctype == "bool") {
        ret << "buf[$off] != 0";
    } else if (arg.ctype == "double") {
        ret << "Double.longBitsToDouble(get(buf, $off, 8, " << be << ", false))";
    } else if (arg.ctype == "float") {
        ret << "Float.intBitsToFloat((int)get(buf, $off, 4, " << be << ", false))";
    } else if (JavaScalarType(arg) == "int") {
        ret << "(int)get(buf, $off, " << width << ", " << be << ", " << (sign ? "true" : "false") << ")";
    } else {
        ret << "get(buf, $off, " << width << ", " << be << ", " << (sign ? "true" : "false") << ")";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the Java literal of FIELD's default: L suffix for a long, f for a float.
// A u64 is held in a signed long, so a negative default stays as written because
// folding -1 to 18446744073709551615 fails javac.
static tempstr JavaDfltLiteral(amc::FField &field) {
    amc::FCtype &arg = amc::ProjScalarArg(field);
    bool wide = arg.c_bltin && !arg.c_bltin->issigned && arg.totsize_byte == 8;
    tempstr ret(amc::ProjDflt(field, !wide));
    u64 big = 0;
    if (wide && algo_lib::DigitCharQ(ch_N(ret) ? ret.ch_elems[0] : ' ') && algo::FindChar(ret, 'x') == -1 && u64_ReadStrptrMaybe(big, ret) && big > u64(INT64_MAX)) {
        // a u64 above the largest long is held in a long's bits, which read negative
        ret = tempstr() << i64(big);
    }
    bool numeric = ch_N(ret) > 0 && (algo_lib::DigitCharQ(ret.ch_elems[0]) || ret.ch_elems[0] == '-');
    bool integer = numeric && algo::FindChar(ret, '.') == -1;
    if (integer && JavaScalarType(arg) == "long") {
        ret << "L";
    } else if (numeric && !integer && JavaScalarType(arg) == "float") {
        ret << "f";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the member declarations of CTYPE, each starting at its schema
// default, for the class of namespace NS.
static void JavaGenMembers(algo_lib::Replscope &R, cstring &out, amc::FNs &ns, amc::FCtype &ctype) {
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjMemberQ(field)) {
        tempstr jtype;
        tempstr init;
        bool scalar = field.p_arg->c_bltin != NULL;
        if (!amc::ProjCodecQ(ctype) && amc::ProjStringQ(field)) {
            jtype << "String";
            init << " = \"\"";
        } else if (amc::ProjTailQ(field)) {
            jtype << "byte[]";
            init << " = new byte[0]";
        } else if (amc::ProjRpascalQ(field) || amc::ProjRightpadQ(field)) {
            jtype << "String";
            init << " = \"\"";
        } else if (JavaByteArrayQ(field)) {
            jtype << "byte[]";
            init << " = new byte[" << field.c_inlary->max << "]";
        } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
            jtype << JavaTypeRef(ns, *field.p_arg) << "[]";
            init << " = new " << JavaTypeRef(ns, *field.p_arg) << "[" << field.c_inlary->max << "]";
        } else if (!scalar) {
            jtype << JavaTypeRef(ns, *field.p_arg);
            init << " = new " << JavaTypeRef(ns, *field.p_arg) << "()";
        } else {
            jtype << JavaTypeRef(ns, *field.p_arg);
            if (amc::ProjDfltQ(ctype) && !amc::ProjZeroDfltQ(field)) {
                init << " = " << JavaDfltLiteral(field);
            }
        }
        Set(R,"$member",JavaName(field));
        Set(R,"$jtype",jtype);
        Set(R,"$init",init,false);
        Set(R,"$comment",ch_N(field.comment) ? tempstr() << "  // " << field.comment : tempstr(),false);
        Ins(&R,out,"        public $jtype $member$init;$comment");
    }ind_end;
    // an inline array of a ctype holds an instance in every slot
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        bool fill = amc::ProjMemberQ(field) && field.reftype == dmmeta_Reftype_reftype_Inlary && !field.p_arg->c_bltin;
        if (fill) {
            Set(R,"$member",JavaName(field));
            Set(R,"$jtype",JavaTypeRef(ns, *field.p_arg));
            Ins(&R,out,"        { for (int i = 0; i < $member.length; i++) { $member[i] = new $jtype(); } }");
        }
    }ind_end;
    // a member of a ctype wrapping one scalar takes that scalar's default, and an
    // inline array of scalars takes it in every slot, as C++ and the other projections do
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjMemberQ(field) && amc::ProjDfltQ(ctype)) {
        bool nested = amc::ProjNestedDfltQ(field);
        bool slots = field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin && !amc::ProjZeroDfltQ(field) && !amc::ProjStringQ(field);
        Set(R,"$member",JavaName(field));
        Set(R,"$dflt",nested || slots ? JavaDfltLiteral(field) : tempstr(),false);
        if (nested) {
            Set(R,"$inner",JavaName(amc::ProjNestedDfltField(field)));
            Ins(&R,out,"        { $member.$inner = $dflt; }");
        } else if (slots) {
            Set(R,"$cast",JavaByteArrayQ(field) ? "(byte)" : "",false);
            Ins(&R,out,"        { java.util.Arrays.fill($member, $cast$dflt); }");
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit into OUT the size method of CTYPE: the fixed region plus every tail's
// bytes, which is the frame length encode writes.
static void JavaGenSize(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    tempstr expr;
    expr << ctype.totsize_byte;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::ProjTailQ(field)) {
        expr << " + " << JavaName(field) << ".length";
    }ind_end;
    Set(R,"$sizeexpr",expr);
    Ins(&R,out,"");
    Ins(&R,out,"        // The bytes this value occupies on the wire.");
    Ins(&R,out,"        public int size() {");
    Ins(&R,out,"            return $sizeexpr;");
    Ins(&R,out,"        }");
}

// -----------------------------------------------------------------------------

// Emit into OUT the statements writing FIELD's fixed slot at buf[$off], for the
// class of namespace NS.  A message's type word gets the message's type, its length
// word the frame length `length` through the length field's scale and extra.
static void JavaEncodeSlot(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype, amc::FField &field) {
    bool bigend = field.c_fbigend != NULL;
    if (field.c_typefld && ctype.c_msgtype) {
        Set(R,"$value",tempstr() << ctype.c_msgtype->type);
        JavaPutScalar(R, out, *field.p_arg, bigend);
    } else if (field.c_lenfld && ctype.c_msgtype) {
        amc::FLenfld &lenfld = *field.c_lenfld;
        u64 maxlen = u64_Min(amc::LenfldMaxLen(lenfld), amc::FrameLenMax());
        tempstr cond;
        tempstr stored("length");
        cond << "length > " << maxlen << "L";
        if (amc::LenfldLowGuardNeededQ(lenfld)) {
            cond << " || length < " << -lenfld.extra;
        }
        if (lenfld.extra != 0) {
            stored = tempstr() << "(length + (" << lenfld.extra << "))";
        }
        if (lenfld.scale != 1) {
            cond << " || " << stored << " % " << lenfld.scale << " != 0";
            stored << " / " << lenfld.scale;
        }
        Set(R,"$cond",cond);
        Ins(&R,out,"        if ($cond) {");
        Ins(&R,out,"            throw new IllegalStateException(\"$ctypename: frame length \" + length + \" is not representable in the length field\");");
        Ins(&R,out,"        }");
        Set(R,"$value",stored);
        JavaPutScalar(R, out, *field.p_arg, bigend);
    } else if (amc::ProjRpascalQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Ins(&R,out,"        { byte[] s = $member.getBytes(java.nio.charset.StandardCharsets.UTF_8); int n = Math.min(s.length, $nchar);");
        Ins(&R,out,"          java.util.Arrays.fill(buf, $off, $off + $nchar + 2, (byte)0); System.arraycopy(s, 0, buf, $off, n); buf[$off + $nchar + 1] = (byte)n; }");
    } else if (amc::ProjRightpadQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Set(R,"$pad",tempstr() << amc::ProjPadByte(field));
        Ins(&R,out,"        { byte[] s = $member.getBytes(java.nio.charset.StandardCharsets.UTF_8); int n = Math.min(s.length, $nchar);");
        Ins(&R,out,"          System.arraycopy(s, 0, buf, $off, n); java.util.Arrays.fill(buf, $off + n, $off + $nchar, (byte)$pad); }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val && field.p_arg->c_bltin) {
        Set(R,"$value","$member");
        JavaPutScalar(R, out, *field.p_arg, bigend);
    } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
        Ins(&R,out,"        $member.encode(buf, $off);");
    } else if (JavaByteArrayQ(field)) {
        Set(R,"$nbyte",tempstr() << field.c_inlary->max);
        Ins(&R,out,"        System.arraycopy($member, 0, buf, $off, $nbyte);");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Set(R,"$off","$off + i * $elemsize");
        Set(R,"$value","$member[i]");
        tempstr stmt;
        JavaPutScalar(R, stmt, *field.p_arg, bigend);
        Ins(&R,out,"        for (int i = 0; i < $member.length; i++) {");
        InsertIndent(out, stmt, 3);
        Ins(&R,out,"        }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Ins(&R,out,"        for (int i = 0; i < $member.length; i++) {");
        Ins(&R,out,"            $member[i].encode(buf, $off + i * $elemsize);");
        Ins(&R,out,"        }");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the statements reading FIELD's fixed slot at buf[$off] into `ret`.
// A type word is checked against the message's type; a length word is expanded into
// the frame length `length` and checked against the fixed region and the frame span.
static void JavaDecodeSlot(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype, amc::FField &field) {
    bool bigend = field.c_fbigend != NULL;
    if (field.c_typefld && ctype.c_msgtype) {
        Set(R,"$type",tempstr() << ctype.c_msgtype->type);
        Set(R,"$get",JavaGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"        long typ = $get;");
        Ins(&R,out,"        if (typ != $type) {");
        Ins(&R,out,"            throw new IllegalArgumentException(\"$ctypename: message type \" + typ + \", want $type\");");
        Ins(&R,out,"        }");
    } else if (field.c_lenfld && ctype.c_msgtype) {
        amc::FLenfld &lenfld = *field.c_lenfld;
        tempstr expand;
        expand << "(int)(" << JavaGetScalarExpr(*field.p_arg, bigend) << ")";
        if (lenfld.scale != 1) {
            expand << " * " << lenfld.scale;
        }
        if (lenfld.extra != 0) {
            expand << " - (" << lenfld.extra << ")";
        }
        Set(R,"$get",expand);
        Ins(&R,out,"        length = $get;");
        Ins(&R,out,"        if (length < $csize || length > len) {");
        Ins(&R,out,"            throw new IllegalArgumentException(\"$ctypename: frame length \" + length + \" outside [$csize,\" + len + \"]\");");
        Ins(&R,out,"        }");
    } else if (amc::ProjRpascalQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Ins(&R,out,"        { int n = Math.min(buf[$off + $nchar + 1] & 0xff, $nchar);");
        Ins(&R,out,"          ret.$member = new String(buf, $off, n, java.nio.charset.StandardCharsets.UTF_8); }");
    } else if (amc::ProjRightpadQ(field)) {
        Set(R,"$nchar",tempstr() << field.c_smallstr->length);
        Set(R,"$pad",tempstr() << amc::ProjPadByte(field));
        Ins(&R,out,"        { int n = $nchar; while (n > 0 && buf[$off + n - 1] == (byte)$pad) { n--; }");
        Ins(&R,out,"          ret.$member = new String(buf, $off, n, java.nio.charset.StandardCharsets.UTF_8); }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val && field.p_arg->c_bltin) {
        Set(R,"$get",JavaGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"        ret.$member = $get;");
    } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
        Set(R,"$argsize",tempstr() << field.p_arg->totsize_byte);
        Ins(&R,out,"        ret.$member = $jarg.decode(buf, $off, $argsize);");
    } else if (JavaByteArrayQ(field)) {
        Set(R,"$nbyte",tempstr() << field.c_inlary->max);
        Ins(&R,out,"        ret.$member = java.util.Arrays.copyOfRange(buf, $off, $off + $nbyte);");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary && field.p_arg->c_bltin) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Set(R,"$off","$off + i * $elemsize");
        Set(R,"$get",JavaGetScalarExpr(*field.p_arg, bigend));
        Ins(&R,out,"        for (int i = 0; i < ret.$member.length; i++) {");
        Ins(&R,out,"            ret.$member[i] = $get;");
        Ins(&R,out,"        }");
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        Set(R,"$elemsize",tempstr() << field.p_arg->totsize_byte);
        Ins(&R,out,"        for (int i = 0; i < ret.$member.length; i++) {");
        Ins(&R,out,"            ret.$member[i] = $jarg.decode(buf, $off + i * $elemsize, $elemsize);");
        Ins(&R,out,"        }");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the encode method of CTYPE.  The tails are copied first because
// the frame length and end offsets depend on them; then the fixed slots in schema
// order, then each tail's end offset but the last.  Members are named through
// `this` because ams.MsgHeader has a member `length` that a local would shadow.
static void JavaGenEncode(algo_lib::Replscope &R, cstring &out, amc::FNs &ns, amc::FCtype &ctype) {
    amc::FField *lenfield = amc::LengthField(ctype);
    Ins(&R,out,"");
    Ins(&R,out,"        // Write the wire form of this value at buf[off] and return its length,");
    Ins(&R,out,"        // which is size().  BUF must hold size() bytes from OFF.");
    Ins(&R,out,"        public int encode(byte[] buf, int off) {");
    Ins(&R,out,"            int length = size();");
    Ins(&R,out,"            if (buf.length - off < length) {");
    Ins(&R,out,"                throw new IndexOutOfBoundsException(\"$ctypename: \" + length + \" bytes do not fit\");");
    Ins(&R,out,"            }");
    if (amc::ProjAnyTailQ(ctype)) {
        Ins(&R,out,"            int pos = off + $csize;");
    }
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$member",tempstr() << "this." << JavaName(field));
        Ins(&R,out,"            System.arraycopy($member, 0, buf, pos, $member.length);");
        Ins(&R,out,"            pos += $member.length;");
        if (amc::ctype_zd_varlenfld_Next(field)) {
            Set(R,"$name",name_Get(field));
            Ins(&R,out,"            long $name_end = pos - off - $csize;");
        }
    }ind_end;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.reftype == dmmeta_Reftype_reftype_Opt) {
        Set(R,"$member",tempstr() << "this." << JavaName(field));
        Ins(&R,out,"            System.arraycopy($member, 0, buf, pos, $member.length);");
        Ins(&R,out,"            pos += $member.length;");
    }ind_end;
    tempstr slots;
    int offset = 0;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (!amc::FldfuncQ(field)) {
        Set(R,"$member",tempstr() << "this." << JavaName(field));
        Set(R,"$off",tempstr() << "off + " << offset);
        JavaEncodeSlot(R, slots, ctype, field);
        offset += i32_Max(amc::ProjSlotBytes(field), 0);
    }ind_end;
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        if (amc::ctype_zd_varlenfld_Next(field) && lenfield) {
            Set(R,"$off",tempstr() << "off + " << offset);
            Set(R,"$value",tempstr() << name_Get(field) << "_end");
            JavaPutScalar(R, slots, *lenfield->p_arg, lenfield->c_fbigend != NULL);
            offset += lenfield->p_arg->totsize_byte;
        }
    }ind_end;
    InsertIndent(out, slots, 3);
    Ins(&R,out,"            return length;");
    Ins(&R,out,"        }");
    (void)ns;
}

// -----------------------------------------------------------------------------

// Emit into OUT the decode method of CTYPE.  A message is framed by its length
// word, and an end offset outside the tail region or below the one before it is an
// error, so a frame of another layout never reads past its end.  A tail is copied.
static void JavaGenDecode(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    amc::FField *lenfield = amc::LengthField(ctype);
    Ins(&R,out,"");
    Ins(&R,out,"        // Read a value from the wire form at buf[off], which spans at most LEN");
    Ins(&R,out,"        // bytes, and throw IllegalArgumentException when the frame is short or");
    Ins(&R,out,"        // inconsistent.");
    Ins(&R,out,"        public static $Ctype decode(byte[] buf, int off, int len) {");
    Ins(&R,out,"            if (len < $csize || buf.length - off < len) {");
    Ins(&R,out,"                throw new IllegalArgumentException(\"$ctypename: \" + len + \" bytes, want at least $csize\");");
    Ins(&R,out,"            }");
    Ins(&R,out,"            $Ctype ret = new $Ctype();");
    Ins(&R,out,"            int length = len;");
    tempstr slots;
    int offset = 0;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (!amc::FldfuncQ(field)) {
        Set(R,"$member",JavaName(field));
        Set(R,"$off",tempstr() << "off + " << offset);
        Set(R,"$jarg",field.p_arg->c_bltin ? tempstr() : JavaTypeRef(*ctype.p_ns, *field.p_arg));
        JavaDecodeSlot(R, slots, ctype, field);
        offset += i32_Max(amc::ProjSlotBytes(field), 0);
    }ind_end;
    Set(R,"$prev_end","0");
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$name",name_Get(field));
        if (amc::ctype_zd_varlenfld_Next(field) && lenfield) {
            Set(R,"$off",tempstr() << "off + " << offset);
            Set(R,"$get",JavaGetScalarExpr(*lenfield->p_arg, lenfield->c_fbigend != NULL));
            Ins(&R,slots,"        int $name_end = (int)($get);");
            Ins(&R,slots,"        if ($name_end < $prev_end || $name_end > length - $csize) {");
            Ins(&R,slots,"            throw new IllegalArgumentException(\"$ctypename: $name end \" + $name_end + \" outside the tail\");");
            Ins(&R,slots,"        }");
            offset += lenfield->p_arg->totsize_byte;
            Set(R,"$prev_end",tempstr() << name_Get(field) << "_end");
        }
    }ind_end;
    tempstr beg;
    beg << "off + " << ctype.totsize_byte;
    ind_beg(amc::ctype_zd_varlenfld_curs, field, ctype) {
        Set(R,"$member",JavaName(field));
        tempstr end("off + length");
        if (amc::ctype_zd_varlenfld_Next(field)) {
            end = tempstr() << "off + " << ctype.totsize_byte << " + " << name_Get(field) << "_end";
        }
        Set(R,"$tailbeg",beg);
        Set(R,"$tailend",end);
        Ins(&R,slots,"        ret.$member = java.util.Arrays.copyOfRange(buf, $tailbeg, $tailend);");
        beg = end;
    }ind_end;
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.reftype == dmmeta_Reftype_reftype_Opt) {
        Set(R,"$member",JavaName(field));
        Ins(&R,slots,"        ret.$member = java.util.Arrays.copyOfRange(buf, off + $csize, off + length);");
    }ind_end;
    InsertIndent(out, slots, 3);
    Ins(&R,out,"            return ret;");
    Ins(&R,out,"        }");
}

// -----------------------------------------------------------------------------

// Emit into OUT <PREFIX>print, which returns the text the C++ <field>_Print prints
// for FIELD: the fconst name, or the decimal value when none matches.  Shared
// values print as the first fconst; a bitset prints no names.
static void JavaGenConstPrint(cstring &out, amc::FField &field, algo::strptr prefix) {
    if (!amc::FieldBitsetQ(field)) {
        algo_lib::Replscope R;
        algo::strptr jtype = JavaScalarType(*field.p_arg);
        Set(R,"$field",field.field);
        Set(R,"$jtype",jtype);
        Set(R,"$fn",tempstr() << prefix << "print");
        Ins(&R,out,"");
        Ins(&R,out,"        // The name of the $field constant VALUE, as the C++ code prints it,");
        Ins(&R,out,"        // or VALUE in decimal when no constant has it.");
        Ins(&R,out,"        public static String $fn($jtype value) {");
        Ins(&R,out,"            String ret = String.valueOf(value);");
        tempstr cond("if");
        ind_beg(amc::field_c_fconst_curs, fconst, field) if (amc::FirstFconstQ(fconst)) {
            tempstr text;
            strptr_PrintCppQuoted(name_Get(fconst), text, '"');
            Set(R,"$cond",cond);
            Set(R,"$fcname",JavaIdent(tempstr() << prefix << amc::strptr_ToCppIdent(name_Get(fconst),true)));
            Set(R,"$text",text,false);
            Ins(&R,out,"            $cond (value == $fcname) {");
            Ins(&R,out,"                ret = $text;");
            cond = "} else if";
        }ind_end;
        if (cond != "if") {
            Ins(&R,out,"            }");
        }
        Ins(&R,out,"            return ret;");
        Ins(&R,out,"        }");
    }
}

// Return the Java class that boxes the scalar type JTYPE.
static algo::strptr JavaBoxType(algo::strptr jtype) {
    algo::strptr ret = jtype;
    if (jtype == "int") {
        ret = "Integer";
    } else if (jtype == "long") {
        ret = "Long";
    } else if (jtype == "boolean") {
        ret = "Boolean";
    } else if (jtype == "double") {
        ret = "Double";
    } else if (jtype == "float") {
        ret = "Float";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT <PREFIX>value, which returns the value of the FIELD constant a name
// names, as C++ <field>_SetStrptrMaybe does, and null when none has the name.  A
// bitset gets none.
static void JavaGenConstValue(cstring &out, amc::FField &field, algo::strptr prefix) {
    if (!amc::FieldBitsetQ(field)) {
        algo_lib::Replscope R;
        algo::strptr jtype = JavaScalarType(*field.p_arg);
        Set(R,"$field",field.field);
        Set(R,"$box",JavaBoxType(jtype));
        Set(R,"$fn",tempstr() << prefix << "value");
        Ins(&R,out,"");
        Ins(&R,out,"        // The value of the $field constant NAME, as the C++ code reads its");
        Ins(&R,out,"        // name, or null when no constant has the name.");
        Ins(&R,out,"        public static $box $fn(String name) {");
        Ins(&R,out,"            $box ret = null;");
        tempstr cond("if");
        ind_beg(amc::field_c_fconst_curs, fconst, field) {
            tempstr text;
            strptr_PrintCppQuoted(name_Get(fconst), text, '"');
            Set(R,"$cond",cond);
            Set(R,"$fcname",JavaIdent(tempstr() << prefix << amc::strptr_ToCppIdent(name_Get(fconst),true)));
            Set(R,"$text",text,false);
            Ins(&R,out,"            $cond (name.equals($text)) {");
            Ins(&R,out,"                ret = $fcname;");
            cond = "} else if";
        }ind_end;
        if (cond != "if") {
            Ins(&R,out,"            }");
        }
        Ins(&R,out,"            return ret;");
        Ins(&R,out,"        }");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the constant OPENACR, the canonical text of the openacr layout
// of message CTYPE (GetOpenacrText).  A message whose layout amc could not
// derive gets none.
static void JavaGenOpenacr(cstring &out, amc::FCtype &ctype) {
    amc::FMsg *msg = ctype.c_msg;
    if (msg) {
        algo_lib::Replscope R;
        tempstr quoted;
        strptr_PrintCppQuoted(amc::GetOpenacrText(*msg), quoted, '"');
        Set(R,"$ctypename",ctype.ctype);
        Set(R,"$text",quoted,false);
        Ins(&R,out,"        // The canonical text of the openacr layout of $ctypename,");
        Ins(&R,out,"        // whose hash is the layout's id on /sys/schema.");
        Ins(&R,out,"        public static final String OPENACR = $text;");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the named constants of CTYPE: its message type, and every fconst
// of a scalar member.  A type word's fconsts are left out because each message
// states its own.
static void JavaGenConst(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    if (ctype.c_msgtype) {
        Set(R,"$type",tempstr() << ctype.c_msgtype->type);
        Ins(&R,out,"        // The message type of $ctypename.");
        Ins(&R,out,"        public static final int TYPE = $type;");
    }
    JavaGenOpenacr(out, ctype);
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        bool want = amc::ProjMemberQ(field) && !field.c_typefld && field.p_arg->c_bltin && amc::c_fconst_N(field) > 0;
        if (want) {
            tempstr prefix;
            if (!field.c_anonfld) {
                prefix << name_Get(field) << "_";
            }
            algo::strptr jtype = JavaScalarType(*field.p_arg);
            ind_beg(amc::field_c_fconst_curs, fconst, field) {
                // a u64 is held in a signed long, which keeps its bits
                bool unsig = StartsWithQ(field.arg, "u") && field.p_arg->totsize_byte < 8;
                Set(R,"$fcname",JavaIdent(tempstr() << prefix << amc::strptr_ToCppIdent(name_Get(fconst),true)));
                Set(R,"$jtype",jtype);
                Set(R,"$value",tempstr() << (unsig ? tempstr() << u64(fconst.int_val) : tempstr() << fconst.int_val) << (jtype == "long" ? "L" : ""));
                Ins(&R,out,"        public static final $jtype $fcname = $value;");
            }ind_end;
            JavaGenConstPrint(out, field, prefix);
            JavaGenConstValue(out, field, prefix);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit into OUT a getter `<name>()` and a setter `set_<name>(x)` per bitfield of
// CTYPE: WIDTH bits at OFFSET inside the source word, read as the bitfield's Java
// type or boolean for a flag.  The setter computes in a long and narrows to the
// word's type, masking an unsigned word and sign-extending a narrower signed one,
// which is the value decode reads from the same bytes.
static void JavaGenBitfld(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype) {
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (field.c_bitfld) {
        amc::FBitfld &bitfld = *field.c_bitfld;
        amc::FField &src = *bitfld.p_srcfield;
        amc::FCtype &valarg = amc::ProjScalarArg(field);
        u64 mask = bitfld.width >= 64 ? ~u64(0) : (u64(1) << bitfld.width) - 1;
        int nbit = src.p_arg->totsize_byte * 8;
        bool flag = valarg.ctype == "bool";
        bool sign = StartsWithQ(src.p_arg->ctype, "i");
        algo::strptr holder = JavaScalarType(*src.p_arg);
        tempstr hexmask("0x");
        algo::u64_PrintHex(mask, hexmask, 1, false);
        hexmask << "L";
        tempstr narrow;
        if (nbit >= 64) {
            narrow << "v";
        } else if (sign) {
            narrow << "(v << " << 64 - nbit << ") >> " << 64 - nbit;
        } else {
            narrow << "v & 0x";
            algo::u64_PrintHex((u64(1) << nbit) - 1, narrow, 1, false);
            narrow << "L";
        }
        bool longval = JavaScalarType(valarg) == "long";
        tempstr xbits;
        if (flag) {
            xbits << "(x ? 1L : 0L)";
        } else if (longval) {
            xbits << "(x & $mask)";
        } else {
            xbits << "((long)x & $mask)";
        }
        tempstr assign;
        if (holder == "long") {
            assign << "$word = " << narrow << ";";
        } else {
            assign << "$word = ($holder)(" << narrow << ");";
        }
        Set(R,"$accessor",JavaName(field));
        Set(R,"$word",JavaName(src));
        Set(R,"$longword",holder == "long" ? tempstr() << "$word" : tempstr() << "(long)$word");
        Set(R,"$holder",holder);
        Set(R,"$valtype",flag ? algo::strptr("boolean") : JavaScalarType(valarg));
        Set(R,"$bitoffset",tempstr() << bitfld.offset);
        Set(R,"$bitlast",tempstr() << bitfld.offset + bitfld.width - 1);
        Set(R,"$mask",hexmask);
        Set(R,"$assign",assign);
        Set(R,"$xbits",xbits);
        Set(R,"$cast",longval ? algo::strptr("") : algo::strptr("($valtype)"));
        Set(R,"$comment",ch_N(field.comment) ? tempstr() << ": " << field.comment : tempstr(),false);
        Ins(&R,out,"");
        Ins(&R,out,"        // Bitfield $accessor, bits $bitoffset-$bitlast of $word$comment");
        Ins(&R,out,"        public $valtype $accessor() {");
        if (flag) {
            Ins(&R,out,"            return (($longword >>> $bitoffset) & $mask) != 0;");
        } else {
            Ins(&R,out,"            return $cast(($longword >>> $bitoffset) & $mask);");
        }
        Ins(&R,out,"        }");
        Ins(&R,out,"");
        Ins(&R,out,"        // Store X into bitfield $accessor of $word.");
        Ins(&R,out,"        public void set_$accessor($valtype x) {");
        Ins(&R,out,"            long v = ($longword & ~($mask << $bitoffset)) | ($xbits << $bitoffset);");
        Ins(&R,out,"            $assign");
        Ins(&R,out,"        }");
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the namespace whose step writes java/gen/Encode.java: the first namespace
// in LANG with anything to write, or NULL.  The file depends on no schema content,
// and the first namespace exists whenever the projection does.
static amc::FNs *JavaEncodeNs(amc::FLang &lang) {
    amc::FNs *ret = NULL;
    ind_beg(amc::_db_ns_curs, cand, amc::_db) {
        if (!ret && amc::ProjNsQ(cand, lang)) {
            ret = &cand;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Write java/gen/Encode.java, owned by namespace NS: the interface every class with
// a codec implements, so code can size and write any generated message.
static void JavaGenEncodeFile(amc::FNs &ns) {
    algo_lib::Replscope R;
    cstring &out = amc::outfile_Create(ns, "java/gen/Encode.java").text;
    Ins(&R,out,"// Code generated by amc. DO NOT EDIT.");
    Ins(&R,out,"");
    Ins(&R,out,"package gen;");
    Ins(&R,out,"");
    Ins(&R,out,"// The wire form of a generated value: the bytes it occupies, and the bytes it");
    Ins(&R,out,"// writes.  Every projected ctype with a codec implements it.");
    Ins(&R,out,"public interface Encode {");
    Ins(&R,out,"    // The bytes this value occupies on the wire.");
    Ins(&R,out,"    int size();");
    Ins(&R,out,"");
    Ins(&R,out,"    // Write the wire form of this value at buf[off] and return its length,");
    Ins(&R,out,"    // which is size().  BUF must hold size() bytes from OFF.");
    Ins(&R,out,"    int encode(byte[] buf, int off);");
    Ins(&R,out,"}");
}

// -----------------------------------------------------------------------------

// Write java/gen/<ns>.java for the current namespace: one class with a static
// nested class per projected ctype (a codec implementing gen.Encode when packed),
// their constants, each displang dispatch signature and the shared byte helpers.
// The first namespace of the projection also writes java/gen/Encode.java.  A
// namespace with nothing to project writes nothing.
void amc::gen_lang_java() {
    amc::FNs &ns = *amc::_db.c_ns;
    amc::FLang *lang = amc::ind_lang_Find(amcdb_lang_java);
    if (!amc::_db.proj_refuse && lang && amc::ProjNsQ(ns, *lang)) {
        algo_lib::Replscope R;
        R.strict = 2;
        cstring body;
        ind_beg(amc::ns_c_ctype_curs, ctype, ns) if (amc::ProjCtypeQ(ctype, *lang)) {
            Set(R,"$Ctype",name_Get(ctype));
            Set(R,"$ctypename",ctype.ctype);
            Set(R,"$csize",tempstr() << ctype.totsize_byte);
            Set(R,"$comment",ch_N(ctype.comment) ? tempstr() << ": " << ctype.comment : tempstr(),false);
            Set(R,"$classname",tempstr() << name_Get(ctype) << (amc::ProjCodecQ(ctype) ? " implements Encode" : ""));
            Ins(&R,body,"");
            Ins(&R,body,"    // $ctypename$comment");
            Ins(&R,body,"    public static final class $classname {");
            JavaGenConst(R, body, ctype);
            JavaGenMembers(R, body, ns, ctype);
            JavaGenBitfld(R, body, ctype);
            if (amc::ProjCodecQ(ctype)) {
                JavaGenSize(R, body, ctype);
                JavaGenEncode(R, body, ns, ctype);
                JavaGenDecode(R, body, ctype);
            }
            Ins(&R,body,"    }");
        }ind_end;
        ind_beg(amc::ns_c_dispatch_curs, dispatch, ns) if (amc::ProjDispatchQ(dispatch, *lang)) {
            tempstr bytes;
            algo::ListSep ls(", ");
            for (int i = 0; i < 20; i++) {
                bytes << ls << "(byte)";
                algo::u64_PrintHex(dispatch.signature.signature_elems[i], bytes, 2, true);
            }
            Set(R,"$name",name_Get(dispatch));
            Set(R,"$dispatch",dispatch.dispatch);
            Set(R,"$bytes",bytes);
            Ins(&R,body,"");
            Ins(&R,body,"    // The signature of dispatch $dispatch, which a peer built from the same");
            Ins(&R,body,"    // schema presents and expects.");
            Ins(&R,body,"    public static final byte[] $name_Signature = {$bytes};");
        }ind_end;
        if (ns.c_nsversion) {
            body << eol;
            body << "    // Version of namespace " << ns.ns << ", from dmmeta.nsversion" << eol;
            body << "    public static final int Nsversion_major = " << ns.c_nsversion->major << ";" << eol;
            body << "    public static final int Nsversion_minor = " << ns.c_nsversion->minor << ";" << eol;
        }
        Set(R,"$ns",ns.ns);
        algo::CreateDirRecurse("java/gen");
        if (JavaEncodeNs(*lang) == &ns) {
            JavaGenEncodeFile(ns);
        }
        cstring &out = amc::outfile_Create(ns, Subst(R,"java/gen/$ns.java")).text;
        Ins(&R,out,"// Code generated by amc. DO NOT EDIT.");
        Ins(&R,out,"");
        Ins(&R,out,"package gen;");
        Ins(&R,out,"");
        Ins(&R,out,"// The ctypes of namespace $ns projected into Java, with their codecs.");
        Ins(&R,out,"public final class $ns {");
        Ins(&R,out,"    private $ns() {");
        Ins(&R,out,"    }");
        Ins(&R,out,"");
        Ins(&R,out,"    // Write the low WIDTH bytes of V at buf[off], big-endian when BE.");
        Ins(&R,out,"    static void put(byte[] buf, int off, int width, boolean be, long v) {");
        Ins(&R,out,"        for (int i = 0; i < width; i++) {");
        Ins(&R,out,"            buf[off + (be ? width - 1 - i : i)] = (byte)(v >>> (8 * i));");
        Ins(&R,out,"        }");
        Ins(&R,out,"    }");
        Ins(&R,out,"");
        Ins(&R,out,"    // Read WIDTH bytes at buf[off], big-endian when BE, sign-extended when SIGNED.");
        Ins(&R,out,"    static long get(byte[] buf, int off, int width, boolean be, boolean signed) {");
        Ins(&R,out,"        long v = 0;");
        Ins(&R,out,"        for (int i = 0; i < width; i++) {");
        Ins(&R,out,"            v |= (long)(buf[off + (be ? width - 1 - i : i)] & 0xff) << (8 * i);");
        Ins(&R,out,"        }");
        Ins(&R,out,"        if (signed && width < 8) {");
        Ins(&R,out,"            v = (v << (64 - 8 * width)) >> (64 - 8 * width);");
        Ins(&R,out,"        }");
        Ins(&R,out,"        return v;");
        Ins(&R,out,"    }");
        out << body;
        Ins(&R,out,"}");
    }
}
