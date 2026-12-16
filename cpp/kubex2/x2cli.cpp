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
// Source: cpp/kubex2/x2cli.cpp
//
// The acts that run x2 tools of kubex2's own release: the genesis (x2fs, x2cfg), the gateway
// diagnostic (x2diag gateway), and the x2cli commands against the running cluster (oidc,
// user, token).  Each runs as a
// child with its output in a file under the cluster's work directory; a token passes
// through files there and the environment of one child, never an argument or a log, and
// crosses the network only over TLS when the cluster serves TLS (ClientTlsconf).

#include "include/algo.h"
#include "include/kubex2.h"

#include "include/lib_json.h"

// -----------------------------------------------------------------------------

// Base64 of file FNAME.
static tempstr FileBase64(strptr fname) {
    tempstr ret;
    algo::strptr_PrintBase64(algo::FileToBytes(fname), ret);  // FileToString stops at the first zero byte
    return ret;
}

// -----------------------------------------------------------------------------

// Make the cluster's identity, once: x2fs -create mints
// the fsid, the fabric cookie and the first tokens; kubex2 writes each token as Secret
// <cluster>-token-<user>, the instance without tokens as <cluster>-genesis-ui, and the
// instance as <cluster>-genesis last, annotated with the fsid and the image: its presence
// says the rest is there.  The caller (step Genesis) has checked that none of them, and no
// node's instance claim, exists.  Throws when a tool or a write fails; a Secret written
// before the failure makes the next visit refuse, as a half-written genesis must be.
void kubex2::Genesis(kubex2::FCluster &cluster) {
    strptr topo = TopoName();
    tempstr dir(algo::DirFileJoin(WorkDir(cluster), "genesis"));
    algo::RemDirRecurse(dir, true);
    algo::CreateDirRecurse(dir);
    tempstr inst(algo::DirFileJoin(dir, "inst"));
    tempstr ui(algo::DirFileJoin(dir, "ui"));
    // x2fs reads the cluster file as x2sdk/conf/cluster/<name>.yaml of the release it runs in
    tempstr cfgfile(tempstr() << "x2sdk/conf/cluster/" << topo << ".yaml");
    algo::CreateDirRecurse("x2sdk/conf/cluster");
    algo::StringToFile(cluster.spec.cluster, cfgfile);
    command::x2fs_proc x2fs;
    x2fs.cmd.in = "data";
    x2fs.cmd.create = true;
    x2fs.cmd.topo = topo;
    x2fs.cmd.invdir = "";
    x2fs.cmd.path = inst;
    x2fs.proc.fstdout << ">" << algo::DirFileJoin(dir, "x2fs.log");
    x2fs.proc.fstderr << ">&1";
    int rc = algo::WaitStatusToExitCode(x2fs_Exec(x2fs));
    vrfy(rc == 0, tempstr() << "kubex2.x2fs_failed" << Keyval("exit", rc)
         << Keyval("log", Trimmed(algo::FileToString(algo::DirFileJoin(dir, "x2fs.log")))));
    algo::StringToFile(cluster.plan, algo::DirFileJoin(inst, "topo.ssim"));
    tempstr fsid(Trimmed(algo::FileToString(algo::DirFileJoin(inst, "x2fs/X2GUID"))));
    vrfy(fsid != "", "kubex2.no_fsid  comment:\"x2fs wrote no x2fs/X2GUID\"");
    // the console's copy holds no token: a browser signs in with one of its own
    vrfy(algo::SysCmd(tempstr() << "cp -a " << inst << " " << ui << " && : > " << ui << "/data/atfdb/token.ssim"
                      << " && tar -czf " << dir << "/instance.tgz -C " << inst << " ."
                      << " && tar -czf " << dir << "/instance-ui.tgz -C " << ui << " .") == 0,
         "kubex2.pack_failed");
    i64 size = algo::GetFileSize(tempstr() << dir << "/instance.tgz");
    vrfy(size < 900000, tempstr() << "kubex2.instance_too_big" << Keyval("bytes", size)
         << Keyval("comment", "a Secret holds 1 MiB"));
    lib_json::FNode &annot = lib_json::NewObjectNode(NULL);
    lib_json::NewStringNode(&annot, "x2.algox2.com/fsid", fsid);
    lib_json::NewStringNode(&annot, "x2.algox2.com/image", cluster.spec.image.server);
    // one Secret per token x2fs minted; x2cfg prints x2token_<user>=<token>
    command::x2cfg_proc x2cfg;
    x2cfg.cmd.initdir = inst;
    x2cfg.cmd.token = true;
    tempstr tokfile(algo::DirFileJoin(dir, "tokens"));
    x2cfg.proc.fstdout << ">" << tokfile;
    vrfy(algo::WaitStatusToExitCode(x2cfg_Exec(x2cfg)) == 0, "kubex2.x2cfg_failed");
    tempstr tokens(algo::FileToString(tokfile));
    ind_beg(algo::Line_curs, line, tokens) {
        strptr var = Pathcomp(line, "=LL");
        strptr tok = Pathcomp(line, "=LR");
        if (StartsWithQ(var, "x2token_") && tok != "") {
            strptr user = ch_RestFrom(var, 8);
            tempstr b64;
            algo::strptr_PrintBase64(tok, b64);
            lib_json::FNode &data = lib_json::NewObjectNode(NULL);
            lib_json::NewStringNode(&data, "token", b64);
            lib_json::NewStringNode(&data, "X2TOKEN", b64);
            int code = CreateSecret(cluster, tempstr() << cluster.name << "-token-" << user, "genesis", data, &annot);
            lib_json::node_Delete(data);
            vrfy(code == 201, tempstr() << "kubex2.secret_failed" << Keyval("user", user) << Keyval("code", code));
        }
    }ind_end;
    algo::DeleteFile(tokfile);
    const char *names[2] = {"-genesis-ui", "-genesis"};
    const char *files[2] = {"instance-ui.tgz", "instance.tgz"};
    for (int i = 0; i < 2; i++) {
        lib_json::FNode &data = lib_json::NewObjectNode(NULL);
        lib_json::NewStringNode(&data, "instance.tgz", FileBase64(algo::DirFileJoin(dir, files[i])));
        int code = CreateSecret(cluster, tempstr() << cluster.name << names[i], "genesis", data, &annot);
        lib_json::node_Delete(data);
        vrfy(code == 201, tempstr() << "kubex2.secret_failed" << Keyval("secret", names[i]) << Keyval("code", code));
    }
    lib_json::node_Delete(annot);
    algo::RemDirRecurse(dir, true);
    prlog("kubex2.genesis" << Keyval("cluster", cluster.cluster) << Keyval("topo", topo) << Keyval("fsid", fsid)
          << Keyval("instance_bytes", size));
}

