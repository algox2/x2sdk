// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Header: include/lib_netio.h
//

#include "include/gen/lib_netio_gen.h"
#include "include/gen/lib_netio_gen.inl.h"

#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netdb.h>

namespace lib_netio { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_netio/hostsock.cpp
    //

    // Read every tcp and udp socket of the caller's network namespace, of every user
    // and in every state, into lib_netio.FDb.hostsock, replacing its rows.  Linux
    // reads /proc/net/tcp, /proc/net/udp and their v6 companions; macOS reads the
    // net.inet.tcp.pcblist64 and net.inet.udp.pcblist64 sysctls.  Where neither
    // source reads, the table is left empty, and every reader then proceeds as though
    // the host held no socket.  A process in a container sees the container's sockets.
    // The call copies the kernel's socket list and waits for no other process, so a
    // step may make it.  Its cost grows with the socket count.
    void ReadHostSock();

    // -------------------------------------------------------------------
    // cpp/lib_netio/netlink.cpp
    //

    // Bind netlink route socket SOCK to the link and IPv4 address groups, so the kernel
    // sends it every interface change and every address added or deleted.  Return TRUE
    // when bound.
    bool BindNetlink(algo::Fildes sock);

    // Send a request for a dump of every link on netlink socket SOCK.  Return TRUE
    // when the whole request went out.  An unconnected netlink socket sends to the
    // kernel.
    bool RequestLinkDump(algo::Fildes sock);

    // Take one read of a netlink route socket into NETLINK.  Return TRUE when the
    // read reported an overrun.  ERR is the read's errno, or 0 when BUF holds the
    // datagram.
    // Each link message in BUF appends its interface's state to NETLINK.link, and each
    // address message its address's presence to NETLINK.addr.
    // NLMSG_DONE ends the dump in flight.  NLMSG_ERROR ends it too, and EBUSY in it
    // means the kernel ran another dump, so the dump is owed again.  ENOBUFS in ERR
    // means the kernel dropped events, so a dump is owed.
    bool NetlinkApplyRead(lib_netio::Netlink &netlink, int err, strptr buf);

    // Send the link dump NETLINK owes on route socket FD, unless one is in flight.
    // The owed dump waits for the in-flight dump's NLMSG_DONE, which NetlinkRead
    // takes first.  A send the socket refuses leaves the dump owed.
    void NetlinkDumpMaybe(lib_netio::Netlink &netlink, algo::Fildes fd);

    // Read every datagram waiting on non-blocking route socket FD into NETLINK, send
    // the link dump NETLINK then owes, and return the number of overruns reported.
    // NETLINK.link and NETLINK.addr hold this call's states only.
    // An edge-triggered iohook wakes once for all waiting datagrams, so the reads go
    // on until the socket is empty, past an overrun and past a signal.  BUF holds the
    // largest datagram the kernel builds, since a cut datagram loses link messages.
    u32 NetlinkRead(lib_netio::Netlink &netlink, algo::Fildes fd);

    // -------------------------------------------------------------------
    // cpp/lib_netio/netstack.cpp
    //

    // Set NAME to VALUE in ENV, the environment of a process on a network stack, replacing an
    // earlier value of the same name in place, so a caller that sets a general value and then
    // a more specific one ends with the specific one.
    void NetstackEnvSet(algo::Tuple &env, algo::strptr name, algo::strptr value);

    // Begin ENV, the environment of a process on a network stack, with LD_PRELOAD as
    // INHERITED_PRELOAD followed by PRELOAD, the stack's library.  A stack
    // with no library sets nothing, and the process keeps the LD_PRELOAD it inherits.  Variables
    // follow through NetstackEnvSet.
    void NetstackEnvPreload(algo::Tuple &env, algo::strptr inherited_preload, algo::strptr preload);

    // Set THREADCPUVAR, the variable a stack reads for the CPUs of its internal thread (the
    // threadcpuvar of its netstack row), to CPUS in ENV as a CPU list (8-11,20), which VMA and
    // XLIO read.  A stack with no such variable or an empty CPUS sets nothing, and the thread
    // keeps the mask of the thread that starts it.
    void NetstackEnvThreadCpu(algo::Tuple &env, algo::strptr threadcpuvar, algo::I32RangeAry &cpus);

    // -------------------------------------------------------------------
    // cpp/lib_netio/socket.cpp
    //

    // True when PATH fits a unix-domain socket address.  A longer PATH is refused by
    // SockaddrUn with ENAMETOOLONG on every try, so a caller that retries a failed
    // bind asks this first and reports the path once.
    bool SockPathFitsQ(algo::strptr path);

