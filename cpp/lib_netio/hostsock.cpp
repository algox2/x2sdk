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
// Source: cpp/lib_netio/hostsock.cpp
//
// The host socket census: one lib_netio.FDb.hostsock row for each tcp and udp
// socket on the host, whoever owns it, with its local port, address and state, its
// remote port, and the bytes in its send and receive queues.  A supervisor reads the
// table to pick a free port range, Bind reads it to refuse a port that another socket
// listens on, and a test reads the queues to know a peer has read what was sent.

#include "include/algo.h"
#include "include/lib_netio.h"
#if defined(__MACH__)
#include <sys/sysctl.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/in_pcb.h>
#include <netinet/tcp.h>
#include <netinet/tcp_fsm.h>
#include <netinet/tcp_var.h>
#endif

#if defined(__MACH__)
// Append one hostsock row for each socket in the kernel's sysctl MIB, either
// net.inet.tcp.pcblist64 or net.inet.udp.pcblist64.  TCP is true for the tcp
// list, whose records are xtcpcb64; the udp records are xinpcb64.  The pcblist_n
// lists that netstat reads hold the same rows, but their structs are private to
// Apple's SDK.
// The walk steps by each record's own length, so a kernel whose record grew at
// the end still reads correctly.  A record shorter than the struct this build
// knows ends the walk.
// The list can grow between the sizing call and the filling call, and the kernel
// then refuses the fill with ENOMEM.  A quarter of slack covers that gap, and a
// refused fill adds no row.
static void ReadPcblist(const char *mib, bool tcp) {
    algo::ByteAry buf;
    size_t len = 0;
    int rc = sysctlbyname(mib, NULL, &len, NULL, 0);
    if (rc == 0) {
        len += len / 4 + sizeof(struct xinpgen);
        algo::aryptr<u8> mem = ary_AllocN(buf, len);
        rc = sysctlbyname(mib, mem.elems, &len, NULL, 0);
    }
    size_t reclen = tcp ? sizeof(struct xtcpcb64) : sizeof(struct xinpcb64);
    size_t off = len;
    if (rc == 0 && len >= sizeof(struct xinpgen)) {
        off = ((struct xinpgen*)buf.ary_elems)->xig_len;
    }
    while (off + reclen <= len) {
        u8 *rec = buf.ary_elems + off;
        struct xtcpcb64 *xtcp = (struct xtcpcb64*)rec;
        struct xinpcb64 *xinp = tcp ? &xtcp->xt_inpcb : (struct xinpcb64*)rec;
        size_t step = tcp ? size_t(xtcp->xt_len) : size_t(xinp->xi_len);
        bool ipv6 = (xinp->inp_vflag & INP_IPV6) != 0;
        lib_netio::FHostsock &hostsock = lib_netio::hostsock_Alloc();
        hostsock.port = ntohs(xinp->inp_lport);
        hostsock.tcp = tcp;
        hostsock.listen = tcp && xtcp->t_state == TCPS_LISTEN;
        hostsock.time_wait = tcp && xtcp->t_state == TCPS_TIME_WAIT;
        hostsock.ipv6 = ipv6;
        hostsock.ipv4.ipv4 = ipv6 ? 0 : ntohl(xinp->inp_dependladdr.inp46_local.ia46_addr4.s_addr);
        hostsock.wild = ipv6 ? IN6_IS_ADDR_UNSPECIFIED(&xinp->inp_dependladdr.inp6_local) : hostsock.ipv4.ipv4 == 0;
        hostsock.remport = ntohs(xinp->inp_fport);
        hostsock.txqueue = u32(xinp->xi_socket.so_snd.sb_cc);
        hostsock.rxqueue = u32(xinp->xi_socket.so_rcv.sb_cc);
        off = step >= reclen ? off + step : len;
    }
}
#else
// Read HEX, up to eight hex digits, as a number; -1 when HEX is empty, longer
// than eight digits or holds a non-hex character.
static i64 ProcnetHex(algo::strptr hex) {
    i64 ret = ch_N(hex) > 0 && ch_N(hex) <= 8 ? 0 : -1;
    for (int i = 0; i < ch_N(hex) && ret >= 0; i++) {
        u8 digit = 0;
        if (algo::ParseHex1(u32(hex.elems[i]), digit)) {
            ret = ret * 16 + digit;
        } else {
            ret = -1;
        }
    }
    return ret;
}

