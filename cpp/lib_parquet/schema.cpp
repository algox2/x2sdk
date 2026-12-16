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
// Target: lib_parquet (lib) -- Writes Avro bodies to a Parquet file. Reads a Parquet file as JSON rows
// Exceptions: yes
// Source: cpp/lib_parquet/schema.cpp
//
// The schema.
// - AddNode maps the types of an Avro schema to Parquet nodes.  A row of
//   serdedb.pqavgroup gives the role of a group; a row of serdedb.pqavtype gives the
//   types of a leaf.
// - A logical type is data: serdedb.pqlogical.member names its field of the Thrift
//   union parquet.LogicalType, which acr -check proves a field, and amc's pmask_FindBit
//   turns into a presence bit (MemberBit, SetLogicalType).  A type with parameters has
//   a row of serdedb.pqlparam (pqlparam_<pqlogical>_set).  The reader matches a leaf to a row by the member, the
//   row's time unit and its width (MatchLeafQ).
// - OpenSchema makes the nodes of a footer from its elements (BuildNode), so a legacy
//   form of a list or map (the backward-compatibility rules of the specification)
//   decodes by its own levels.  The same walk writes the text of the Avro schema of the
//   rows, for a file whose footer holds none.  A leaf reads by its logical type
//   (serdedb.pqavtype), else by its physical type and converted type (serdedb.pqconv):
//   an old writer's converted type, an INTEGER, a DECIMAL on an integer or a BYTE_ARRAY,
//   and INT96, a local timestamp in ns.  A footer's own parquet.avro.schema must be what
//   the nodes read as (TypeQ).
// - Both directions count depth alike: the root record is depth 0, and a record's
//   field, an array's item and a map's value are one deeper than their parent.  A union
//   of null and one type is that type, at the same depth.  The text BuildNode makes
//   then passes lib_avro's ParseType, whose own bound also counts a union's branch and a
//   type object as a level, so a footer schema near MAX_DEPTH can fail there.

#include "include/algo.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"
#include "include/lib_parquet.h"
#include <cmath>

// Most bytes of the column paths of one schema: each leaf's path holds the name of every
// node above it, and the footer of each row group holds every path.
static const i64 kMaxPathBytes = i64(4) << 20;

// Most nodes of one schema.  A schema that names one record twice on each level
// expands to 2^depth nodes.
static const i32 kMaxNodes = 100000;

// Widest fixed, in bytes.
static const i64 kMaxFixed = i64(1) << 20;

// Return the repetition of NODE.  The root has none, which reads as required.
i32 lib_parquet::Rep(lib_parquet::Node &node) {
    return node.elem.repetition_type.value;
}

// Return the logical type of NODE, marked present, for the caller to set its one member.
static parquet::LogicalType &SetLogical(lib_parquet::Node &node) {
    parquet::logical_type_SetPresent(node.elem);
    return node.elem.logical_type;
}

// Whether ELEM holds a logical type.
static bool LogicalQ(parquet::SchemaElement &elem) {
    return parquet::logical_type_PresentQ(elem);
}

// Return the row of physical type PTYPE, or NULL for a value serdedb.pqtype lacks.
static lib_parquet::FPqtype *PtypeRow(parquet::Type &ptype) {
    const char *name = parquet::value_ToCstr(ptype);
    return name ? lib_parquet::ind_pqtype_Find(name) : NULL;
}

// Return the repeated group that is the one child of a group of role ROLE, a value of
// lib_parquet.Node.role, or NULL when the role leaves its children free (serdedb.pqrepgroup).
lib_parquet::FPqrepgroup *lib_parquet::Repgroup(u8 role) {
    return lib_parquet::ind_pqrole_id_FindX(role).c_repgroup;
}

// Return the path of COL from below the root down to its leaf, the names joined by
// dots, as a reader of a file names the column (a.list.element), and as Writeopt.bloom,
// Writeopt.key and Keyctx name it.
tempstr lib_parquet::ColPath(lib_parquet::Col &col) {
    tempstr out;
    ind_beg(algo::StringAry_ary_curs,comp,col.path) {
        out << (ch_N(out) ? "." : "") << comp;
    }ind_end;
    return out;
}

// Return the presence bit in the Thrift union of PARENT of FIELD, a dmmeta.Field key
// that a row names (serdedb.timeunit.member, serdedb.pqlogical.member).  acr -check
// proves FIELD a field; a field of another ctype than PARENT's is a defect of the row.
template<class T> static u32 MemberBit(T &parent, algo::strptr field) {
    i32 bit = parquet::pmask_FindBit(parent, algo::Pathcomp(field, ".RR"));
    vrfy(bit >= 0, tempstr() << "lib_parquet.bad_member" << Keyval("member", field)
         << Keyval("comment", "the field is no member of the union this row names"));
    return u32(bit);
}

// Annotate the node of CTX as a TIME, or a TIMESTAMP when STAMP is set, in the unit
// and the time zone of its row of serdedb.pqavtype.  A row with no unit refuses.
static void SetTime(lib_parquet::Setctx &ctx, bool stamp) {
    lib_parquet::FPqavtype &leaf = *ctx.p_leaf;
    lib_parquet::FTimeunit *unit = ch_N(leaf.unit) > 0 ? lib_parquet::ind_timeunit_Find(leaf.unit) : NULL;
    ctx.ok = unit && ch_N(unit->member) > 0;
    // a converted type of a timestamp means UTC, so a local timestamp has none
    algo::strptr conv = !unit ? algo::strptr() : !stamp ? algo::strptr(unit->timeconv) : leaf.utc ? algo::strptr(unit->stampconv) : algo::strptr();
    if (ctx.ok) {
        parquet::TimeType time;
        time.is_adjusted_to_utc = leaf.utc;
        parquet::pmask_qSetBit(time.unit, MemberBit(time.unit, unit->member));
        if (stamp) {
            parquet::timestamp_Set(SetLogical(*ctx.p_node), time);
        } else {
            parquet::time_Set(SetLogical(*ctx.p_node), time);
        }
    }
    if (ctx.ok && ch_N(conv) > 0) {
        vrfy(parquet::value_SetStrptrMaybe(ctx.p_node->elem.converted_type, conv), tempstr() << "lib_parquet.bad_conv  timeunit:" << unit->timeunit);
        parquet::converted_type_SetPresent(ctx.p_node->elem);
    }
}

// Return the row of serdedb.timeunit whose member Parquet time unit UNIT holds, or an
// empty name for a unit this reader does not know.
static algo::strptr UnitName(parquet::TimeUnit &unit) {
    algo::strptr ret;
    ind_beg(lib_parquet::_db_timeunit_curs, row, lib_parquet::_db) {
        if (ch_N(row.member) > 0 && ret.n_elems == 0 && parquet::pmask_qGetBit(unit, MemberBit(unit, row.member))) {
            ret = row.timeunit;
        }
    }ind_end;
    return ret;
}

