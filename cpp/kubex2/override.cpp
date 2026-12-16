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
// Source: cpp/kubex2/override.cpp
//
// spec.overrides: partial objects kubex2 applies onto its own, each target as its own field
// manager without force, so the API server merges them and refuses one that sets a field
// kubex2 sets.  kubex2 keeps each override's object as text (kubex2.Rawjson) and reads none of it,
// so an override may add any container or volume: write access to an X2Cluster is
// workload-create access in its namespace (txt/exe/kubex2/README.md, Write access to X2Clusters).

#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// Copy JSON tree SRC under PARENT (NULL: a new root) and return the copy.
static lib_json::FNode &CopyNode(lib_json::FNode &src, lib_json::FNode *parent) {
    lib_json::FNode &dst = lib_json::NewNode(parent, lib_json_FNode_type_Enum(src.type));
    dst.value = src.value;
    ind_beg(lib_json::node_c_child_curs, child, src) {
        CopyNode(child, &dst);
    }ind_end;
    return dst;
}

// kubex2.Rawjson keeps any JSON value as its text: kubex2 reads none of an override's object.
bool kubex2::Rawjson_ReadJsonMaybe(kubex2::Rawjson &row, lib_json::FNode &node) {
    row.value = "";
    lib_json::JsonSerialize(&node, row.value);
    return true;
}
lib_json::FNode *kubex2::Rawjson_FmtJson(kubex2::Rawjson &row, lib_json::FNode *parent) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, row.value);
    lib_json::JsonParse(parser, "");
    return parser.root_node ? &CopyNode(*parser.root_node, parent) : &lib_json::NewNode(parent, lib_json_FNode_type_null);
}

// -----------------------------------------------------------------------------

// The id of override target TARGET in names: node/0 is node-0.  Field manager
// kubex2-overrides-<id> applies the override, and annotation x2.algox2.com/override-<id>
// holds the hash of what it applied.
tempstr kubex2::TargetId(strptr target) {
    tempstr ret(target);
    for (int i = 0; i < ch_N(ret); i++) {
        if (ret.ch_elems[i] == '/') {
            ret.ch_elems[i] = '-';
        }
    }
    return ret;
}

// True when TARGET names objects of the cluster: all, node, node/<i> of a planned node,
// console, or service/<role> of the ctrl, ext and console Services.
static bool TargetQ(strptr target) {
    bool ret = target == "all" || target == "node" || target == "console" || target == "service/ctrl"
        || target == "service/ext" || target == "service/console";
    if (!ret && StartsWithQ(target, "node/")) {
        u32 idx = 0;
        strptr num = ch_RestFrom(target, 5);
        ret = num != "" && u32_ReadStrptrMaybe(idx, num) && kubex2::NodeFind(idx) != NULL;
    }
    return ret;
}

// Check spec.overrides: each target known and listed once, each object a JSON object.
// Return the problems, empty when there are none; kubex2 applies no override in error.
tempstr kubex2::OverrideCheck(kubex2::FCluster &cluster) {
    tempstr ret;
    for (int i = 0; i < overrides_N(cluster.spec); i++) {
        kubex2::Override &ovr = overrides_qFind(cluster.spec, i);
        int nbefore = 0;// entries of the same target before this one
        for (int j = 0; j < i; j++) {
            nbefore += overrides_qFind(cluster.spec, j).target == ovr.target;
        }
        strptr text = Trimmed(ovr.object.value);
        if (nbefore == 1) {
            ret << (ret != "" ? "; " : "") << "target " << ovr.target << " listed more than once";
        } else if (nbefore == 0 && !TargetQ(ovr.target)) {
            ret << (ret != "" ? "; " : "") << "unknown target " << ovr.target;
        } else if (nbefore == 0 && !StartsWithQ(text, "{")) {
            ret << (ret != "" ? "; " : "") << "the object of target " << ovr.target << " is not a JSON object";
        }
    }
    return ret;
}

// The override of TARGET, NULL when spec.overrides has none (or OverrideCheck refuses it).
kubex2::Override *kubex2::OverrideFind(kubex2::FCluster &cluster, strptr target) {
    kubex2::Override *ret = NULL;
    int n = 0;
    ind_beg(kubex2::Spec_overrides_curs, ovr, cluster.spec) if (ovr.target == target) {
        ret = &ovr;
        n++;
    }ind_end;
    if (ret && (n > 1 || !TargetQ(target) || !StartsWithQ(Trimmed(ret->object.value), "{"))) {
        ret = NULL;
    }
    return ret;
}

// The targets whose overrides apply to OBJ, separated by spaces: all, then the object's
// own (node and node/<i> for a node's StatefulSet, console, service/<role>).
tempstr kubex2::Targets(kubex2::FCluster &cluster, kubex2::FObj &obj) {
    tempstr ret("all");
    tempstr prefix(tempstr() << cluster.name << "-");
    strptr role = StartsWithQ(obj.name, prefix) ? strptr(ch_RestFrom(obj.name, ch_N(prefix))) : strptr();
    strptr kind = obj.p_kind->kind;
    if (kind == "StatefulSet" && StartsWithQ(role, "n")) {
        ret << " node node/" << ch_RestFrom(role, 1);
    } else if (kind == "Deployment" && role == "console") {
        ret << " console";
    } else if (kind == "Service" && role != "") {
        ret << " service/" << role;
    }
    return ret;
}

