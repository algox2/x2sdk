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
// Target: kubex2 (exe) -- Kubernetes controller for x2: runs X2Cluster objects
// Exceptions: yes
// Source: cpp/kubex2/crd.cpp
//
// The X2Cluster CRD, written from the kubex2 ctypes whose JSON readers read it: kubex2.Spec
// and kubex2.Status and the ctypes their fields hold.  A field's comment is its description,
// its default its default, and its dmmeta.fconst rows its enum, so the schema the API
// server checks and defaults is the struct kubex2 reads.  The rows come from -in (data).

#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// The value of C++ default DFLT as a JSON node under PARENT's key "default", when it has
// one: '"text"' is a string, digits a number, true/false a bool.
static void Default(lib_json::FNode &parent, strptr arg, strptr dflt) {
    if (dflt == "" || dflt == "\"\"") {
        return;
    }
    if (dflt.elems[0] == '"') {
        lib_json::NewStringNode(&parent, "default", ch_GetRegion(dflt, 1, elems_N(dflt) - 2));
    } else if (arg == "bool") {
        lib_json::NewBoolNode(&parent, "default", dflt == "true");
    } else {
        lib_json::NewNumberNode(&parent, "default", dflt);
    }
}

// -----------------------------------------------------------------------------

// The OpenAPI type of a scalar ctype.
static strptr ScalarType(strptr arg) {
    return arg == "bool" ? strptr("boolean")
        : (arg == "u32" || arg == "i32" || arg == "u64" || arg == "i64" || arg == "u16" || arg == "u8") ? strptr("integer")
        : arg == "double" ? strptr("number")
        : strptr("string");
}

// -----------------------------------------------------------------------------

// The JSON key of field FIELD (a dmmeta.field key): its name, less the trailing _ that
// keeps a C++ keyword from naming a member (kubex2.Eni.int_ is key int).
tempstr kubex2::JsonKey(strptr field) {
    strptr name = dmmeta::Field_name_Get(field);
    return tempstr(EndsWithQ(name, "_") ? strptr(ch_FirstN(name, ch_N(name) - 1)) : name);
}

// The member of x2 network NET (ctrl, int or ext) in a row with one member per network,
// NULL for any other name.
static cstring *NetMember(cstring &ctrl, cstring &int_, cstring &ext, strptr net) {
    return net == "ctrl" ? &ctrl : net == "int" ? &int_ : net == "ext" ? &ext : NULL;
}

// Read a row of one KEYNAME member and one string member per x2 network from JSON object
// NODE, as an Auto Json read does: an absent or null member leaves its field, an unknown
// member is skipped, and a member that is no string refuses with its name.
static bool ReadNetRow(lib_json::FNode &node, strptr keyname, cstring &key, cstring &ctrl, cstring &int_, cstring &ext) {
    bool ok = node.type == lib_json_FNode_type_object;
    if (!ok) {
        algo_lib::AppendErrtext("comment", "JSON object expected");
    }
    ind_beg(lib_json::node_c_child_curs, fld, node) if (ok) {
        cstring *dst = fld.value == keyname ? &key : NetMember(ctrl, int_, ext, fld.value);
        lib_json::FNode *val = c_child_N(fld) > 0 ? c_child_Find(fld, 0) : NULL;
        if (dst && val && val->type != lib_json_FNode_type_null) {
            ok = val->type == lib_json_FNode_type_string;
            if (ok) {
                *dst = val->value;
            } else {
                algo_lib::AppendErrtext("field", fld.value);
            }
        }
    }ind_end;
    return ok;
}

// Print a row of ReadNetRow's shape under PARENT; every member prints, as an Auto print's.
static lib_json::FNode *FmtNetRow(lib_json::FNode *parent, strptr keyname, strptr key, strptr ctrl, strptr int_, strptr ext) {
    lib_json::FNode &obj = lib_json::NewObjectNode(parent);
    lib_json::NewStringNode(&obj, keyname, key);
    lib_json::NewStringNode(&obj, "ctrl", ctrl);
    lib_json::NewStringNode(&obj, "int", int_);
    lib_json::NewStringNode(&obj, "ext", ext);
    return &obj;
}

// The Json cfmt of kubex2.Eni and kubex2.Subnet is Extern only for the JSON key int: these
// are the reads and prints amc would write, with key int for field int_.
bool kubex2::Eni_ReadJsonMaybe(kubex2::Eni &row, lib_json::FNode &node) {
    return ReadNetRow(node, "host", row.host, row.ctrl, row.int_, row.ext);
}
lib_json::FNode *kubex2::Eni_FmtJson(kubex2::Eni &row, lib_json::FNode *parent) {
    return FmtNetRow(parent, "host", row.host, row.ctrl, row.int_, row.ext);
}
bool kubex2::Subnet_ReadJsonMaybe(kubex2::Subnet &row, lib_json::FNode &node) {
    return ReadNetRow(node, "zone", row.zone, row.ctrl, row.int_, row.ext);
}
lib_json::FNode *kubex2::Subnet_FmtJson(kubex2::Subnet &row, lib_json::FNode *parent) {
    return FmtNetRow(parent, "zone", row.zone, row.ctrl, row.int_, row.ext);
}