// Return whether TIME, the TIME or TIMESTAMP of a footer element, has the unit and the
// time zone of row LEAF.
static bool SameTimeQ(parquet::TimeType &time, lib_parquet::FPqavtype &leaf) {
    return UnitName(time.unit) == algo::strptr(leaf.unit) && time.is_adjusted_to_utc == leaf.utc;
}

// Return the bytes of the big-endian two's complement that holds every unscaled value
// of PRECISION decimal digits, as Parquet sizes a decimal's FIXED_LEN_BYTE_ARRAY.
static i32 DecimalLen(i32 precision) {
    i32 ret = 1;
    while (ret < 16 && i32(std::floor((8 * ret - 1) * std::log10(2.0))) < precision) {
        ret++;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// TIME: the unit and the time zone of the row.
void lib_parquet::pqlparam_TIME_set(lib_parquet::Setctx &ctx) {
    SetTime(ctx, false);
}

// TIMESTAMP: the unit and the time zone of the row.
void lib_parquet::pqlparam_TIMESTAMP_set(lib_parquet::Setctx &ctx) {
    SetTime(ctx, true);
}

// DECIMAL: the scale and precision of the Avro type, in the logical type and in the
// element, where older readers look.  A decimal Avro calls invalid
// (lib_avro::DecimalValidQ) refuses, and its type takes the plain row of its kind.
void lib_parquet::pqlparam_DECIMAL_set(lib_parquet::Setctx &ctx) {
    lib_avro::FType &type = *ctx.p_type;
    ctx.ok = lib_avro::DecimalValidQ(type);
    if (ctx.ok) {
        parquet::DecimalType decimal;
        decimal.scale = type.scale;
        decimal.precision = type.precision;
        parquet::scale_Set(ctx.p_node->elem, type.scale);
        parquet::precision_Set(ctx.p_node->elem, type.precision);
        parquet::decimal_Set(SetLogical(*ctx.p_node), decimal);
    }
}

// Annotate the node of CTX with logical type ROW: the parameters its row of
// serdedb.pqlparam fills (pqlparam_<pqlogical>_set), then the member
// serdedb.pqlogical.member names.  The row none annotates nothing.  A type the
// parameters refuse clears Setctx.ok and leaves the member unset.
static void SetLogicalType(lib_parquet::FPqlogical &row, lib_parquet::Setctx &ctx) {
    if (row.c_pqlparam) {
        lib_parquet::set_Call(*row.c_pqlparam, ctx);
    }
    if (ctx.ok && ch_N(row.member) > 0) {
        parquet::LogicalType &lt = SetLogical(*ctx.p_node);
        parquet::pmask_qSetBit(lt, MemberBit(lt, row.member));
    }
}

// Whether footer element ELEM has the form of row LEAF of serdedb.pqavtype: the member
// of the row's logical type (no logical type for the row none), the unit and the time
// zone of a time, and the width of a row that has one (serdedb.pqavtype.size).
static bool MatchLeafQ(lib_parquet::FPqavtype &leaf, parquet::SchemaElement &elem) {
    lib_parquet::FPqlogical &row = *leaf.p_pqlogical;
    parquet::LogicalType &lt = elem.logical_type;
    bool ret = ch_N(row.member) == 0 ? !LogicalQ(elem) : LogicalQ(elem) && parquet::pmask_qGetBit(lt, MemberBit(lt, row.member));
    parquet::TimeType *time = parquet::time_PresentQ(lt) ? &lt.time : parquet::timestamp_PresentQ(lt) ? &lt.timestamp : NULL;
    if (ret && ch_N(leaf.unit) > 0) {
        ret = time && SameTimeQ(*time, leaf);
    }
    return ret && (leaf.size == 0 || elem.type_length == leaf.size);
}

// Whether ELEM is a GEOMETRY or a GEOGRAPHY in a CRS other than OGC:CRS84, or a
// GEOGRAPHY on edges other than spherical: the Avro type has no place for either.
static bool GeoOtherQ(parquet::SchemaElement &elem) {
    parquet::LogicalType &lt = elem.logical_type;
    bool geom = LogicalQ(elem) && parquet::geometry_PresentQ(lt);
    bool geog = LogicalQ(elem) && parquet::geography_PresentQ(lt);
    bool crs = (geom && parquet::crs_PresentQ(lt.geometry) && algo::strptr(lt.geometry.crs) != "OGC:CRS84")
        || (geog && parquet::crs_PresentQ(lt.geography) && algo::strptr(lt.geography.crs) != "OGC:CRS84");
    bool edges = geog && parquet::algorithm_PresentQ(lt.geography) && lt.geography.algorithm.value != parquet_EdgeInterpolationAlgorithm_value_SPHERICAL;
    return crs || edges;
}

// -----------------------------------------------------------------------------

// Give leaf NODE, for a value of Avro type TYPE (NULL for a map key), the form of row
// LEAF: its physical type, converted type and logical type, and Node.p_leaf, which gives
// the sort order of its statistics.  Return false, with NODE as it was, when the row's
// logical type refuses TYPE, or TYPE is a fixed of another width than the row's.  A row
// of a width (serdedb.pqavtype.size) gives the column that width; a fixed keeps its
// size, a decimal one too, as parquet-avro writes it, so the column reads back as the
// Avro schema the footer holds (TypeQ); a bytes decimal takes the fewest bytes its
// precision needs (DecimalLen).
static bool ApplyLeaf(lib_parquet::Node &node, lib_parquet::FPqavtype &leaf, lib_avro::FType *type) {
    lib_parquet::Setctx ctx;
    ctx.p_node = &node;
    ctx.p_leaf = &leaf;
    ctx.p_type = type;
    ctx.ok = leaf.size == 0 || !type || !lib_avro::KindQ(*type, lib_avro_Kind_fixed) || i32(type->size) == leaf.size;
    if (ctx.ok) {
        SetLogicalType(*leaf.p_pqlogical, ctx);
    }
    if (ctx.ok) {
        node.p_leaf = &leaf;
        vrfy(parquet::value_SetStrptrMaybe(node.elem.type, leaf.pqtype), tempstr() << "lib_parquet.bad_ptype  pqavtype:" << leaf.pqavtype);
        parquet::type_SetPresent(node.elem);
        if (leaf.p_pqtype->fixedlen) {
            bool fixed = type && lib_avro::KindQ(*type, lib_avro_Kind_fixed);
            parquet::type_length_Set(node.elem, leaf.size > 0 ? leaf.size : fixed ? i32(type->size) : DecimalLen(type->precision));
        }
        if (ch_N(leaf.conv) > 0) {
            vrfy(parquet::value_SetStrptrMaybe(node.elem.converted_type, leaf.conv), tempstr() << "lib_parquet.bad_conv  pqavtype:" << leaf.pqavtype);
            parquet::converted_type_SetPresent(node.elem);
        }
    }
    return ctx.ok;
}

// Give group NODE the role ROLE and the converted and logical types of its row.
static void SetGroup(lib_parquet::Node &node, lib_parquet::FPqrole &role) {
    lib_parquet::Setctx ctx;
    ctx.p_node = &node;
    ctx.ok = true;
    node.role = role.id;
    SetLogicalType(*role.p_plogical, ctx);
    if (ch_N(role.conv) > 0) {
        vrfy(parquet::value_SetStrptrMaybe(node.elem.converted_type, role.conv), tempstr() << "lib_parquet.bad_conv  role:" << role.pqrole);
        parquet::converted_type_SetPresent(node.elem);
    }
}

// Give NODE, a leaf for Avro type TYPE, the form serdedb.pqavtype gives it: the row of
// TYPE's kind and logicalType, else the row of the plain kind; return whether a row
// applies.  An Avro logical type with no row, or one its row refuses (an invalid
// decimal), leaves the plain type, as Avro says a reader does with a logical type it
// does not know or that is invalid.  A kind with no plain row maps to no Parquet column.
static bool SetLeafMaybe(lib_parquet::Node &node, lib_avro::FType &type) {
    algo::strptr kind(type.p_kind->avkind);
    lib_parquet::FPqavtype *plain = lib_parquet::ind_pqavtype_Find(serdedb::Pqavtype_Concat_avkind_avrological(kind, ""));
    lib_parquet::FPqavtype *logical = type.p_logical
        ? lib_parquet::ind_pqavtype_Find(serdedb::Pqavtype_Concat_avkind_avrological(kind, type.p_logical->avlogical)) : NULL;
    bool ret = logical && ApplyLeaf(node, *logical, &type);
    if (!ret && plain) {
        ret = ApplyLeaf(node, *plain, &type);
    }
    return ret;
}

// Whether the leaf type of row LEAF is a decimal, whose column holds the unscaled value.
static bool DecimalQ(lib_parquet::FPqavtype &leaf) {
    return algo::strptr(leaf.pqlogical) == "DECIMAL";
}

// Return the decimal precision of leaf ELEM: its logical type's, else the legacy field.
static i32 ElemPrecision(parquet::SchemaElement &elem) {
    return parquet::decimal_PresentQ(elem.logical_type) ? elem.logical_type.decimal.precision : elem.precision;
}

// Return the decimal scale of leaf ELEM: its logical type's, else the legacy field.
static i32 ElemScale(parquet::SchemaElement &elem) {
    return parquet::decimal_PresentQ(elem.logical_type) ? elem.logical_type.decimal.scale : elem.scale;
}

// Return the decimal precision of leaf ELEM that reads by row CONV of serdedb.pqconv, or
// by none when CONV is NULL: the row's, when it gives one (a UINT_64), else the
// element's (ElemPrecision).
static i32 ConvPrecision(lib_parquet::FPqconv *conv, parquet::SchemaElement &elem) {
    return conv && conv->precision > 0 ? conv->precision : ElemPrecision(elem);
}

// Return the path of node NI of FILE: the names from below the root down to the node,
// joined by dots, as ColPath names a column.
static tempstr NodePath(lib_parquet::FFile &file, i32 ni) {
    tempstr ret;
    if (ni > 0) {
        lib_parquet::Node &node = node_qFind(file, ni);
        ret << NodePath(file, node.parent);
        ret << (ch_N(ret) ? "." : "") << node.elem.name;
    }
    return ret;
}

// Return the path of an element named NAME under node PNODE of FILE (NodePath).
static tempstr ElemPath(lib_parquet::FFile &file, i32 pnode, algo::strptr name) {
    tempstr ret(NodePath(file, pnode));
    ret << (ch_N(ret) ? "." : "") << name;
    return ret;
}

// Add the leaf column of node NI.  Its path is the names from below the root down to
// the leaf.  A path that takes the schema's paths past kMaxPathBytes refuses into ERR,
// and the column gets no path.
static void AddCol(lib_parquet::FFile &file, i32 ni, algo::cstring &err) {
    node_qFind(file, ni).col = i32(col_N(file));
    lib_parquet::Node &node = node_qFind(file, ni);
    lib_parquet::Col &col = col_Alloc(file);
    col.node = ni;
    col.p_ptype = PtypeRow(node.elem.type);
    col.p_order = &lib_parquet::ind_pqorder_FindX(node.p_leaf->pqorder);
    col.maxdef = node.def;
    col.maxrep = node.maxrep;
    (void)rephist_AllocNVal(col, col.maxrep + 1, 0);
    (void)defhist_AllocNVal(col, col.maxdef + 1, 0);
    col.half = algo::strptr(node.p_leaf->pqlogical) == "FLOAT16";
    col.unsig = node.p_conv && node.p_conv->unsig;
    if (DecimalQ(*node.p_leaf)) {
        col.declen = node.elem.type_length;
        col.decmax = 1;
        for (i32 k = 0; k < ConvPrecision(node.p_conv, node.elem); k++) {
            col.decmax *= 10;
        }
    }
    for (i32 i = ni; i > 0; i = node_qFind(file, i).parent) {
        file.pathbyte += ch_N(node_qFind(file, i).elem.name);
    }
    if (file.pathbyte > kMaxPathBytes) {
        algo::SetIfEmpty(err, tempstr() << "the schema's column paths pass " << kMaxPathBytes << " bytes");
    }
    for (i32 i = ni; i > 0 && file.pathbyte <= kMaxPathBytes; i = node_qFind(file, i).parent) {
        ary_Alloc(col.path) = node_qFind(file, i).elem.name;
    }
    // the walk went up; a path reads down
    for (i32 i = 0, j = i32(ary_N(col.path)) - 1; i < j; i++, j--) {
        algo::cstring tmp(ary_qFind(col.path, i));
        ary_qFind(col.path, i) = ary_qFind(col.path, j);
        ary_qFind(col.path, j) = tmp;
    }
}

// Set the extent of node NI once its subtree is added: the index past it and its
// columns.
static void CloseNode(lib_parquet::FFile &file, i32 ni) {
    lib_parquet::Node &node = node_qFind(file, ni);
    node.end = i32(node_N(file));
    node.nleaf = i32(col_N(file)) - node.firstleaf;
}

// Append to FILE a node named NAME under PARENT, of repetition REP, with its levels set
// from the parent's; return its index.  The root, with no parent, has no repetition.
// Its role is the caller's.
static i32 NewNode(lib_parquet::FFile &file, i32 parent, algo::strptr name, parquet_FieldRepetitionType_value_Enum rep) {
    i32 ni = i32(node_N(file));
    u8 updef = parent >= 0 ? node_qFind(file, parent).def : 0;
    u8 uprep = parent >= 0 ? node_qFind(file, parent).maxrep : 0;
    lib_parquet::Node &node = node_Alloc(file);
    node.elem.name = name;
    if (parent >= 0) {
        node.elem.repetition_type.value = rep;
        parquet::repetition_type_SetPresent(node.elem);
    }
    node.parent = parent;
    node.col = -1;
    node.firstleaf = i32(col_N(file));
    node.def = u8(updef + (rep != parquet_FieldRepetitionType_value_REQUIRED ? 1 : 0));
    node.maxrep = u8(uprep + (rep == parquet_FieldRepetitionType_value_REPEATED ? 1 : 0));
    return ni;
}

// Return the one branch of Avro union TYPE besides null, setting OPTIONAL when TYPE
// has a null branch, or NULL with the reason in ERR when it has a number of others
// besides one.
static lib_avro::FType *SplitUnion(lib_avro::FType &type, algo::strptr name, bool &optional, algo::cstring &err) {
    lib_avro::FType *ret = NULL;
    int nvalue = 0;
    ind_beg(lib_avro::type_c_branch_curs, branch, type) {
        if (lib_avro::KindQ(branch, lib_avro_Kind_null)) {
            optional = true;
        } else {
            ret = &branch;
            nvalue++;
        }
    }ind_end;
    if (nvalue != 1) {
        algo::SetIfEmpty(err, tempstr() << "field " << name << " is a union of " << nvalue << " types besides null; a Parquet column holds one");
        ret = NULL;
    }
    return ret;
}

// Make node NI a group of ROLE, and add its one child, the repeated group REPGROUP,
// with the key leaf, a string, when REPGROUP has a key.  Return the repeated group's
// index; the caller adds the item below it.
static i32 AddGroup(lib_parquet::FFile &file, i32 ni, lib_parquet::FPqrole &role, lib_parquet::FPqrepgroup &repgroup, algo::cstring &err) {
    bool keyed = ch_N(repgroup.key) > 0;
    SetGroup(node_qFind(file, ni), role);
    parquet::num_children_Set(node_qFind(file, ni).elem, 1);
    i32 ri = NewNode(file, ni, repgroup.name, parquet_FieldRepetitionType_value_REPEATED);
    node_qFind(file, ri).role = repgroup.p_child->id;
    parquet::num_children_Set(node_qFind(file, ri).elem, keyed ? 2 : 1);
    if (keyed) {
        i32 key = NewNode(file, ri, repgroup.key, parquet_FieldRepetitionType_value_REQUIRED);
        lib_parquet::Node &keynode = node_qFind(file, key);
        keynode.role = lib_parquet_Node_role_leaf;
        lib_parquet::FPqavtype &string = lib_parquet::ind_pqavtype_FindX(serdedb::Pqavtype_Concat_avkind_avrological(lib_avro::value_ToCstr(lib_avro::Kind(lib_avro_Kind_string)), ""));
        vrfy(ApplyLeaf(keynode, string, NULL), "lib_parquet.key_refused");
        AddCol(file, key, err);
        CloseNode(file, key);
    }
    return ri;
}

// Add to FILE the node NAME under PARENT for a value of Avro type TYPE, and every node
// below it, DEPTH types deep; return its index.  A union of null and one type makes
// the node optional.  A record is a group of its fields.  An array is a LIST group over
// a repeated group over the item.  A map is a MAP group over the repeated key_value
// group, over the key, a string, and the value.  A leaf takes its row of
// serdedb.pqavtype (SetLeafMaybe).
i32 lib_parquet::AddNode(lib_parquet::FFile &file, i32 parent, algo::strptr name, lib_avro::FType *type, int depth, algo::cstring &err) {
    bool optional = false;
    if (depth > lib_parquet::MAX_DEPTH) {
        algo::SetIfEmpty(err, tempstr() << "the schema nests deeper than " << lib_parquet::MAX_DEPTH << " types, or is recursive");
        type = NULL;
    } else if (node_N(file) >= kMaxNodes) {
        algo::SetIfEmpty(err, tempstr() << "the schema expands to more than " << kMaxNodes << " Parquet nodes");
        type = NULL;
    } else if (type && lib_avro::KindQ(*type, lib_avro_Kind_union)) {
        type = SplitUnion(*type, name, optional, err);
    }
    i32 ni = NewNode(file, parent, name, optional ? parquet_FieldRepetitionType_value_OPTIONAL : parquet_FieldRepetitionType_value_REQUIRED);
    node_qFind(file, ni).p_type = type;
    lib_parquet::FPqavgroup *group = type ? lib_parquet::ind_pqavgroup_Find(type->p_kind->avkind) : NULL;
    lib_parquet::FPqrole *role = group ? group->p_pqrole : NULL;
    if (!type) {
        // the reason is in ERR
    } else if (role && role->c_repgroup) {
        i32 ri = AddGroup(file, ni, *role, *role->c_repgroup, err);
        lib_parquet::AddNode(file, ri, role->c_repgroup->item, type->p_items, depth + 1, err);
        CloseNode(file, ri);
    } else if (role) {
        SetGroup(node_qFind(file, ni), *role);
        i32 nchild = 0;
        ind_beg(lib_avro::type_zd_child_curs, field, *type) if (ch_N(err) == 0) {
            i32 child = lib_parquet::AddNode(file, ni, field.fullname, field.p_items, depth + 1, err);
            node_qFind(file, child).p_field = &field;
            nchild++;
        }ind_end;
        parquet::num_children_Set(node_qFind(file, ni).elem, nchild);
        if (nchild == 0) {
            algo::SetIfEmpty(err, tempstr() << "record " << type->fullname << " has no fields; a Parquet group needs one");
        }
    } else if (lib_avro::KindQ(*type, lib_avro_Kind_null)) {
        algo::SetIfEmpty(err, tempstr() << "field " << name << " is of type null, which holds no value");
    } else if (lib_avro::KindQ(*type, lib_avro_Kind_fixed) && (type->size < 1 || type->size > kMaxFixed)) {
        algo::SetIfEmpty(err, tempstr() << "field " << name << " is a fixed of size " << type->size << "; a Parquet column here holds 1 to " << kMaxFixed << " bytes");
    } else if (!SetLeafMaybe(node_qFind(file, ni), *type)) {
        algo::SetIfEmpty(err, tempstr() << "field " << name << " is of type " << type->p_kind->avkind << ", which maps to no Parquet column");
    } else {
        node_qFind(file, ni).role = lib_parquet_Node_role_leaf;
        AddCol(file, ni, err);
    }
    CloseNode(file, ni);
    return ni;
}

// -----------------------------------------------------------------------------

// Return the first row of serdedb.pqavtype whose physical and logical types are those
// of ELEM, a leaf, or NULL (MatchLeafQ).  The table holds a row per Avro leaf type, a
// few dozen.  A row with a converted type and no logical type (an INTERVAL) has no
// logical type to match, and reads by its row of serdedb.pqconv.
static lib_parquet::FPqavtype *LeafRow(parquet::SchemaElement &elem) {
    lib_parquet::FPqavtype *ret = NULL;
    algo::strptr ptype(parquet::value_ToCstr(elem.type));
    ind_beg(lib_parquet::_db_pqavtype_curs, row, lib_parquet::_db) if (!ret && algo::strptr(row.pqtype) == ptype && !(algo::strptr(row.pqlogical) == "none" && ch_N(row.conv) > 0)) {
        ret = MatchLeafQ(row, elem) ? &row : NULL;
    }ind_end;
    return ret;
}

// Return the name of the converted type that the annotation of ELEM equals: INT_<bits>
// or UINT_<bits> for an INTEGER logical type, DECIMAL for a DECIMAL logical type, the
// converted type of an element with no logical type, else empty.  The specification
// defines each INTEGER and the DECIMAL as the converted type of that name.
static tempstr ConvName(parquet::SchemaElement &elem) {
    parquet::LogicalType &lt = elem.logical_type;
    tempstr ret;
    if (LogicalQ(elem) && parquet::integer_PresentQ(lt)) {
        ret << (lt.integer.is_signed ? "INT_" : "UINT_") << i32(lt.integer.bit_width);
    } else if (LogicalQ(elem) && parquet::decimal_PresentQ(lt)) {
        ret << "DECIMAL";
    } else if (!LogicalQ(elem) && parquet::converted_type_PresentQ(elem)) {
        ret << parquet::value_ToCstr(elem.converted_type);
    }
    return ret;
}

// Set Node.p_leaf of NODE, made from leaf ELEM at PATH, to the row of serdedb.pqavtype
// it reads as, and Node.p_conv to the row of serdedb.pqconv it reads by; return false
// with the reason in ERR for an element that reads as none.  The form of the
// element is its physical type, a slash, and the converted type its annotation equals
// (ConvName).
// - An element with a logical type, or with no annotation, reads by the row of
//   serdedb.pqavtype it matches (LeafRow): the forms the writer writes.
// - Every other form reads by its row of serdedb.pqconv: a converted type with no
//   logical type (an old writer's), an INTEGER, a DECIMAL on another physical type than
//   the writer's, and INT96.
// - A row of a fixed width refuses an element of another width.
// - A decimal of a precision outside 1..algo::MAX_SCALED_DIGIT refuses, as lib_avro
//   refuses its Avro type.
// - A GEOMETRY or GEOGRAPHY in another CRS or on other edges refuses (GeoOtherQ).
static bool ElemRow(parquet::SchemaElement &elem, algo::strptr path, lib_parquet::Node &node, algo::cstring &err) {
    bool convonly = !LogicalQ(elem) && parquet::converted_type_PresentQ(elem);
    tempstr name(ConvName(elem));
    tempstr form;
    form << parquet::value_ToCstr(elem.type) << "/" << name;
    lib_parquet::FPqavtype *ret = convonly ? NULL : LeafRow(elem);
    lib_parquet::FPqconv *conv = ret ? NULL : lib_parquet::ind_pqconv_Find(form);
    ret = conv ? &lib_parquet::ind_pqavtype_FindX(conv->pqavtype) : ret;
    algo::strptr shown = ch_N(name) > 0 ? algo::strptr(form) : algo::strptr(parquet::value_ToCstr(elem.type));
    if (conv && ret->size > 0 && elem.type_length != ret->size) {
        algo::SetIfEmpty(err, tempstr() << "column " << path << " of type " << shown << " has length " << elem.type_length
                         << "; the type has length " << ret->size);
        ret = NULL;
    } else if (ret && DecimalQ(*ret) && (ConvPrecision(conv, elem) < 1 || ConvPrecision(conv, elem) > algo::MAX_SCALED_DIGIT)) {
        algo::SetIfEmpty(err, tempstr() << "column " << path << " is a decimal of precision " << ConvPrecision(conv, elem)
                         << "; a decimal has 1 to " << algo::MAX_SCALED_DIGIT << " digits");
        ret = NULL;
    } else if (GeoOtherQ(elem)) {
        algo::SetIfEmpty(err, tempstr() << "column " << path << " is a GEOMETRY or GEOGRAPHY in a CRS other than OGC:CRS84,"
                         << " or on edges other than spherical; lib_parquet reads only the default");
        ret = NULL;
    } else if (!ret) {
        algo::SetIfEmpty(err, tempstr() << "column " << path << " of type " << shown << " maps to no Avro type");
    }
    node.p_leaf = ret;
    node.p_conv = ret ? conv : NULL;
    return ret != NULL;
}

// Write onto OUT the Avro type of leaf ELEM, element EI of the footer, whose row of
// serdedb.pqavtype is LEAF, read by row CONV of serdedb.pqconv or by none: the row's kind
// and logicalType, a fixed's size, a decimal's precision (ConvPrecision) and scale.  The footer holds no enum's symbols, so an ENUM column is a
// string, whose JSON is the symbol's.  A fixed is named after its element.
static void LeafType(parquet::SchemaElement &elem, i32 ei, lib_parquet::FPqavtype &leaf, lib_parquet::FPqconv *conv, algo::cstring &out) {
    lib_avro::Kind kind;
    vrfy(lib_avro::value_SetStrptrMaybe(kind, avkind_Get(leaf)), tempstr() << "lib_parquet.bad_avkind  pqavtype:" << leaf.pqavtype);
    if (kind.value == lib_avro_Kind_enum) {
        kind.value = lib_avro_Kind_string;
    }
    out << "{\"type\":\"" << lib_avro::value_ToCstr(kind) << "\"";
    if (kind.value == lib_avro_Kind_fixed) {
        out << ",\"name\":\"f" << ei << "\",\"size\":" << elem.type_length;
    }
    algo::strptr logical = avrological_Get(leaf);
    if (elems_N(logical) > 0) {
        out << ",\"logicalType\":\"" << logical << "\"";
    }
    if (DecimalQ(leaf)) {
        out << ",\"precision\":" << ConvPrecision(conv, elem) << ",\"scale\":" << ElemScale(elem);
    }
    out << "}";
}

// Append to FILE the node of footer element ELEM under node PARENT, in role ROLE, and
// return its index.  The node keeps the element whole, and its levels come from the
// repetition of the element and of the nodes above it, so it decodes the file's pages.
static i32 ElemNode(lib_parquet::FFile &file, i32 parent, parquet::SchemaElement &elem, u8 role) {
    parquet_FieldRepetitionType_value_Enum rep = parent >= 0 ? parquet_FieldRepetitionType_value_Enum(elem.repetition_type.value) : parquet_FieldRepetitionType_value_REQUIRED;
    i32 ni = NewNode(file, parent, elem.name, rep);
    node_qFind(file, ni).elem = elem;
    node_qFind(file, ni).role = role;
    return ni;
}

// Give node NI, made from leaf element EI of META, the row of serdedb.pqavtype it reads
// as and the row of serdedb.pqconv it reads by (ElemRow), and its column, and write its
// Avro type onto OUT.
static void LeafNode(parquet::FileMetaData &meta, i32 ei, lib_parquet::FFile &file, i32 ni, algo::cstring &out, algo::cstring &err) {
    parquet::SchemaElement &elem = parquet::schema_qFind(meta, ei);
    lib_parquet::Node &node = node_qFind(file, ni);
    if (ElemRow(elem, NodePath(file, ni), node, err)) {
        AddCol(file, ni, err);
        LeafType(elem, ei, *node_qFind(file, ni).p_leaf, node_qFind(file, ni).p_conv, out);
    }
}

// Read the N elements of META from EI, the children of node NI, made from element AT, as
// the fields of an Avro record, DEPTH types below the root, and write the record onto
// OUT, named after element AT (BuildNode).
static void RecordNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, i32 ni, i32 at, i32 n, int depth, algo::cstring &out, algo::cstring &err) {
    out << "{\"type\":\"record\",\"name\":\"r" << at << "\",\"fields\":[";
    for (i32 c = 0; c < n && ch_N(err) == 0; c++) {
        out << (c > 0 ? "," : "") << "{\"name\":";
        lib_json::JsonSerializeString(ei < parquet::schema_N(meta) ? algo::strptr(parquet::schema_qFind(meta, ei).name) : algo::strptr(), out);
        out << ",\"type\":";
        lib_parquet::BuildNode(meta, ei, file, ni, depth, out, err);
        out << "}";
    }
    out << "]}";
}

// Make node NI, of repeated element EI of META, the item of a list, DEPTH types below the
// root, and write the item's Avro type onto OUT: a leaf is a column, a group a record of
// its children.  EI moves past the children.
static void ItemNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, i32 ni, i32 at, int depth, algo::cstring &out, algo::cstring &err) {
    parquet::SchemaElement &elem = parquet::schema_qFind(meta, at);
    if (parquet::type_PresentQ(elem)) {
        LeafNode(meta, at, file, ni, out, err);
    } else if (elem.num_children == 0) {
        algo::SetIfEmpty(err, tempstr() << "group " << NodePath(file, ni) << " has no fields");
    } else {
        RecordNode(meta, ei, file, ni, at, elem.num_children, depth, out, err);
    }
}