// -----------------------------------------------------------------------------

// Make the console's copy of the instance (Secret <cluster>-genesis-ui) the cluster's x2cli
// instance directory, once per fsid, and put root's token in ROOT.  Return the directory,
// empty when either Secret cannot be read.
static tempstr ClientDir(kubex2::FCluster &cluster, cstring &root) {
    tempstr dir(algo::DirFileJoin(kubex2::WorkDir(cluster), "client"));
    tempstr guid(algo::DirFileJoin(dir, "x2fs/X2GUID"));
    tempstr ret;
    if (!kubex2::SecretGet(cluster, tempstr() << cluster.name << "-token-root", "token", root)) {
        return ret;
    }
    if (!algo::FileQ(guid) || Trimmed(algo::FileToString(guid)) != kubex2::_db.status.fsid) {
        cstring tgz;
        if (!kubex2::SecretGet(cluster, tempstr() << cluster.name << "-genesis-ui", "instance.tgz", tgz)) {
            return ret;
        }
        algo::RemDirRecurse(dir, true);
        algo::CreateDirRecurse(dir);
        tempstr tgzfile(algo::DirFileJoin(kubex2::WorkDir(cluster), "client.tgz"));
        algo::StringToFile(tgz, tgzfile);
        algo::SysCmd(tempstr() << "tar -xzf " << tgzfile << " -C " << dir);
        algo::DeleteFile(tgzfile);
    }
    ret = algo::GetFullPath(dir);
    return ret;
}

