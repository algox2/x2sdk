// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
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
// Source: cpp/amc/read.cpp -- Read ctype from string, tuple or JSON
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static void GenRead_Tuple(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FCfmt &cfmt) {
    int n_anon = c_anonfld_N(ctype);
    amc::FFunc& func = amc::CreateCurFunc(false, "ReadTupleMaybe");
    Ins(&R, func.proto, "$Name_ReadTupleMaybe()",false);
    AddProtoArg(func, Subst(R,"$Cpptype &"), "parent");
    AddProtoArg(func, "algo::Tuple &", "tuple");
    AddRetval(func, "bool", "retval", "true");
    func.glob = true;
    func.extrn = cfmt.printfmt == dmmeta_Printfmt_printfmt_Extern;
    Ins(&R, func.comment, "Read fields of $Cpptype from attributes of ascii tuple TUPLE");
    if (n_anon > 0) {
        Ins(&R, func.body      , "int anon_idx = 0;");
    }
    if (!func.extrn) {
        Ins(&R, func.body      , "ind_beg(algo::Tuple_attrs_curs,attr,tuple) {");
        if (n_anon > 0) {
            Ins(&R, func.body  , "    if (ch_N(attr.name) == 0) {");
            Ins(&R, func.body  , "        attr.name = $Name_GetAnon(parent, anon_idx++);");
            Ins(&R, func.body  , "    }");
        }
        Ins(&R, func.body      , "    retval = $Name_ReadFieldMaybe(parent, attr.name, attr.value);");
        Ins(&R, func.body      , "    if (!retval) {");
        Ins(&R, func.body      , "        break;");
        Ins(&R, func.body      , "    }");
        Ins(&R, func.body      , "}ind_end;");
        if (n_anon > 0) {
            MaybeUnused(func, "anon_idx");
        }
    }
}

// -----------------------------------------------------------------------------

static void Ctype_ReadStrptrMaybe_Ssim(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FFunc &readstrptr) {
    Set(R, "$CtypeName", ctype.ctype);
    Ins(&R, readstrptr.comment, "The format of the string is an ssim Tuple");
    // Detect both variants -- ssimfile name AND ctype name
    if (ctype.c_ssimfile) {
        Set(R, "$SsimfileName", ctype.c_ssimfile->ssimfile);
        Ins(&R, readstrptr.body     , "retval = algo::StripTypeTag(in_str, \"$SsimfileName\") || algo::StripTypeTag(in_str, \"$CtypeName\");");
    } else {
        Ins(&R, readstrptr.body     , "retval = algo::StripTypeTag(in_str, \"$CtypeName\");");
    }
    int n_anon = c_anonfld_N(ctype);
    if (n_anon > 0) {
        Ins(&R, readstrptr.body , "int anon_idx = 0;");
    }
    Ins(&R, readstrptr.body     , "ind_beg(algo::Attr_curs, attr, in_str) {");
    if (n_anon > 0) {
        Ins(&R, readstrptr.body , "    if (ch_N(attr.name) == 0) {");
        Ins(&R, readstrptr.body , "        attr.name = $Name_GetAnon(parent, anon_idx++);");
        Ins(&R, readstrptr.body , "    }");
    }
    Ins(&R, readstrptr.body     , "    retval = retval && $Name_ReadFieldMaybe(parent, attr.name, attr.value);");
    Ins(&R, readstrptr.body     , " }ind_end;");
    if (n_anon > 0) {
        MaybeUnused(readstrptr, "anon_idx");
    }
    MaybeUnused(readstrptr, "parent");
    MaybeUnused(readstrptr, "in_str");
}

// -----------------------------------------------------------------------------