// Read ELEM, a LIST group whose one child R, element EI of META, repeats, under node
// PNODE, and write onto OUT the Avro array it reads as.  The item is, by the
// backward-compatibility rules of the specification:
// - R itself, when R is a leaf (a two-level list);
// - R itself as a record, when R is a group of more than one field, or is named array
//   or <list>_tuple (the forms of parquet-avro and parquet-thrift);
// - else the one child of R (the three-level list).
// R is of role listrep in the last case, and of role listelem in the others.  A group R
// with no fields refuses, since the item would be the element after it.
static void ListNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, parquet::SchemaElement &elem, i32 pnode, int depth, algo::cstring &out, algo::cstring &err) {
    i32 ni = ElemNode(file, pnode, elem, lib_parquet_Node_role_list);
    i32 at = ei;
    parquet::SchemaElement &r = parquet::schema_qFind(meta, at);
    ei++;
    bool group = !parquet::type_PresentQ(r);
    bool self = !group || r.num_children > 1 || algo::strptr(r.name) == "array" || algo::strptr(r.name) == algo::strptr(tempstr() << elem.name << "_tuple");
    i32 ri = ElemNode(file, ni, r, self ? lib_parquet_Node_role_listelem : lib_parquet_Node_role_listrep);
    out << "{\"type\":\"array\",\"items\":";
    if (group && r.num_children == 0) {
        algo::SetIfEmpty(err, tempstr() << "list " << NodePath(file, ni) << " has a repeated group with no fields");
    } else if (self) {
        ItemNode(meta, ei, file, ri, at, depth + 1, out, err);
    } else {
        lib_parquet::BuildNode(meta, ei, file, ri, depth + 1, out, err);
    }
    out << "}";
    CloseNode(file, ri);
    CloseNode(file, ni);
}

