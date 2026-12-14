// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Source: cpp/amc/lang_ts.cpp
//

#include "include/algo.h"
#include "include/amc.h"

// add separator if lhs is not empty
void amc::MaybeSep(cstring &lhs, strptr sep DFLTVAL(", ")){
    if (ch_N(lhs)) {
        lhs << sep;
    }
}

// Return TRUE when CTYPE is projected into TypeScript with a module entry of its
// own: a class and codec when it is packed, an interface otherwise.
bool amc::TsQ(amc::FCtype &ctype) {
    return ctype.c_tsctype != NULL;
}

// Map FIELD to a JavaScript built-in type: Uint8Array, Array, Map, string, number,
// boolean, bigint, undefined or object ("object" for unknown types).  GetJsClass
// builds a class name from the field and jsbltin.
amc::FJsbltin *amc::GetJsBltin(amc::FField &field, bool json DFLTVAL(false)) {
    amc::FJsbltin *ret = &amc_jsbltin_undefined;
    if (field.p_arg->c_cstr || field.reftype == dmmeta_Reftype_reftype_Regx) {
        ret = &amc_jsbltin_string;
    } else if (field.reftype == dmmeta_Reftype_reftype_Val || field.reftype == dmmeta_Reftype_reftype_Bitfld) {
        if (json && field.p_arg->c_cjson) {
            // custom mapping to a JavaScript type in JSON context via cjson table
            ret = field.p_arg->c_cjson->p_jsbltin;
        } else if (field.p_arg->c_cjsbltin) {
            // custom mapping to a JavaScript built-in type in non-JSON context via cjs table
            ret = field.p_arg->c_cjsbltin->p_jsbltin;
        } else {
            ret = &amc_jsbltin_object;
        }
    } else if (field.reftype == dmmeta_Reftype_reftype_Base) {
        // nothing
    } else if (field.reftype == dmmeta_Reftype_reftype_Tary) {
        ret = &amc_jsbltin_Array;
    } else if (field.reftype == dmmeta_Reftype_reftype_Thash || field.reftype == dmmeta_Reftype_reftype_Blkhash) {
        ret = &amc_jsbltin_Map;
    } else if (field.reftype == dmmeta_Reftype_reftype_Ptr || field.reftype == dmmeta_Reftype_reftype_Upptr) {
        ret = &amc_jsbltin_object;
    } else if (field.reftype == dmmeta_Reftype_reftype_Varlen || field.reftype == dmmeta_Reftype_reftype_Opt) {
        ret = field.arg == "char" ? &amc_jsbltin_string : &amc_jsbltin_Uint8Array;
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        ret = field.arg == "char" ? &amc_jsbltin_string : &amc_jsbltin_Uint8Array;
    }
    return ret;
}

algo::tempstr amc::GetJsClass(amc::FField &field, amc::FJsbltin *jsbltin) {
    tempstr ret;
    if (jsbltin->jsbltin == dmmeta_jsbltin_object) {
        ret << name_Get(*field.p_arg);
    } else {
        ret << jsbltin->jsbltin;
    }
    return ret;
}

algo::tempstr amc::GetJsClass(amc::FField &field, bool json DFLTVAL(false)) {
    return GetJsClass(field,GetJsBltin(field,json));
}

// String constructing specified javascript type from provided value
tempstr amc::JsDflt(amc::FField &field) {
    tempstr ret;
    amc::FJsbltin *jsbltin=GetJsBltin(field);
    if (jsbltin->cons == "new" && (field.reftype == dmmeta_Reftype_reftype_Val || field.reftype == dmmeta_Reftype_reftype_Inlary)) {
        // object type + val = create new object in constructor
        ret << "new "<< GetJsClass(field,jsbltin);
    } else if (field.dflt.value != "" && !(field.reftype == dmmeta_Reftype_reftype_Tary)) {
        // BigInt(<numeric literal>) rounds through a double and corrupts values past 2^53;
        // the string form parses the literal exactly.
        algo::strptr quote = jsbltin->cons == "BigInt" ? strptr("\"") : strptr("");
        ret << jsbltin->cons << "(" << quote << amc::ProjDflt(field, false) << quote << ")";
    } else {
        ret << jsbltin->dflt;
    }
    return ret;
}

// String constructing specified javascript type from provided value
tempstr amc::JsCons(amc::FField &field, algo::strptr val) {
    tempstr ret;
    amc::FJsbltin *jsbltin=GetJsBltin(field);
    ret << jsbltin->cons;
    if (jsbltin->cons == "new") {
        ret << " "<<GetJsClass(field,jsbltin);
    }
    if (val != "") {
        ret << "(" << val << ")";
    }
    return ret;
}

// add import statement for name if not already in place
void amc::TsImportMaybe(amc::FField &field, strptr name) {
    amc::FJsbltin *jsbltin=GetJsBltin(field);
    bool objects = jsbltin->jsbltin == dmmeta_jsbltin_object
        || (field.reftype == dmmeta_Reftype_reftype_Tary && !field.p_arg->c_bltin && !field.p_arg->c_cstr && !field.p_arg->c_cjson);
    if (!objects) {
        // not an object
    } else if (field.p_arg->p_ns == field.p_ctype->p_ns) {
        // same namespace, don't import
    } else {
        auto &R = _db.genctx.R;
        Set(R,"$symbol",name);
        Set(R,"$fromns",field.p_arg->p_ns->ns);
        tempstr imports;
        Ins(&R,imports,"import { $symbol } from \"./$fromns_gen\"");
        if (FindStr(field.p_ctype->p_ns->c_tsns->imports,imports)==-1) {
            field.p_ctype->p_ns->c_tsns->imports << imports;
        }
    }
}

// Return a javscript expression evaluating NAME, of type CTYPE, to a number.
tempstr amc::JsGetnumExpr(amc::FCtype &ctype, algo::strptr name) {
    tempstr ret;
    if (ctype.c_cjsbltin && ctype.c_cjsbltin->jsbltin == dmmeta_jsbltin_number) {
        ret = name;
    } else {
        ind_beg(ctype_c_field_curs,field,ctype) {
            ret << name << "." << name_Get(field);
        }ind_end;
    }
    return ret;
}

// Whether FIELD's javascript representation is bigint (u64/i64, or an arg whose
// jsbltin is bigint), the test TsSerdeSimpleType uses to pick getBigUint64.
static bool JsBigintFieldQ(amc::FField &field) {
    bool ret = field.arg == "u64" || field.arg == "i64";
    if (!ret && field.p_arg->c_cjsbltin) {
        ret = field.p_arg->c_cjsbltin->p_jsbltin == &amc_jsbltin_bigint;
    }
    return ret;
}

// True when a value of FIELD's type is a bigint in TypeScript: the field is one
// (JsBigintFieldQ), or its type is a ctype whose first field is one.
static bool JsBigintValueQ(amc::FField &field) {
    amc::FField *first = c_field_N(*field.p_arg) > 0 ? c_field_Find(*field.p_arg, 0) : NULL;
    return JsBigintFieldQ(field) || (first && JsBigintFieldQ(*first));
}

// Widen NUMEXPR for storing into LENFIELD, whose wire word may be bigint.
//
// A varlen frame's length and end offsets are JS numbers, because they come from
// byte counts and buffer offsets.  The wire word may be a u64, which DataView
// moves as bigint, and JS refuses to mix bigint with number or to index a
// Uint8Array with one.  The conversion belongs at the accessor, the one place the
// two representations meet.  Narrowing is exact: a frame length is bounded by its
// buffer, so it is inside 2^53.
static tempstr TsFrameStoreExpr(amc::FField &lenfield, algo::strptr numexpr) {
    tempstr ret;
    if (JsBigintFieldQ(lenfield)) {
        ret << "BigInt(" << numexpr << ")";
    } else {
        ret << numexpr;
    }
    return ret;
}