// -----------------------------------------------------------------------------

// The x2db.tlsconf row the x2cli and x2diag children dial with, root's token in hand:
// clusterca, which trusts the cluster CA (WriteClusterCa), when the cluster serves TLS, so
// the token reaches another host only over TLS; cleartext for a cluster that serves no TLS.
static strptr ClientTlsconf(kubex2::FCluster &cluster) {
    return kubex2::TlsQ(cluster) ? strptr("clusterca") : strptr("cleartext");
}

// When the cluster serves TLS, write its CA, ca.crt of Secret <cluster>-tls-<node 0's host>
// (every node's Secret holds the same CA), at the cafile of row clusterca, which the
// children resolve against the working directory they share with kubex2.  Each child that
// dials gets it written again, so a visit of another cluster never leaves its CA in place.
// Throws when the row, the Secret or its ca.crt is missing.
static void WriteClusterCa(kubex2::FCluster &cluster) {
    if (kubex2::TlsQ(cluster)) {
        if (!kubex2::ind_tlsconf_Find("clusterca")) {
            kubex2::LoadSsimfileMaybe("data/x2db/tlsconf.ssim", false);
        }
        kubex2::FTlsconf *row = kubex2::ind_tlsconf_Find("clusterca");
        vrfy(row && row->cafile != "", "kubex2.no_clusterca  comment:\"data/x2db/tlsconf.ssim holds no row clusterca with a cafile\"");
        kubex2::FX2node *node = kubex2::NodeFind(0);
        tempstr secret(tempstr() << cluster.name << "-tls-" << (node ? strptr(node->host) : strptr()));
        cstring ca;
        bool found = node && kubex2::SecretGet(cluster, secret, "ca.crt", ca);
        vrfy(found && ca != "", tempstr() << "kubex2.no_cluster_ca" << Keyval("secret", secret)
             << Keyval("comment", "spec.node.tlsconf serves TLS, and x2cli trusts the cluster by this Secret's ca.crt, which the deploy writes from tls.yml's files"));
        algo::CreateDirRecurse(algo::GetDirName(row->cafile));
        algo::StringToFile(ca, row->cafile);
    }
}

// The x2cli child that runs CMDS (x2cli commands, one per line, in file INFILE) as root
// against the gateway at ADDR (<ctrl address>:<port>, Gw.addr) with tlsconf TLSCONF
// (ClientTlsconf), output to OUTFILE: no retry, and a connect that takes over 3 s fails.
// The caller puts the console's instance and root's token in the environment for the start (Env).
static void X2cliSetup(command::x2cli_proc &x2cli, strptr addr, strptr tlsconf, strptr infile, strptr outfile) {
    x2cli.cmd.in = "data";
    x2cli.cmd.gw = addr;
    x2cli.cmd.tlsconf = tlsconf;
    x2cli.cmd.ssim = true;
    x2cli.cmd.e = true;
    x2cli.cmd.conn_timeout = 3;
    x2cli.cmd.conn_max_retry = 0;
    x2cli.proc.fstdin << "<" << infile;
    x2cli.proc.fstdout << ">" << outfile;
    x2cli.proc.fstderr << ">&1";
}

// Put the client directory and root's token in the environment of the children started
// next (SET), or take them out: the token never reaches an argument or a file a log names.
static void Env(bool set, strptr clientdir, strptr root) {
    if (set) {
        setenv("X2INITDIR", Zeroterm(tempstr(clientdir)), 1);
        setenv("X2TOKEN", Zeroterm(tempstr(root)), 1);
    } else {
        unsetenv("X2TOKEN");
        unsetenv("X2INITDIR");
    }
}

