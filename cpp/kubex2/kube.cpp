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
// Source: cpp/kubex2/kube.cpp
//
// The Kubernetes API, over lib_curl.  In a pod kubex2 reads the ServiceAccount's token and
// CA (-tokenfile, -cafile) and dials https://$KUBERNETES_SERVICE_HOST:$KUBERNETES_SERVICE_PORT;
// -apiserver names another endpoint, such as kubectl proxy's http://127.0.0.1:8001 with an
// empty -tokenfile.  Every call is synchronous: a pass over the clusters is one reader.

#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_curl.h"
#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// Return the API's base URL.
static tempstr BaseUrl() {
    command::kubex2 &cmd = kubex2::_db.cmdline;
    tempstr ret(cmd.apiserver);
    if (ret == "") {
        const char *host = getenv("KUBERNETES_SERVICE_HOST");
        const char *port = getenv("KUBERNETES_SERVICE_PORT");
        vrfy(host && port, "kubex2.no_apiserver  comment:\"set -apiserver, or run in a pod (KUBERNETES_SERVICE_HOST)\"");
        ret << "https://" << host << ":" << port;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the API path of the objects of KIND in namespace NS: /api/v1/... for the core
// group, /apis/<group>/<version>/... for the others, with /<name> when NAME is set.
// An empty NS is every namespace.
tempstr kubex2::KindPath(kubex2::FKind &kind, strptr ns, strptr name) {
    tempstr ret;
    ret << (kind.apiver == "v1" ? "/api/" : "/apis/") << kind.apiver;
    if (ns != "") {
        ret << "/namespaces/" << ns;
    }
    ret << "/" << kind.resource;
    if (name != "") {
        ret << "/" << name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Call the API: METHOD on PATH with BODY of content type CTYPE.  Return the HTTP status,
// or 0 when the exchange failed, with the reply (or the transport error) in OUT.
int kubex2::KubeCall(strptr method, strptr path, strptr body, strptr ctype, cstring &out) {
    command::kubex2 &cmd = kubex2::_db.cmdline;
    lib_curl::FRequest req;
    lib_curl::FResponse resp;
    req.method = method;
    req.url << BaseUrl() << path;
    req.body = body;
    req.total_timeout_sec = 30;
    if (cmd.tokenfile != "") {
        tempstr token(Trimmed(algo::FileToString(cmd.tokenfile)));
        headers_Alloc(req) << "Authorization: Bearer " << token;
    }
    if (cmd.cafile != "" && algo::FileQ(cmd.cafile)) {
        req.cafile = cmd.cafile;
    }
    headers_Alloc(req) << "Accept: application/json";
    if (ctype != "") {
        headers_Alloc(req) << "Content-Type: " << ctype;
    }
    int ret = 0;
    try {
        lib_curl::Curl(req, resp);
        ret = resp.code;
        out = resp.body;
    } catch (algo_lib::ErrorX &x) {
        out = x.str;
    }
    verblog("kubex2.call" << Keyval("method", method) << Keyval("path", path) << Keyval("code", ret));
    return ret;
}

// -----------------------------------------------------------------------------

// GET PATH and parse the reply into PARSER.  Return the HTTP status; a 2xx reply that
// does not parse throws.
int kubex2::KubeGet(strptr path, lib_json::FParser &parser) {
    cstring out;
    int code = KubeCall("GET", path, "", "", out);
    if (code >= 200 && code < 300) {
        lib_json::JsonParse(parser, out);
        lib_json::JsonParse(parser, "");
        vrfy(lib_json::JsonParseOkQ(parser) && parser.root_node,
             tempstr() << "kubex2.bad_json" << Keyval("path", path) << Keyval("err", parser.err_info));
    }
    return code;
}

// -----------------------------------------------------------------------------

// Annotation or label KEY of the object NODE, empty when absent.  A key holds dots and
// slashes, so this walks the map by hand.
strptr kubex2::MetaGet(lib_json::FNode *node, strptr map, strptr key) {
    lib_json::FNode *m = lib_json::node_Find(node, tempstr() << "metadata." << map);
    strptr ret;
    if (m && m->type == lib_json_FNode_type_object) {
        ind_beg(lib_json::node_c_child_curs, fld, *m) if (fld.value == key && c_child_N(fld) > 0) {
            ret = c_child_Find(fld, 0)->value;
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Why pod NODE does not run, from its status: the kubelet's rejection (status.reason, as
// OutOfhugepages-2Mi, and status.message), else, for each init container whose current or
// last run exited nonzero, "<name>: <message>", the message's lines joined by " | " (the tune
// container's log tail, which holds x2tune's refusal).  Empty when the status says neither.
static tempstr PodWhy(lib_json::FNode *node) {
    tempstr ret;
    strptr reason = lib_json::strptr_Get(node, "status.reason");
    lib_json::FNode *inits = lib_json::node_Find(node, "status.initContainerStatuses");
    if (reason != "") {
        ret << reason << ": " << lib_json::strptr_Get(node, "status.message");
    } else if (inits && inits->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, c, *inits) {
            lib_json::FNode *term = lib_json::node_Find(&c, "state.terminated");
            term = term ? term : lib_json::node_Find(&c, "lastState.terminated");
            if (term && lib_json::strptr_Get(term, "exitCode") != "0") {
                ret << (ret != "" ? "; " : "") << lib_json::strptr_Get(&c, "name") << ":";
                strptr sep = " ";
                strptr msg = lib_json::strptr_Get(term, "message");
                ind_beg(algo::Line_curs, line, msg) if (Trimmed(line) != "") {
                    ret << sep << Trimmed(line);
                    sep = " | ";
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Record object NODE of KIND as an FLive row: its uid, x2 node label, deletion and hash
// annotation, and by kind the pod's revision, readiness, Node and why it does not run
// (PodWhy), the StatefulSet's update revision, the Secret's fsid and image, the replace
// ConfigMap's token and claims.
kubex2::FLive &kubex2::LiveRecord(kubex2::FKind &kind, lib_json::FNode *node) {
    tempstr key(tempstr() << kind.kind << "/" << lib_json::strptr_Get(node, "metadata.name"));
    kubex2::FLive &live = kubex2::ind_live_GetOrCreate(key);
    live.uid = lib_json::strptr_Get(node, "metadata.uid");
    live.node = MetaGet(node, "labels", "x2.algox2.com/node");
    live.deleting = lib_json::node_Find(node, "metadata.deletionTimestamp") != NULL;
    live.hash = MetaGet(node, "annotations", "x2.algox2.com/hash");
    live.ovr = "";
    lib_json::FNode *annot = lib_json::node_Find(node, "metadata.annotations");
    if (annot) {
        ind_beg(lib_json::node_c_child_curs, fld, *annot) if (c_child_N(fld) > 0 && StartsWithQ(fld.value, "x2.algox2.com/override-")) {
            live.ovr << ch_RestFrom(fld.value, ch_N(strptr("x2.algox2.com/override-"))) << "=" << c_child_Find(fld, 0)->value << " ";
        }ind_end;
    }
    if (kind.kind == "Pod") {
        live.rev = MetaGet(node, "labels", "controller-revision-hash");
        live.nodename = lib_json::strptr_Get(node, "spec.nodeName");
        live.why = PodWhy(node);
        lib_json::FNode *conds = lib_json::node_Find(node, "status.conditions");
        if (conds && conds->type == lib_json_FNode_type_array) {
            ind_beg(lib_json::node_c_child_curs, c, *conds) {
                if (lib_json::strptr_Get(&c, "type") == "Ready") {
                    live.ready = lib_json::strptr_Get(&c, "status") == "True";
                }
            }ind_end;
        }
    } else if (kind.kind == "StatefulSet") {
        live.rev = lib_json::strptr_Get(node, "status.updateRevision");
    } else if (kind.kind == "Secret") {
        live.fsid = MetaGet(node, "annotations", "x2.algox2.com/fsid");
        live.image = MetaGet(node, "annotations", "x2.algox2.com/image");
    } else if (kind.kind == "ConfigMap") {
        live.token = MetaGet(node, "annotations", "x2.algox2.com/token");
        live.claims = MetaGet(node, "annotations", "x2.algox2.com/claims");
    }
    return live;
}

// -----------------------------------------------------------------------------

// Read the objects of KIND labelled with the cluster's instance label into FLive rows.
// A refused read throws: a step must never take an unread list for an empty one.
void kubex2::LiveList(kubex2::FCluster &cluster, strptr kindname, strptr extra_selector) {
    kubex2::FKind &kind = kubex2::ind_kind_FindX(kindname);
    tempstr path(KindPath(kind, cluster.ns, ""));
    path << "?labelSelector=app.kubernetes.io%2Finstance%3D" << cluster.name << extra_selector;
    lib_json::FParser parser;
    int code = KubeGet(path, parser);
    vrfy(code == 200, tempstr() << "kubex2.list_failed" << Keyval("kind", kindname) << Keyval("code", code));
    lib_json::FNode *items = lib_json::node_Find(parser.root_node, "items");
    if (items && items->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, item, *items) {
            LiveRecord(kind, &item);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// GET one object of KIND by NAME into an FLive row.  Return true when it exists, false
// on 404; any other answer throws.
bool kubex2::LiveGet(kubex2::FCluster &cluster, strptr kindname, strptr name) {
    kubex2::FKind &kind = kubex2::ind_kind_FindX(kindname);
    lib_json::FParser parser;
    int code = KubeGet(KindPath(kind, cluster.ns, name), parser);
    vrfy(code == 200 || code == 404, tempstr() << "kubex2.get_failed" << Keyval("kind", kindname)
         << Keyval("name", name) << Keyval("code", code));
    if (code == 200) {
        LiveRecord(kind, parser.root_node);
    }
    return code == 200;
}

// -----------------------------------------------------------------------------

// Server-side apply OBJ (field manager kubex2, forcing ownership of the fields it sets).
// Return true on success; the refusal is the error text in ERR.
bool kubex2::Apply(kubex2::FCluster &cluster, kubex2::FObj &obj, cstring &err) {
    int code = ApplyAs(cluster, obj, obj.body, "kubex2", true, err);
    return code >= 200 && code < 300;
}

// Server-side apply BODY onto object OBJ as field manager MANAGER; FORCE takes the fields
// another manager owns, else the server refuses them with 409.  Return the HTTP status;
// a refusal sets ERR to the object, the status and the server's message.
int kubex2::ApplyAs(kubex2::FCluster &cluster, kubex2::FObj &obj, strptr body, strptr manager, bool force, cstring &err) {
    tempstr path(KindPath(*obj.p_kind, cluster.ns, obj.name));
    path << "?fieldManager=" << manager << (force ? "&force=true" : "");
    cstring out;
    int code = KubeCall("PATCH", path, body, "application/apply-patch+yaml", out);
    bool ok = code >= 200 && code < 300;
    if (!ok) {
        lib_json::FParser parser;
        lib_json::JsonParse(parser, out);
        lib_json::JsonParse(parser, "");
        strptr msg = parser.root_node ? lib_json::strptr_Get(parser.root_node, "message") : strptr();
        err = tempstr() << obj.obj << ": " << code << " " << (msg != "" ? msg : strptr(out));
    }
    prlog("kubex2.apply" << Keyval("cluster", cluster.cluster) << Keyval("obj", obj.obj) << Keyval("manager", manager)
          << Keyval("code", code));
    return code;
}

// -----------------------------------------------------------------------------

// Create object NAME of core KIND (Secret, ConfigMap) of the cluster from DATA, a JSON
// object of key to value (base64 for a Secret), labelled with the instance and COMPONENT
// and annotated with ANNOT (JSON object, may be NULL).  A Secret is type Opaque.  Return
// the HTTP status: 201, or 409 when it exists.  The body is never logged: it holds tokens.
int kubex2::CreateData(kubex2::FCluster &cluster, strptr kindname, strptr name, strptr component, lib_json::FNode &data, lib_json::FNode *annot) {
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&root, "apiVersion", "v1");
    lib_json::NewStringNode(&root, "kind", kindname);
    lib_json::FNode &meta = lib_json::NewObjectNode(&root, "metadata");
    lib_json::NewStringNode(&meta, "name", name);
    lib_json::FNode &labels = lib_json::NewObjectNode(&meta, "labels");
    lib_json::NewStringNode(&labels, "app.kubernetes.io/name", "x2");
    lib_json::NewStringNode(&labels, "app.kubernetes.io/instance", cluster.name);
    lib_json::NewStringNode(&labels, "app.kubernetes.io/component", component);
    if (annot) {
        lib_json::FNode &a = lib_json::NewObjectNode(&meta, "annotations");
        ind_beg(lib_json::node_c_child_curs, fld, *annot) if (c_child_N(fld) > 0) {
            lib_json::NewStringNode(&a, fld.value, c_child_Find(fld, 0)->value);
        }ind_end;
    }
    if (kindname == "Secret") {
        lib_json::NewStringNode(&root, "type", "Opaque");
    }
    lib_json::FNode &d = lib_json::NewObjectNode(&root, "data");
    ind_beg(lib_json::node_c_child_curs, fld, data) if (c_child_N(fld) > 0) {
        lib_json::NewStringNode(&d, fld.value, c_child_Find(fld, 0)->value);
    }ind_end;
    tempstr body(lib_json::JsonSerializeDelete(root));
    cstring out;
    int code = KubeCall("POST", KindPath(kubex2::ind_kind_FindX(kindname), cluster.ns, ""), body, "application/json", out);
    prlog("kubex2.create" << Keyval("cluster", cluster.cluster) << Keyval("kind", kindname) << Keyval("name", name) << Keyval("code", code));
    return code;
}

// Create Secret NAME of the cluster (CreateData).
int kubex2::CreateSecret(kubex2::FCluster &cluster, strptr name, strptr component, lib_json::FNode &data, lib_json::FNode *annot) {
    return CreateData(cluster, "Secret", name, component, data, annot);
}

// -----------------------------------------------------------------------------

// The DATA key KEY of Secret NAME, decoded, into OUT.  Return true when the Secret and the
// key exist.
bool kubex2::SecretGet(kubex2::FCluster &cluster, strptr name, strptr key, cstring &out) {
    lib_json::FParser parser;
    int code = KubeGet(KindPath(kubex2::ind_kind_FindX("Secret"), cluster.ns, name), parser);
    bool ret = false;
    if (code == 200) {
        lib_json::FNode *data = lib_json::node_Find(parser.root_node, "data");
        // walk the keys: node_Find reads the dot of instance.tgz as a path step
        if (data) {
            ind_beg(lib_json::node_c_child_curs, fld, *data) if (fld.value == key && c_child_N(fld) > 0) {
                ret = algo::strptr_ReadBase64(c_child_Find(fld, 0)->value, out);
            }ind_end;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Delete object NAME of KIND of the cluster.  Return the HTTP status: 200 or 202, or 404
// when it is gone.
int kubex2::DeleteObj(kubex2::FCluster &cluster, strptr kindname, strptr name) {
    cstring out;
    int code = KubeCall("DELETE", KindPath(kubex2::ind_kind_FindX(kindname), cluster.ns, name), "", "", out);
    prlog("kubex2.delete" << Keyval("cluster", cluster.cluster) << Keyval("kind", kindname) << Keyval("name", name) << Keyval("code", code));
    return code;
}

// -----------------------------------------------------------------------------

// Record Kubernetes Event TYPE (Normal, Warning) with REASON and MESSAGE on the cluster's
// X2Cluster, as component kubex2.  Return the HTTP status (201); a failure is logged as
// kubex2.event_failed, and the act it records stands.
int kubex2::PostEvent(kubex2::FCluster &cluster, strptr type, strptr reason, strptr message) {
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&root, "apiVersion", "v1");
    lib_json::NewStringNode(&root, "kind", "Event");
    lib_json::FNode &meta = lib_json::NewObjectNode(&root, "metadata");
    lib_json::NewStringNode(&meta, "generateName", tempstr() << cluster.name << "-");
    lib_json::NewStringNode(&meta, "namespace", cluster.ns);
    lib_json::FNode &obj = lib_json::NewObjectNode(&root, "involvedObject");
    kubex2::FKind &kind = kubex2::ind_kind_FindX("X2Cluster");
    lib_json::NewStringNode(&obj, "apiVersion", kind.apiver);
    lib_json::NewStringNode(&obj, "kind", "X2Cluster");
    lib_json::NewStringNode(&obj, "name", cluster.name);
    lib_json::NewStringNode(&obj, "namespace", cluster.ns);
    lib_json::NewStringNode(&obj, "uid", cluster.uid);
    lib_json::NewStringNode(&root, "type", type);
    lib_json::NewStringNode(&root, "reason", reason);
    lib_json::NewStringNode(&root, "message", message);
    lib_json::NewStringNode(&lib_json::NewObjectNode(&root, "source"), "component", "kubex2");
    lib_json::NewStringNode(&root, "reportingComponent", "kubex2");
    lib_json::NewStringNode(&root, "firstTimestamp", Now());
    lib_json::NewStringNode(&root, "lastTimestamp", Now());
    lib_json::NewNumberNode(&root, "count", "1");
    tempstr body(lib_json::JsonSerializeDelete(root));
    cstring out;
    int code = KubeCall("POST", KindPath(kubex2::ind_kind_FindX("Event"), cluster.ns, ""), body, "application/json", out);
    if (code != 201) {
        prerr("kubex2.event_failed" << Keyval("cluster", cluster.cluster) << Keyval("reason", reason) << Keyval("code", code) << Keyval("reply", out));
    } else {
        prlog("kubex2.event" << Keyval("cluster", cluster.cluster) << Keyval("type", type) << Keyval("reason", reason) << Keyval("message", message));
    }
    return code;
}

// -----------------------------------------------------------------------------

// Write STATUS as the cluster's status (merge patch of the status subresource).
int kubex2::PatchStatus(kubex2::FCluster &cluster, kubex2::Status &status) {
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    kubex2::Status_FmtJson(status, &lib_json::NewFieldNode(&root, "status"));
    tempstr body(lib_json::JsonSerializeDelete(root));
    tempstr path(KindPath(kubex2::ind_kind_FindX("X2Cluster"), cluster.ns, cluster.name));
    path << "/status";
    cstring out;
    int code = KubeCall("PATCH", path, body, "application/merge-patch+json", out);
    if (code != 200) {
        prerr("kubex2.status_failed" << Keyval("cluster", cluster.cluster) << Keyval("code", code) << Keyval("reply", out));
    }
    return code;
}

// -----------------------------------------------------------------------------

// Forget the objects read and rendered for the last cluster visited.
void kubex2::ClearLive() {
    while (kubex2::FLive *live = zd_live_First()) {
        live_Delete(*live);
    }
}
void kubex2::ClearObj() {
    while (kubex2::FObj *obj = zd_obj_First()) {
        obj_Delete(*obj);
    }
}