static void Ctype_ReadStrptrMaybe_Sep(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FFunc &readstrptr, strptr sep) {
    Ins(&R, readstrptr.comment, "The format of the string is a string with separated values");
    Ins(&R, readstrptr.body, "algo::strptr value;");
    int counter = 0;
    amc::FField *lastfld = NULL;
    ind_beg(amc::ctype_c_field_curs, field,ctype) {
        if (HasReadExprQ(field)) {
            lastfld = &field;
        }
    }ind_end;
    ind_beg(amc::ctype_c_field_curs, field,ctype) {
        if (HasReadExprQ(field) && bh_bitfld_EmptyQ(field)) {
            char c = sep.elems[u32_Min(counter, elems_N(sep)-1)];
            counter++;
            tempstr cpp_char;
            char_PrintCppSingleQuote(c, cpp_char);
            Set(R, "$cppchar", cpp_char);
            Set(R, "$name", name_Get(field));
            Ins(&R, readstrptr.body, "");
            if (&field != lastfld) {
                Ins(&R, readstrptr.body, "algo::NextSep(in_str, $cppchar, value);");
            } else {
                Ins(&R, readstrptr.body, "value = in_str;");// no more -- scan the rest
            }
            Set(R, "$ReadExpr", ReadFieldExpr(field, "parent", "value"));
            Ins(&R, readstrptr.body    , "retval = retval && $ReadExpr;");
        }
    }ind_end;
    if (counter-1 != elems_N(sep)) {
        prerr("amc.bad_sep"
              <<Keyval("ctype",ctype.ctype)
              <<Keyval("need_sep_len", counter-1)
              <<Keyval("sep_len", elems_N(sep))
              <<Keyval("comment","Separator string must match the number of fields in ctype"));
        algo_lib::_db.exit_code++;
    }
}

// -----------------------------------------------------------------------------

static void Ctype_ReadStrptrMaybe_Raw(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FFunc &readstrptr) {
    if (c_datafld_N(ctype)>0) {
        Ins(&R, readstrptr.comment, "The format of the string is the format of the $Cpptype's only field");
    }
    int nprint = 0;
    ind_beg(amc::ctype_c_field_curs, field,ctype) {
        bool good = true;
        good &= HasReadExprQ(field);
        good &= !field.c_bitfld;
        if (good) {
            Set(R,"$name",name_Get(field));
            Set(R,"$fns",ns_Get(field));
            Set(R,"$Fldtype",field.cpp_type);
            Set(R, "$ReadExpr", ReadFieldExpr(field, "parent", "in_str"));
            Ins(&R, readstrptr.body, "retval = retval && $ReadExpr;");
            nprint++;
        }
    }ind_end;
    if (nprint > 1) {
        prerr("amc.too_raw"
              <<Keyval("ctype",ctype.ctype)
              <<Keyval("comment","Raw format expects 1 printable field"));
        algo_lib::_db.exit_code++;
    }
    if (nprint == 0) {
        verblog("amc.not_raw_enough  ctype:"<<ctype.ctype<<"  comment:'Raw format expects at least 1 printable field'");
    }
    MaybeUnused(readstrptr, "parent");
    MaybeUnused(readstrptr, "in_str");
}

// -----------------------------------------------------------------------------