// Run CMDS as root against the gateway at ADDR, with the console's instance and root's
// token.  Return the exit code; the output is in OUT.
static int X2cli(kubex2::FCluster &cluster, strptr addr, strptr clientdir, strptr root, strptr cmds, cstring &out) {
    tempstr dir(kubex2::WorkDir(cluster));
    tempstr infile(algo::DirFileJoin(dir, "x2cli.in"));
    tempstr outfile(algo::DirFileJoin(dir, "x2cli.out"));
    algo::StringToFile(cmds, infile);
    command::x2cli_proc x2cli;
    X2cliSetup(x2cli, addr, ClientTlsconf(cluster), infile, outfile);
    WriteClusterCa(cluster);
    Env(true, clientdir, root);
    int rc = algo::WaitStatusToExitCode(x2cli_Exec(x2cli));
    Env(false, "", "");
    out = algo::FileToString(outfile);
    algo::DeleteFile(outfile);
    return rc;
}

// -----------------------------------------------------------------------------

// Seconds x2diag waits for one gateway's answer to node -ssim.  A gateway that answers does
// so in well under a second; one in cmd_stall never does, and costs the visit this long.
static const int kProbeSec = 5;

// Read the rows x2diag gateway printed (TEXT) into the visit: each report.x2diag_node row
// sets its node's x2state and each report.x2diag_gw row its gateway's state (GwSetState); the
// report.x2diag_gwhealth row ends a complete run.  A gateway with no row is down, as when
// x2diag read no topology.  The first answering gateway in plan row order is _db.x2via, which
// steps Oidc and Users send their commands to, and _db.x2seen says one answered.  Lines of other
// types (findings, the verdict) pass.  Throws when a row names a node or gateway the plan
// lacks, or when TEXT holds no report.x2diag_gwhealth row.
void kubex2::ReadGwdiag(kubex2::FCluster &cluster, strptr text) {
    bool health = false;
    ind_beg(_db_x2node_curs, node, _db) {
        node.x2state = "";
    }ind_end;
    ind_beg(_db_gw_curs, gw, _db) {
        gw.state = "";
    }ind_end;
    ind_beg(algo::Line_curs, line, text) {
        report::x2diag_gw gwrow;
        report::x2diag_node noderow;
        report::x2diag_gwhealth healthrow;
        bool found = true;
        if (StartsWithQ(line, "report.x2diag_gw ") && report::x2diag_gw_ReadStrptrMaybe(gwrow, line)) {
            found = false;
            ind_beg(_db_gw_curs, gw, _db) {
                tempstr gwkey;
                gwkey << TopoName() << "." << gw.gw;
                if (gwkey == gwrow.gw) {
                    GwSetState(cluster, gw, gwrow.state);
                    found = true;
                }
            }ind_end;
        } else if (StartsWithQ(line, "report.x2diag_node ") && report::x2diag_node_ReadStrptrMaybe(noderow, line)) {
            kubex2::FX2node *node = ind_x2node_Find(noderow.node);
            found = node != NULL;
            if (node) {
                node->x2state = noderow.state;
            }
        } else if (StartsWithQ(line, "report.x2diag_gwhealth ") && report::x2diag_gwhealth_ReadStrptrMaybe(healthrow, line)) {
            health = true;
        }
        vrfy(found, tempstr() << "kubex2.x2diag_unknown" << Keyval("line", line)
             << Keyval("comment", "x2diag names a node or gateway that kubex2's plan of the cluster file lacks"));
    }ind_end;
    vrfy(health, "kubex2.x2diag_no_health  comment:\"x2diag gateway printed no report.x2diag_gwhealth row\"");
    bool via = false;
    for (int i = 0; i < gw_N(); i++) {
        kubex2::Gw &gw = gw_qFind(i);
        if (gw.state == "") {
            GwSetState(cluster, gw, "down");
        }
        if (gw.state == "answers" && !via) {
            via = true;
            _db.x2via = i;
        }
    }
    _db.x2seen = via;
}