    // Create TCP socket, close-on-exec.  A descriptor that survives exec keeps its
    // port bound for the exec'd program's whole life, so the port reads as in use
    // with no owner.  A child meant to receive a socket gets it as a standard
    // stream, which exec preserves.
    algo::Fildes CreateTcpSocket();

    // Return TRUE when the stream socket FD has nothing more to deliver from a peer that is gone:
    // poll reports a hangup or an error, and no byte waits unread.  A peer that writes its last
    // requests and then closes or resets leaves those bytes queued here, and the reader still owes
    // them their answers, so the socket reads as gone only once they are read.  The poll asks for
    // input, since macOS reports the hangup of a unix socket only to a poll that asks for it.
    bool SockGoneQ(algo::Fildes fd);

    // Create UDP socket, close-on-exec (see CreateTcpSocket)
    algo::Fildes CreateUdpSocket();

    // Create a unix-domain stream socket, close-on-exec (see CreateTcpSocket),
    // addressed by a host path (BindUnix, ConnectUnix).
    algo::Fildes CreateUnixSocket();

    // Create Netlink socket, close-on-exec (see CreateTcpSocket).  Linux only;
    // elsewhere the socket is invalid and errno is ENOTSUP.
    algo::Fildes CreateNetlinkSocket();

    // Bind SOCK to the v4 address and port of IPPORT.  Return TRUE when the bind
    // lands; on failure errno names the cause.
    // A tcp SOCK is refused with EADDRINUSE when another socket already listens on
    // the port at an overlapping address.  Linux refuses such a bind even with
    // SO_REUSEADDR; macOS lets a wildcard bind land beside a 127.0.0.1 listener (VS
    // Code's port forwarding), and a client dialing 127.0.0.1 then waits forever.  So
    // Bind reads the host socket census and refuses the overlap itself.
    // The census counts LISTEN alone, so a TIME_WAIT or FIN_WAIT leftover never
    // refuses the bind.  A v6 listener does not either, because the census cannot
    // tell a v6-only socket and Linux accepts a v4 bind beside one.
    // IPPORT with port 0 asks the kernel for a free port and skips the census.
    bool Bind(algo::Fildes sock, ietf::Ipport ipport);

    // Wrapper for bind() -- strptr
    bool Bind(algo::Fildes sock, strptr addr);

    // Bind unix-domain socket SOCK to the socket file PATH.  Return TRUE when bound.
    // A socket file outlives its process, so the predecessor's file is removed
    // first.  On failure errno is set, ENAMETOOLONG when PATH does not fit.
    bool BindUnix(algo::Fildes sock, strptr path);

    // Wrapper for listen() -- strptr
    bool Listen(algo::Fildes sock, int backlog);

    // Wrapper for connect() -- ipport
    bool Connect(algo::Fildes sock, ietf::Ipport ipport);

    // Connect SOCK to ADDR, an ip:port.  Return TRUE when the connect completed.  An
    // ADDR that is no ip:port fails with errno EINVAL; any other failure leaves the
    // errno of connect().
    bool Connect(algo::Fildes sock, strptr addr);

    // Connect unix-domain socket SOCK to the socket file PATH.  Return TRUE when the
    // connect completed; a non-blocking connect to a listening file completes at
    // once.  On failure errno is set, ENOENT when nothing has bound PATH.
    bool ConnectUnix(algo::Fildes sock, strptr path);

    // True when a TCP connection to IPPORT completes within MSEC milliseconds.
    // A host with nothing bound to the port refuses at once with an RST, but a host
    // whose network is down or firewalled leaves the SYN unanswered while the kernel
    // retries for minutes, and a booting host shows both in turn.  So the connect is
    // non-blocking and the socket is polled for writability until the deadline.  A
    // deadline of 0 answers only for a handshake the connect completes by itself,
    // which Linux does over loopback and macOS does not, so a polling caller passes a
    // deadline per probe.
    bool TcpUpQ(ietf::Ipport ipport, int msec);

    // Accept a remote connection on LISTEN_SOCK.  Return the connection socket and
    // fill IPPORT with the client address and port, zero for a unix-domain client.
    // accept does not inherit close-on-exec (see CreateTcpSocket), so it is set again.
    algo::Fildes Accept(algo::Fildes listen_sock, ietf::Ipport &ipport);

    // Get socket error -- getsockopt(SO_ERROR); on getsockopt failure, return errno
    int GetSocketError(algo::Fildes sock);

    // Wrapper for setsockopt(SO_REUSEADDR)
    bool SetReuseAddress(algo::Fildes sock, bool value = true);