// Destination the accessor reads a frame word into.  A bigint wire word lands in a
// temporary, because assigning it to a number fails the typechecker.  DECLARE is
// the keyword the number path puts before LOCAL, empty when the local exists.
static tempstr TsFrameLoadDest(amc::FField &lenfield, algo::strptr declare, algo::strptr local) {
    tempstr ret;
    if (JsBigintFieldQ(lenfield)) {
        ret << "let _w_" << local;
    } else {
        ret << declare << local;
    }
    return ret;
}

void amc::JsGenBitfld() {
    auto &field = *_db.genctx.p_field;
    auto &R = _db.genctx.R;
    if (amc::FTsctype *tsctype = field.p_ctype->c_tsctype) {
        // A bigint-backed source field needs BigInt literals and operators throughout: JS
        // bitwise ops reject mixing bigint and number, and BigInt has no unsigned shift.
        bool bigsrc = JsBigintFieldQ(*field.c_bitfld->p_srcfield);
        strptr suffix = bigsrc ? strptr("n") : strptr("");
        strptr shiftop = bigsrc ? strptr(">>") : strptr(">>>");
        tempstr xexpr(bigsrc ? strptr("BigInt(x)") : strptr("+x"));
        cstring bitmask("0b");
        char_PrintNTimes('1',bitmask,field.c_bitfld->width);
        char_PrintNTimes('0',bitmask,field.c_bitfld->offset);
        bitmask << suffix;
        tempstr bitoffset;
        bitoffset << field.c_bitfld->offset << suffix;
        Set(R,"$srcname",name_Get(*field.c_bitfld->p_srcfield));
        Set(R,"$bitoffset",bitoffset);
        Set(R,"$bitmask",bitmask);
        Set(R,"$jsclass",GetJsClass(field));
        Set(R,"$shiftop",shiftop);
        Set(R,"$xexpr",xexpr);
        // the bits of a bigint source are a bigint.  A builtin number field narrows them in
        // its constructor (Number); an object whose value is a number narrows them here
        tempstr bits("(this.$srcname & $bitmask) $shiftop $bitoffset");
        bool object = GetJsBltin(field)->jsbltin == dmmeta_jsbltin_object;
        if (bigsrc && object && !JsBigintValueQ(field)) {
            bits = tempstr() << "Number(" << bits << ")";
        }
        Set(R,"$cons",JsCons(field,bits));
        Ins(&R,tsctype->body,"$comment");
        Ins(&R,tsctype->body,"get $name(): $jsclass {");
        Ins(&R,tsctype->body,"    return $cons;");
        Ins(&R,tsctype->body,"}");
        Ins(&R,tsctype->body,"set $name(x: number) {");
        Ins(&R,tsctype->body,"    this.$srcname ^= $bitmask & this.$srcname;");
        Ins(&R,tsctype->body,"    this.$srcname |= ($xexpr << $bitoffset) & $bitmask;");
        Ins(&R,tsctype->body,"}");
    }
}

// Append S to OUT escaped for the inside of a TypeScript string literal.
static void TsJsEscape(cstring &out, strptr s) {
    for (int i = 0; i < elems_N(s); i++) {
        char c = s.elems[i];
        if (c == '"' || c == '\\') {
            out << '\\';
        }
        out << c;
    }
}

// -----------------------------------------------------------------------------

// True when FIELD, a number with constants and no bitset, has a constant whose name
// is no TypeScript identifier ("Message too large") or two constants that share a
// value (Operstate's down and removed).  The enum key then differs from the name
// C++ prints, or its reverse map yields the last name where C++ prints the first.
// The projection carries a table of the names (TsGenEnum) that print reads
// (TsPrintValueExpr).  A bitset prints no names.
static bool TsNameTableQ(amc::FField &field) {
    bool ret = false;
    ind_beg(amc::field_c_fconst_curs, fconst, field) {
        ret = ret || strptr(amc::strptr_ToCppIdent(name_Get(fconst),true)) != name_Get(fconst);
        ind_beg(amc::field_c_fconst_curs, other, field) {
            ret = ret || (&other != &fconst && other.cpp_value == fconst.cpp_value);
        }ind_end;
    }ind_end;
    return ret && amc::GetJsBltin(field)->jsbltin == amc::dmmeta_jsbltin_number && !amc::FieldBitsetQ(field);
}

// Emit the enum of the current field's constants and, when not all names are
// identifiers (TsNameTableQ), the table of the names C++ prints, by value.  A
// shared value takes the first constant's name.
void amc::TsGenEnum() {
    auto &field = *_db.genctx.p_field;
    auto &R = _db.genctx.R;
    amc::FTsns &tsns = *_db.genctx.p_ns->c_tsns;
    Ins(&R,tsns.filebody,"");
    if (field.c_anonfld) {
        Ins(&R,tsns.filebody,"export enum $ctypeEnum {");
    } else {
        Ins(&R,tsns.filebody,"export enum $ctype_$name_Enum {");
    }
    // a constant of a string field is a string, so its enum is a string enum
    bool string = GetJsBltin(field)->jsbltin == dmmeta_jsbltin_string;
    ind_beg(field_c_fconst_curs,fconst,field) {
        tempstr fcname(strptr_ToCppIdent(name_Get(fconst),true));
        tempstr value;
        if (string) {
            value << "\"";
            TsJsEscape(value, fconst.value.value);
            value << "\"";
        } else {
            value << fconst.value;
        }
        Set(R,"$fcname",fcname);
        Set(R,"$value",value,false);
        Ins(&R,tsns.filebody,"   $fcname = $value,");
    }ind_end;
    Ins(&R,tsns.filebody,"}");
    if (TsNameTableQ(field)) {
        Ins(&R,tsns.filebody,"");
        Ins(&R,tsns.filebody,field.c_anonfld ? "export const $ctypeEnumName: Record<number, string> = {" : "export const $ctype_$name_EnumName: Record<number, string> = {");
        ind_beg(field_c_fconst_curs,fconst,field) if (amc::FirstFconstQ(fconst)) {
            tempstr text("\"");
            TsJsEscape(text, name_Get(fconst));
            text << "\"";
            // the key is the constant's expression, as in the enum
            Set(R,"$value",tempstr() << fconst.value,false);
            Set(R,"$text",text,false);
            Ins(&R,tsns.filebody,"   [$value]: $text,");
        }ind_end;
        Ins(&R,tsns.filebody,"};");
    }
}

void amc::JsGenField() {
    auto &field = *_db.genctx.p_field;
    auto &R = _db.genctx.R;
    amc::FTsctype *tsctype = field.p_ctype->c_tsctype;
    Set(R,"$ctype",name_Get(*field.p_ctype));
    Set(R,"$name",name_Get(field));
    Set(R,"$jsclass",GetJsClass(field));
    Set(R,"$dflt",JsDflt(field));
    prcat(verbose2,"amc.jsgenfield"
          <<Keyval("field",field.field)
          <<Keyval("field.dflt",field.dflt)
          <<Keyval("ctype",Subst(R,"$ctype"))
          <<Keyval("name",Subst(R,"$name"))
          <<Keyval("jsclass",Subst(R,"$jsclass"))
          <<Keyval("dflt",Subst(R,"$dflt")));
    tempstr comment;
    if (ch_N(field.comment)) {
        comment << " // " << field.comment;
    }
    Set(R,"$comment",comment,false);
    if (field.reftype == dmmeta_Reftype_reftype_Base) {
        // ignore - injection point
    } else if (field.c_bitfld) {
        // bitfields are not initialized
    } else if (amc::FldfuncQ(field) && amc::ProjCodecQ(*field.p_ctype)) {
        // a computed field has no bytes on the wire, so a decoded value holds none
    } else if (field.p_ctype->c_msgtype ? (!field.c_typefld && !field.c_lenfld) : true) {
        if (amc::ProjCodecQ(*field.p_ctype)) {
            MaybeSep(tsctype->args);
            Ins(&R,tsctype->args,"$name?: $jsclass",false);
            Ins(&R,tsctype->body,"$name: $jsclass;$comment");
            Ins(&R,tsctype->ctor,"this.$name = $name !== undefined ? $name : $dflt;");
            TsImportMaybe(field,GetJsClass(field));
        }
    }
    if (field.reftype == dmmeta_Reftype_reftype_Bitfld && field.c_bitfld) {
        JsGenBitfld();
    }
    if (c_fconst_N(field) && !field.c_bitfld) {
        TsGenEnum();
    }
}


