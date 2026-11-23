## lib_exec: Rules
<a href="#lib_exec-rules"></a>

lib_exec runs a graph of shell commands as child processes, with prerequisites and a
limit on how many run at once.  A tool that runs ssh commands on many hosts runs them through it.
Its rules are the comments of its source: the comment of `AbsoluteShell` in
`cpp/lib/lib_exec.cpp` states what environment a child inherits.
