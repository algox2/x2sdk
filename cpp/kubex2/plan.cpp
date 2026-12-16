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
// Source: cpp/kubex2/plan.cpp
//
// The plan: x2topo of kubex2's own release reads spec.cluster and prints the topology's rows
// as ssim (x2topo -printssim) and as JSON (-printssim -f:json), and the cluster file with its
// machines as JSON (x2topo -printcfg -hosts -f:json); kubex2 keeps the three texts per
// cluster, keyed by a digest of the file.  At each visit it loads both JSON texts into
// tables of its own namespace (LoadView), so it names none of x2topo's types and loads none
// of their ssimfiles; the ssim text goes unparsed to the x2 tools and pods that read
// topo.ssim.  Nothing derives an address, a size or a port a second time: every one is a
// value x2topo printed.

#include "include/algo.h"
#include "include/kubex2.h"

// -----------------------------------------------------------------------------

// Digest of TEXT as 16 hex digits (FNV-1a 64).
tempstr kubex2::Digest(strptr text) {
    u64 h = algo::Fnv1a64Step(0xcbf29ce484222325ULL, (const u8*)text.elems, elems_N(text));
    tempstr ret;
    u64_PrintHex(h, ret, 16, false, false);
    return ret;
}

// -----------------------------------------------------------------------------

// The cluster's work directory under -workdir: <ns>.<name>.
tempstr kubex2::WorkDir(kubex2::FCluster &cluster) {
    tempstr ret(algo::DirFileJoin(_db.cmdline.workdir, tempstr() << cluster.ns << "." << cluster.name));
    algo::CreateDirRecurse(ret);
    return ret;
}

// -----------------------------------------------------------------------------

// Run X2TOPO with its stdout to OUTFILE and its stderr to ERRFILE; return its exit code.
static int ExecTopo(command::x2topo_proc &x2topo, strptr outfile, strptr errfile) {
    x2topo.proc.fstdout << ">" << outfile;
    x2topo.proc.fstderr << ">" << errfile;
    return algo::WaitStatusToExitCode(x2topo_Exec(x2topo));
}

// -----------------------------------------------------------------------------

// Run x2topo on the cluster's spec.cluster when its digest changed: -check -printssim
// keeps the topology's rows (cluster.plan), -check -printssim -f:json the same rows as JSON
// (cluster.planrows), then -printcfg -hosts -all -f:json the cluster file with its machines
// (cluster.planjson).  When any run refuses, all three stay empty and cluster.planerr holds
// what x2topo said.
void kubex2::Plan(kubex2::FCluster &cluster) {
    tempstr hash(Digest(cluster.spec.cluster));
    if (hash != cluster.planhash) {
        tempstr dir(WorkDir(cluster));
        tempstr cfgfile(algo::DirFileJoin(dir, "cluster.yaml"));
        tempstr rowsfile(algo::DirFileJoin(dir, "topo.ssim"));
        tempstr rowsjsonfile(algo::DirFileJoin(dir, "topo.rows.json"));
        tempstr jsonfile(algo::DirFileJoin(dir, "topo.json"));
        tempstr errfile(algo::DirFileJoin(dir, "topo.err"));
        algo::StringToFile(cluster.spec.cluster, cfgfile);
        command::x2topo_proc check;
        check.cmd.in        = "data";
        check.cmd.invdir    = "";
        check.cmd.cfg       = cfgfile;
        check.cmd.check     = true;
        check.cmd.printssim = true;
        int rc = ExecTopo(check, rowsfile, errfile);
        if (rc == 0) {
            command::x2topo_proc rows;
            rows.cmd = check.cmd;
            rows.cmd.f = command_x2topo_f_json;
            rc = ExecTopo(rows, rowsjsonfile, errfile);
        }
        if (rc == 0) {
            command::x2topo_proc cfg;
            cfg.cmd.in       = "data";
            cfg.cmd.invdir   = "";
            cfg.cmd.cfg      = cfgfile;
            cfg.cmd.printcfg = true;
            cfg.cmd.hosts    = true;
            cfg.cmd.all      = true;
            cfg.cmd.f        = command_x2topo_f_json;
            rc = ExecTopo(cfg, jsonfile, errfile);
        }
        cluster.planhash = hash;
        if (rc == 0 && cluster.spec.cluster != "") {
            cluster.plan = algo::FileToString(rowsfile);
            cluster.planrows = algo::FileToString(rowsjsonfile);
            cluster.planjson = algo::FileToString(jsonfile);
            cluster.planerr = "";
        } else {
            cluster.plan = "";
            cluster.planrows = "";
            cluster.planjson = "";
            cluster.planerr = Trimmed(algo::FileToString(errfile, algo::FileFlags()));
            if (cluster.planerr == "") {
                cluster.planerr = tempstr() << "x2topo exited with " << rc;
            }
        }
        if (!_db.cmdline.render && _db.cmdline.staticpod == "") {  // -render and -staticpod print their objects alone
            prlog("kubex2.plan" << Keyval("cluster", cluster.cluster) << Keyval("digest", hash)
                  << Keyval("ok", cluster.planerr == ""));
        }
    }
}