// Read ELEM, a MAP group (or a group of the legacy MAP_KEY_VALUE) whose one child R,
// element EI of META, repeats, under node PNODE, and write onto OUT the Avro map it
// reads as.  R is the key_value group of a key and a value whatever their names.  The
// key is a required BYTE_ARRAY column, since an Avro map key is a string.  The
// specification lets R hold the key alone, a set of keys: the map's values are then
// null.
static void MapNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, parquet::SchemaElement &elem, i32 pnode, int depth, algo::cstring &out, algo::cstring &err) {
    i32 ni = ElemNode(file, pnode, elem, lib_parquet_Node_role_map);
    parquet::SchemaElement &r = parquet::schema_qFind(meta, ei);
    ei++;
    parquet::SchemaElement *key = ei < parquet::schema_N(meta) ? &parquet::schema_qFind(meta, ei) : NULL;
    bool keyonly = r.num_children == 1;
    if (parquet::type_PresentQ(r) || (r.num_children != 2 && !keyonly) || !key) {
        algo::SetIfEmpty(err, tempstr() << "map " << NodePath(file, ni) << " has no repeated group of a key and at most one value");
    } else if (key->repetition_type.value != parquet_FieldRepetitionType_value_REQUIRED || key->type.value != parquet_Type_value_BYTE_ARRAY
               || !parquet::type_PresentQ(*key)) {
        algo::SetIfEmpty(err, tempstr() << "map " << NodePath(file, ni) << " has a key that is no required BYTE_ARRAY column; an Avro map key is a string");
    } else {
        i32 ri = ElemNode(file, ni, r, lib_parquet_Node_role_mapkv);
        i32 ki = ElemNode(file, ri, *key, lib_parquet_Node_role_leaf);
        ei++;
        node_qFind(file, ki).p_leaf = &lib_parquet::ind_pqavtype_FindX(serdedb::Pqavtype_Concat_avkind_avrological(lib_avro::value_ToCstr(lib_avro::Kind(lib_avro_Kind_string)), ""));
        AddCol(file, ki, err);
        CloseNode(file, ki);
        out << "{\"type\":\"map\",\"values\":";
        if (keyonly) {
            out << "\"null\"";
        } else {
            lib_parquet::BuildNode(meta, ei, file, ri, depth + 1, out, err);
        }
        out << "}";
        CloseNode(file, ri);
    }
    CloseNode(file, ni);
}

