// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
// Copyright (C) 2016-2019 NYSE | Intercontinental Exchange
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
// Target: lib_ctype (lib) -- Helpful library for reading/writing ctypes as text tuples
// Exceptions: yes
// Source: cpp/lib/lib_ctype.cpp
//

#include "include/algo.h"
#include "include/lib_ctype.h"

// -----------------------------------------------------------------------------

// Find ctype from ctype name
// Supports ctype and ssimfile lookups.
lib_ctype::FCtype *lib_ctype::TagToCtype(strptr name) {
    lib_ctype::FSsimfile *ssimfile = lib_ctype::ind_ssimfile_Find(name);
    lib_ctype::FCtype *ctype = ssimfile ? ssimfile->p_ctype : lib_ctype::ind_ctype_Find(name);
    return ctype;
}

// Find ctype from tuple type tag.
// Supports ctype and ssimfile lookups.
lib_ctype::FCtype *lib_ctype::TagToCtype(algo::Tuple &tuple) {
    return lib_ctype::TagToCtype(tuple.head.value);
}

// -----------------------------------------------------------------------------

// Check if specified attribute matches the default value for the field.
bool lib_ctype::EqualDefaultQ(algo::Attr *attr, lib_ctype::FField &field) {
    lib_ctype::FCdflt *cdflt=field.p_arg->c_cdflt;
    return attr != NULL  &&
        (attr->value == field.dflt.value//
         || (!ch_N(field.dflt.value) // no custom field default specified
             && cdflt // cdflt present
             && ch_N(cdflt->ssimdflt)>0 // ssimdflt value specified
             && attr->value == cdflt->ssimdflt));// they are equal
}

// -----------------------------------------------------------------------------

