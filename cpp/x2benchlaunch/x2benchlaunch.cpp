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
// Target: x2benchlaunch (exe) -- Launcher of a bench worker's container on a bare-metal bench host
// Exceptions: yes
// Source: cpp/x2benchlaunch/x2benchlaunch.cpp
//
// The container launcher of a socket worker on a worker host.  The x2bench orchestrator runs
// `bin/x2benchlaunch -benchhost:<key> -wname:<name> -worker:<command>` in the host's release
// when the host's atfdb.benchhost row names an image; this process reads the row from its own release
// and replaces itself with `sudo -n podman run` of the worker in that image: the row's
// network namespace, slice, CPUs and memory node, the podman options x2rel rendered from
// the node's worker rspec (x2rdb.benchrspec), the uverbs device of each virtual function the row names,
// and the environment of the row's network stack (lib_netio::NetstackEnvSet), the same
// x2db rows x2sup gives the gateways.  The worker runs as the account that owns the
// release, as the instance check of lib_x2cli requires, with the capabilities the
// options add; a container of an earlier pool still exiting under the worker's name is
// replaced.  The worker reads its stdin through podman, so it
// still ends when the orchestrator does; its stdout goes to the host journal under the
// container's name, which keeps a stack library's own prints off the ssh session.
// This process runs on the host's operating system, outside any image, so it needs no shared
// library beyond the C and C++ runtime: the host provides that runtime, sudo and podman, and
// every library x2bench links comes from the worker image (comptest x2.X2benchLaunch checks
// the binary's needed libraries).

#include "include/algo.h"
#include "include/x2benchlaunch.h"

// Return the uverbs device of the virtual function at PCI address PCI, as the kernel
// lists it under the function's sysfs directory, or empty when it lists none.
static tempstr VfVerbsName(algo::strptr pci) {
    tempstr ret;
    tempstr pattern = tempstr() << "/sys/bus/pci/devices/" << pci << "/infiniband_verbs/uverbs*";
    ind_beg(algo::Dir_curs, entry, pattern) {
        ret = entry.filename;
    }ind_end;
    return ret;
}

// Add to ENV the environment of a worker on BENCHHOST's network stack: the stack's library
// and x2db.netstackvar rows, then the x2db.toponetstackvar rows of the row's topology.
// A row naming no stack adds nothing.
static void LaunchEnv(x2benchlaunch::FBenchhost &benchhost, algo::Tuple &env) {
    x2benchlaunch::FNetstack *netstack = NULL;
    if (ch_N(benchhost.netstack)) {
        netstack = x2benchlaunch::ind_netstack_Find(benchhost.netstack);
        vrfy(netstack, tempstr()<<"x2benchlaunch.nonetstack"<<Keyval("benchhost",benchhost.benchhost)
             <<Keyval("netstack",benchhost.netstack)
             <<Keyval("comment","the release names no such x2db.netstack row; rebuild it with x2rel"));
    }
    if (netstack) {
        lib_netio::NetstackEnvPreload(env, "", netstack->preload);
        ind_beg(x2benchlaunch::netstack_c_netstackvar_curs, var, *netstack) {
            lib_netio::NetstackEnvSet(env, name_Get(var), var.value);
        }ind_end;
        ind_beg(x2benchlaunch::netstack_c_toponetstackvar_curs, var, *netstack) {
            if (topo_Get(var) == benchhost.topo) {
                lib_netio::NetstackEnvSet(env, name_Get(var), var.value);
            }
        }ind_end;
    }
}