// Judge every gateway of the cluster with one x2diag gateway child (the gateway diagnostic,
// txt/exe/x2diag/README.md#the-gateway-diagnostic) and read its rows (ReadGwdiag).  x2diag
// asks each gateway node -ssim through that gateway alone, one after another, each bounded by
// kProbeSec, with the console's instance and root's token in its environment (Env), over
// TLS when the cluster serves TLS (ClientTlsconf), and
// judges a gateway silent when it does not answer while x2 records its node up: the defect
// (seen on EKS: cmd_stall after a pod restart) only a command to that gateway shows.  The
// child as a whole gets kProbeSec for each gateway and each of its three config reads, and
// 10 s more.  Before kubex2 holds the genesis Secrets no x2diag runs and every gateway is
// down.  Throws when x2diag exits other than 0 (healthy) or 1 (not), or ReadGwdiag throws.
void kubex2::Gwdiag(kubex2::FCluster &cluster) {
    cstring root;
    tempstr clientdir(ClientDir(cluster, root));
    tempstr dir(WorkDir(cluster));
    tempstr outfile(algo::DirFileJoin(dir, "x2diag.out"));
    tempstr errfile(algo::DirFileJoin(dir, "x2diag.err"));
    tempstr out;
    if (clientdir == "") {
        out << report::x2diag_gwhealth() << eol;
    } else {
        command::x2diag_proc x2diag;
        x2diag.cmd.diag.expr = "gateway";
        x2diag.cmd.tlsconf = ClientTlsconf(cluster);
        x2diag.cmd.invdir = "";
        x2diag.cmd.probe_timeout = kProbeSec;
        x2diag.proc.timeout = kProbeSec * (gw_N() + 3) + 10;
        x2diag.proc.fstdout << ">" << outfile;
        x2diag.proc.fstderr << ">" << errfile;
        WriteClusterCa(cluster);
        Env(true, clientdir, root);
        int rc = algo::WaitStatusToExitCode(x2diag_Exec(x2diag));
        Env(false, "", "");
        out << algo::FileToString(outfile);
        tempstr err(Trimmed(algo::FileToString(errfile)));
        algo::DeleteFile(outfile);
        algo::DeleteFile(errfile);
        verblog("kubex2.x2diag" << Keyval("exit", rc) << Keyval("out", out));
        vrfy(rc == 0 || rc == 1, tempstr() << "kubex2.x2diag_failed" << Keyval("exit", rc) << Keyval("err", err)
             << Keyval("comment", "x2diag gateway exits 0 or 1; another code is a crash or its time limit"));
    }
    ReadGwdiag(cluster, out);
}

// -----------------------------------------------------------------------------

