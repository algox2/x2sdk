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
// Source: cpp/kubex2/kubex2.cpp
//
// kubex2 runs X2Clusters on Kubernetes.  Each pass (the resync step, every -resync seconds)
// lists the X2Clusters, forgets the ones gone, and visits each (step.cpp).  -crd prints
// the CRD; -render plans one X2Cluster from a file and prints its objects, with no API;
// -staticpod plans a cluster file and prints a static pod of one host, for the ssh target's
// kubelet (render.cpp); -health prints what steps Gateways, Replace, Roll and Ready decide
// in a world read from rows (step.cpp).  -cfg names the cluster file in each: with -render
// and -health its text takes the place of the X2Cluster's spec.cluster.

#include "include/algo.h"
#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// Read X2Cluster NODE (an object of the API's list, or of -cr) into its FCluster row.
static kubex2::FCluster &ReadCluster(lib_json::FNode *node) {
    strptr ns = lib_json::strptr_Get(node, "metadata.namespace");
    strptr name = lib_json::strptr_Get(node, "metadata.name");
    vrfy(name != "", "kubex2.no_name  comment:\"an X2Cluster without metadata.name\"");
    kubex2::FCluster &cluster = kubex2::ind_cluster_GetOrCreate(tempstr() << ns << "/" << name);
    cluster.ns = ns;
    cluster.name = name;
    cluster.uid = lib_json::strptr_Get(node, "metadata.uid");
    cluster.deleting = lib_json::node_Find(node, "metadata.deletionTimestamp") != NULL;
    i64_ReadStrptrMaybe(cluster.generation, lib_json::strptr_Get(node, "metadata.generation"));
    kubex2::Spec_Init(cluster.spec);
    lib_json::FNode *spec = lib_json::node_Find(node, "spec");
    if (spec && !kubex2::Spec_ReadJsonMaybe(cluster.spec, *spec)) {
        prerr("kubex2.bad_spec" << Keyval("cluster", cluster.cluster) << Keyval("err", algo_lib::DetachBadTags()));
    }
    kubex2::Status_Init(cluster.status);
    lib_json::FNode *status = lib_json::node_Find(node, "status");
    if (status) {
        kubex2::Status_ReadJsonMaybe(cluster.status, *status);
    }
    cluster.seen = true;
    return cluster;
}

// -----------------------------------------------------------------------------

// One pass: list the X2Clusters (of -ns, or of every namespace), drop the rows of the ones
// gone, and visit each.  A failed list skips the pass.
void kubex2::resync_Step() {
    lib_json::FParser parser;
    int code = 0;
    try {
        code = KubeGet(KindPath(ind_kind_FindX("X2Cluster"), _db.cmdline.ns, ""), parser);
    } catch (algo_lib::ErrorX &x) {
        prerr("kubex2.list_failed" << Keyval("err", x.str));
    }
    if (code != 200) {
        prerr("kubex2.list_failed  kind:X2Cluster" << Keyval("code", code));
    } else {
        ind_beg(_db_zd_cluster_curs, cluster, _db) {
            cluster.seen = false;
        }ind_end;
        lib_json::FNode *items = lib_json::node_Find(parser.root_node, "items");
        if (items && items->type == lib_json_FNode_type_array) {
            ind_beg(lib_json::node_c_child_curs, item, *items) {
                try {
                    ReadCluster(&item);
                } catch (algo_lib::ErrorX &x) {
                    prerr("kubex2.bad_cluster" << Keyval("err", x.str));
                }
            }ind_end;
        }
        // the next cluster is taken before this one may go: a cursor does not survive
        // deleting the row it is on
        for (kubex2::FCluster *cluster = zd_cluster_First(), *next = NULL; cluster; cluster = next) {
            next = zd_cluster_Next(*cluster);
            if (!cluster->seen) {
                prlog("kubex2.forget" << Keyval("cluster", cluster->cluster));
                cluster_Delete(*cluster);
            } else {
                Visit(*cluster);
            }
        }
    }
    if (_db.cmdline.once) {
        algo_lib::ReqExitMainLoop();
    }
}

// -----------------------------------------------------------------------------

