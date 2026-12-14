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
// Target: lib_netio (lib) -- Network I/O library
// Exceptions: yes
// Source: cpp/lib_netio/netstack.cpp
//
// The environment of a process on a user-space network stack: the stack's library in
// LD_PRELOAD and its variables.  Every process that spawns a peer on the stack builds the
// environment here, so both ends of a connection get the same values.
// A supervisor that pins a module to a core puts the stack's internal thread on the pool CPUs
// instead (NetstackEnvThreadCpu).

#include "include/algo.h"
#include "include/lib_netio.h"

// Set NAME to VALUE in ENV, the environment of a process on a network stack, replacing an
// earlier value of the same name in place, so a caller that sets a general value and then
// a more specific one ends with the specific one.
void lib_netio::NetstackEnvSet(algo::Tuple &env, algo::strptr name, algo::strptr value) {
    algo::Attr *attr = algo::attr_Find(env, name);
    if (attr) {
        attr->value = value;
    } else {
        algo::attr_Add(env, name, value);
    }
}

// Begin ENV, the environment of a process on a network stack, with LD_PRELOAD as
// INHERITED_PRELOAD followed by PRELOAD, the stack's library.  A stack
// with no library sets nothing, and the process keeps the LD_PRELOAD it inherits.  Variables
// follow through NetstackEnvSet.
void lib_netio::NetstackEnvPreload(algo::Tuple &env, algo::strptr inherited_preload, algo::strptr preload) {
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

// Set THREADCPUVAR, the variable a stack reads for the CPUs of its internal thread (the
// threadcpuvar of its netstack row), to CPUS in ENV as a CPU list (8-11,20), which VMA and
// XLIO read.  A stack with no such variable or an empty CPUS sets nothing, and the thread
// keeps the mask of the thread that starts it.
void lib_netio::NetstackEnvThreadCpu(algo::Tuple &env, algo::strptr threadcpuvar, algo::I32RangeAry &cpus) {
    if (ch_N(threadcpuvar) && ary_N(cpus) > 0) {
        tempstr value;
        algo::I32RangeAry_Print(cpus, value);
        NetstackEnvSet(env, threadcpuvar, value);
    }
}