    // Wrapper for setsockopt(TCP_NODELAY)
    bool SetTcpNoDelay(algo::Fildes sock, bool value = true);

    // Wrapper for setsockopt(SO_LINGER) - timeout in seconds to drain output buffers before close().
    // set 0 to drop connection with RST.
    bool SetLinger(algo::Fildes sock, algo::UnixDiff timeout = algo::UnixDiff());

    // Set TCP keepalive
    bool SetTcpKeepalive(algo::Fildes sock, bool on = true, algo::UnixDiff idle = algo::UnixDiff(2), algo::UnixDiff interval = algo::UnixDiff(2), int max_probes = 5);

    // Set send buffer size -- setsockopt(SO_SNDBUF)
    bool SetSendBufferSize(algo::Fildes sock, int size);

    // Set receive buffer size -- setsockopt(SO_RCVBUF)
    bool SetReceiveBufferSize(algo::Fildes sock, int size);

    // Set multicast loop (enabled by defult)
    bool SetMulticastLoop(algo::Fildes sock, bool loop);

    // Set multicast TTL
    // TTL     Scope
    // 0    Restricted to the same host. Won't be output by any interface.
    // 1    Restricted to the same subnet. Won't be forwarded by a router. This is the default.
    // <32    Restricted to the same site, organization or department.
    // <64    Restricted to the same region.
    // <128    Restricted to the same continent.
    // <255    Unrestricted in scope. Global.
    bool SetMulticastTtl(algo::Fildes sock, u8 ttl);

    // Join or leave multicast group (on the interface basis!)
    bool SetMulticastMembership(algo::Fildes sock, ietf::Ipv4 group, ietf::Ipv4 interface, bool membership);

    // Set multicast send interface (default specified by system administrator)
    bool SetMulticastInterface(algo::Fildes sock, ietf::Ipv4 interface);

    // Get local ip/port of SOCK into IPPORT -- getsockname(); zero for a unix-domain
    // socket.  Return TRUE when the call succeeded.
    bool GetIpportLocal(algo::Fildes sock, ietf::Ipport &ipport);

    // Get remote ip/port of SOCK into IPPORT -- getpeername(); zero for a unix-domain
    // socket.  Return TRUE when the call succeeded.
    bool GetIpportRemote(algo::Fildes sock, ietf::Ipport &ipport);

    // get list of interface names as space-separated string
    tempstr GetInterfaces(algo::Fildes sock);

    // Return the list of IPs of HOSTNAME as a space-separated string.
    tempstr GetHostAddr(strptr hostname);

    // ioctl with ifreq
    bool Ioctl(algo::Fildes sock, strptr name, u32 request, ifreq &ifr);

    // get hardware address for intrface
    bool GetHwAddrFamily(algo::Fildes sock, strptr name, sa_family_t &result);

    // get ip address of interface
    bool GetIpv4(algo::Fildes sock, strptr name, ietf::Ipv4 &result);

    // get link MTU (bytes) of interface NAME; RESULT is 0 on failure
    bool GetMtu(algo::Fildes sock, strptr name, int &result);

    // find interface name for known ip
    tempstr FindInterfaceByIpv4(algo::Fildes sock, ietf::Ipv4 &ip);

    // Resolve ADDR, a host with an optional :port (port 0 without one), into RESULT; return FALSE
    // when the host does not resolve, with RESULT 0.0.0.0 and ADDR's port.  Only an empty host or
    // the literal 0.0.0.0 resolves to 0.0.0.0, the local host: a name the resolver maps there fails.
    bool ResolveMaybe(algo::strptr addr, ietf::Ipport &result);

    // Wrapper for sendto -- Ipport
    bool Sendto(algo::Fildes sock, u8 *buf, u32 len, ietf::Ipport ipport);

    // Send the datagram BUF (LEN bytes) to N destinations DST with as few syscalls
    // as possible: sendmmsg() on Linux, one sendto() each elsewhere.  This is the
    // unicast replacement for a multicast send.  Return the number of datagrams the
    // kernel accepted; a short count means the send buffer filled and is not retried.
    int SendtoMulti(algo::Fildes sock, u8 *buf, u32 len, ietf::Ipport *dst, int n);

    // -------------------------------------------------------------------
    // include/lib_netio.inl.h
    //
    inline bool MulticastQ(ietf::Ipv4 addr);

    // Wrapper for setsockopt
    template<typename T> bool SetSocketOption(algo::Fildes sock, int level, int option, const T &value);

    // TRUE when the gateway spec GW names a unix-domain socket file: a path, which
    // a host:port form never contains a slash to be mistaken for.
    inline bool GwPathQ(algo::strptr gw);
}