// Read the health world from FILE, as -health and -render take it: kubex2.Wnode rows (a
// node's pod and replace view; the plan's rows have no StatefulSet unless one names the node),
// the rows x2diag gateway prints (report.x2diag_gw, report.x2diag_node,
// report.x2diag_gwhealth), which step Gateways reads from its x2diag child the same way
// (ReadGwdiag), and x2's issuers and users as x2cli prints them (x2db.oidc, x2rest.User rows)
// into kubex2::_db.x2out.  A row of an unknown node or gateway is an error.
static void LoadWorld(kubex2::FCluster &cluster, strptr file) {
    kubex2::_db.x2out = "";
    tempstr gwdiag;
    ind_beg(algo::FileLine_curs, line, file) {
        strptr t = Trimmed(line);
        bool ok = true;
        if (t == "" || StartsWithQ(t, "#")) {
        } else if (StartsWithQ(t, "kubex2.Wnode ")) {
            kubex2::Wnode wnode;
            kubex2::FX2node *node = NULL;
            ok = Wnode_ReadStrptrMaybe(wnode, t) && (node = kubex2::NodeFind(wnode.idx)) != NULL;
            if (ok) {
                node->pod = wnode.pod;
                node->sts = wnode.pod;
                node->ready = wnode.ready;
                node->deleting = wnode.deleting;
                node->current = wnode.current;
                node->why = wnode.why;
                node->replaced = wnode.replaced;
                node->mark = wnode.mark;
                node->oldclaim = wnode.oldclaim;
                node->oldclaimdel = wnode.oldclaimdel;
                node->claim = wnode.claim;
            }
        } else if (StartsWithQ(t, "report.x2diag_")) {
            gwdiag << t << eol;    // as x2diag gateway prints them (Gwdiag)
        } else if (StartsWithQ(t, "x2db.oidc ") || StartsWithQ(t, "x2rest.User ")) {
            kubex2::_db.x2out << t << eol;    // as x2cli oidc and user print them (ListX2)
        } else {
            ok = false;
        }
        vrfy(ok, tempstr() << "kubex2.bad_world_line" << Keyval("file", file) << Keyval("line", t));
    }ind_end;
    if (gwdiag != "") {
        kubex2::ReadGwdiag(cluster, gwdiag);
    }
}

// Read the X2Cluster of -cr, with the text of cluster file -cfg, when given, as its
// spec.cluster, so a test or a check plans a sample file and never a copy of it; plan it,
// and load the plan (and -world, when given).
static kubex2::FCluster &ReadCr() {
    command::kubex2 &cmd = kubex2::_db.cmdline;
    lib_json::FParser parser;
    tempstr text(algo::FileToString(cmd.cr));
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    vrfy(lib_json::JsonParseOkQ(parser) && parser.root_node, tempstr() << "kubex2.bad_cr" << Keyval("file", cmd.cr)
         << Keyval("err", parser.err_info));
    kubex2::FCluster &cluster = ReadCluster(parser.root_node);
    if (cmd.cfg != "") {
        cluster.spec.cluster = algo::FileToString(cmd.cfg);
        vrfy(cluster.spec.cluster != "", tempstr() << "kubex2.no_cfg" << Keyval("cfg", cmd.cfg) << Keyval("comment", "name a cluster file with -cfg"));
    }
    kubex2::Plan(cluster);
    vrfy(cluster.planerr == "", tempstr() << "kubex2.plan_refused" << Keyval("err", cluster.planerr));
    kubex2::LoadView(cluster);
    if (kubex2::_db.cmdline.world != "") {
        LoadWorld(cluster, kubex2::_db.cmdline.world);
    }
    return cluster;
}

// -render: plan the X2Cluster of -cr and print every object kubex2 would apply.
static void Main_Render() {
    kubex2::FCluster &cluster = ReadCr();
    kubex2::Render(cluster);
    cstring out;
    ind_beg(kubex2::_db_zd_obj_curs, obj, kubex2::_db) {
        lib_json::FParser p;
        lib_json::JsonParse(p, obj.body);
        lib_json::JsonParse(p, "");
        kubex2::PrintYaml(*p.root_node, out);
    }ind_end;
    // then each override's body, as step Override applies it
    tempstr bad(kubex2::OverrideCheck(cluster));
    vrfy(bad == "", tempstr() << "kubex2.bad_override" << Keyval("err", bad));
    ind_beg(kubex2::_db_zd_obj_curs, obj, kubex2::_db) {
        tempstr targets(kubex2::Targets(cluster, obj));
        ind_beg(algo::Word_curs, target, targets) if (kubex2::Override *ovr = kubex2::OverrideFind(cluster, target)) {
            cstring hash;
            lib_json::FParser p;
            lib_json::JsonParse(p, kubex2::OverrideBody(cluster, obj, *ovr, hash));
            lib_json::JsonParse(p, "");
            cstring yaml;
            kubex2::PrintYaml(*p.root_node, yaml);
            out << "---\n# fieldManager: kubex2-overrides-" << kubex2::TargetId(target) << "\n" << ch_RestFrom(yaml, 4);
        }ind_end;
    }ind_end;
    prlog_(out);
}

// -----------------------------------------------------------------------------