// Read schema element EI of META, and every element below it, as nodes of FILE under
// node PNODE, DEPTH types below the root, moving EI past them, and write onto OUT the
// Avro type the element reads as; an optional element is a union of null
// and that type.  The nodes keep the footer's elements, so a legacy form of a list or
// map decodes by its own levels:
// - a repeated field outside a LIST or MAP group is a required array of itself (role
//   replist): a column, or a record of its children (ItemNode);
// - a LIST group, logical or converted, is an array (ListNode);
// - a MAP group, or a group of the converted type MAP or MAP_KEY_VALUE, is a map, of
//   nulls when it holds keys alone (MapNode);
// - another group is a record of its children, named after its element (RecordNode);
// - a leaf is a column of the row of serdedb.pqavtype it reads as (ElemRow).
// A form with no Avro type refuses into ERR, which names the element by its path.
void lib_parquet::BuildNode(parquet::FileMetaData &meta, i32 &ei, lib_parquet::FFile &file, i32 pnode, int depth, algo::cstring &out, algo::cstring &err) {
    bool more = ei < parquet::schema_N(meta) && depth <= lib_parquet::MAX_DEPTH && node_N(file) < kMaxNodes && ch_N(err) == 0;
    i32 at = ei;
    parquet::SchemaElement *elem = more ? &parquet::schema_qFind(meta, ei) : NULL;
    parquet::SchemaElement *rep = elem && ei + 1 < parquet::schema_N(meta) ? &parquet::schema_qFind(meta, ei + 1) : NULL;
    bool nullable = elem && elem->repetition_type.value == parquet_FieldRepetitionType_value_OPTIONAL && pnode >= 0;
    bool group = elem && !parquet::type_PresentQ(*elem);
    bool logical = elem && LogicalQ(*elem);
    i32 conv = elem && !logical && parquet::converted_type_PresentQ(*elem) ? elem->converted_type.value : -1;
    bool listq = group && (logical ? parquet::list_PresentQ(elem->logical_type) : conv == parquet_ConvertedType_value_LIST);
    bool mapq = group && (logical ? parquet::map_PresentQ(elem->logical_type)
                          : conv == parquet_ConvertedType_value_MAP || conv == parquet_ConvertedType_value_MAP_KEY_VALUE);
    bool reprep = rep && rep->repetition_type.value == parquet_FieldRepetitionType_value_REPEATED && elem->num_children == 1;
    tempstr type;
    ei++;
    if (!elem) {
        algo::SetIfEmpty(err, tempstr() << "the footer's schema ends early, nests deeper than " << lib_parquet::MAX_DEPTH
                         << " levels, or has more than " << kMaxNodes << " elements");
    } else if (elem->repetition_type.value == parquet_FieldRepetitionType_value_REPEATED && pnode >= 0) {
        i32 ni = ElemNode(file, pnode, *elem, lib_parquet_Node_role_replist);
        type << "{\"type\":\"array\",\"items\":";
        ItemNode(meta, ei, file, ni, at, depth + 1, type, err);
        type << "}";
        CloseNode(file, ni);
    } else if ((listq || mapq) && !reprep) {
        algo::SetIfEmpty(err, tempstr() << "group " << ElemPath(file, pnode, elem->name) << " is a LIST or MAP whose one child does not repeat");
    } else if (listq) {
        ListNode(meta, ei, file, *elem, pnode, depth, type, err);
    } else if (mapq) {
        MapNode(meta, ei, file, *elem, pnode, depth, type, err);
    } else if (group && elem->num_children == 0) {
        algo::SetIfEmpty(err, tempstr() << "group " << ElemPath(file, pnode, elem->name) << " has no fields");
    } else if (group) {
        i32 ni = ElemNode(file, pnode, *elem, lib_parquet_Node_role_record);
        RecordNode(meta, ei, file, ni, at, elem->num_children, depth + 1, type, err);
        CloseNode(file, ni);
    } else {
        i32 ni = ElemNode(file, pnode, *elem, lib_parquet_Node_role_leaf);
        LeafNode(meta, at, file, ni, type, err);
        CloseNode(file, ni);
    }
    if (nullable) {
        out << "[\"null\"," << type << "]";
    } else {
        out << type;
    }
}

