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
// Source: cpp/lib_netio/netlink.cpp
//
// A route socket in the link group reports each interface going up or down, and
// a link dump reports every interface's state.  When the receive buffer is full
// the kernel drops an event and reports ENOBUFS on the next read, and the lost
// event leaves an interface reading down until it changes again.
// The reader therefore keeps a Netlink record.  An overrun marks a dump owed,
// and the dump goes out once none is in flight, because the kernel refuses a
// second dump on one socket with EBUSY.  Its answer arrives on the same socket
// as the events, and the caller applies it the same way.

#include "include/algo.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"

#ifdef __linux__
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#endif

//------------------------------------------------------------------------------

// Bind netlink route socket SOCK to the link and IPv4 address groups, so the kernel
// sends it every interface change and every address added or deleted.  Return TRUE
// when bound.
bool lib_netio::BindNetlink(algo::Fildes sock) {
#ifdef __linux__
    sockaddr_nl sa;
    algo::ZeroBytes(sa);
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR;
    return bind(sock.value, (sockaddr *)&sa, sizeof sa) == 0;
#else
    (void)sock;
    errno = ENOTSUP;
    return false;
#endif
}

//------------------------------------------------------------------------------

// Send a request for a dump of every link on netlink socket SOCK.  Return TRUE
// when the whole request went out.  An unconnected netlink socket sends to the
// kernel.
bool lib_netio::RequestLinkDump(algo::Fildes sock) {
#ifdef __linux__
    u8 buf[NLMSG_SPACE(sizeof(ifinfomsg))]; // with alignment padding
    algo::ZeroBytes(buf);
    struct Msg {
        nlmsghdr nlh;
        ifinfomsg ifm;
    } &req = *(Msg*)buf;
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof req.ifm);
    req.nlh.nlmsg_type = RTM_GETLINK;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    req.ifm.ifi_family = AF_UNSPEC;
    return send(sock.value, buf, sizeof buf, 0) == sizeof buf;
#else
    (void)sock;
    errno = ENOTSUP;
    return false;
#endif
}

//------------------------------------------------------------------------------

#ifdef __linux__
// Append to NETLINK.link the name and running state of the interface that link
// message NLH describes.  A message without a name is skipped.
static void NetlinkApplyLink(lib_netio::Netlink &netlink, nlmsghdr *nlh) {
    ifinfomsg *ifi = (ifinfomsg*)NLMSG_DATA(nlh);
    int attrlen = IFLA_PAYLOAD(nlh);
    strptr ifname;
    for (rtattr *rta = IFLA_RTA(ifi); RTA_OK(rta, attrlen); rta = RTA_NEXT(rta, attrlen)) {
        if (rta->rta_type == IFLA_IFNAME) {
            const char *name = (const char*)RTA_DATA(rta);
            ifname = strptr(name, strnlen(name, RTA_PAYLOAD(rta)));
        }
    }
    if (ch_N(ifname) > 0) {
        lib_netio::Linkstate &linkstate = link_Alloc(netlink);
        linkstate.ifname = ifname;
        linkstate.up = (ifi->ifi_flags & IFF_RUNNING) != 0;
    }
}

// Append to NETLINK.addr the IPv4 address that address message NLH adds or deletes.
// A message of another family, or with no IFA_LOCAL, is skipped.
static void NetlinkApplyAddr(lib_netio::Netlink &netlink, nlmsghdr *nlh) {
    ifaddrmsg *ifa = (ifaddrmsg*)NLMSG_DATA(nlh);
    int attrlen = IFA_PAYLOAD(nlh);
    for (rtattr *rta = IFA_RTA(ifa); RTA_OK(rta, attrlen); rta = RTA_NEXT(rta, attrlen)) {
        if (ifa->ifa_family == AF_INET && rta->rta_type == IFA_LOCAL && RTA_PAYLOAD(rta) == 4) {
            lib_netio::Addrstate &addrstate = addr_Alloc(netlink);
            addrstate.ipv4 = ietf::Ipv4(ntohl(*(u32*)RTA_DATA(rta)));
            addrstate.present = nlh->nlmsg_type == RTM_NEWADDR;
        }
    }
}
#endif