// The field node KEY of JSON object OBJ, emptied, or a new one.
static lib_json::FNode &FieldAt(lib_json::FNode &obj, strptr key) {
    lib_json::FNode *ret = NULL;
    ind_beg(lib_json::node_c_child_curs, fld, obj) if (fld.value == key) {
        ret = &fld;
    }ind_end;
    if (ret) {
        while (lib_json::FNode *child = c_child_Find(*ret, 0)) {
            lib_json::node_Delete(*child);
        }
    } else {
        ret = &lib_json::NewFieldNode(&obj, key);
    }
    return *ret;
}

// The object under key KEY of JSON object OBJ; a member that is no object is replaced.
static lib_json::FNode &ObjectAt(lib_json::FNode &obj, strptr key) {
    ind_beg(lib_json::node_c_child_curs, fld, obj) if (fld.value == key) {
        lib_json::FNode *val = c_child_Find(fld, 0);
        if (val && val->type == lib_json_FNode_type_object) {
            return *val;
        }
    }ind_end;
    return lib_json::NewObjectNode(&FieldAt(obj, key));
}

// The body that applies override OVR onto OBJ: the override's object with OBJ's
// apiVersion, kind, name and namespace, and annotation x2.algox2.com/override-<id> set to
// its hash, which HASH receives.  kubex2 merges nothing else: the server does.
tempstr kubex2::OverrideBody(kubex2::FCluster &cluster, kubex2::FObj &obj, kubex2::Override &ovr, cstring &hash) {
    hash = Digest(tempstr() << ovr.target << "\n" << ovr.object.value);
    lib_json::FParser parser;
    lib_json::JsonParse(parser, ovr.object.value);
    lib_json::JsonParse(parser, "");
    lib_json::FNode &root = parser.root_node && parser.root_node->type == lib_json_FNode_type_object
        ? CopyNode(*parser.root_node, NULL) : lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&FieldAt(root, "apiVersion"), "", obj.p_kind->apiver);
    lib_json::NewStringNode(&FieldAt(root, "kind"), "", obj.p_kind->kind);
    lib_json::FNode &meta = ObjectAt(root, "metadata");
    lib_json::NewStringNode(&FieldAt(meta, "name"), "", obj.name);
    lib_json::NewStringNode(&FieldAt(meta, "namespace"), "", cluster.ns);
    lib_json::NewStringNode(&FieldAt(ObjectAt(meta, "annotations"), tempstr() << "x2.algox2.com/override-" << TargetId(ovr.target)), "", hash);
    return lib_json::JsonSerializeDelete(root);
}

// The body that takes back every field of a removed override: OBJ's identity alone, so
// the override's manager owns nothing and the server drops what it alone set.
static tempstr EmptyBody(kubex2::FCluster &cluster, kubex2::FObj &obj) {
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&root, "apiVersion", obj.p_kind->apiver);
    lib_json::NewStringNode(&root, "kind", obj.p_kind->kind);
    lib_json::FNode &meta = lib_json::NewObjectNode(&root, "metadata");
    lib_json::NewStringNode(&meta, "name", obj.name);
    lib_json::NewStringNode(&meta, "namespace", cluster.ns);
    return lib_json::JsonSerializeDelete(root);
}

// The hash live object LIVE carries for override id ID; empty when none.
static tempstr LiveOvr(kubex2::FLive *live, strptr id) {
    tempstr ret;
    if (live) {
        ind_beg(algo::Word_curs, word, live->ovr) if (Pathcomp(word, "=LL") == id) {
            ret = Pathcomp(word, "=LR");
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Override: for each rendered object and each target that covers it, apply the target's
// override when its hash moved, as manager kubex2-overrides-<id> without force, so a field
// kubex2 owns is refused (409) and nothing changes; and when the target has no override
// but the object carries one it applied, apply the empty body so its fields go.  A
// refusal sets the condition and leaves that object as it was; the visit goes on.  A
// node's StatefulSet whose template changes rolls in step Roll as any other change.
void kubex2::step_Override_decide(kubex2::FStep &step) {
    kubex2::FCluster &cluster = *_db.c_cluster;
    tempstr bad(OverrideCheck(cluster));
    cstring conflict, rejected;
    int napply = 0, nremove = 0, ncurrent = 0;
    ind_beg(_db_zd_obj_curs, obj, _db) {
        kubex2::FLive *live = ind_live_Find(obj.obj);
        tempstr targets(Targets(cluster, obj));
        ind_beg(algo::Word_curs, target, targets) {
            tempstr id(TargetId(target));
            tempstr manager(tempstr() << "kubex2-overrides-" << id);
            tempstr have(LiveOvr(live, id));
            kubex2::Override *ovr = OverrideFind(cluster, target);
            tempstr body;
            cstring hash;
            if (ovr) {
                body = OverrideBody(cluster, obj, *ovr, hash);
            } else if (have != "") {
                body = EmptyBody(cluster, obj);
            }
            if (ovr && have == hash) {
                ncurrent++;
            } else if (body != "") {
                cstring err;
                int code = ApplyAs(cluster, obj, body, manager, false, err);
                if (code == 409) {
                    conflict << (conflict != "" ? "; " : "") << err;
                } else if (code < 200 || code >= 300) {
                    rejected << (rejected != "" ? "; " : "") << err;
                } else if (ovr) {
                    napply++;
                } else {
                    nremove++;
                }
            }
        }ind_end;
    }ind_end;
    if (conflict != "") {
        SetCond(step.cond, false, "OverrideConflict", conflict);
    } else if (rejected != "") {
        SetCond(step.cond, false, "OverrideRejected", rejected);
    } else if (bad != "") {
        SetCond(step.cond, false, "BadOverride", bad);
    } else {
        SetCond(step.cond, true, napply + nremove ? "Applied" : "Current",
                tempstr() << napply << " applied, " << nremove << " removed, " << ncurrent << " current");
    }
}
