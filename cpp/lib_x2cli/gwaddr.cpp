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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/gwaddr.cpp
//
// Gateway addresses of the local instance.  A client names a gateway as
// <node>-<proc>, and the address behind it comes from the instance's port vars, which
// instance.cpp loads.

#include "include/algo.h"
#include "include/lib_x2cli.h"

// Select an X2 gateway from GW.  Empty GW means DFLT.  A single number such as 3 is
// node 3 gateway 0; 1-3 is node 1 gateway 3.  The port var $x2port${secure}${node}${proc}
// locates its ip; TLS gives the suffix "s".  PLANE (a nettype, "ctrl" or "ext")
// selects the network: control-plane tools resolve ctrl, data-plane tools ext, with a
// fallback to the endpoint's primary address when no per-plane var exists.
// A gateway on a unix-domain socket alone (x2l) has no port var; its path var
// $x2l${node}${proc}path answers a plaintext ask with the socket path.  Any other GW,
// a host:port or a socket path, returns as given.
tempstr lib_x2cli::GuessGw(algo::strptr gw, bool tls, algo::strptr dflt, algo::strptr plane DFLTVAL("")) {
    if (gw == "") {
        gw=dflt;
    }
    // check if GW consists solely of digits and/or a dash
    bool shortform = true;
    int dashpos=-1;
    for (int i=0; i<gw.n_elems; i++) {
        char c=gw[i];
        if (algo_lib::DigitCharQ(c)) {
            // good
        } else if (c == '-') {
            if (dashpos==-1) {
                dashpos=i;
            } else {
                shortform=false;// 2 dashes not allowed
            }
        } else {
            shortform=false;
            break;
        }
    }
    tempstr ret;
    if (shortform) {
        i32 nodeidx=0;
        i32 procidx=0;
        if (dashpos==-1) {
            dashpos=gw.n_elems;
        }
        i32_ReadStrptrMaybe(nodeidx,FirstN(gw,dashpos));
        i32_ReadStrptrMaybe(procidx,RestFrom(gw,dashpos+1));
        lib_x2cli::LoadLocalPortVar();
        tempstr needkey = tempstr() << "x2" << (tls?"s":"") << nodeidx << procidx;
        lib_x2cli::FVar *var_ip = plane=="" ? NULL : lib_x2cli::ind_var_Find(tempstr()<<needkey<<"net"<<plane<<"ip");
        if (!var_ip) {
            var_ip = lib_x2cli::ind_var_Find(tempstr()<<needkey<<"ip");
        }
        lib_x2cli::FVar *var_port=lib_x2cli::ind_var_Find(tempstr()<<needkey<<"port");
        lib_x2cli::FVar *var_path = tls ? NULL : lib_x2cli::ind_var_Find(tempstr()<<"x2l"<<nodeidx<<procidx<<"path");
        if (var_ip && var_port) {
            ret << var_ip->value<<":"<<var_port->value;
        } else if (var_path) {
            ret << var_path->value;
        }
    } else {
        ret=gw;
    }
    return ret;
}

// Every node that runs a gateway, as a comma-separated list of node indexes ("0,1,2")
// in node order.  A node counts while the port var x2[s]<node>0port exists (or, for a
// plaintext ask, the path var x2l<node>0path), because gateway 0 runs on every
// gateway node.  Every client probing the same vars gets the same list, so a rotation
// built from it is deterministic.  Empty with no local instance; TLS probes x2s vars.
tempstr lib_x2cli::GwNodes(bool tls) {
    lib_x2cli::LoadLocalPortVar();
    tempstr ret;
    algo::ListSep ls(",");
    i32 node = 0;
    bool found = true;
    while (found) {
        found = lib_x2cli::ind_var_Find(tempstr() << "x2" << (tls?"s":"") << node << "0port")
            || (!tls && lib_x2cli::ind_var_Find(tempstr() << "x2l" << node << "0path"));
        if (found) {
            ret << ls << node;
            node++;
        }
    }
    return ret;
}
