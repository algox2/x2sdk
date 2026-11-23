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
// Target: x2write (exe) -- X2 - Write client
// Exceptions: yes
// Source: cpp/x2write/layout.cpp -- Openacr layouts: load -layout, register a layout, encode a message by it
//

// An app that defines its own openacr messages registers the layout of each on
// /sys/schema, asks the office for each one's type number, and publishes its messages,
// which the client library sends with that number.  -layout names a file of the
// gendb.msg and gendb.msgfield rows amc derives for the app's tree, loaded once at
// startup.  -payload:layout registers the layout of each ctype named on an input line,
// and -payload:openacr encodes each input line, a message in ssim form, by its ctype's
// layout.  A layout's id is the hash of its canonical text (lib_x2prot): the gendb.msg
// row, then the field rows in ascending key order, each as its generated printer writes
// it and ended by a newline.  Registering and encoding take the id from that text.

#include "include/algo.h"
#include "include/x2write.h"
#include "include/lib_x2prot.h"


// Read the line LINE of the -layout file into a layout, and return whether it is a row
// of the kind the pass reads: a gendb.msg row with MSGPASS, a gendb.msgfield row without.
// A msg row creates a layout, and a field row joins the layout its ctype has, made by the
// first pass.
static bool LoadLayoutLine(algo::strptr line, bool msgpass) {
    gendb::Msg msg;
    gendb::Msgfield row;
    bool ret = false;
    if (msgpass && gendb::Msg_ReadStrptrMaybe(msg, line)) {
        x2write::FLayout &layout = x2write::layout_Alloc();
        layout.ctype = msg.ctype;
        layout.msg = msg;
        vrfy(x2write::layout_XrefMaybe(layout), tempstr() << "x2write: -layout names " << msg.ctype << " twice");
        ret = true;
    } else if (!msgpass && gendb::Msgfield_ReadStrptrMaybe(row, line)) {
        x2write::FLayoutfld &fld = x2write::layoutfld_Alloc();
        x2write::layoutfld_CopyIn(fld, row);
        vrfy(x2write::layoutfld_XrefMaybe(fld), tempstr() << "x2write: -layout has a field of " << gendb::msg_Get(row) << " and no gendb.msg row for it");
        ret = true;
    }
    return ret;
}

// Return the canonical text of LAYOUT, which its id hashes: the gendb.msg row, then each
// field row in ascending key order, each ended by a newline.
tempstr x2write::GetLayoutText(x2write::FLayout &layout) {
    tempstr ret;
    ret << layout.msg << "\n";
    ind_beg(x2write::layout_c_layoutfld_curs, fld, layout) {
        gendb::Msgfield row;
        x2write::layoutfld_CopyOut(fld, row);
        ret << row << "\n";
    }ind_end;
    return ret;
}

// Load the layouts of the file -layout names, sort each one's fields by key, and compute
// each id.  A line that is neither a gendb.msg nor a gendb.msgfield row stops x2write with
// the reason.  The file may hold a whole tree's rows, so a layout is judged only when a
// line uses it (GetLayoutWhy).
void x2write::LoadLayout() {
    vrfy(_db.cmdline.layout != "", "x2write: -payload:layout and -payload:openacr need -layout:<file>");
    algo::FileFlags flags(algo_FileFlags__throw);
    tempstr content(algo::FileToString(_db.cmdline.layout, flags));
    ind_beg(algo::Line_curs, line, content) if (ch_N(Trimmed(line)) > 0) {
        LoadLayoutLine(line, true);
    }ind_end;
    ind_beg(algo::Line_curs, line, content) if (ch_N(Trimmed(line)) > 0) {
        gendb::Msg msg;
        bool known = gendb::Msg_ReadStrptrMaybe(msg, line) || LoadLayoutLine(line, false);
        vrfy(known, tempstr() << "x2write: " << _db.cmdline.layout << " holds a line that is no gendb.msg or gendb.msgfield row" << Keyval("line", algo::LimitLengthEllipsis(line, 120)));
    }ind_end;
    ind_beg(x2write::_db_layout_curs, layout, x2write::_db) {
        x2write::c_layoutfld_QuickSort(layout);
        tempstr text(x2write::GetLayoutText(layout));
        layout.schema_id = lib_x2prot::GetSchemaId(x2::Schemakind(x2_Schemakind_openacr), layout.ctype, text);
    }ind_end;
}