// The MAC of host ENI's ENI on x2 network NET; empty when it has none.
strptr kubex2::EniMac(kubex2::Eni &eni, strptr net) {
    cstring *ret = NetMember(eni.ctrl, eni.int_, eni.ext, net);
    return ret ? strptr(*ret) : strptr();
}

// The cidr of x2 network NET in zone SUBNET; empty when it lists none.
strptr kubex2::ZoneCidr(kubex2::Subnet &subnet, strptr net) {
    cstring *ret = NetMember(subnet.ctrl, subnet.int_, subnet.ext, net);
    return ret ? strptr(*ret) : strptr();
}

// -----------------------------------------------------------------------------

// The schema of one value of type ARG under NODE (an object node): an object of an kubex2
// ctype, or a scalar.
static void ValueSchema(lib_json::FNode &node, strptr arg) {
    if (arg == "kubex2.Rawjson") {    // kubex2 keeps it as text: the server checks nothing inside
        lib_json::NewStringNode(&node, "type", "object");
        lib_json::NewBoolNode(&node, "x-kubernetes-preserve-unknown-fields", true);
    } else if (StartsWithQ(arg, "kubex2.")) {
        kubex2::Schema(node, arg);
    } else {
        lib_json::NewStringNode(&node, "type", ScalarType(arg));
    }
}

// The schema of ctype CTYPE under NODE: type object, a property per field in field order.
void kubex2::Schema(lib_json::FNode &node, strptr ctype) {
    lib_json::NewStringNode(&node, "type", "object");
    lib_json::FNode &props = lib_json::NewObjectNode(&node, "properties");
    int n = 0;
    ind_beg(kubex2::_db_field_curs, field, kubex2::_db) if (dmmeta::Field_ctype_Get(field.field) == ctype) {
        tempstr name(kubex2::JsonKey(field.field));
        strptr arg = field.arg;
        lib_json::FNode &p = lib_json::NewObjectNode(&props, name);
        if (field.comment != "") {
            lib_json::NewStringNode(&p, "description", field.comment);
        }
        if (field.reftype == dmmeta_Reftype_reftype_Tary) {
            lib_json::NewStringNode(&p, "type", "array");
            ValueSchema(lib_json::NewObjectNode(&p, "items"), arg);
        } else {
            vrfy(field.reftype == dmmeta_Reftype_reftype_Val, tempstr() << "kubex2.crd_reftype" << Keyval("field", field.field));
            ValueSchema(p, arg);
            if (StartsWithQ(arg, "kubex2.") && arg != "kubex2.Rawjson") {
                lib_json::NewObjectNode(&p, "default");    // so the defaults inside apply
            } else {
                Default(p, arg, field.dflt.value);
            }
            lib_json::FNode *en = NULL;
            ind_beg(kubex2::_db_fconst_curs, fconst, kubex2::_db) if (dmmeta::Fconst_field_Get(fconst.fconst) == field.field) {
                if (!en) {
                    en = &lib_json::NewArrayNode(&p, "enum");
                }
                lib_json::NewStringNode(en, "", fconst.value.value);
            }ind_end;
        }
        n++;
    }ind_end;
    vrfy(n > 0, tempstr() << "kubex2.crd_no_fields" << Keyval("ctype", ctype)
         << Keyval("comment", "run with -in:data, the rows the CRD is written from"));
}

// -----------------------------------------------------------------------------