// Print attributes of TUPLE, of ctype CTYPE, to TEXT in normalized field order,
// respecting Base.  With SKIP_DFLT, omit fields that match their default.
// Varlen fields and nested tuples are handled, the latter recursively.
void lib_ctype::PrintTupleAttrs(cstring& text, algo::Tuple &tuple, lib_ctype::FCtype &ctype, bool skip_dflt) {
    ind_beg(lib_ctype::ctype_c_field_curs, field, ctype) {
        if (field.reftype == dmmeta_Reftype_reftype_Base) {// print base fields (recursive)
            lib_ctype::PrintTupleAttrs(text, tuple, *field.p_arg, skip_dflt);
        } else if (field.c_cppfunc || field.c_substr) {
            // skip fldfuncs!
        } else {
            algo::Attr *attr=algo::attr_Find(tuple,name_Get(field),0);// regular attr
            if (attr && !(skip_dflt && EqualDefaultQ(attr,field))) {
                PrintAttrSpace(text, attr->name, attr->value);
            }
            // #AL# handle varlen fields recursively!
            int i=0;
            // varlen etc.
            while ((attr = algo::attr_Find(tuple,(tempstr()<<name_Get(field)<<"."<<i)))!=NULL) {
                PrintAttrSpace(text, attr->name, attr->value);
                i++;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the tuple STR in normal form for the ctype its tag names, as a table's
// ssimfile or as a ctype; empty when STR is no tuple or its tag names no ctype.
// The normal form keeps the tag, prints the attributes that are fields of the
// ctype in field order, and drops the rest; Tuple-format fields recurse.  With
// SKIP_DFLT, fields equal to their default are dropped too.
tempstr lib_ctype::NormalizeSsimTuple(strptr str, bool skip_dflt) {
    Tuple tuple;
    tempstr out;
    if (Tuple_ReadStrptrMaybe(tuple,str)) {
        lib_ctype::FCtype *ctype = lib_ctype::TagToCtype(tuple);
        if (ctype) {
            out << tuple.head.value;
            ind_beg(lib_ctype::ctype_c_field_curs, field, *ctype) {
                if (lib_ctype::TupleFieldQ(field)) {
                    if (algo::Attr *attr=algo::attr_Find(tuple,name_Get(field),0)) {
                        attr->value = NormalizeSsimTuple(attr->value, skip_dflt);
                    }
                }
            }ind_end;
            PrintTupleAttrs(out, tuple, *ctype, skip_dflt);
        }
    }
    return out;
}

// -----------------------------------------------------------------------------

// Retrieve base type for the given ctype
lib_ctype::FCtype *lib_ctype::Basetype(lib_ctype::FCtype &ctype) {
    //TODO: this doesn't support 2 level basetype
    lib_ctype::FCtype *retval = &ctype;
    ind_beg(lib_ctype::ctype_c_field_curs,field,ctype) {
        if (field.reftype == dmmeta_Reftype_reftype_Base) {
            retval = field.p_arg;
        }
    }ind_end;
    return retval;
}

// -----------------------------------------------------------------------------

// Find field NAME in CTYPE, scanning base fields.  A dot-suffix is skipped first:
// attr "abc.4" is looked up as "abc" (used for Varlen fields).
lib_ctype::FField *lib_ctype::FindField(lib_ctype::FCtype &ctype, strptr name) {
    name = Pathcomp(name, ".LL");// quote_side.1 -> quote_side
    lib_ctype::FCtype *parent = &ctype;
    lib_ctype::FField *field = NULL;
    while (parent) {
        field = lib_ctype::ind_field_Find(dmmeta::Field_Concat_ctype_name(parent->ctype, name));
        if (field) {
            break;
        }
        lib_ctype::FCtype *base = Basetype(*parent);
        parent = base==parent ? NULL : base;
    }
    return field;
}

// -----------------------------------------------------------------------------

// Check if field is printed as tuple -- i.e. requires recursive parsing
bool lib_ctype::TupleFieldQ(lib_ctype::FField &field) {
    if (bool_Update(field.istuple_computed,true)) {
        field.istuple = field.c_ftuple != NULL
            || (field.p_arg->printfmt == dmmeta_Printfmt_printfmt_Tuple
                && (field.reftype == dmmeta_Reftype_reftype_Val
                    || field.reftype == dmmeta_Reftype_reftype_Opt
                    || field.reftype == dmmeta_Reftype_reftype_Varlen));
    }
    return field.istuple;
}

// -----------------------------------------------------------------------------

// True if the attribute is a tuple.  Like TupleFieldQ, but false for empty Opt fields.
bool lib_ctype::TupleAttrQ(lib_ctype::FField &field, strptr val) {
    return
        TupleFieldQ(field)
        && !(field.reftype == dmmeta_Reftype_reftype_Opt && !val.n_elems);
}

// -----------------------------------------------------------------------------

static void PrepPrintfmt() {
    ind_beg(lib_ctype::_db_ctype_curs, ctype, lib_ctype::_db) {
        tempstr key(dmmeta::Cfmt_Concat_ctype_strfmt(ctype.ctype, dmmeta_Strfmt_strfmt_String));
        lib_ctype::FCfmt *cfmt = lib_ctype::ind_cfmt_Find(key);
        ctype.printfmt = cfmt ? cfmt->printfmt : algo::Smallstr50(dmmeta_Printfmt_printfmt_Raw);
    }ind_end;
}

// -----------------------------------------------------------------------------

static void PrepFconst() {
    ind_beg(lib_ctype::_db_fconst_curs, fconst, lib_ctype::_db) {
        fconst.key = tempstr() << field_Get(fconst) << "/" << fconst.value;
        if (!lib_ctype::ind_fconst_key_Find(fconst.key)) {
            ind_fconst_key_InsertMaybe(fconst);
            lib_ctype::FField* field = lib_ctype::ind_field_Find(field_Get(fconst));
            if (field) {
                field->has_fconst=true;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Rewrite each Pkey field by replacing Pkey with Val and arg,p_arg with the new
// type, recursively when the target is also a Pkey.  The field's default becomes
// the target type's default.
static void RewritePkey() {
    ind_beg(lib_ctype::_db_field_curs,field,lib_ctype::_db) {
        if (field.reftype == dmmeta_Reftype_reftype_Pkey) {
            lib_ctype::FField *parentfield = &field;
            lib_ctype::FCtype *arg = parentfield->p_arg;
            while (parentfield->reftype == dmmeta_Reftype_reftype_Pkey && c_field_N(*arg) > 0) {
                parentfield = c_field_Find(*arg, 0);
                arg = parentfield->p_arg;
            }
            field.p_arg   = arg;
            field.arg     = arg->ctype;
            field.reftype = dmmeta_Reftype_reftype_Val;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Prepare main schema
void lib_ctype::Init() {
    RewritePkey();
    PrepFconst();
    PrepPrintfmt();
    lib_ctype::_db.c_bool = ind_ctype_Find("bool");
}

// -----------------------------------------------------------------------------

// Find fconst from field and ssim attr value.
lib_ctype::FFconst *lib_ctype::FindFconst(lib_ctype::FField *field, cstring& attr_value) {
    lib_ctype::FField *fconst_field = field;
    lib_ctype::FFconst* fconst = NULL;
    while (fconst_field) {
        bool ok = fconst_field->reftype==dmmeta_Reftype_reftype_Val;
        ok &= !fconst_field->has_fconst;
        ok &= c_field_N(*fconst_field->p_arg) == 1;
        if (!ok) {
            break;
        }
        fconst_field = lib_ctype::c_field_Find(*fconst_field->p_arg,0);
    }
    if (fconst_field != NULL && fconst_field->has_fconst) {
        tempstr fconstkey;
        fconstkey << fconst_field->field <<"/"<< attr_value;
        fconst = lib_ctype::ind_fconst_Find(fconstkey);
        if ((fconst == NULL) && (fconst_field->arg == "char")) {
            // add single quote
            fconstkey = tempstr() << fconst_field->field << "/'" << attr_value<<"'"; // ignore:hand_quote
            fconst = lib_ctype::ind_fconst_key_Find(fconstkey);
        }
    }
    return fconst;
}



// Record the comparison of EXPECT and RESULT, given in EQUAL.  A mismatch
// increments match distance and saves the unmatched result.
static bool Match_Value(lib_ctype::Match &match, Attr &expect, Attr *result, bool equal) {
    match.distance += !equal;
    match.nattr ++;
    if (!equal && match.save_unmatched) {
        attr_Add(match.err, "EXPECTED_ATTR", tempstr() << expect);
        attr_Add(match.err, "FOUND_ATTR", tempstr() << (result ? *result : Attr()));
        match.n_unmatched ++;
    }
    return equal;
}


// -----------------------------------------------------------------------------

// Match separator-formatted strings.  The value NA in the expected string skips
// a value in the output.
static void Match_Sep(lib_ctype::Match& match, lib_ctype::FCfmt* sep, Attr &attr_expect, Attr &attr_result) {
    strptr sepstr = sep->sep;
    strptr expstr = attr_expect.value;
    strptr outstr = attr_result.value;
    frep_(i, sepstr.n_elems) {
        strptr val1, val2;
        NextSep(expstr, sepstr.elems[i], val1);
        NextSep(outstr, sepstr.elems[i], val2);
        Match_Value(match, attr_expect, &attr_result, val1 == "NA" || val1 == val2);
    }
    Match_Value(match, attr_expect, &attr_result, expstr == "NA" || expstr == outstr);
}

// -----------------------------------------------------------------------------

// Compare expected attribute ATTR1 with actual attribute ATTR2, both values of
// type FIELD, and adjust MATCH.
static void Match_Attr_Printfmt(lib_ctype::Match &match, lib_ctype::FField *field, Attr &attr1, Attr &attr2) {
    if (lib_ctype::TupleFieldQ(*field)) {
        algo::Tuple tuple1, tuple2;
        (void)Tuple_ReadStrptrMaybe(tuple1, attr1.value);
        (void)Tuple_ReadStrptrMaybe(tuple2, attr2.value);
        lib_ctype::Match_Tuple(match, tuple1, tuple2);
    } else if (field->p_arg == lib_ctype::_db.c_bool) { // compare boolean -- TODO GET RID OF ME
        bool b1      = false;
        bool b2      = false;
        bool parseok = bool_ReadStrptrMaybe(b1, attr1.value) && bool_ReadStrptrMaybe(b2, attr2.value);
        Match_Value(match, attr1, &attr2, parseok && b1==b2);
    } else if (field->p_arg->printfmt == dmmeta_Printfmt_printfmt_Sep) {
        Match_Sep(match, *field->p_arg->c_cfmt_elems, attr1, attr2);
    } else {
        // default to simple string comparison
        Match_Value(match, attr1, &attr2, attr1.value == attr2.value);
    }
}

// -----------------------------------------------------------------------------

// Check if EXPECT is a proper subset of RESULT.  Each mismatched attribute adds
// to match.distance; the search exits early past match.maxdist.
static void Match_Tuple(lib_ctype::Match &match, Tuple &expect, Tuple &result, lib_ctype::FCtype &ctype) {
    ind_beg(algo::Tuple_attrs_curs, expected_attr, expect) {
        lib_ctype::FField *field = FindField(ctype, expected_attr.name);
        Attr *attr2 = attr_Find(result, expected_attr.name, 0);
        if (field) {
            if (!attr2) {
                Match_Value(match, expected_attr, attr2, false);
            } else {
                Match_Attr_Printfmt(match, field, expected_attr, *attr2);
            }
        } else {
            // attribute outside the schema: match verbatim
            Match_Value(match, expected_attr, attr2, attr2 && expected_attr.value == attr2->value);
        }
        if (match.distance >= match.maxdist) {
            break;
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Match Tuple EXPECT against RESULT; EXPECT must be a subset of RESULT.  The
// match distance and other results go to MATCH; the search exits early past
// match.maxdist.
void lib_ctype::Match_Tuple(lib_ctype::Match &match, Tuple &expect, Tuple &result) {
    if (expect.head == result.head) {
        match.nattr++; // head counts for 1 matched attribute
        if (lib_ctype::FCtype *ctype = lib_ctype::ind_ctype_Find(expect.head.value)) {
            ::Match_Tuple(match, expect, result, *ctype);
        }
    } else {
        match.distance += 1000;// high penalty
        match.nattr++;
    }
}


// -----------------------------------------------------------------------------

// Remove from the tuple in STR the fields listed in dmmeta.unstablefld, print it
// back and return it.
tempstr lib_ctype::StabilizeSsimTuple(strptr str) {
    Tuple tuple;
    tempstr out;
    if (Tuple_ReadStrptrMaybe(tuple,str)) {
        lib_ctype::FCtype *ctype = lib_ctype::TagToCtype(tuple);
        if (ctype) {
            out << tuple.head.value;
            ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
                lib_ctype::FField *field = ind_field_Find(dmmeta::Field_Concat_ctype_name(ctype->ctype,attr.name));
                cstring value = field && field->c_unstablefld ? tempstr("***")
                    : field && TupleFieldQ(*field) ?  StabilizeSsimTuple(attr.value)
                    : attr.value;
                PrintAttrSpace(out, attr.name, value);
            }ind_end;
        }
    }
    if (!ch_N(out)) {
        out = str;
    }
    return out;
}

// -----------------------------------------------------------------------------

// Same as tuple version of FillReplscope, but also parses the tuple from STR
void lib_ctype::FillReplscope(algo_lib::Replscope &R, strptr str) {
    Tuple tuple;
    if (Tuple_ReadStrptrMaybe(tuple,str)) {
        FillReplscope(R,tuple);
    }
}

// Fill Replscope R with the attribute values of TUPLE, substrings included, for
// $-substitution.  For dev.targdep targdep:a.b comment:"blah" it holds
// $targdep, $target, $parent and $comment.
void lib_ctype::FillReplscope(algo_lib::Replscope &R, algo::Tuple &tuple) {
    lib_ctype::FCtype *ctype = lib_ctype::TagToCtype(tuple);
    ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
        Set(R,tempstr()<<"$"<<attr.name,attr.value);
        lib_ctype::FField *srcfield = ctype
            ? ind_field_Find(dmmeta::Field_Concat_ctype_name(ctype->ctype,attr.name))
            : NULL;
        if (srcfield) {
            ind_beg(field_c_substr_srcfield_curs,substr,*srcfield) {
                Set(R,tempstr()<<"$"<<name_Get(*substr.p_field),Pathcomp(attr.value,strptr(substr.expr.value)));
            }ind_end;
        }
    }ind_end;
}