// -----------------------------------------------------------------------------

// Whether rows A and B of serdedb.pqavtype give a column one Parquet form: the same
// physical type, logical type, unit and UTC flag.  A bytes and a fixed decimal share one.
static bool SameFormQ(lib_parquet::FPqavtype &a, lib_parquet::FPqavtype &b) {
    return &a == &b || (a.pqtype == b.pqtype && a.pqlogical == b.pqlogical && a.unit == b.unit && a.utc == b.utc);
}

// Return whether leaf node NI of FILE reads as Avro type TYPE: the row of
// serdedb.pqavtype TYPE maps to (SetLeafMaybe) has the Parquet form of the row the
// column reads as (Node.p_leaf), with the same decimal precision and scale, and the same
// fixed size.  A difference goes into DIFF.
static bool LeafTypeQ(lib_parquet::FFile &file, i32 ni, lib_avro::FType &type, algo::cstring &diff) {
    lib_parquet::Node &node = node_qFind(file, ni);
    lib_parquet::Node want;
    bool mapped = SetLeafMaybe(want, type);
    bool dec = mapped && DecimalQ(*want.p_leaf);
    algo::strptr part = !mapped || !SameFormQ(*want.p_leaf, *node.p_leaf) ? "type"
        : dec && (type.precision != ConvPrecision(node.p_conv, node.elem) || type.scale != ElemScale(node.elem)) ? "decimal precision or scale"
        : lib_avro::KindQ(type, lib_avro_Kind_fixed) && type.size != node.elem.type_length ? "fixed length"
        : "";
    if (ch_N(part) > 0) {
        algo::SetIfEmpty(diff, tempstr() << "the " << part << " of column " << NodePath(file, ni) << " differs");
    }
    return ch_N(part) == 0;
}