// Take one read of a netlink route socket into NETLINK.  Return TRUE when the
// read reported an overrun.  ERR is the read's errno, or 0 when BUF holds the
// datagram.
// Each link message in BUF appends its interface's state to NETLINK.link, and each
// address message its address's presence to NETLINK.addr.
// NLMSG_DONE ends the dump in flight.  NLMSG_ERROR ends it too, and EBUSY in it
// means the kernel ran another dump, so the dump is owed again.  ENOBUFS in ERR
// means the kernel dropped events, so a dump is owed.
bool lib_netio::NetlinkApplyRead(lib_netio::Netlink &netlink, int err, strptr buf) {
    bool overrun = err == ENOBUFS;
#ifdef __linux__
    int len = ch_N(buf);
    for (nlmsghdr *nlh = (nlmsghdr*)buf.elems; NLMSG_OK(nlh, len); nlh = NLMSG_NEXT(nlh, len)) {
        if (nlh->nlmsg_type == RTM_NEWLINK) {
            NetlinkApplyLink(netlink, nlh);
        } else if (nlh->nlmsg_type == RTM_NEWADDR || nlh->nlmsg_type == RTM_DELADDR) {
            NetlinkApplyAddr(netlink, nlh);
        } else if (nlh->nlmsg_type == NLMSG_DONE) {
            netlink.dump_inflight = false;
        } else if (nlh->nlmsg_type == NLMSG_ERROR) {
            nlmsgerr *nlerr = (nlmsgerr*)NLMSG_DATA(nlh);
            netlink.dump_inflight = false;
            netlink.dump_want = netlink.dump_want || nlerr->error == -EBUSY;
        }
    }
#else
    (void)buf;
#endif
    netlink.dump_want = netlink.dump_want || overrun;
    return overrun;
}

//------------------------------------------------------------------------------

// Send the link dump NETLINK owes on route socket FD, unless one is in flight.
// The owed dump waits for the in-flight dump's NLMSG_DONE, which NetlinkRead
// takes first.  A send the socket refuses leaves the dump owed.
void lib_netio::NetlinkDumpMaybe(lib_netio::Netlink &netlink, algo::Fildes fd) {
    if (netlink.dump_want && !netlink.dump_inflight) {
        bool sent = RequestLinkDump(fd);
        netlink.dump_want = !sent;
        netlink.dump_inflight = sent;
    }
}

//------------------------------------------------------------------------------

// Read every datagram waiting on non-blocking route socket FD into NETLINK, send
// the link dump NETLINK then owes, and return the number of overruns reported.
// NETLINK.link and NETLINK.addr hold this call's states only.
// An edge-triggered iohook wakes once for all waiting datagrams, so the reads go
// on until the socket is empty, past an overrun and past a signal.  BUF holds the
// largest datagram the kernel builds, since a cut datagram loses link messages.
u32 lib_netio::NetlinkRead(lib_netio::Netlink &netlink, algo::Fildes fd) {
    char buf[32768];
    u32 n_overrun(0);
    bool more(true);
    link_RemoveAll(netlink);
    addr_RemoveAll(netlink);
    while (more) {
        ssize_t n_read = read(fd.value, buf, sizeof buf);
        int err = n_read < 0 ? errno : 0;
        if (n_read > 0 || err == ENOBUFS) {
            strptr data(buf, n_read > 0 ? n_read : 0);
            if (NetlinkApplyRead(netlink, err, data)) {
                n_overrun++;
            }
        }
        more = n_read > 0 || err == ENOBUFS || err == EINTR;
    }
    NetlinkDumpMaybe(netlink, fd);
    return n_overrun;
}