// Return why LAYOUT cannot lay out an app's message, or empty when it can: its gendb.msg
// row frames the message by ams.MsgHeader (lib_x2prot::OpenacrMsgMaybe) and each field
// lies inside it (lib_x2prot::OpenacrFieldMaybe).
tempstr x2write::GetLayoutWhy(x2write::FLayout &layout) {
    gendb::Msg msg;
    tempstr ret(lib_x2prot::OpenacrMsgMaybe(layout.ctype, x2write::GetLayoutText(layout), msg));
    ind_beg(x2write::layout_c_layoutfld_curs, fld, layout) if (ch_N(ret) == 0) {
        gendb::Msgfield row;
        x2write::layoutfld_CopyOut(fld, row);
        ret << lib_x2prot::OpenacrFieldMaybe(msg, row);
    }ind_end;
    return ret;
}

// Set VAL to the unsigned integer VALUE writes in decimal, and return whether VALUE is
// all digits and at most WIDTH bytes wide.  A sign, an empty value, trailing text and an
// over-wide value are refused, so a line never publishes a different number.
static bool UnsignedReadMaybe(algo::strptr value, i32 width, u64 &val) {
    bool ret = width >= 1 && width <= 8 && lib_x2prot::DecimalIdMaybe(value, val);
    return ret && (width == 8 || val >> (width * 8) == 0);
}

// Set VAL to the signed integer VALUE writes in decimal, with an optional leading minus,
// and return whether it fits WIDTH bytes.  An empty value and trailing text are refused.
static bool SignedReadMaybe(algo::strptr value, i32 width, i64 &val) {
    bool neg = ch_N(value) > 0 && value.elems[0] == '-';
    u64 mag = 0;
    bool ret = width >= 1 && width <= 8 && lib_x2prot::DecimalIdMaybe(neg ? algo::RestFrom(value, 1) : value, mag);
    u64 bound = u64(1) << (width * 8 - 1);
    ret = ret && (neg ? mag <= bound : mag < bound);
    if (ret) {
        val = neg ? i64(0 - mag) : i64(mag);
    }
    return ret;
}

// Set VAL to the number VALUE writes, and return whether all of VALUE is a finite number
// that a float of WIDTH bytes holds.
static bool FloatReadMaybe(algo::strptr value, i32 width, double &val) {
    tempstr text(value);
    char *end = NULL;
    double dval = ch_N(text) > 0 ? strtod(Zeroterm(text), &end) : 0;
    bool ret = ch_N(text) > 0 && end == Zeroterm(text) + ch_N(text) && isfinite(dval)
        && (width == 8 || (width == 4 && fabs(dval) <= FLT_MAX));
    if (ret) {
        val = dval;
    }
    return ret;
}

// Return whether ARG, the ctype of a fixed field, is an unsigned integer.
static bool UnsignedArgQ(algo::strptr arg) {
    return arg == "u8" || arg == "u16" || arg == "u32" || arg == "u64";
}

// Return whether ARG, the ctype of a fixed field, is a signed integer.
static bool SignedArgQ(algo::strptr arg) {
    return arg == "i8" || arg == "i16" || arg == "i32" || arg == "i64";
}

// Return whether ARG, the ctype of a fixed field, is a floating-point number.
static bool FloatArgQ(algo::strptr arg) {
    return arg == "f32" || arg == "float" || arg == "f64" || arg == "double";
}

