## x2benchlaunch - Launcher of a bench worker's container on a bare-metal bench host
<a href="#x2benchlaunch"></a>

x2benchlaunch starts one x2bench worker in a container on a worker host.  The x2bench
orchestrator sends it over ssh to a host whose `atfdb.benchhost` row names an image
([container workers](/txt/exe/x2bench/README.md#container-workers)):

```bash
exec bin/x2benchlaunch -benchhost:<row> -wname:<worker> -worker:<command>
```

It reads the row from its release's `data/atfdb/benchhost.ssim` and replaces itself
with `sudo -n podman run --rm -i` of the worker, which:

- joins the namespace `netns`, the host's network for `netns:host`, runs
  under the slice `slice` on the CPUs `cpuset` and the memory node `mems`, and
  takes the podman options `runopt`;
- gets the uverbs device of each function whose PCI address `vfpci` lists,
  and `/dev/infiniband/rdma_cm`;
- gets the environment of the network stack `netstack`: its library in
  `LD_PRELOAD`, its `ssimfile:x2db.netstackvar` rows, then the
  `ssimfile:x2db.toponetstackvar` rows of topology `topo`.  x2sup gives the
  gateways the same rows, so one row sets a variable such as VMA's TCP timer
  at both ends;
- sees the release at its own path and runs the worker's command there,
  named after the worker, replacing a container of an earlier pool still
  exiting under that name.

The worker reads its stdin through podman, so it ends when the run does.  Its
stdout goes to the host journal (`journalctl CONTAINER_NAME=<worker>`), which
keeps a stack library's own prints off the run's output; its stderr stays on
the ssh session.  The worker runs as the account that owns the release, with the
capabilities the options add, so the instance check passes and the release stays
the account's.  That account needs passwordless sudo for `podman`.

x2benchlaunch runs on the host's operating system, outside any image, so it needs no
shared library beyond the C and C++ runtime: the host provides that runtime, sudo and
podman, and the worker image provides every library x2bench links.  The comptest
`x2.X2benchLaunch` checks the binary's needed libraries against that runtime set, which it
lists.

### Syntax
<a href="#syntax"></a>
```usage
x2benchlaunch: Launcher of a bench worker's container on a bare-metal bench host
Usage: x2benchlaunch [options]
    OPTION      TYPE    DFLT    COMMENT
    -in         string  "data"  Input directory or filename, - for stdin
    -benchhost  string  ""      Row of the release's atfdb.benchhost that describes the container
    -wname      string  ""      Proc id of the worker, the container's name (required)
    -worker     string  ""      Command line of the worker the container runs
    -dry_run                    Print the container's command and run nothing
    -verbose    flag            Verbosity level (0..255); alias -v; cumulative
    -debug      flag            Debug level (0..255); alias -d; cumulative
    -trace      string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                       Print help and exit; alias -h
    -version                    Print version and exit
    -signature                  Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input directory or filename, - for stdin
<a href="#-in"></a>

#### -benchhost -- Row of the release's atfdb.benchhost that describes the container
<a href="#-benchhost"></a>

A row the release lacks stops with `x2benchlaunch.nohost`, and a row with no image
with `x2benchlaunch.noimage`.

```bash
x2benchlaunch -benchhost:x2w@bench-1.example.com -wname:x2bench-749-4 -dry_run -worker:'bin/x2bench -wname:x2bench-749-4'
```

#### -wname -- Proc id of the worker, the container's name (required)
<a href="#-wname"></a>

podman starts the container under this name and replaces a running container of the
same name, so the option has no default: a launch without it stops with
`x2benchlaunch.nowname`.

#### -worker -- Command line of the worker the container runs
<a href="#-worker"></a>

#### -dry_run -- Print the container's command and run nothing
<a href="#-dry_run"></a>

Print the podman command as `x2benchlaunch.cmd  cmd:...` and exit 0, so you can read
what a host would run without sudo or podman.  Off the worker host a function's
uverbs device shows as `<uverbs of <pci>>`.