// Return the TS numerator of LENFLD's store formula for a frame of `length`
// bytes: length + extra.  The stored value is that over scale, the exact inverse of
// the reader formula (LengthExpr: total = stored*scale - extra).
static tempstr TsLenfldNumExpr(amc::FLenfld &lenfld) {
    tempstr ret;
    if (lenfld.extra > 0) {
        ret << "(length + " << lenfld.extra << ")";
    } else if (lenfld.extra < 0) {
        ret << "(length - " << -lenfld.extra << ")";
    } else {
        ret << "length";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the TS guards refusing a frame byte count LENFLD cannot store.  A
// u8 length word storing 260 bytes writes 4, and the reader takes the other 256 as
// the next header, so the stream silently desynchronizes.  Test the total before
// storing and refuse the frame with a RangeError naming the bound it broke.  A
// ctype with a fixed frame length needs no test, because gen_check_lenfld proves
// it storable at generation time; only RuntimeFrameLenQ ctypes are guarded.  The
// three terms mirror LenfldCheckExpr.  The upper bound is FrameLenMax narrowed by
// the word's range, as the C++ emitters refuse, so a C++ reader can reconstruct
// every frame this encoder produces.
static void TsLenfldCheckStmt(algo_lib::Replscope &R, cstring &out, amc::FLenfld &lenfld) {
    if (amc::RuntimeFrameLenQ(*lenfld.p_field->p_ctype)) {
        if (amc::LenfldLowGuardNeededQ(lenfld)) {
            Set(R,"$minlen",tempstr() << -lenfld.extra);
            Ins(&R,out,"    if (length < $minlen) {");
            Ins(&R,out,"        throw new RangeError(\"$ctype_Encode: frame length \" + length + \" falls below the length field range (min $minlen)\");");
            Ins(&R,out,"    }");
        }
        if (lenfld.scale != 1) {
            Set(R,"$numexpr",TsLenfldNumExpr(lenfld));
            Set(R,"$scale",tempstr() << lenfld.scale);
            Ins(&R,out,"    if ($numexpr % $scale !== 0) {");
            Ins(&R,out,"        throw new RangeError(\"$ctype_Encode: frame length \" + length + \" is not representable in the length field (scale $scale)\");");
            Ins(&R,out,"    }");
        }
        u64 maxlen = u64_Min(amc::LenfldMaxLen(lenfld), amc::FrameLenMax());
        Set(R,"$maxlen",tempstr() << maxlen);
        Ins(&R,out,"    if (length > $maxlen) {");
        Ins(&R,out,"        throw new RangeError(\"$ctype_Encode: frame length \" + length + \" exceeds the frame length range (max $maxlen)\");");
        Ins(&R,out,"    }");
    }
}

// -----------------------------------------------------------------------------

// Return the TS expression for the value stored in LENFLD for a frame of `length`
// bytes: (length + extra) / scale.  `length` stays the true byte count the encoder
// returns.  Exact only for a total TsLenfldCheckStmt admitted.
static tempstr TsLenfldStoreExpr(amc::FLenfld &lenfld) {
    tempstr ret;
    ret << TsLenfldNumExpr(lenfld);
    if (lenfld.scale != 1) {
        ret << " / " << lenfld.scale;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into OUT the TS statements expanding the stored lenfld value held in
// `length` to the frame byte count (LengthExpr: total = stored*scale - extra).
static void TsLenfldLengthStmt(algo_lib::Replscope &R, cstring &out, amc::FLenfld &lenfld) {
    if (lenfld.scale != 1) {
        Set(R,"$scale", tempstr() << lenfld.scale);
        Ins(&R,out,"    length *= $scale;");
    }
    if (lenfld.extra > 0) {
        Set(R,"$extra", tempstr() << lenfld.extra);
        Ins(&R,out,"    length -= $extra;");
    } else if (lenfld.extra < 0) {
        Set(R,"$extra", tempstr() << -lenfld.extra);
        Ins(&R,out,"    length += $extra;");
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the TS statements appending byte-array field $name to the frame
// tail: guard that the bytes fit the view's remaining window, then write them at
// the buffer-absolute rebase of struct-relative position `length` (view.byteOffset
// plus the struct's offset).  The guard throws the same RangeError as the string
// branch, so a frame encoded into a slice of a larger buffer overflows into an
// error naming the message and field, not into the adjacent frame.  Shared by the
// raw-byte varlen and Opt branches.
static void TsEncodeByteTail(algo_lib::Replscope &R, cstring &out) {
    Ins(&R,out,"    if (parent.$name.length > view.byteLength - (offset + length)) {");
    Ins(&R,out,"        throw new RangeError(\"$ctype_Encode: $name does not fit in the target buffer\");");
    Ins(&R,out,"    }");
    Ins(&R,out,"    new Uint8Array(view.buffer,view.byteOffset+offset+length,view.byteLength-(offset+length)).set(parent.$name);");
    Ins(&R,out,"    length += parent.$name.length;");
}

// -----------------------------------------------------------------------------

// Bytes FIELD occupies in the fixed-size region of its ctype's wire form: 0 for no
// fixed slot, -1 for no wire form.  Encoder and decoder both read the slot width
// here, so a field has one offset in $ctype_Encode and $ctype_Decode.
// gen_check_ts rejects the schema whose field lands on -1.
// No slot: a Base (injection point), a Bitfld (computed from its source word), and a
// Varlen or Opt field (the frame's tail).
// Opt and Inlary are byte copies, so each maps to the wire only when the member's JS
// type is Uint8Array; a `string` member (char or cstr arg) is refused.
// Varlen takes the byte-array member or the char arg; a cstr arg such as
// algo.Smallstr50 is refused because its wire tail is a run of records.
// A Val slot is the arg's whole wire form only while the arg is entirely fixed; an
// arg with a Varlen or Opt tail makes the outer length word undercount, so refuse it.
// An Inlary slot is `max` elements wide only when min == max; a variable inlary adds
// a count word with no JS member, so refuse it.  Comptest amc.BadJstypeWire pins these.
static int TsFixedSlotBytes(amc::FField &field) {
    int ret = -1;
    bool bytecopy = amc::GetJsBltin(field)->jsbltin == amc::dmmeta_jsbltin_Uint8Array;
    bool argtail = amc::RuntimeFrameLenQ(*field.p_arg);
    if (field.reftype == dmmeta_Reftype_reftype_Base
        || field.reftype == dmmeta_Reftype_reftype_Bitfld
        || amc::FldfuncQ(field)) {
        ret = 0;
    } else if (field.reftype == dmmeta_Reftype_reftype_Varlen && (bytecopy || field.arg == "char")) {
        ret = 0;
    } else if (field.reftype == dmmeta_Reftype_reftype_Opt && bytecopy) {
        ret = 0;
    } else if (field.reftype == dmmeta_Reftype_reftype_Val && !argtail) {
        ret = field.p_arg->totsize_byte;
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary && bytecopy && amc::FixaryQ(field)) {
        ret = field.c_inlary->max * field.p_arg->totsize_byte;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Refuse a packed TypeScript ctype carrying a field with no TypeScript wire form,
// naming every such field.
//
// An inline char array has no byte-copy wire form, so the decoder reads nothing for
// it and leaves the offset in place, and the next u32 reads the array's bytes.  The
// frame decodes with wrong values and no error.  TsFixedSlotBytes decides a field's
// wire form once, so a field it cannot place is a schema error, reported before
// any code is generated.  amc writes no file once a generation error is recorded.
//
// A ctype that declares a Varlen or Opt tail and no length field leaves the decoder
// no length to find the tail's end, so it is refused as amc.ts_lenfld.
void amc::gen_check_ts() {
    ind_beg(amc::_db_ctype_curs, ctype, amc::_db) if (amc::TsQ(ctype) && ctype.c_pack) {
        if (amc::RuntimeFrameLenQ(ctype) && !amc::LengthField(ctype)) {
            prerr("amc.ts_lenfld"
                  <<Keyval("ctype",ctype.ctype)
                  <<Keyval("comment","ctype has a varlen or Opt tail and no length field to frame it"));
            algo_lib::_db.exit_code++;
        }
        ind_beg(amc::ctype_c_field_curs, field, ctype) {
            if (TsFixedSlotBytes(field) < 0) {
                prerr("amc.ts_wire"
                      <<Keyval("field",field.field)
                      <<Keyval("reftype",field.reftype)
                      <<Keyval("jsclass",amc::GetJsClass(field))
                      <<Keyval("comment","field has no TypeScript wire form; it can be neither encoded nor decoded"));
                algo_lib::_db.exit_code++;
            }
        }ind_end;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Emit into OUT the statement for FIELD's fixed slot in the ENCODE or decode
// direction, at the $offset the caller set.  A Base injection, Bitfld slice and
// Varlen tail carry none.  An Opt tail carries one on decode only: the encoder
// appends its bytes first, while the decoder takes the window from the field's
// offset to the frame end.
static void TsGenFixedField(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype, amc::FField &field, bool encode) {
    tempstr jsclass = amc::GetJsClass(field,false);
    if (amc::FldfuncQ(field)) {
        // a computed field has no bytes on the wire
    } else if (field.reftype == dmmeta_Reftype_reftype_Val) {
        bool lenfld = field.c_lenfld != NULL;
        bool typefld = field.c_typefld && ctype.c_msgtype;
        bool wideword = lenfld && JsBigintFieldQ(field);
        // A message's type word is no TypeScript member, since it selects the decoder.  The encoder
        // writes the constant; the decoder skips the slot but advances the offset.
        bool skip = !encode && typefld;
        if (!encode && lenfld) {
            Ins(&R,out,"    let length = 0;");
            Set(R,"$value",TsFrameLoadDest(field,"","length"));
        } else if (!encode) {
            Set(R,"$value","parent.$name");
        } else if (typefld) {
            Set(R,"$value",tempstr()<<ctype.c_msgtype->type);
        } else if (lenfld) {
            TsLenfldCheckStmt(R,out,*field.c_lenfld);
            Set(R,"$value",TsFrameStoreExpr(field,TsLenfldStoreExpr(*field.c_lenfld)));
        } else {
            Set(R,"$value","parent.$name");
        }
        if (!skip) {
            amc::TsSerdeSimpleType(R,out,field,encode);
        }
        if (!encode && lenfld) {
            if (wideword) {
                Ins(&R,out,"    length = Number(_w_length);");
            }
            // A ctype with no msgtype carries its length word as a member; assign it before
            // TsLenfldLengthStmt expands `length`, or a re-encode differs from its source.
            if (!ctype.c_msgtype) {
                Set(R,"$word",wideword ? "_w_length" : "length");
                Ins(&R,out,"    parent.$name = $word;");
            }
            TsLenfldLengthStmt(R,out,*field.c_lenfld);
        }
    } else if (field.reftype == dmmeta_Reftype_reftype_Opt) {
        if (!encode) {
            // a length word below the slot or past VIEW would slice bytes outside the frame
            Ins(&R,out,"    if (length < $slotoffset || length > view.byteLength - offset) {");
            Ins(&R,out,"        throw new RangeError(\"$ctype_Decode: length \" + length + \" lies outside the frame\");");
            Ins(&R,out,"    }");
            Ins(&R,out,"    parent.$name = new Uint8Array(view.buffer,view.byteOffset+$offset,length-$slotoffset);");
        }
    } else if (field.reftype == dmmeta_Reftype_reftype_Inlary) {
        Set(R,"$nbyte",tempstr() << TsFixedSlotBytes(field));
        if (encode) {
            // fixed-size storage at the field's own offset (part of totsize_byte, so it adds
            // nothing to `length`); zero-fill so a short source yields deterministic wire bytes
            Ins(&R,out,"    let _a_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nbyte);");
            Ins(&R,out,"    _a_$name.fill(0);");
            Ins(&R,out,"    _a_$name.set(parent.$name);");
        } else {
            Ins(&R,out,"    parent.$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nbyte);");
        }
    }
}

// -----------------------------------------------------------------------------

// Emit into OUT the statements for CTYPE's fixed portion in the ENCODE or decode
// direction, and return the byte offset just past it.  The portion is one slot per
// field in schema order, then the end offset of every varlen tail but the last.
// One walk emits both directions, so an encoder and a decoder agree on where a
// field sits.  Every slot width is one gen_check_ts admitted.
//
// A tail's end offset is stored in a word typed by the length field.  A ctype with a
// tail and no length field is already rejected (amc.ts_lenfld), but the walk still
// runs, so it must handle the missing length field itself.
static int TsGenFixedWalk(algo_lib::Replscope &R, cstring &out, amc::FCtype &ctype, bool encode) {
    int offset(0);
    amc::FField *lenfield = amc::LengthField(ctype);
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        Set(R,"$name",name_Get(field));
        Set(R,"$offset",tempstr()<<"offset+"<<offset);
        Set(R,"$slotoffset",tempstr()<<offset);
        Set(R,"$lend",field.c_fbigend?"false":"true");
        TsGenFixedField(R,out,ctype,field,encode);
        offset += TsFixedSlotBytes(field);
    }ind_end;
    if (lenfield) {
        ind_beg(amc::ctype_zd_varlenfld_curs,field,ctype) {
            if (amc::ctype_zd_varlenfld_Next(field)) {
                Set(R,"$name",name_Get(field));
                Set(R,"$offset",tempstr()<<"offset+"<<offset);
                Set(R,"$lend",lenfield->c_fbigend?"false":"true");
                if (encode) {
                    Set(R,"$value",TsFrameStoreExpr(*lenfield,"$name_end"));
                } else {
                    Set(R,"$value",TsFrameLoadDest(*lenfield,"let ","$name_end"));
                }
                amc::TsSerdeSimpleType(R,out,*lenfield,encode);
                if (!encode && JsBigintFieldQ(*lenfield)) {
                    Ins(&R,out,"    let $name_end = Number(_w_$name_end);");
                }
                offset += lenfield->p_arg->totsize_byte;
            }
        }ind_end;
    }
    return offset;
}

// -----------------------------------------------------------------------------

// Generate $ctype_Encode: write PARENT's wire form into VIEW at OFFSET, the varlen
// and Opt tails first (fixing the frame length), then the fixed fields.  Return the
// frame byte count.
void amc::TsGenEncode() {
    auto &ctype = *_db.genctx.p_ctype;
    auto &R = _db.genctx.R;
    if (amc::FTsctype *tsctype = ctype.c_tsctype) {
        Ins(&R,tsctype->funcs,"");
        Ins(&R,tsctype->funcs,"export function $ctype_Encode(view: DataView, offset: number, parent: $ctype) {");
        Set(R,"$csize", tempstr() << ctype.totsize_byte);
        Ins(&R,tsctype->funcs,"    let length = $csize;");
        // encode varlen strings
        ind_beg(ctype_zd_varlenfld_curs,field,ctype) {
            tempstr jsclass = GetJsClass(field,false);
            Set(R,"$name",name_Get(field));
            // write byte array at the end of the struct (see TsEncodeByteTail)
            if (jsclass == dmmeta_jsbltin_Uint8Array) {
                TsEncodeByteTail(R,tsctype->funcs);
            } else if (jsclass == dmmeta_jsbltin_string) {
                // encodeInto reports {read,written} without throwing, so an oversized string is cut
                // mid-encode.  Detect read < source length and throw RangeError like the .set path.
                Ins(&R,tsctype->funcs,"    let _e_$name = _g_text_encoder.encodeInto(parent.$name,new Uint8Array(view.buffer,view.byteOffset+offset+length,view.byteLength-(offset+length)));");
                Ins(&R,tsctype->funcs,"    if (_e_$name.read < parent.$name.length) {");
                Ins(&R,tsctype->funcs,"        throw new RangeError(\"$ctype_Encode: $name does not fit in the target buffer\");");
                Ins(&R,tsctype->funcs,"    }");
                Ins(&R,tsctype->funcs,"    length += _e_$name.written;");
            }
            if (ctype_zd_varlenfld_Next(field)) {
                Ins(&R,tsctype->funcs,"    let $name_end = length - $csize;");
            }
        }ind_end;
        // encode binary varlen portion
        ind_beg(ctype_c_field_curs,field,ctype) {
            if (field.reftype == dmmeta_Reftype_reftype_Opt) {
                Set(R,"$name",name_Get(field));
                TsEncodeByteTail(R,tsctype->funcs);
            }
        }ind_end;
        TsGenFixedWalk(R,tsctype->funcs,ctype,true);
        Ins(&R,tsctype->funcs,"    return length;");
        Ins(&R,tsctype->funcs,"}");
    }
}

// Return the field of inline-string ctype ARG that holds its characters (the ch of
// algo.Smallstr50), whose smallstr row says how the string lies in the ctype's
// bytes, or NULL when ARG holds no inline string.
static amc::FField *TsSmallstrCh(amc::FCtype &arg) {
    amc::FField *ret = NULL;
    ind_beg(amc::ctype_c_field_curs, f, arg) if (f.c_smallstr) {
        ret = &f;
    }ind_end;
    return ret;
}

// Emit into OUT the TS statement writing (ENCODE) or reading FIELD's fixed-size
// wire form at $offset: DataView get/set for scalars, a byte window for a fixed
// string laid out as its smallstr row says, and a nested $jsclass_Encode/_Decode
// call for a ctype-valued field.
void amc::TsSerdeSimpleType(algo_lib::Replscope &R, cstring &out, amc::FField &field, bool encode) {
    amc::FField *ch = field.p_arg ? TsSmallstrCh(*field.p_arg) : NULL;
    if (field.arg == "u8") {
        if (encode) {
            Ins(&R,out,"    view.setUint8($offset,$value);");
        } else {
            Ins(&R,out,"    $value = view.getUint8($offset);");
        }
    } else if (field.arg == "u16") {
        if (encode) {
            Ins(&R,out,"    view.setUint16($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getUint16($offset,$lend);");
        }
    } else if (field.arg == "u32") {
        if (encode) {
            Ins(&R,out,"    view.setUint32($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getUint32($offset,$lend);");
        }
    } else if (field.arg == "u64") {
        if (encode) {
            Ins(&R,out,"    view.setBigUint64($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getBigUint64($offset,$lend);");
        }
    } else if (field.arg == "i8") {
        if (encode) {
            Ins(&R,out,"    view.setInt8($offset,$value);");
        } else {
            Ins(&R,out,"    $value = view.getInt8($offset);");
        }
    } else if (field.arg == "i16") {
        if (encode) {
            Ins(&R,out,"    view.setInt16($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getInt16($offset,$lend);");
        }
    } else if (field.arg == "i32") {
        if (encode) {
            Ins(&R,out,"    view.setInt32($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getInt32($offset,$lend);");
        }
    } else if (field.arg == "i64" || (field.p_arg->c_cjsbltin && field.p_arg->c_cjsbltin->p_jsbltin == &amc_jsbltin_bigint)) {
        if (encode) {
            Ins(&R,out,"    view.setBigInt64($offset,$value,$lend);");
        } else {
            Ins(&R,out,"    $value = view.getBigInt64($offset,$lend);");
        }
    } else if (field.arg == "bool") {
        // bool occupies one byte on the wire; map to/from a JS boolean.
        if (encode) {
            Ins(&R,out,"    view.setUint8($offset,$value ? 1 : 0);");
        } else {
            Ins(&R,out,"    $value = view.getUint8($offset) !== 0;");
        }
    } else if (GetJsBltin(field) == &amc_jsbltin_string && ch && amc::ProjRpascalQ(*ch)) {
        // an rpascal inline string: the characters, a spare byte, and the count in the
        // byte after them, which is where C++ reads the length
        Set(R,"$nbyte", tempstr() << field.p_arg->totsize_byte);
        Set(R,"$nchar", tempstr() << ch->c_smallstr->length);
        if (encode) {
            Ins(&R,out,"    let _a_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nbyte);");
            Ins(&R,out,"    _a_$name.fill(0);");
            Ins(&R,out,"    let _n_$name = _g_text_encoder.encodeInto($value,_a_$name.subarray(0,$nchar)).written;");
            Ins(&R,out,"    _a_$name[$nchar+1] = _n_$name;");
        } else {
            Ins(&R,out,"    let _n_$name = Math.min(view.getUint8($offset+$nchar+1),$nchar);");
            Ins(&R,out,"    $value = _g_text_decoder.decode(new Uint8Array(view.buffer,view.byteOffset+$offset,_n_$name));");
        }
    } else if (GetJsBltin(field) == &amc_jsbltin_string && ch && amc::ProjRightpadQ(*ch)) {
        // a rightpad inline string: the characters padded with the string's pad byte,
        // which the decoder trims
        Set(R,"$nchar", tempstr() << ch->c_smallstr->length);
        Set(R,"$pad", tempstr() << amc::ProjPadByte(*ch));
        if (encode) {
            Ins(&R,out,"    let _a_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nchar);");
            Ins(&R,out,"    _a_$name.fill($pad);");
            Ins(&R,out,"    _g_text_encoder.encodeInto($value,_a_$name);");
        } else {
            Ins(&R,out,"    let _s_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nchar);");
            Ins(&R,out,"    let _e_$name = $nchar;");
            Ins(&R,out,"    while (_e_$name > 0 && _s_$name[_e_$name-1] === $pad) {");
            Ins(&R,out,"        _e_$name--;");
            Ins(&R,out,"    }");
            Ins(&R,out,"    $value = _g_text_decoder.decode(_s_$name.subarray(0,_e_$name));");
        }
    } else if (GetJsBltin(field) == &amc_jsbltin_string) {
        // fixed-length, NUL-padded string: read/write totsize_byte bytes, trim pad on decode.
        Set(R,"$nbyte", tempstr() << field.p_arg->totsize_byte);
        if (encode) {
            Ins(&R,out,"    let _a_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nbyte);");
            Ins(&R,out,"    _a_$name.fill(0);");
            Ins(&R,out,"    _g_text_encoder.encodeInto($value,_a_$name);");
        } else {
            Ins(&R,out,"    let _s_$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$nbyte);");
            Ins(&R,out,"    let _e_$name = _s_$name.indexOf(0);");
            Ins(&R,out,"    $value = _g_text_decoder.decode(_e_$name < 0 ? _s_$name : _s_$name.subarray(0,_e_$name));");
        }
    } else {
        tempstr jsclass = GetJsClass(field);
        Set(R,"$jsclass",jsclass);
        if (encode) {
            Ins(&R,out,"    $jsclass_Encode(view,$offset,$value);");
            TsImportMaybe(field,"$jsclass_Encode");
        } else {
            Ins(&R,out,"    $value = $jsclass_Decode(view,$offset);");
            TsImportMaybe(field,"$jsclass_Decode");
        }
    }
}

// Generate $ctype_Decode: read a $ctype from VIEW at OFFSET, the fixed fields at
// their static offsets, then the varlen tails framed by the length field.
void amc::TsGenDecode() {
    auto &ctype = *_db.genctx.p_ctype;
    auto &R = _db.genctx.R;
    if (amc::FTsctype *tsctype = ctype.c_tsctype) {
        Ins(&R,tsctype->funcs,"");
        Ins(&R,tsctype->funcs,"export function $ctype_Decode(view: DataView, offset: number): $ctype {");
        Ins(&R,tsctype->funcs,"    let parent = new $ctype;");
        int offset = TsGenFixedWalk(R,tsctype->funcs,ctype,false);
        // a length word below the fixed part or past VIEW, or tail ends out of order,
        // would slice bytes outside the frame: refuse the frame, as the other languages do
        if (amc::LengthField(ctype) && !zd_varlenfld_EmptyQ(ctype)) {
            tempstr inorder;
            tempstr prev("0");
            ind_beg(ctype_zd_varlenfld_curs,field,ctype) if (ctype_zd_varlenfld_Next(field)) {
                inorder << prev << " <= " << name_Get(field) << "_end && ";
                prev = tempstr() << name_Get(field) << "_end";
            }ind_end;
            inorder << prev << " <= length - " << offset;
            Set(R,"$fixed",tempstr() << offset);
            Set(R,"$inorder",inorder);
            Ins(&R,tsctype->funcs,"    if (length < $fixed || length > view.byteLength - offset || !($inorder)) {");
            Ins(&R,tsctype->funcs,"        throw new RangeError(\"$ctype_Decode: length \" + length + \" or a tail end lies outside the frame\");");
            Ins(&R,tsctype->funcs,"    }");
        }
        // read fields
        ind_beg(ctype_zd_varlenfld_curs,field,ctype) {
            Set(R,"$name",name_Get(field));
            Set(R,"$offset",tempstr()<<"offset+"<<offset);
            if (ctype_zd_varlenfld_Next(field)) {
                Set(R,"$fldlength","$name_end");
            } else {
                Set(R,"$fldlength",tempstr()<<"length-"<<offset);
            }
            if (ctype_zd_varlenfld_Prev(field)) {
                Set(R,"$prevname",name_Get(*ctype_zd_varlenfld_Prev(field)));
                Set(R,"$offset","$offset+$prevname_end");
                Set(R,"$fldlength","$fldlength-$prevname_end");
            }
            if (GetJsClass(field,false) == dmmeta_jsbltin_string) {
                Ins(&R,tsctype->funcs,"    parent.$name = _g_text_decoder.decode(new Uint8Array(view.buffer,view.byteOffset+$offset,$fldlength));");
            } else {
                Ins(&R,tsctype->funcs,"    parent.$name = new Uint8Array(view.buffer,view.byteOffset+$offset,$fldlength);");
            }
        }ind_end;
        Ins(&R,tsctype->funcs,"    return parent;");
        Ins(&R,tsctype->funcs,"}");
    }
}

// -----------------------------------------------------------------------------

// Whether FIELD appears in the printed form of its ctype.  Base injection,
// bitfields and message header type/length fields do not.
static bool TsPrintFieldQ(amc::FField &field) {
    bool skip = field.reftype == dmmeta_Reftype_reftype_Base
        || field.c_bitfld != NULL
        || (amc::FldfuncQ(field) && amc::ProjCodecQ(*field.p_ctype))
        || (field.p_ctype->c_msgtype && (field.c_typefld || field.c_lenfld));
    return !skip;
}

// TS template-literal fragment rendering FIELD of `parent`: an fconst field prints
// the constant name, a nested ctype its _Print, a u8 varlen its bytes as text
// (as C++ data_Print does), any other byte array its length, a scalar its value.
static tempstr TsPrintValueExpr(amc::FField &field) {
    tempstr ret;
    amc::FJsbltin *jsbltin = amc::GetJsBltin(field);
    tempstr access(tempstr() << "parent." << name_Get(field));
    if (c_fconst_N(field) && jsbltin->jsbltin == amc::dmmeta_jsbltin_number) {
        tempstr enumname(tempstr() << name_Get(*field.p_ctype));
        if (field.c_anonfld) {
            enumname << "Enum";
        } else {
            enumname << "_" << name_Get(field) << "_Enum";
        }
        // C++ prints a constant's name, which the enum key carries only for an identifier
        if (TsNameTableQ(field)) {
            enumname << "Name";
        }
        ret << "${" << enumname << "[" << access << "] ?? " << access << "}";
    } else if (field.reftype == dmmeta_Reftype_reftype_Varlen && field.arg == "u8") {
        ret << "${_g_text_decoder.decode(" << access << ")}";
    } else if (jsbltin->jsbltin == amc::dmmeta_jsbltin_Uint8Array) {
        ret << "${" << access << ".length}b";
    } else if (jsbltin->jsbltin == amc::dmmeta_jsbltin_object) {
        tempstr jsclass = amc::GetJsClass(field);
        amc::TsImportMaybe(field, tempstr() << jsclass << "_Print");
        ret << "${" << jsclass << "_Print(" << access << ")}";
    } else {
        ret << "${" << access << "}";
    }
    return ret;
}

// Generate $ctype_Print: render a decoded value as text, as the C++ Tuple print
// does: space-separated field:value pairs, or the bare value for one printed field.
// The body is a template literal assembled raw, because Ins would substitute the
// literal's ${...}.
void amc::TsGenPrint() {
    auto &ctype = *_db.genctx.p_ctype;
    if (amc::FTsctype *tsctype = ctype.c_tsctype) {
        int nfield = 0;
        ind_beg(ctype_c_field_curs,field,ctype) {
            nfield += TsPrintFieldQ(field);
        }ind_end;
        tempstr body;
        ind_beg(ctype_c_field_curs,field,ctype) {
            if (TsPrintFieldQ(field)) {
                if (ch_N(body)) {
                    body << " ";
                }
                if (nfield > 1) {
                    body << name_Get(field) << ":";
                }
                body << TsPrintValueExpr(field);
            }
        }ind_end;
        tsctype->funcs << "\n";
        tsctype->funcs << "export function " << name_Get(ctype) << "_Print(parent: " << name_Get(ctype) << "): string {\n";
        tsctype->funcs << "    return `" << body << "`;\n";
        tsctype->funcs << "}\n";
    }
}

// -----------------------------------------------------------------------------

// Whether FIELD is a JSON array in an interface: a Tary of an unpacked ctype.  A
// packed ctype has no Tary.
static bool TsArrayQ(amc::FField &field) {
    return amc::ProjArrayQ(field) && !amc::ProjCodecQ(*field.p_ctype);
}

// The TypeScript type of one element of array FIELD: a string, the type the JSON
// context maps a builtin to, or the interface of a projected ctype.
static tempstr TsArrayElem(amc::FField &field) {
    tempstr ret;
    if (field.p_arg->c_cstr) {
        ret << "string";
    } else if (field.p_arg->c_cjson) {
        ret << field.p_arg->c_cjson->p_jsbltin->jsbltin;
    } else {
        ret << name_Get(*field.p_arg);
        if (amc::ProjCodecQ(*field.p_arg)) {
            ret << "Json";
        }
    }
    return ret;
}

// Generate the interface of the current ctype for JSON payloads, where most fields
// stay strings.
void amc::TsGenJsonInterface() {
    auto &ctype = *_db.genctx.p_ctype;
    auto &R = _db.genctx.R;
    if (amc::FTsctype *tsctype = ctype.c_tsctype) {
        Ins(&R,tsctype->funcs,"");
        Ins(&R,tsctype->funcs, amc::ProjCodecQ(ctype) ? "export interface $ctypeJson {" : "export interface $ctype {");
        ind_beg(ctype_c_field_curs,field,ctype) {
            if (ctype.c_msgtype && field.c_typefld) {
                // type field in a message
            } else if (amc::FldfuncQ(field) && amc::ProjCodecQ(ctype)) {
                // a computed field, which the wire does not carry
            } else if (ctype.c_msgtype && field.c_lenfld) {
                // length field in a message
            } else if (field.reftype != dmmeta_Reftype_reftype_Val && !TsArrayQ(field) && !amc::ProjStringQ(field)) {
                // no JSON member: a pointer, an index, or a field of its parent's memory
            } else {
                // a nested ctype is its JSON shape: the Json interface beside a class with a
                // codec, or the interface that is the type itself
                amc::FJsbltin *jsbltin = GetJsBltin(field,true/*json*/);
                tempstr jsclass(GetJsClass(field,jsbltin));
                if (jsbltin->jsbltin == dmmeta_jsbltin_object && amc::ProjCodecQ(*field.p_arg)) {
                    jsclass << "Json";
                }
                if (TsArrayQ(field)) {
                    // the element is typed as a Val of it is, and imported only if it is a projected ctype
                    jsclass = TsArrayElem(field);
                    if (!field.p_arg->c_bltin && !field.p_arg->c_cstr && !field.p_arg->c_cjson) {
                        TsImportMaybe(field,jsclass);
                    }
                    jsclass << "[]";
                } else if (jsbltin->jsbltin == dmmeta_jsbltin_object) {
                    TsImportMaybe(field,jsclass);
                }
                Set(R,"$name",name_Get(field));
                Set(R,"$jsclass",jsclass);
                tempstr comment;
                if (ch_N(field.comment)) {
                    comment << " // " << field.comment;
                }
                Set(R,"$comment",comment,false);
                Ins(&R,tsctype->funcs,"    $name: $jsclass;$comment");
            }
        }ind_end;
        Ins(&R,tsctype->funcs,"}");
    }
}

void amc::JsGenCtype() {
    auto &ctype = *_db.genctx.p_ctype;
    auto &R = _db.genctx.R;
    if (amc::FTsctype *tsctype = ctype.c_tsctype) {
        Set(R,"$ctype",name_Get(ctype));
        if (amc::ProjCodecQ(ctype)) {
            TsGenEncode();
            TsGenDecode();
            TsGenPrint();
        }
        if (ctype.c_msg) {
            // the canonical text of the message's openacr layout, hashed to the layout's id
            // (GetOpenacrText), as its own constant so a bundle that never names it drops it
            algo::cstring layout(amc::GetOpenacrText(*ctype.c_msg));
            tempstr text;
            ind_beg(algo::cstring_ch_curs, c, layout) {
                if (c == '\n') {
                    text << "\\n";
                } else {
                    if (c == '"' || c == '\\') {
                        text << '\\';
                    }
                    text << c;
                }
            }ind_end;
            tsctype->funcs << "\n";
            tsctype->funcs << "// " << name_Get(ctype) << "_Openacr is the canonical text of the openacr layout of " << ctype.ctype << ",\n";
            tsctype->funcs << "// whose hash is the layout's id on /sys/schema.\n";
            tsctype->funcs << "export const " << name_Get(ctype) << "_Openacr = \"" << text << "\";\n";
        }
        TsGenJsonInterface();
        Set(R,"$csize", tempstr() << ctype.totsize_byte);
        Ins(&R,tsctype->body,"    static size(): number {");
        Ins(&R,tsctype->body,"        return $csize;");
        Ins(&R,tsctype->body,"    }");
    }
}


void amc::TsGenMsgtype() {
    auto &ns = *_db.genctx.p_ns;
    amc::FTsns &tsns = *ns.c_tsns;
    auto &R = _db.genctx.R;
    int msgcount(0);
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) {
        msgcount += TsQ(ctype) && ctype.c_msgtype;
    }ind_end;
    if (msgcount) {
        Ins(&R,tsns.filebody,"");
        Ins(&R,tsns.filebody,"export enum $ns_Msgtype {");
        ind_beg(amc::ns_c_ctype_curs,ctype,ns) if (TsQ(ctype) && ctype.c_msgtype) {
            Set(R,"$name",name_Get(ctype));
            Set(R,"$value",tempstr()<<ctype.c_msgtype->type);
            Ins(&R,tsns.filebody,"    $name = $value,");
        }ind_end;
        Ins(&R,tsns.filebody,"}");
    }
}

// Generate $ns_MsgPrint: decode a packed message by its msgtype and render it with
// the ctype's _Print; return null for a type this namespace does not define.
void amc::TsGenMsgPrint() {
    auto &ns = *_db.genctx.p_ns;
    amc::FTsns &tsns = *ns.c_tsns;
    auto &R = _db.genctx.R;
    int msgcount(0);
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) {
        msgcount += TsQ(ctype) && ctype.c_msgtype && ctype.c_pack;
    }ind_end;
    if (msgcount) {
        Ins(&R,tsns.filebody,"");
        Ins(&R,tsns.filebody,"export function $ns_MsgPrint(type: number, view: DataView, offset: number): {name: string, text: string} | null {");
        Ins(&R,tsns.filebody,"    switch (type) {");
        ind_beg(amc::ns_c_ctype_curs,ctype,ns) if (TsQ(ctype) && ctype.c_msgtype && ctype.c_pack) {
            Set(R,"$name",name_Get(ctype));
            Set(R,"$value",tempstr()<<ctype.c_msgtype->type);
            Ins(&R,tsns.filebody,"    case $value: return {name: \"$name\", text: $name_Print($name_Decode(view, offset))};");
        }ind_end;
        Ins(&R,tsns.filebody,"    default: return null;");
        Ins(&R,tsns.filebody,"    }");
        Ins(&R,tsns.filebody,"}");
    }
}

void amc::JsGenNs() {
    auto &ns = *_db.genctx.p_ns;
    amc::FTsns &tsns = *ns.c_tsns;
    auto &R = _db.genctx.R;
    Set(R,"$ns",ns.ns);
    bool codec = false;
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) {
        codec = codec || (TsQ(ctype) && amc::ProjCodecQ(ctype));
    }ind_end;
    if (codec) {
        Ins(&R,tsns.filebody,"let _g_text_decoder = new TextDecoder('utf-8');");
        Ins(&R,tsns.filebody,"let _g_text_encoder = new TextEncoder;");
    }
    TsGenMsgtype();
    TsGenMsgPrint();
}

// -----------------------------------------------------------------------------



// Coercion kind a text-tuple attr of FIELD parses into on the TS side: numeric
// args via Number() (u64 narrows to double, acceptable for display), bool by
// truth test, everything else a string.
static strptr TsCoercionOf(amc::FField &field) {
    tempstr jsclass(amc::GetJsClass(field, true/*json*/));
    return jsclass == "number" || jsclass == "bigint" ? strptr("number")
        : jsclass == "boolean" ? strptr("boolean")
        : strptr("string");
}

// -----------------------------------------------------------------------------

// Default of FIELD as the TS form presents it: the dmmeta dflt with ssim quoting
// removed ('"data"' -> data), other values verbatim.
static tempstr TsDfltUnquote(amc::FField &field) {
    strptr val = field.dflt.value;
    if (elems_N(val) >= 2 && val.elems[0] == '"' && val.elems[val.n_elems - 1] == '"') {
        val = ch_GetRegion(val, 1, val.n_elems - 2);
    }
    return tempstr(val);
}

// -----------------------------------------------------------------------------

// TS identifier for report ctype NAME: "abt_batch" -> "AbtBatch".  Project every
// report.* ctype into report_gen.ts as a runtime coercion table (attr name ->
// number|boolean|string) plus the row interface, so a UI reading report records
// tracks the schema.  A pure projection of the loaded dmmeta model, in schema order.
static void TsGenReportSchema(cstring &out, amc::FNs &ns) {
    ind_beg(amc::ns_c_ctype_curs, ctype, ns) {
        tempstr tsname;
        algo::strptr_PrintCamel(name_Get(ctype),tsname);
        out << "\n// " << ctype.ctype << ": " << ctype.comment << "\n";
        out << "export const Report" << tsname << " = {\n";
        ind_beg(amc::ctype_c_field_curs, field, ctype) {
            if (field.reftype != dmmeta_Reftype_reftype_Base) {
                out << "  " << name_Get(field) << ": \"" << TsCoercionOf(field) << "\",\n";
            }
        }ind_end;
        out << "} as const;\n\n";
        out << "export interface Report" << tsname << "Row {\n";
        ind_beg(amc::ctype_c_field_curs, field, ctype) {
            if (field.reftype != dmmeta_Reftype_reftype_Base) {
                out << "  readonly " << name_Get(field) << ": " << TsCoercionOf(field) << ";\n";
            }
        }ind_end;
        out << "}\n";
    }ind_end;
}

// Project every ssimfile ctype of an ssimdb namespace into a table of descriptors:
// attr name, coercion type, dmmeta default, and for substr fields the source field
// and Pathcomp expr.  A UI composing ssim tuples builds them from these, so dmmeta
// stays the source of truth.  Substr fields are not stored in tuples; the client
// uses them to compose the pkey (dmmeta.field's <ctype>.<name>).
static void TsGenSsimSchema(cstring &out, amc::FNs &ns) {
    out << "\nexport interface SsimFieldDesc {\n";
    out << "  readonly field: string;\n";
    out << "  readonly type: 'string' | 'number' | 'boolean';\n";
    out << "  readonly dflt: string;\n";
    out << "  readonly substr: { readonly srcfield: string; readonly expr: string } | null;\n";
    out << "}\n\n";
    out << "export interface SsimfileDesc {\n";
    out << "  readonly ssimfile: string;\n";
    out << "  readonly pkey: string;\n";
    out << "  readonly fields: readonly SsimFieldDesc[];\n";
    out << "}\n\n";
    tempstr nsname;
    algo::strptr_PrintCamel(ns.ns,nsname);
    out << "export const " << nsname << "Ssimfile = {\n";
    ind_beg(amc::ns_c_ctype_curs, ctype, ns) {
        if (amc::FSsimfile *ssimfile = ctype.c_ssimfile) {
            out << "  // " << ctype.ctype << ": " << ctype.comment << "\n";
            out << "  \"" << ssimfile->ssimfile << "\": {\n";
            out << "    ssimfile: \"" << ssimfile->ssimfile << "\",\n";
            // Find the pkey (first field) before the walk: a fieldless ctype would emit the closing
            // bracket with no `fields: [` to close.
            tempstr pkey;
            ind_beg(amc::ctype_c_field_curs, field, ctype) {
                if (pkey == "") {
                    pkey = name_Get(field);
                }
            }ind_end;
            out << "    pkey: \"" << pkey << "\",\n";
            out << "    fields: [\n";
            ind_beg(amc::ctype_c_field_curs, field, ctype) {
                out << "      { field: \"" << name_Get(field) << "\"";
                out << ", type: \"" << TsCoercionOf(field) << "\"";
                out << ", dflt: \"";
                TsJsEscape(out, strptr(TsDfltUnquote(field)));
                out << "\"";
                if (amc::FSubstr *substr = field.c_substr) {
                    out << ", substr: { srcfield: \"" << name_Get(*substr->p_srcfield) << "\", expr: \"";
                    TsJsEscape(out, substr->expr.value);
                    out << "\" } },\n";
                } else {
                    out << ", substr: null },\n";
                }
            }ind_end;
            out << "    ],\n";
            out << "  },\n";
        }
    }ind_end;
    out << "} as const;\n";
}

// Emit into OUT the signature of each dispatch of NS a displang row projects into
// TypeScript, as twenty digest bytes.  A client presents it in its connect, and a
// gateway built from another schema refuses it.  Every projection carries it under
// the same name.
static void TsGenSignature(cstring &out, amc::FNs &ns) {
    amc::FLang *lang = amc::ind_lang_Find(amc::amcdb_lang_ts);
    if (lang) {
        ind_beg(amc::ns_c_dispatch_curs, dispatch, ns) if (amc::ProjDispatchQ(dispatch, *lang)) {
            algo_lib::Replscope R;
            R.strict = 2;
            tempstr bytes;
            algo::ListSep ls(", ");
            for (int i = 0; i < 20; i++) {
                bytes << ls;
                algo::u64_PrintHex(dispatch.signature.signature_elems[i], bytes, 2, true);
            }
            Set(R,"$name",name_Get(dispatch));
            Set(R,"$dispatch",dispatch.dispatch);
            Set(R,"$bytes",bytes);
            Ins(&R,out,"");
            Ins(&R,out,"// The signature of dispatch $dispatch, which a peer built from the same");
            Ins(&R,out,"// schema presents and expects.");
            Ins(&R,out,"export const $name_Signature = new Uint8Array([$bytes]);");
        }ind_end;
    }
}

// Emit into OUT the version of NS from dmmeta.nsversion, as the constants
// Nsversion_major and Nsversion_minor, when NS has a version row.
static void TsGenNsversion(cstring &out, amc::FNs &ns) {
    if (ns.c_nsversion) {
        out << eol;
        out << "// Version of namespace " << ns.ns << ", from dmmeta.nsversion" << eol;
        out << "export const Nsversion_major = " << ns.c_nsversion->major << ";" << eol;
        out << "export const Nsversion_minor = " << ns.c_nsversion->minor << ";" << eol;
    }
}

// Emit the TypeScript text of namespace NS into its records: each projected
// ctype's fields, then its codec and interface, then the module prologue.  One
// namespace's text reads only that namespace's records.
static void TsGenText(amc::FNs &ns) {
    amc::_db.genctx.p_ns = &ns;
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) if (amc::TsQ(ctype)) {
        amc::_db.genctx.p_ctype = &ctype;
        ind_beg(amc::ctype_c_field_curs, field,ctype) {
            amc::_db.genctx.p_field = &field;
            ResetVars(amc::_db.genctx);
            amc::JsGenField();
        }ind_end;
        amc::_db.genctx.p_field = NULL;
    }ind_end;
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) if (amc::TsQ(ctype)) {
        amc::_db.genctx.p_ctype = &ctype;
        ResetVars(amc::_db.genctx);
        amc::JsGenCtype();
    }ind_end;
    amc::_db.genctx.p_ctype = NULL;
    ResetVars(amc::_db.genctx);
    amc::JsGenNs();
}

// -----------------------------------------------------------------------------

// Write the TypeScript module of the current namespace when it holds a projected
// ctype: the prologue, a class per packed ctype with codec and interface, an
// interface per unpacked one, and the schemas and dispatch signatures.
void amc::gen_lang_ts() {
    auto &ns = *_db.c_ns;
    algo_lib::Replscope R;
    R.strict=2;
    amc::FTsns *tsns = amc::_db.proj_refuse ? NULL : ns.c_tsns;
    if (tsns) {
        TsGenText(ns);
        Set(R,"$ns",ns.ns);
        cstring &out= outfile_Create(ns, Subst(R,"ts/gen/$ns_gen.ts")).text;
        Ins(&R,out,"export {};");
        out << tsns->imports << tsns->filebody;
        ind_beg(ns_c_ctype_curs,ctype,ns) {
            if (amc::FTsctype *tsctype = ctype.c_tsctype) {
                Set(R,"$ctype",name_Get(ctype));
                Set(R,"$args",tsctype->args);
                if (amc::ProjCodecQ(ctype)) {
                    Ins(&R,out,"");
                    Ins(&R,out,"export class $ctype {");
                    InsertIndent(out,tsctype->body,1);
                    Ins(&R,out,"    constructor($args) {");
                    InsertIndent(out,tsctype->ctor,2);
                    Ins(&R,out,"    }");
                    Ins(&R,out,"}");
                }
                out << tsctype->funcs;
            }
        }ind_end;
        if (ns.ns == "report") {
            TsGenReportSchema(out, ns);
        }
        if (ns.nstype == dmmeta_Nstype_ssimdb) {
            TsGenSsimSchema(out, ns);
        }
        TsGenSignature(out, ns);
        TsGenNsversion(out, ns);
    }
}