// Write the value VALUE of the inline field FLD into the message BODY, and return why it
// cannot, or empty.  An integer, bool or number is written natively at its width; a string
// fills its bytes as the field's format ends one: NUL-filled for a fixed char array, pad
// byte for rightpad or leftpad, and the length in the last byte for rpascal.
static tempstr EncodeInline(x2write::FLayoutfld &fld, algo::strptr value, algo::ByteAry &body) {
    tempstr ret;
    algo::strptr arg(fld.arg);
    u8 *at = body.ary_elems + fld.offset;
    u64 uval = 0;
    i64 ival = 0;
    double dval = 0;
    bool bval = false;
    bool fixed = fld.fldtype == algo_Fldtype_fixed;
    if (fld.offset < 0 || fld.width <= 0 || u64(fld.offset) + u64(fld.width) > u64(body.ary_n)) {
        ret << "lies outside the message";
    } else if (fixed && UnsignedArgQ(arg)) {
        if (UnsignedReadMaybe(value, fld.width, uval)) {
            memcpy(at, &uval, fld.width);
        } else {
            ret << "takes an unsigned integer of " << fld.width << " bytes";
        }
    } else if (fixed && SignedArgQ(arg)) {
        if (SignedReadMaybe(value, fld.width, ival)) {
            memcpy(at, &ival, fld.width);
        } else {
            ret << "takes a signed integer of " << fld.width << " bytes";
        }
    } else if (fixed && arg == "bool") {
        if (bool_ReadStrptrMaybe(bval, value)) {
            at[0] = bval ? 1 : 0;
        } else {
            ret << "takes a bool";
        }
    } else if (fixed && FloatArgQ(arg) && (fld.width == 4 || fld.width == 8)) {
        float fval = 0;
        if (!FloatReadMaybe(value, fld.width, dval)) {
            ret << "takes a number that a float of " << fld.width << " bytes holds";
        } else if (fld.width == 4) {
            fval = float(dval);
            memcpy(at, &fval, 4);
        } else {
            memcpy(at, &dval, 8);
        }
    } else if (fixed && arg == "char" && ch_N(value) <= fld.width) {
        memcpy(at, value.elems, ch_N(value));
    } else if (fld.fldtype == algo_Fldtype_rightpad && ch_N(value) <= fld.width) {
        memset(at, u8(fld.aux), fld.width);
        memcpy(at, value.elems, ch_N(value));
    } else if (fld.fldtype == algo_Fldtype_leftpad && ch_N(value) <= fld.width) {
        memset(at, u8(fld.aux), fld.width);
        memcpy(at + fld.width - ch_N(value), value.elems, ch_N(value));
    } else if (fld.fldtype == algo_Fldtype_rpascal && ch_N(value) < fld.width) {
        memcpy(at, value.elems, ch_N(value));
        at[fld.width - 1] = u8(ch_N(value));
    } else if (fixed || fld.fldtype == algo_Fldtype_rightpad || fld.fldtype == algo_Fldtype_leftpad || fld.fldtype == algo_Fldtype_rpascal) {
        ret << "is " << fld.fldtype << " " << arg << " of " << fld.width << " bytes, which does not hold the value";
    } else {
        ret << "is " << fld.fldtype << ", which x2write does not encode";
    }
    return ret;
}

// Encode the ssim message LINE, <ctype>  <field>:<value> ..., into BODY by the layout
// -layout gives its ctype, and return that layout, or NULL with ERR saying why the line
// does not encode.  BODY is framed by an ams.MsgHeader whose type is the layout's and
// whose length is the message's own; a field the line omits is zero.  A varlen field with
// no end field runs to the message's end, so a line fills at most one.
x2write::FLayout *x2write::EncodeOpenacr(algo::strptr line, algo::ByteAry &body, algo::cstring &err) {
    algo::Tuple tuple;
    bool parsed = algo::Tuple_ReadStrptrMaybe(tuple, line);
    x2write::FLayout *layout = parsed ? x2write::ind_layout_Find(tuple.head.value) : NULL;
    tempstr unfit(layout ? x2write::GetLayoutWhy(*layout) : tempstr());
    algo::strptr tail;
    bool tailset = false;
    ary_RemoveAll(body);
    if (!parsed) {
        err << "not an ssim message";
    } else if (!layout) {
        err << "-layout has no layout of " << tuple.head.value;
    } else if (ch_N(unfit) > 0) {
        err << unfit;
    } else {
        algo::aryptr<u8> fixed = ary_AllocN(body, layout->msg.len);
        memset(fixed.elems, 0, elems_N(fixed));
        ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
            x2write::FLayoutfld *found = NULL;
            ind_beg(x2write::layout_c_layoutfld_curs, fld, *layout) {
                found = !found && x2write::name_Get(fld) == algo::strptr(attr.name) ? &fld : found;
            }ind_end;
            bool tailfld = found && found->fldtype == algo_Fldtype_varlen && found->width == 0;
            tempstr why;
            if (!found) {
                why << "names no field of the layout";
            } else if (tailfld && tailset) {
                why << "is a second varlen field, and the message holds one";
            } else if (tailfld && found->offset != layout->msg.len) {
                why << "starts at " << found->offset << ", away from the end of the fixed part";
            } else if (tailfld) {
                tail = attr.value;
                tailset = true;
            } else {
                why << EncodeInline(*found, attr.value, body);
            }
            if (ch_N(why) > 0 && ch_N(err) == 0) {
                err << attr.name << " " << why;
            }
        }ind_end;
    }
    if (layout && ch_N(err) == 0) {
        ary_Addary(body, algo::strptr_ToMemptr(tail));
        ams::MsgHeader *hdr = (ams::MsgHeader*)body.ary_elems;
        hdr->type = u32(layout->msg.type);
        hdr->length = u32(body.ary_n);
    }
    return ch_N(err) == 0 ? layout : NULL;
}
