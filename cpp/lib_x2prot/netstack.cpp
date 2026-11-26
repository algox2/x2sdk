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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/netstack.cpp
//
// The environment of a process on a network stack.  x2sup sets it on each gateway it
// spawns and x2bench passes it to each worker container it starts, so one set of
// x2db.netstackvar and x2db.toponetstackvar rows reaches both ends of a connection.

#include "include/algo.h"
#include "include/lib_x2prot.h"

// Set NAME to VALUE in ENV, the environment of a process on a network stack, replacing an
// earlier value of the same name in place.  A caller sets the stack's x2db.netstackvar rows,
// then the topology's x2db.toponetstackvar rows for the stack, so a topology value wins.
void lib_x2prot::NetstackEnvSet(algo::Tuple &env, algo::strptr name, algo::strptr value) {
    algo::Attr *attr = algo::attr_Find(env, name);
    if (attr) {
        attr->value = value;
    } else {
        algo::attr_Add(env, name, value);
    }
}

// Begin ENV, the environment of a process on a network stack, with LD_PRELOAD as
// INHERITED_PRELOAD followed by PRELOAD, the stack's library (x2db.netstack preload).  A stack
// with no library sets nothing, and the process keeps the LD_PRELOAD it inherits.  Variables
// follow through NetstackEnvSet.
void lib_x2prot::NetstackEnvPreload(algo::Tuple &env, algo::strptr inherited_preload, algo::strptr preload) {
    if (ch_N(preload)) {
        tempstr value;
        value << inherited_preload;
        if (ch_N(value)) {
            value << " ";
        }
        value << preload;
        NetstackEnvSet(env, algo_lib::dev_envvar_LD_PRELOAD, value);
    }
}