// -----------------------------------------------------------------------------

// The value of the scalar field KEY of the JSON object NODE, or NODE's own text when NODE
// is a string: a nodes item is either a bare host name or an object with host.
static strptr ItemGet(lib_json::FNode &node, strptr key) {
    return node.type == lib_json_FNode_type_string ? strptr(node.value) : lib_json::strptr_Get(&node, key);
}

// Load the machines of the cluster file from x2topo's JSON of it (cluster.planjson): each
// network's cidr, each host's address per network, and each host's drives in the file's
// order.  Throw when the text is no JSON object.
static void LoadMachines(kubex2::FCluster &cluster) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, cluster.planjson);
    lib_json::JsonParse(parser, "");
    vrfy(lib_json::JsonParseOkQ(parser) && parser.root_node && parser.root_node->type == lib_json_FNode_type_object,
         tempstr() << "kubex2.bad_planjson" << Keyval("err", parser.err_info));
    const char *nets[3] = {"ctrl", "int", "ext"};
    for (int k = 0; k < 3; k++) {
        tempstr path(tempstr() << "networks." << nets[k] << ".cidr");
        strptr cidr = lib_json::strptr_Get(parser.root_node, path);
        if (cidr != "") {
            kubex2::FNet &net = kubex2::net_Alloc();
            net.net = nets[k];
            net.cidr = cidr;
            vrfy(kubex2::net_XrefMaybe(net), tempstr() << "kubex2.bad_net" << Keyval("net", nets[k]));
        }
    }
    lib_json::FNode *hosts = lib_json::node_Find(parser.root_node, "hosts");
    if (hosts && hosts->type == lib_json_FNode_type_array) {
        ind_beg(lib_json::node_c_child_curs, item, *hosts) {
            strptr host = lib_json::strptr_Get(&item, "name");
            for (int k = 0; k < 3; k++) {
                strptr ip = lib_json::strptr_Get(&item, nets[k]);
                if (ip != "") {
                    kubex2::FHostaddr &hostaddr = kubex2::hostaddr_Alloc();
                    hostaddr.hostaddr << host << "/" << nets[k];
                    hostaddr.ip = ip;
                    vrfy(kubex2::hostaddr_XrefMaybe(hostaddr), tempstr() << "kubex2.bad_host" << Keyval("host", host));
                }
            }
            lib_json::FNode *drives = lib_json::node_Find(&item, "drives");
            if (drives && drives->type == lib_json_FNode_type_array) {
                i32 idx = 0;
                ind_beg(lib_json::node_c_child_curs, d, *drives) {
                    kubex2::FDrive &drive = kubex2::drive_Alloc();
                    drive.host = host;
                    drive.mount = lib_json::strptr_Get(&d, "mount");
                    drive.size = lib_json::strptr_Get(&d, "size");
                    drive.idx = idx;
                    idx++;
                }ind_end;
            }
        }ind_end;
    }
    // node <i> is item i of nodes, named x2-<i> unless the item names it
    lib_json::FNode *nodes = lib_json::node_Find(parser.root_node, "nodes");
    if (nodes && nodes->type == lib_json_FNode_type_array) {
        u32 i = 0;
        ind_beg(lib_json::node_c_child_curs, item, *nodes) {
            strptr name = item.type == lib_json_FNode_type_object ? lib_json::strptr_Get(&item, "name") : strptr();
            tempstr nodename(name != "" ? tempstr() << name : tempstr() << "x2-" << i);
            ind_beg(kubex2::_db_x2node_curs, x2node, kubex2::_db) if (nodename == tempstr() << "x2-" << x2node.idx) {
                x2node.host = ItemGet(item, "host");
            }ind_end;
            i++;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// The unsigned number of field KEY of row ROW, 0 when the row leaves it out.  Throw when
// the text is no number.
static u32 RowU32(lib_json::FNode &row, strptr key) {
    strptr text = lib_json::strptr_Get(&row, key);
    u32 ret = 0;
    vrfy(text == "" || u32_ReadStrptrMaybe(ret, text),
         tempstr() << "kubex2.bad_row" << Keyval("key", key) << Keyval("value", text));
    return ret;
}

// Load row ROW of x2topo -printssim -f:json into kubex2's tables when its type is one kubex2
// reads (x2db.topo, x2db.x2node or x2db.gwport), keeping the fields kubex2 uses; a row of
// any other type loads nowhere.
static void LoadRow(lib_json::FNode &row) {
    strptr type = lib_json::strptr_Get(&row, "@type");
    if (type == "x2db.topo") {
        kubex2::FTopo &topo = kubex2::topo_Alloc();
        topo.topo = lib_json::strptr_Get(&row, "topo");
    } else if (type == "x2db.x2node") {
        kubex2::FX2node &x2node = kubex2::x2node_Alloc();
        x2node.x2node = lib_json::strptr_Get(&row, "x2node");
        x2node.zone = lib_json::strptr_Get(&row, "zone");
        x2node.hugemb = RowU32(row, "hugemb");
        x2node.shmmb = RowU32(row, "shmmb");
        vrfy(kubex2::x2node_XrefMaybe(x2node), tempstr() << "kubex2.bad_x2node" << Keyval("x2node", x2node.x2node));
    } else if (type == "x2db.gwport") {
        kubex2::FGwport &gwport = kubex2::gwport_Alloc();
        gwport.gwport = lib_json::strptr_Get(&row, "gwport");
        gwport.port = i32(RowU32(row, "port"));
        gwport.intf = lib_json::strptr_Get(&row, "intf");
    }
}

// Load the cluster's plan into kubex2's tables, replacing the last visit's: the topology's
// rows (topo, x2node, gwport) from the JSON rows of cluster.planrows and the machines from
// cluster.planjson.  Give each x2node its index and its host.  Throw when a row or the JSON
// is not the shape kubex2 reads.
void kubex2::LoadView(kubex2::FCluster &cluster) {
    x2node_RemoveAll();
    hostaddr_RemoveAll();
    net_RemoveAll();
    topo_RemoveAll();
    gwport_RemoveAll();
    svcport_RemoveAll();
    drive_RemoveAll();
    ind_beg(algo::Line_curs, line, cluster.planrows) if (line != "") {
        lib_json::FParser parser;
        lib_json::JsonParse(parser, line);
        lib_json::JsonParse(parser, "");
        vrfy(lib_json::JsonParseOkQ(parser) && parser.root_node && parser.root_node->type == lib_json_FNode_type_object,
             tempstr() << "kubex2.bad_row" << Keyval("row", line) << Keyval("err", parser.err_info));
        LoadRow(*parser.root_node);
    }ind_end;
    vrfy(topo_N() == 1, tempstr() << "kubex2.topo_count" << Keyval("n", topo_N()));
    ind_beg(_db_x2node_curs, x2node, _db) {
        strptr idx = Pathcomp(x2node.x2node, ".RR");
        vrfy(StartsWithQ(idx, "node-") && u32_ReadStrptrMaybe(x2node.idx, ch_RestFrom(idx, 5)),
             tempstr() << "kubex2.bad_x2node" << Keyval("x2node", x2node.x2node));
    }ind_end;
    LoadMachines(cluster);
    ind_beg(_db_x2node_curs, x2node, _db) {
        vrfy(x2node.host != "", tempstr() << "kubex2.no_host" << Keyval("x2node", x2node.x2node));
    }ind_end;
    // node 0's gateway ports <topo>.x2gw-0-<g>/<proto>-<net>-<k> serve the Services; port 0
    // is none
    tempstr gwprefix(tempstr() << TopoName() << ".x2gw-0-");
    ind_beg(_db_gwport_curs, gwport, _db) if (StartsWithQ(gwport.gwport, gwprefix) && gwport.port != 0) {
        strptr rest = ch_RestFrom(gwport.gwport, ch_N(gwprefix));    // <g>/<proto>-<net>-<k>
        strptr nm = Pathcomp(Pathcomp(rest, "/LR"), "-RL");             // <proto>-<net>
        kubex2::FSvcport &p = svcport_Alloc();
        p.name << nm << "-g" << Pathcomp(rest, "/LL");
        p.port = gwport.port;
        p.net = Pathcomp(nm, "-RR");
    }ind_end;
    // every gateway <topo>.x2gw-<i>-<g>, at its first ctrl port that root's token may cross
    // the network to: x2s-ctrl-<k> (TLS) when the cluster serves TLS, else x2-ctrl-<k>; port 0 is none
    gw_RemoveAll();
    strptr ctrlproto = TlsQ(cluster) ? strptr("x2s-ctrl-") : strptr("x2-ctrl-");
    ind_beg(_db_gwport_curs, gwport, _db) if (gwport.port != 0 && StartsWithQ(Pathcomp(gwport.gwport, "/LR"), ctrlproto)) {
        strptr gwname = Pathcomp(ch_RestFrom(gwport.gwport, ch_N(TopoName()) + 1), "/LL");   // x2gw-<i>-<g>
        bool have = false;
        ind_beg(_db_gw_curs, gw, _db) {
            have |= gw.gw == gwname;
        }ind_end;
        if (!have) {
            kubex2::Gw &gw = gw_Alloc();
            gw.gw = gwname;
            gw.addr << gwport.intf << ":" << gwport.port;
            vrfy(StartsWithQ(gwname, "x2gw-") && u32_ReadStrptrMaybe(gw.idx, Pathcomp(Pathcomp(gwname, "-LR"), "-LL"))
                 && NodeFind(gw.idx) && gwport.intf != "",
                 tempstr() << "kubex2.bad_gwport" << Keyval("gwport", gwport.gwport));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// The topology's name, the cluster file's name:.
strptr kubex2::TopoName() {
    return topo_N() ? strptr(topo_qFind(0).topo) : strptr();
}

// -----------------------------------------------------------------------------

// Node IDX of the plan, in node order; NULL past the last.
kubex2::FX2node *kubex2::NodeFind(u32 idx) {
    kubex2::FX2node *ret = NULL;
    ind_beg(_db_x2node_curs, x2node, _db) if (x2node.idx == idx) {
        ret = &x2node;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// The node of the plan on host HOST; NULL when none.
kubex2::FX2node *kubex2::NodeOfHost(strptr host) {
    kubex2::FX2node *ret = NULL;
    ind_beg(_db_x2node_curs, x2node, _db) if (x2node.host == host) {
        ret = &x2node;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// The address of HOST on network NET (ctrl, int or ext); empty when the host has none.
strptr kubex2::HostAddr(strptr host, strptr net) {
    kubex2::FHostaddr *hostaddr = ind_hostaddr_Find(tempstr() << host << "/" << net);
    return hostaddr ? strptr(hostaddr->ip) : strptr();
}

// -----------------------------------------------------------------------------

// The cidr of network NET.
strptr kubex2::NetCidr(strptr net) {
    kubex2::FNet *rec = ind_net_Find(net);
    return rec ? strptr(rec->cidr) : strptr();
}