static void Ctype_ReadStrptrMaybe_Bitset(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FCfmt &cfmt, amc::FFunc &readstrptr) {
    vrfy(ch_N(cfmt.sep)==1, tempstr()<<"For Bitset only one-char separator is supported: "<<cfmt.cfmt);
    cstring sep;
    char_PrintCppSingleQuote(cfmt.sep.ch[0],sep);
    Set(R, "$sep", sep);
    Set(R, "$ns", ns_Get(ctype));
    Ins(&R, readstrptr.body        ,"// Clear affected bits first)"); // default may be true
    ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.arg == "bool") {
        Set(R, "$name", name_Get(field));
        Ins(&R, readstrptr.body, tempstr()<<AssignExpr(field,"parent","false",false)<<";");
    }ind_end;
    Ins(&R, readstrptr.body        ,"// Read $sep-separated list of bools");
    Ins(&R, readstrptr.body        ,"while (ch_N(in_str)) {");
    Ins(&R, readstrptr.body        ,"    strptr field_name;");
    Ins(&R, readstrptr.body        ,"    algo::NextSep(in_str,$sep,field_name);");
    Ins(&R, readstrptr.body        ,"    field_name = algo::Trimmed(field_name);");
    Ins(&R, readstrptr.body        ,"    if (ch_N(field_name)) {");
    Ins(&R, readstrptr.body        ,"        $ns::FieldId field_id;");
    Ins(&R, readstrptr.body        ,"        bool ok = $ns::value_SetStrptrMaybe(field_id,field_name);");
    Ins(&R, readstrptr.body        ,"        if (ok) {");
    Ins(&R, readstrptr.body        ,"            switch (field_id) {");
    ind_beg(amc::ctype_c_field_curs,field,ctype) if (field.arg == "bool") {
        Set(R, "$name", name_Get(field));
        Ins(&R, readstrptr.body    ,"            case $ns_FieldId_$name: {");
        Ins(&R, readstrptr.body,                     tempstr()<<AssignExpr(field,"parent","true",false)<<";");
        Ins(&R, readstrptr.body    ,"            } break;");
    }ind_end;
    Ins(&R, readstrptr.body        ,"            default: ok = false; break;");
    Ins(&R, readstrptr.body        ,"            }");
    Ins(&R, readstrptr.body        ,"        }");
    Ins(&R, readstrptr.body        ,"        if (!ok) {");
    Ins(&R, readstrptr.body        ,"            algo_lib::AppendErrtext(\"bitfld\",field_name);");
    Ins(&R, readstrptr.body        ,"            retval = false;");
    Ins(&R, readstrptr.body        ,"        }");
    Ins(&R, readstrptr.body        ,"    }");
    Ins(&R, readstrptr.body        ,"}");
    MaybeUnused(readstrptr, "parent");
    MaybeUnused(readstrptr, "in_str");
}

// -----------------------------------------------------------------------------

// Dispatach on field name, and read appropriate field
void amc::tfunc_Ctype_ReadFieldMaybe() {
    amc::FCtype &ctype = *amc::_db.genctx.p_ctype;
    bool doit = false;
    ind_beg(amc::ctype_zs_cfmt_curs,cfmt,ctype) if (cfmt.read
                                                    && !(   cfmt.printfmt == dmmeta_Printfmt_printfmt_Raw
                                                            || cfmt.printfmt == dmmeta_Printfmt_printfmt_Extern)) {
        doit = true;
    }ind_end;
    bool has_varlen=false;
    ind_beg(amc::ctype_c_field_curs,field,ctype) {
        has_varlen
            = field.reftype == dmmeta_Reftype_reftype_Varlen
            || field.reftype == dmmeta_Reftype_reftype_Inlary
            || field.reftype == dmmeta_Reftype_reftype_Tary;
        if (has_varlen) {
            break;
        }
    }ind_end;

    if (doit) {
        algo_lib::Replscope R;
        Set(R, "$ns", ns_Get(ctype));
        Set(R, "$Name", name_Get(ctype));
        Set(R, "$Cpptype", ctype.cpp_type);
        // Spell out the proto: CreateCurFunc(true) drops the ctype-name prefix for a global ctype,
        // but callers link the prefixed name.  Like Print, it keeps its explicit row argument.
        amc::FFunc& fcn = amc::CreateCurFunc();
        Ins(&R, fcn.proto, "$Name_ReadFieldMaybe()", false);
        fcn.glob = true;
        fcn.extrn = false;
        AddRetval(fcn, "bool", "retval", "true");
        AddProtoArg(fcn, amc::Refto(ctype.cpp_type), "parent");
        AddProtoArg(fcn, "algo::strptr", "field");
        AddProtoArg(fcn, "algo::strptr", "strval");
        Ins(&R, fcn.body       , "$ns::FieldId field_id;");
        Set(R, "$strippedfield", has_varlen ? "algo::Pathcomp(field, \".LL\")" : "field");
        Ins(&R, fcn.body       , "(void)value_SetStrptrMaybe(field_id,$strippedfield);");
        Ins(&R, fcn.body       , "switch(field_id) {");
        ind_beg(amc::ctype_c_field_curs, field,ctype) {
            Set(R, "$name", name_Get(field));
            Set(R, "$ReadExpr", ReadFieldExpr(field, "parent", "strval"));
            Ins(&R, fcn.body,"case $ns_FieldId_$name: {");
            Ins(&R, fcn.body,"    retval = $ReadExpr;");
            if (c_pmaskfld_member_N(field) > 0) {
                Ins(&R, fcn.body,"    if (retval) {");
                fcn.body << SetPresentExpr(field, "parent");
                Ins(&R, fcn.body,"    }");
            }
            Ins(&R, fcn.body,"} break;");
        }ind_end;
        // An attribute naming no field is skipped as acr skips it; under algo_lib::_db.strict_attr
        // it is an error.  acr.rowid is never an error.
        Ins(&R, fcn.body, "default: {");
        Ins(&R, fcn.body, "    if (!ch_N(field) || (algo_lib::_db.strict_attr && field != \"acr.rowid\")) {");
        Ins(&R, fcn.body, "        retval = false;");
        Ins(&R, fcn.body, "        algo_lib::AppendErrtext(\"comment\", \"unrecognized attr\");");
        Ins(&R, fcn.body, "    }");
        Ins(&R, fcn.body, "} break;");
        Ins(&R, fcn.body, "}");
        Ins(&R, fcn.body, "if (!retval) {");
        Ins(&R, fcn.body, "    algo_lib::AppendErrtext(\"attr\",field);");
        Ins(&R, fcn.body, "}");
        // a global's field readers collapse the parent argument, which can leave this
        // dispatcher's row argument unused
        MaybeUnused(fcn, "parent");
    }
}

