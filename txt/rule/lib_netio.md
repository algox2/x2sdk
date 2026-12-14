## lib_netio: the rules
<a href="#lib_netio-the-rules"></a>

`lib_netio` makes the socket calls that every network program here makes, and
takes a census of the host's sockets into `FDb.hostsock`.  Its rules are
`dev.llrule` rows (`llrule lib_netio`) and the comments of its source:
`cpp/lib_netio/hostsock.cpp` holds the census, and `Bind` in
`cpp/lib_netio/socket.cpp` states which listener refuses a bind.  `cpp/lib_netio/netstack.cpp`
builds the environment of a process on a user-space network stack: its library in LD_PRELOAD,
then its variables.

### Cost
<a href="#cost"></a>

A census copies the kernel's socket list and waits for no other process, so a
step may take one.  Its cost grows with the number of sockets on the host.
A gateway's port retry step that fires once a second and retries one port that is down
takes one census per second however many ports are down.  A port that is
live costs nothing.