// Append to ARGS the `podman run` arguments of a worker on BENCHHOST, the image and the
// worker's command last.  DIR is the release, which the container sees at the same path
// and runs in.
static void LaunchArgs(x2benchlaunch::FBenchhost &benchhost, algo::strptr dir, algo::StringAry &args) {
    struct stat st;
    vrfy(stat(Zeroterm(tempstr(dir)), &st) == 0, tempstr()<<"x2benchlaunch.nodir"<<Keyval("dir",dir)
         <<Keyval("errno",strerror(errno)));
    tempstr user = tempstr() << u32(st.st_uid) << ":" << u32(st.st_gid);
    ary_Alloc(args) = "sudo";
    ary_Alloc(args) = "-n";
    ary_Alloc(args) = "podman";
    ary_Alloc(args) = "run";
    ary_Alloc(args) = "--rm";
    ary_Alloc(args) = "-i";
    ary_Alloc(args) = "--attach=stdin";
    ary_Alloc(args) = "--attach=stderr";
    ary_Alloc(args) = "--log-driver=journald";
    // a worker of an earlier pool may still be exiting under the same name
    ary_Alloc(args) = "--replace";
    ary_Alloc(args) = tempstr() << "--name=" << x2benchlaunch::_db.cmdline.wname;
    ary_Alloc(args) = tempstr() << "--user=" << user;
    if (ch_N(benchhost.slice)) {
        ary_Alloc(args) = tempstr() << "--cgroup-parent=" << benchhost.slice;
    }
    if (ch_N(benchhost.cpuset)) {
        ary_Alloc(args) = tempstr() << "--cpuset-cpus=" << benchhost.cpuset;
    }
    if (ch_N(benchhost.mems)) {
        ary_Alloc(args) = tempstr() << "--cpuset-mems=" << benchhost.mems;
    }
    vrfy(ch_N(benchhost.netns), tempstr()<<"x2benchlaunch.nonetns"<<Keyval("benchhost",benchhost.benchhost)
         <<Keyval("comment","the row names no namespace, and the worker would land on podman's default network; rebuild it with x2rel"));
    // host is the host's namespace, where the load generators' function stays (x2rdb.devintfvf netns)
    if (benchhost.netns == "host") {
        ary_Alloc(args) = "--network=host";
    } else {
        ary_Alloc(args) = tempstr() << "--network=ns:/run/netns/" << benchhost.netns;
    }
    ind_beg(algo::Word_curs, word, benchhost.runopt) {
        ary_Alloc(args) = word;
    }ind_end;
    bool verbs = false;
    ind_beg(algo::Sep_curs, pci, benchhost.vfpci, ',') if (ch_N(pci)) {
        tempstr name = VfVerbsName(pci);
        if (!ch_N(name) && x2benchlaunch::_db.cmdline.dry_run) {
            // a dry run off the worker host shows where the device goes
            name = tempstr() << "<uverbs of " << pci << ">";
        }
        vrfy(ch_N(name), tempstr()<<"x2benchlaunch.noverbs"<<Keyval("benchhost",benchhost.benchhost)
             <<Keyval("pci",pci)
             <<Keyval("comment","the function has no uverbs device; check that bmstart made it and its driver is bound"));
        ary_Alloc(args) = tempstr() << "--device=/dev/infiniband/" << name;
        verbs = true;
    }ind_end;
    if (verbs) {
        ary_Alloc(args) = "--device=/dev/infiniband/rdma_cm";
    }
    ary_Alloc(args) = tempstr() << "--volume=" << dir << ":" << dir;
    ary_Alloc(args) = tempstr() << "--workdir=" << dir;
    algo::Tuple env;
    LaunchEnv(benchhost, env);
    ind_beg(algo::Tuple_attrs_curs, attr, env) {
        ary_Alloc(args) = "-e";
        ary_Alloc(args) = tempstr() << attr.name << "=" << attr.value;
    }ind_end;
    ary_Alloc(args) = "--entrypoint=/bin/bash";
    ary_Alloc(args) = benchhost.imgtag;
    ary_Alloc(args) = "-c";
    ary_Alloc(args) = tempstr() << "exec " << x2benchlaunch::_db.cmdline.worker;
}

// Replace this process with ARGS, its first element found in PATH as the generated
// command::<tool>_Execv finds it.  Return only on failure, which stops the run.
static void LaunchExec(algo::StringAry &args) {
    char **argv = (char**)alloca((ary_N(args)+1)*sizeof(*argv));
    ind_beg(algo::StringAry_ary_curs,arg,args) {
        argv[ind_curs(arg).index] = Zeroterm(arg);
    }ind_end;
    argv[ary_N(args)] = NULL;
    tempstr path(ary_qFind(args, 0));
    algo_lib::ResolveExecFname(path);
    (void)execv(Zeroterm(path), argv);
    vrfy(0, tempstr()<<"x2benchlaunch.exec"<<Keyval("path",path)<<Keyval("errno",strerror(errno))
         <<Keyval("comment","sudo and podman must be installed on the worker host"));
}

// Run the worker that -worker names in the container the -benchhost row of this release
// describes (see the file header).  The rows come from -in: atfdb.benchhost and the x2db
// netstack tables the release ships.  With -dry_run, print the command as
// x2benchlaunch.cmd and return; else replace this process with it, so the ssh session's
// stdin reaches the worker.  A missing -wname, a row the release lacks, a row naming no
// image and a failed exec stop the run with a named error; -wname has no default, since
// podman replaces a running container of the name it gets.
void x2benchlaunch::Main() {
    algo_lib::DieWithParent();
    vrfy(ch_N(_db.cmdline.wname), tempstr()<<"x2benchlaunch.nowname"
         <<Keyval("comment","name the worker with -wname; podman replaces a container of that name"));
    x2benchlaunch::FBenchhost *benchhost = x2benchlaunch::ind_benchhost_Find(_db.cmdline.benchhost);
    vrfy(benchhost, tempstr()<<"x2benchlaunch.nohost"<<Keyval("benchhost",_db.cmdline.benchhost)
         <<Keyval("in",_db.cmdline.in)
         <<Keyval("comment","the release names no such atfdb.benchhost row; rebuild it with x2rel"));
    vrfy(ch_N(benchhost->imgtag), tempstr()<<"x2benchlaunch.noimage"<<Keyval("benchhost",benchhost->benchhost)
         <<Keyval("comment","the row names no image; the orchestrator runs such a worker on the host"));
    algo::StringAry args;
    LaunchArgs(*benchhost, algo::GetCurDir(), args);
    if (_db.cmdline.dry_run) {
        tempstr cmd;
        algo::ListSep ls(" ");
        ind_beg(algo::StringAry_ary_curs, arg, args) {
            cmd << ls << strptr_ToBash(arg);
        }ind_end;
        prlog("x2benchlaunch.cmd"<<Keyval("benchhost",benchhost->benchhost)<<Keyval("cmd",cmd));
    } else {
        LaunchExec(args);
    }
}