// -----------------------------------------------------------------------------

// True when CTYPE has a Json cfmt with read:Y, so amc generates $Name_ReadJsonMaybe for it
// (or the user writes it, for printfmt:Extern).
bool amc::JsonReadQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        ret = ret || (cfmt.read && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Json);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when CTYPE prints a JSON object: it has a Json cfmt with print:Y whose printfmt
// is neither Extern (a scalar's own print) nor Raw (the node of its one field).
static bool JsonObjectPrintQ(amc::FCtype &ctype) {
    bool ret = false;
    ind_beg(amc::ctype_zs_cfmt_curs, cfmt, ctype) {
        ret = ret || (cfmt.print && strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Json
                      && cfmt.printfmt != dmmeta_Printfmt_printfmt_Extern
                      && cfmt.printfmt != dmmeta_Printfmt_printfmt_Raw);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Emit into FUNC, at indent $ind, the read of one value of type VALTYPE from the JSON
// node $jnode into $dest, setting retval.  A type with a Json cfmt read:Y reads the node
// through its own ReadJsonMaybe; any other type reads the node's text
// (lib_json::ScalarTextMaybe) through its String read.  $name names the locals.
static void EmitReadJsonValue(algo_lib::Replscope &R, amc::FFunc &func, amc::FCtype &valtype) {
    Set(R, "$Ftype", valtype.cpp_type);
    if (amc::JsonReadQ(valtype)) {
        Ins(&R, func.body, "${ind}retval = $Ftype_ReadJsonMaybe($dest, $jnode);");
    } else {
        Ins(&R, func.body, "${ind}algo::strptr $name_text;");
        Ins(&R, func.body, "${ind}retval = lib_json::ScalarTextMaybe($jnode, $name_text);");
        Ins(&R, func.body, "${ind}retval = retval && $Ftype_ReadStrptrMaybe($dest, $name_text);");
    }
}

// -----------------------------------------------------------------------------

// Emit into FUNC, at indent $ind, the read of array field FIELD from the JSON node
// $jnode: a JSON array whose elements replace the field's elements, each read as
// EmitReadJsonValue reads a value.  An Inlary refuses more elements than it holds; a
// fixed one refuses fewer, and a variable one with a min fills up to its min.
static void EmitReadJsonArray(algo_lib::Replscope &R, amc::FFunc &func, amc::FField &field) {
    bool inlary = field.reftype == dmmeta_Reftype_reftype_Inlary;
    bool fixed = inlary && amc::FixaryQ(field);
    Set(R, "$Ftype", field.p_arg->cpp_type);
    Set(R, "$pararg", amc::ParentArgExpr(*field.p_ctype, "row", false));
    Ins(&R, func.body, "${ind}retval = $jnode.type == lib_json_FNode_type_array;");
    Ins(&R, func.body, "${ind}if (!retval) {");
    Ins(&R, func.body, "${ind}    algo_lib::AppendErrtext(\"comment\", \"JSON array expected\");");
    Ins(&R, func.body, "${ind}}");
    if (fixed) {
        Ins(&R, func.body, "${ind}algo::aryptr<$Ftype> $name_ary = $name_Getary($pararg);");
        Ins(&R, func.body, "${ind}int $name_idx = 0;");
    } else {
        Ins(&R, func.body, "${ind}if (retval) {");
        Ins(&R, func.body, "${ind}    $name_RemoveAll($pararg);");
        Ins(&R, func.body, "${ind}}");
    }
    Ins(&R, func.body, "${ind}ind_beg(lib_json::node_c_child_curs, $name_elem, $jnode) if (retval) {");
    if (fixed) {
        Ins(&R, func.body, "${ind}    retval = $name_idx < $name_ary.n_elems;");
    } else if (inlary) {
        Ins(&R, func.body, "${ind}    retval = $name_N($pararg) < $name_Max($pararg);");
    }
    if (inlary) {
        Ins(&R, func.body, "${ind}    if (!retval) {");
        Ins(&R, func.body, "${ind}        algo_lib::AppendErrtext(\"comment\", \"too many array elements\");");
        Ins(&R, func.body, "${ind}    }");
    }
    Ins(&R, func.body, "${ind}    if (retval) {");
    if (fixed) {
        Ins(&R, func.body, "${ind}        $Ftype &$name_val = $name_ary[$name_idx];");
        Ins(&R, func.body, "${ind}        $name_idx++;");
    } else {
        Ins(&R, func.body, "${ind}        $Ftype &$name_val = $name_Alloc($pararg);");
    }
    algo_lib::Replscope R2(R);
    Set(R2, "$ind", Subst(R, "${ind}        "));
    Set(R2, "$dest", Subst(R, "$name_val"));
    Set(R2, "$jnode", Subst(R, "$name_elem"));
    EmitReadJsonValue(R2, func, *field.p_arg);
    Ins(&R, func.body, "${ind}    }");
    Ins(&R, func.body, "${ind}}ind_end;");
    if (fixed) {
        Ins(&R, func.body, "${ind}if (retval && $name_idx < $name_ary.n_elems) {");
        Ins(&R, func.body, "${ind}    retval = false;");
        Ins(&R, func.body, "${ind}    algo_lib::AppendErrtext(\"comment\", \"too few array elements\");");
        Ins(&R, func.body, "${ind}}");
    } else if (inlary && field.c_inlary->min > 0) {
        Set(R, "$min", tempstr() << field.c_inlary->min);
        Ins(&R, func.body, "${ind}while (retval && $name_N($pararg) < $min) { // restore the floor, as the String read does");
        Ins(&R, func.body, "${ind}    $Ftype &$name_val = $name_Alloc($pararg);");
        if (field.p_arg->plaindata) {
            Ins(&R, func.body, "${ind}    $name_val = $Ftype();");
        } else {
            Ins(&R, func.body, "${ind}    (void)$name_val;");
        }
        Ins(&R, func.body, "${ind}}");
    }
}

// -----------------------------------------------------------------------------

// Emit the body of $Name_ReadJsonMaybe for CTYPE under CFMT, the inverse of
// $Name_FmtJson.  The walk visits the fields the print walk visits (amc::JsonWalkQ),
// and a ctype whose cfmt inlines its one field (printfmt:Raw, amc::GetJsonInlfld)
// reads NODE as that field's value.  Otherwise NODE is an object, and each field reads the member named
// after it: an absent or null member leaves the field as it was, and a member the
// ctype does not declare is ignored.  A Val field whose type has a Json read reads
// through it; any other Val field reads the member's text through the field's own
// String read (amc::ReadFieldExpr, the read of $Name_ReadFieldMaybe, which also sets
// a presence bit); a Tary or Inlary reads as EmitReadJsonArray reads it.  A member of
// the wrong JSON type, or a value its read refuses, ends the read with retval false
// and the field's name in the error text; the fields read before it keep their new
// values.  amc.badjsonfld refuses a field with no read: a Val type with neither a Json
// read nor a String read, and, under print:Y, a type that prints a JSON object and has
// no Json read.  Each field's locals take its name and a role suffix in a block of their own.
static void GenReadJson(algo_lib::Replscope &R, amc::FCtype &ctype, amc::FCfmt &cfmt, amc::FFunc &func) {
    amc::FField *inlfld = amc::GetJsonInlfld(ctype, cfmt);
    if (!cfmt.print) {
        amc::CheckJsonRaw(ctype, cfmt, inlfld);
    }
    if (!inlfld) {
        Ins(&R, func.body, "retval = node.type == lib_json_FNode_type_object;");
        Ins(&R, func.body, "if (!retval) {");
        Ins(&R, func.body, "    algo_lib::AppendErrtext(\"comment\", \"JSON object expected\");");
        Ins(&R, func.body, "}");
    }
    ind_beg(amc::ctype_c_field_curs, field, ctype) if (amc::JsonWalkQ(field)) {
        Set(R, "$name", name_Get(field));
        bool inl = &field == inlfld;
        bool val = field.reftype == dmmeta_Reftype_reftype_Val;
        bool ary = field.reftype == dmmeta_Reftype_reftype_Tary || field.reftype == dmmeta_Reftype_reftype_Inlary;
        bool val_json = val && amc::JsonReadQ(*field.p_arg);
        tempstr strread(amc::ReadFieldExpr(field, "row", Subst(R, "$name_text")));
        bool val_str = val && !val_json && amc::HasStringReadQ(*field.p_arg) && strread != "false";
        bool elem_ok = ary && (amc::JsonReadQ(*field.p_arg) || amc::HasStringReadQ(*field.p_arg));
        // a type that prints a JSON object and reads none prints what this read refuses
        bool noinverse = cfmt.print && (val || ary) && JsonObjectPrintQ(*field.p_arg) && !amc::JsonReadQ(*field.p_arg);
        bool skip = field.reftype == dmmeta_Reftype_reftype_Base || field.reftype == dmmeta_Reftype_reftype_Global;
        tempstr reason;// non-empty when the field has no JSON read
        if (noinverse) {
            reason << "field type prints a JSON object (Json cfmt print:Y) but has no Json read";
        } else if (val && !val_json && !val_str) {
            reason << "field type has neither a Json read nor a String read";
        } else if (ary && !elem_ok) {
            reason << "element type has neither a Json read nor a String read";
        } else if (!val && !ary && !skip) {
            reason << "unsupported reftype for JSON read";
        }
        if (!ch_N(reason) && !skip) {
            algo_lib::Replscope R2(R);
            Set(R2, "$ind", "        ");
            Set(R2, "$jnode", inl ? strptr("node") : strptr(Subst(R, "(*$name_node)")));
            Ins(&R, func.body, "{");
            if (inl) {
                Ins(&R, func.body, "    if (retval) {");
            } else {
                Ins(&R, func.body, "    lib_json::FNode *$name_node = lib_json::FindMapValue(&node, \"$name\");");
                Ins(&R, func.body, "    if (retval && $name_node && $name_node->type != lib_json_FNode_type_null) {");
            }
            if (val_str) {
                Set(R2, "$strread", strread);
                Ins(&R2, func.body, "${ind}algo::strptr $name_text;");
                Ins(&R2, func.body, "${ind}retval = lib_json::ScalarTextMaybe($jnode, $name_text);");
                Ins(&R2, func.body, "${ind}retval = retval && $strread;");
            } else {
                if (val_json) {
                    Set(R2, "$dest", amc::FieldvalExpr(&ctype, field, "row"));
                    EmitReadJsonValue(R2, func, *field.p_arg);
                } else {
                    EmitReadJsonArray(R2, func, field);
                }
                if (c_pmaskfld_member_N(field) > 0) {
                    Ins(&R2, func.body, "${ind}if (retval) {");
                    ind_beg(amc::field_c_pmaskfld_member_curs, pmaskfld_member, field) {
                        Set(R2, "$Present", pmaskfld_member.p_pmaskfld->funcname);
                        Set(R2, "$pararg", amc::ParentArgExpr(ctype, "row", false));
                        Ins(&R2, func.body, "${ind}    $name_Set$Present($pararg);");
                    }ind_end;
                    Ins(&R2, func.body, "${ind}}");
                }
            }
            Ins(&R2, func.body, "${ind}if (!retval) {");
            Ins(&R2, func.body, "${ind}    algo_lib::AppendErrtext(\"field\", \"$name\");");
            Ins(&R2, func.body, "${ind}}");
            Ins(&R, func.body, "    }");
            Ins(&R, func.body, "}");
        }
        if (ch_N(reason)) {
            prerr("amc.badjsonfld"
                  <<Keyval("cfmt",cfmt.cfmt)
                  <<Keyval("field",field.field)
                  <<Keyval("reftype",field.reftype)
                  <<Keyval("comment",reason));
            algo_lib::_db.exit_code++;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

void amc::GenRead(amc::FCtype &ctype, amc::FCfmt &cfmt) {
    algo_lib::Replscope R;
    bool good = true;
    Set(R, "$ctype", ctype.ctype);
    Set(R, "$Name", name_Get(ctype));
    Set(R, "$Cpptype", ctype.cpp_type);
    if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_String) {
        amc::FFunc& func = amc::CreateCurFunc(false, "ReadStrptrMaybe");
        Ins(&R, func.proto, "$Name_ReadStrptrMaybe()", false);
        AddProtoArg(func,Subst(R,"$Cpptype &"),"parent");
        AddProtoArg(func,"algo::strptr", "in_str");
        AddRetval(func, "bool", "retval", "true");
        if (amc::RuntimeFrameLenQ(ctype)) {
            Ins(&R, func.comment, "Any varlen fields are returned in algo_lib::_db.varlenbuf if set");
        }
        Ins(&R, func.comment, "Read fields of $Cpptype from an ascii string.");
        if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Extern) {
            func.acrkey << "cfmt:"<<cfmt.cfmt;
            func.extrn = true;
        } else if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Sep) {
            Ctype_ReadStrptrMaybe_Sep(R, ctype, func, cfmt.sep);
        } else if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Raw) {
            Ctype_ReadStrptrMaybe_Raw(R, ctype, func);
        } else if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Tuple || cfmt.printfmt == dmmeta_Printfmt_printfmt_Auto) {
            Ctype_ReadStrptrMaybe_Ssim(R, ctype, func);
        } else if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Bitset) {
            Ctype_ReadStrptrMaybe_Bitset(R, ctype, cfmt, func);
        } else {
            good = false;
        }
    } else if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Tuple) {
        GenRead_Tuple(R,ctype,cfmt);
    } else if (strfmt_Get(cfmt) == dmmeta_Strfmt_strfmt_Json) {
        amc::FFunc& func = amc::CreateCurFunc(false, "ReadJsonMaybe");
        Ins(&R, func.proto, "$Name_ReadJsonMaybe()", false);
        AddProtoArg(func, Subst(R,"$Cpptype &"), "row");
        AddProtoArg(func, "lib_json::FNode &", "node");
        AddRetval(func, "bool", "retval", "true");
        Ins(&R, func.comment, "Read fields of $Cpptype from the JSON node NODE, the inverse of $Name_FmtJson.");
        Ins(&R, func.comment, "An absent or null member leaves its field as it was.");
        Ins(&R, func.comment, "Return false for a member of the wrong JSON type or a value its read refuses.");
        if (cfmt.printfmt == dmmeta_Printfmt_printfmt_Extern) {
            func.acrkey << "cfmt:"<<cfmt.cfmt;
            func.extrn = true;
        } else {
            GenReadJson(R, ctype, cfmt, func);
            MaybeUnused(func, "row");
            MaybeUnused(func, "node");
        }
    }
    if (!good) {
        prerr("amc.badcfmt"
              <<Keyval("cfmt",cfmt.cfmt)
              <<Keyval("strfmt",strfmt_Get(cfmt))
              <<Keyval("printfmt",cfmt.printfmt)
              <<Keyval("comment","no read path for this strfmt and printfmt"));
        algo_lib::_db.exit_code++;
    }
}