// Return whether the children of node NI of FILE read as the fields of Avro record
// TYPE, in order and by name (TypeQ); a difference goes into DIFF.
static bool RecordTypeQ(lib_parquet::FFile &file, i32 ni, lib_avro::FType &type, algo::cstring &diff) {
    lib_parquet::Node &node = node_qFind(file, ni);
    i32 nfield = 0;
    ind_beg(lib_avro::type_zd_child_curs, field, type) {
        (void)field;
        nfield++;
    }ind_end;
    bool ret = lib_avro::KindQ(type, lib_avro_Kind_record) && node.elem.num_children == nfield;
    i32 child = ni + 1;
    ind_beg(lib_avro::type_zd_child_curs, field, type) if (ret) {
        ret = node_qFind(file, child).elem.name == field.fullname && lib_parquet::TypeQ(file, child, *field.p_items, diff);
        if (!ret) {
            algo::SetIfEmpty(diff, tempstr() << "field " << field.fullname << " of record " << type.fullname << " is not element " << node_qFind(file, child).elem.name);
        }
        child = node_qFind(file, child).end;
    }ind_end;
    if (!ret) {
        algo::SetIfEmpty(diff, tempstr() << "group " << NodePath(file, ni) << " is not record " << type.fullname);
    }
    return ret;
}