// The token in a line of x2cli -ssim output: token:x2-<id>.<secret>.
static tempstr TokenOf(strptr out) {
    tempstr ret;
    ind_beg(algo::Line_curs, line, out) if (ret == "") {
        algo::Tuple tuple;
        if (algo::Tuple_ReadStrptrMaybe(tuple, line)) {
            strptr tok = algo::attr_GetString(tuple, "token");
            if (StartsWithQ(tok, "x2-") && FindChar(tok, '.') > 0) {
                ret = tok;
            }
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// The address of the first gateway that answered this visit's x2diag (Gwdiag), which the
// x2cli commands of steps Oidc and Users go to: an up node's gateway may still not answer
// commands.  Throws when none answered.
static strptr ViaAddr() {
    vrfy(kubex2::_db.x2seen && kubex2::_db.x2via < u32(kubex2::gw_N()), "kubex2.no_gateway  comment:\"no gateway answered x2diag gateway this visit\"");
    return kubex2::gw_qFind(kubex2::_db.x2via).addr;
}

// The console's instance directory and root's token in ROOT, for x2cli as root.  Throws
// when either Secret cannot be read.
static tempstr ClientDirX(kubex2::FCluster &cluster, cstring &root) {
    tempstr ret(ClientDir(cluster, root));
    vrfy(ret != "", "kubex2.no_client  comment:\"cannot read the genesis-ui or token-root Secret\"");
    return ret;
}

// -----------------------------------------------------------------------------

// Put x2's issuers and users (x2cli oidc and user, as root, -ssim) in FDb.x2out, which
// steps Oidc and Users read with X2HoldsQ.  Throws when x2cli fails.
void kubex2::ListX2(kubex2::FCluster &cluster) {
    cstring root;
    tempstr clientdir(ClientDirX(cluster, root));
    cstring out;
    int rc = X2cli(cluster, ViaAddr(), clientdir, root, "oidc\nuser\n", out);
    vrfy(rc == 0, tempstr() << "kubex2.list_failed" << Keyval("exit", rc) << Keyval("out", Trimmed(out)));
    _db.x2out = out;
}

// Whether FDb.x2out holds a row of type HEAD (x2db.oidc, x2rest.User) whose attribute
// ATTR is NAME.
bool kubex2::X2HoldsQ(strptr head, strptr attr, strptr name) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, _db.x2out) if (!ret) {
        algo::Tuple tuple;
        ret = algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == head
            && algo::attr_GetString(tuple, attr) == name;
    }ind_end;
    return ret;
}

// Create issuer OIDC of spec.oidc in x2, as root.  Throws when x2cli fails.
void kubex2::CreateOidc(kubex2::FCluster &cluster, kubex2::Oidc &oidc) {
    cstring root;
    tempstr clientdir(ClientDirX(cluster, root));
    tempstr cmd(tempstr() << "oidc " << algo::strptr_ToSsimWord(oidc.name) << " -create"
                << " -issuer:" << algo::strptr_ToSsimWord(oidc.issuer)
                << " -audience:" << algo::strptr_ToSsimWord(oidc.audience));
    if (oidc.claim != "") {
        cmd << " -claim:" << algo::strptr_ToSsimWord(oidc.claim);
    }
    if (oidc.jwksUrl != "") {
        cmd << " -jwks_url:" << algo::strptr_ToSsimWord(oidc.jwksUrl);
    }
    if (oidc.client != "") {
        cmd << " -client:" << algo::strptr_ToSsimWord(oidc.client);
    }
    cmd << "\n";
    cstring out;
    int rc = X2cli(cluster, ViaAddr(), clientdir, root, cmd, out);
    vrfy(rc == 0, tempstr() << "kubex2.oidc_create_failed" << Keyval("oidc", oidc.name) << Keyval("exit", rc) << Keyval("out", Trimmed(out)));
    prlog("kubex2.oidc" << Keyval("cluster", cluster.cluster) << Keyval("oidc", oidc.name));
}

// -----------------------------------------------------------------------------

// Create user USER in x2, bound to its issuer when it has one, and join its roles; revoke
// the token -create prints, which has every verb and no end.
static void CreateUser(kubex2::FCluster &cluster, strptr via, strptr clientdir, strptr root, kubex2::User &user) {
    cstring out;
    // names and roles go into the commands as ssim words, so a space or quote stays inside
    tempstr cmd(tempstr() << "user " << algo::strptr_ToSsimWord(user.name) << " -create");
    if (user.oidc != "") {
        cmd << " -oidc:" << algo::strptr_ToSsimWord(user.oidc);
    }
    cmd << "\n";
    int rc = X2cli(cluster, via, clientdir, root, cmd, out);
    vrfy(rc == 0, tempstr() << "kubex2.user_create_failed" << Keyval("user", user.name) << Keyval("exit", rc));
    tempstr first(TokenOf(out));
    ind_beg(algo::Sep_curs, role, user.roles, ',') if (Trimmed(role) != "") {
        rc = X2cli(cluster, via, clientdir, root, tempstr() << "user " << algo::strptr_ToSsimWord(user.name) << " -update -addrole:" << algo::strptr_ToSsimWord(Trimmed(role)) << "\n", out);
        vrfy(rc == 0, tempstr() << "kubex2.addrole_failed" << Keyval("user", user.name) << Keyval("role", role));
    }ind_end;
    if (first != "") {
        rc = X2cli(cluster, via, clientdir, root, tempstr() << "token " << Pathcomp(first, ".LL") << " -del\n", out);
        vrfy(rc == 0, tempstr() << "kubex2.revoke_failed" << Keyval("user", user.name));
    }
}

// Mint a token of user USER with its perm and ttl and write it as Secret
// <cluster>-user-<name>.  Return the token's id.
static tempstr MintUserSecret(kubex2::FCluster &cluster, strptr via, strptr clientdir, strptr root, kubex2::User &user) {
    cstring out;
    int rc = X2cli(cluster, via, clientdir, root, tempstr() << "token -create -user:" << algo::strptr_ToSsimWord(user.name)
                   << " -perm:" << algo::strptr_ToSsimWord(user.perm) << " -ttl:" << user.ttl << "\n", out);
    tempstr tok(TokenOf(out));
    vrfy(rc == 0 && tok != "", tempstr() << "kubex2.token_failed" << Keyval("user", user.name) << Keyval("exit", rc));
    lib_json::FNode &data = lib_json::NewObjectNode(NULL);
    tempstr b64;
    algo::strptr_PrintBase64(tok, b64);
    lib_json::NewStringNode(&data, "token", b64);
    lib_json::NewStringNode(&data, "X2TOKEN", b64);
    b64 = "";
    algo::strptr_PrintBase64(Pathcomp(tok, ".LL"), b64);
    lib_json::NewStringNode(&data, "username", b64);
    b64 = "";
    algo::strptr_PrintBase64(Pathcomp(tok, ".LR"), b64);
    lib_json::NewStringNode(&data, "password", b64);
    int code = kubex2::CreateSecret(cluster, tempstr() << cluster.name << "-user-" << user.name, "user", data, NULL);
    lib_json::node_Delete(data);
    vrfy(code == 201, tempstr() << "kubex2.secret_failed" << Keyval("user", user.name) << Keyval("code", code)
         << Keyval("comment", tempstr() << "revoke the token it was for: token " << Pathcomp(tok, ".LL") << " -del"));
    return tempstr(Pathcomp(tok, ".LL"));
}

// Make user USER of spec.users, which the caller found missing: create it in x2 when
// missing there (CreateUser); a user with no issuer then gets a token with the entry's
// perm and ttl in Secret <cluster>-user-<name>, which does not exist yet.  A user of an
// issuer logs in with the issuer's JWT and gets no token.
void kubex2::MakeUser(kubex2::FCluster &cluster, kubex2::User &user) {
    cstring root;
    tempstr clientdir(ClientDirX(cluster, root));
    strptr via = ViaAddr();
    cstring out;
    X2cli(cluster, via, clientdir, root, tempstr() << "user " << algo::strptr_ToSsimWord(user.name) << "\n", out);
    bool exists = false;
    ind_beg(algo::Line_curs, line, out) if (StartsWithQ(line, "x2rest.User ")) {
        algo::Tuple tuple;
        exists |= algo::Tuple_ReadStrptrMaybe(tuple, line) && algo::attr_GetString(tuple, "principal") == user.name;
    }ind_end;
    if (!exists) {
        CreateUser(cluster, via, clientdir, root, user);
    }
    tempstr token(user.oidc == "" ? MintUserSecret(cluster, via, clientdir, root, user) : tempstr());
    prlog("kubex2.user" << Keyval("cluster", cluster.cluster) << Keyval("user", user.name) << Keyval("token", token)
          << Keyval("oidc", user.oidc));
}