// -staticpod: plan the cluster file of -cfg as an X2Cluster of host network and hostPath
// storage, with -image as its image, -tlsconf as its spec.node.tlsconf and each -app as an
// app of spec.node.apps, and print the static pod -staticpod names for host -host (StaticPod).
static void Main_StaticPod() {
    command::kubex2 &cmd = kubex2::_db.cmdline;
    kubex2::FCluster &cluster = kubex2::ind_cluster_GetOrCreate(tempstr() << "staticpod/" << cmd.host);
    cluster.ns = "staticpod";
    cluster.name = cmd.host;
    kubex2::Spec_Init(cluster.spec);
    cluster.spec.cluster = algo::FileToString(cmd.cfg);
    vrfy(cluster.spec.cluster != "", tempstr() << "kubex2.no_cfg" << Keyval("cfg", cmd.cfg) << Keyval("comment", "name a cluster file with -cfg"));
    cluster.spec.image.server = cmd.image;
    cluster.spec.image.ui = cmd.image;
    cluster.spec.network.mode = "host";
    cluster.spec.storage.mode = "hostPath";
    cluster.spec.console.port = cmd.port;
    cluster.spec.node.tlsconf = cmd.tlsconf;
    ind_beg(command::kubex2_app_curs, arg, cmd) {
        i32 eq = ch_FindFirst(arg, '=').beg;
        vrfy(eq > 0 && eq < ch_N(arg), tempstr() << "kubex2.bad_app" << Keyval("app", arg) << Keyval("comment", "give -app:<name>=<image>"));
        kubex2::App &app = apps_Alloc(cluster.spec.node);
        app.name = ch_FirstN(arg, eq);
        app.image = ch_RestFrom(arg, eq + 1);
    }ind_end;
    kubex2::Plan(cluster);
    vrfy(cluster.planerr == "", tempstr() << "kubex2.plan_refused" << Keyval("err", cluster.planerr));
    kubex2::LoadView(cluster);
    prlog_(kubex2::StaticPod(cluster, cmd.staticpod, cmd.host, cmd.poolkb));
}

// -----------------------------------------------------------------------------

// -health: print what steps Gateways, Replace, Roll, Oidc and Ready decide for the
// X2Cluster of -cr in the world of -world (kubex2.Wnode rows, x2diag gateway's rows, x2db.oidc
// and x2rest.User rows), in visit order: the kubex2.Act rows, each condition set, the phase, and
// each node's replaced token when it has one.  Replace and Roll run only when no step before
// them stopped the visit; Oidc only when spec.oidc names an issuer; Ready always, as a visit
// reports it.
static void Main_Health() {
    kubex2::FCluster &cluster = ReadCr();
    kubex2::_db.c_cluster = &cluster;
    kubex2::_db.stop = false;
    kubex2::act_RemoveAll();
    kubex2::SetCond("Planned", true, "Planned", "");
    kubex2::GatewaysPlan("Gateways");
    if (!kubex2::_db.stop) {
        kubex2::ReplacePlan(cluster, "Replaced");
    }
    if (!kubex2::_db.stop) {
        kubex2::RollPlan(cluster, "Rolled");
    }
    if (oidc_N(cluster.spec) > 0) {
        kubex2::OidcPlan(cluster, "Oidc");
    }
    kubex2::ReadyPlan(cluster, "Ready");
    cstring out;
    ind_beg(kubex2::_db_act_curs, act, kubex2::_db) {
        out << act << eol;
    }ind_end;
    ind_beg(kubex2::Status_conditions_curs, c, kubex2::_db.status) if (c.type != "Planned") {
        out << "kubex2.cond" << Keyval("type", c.type) << Keyval("status", c.status) << Keyval("reason", c.reason)
            << Keyval("message", c.message) << eol;
    }ind_end;
    out << "kubex2.phase" << Keyval("phase", kubex2::Phase()) << eol;
    ind_beg(kubex2::_db_x2node_curs, node, kubex2::_db) if (node.replaced != "") {
        out << "kubex2.replaced" << Keyval("node", node.idx) << Keyval("token", node.replaced) << eol;
    }ind_end;
    prlog_(out);
    kubex2::_db.c_cluster = NULL;
}

void kubex2::Main() {
    command::kubex2 &cmd = _db.cmdline;
    if (cmd.health) {
        Main_Health();
    } else if (cmd.crd) {
        lib_json::FNode &crd = Crd();
        cstring out;
        out << "# Written by kubex2 -crd -in:data from the fields of kubex2.Spec and kubex2.Status.  Do not edit.\n";
        PrintYaml(crd, out);
        lib_json::node_Delete(crd);
        prlog_(out);
    } else if (cmd.render) {
        Main_Render();
    } else if (cmd.staticpod != "") {
        Main_StaticPod();
    } else {
        algo::CreateDirRecurse(cmd.workdir);
        _db.resync_delay = algo::ToSchedTime(cmd.resync);
        _db.resync_next = algo::SchedTime();
        _db.resync = true;
        prlog("kubex2.start" << Keyval("ns", cmd.ns) << Keyval("resync", cmd.resync) << Keyval("workdir", cmd.workdir));
        kubex2::MainLoop();
    }
}