// Return whether node NI of FILE, made from the footer (BuildNode), reads as a value of
// Avro type TYPE, and its nodes below as the types below TYPE, so the assembly of a row
// follows both (Assemble).  An optional node is a union of null and one type; a record
// group is a record of its children; a LIST group, or a repeated field, an array of its
// item; a MAP group a map of its value; a leaf reads as TYPE (LeafTypeQ).  A difference
// goes into DIFF, naming the element.
bool lib_parquet::TypeQ(lib_parquet::FFile &file, i32 ni, lib_avro::FType &type, algo::cstring &diff) {
    lib_parquet::Node &node = node_qFind(file, ni);
    bool optional = false;
    tempstr why;
    lib_avro::FType *vt = lib_avro::KindQ(type, lib_avro_Kind_union) ? SplitUnion(type, node.elem.name, optional, why) : &type;
    bool ret = vt && optional == (lib_parquet::Rep(node) == parquet_FieldRepetitionType_value_OPTIONAL);
    bool array = node.role == lib_parquet_Node_role_list || node.role == lib_parquet_Node_role_replist;
    i32 ri = node.role == lib_parquet_Node_role_replist ? ni : ni + 1;
    if (!ret) {
        algo::SetIfEmpty(diff, tempstr() << "the repetition of element " << NodePath(file, ni) << " differs");
    } else if (node.role == lib_parquet_Node_role_record) {
        ret = RecordTypeQ(file, ni, *vt, diff);
    } else if (array && !lib_avro::KindQ(*vt, lib_avro_Kind_array)) {
        ret = false;
    } else if (array && node_qFind(file, ri).role == lib_parquet_Node_role_listrep) {
        ret = lib_parquet::TypeQ(file, ri + 1, *vt->p_items, diff);
    } else if (array && node_qFind(file, ri).col >= 0) {
        ret = LeafTypeQ(file, ri, *vt->p_items, diff);
    } else if (array) {
        ret = RecordTypeQ(file, ri, *vt->p_items, diff);
    } else if (node.role == lib_parquet_Node_role_map) {
        // a map of keys alone has no value node, and reads as a map of nulls (MapNode)
        bool keyonly = node_qFind(file, ni + 1).elem.num_children == 1;
        ret = lib_avro::KindQ(*vt, lib_avro_Kind_map)
            && (keyonly ? lib_avro::KindQ(*vt->p_items, lib_avro_Kind_null) : lib_parquet::TypeQ(file, ni + 3, *vt->p_items, diff));
    } else {
        ret = node.role == lib_parquet_Node_role_leaf && LeafTypeQ(file, ni, *vt, diff);
    }
    if (!ret) {
        algo::SetIfEmpty(diff, tempstr() << "element " << NodePath(file, ni) << " is not of Avro type " << vt->p_kind->avkind);
    }
    return ret;
}

// Make the nodes of the footer META, whose levels decode the file (BuildNode), and
// return them with the Avro schema of its rows: the schema the footer holds under
// parquet.avro.schema, whose types the nodes must read as (TypeQ), else the one the
// walk made.  The schema loads under its text; LOADED says this call loaded
// it, so the caller deletes it after the file (lib_avro::schema_Delete), and a run over
// many objects holds no schema past its object.  A footer with no Avro form, or one
// whose nodes do not read as its parquet.avro.schema, returns NULL with the reason in
// ERR, and leaves no schema loaded that was not before.
lib_parquet::FFile *lib_parquet::OpenSchema(parquet::FileMetaData &meta, bool &loaded, algo::cstring &err) {
    algo::cstring *text = lib_parquet::KvFind(meta, "parquet.avro.schema");
    lib_parquet::FFile *ret = &lib_parquet::file_Alloc();
    algo::cstring made;
    i32 ei = 0;
    // a negative count of children would pass each test of a group with none
    ind_beg(parquet::FileMetaData_schema_curs, elem, meta) {
        if (elem.num_children < 0) {
            algo::SetIfEmpty(err, tempstr() << "schema element " << elem.name << " has " << elem.num_children << " children");
        }
    }ind_end;
    if (ch_N(err) == 0) {
        lib_parquet::BuildNode(meta, ei, *ret, -1, 0, made, err);
    }
    if (ch_N(err) == 0 && ei != parquet::schema_N(meta)) {
        algo::SetIfEmpty(err, "the footer's schema elements do not form one tree");
    }
    algo::strptr json = text ? algo::strptr(*text) : algo::strptr(made);
    bool held = lib_avro::ind_schema_Find(json) != NULL;
    lib_avro::FSchema *schema = ch_N(err) == 0 ? lib_avro::SchemaLoad(json, json, err) : NULL;
    ret->p_avro = schema;
    tempstr diff;
    if (schema && text && (!schema->p_root || !lib_parquet::TypeQ(*ret, 0, *schema->p_root, diff))) {
        algo::SetIfEmpty(err, tempstr() << "the footer's schema is not the Parquet form of its parquet.avro.schema: " << diff);
    }
    if (ch_N(err) > 0) {
        lib_parquet::file_Delete(*ret);
        ret = NULL;
    }
    loaded = ret && !held;
    if (schema && !ret && !held) {
        lib_avro::schema_Delete(*schema);
    }
    return ret;
}