// The CRD as a JSON tree.
lib_json::FNode &kubex2::Crd() {
    kubex2::FKind &kind = ind_kind_FindX("X2Cluster");
    strptr group = Pathcomp(kind.apiver, "/LL");
    strptr version = Pathcomp(kind.apiver, "/LR");
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&root, "apiVersion", "apiextensions.k8s.io/v1");
    lib_json::NewStringNode(&root, "kind", "CustomResourceDefinition");
    lib_json::NewStringNode(&lib_json::NewObjectNode(&root, "metadata"), "name", tempstr() << kind.resource << "." << group);
    lib_json::FNode &spec = lib_json::NewObjectNode(&root, "spec");
    lib_json::NewStringNode(&spec, "group", group);
    lib_json::FNode &names = lib_json::NewObjectNode(&spec, "names");
    lib_json::NewStringNode(&names, "kind", kind.kind);
    lib_json::NewStringNode(&names, "listKind", tempstr() << kind.kind << "List");
    lib_json::NewStringNode(&names, "plural", kind.resource);
    tempstr singular(kind.kind);
    for (int i = 0; i < ch_N(singular); i++) {
        singular.ch_elems[i] = algo::ToLower(singular.ch_elems[i]);
    }
    lib_json::NewStringNode(&names, "singular", singular);
    lib_json::NewStringNode(&lib_json::NewArrayNode(&names, "shortNames"), "", "x2c");
    lib_json::NewStringNode(&spec, "scope", "Namespaced");
    lib_json::FNode &v = lib_json::NewObjectNode(&lib_json::NewArrayNode(&spec, "versions"));
    lib_json::NewStringNode(&v, "name", version);
    lib_json::NewBoolNode(&v, "served", true);
    lib_json::NewBoolNode(&v, "storage", true);
    lib_json::NewObjectNode(&lib_json::NewObjectNode(&v, "subresources"), "status");
    lib_json::FNode &cols = lib_json::NewArrayNode(&v, "additionalPrinterColumns");
    struct { const char *name, *type, *path; } col[3] = {{"Phase", "string", ".status.phase"}, {"FSID", "string", ".status.fsid"},
                                                         {"Age", "date", ".metadata.creationTimestamp"}};
    for (int i = 0; i < 3; i++) {
        lib_json::FNode &c = lib_json::NewObjectNode(&cols);
        lib_json::NewStringNode(&c, "name", col[i].name);
        lib_json::NewStringNode(&c, "type", col[i].type);
        lib_json::NewStringNode(&c, "jsonPath", col[i].path);
    }
    lib_json::FNode &top = lib_json::NewObjectNode(&lib_json::NewObjectNode(&v, "schema"), "openAPIV3Schema");
    lib_json::NewStringNode(&top, "description", tempstr() << "An x2 cluster that kubex2 runs. " << kind.comment);
    lib_json::NewStringNode(&top, "type", "object");
    lib_json::FNode &props = lib_json::NewObjectNode(&top, "properties");
    lib_json::NewStringNode(&lib_json::NewObjectNode(&props, "apiVersion"), "type", "string");
    lib_json::NewStringNode(&lib_json::NewObjectNode(&props, "kind"), "type", "string");
    lib_json::NewStringNode(&lib_json::NewObjectNode(&props, "metadata"), "type", "object");
    kubex2::Schema(lib_json::NewObjectNode(&props, "spec"), "kubex2.Spec");
    kubex2::Schema(lib_json::NewObjectNode(&props, "status"), "kubex2.Status");
    lib_json::FNode &req = lib_json::NewArrayNode(&top, "required");
    lib_json::NewStringNode(&req, "", "spec");
    return root;
}

// -----------------------------------------------------------------------------

// Print NODE as block YAML at INDENT into OUT.  Strings are double-quoted JSON strings,
// which YAML reads as the same text.
static bool ScalarQ(lib_json::FNode &node) {
    return node.type != lib_json_FNode_type_object && node.type != lib_json_FNode_type_array;
}
static bool EmptyQ(lib_json::FNode &node) {
    return !ScalarQ(node) && c_child_N(node) == 0;
}
static void Scalar(lib_json::FNode &node, cstring &out) {
    if (node.type == lib_json_FNode_type_object) {
        out << "{}";
    } else if (node.type == lib_json_FNode_type_array) {
        out << "[]";
    } else {
        lib_json::JsonSerialize(&node, out);
    }
}
static void Key(strptr key, cstring &out) {
    bool plain = elems_N(key) > 0;
    for (int i = 0; i < elems_N(key); i++) {
        char c = key.elems[i];
        plain = plain && ((algo_lib::AlphaCharQ(c) || algo_lib::DigitCharQ(c)) || c == '.' || c == '/' || c == '-' || c == '_');
    }
    if (plain) {
        out << key;
    } else {
        lib_json::JsonSerializeString(key, out);
    }
}

// The fields of object NODE, the first at the current position, the rest at INDENT.
static void YamlFields(lib_json::FNode &node, int indent, cstring &out, bool first) {
    ind_beg(lib_json::node_c_child_curs, fld, node) if (c_child_N(fld) > 0) {
        if (!first) {
            char_PrintNTimes(' ', out, indent);
        }
        first = false;
        lib_json::FNode &val = *c_child_Find(fld, 0);
        Key(fld.value, out);
        out << ":";
        if (ScalarQ(val) || EmptyQ(val)) {
            out << " ";
            Scalar(val, out);
            out << "\n";
        } else {
            out << "\n";
            kubex2::YamlValue(val, indent + 2, out);
        }
    }ind_end;
}

void kubex2::YamlValue(lib_json::FNode &node, int indent, cstring &out) {
    if (node.type == lib_json_FNode_type_object) {
        char_PrintNTimes(' ', out, indent);
        YamlFields(node, indent, out, true);
    } else if (node.type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, el, node) {
            char_PrintNTimes(' ', out, indent);
            out << "- ";
            if (el.type == lib_json_FNode_type_object && c_child_N(el) > 0) {
                YamlFields(el, indent + 2, out, true);
            } else if (el.type == lib_json_FNode_type_array && c_child_N(el) > 0) {
                out << "\n";
                kubex2::YamlValue(el, indent + 2, out);
            } else {
                Scalar(el, out);
                out << "\n";
            }
        }ind_end;
    } else {
        char_PrintNTimes(' ', out, indent);
        Scalar(node, out);
        out << "\n";
    }
}

// Print ROOT as one YAML document.
void kubex2::PrintYaml(lib_json::FNode &root, cstring &out) {
    out << "---\n";
    kubex2::YamlValue(root, 0, out);
}