// Append one hostsock row for each socket that the file PATH lists, one of
// /proc/net/tcp, /proc/net/udp and their v6 companions.  TCP is true for the tcp
// files.  The local address field is "<hex address>:<hex port>".  A line of
// another shape adds no row, which covers the header and a truncated line.
// The kernel prints a v4 address as the u32 in network order, so ntohl yields
// the address on a host of either byte order.  A tcp state of 0A is LISTEN and
// 06 is TIME_WAIT.  The remote address field has the local field's shape, and the queue
// field is "<hex tx_queue>:<hex rx_queue>".
static void ReadProcnet(algo::strptr path, bool tcp) {
    if (algo::FileQ(path)) {
        ind_beg(algo::FileLine_curs, line, path) {
            algo::StringIter it(line);
            algo::GetWordCharf(it);                        // sl
            algo::strptr local = algo::GetWordCharf(it);   // local_address
            algo::strptr rem = algo::GetWordCharf(it);     // rem_address
            algo::strptr st = algo::GetWordCharf(it);      // st
            algo::strptr queue = algo::GetWordCharf(it);   // tx_queue:rx_queue
            algo::strptr hexremport = algo::Pathcomp(rem, ":RR");
            algo::strptr host = algo::Pathcomp(local, ":RL");
            algo::strptr hexport = algo::Pathcomp(local, ":RR");
            i64 port = ch_N(hexport) == 4 ? ProcnetHex(hexport) : -1;
            bool ipv6 = ch_N(host) == 32;
            i64 ipv4 = ch_N(host) == 8 ? ProcnetHex(host) : -1;
            if (port >= 0 && (ipv6 || ipv4 >= 0)) {
                lib_netio::FHostsock &hostsock = lib_netio::hostsock_Alloc();
                hostsock.port = u16(port);
                hostsock.tcp = tcp;
                hostsock.listen = tcp && st == "0A";
                hostsock.time_wait = tcp && st == "06";
                hostsock.ipv6 = ipv6;
                hostsock.ipv4.ipv4 = ipv6 ? 0 : ntohl(u32(ipv4));
                hostsock.wild = ipv6 ? host == "00000000000000000000000000000000" : hostsock.ipv4.ipv4 == 0;
                hostsock.remport = u16(i64_Max(ch_N(hexremport) == 4 ? ProcnetHex(hexremport) : 0, 0));
                hostsock.txqueue = u32(i64_Max(ProcnetHex(algo::Pathcomp(queue, ":LL")), 0));
                hostsock.rxqueue = u32(i64_Max(ProcnetHex(algo::Pathcomp(queue, ":LR")), 0));
            }
        }ind_end;
    }
}
#endif

// Read every tcp and udp socket of the caller's network namespace, of every user
// and in every state, into lib_netio.FDb.hostsock, replacing its rows.  Linux
// reads /proc/net/tcp, /proc/net/udp and their v6 companions; macOS reads the
// net.inet.tcp.pcblist64 and net.inet.udp.pcblist64 sysctls.  Where neither
// source reads, the table is left empty, and every reader then proceeds as though
// the host held no socket.  A process in a container sees the container's sockets.
// The call copies the kernel's socket list and waits for no other process, so a
// step may make it.  Its cost grows with the socket count.
void lib_netio::ReadHostSock() {
    lib_netio::hostsock_RemoveAll();
#if defined(__MACH__)
    ReadPcblist("net.inet.tcp.pcblist64", true);
    ReadPcblist("net.inet.udp.pcblist64", false);
#else
    ReadProcnet("/proc/net/tcp", true);
    ReadProcnet("/proc/net/tcp6", true);
    ReadProcnet("/proc/net/udp", false);
    ReadProcnet("/proc/net/udp6", false);
#endif
}
