## ainst: Rules
<a href="#ainst-rules"></a>

`ainst` writes the bash that installs third-party software from the
`dev.extpkg` tables.  Its rules are `dev.llrule` rows (`llrule ainst`) and the
comments of `cpp/ainst`; [the README](/txt/exe/ainst/README.md) says what it
does and how to add a package.  What follows are the design decisions.

### The tool generates bash
<a href="#the-tool-generates-bash"></a>

An image build is one self-contained bash file that the image builder hands to
docker, and the image holds no checkout and no binary of this tree.  So a
package's description has to survive as text that runs somewhere else, later,
with none of this tree present, and a package function composes a script.  The
same generated program serves every driver (print, run, rpm, check), which
differ only in what they call and under which root.  The cost is two languages
per package: the C++ generator `ainst::extpkg_kcat`, whose name `amc` derives
from the table, and the bash function `inst_kcat` it emits.

### Only package names are compiled in
<a href="#only-package-names-are-compiled-in"></a>

`dev.extpkg` is a gstatic, because the package functions are bound to its rows;
every other table ainst reads is a finput.  A version, url or sha256 in
generated source would make a release bump rewrite `cpp/gen/ainst_gen.cpp` and
rebuild the tree for one row of data.  So the version is a table of its own,
`dev.extpkgver`, reached through `c_extpkgver` (`ainst.version`).

### Pinned tools replace the distribution's
<a href="#pinned-tools-replace-the-distribution-s"></a>

A comptest compares a client's output byte for byte, so Ubuntu's redis-cli and
Homebrew's fail one test differently.  java, jq, kcat, mosquitto, nginx, node,
redis and rsync are therefore pinned packages.  An upstream build lacks the
distribution's patches: upstream rsync 3.2.7 lacks the security fixes of 3.4,
and under Ubuntu's fortify its bundled popt aborts every `rsync --server`.

### ainst knows nothing about images
<a href="#ainst-knows-nothing-about-images"></a>

An image build decides which packages it installs and in what order, and the
image builder holds that in its own table.  `ainst` takes a selection and writes
the functions that install it, so it and its catalog stay in `dev`, where a
repository with no images still uses them.

### A package that stages nothing still packages
<a href="#a-package-that-stages-nothing-still-packages"></a>

docker and redpanda add a vendor apt repository and let apt do the rest, and
postgresql and certbot are close.  Their rpm carries an almost empty `%files`
and a `%post` that runs apt, which installs nothing useful on a distro that
reads rpms.  The alternative was a field saying "this one has no rpm" and a
special case in the packager; the staged tree already says what to package.

### -update substitutes the version
<a href="#-update-substitutes-the-version"></a>

A url could carry the version as a template that `-update` expands.  Every url
already carries the version literally, so substituting the new string for the
old gets the same answer with no template syntax and no second spelling.  The
substitution misses the check a template makes for free: a url that omits the
version.  So such a source reports `ainst.nosubst` and abandons the whole
package, because a package pinned to two releases installs neither.  `-update`
also refuses a package whose C++ spells the version itself: its script at the new
version then differs from its script at the pinned version with the version
replaced, while a version taken from the row with `GetExtpkgVersion` (kcat's
directory, spdk's `--branch`) moves with the row.  It refuses a release older than the pin (`edenhill/kcat` pins tag
1.7.1, and its newest marked release is 1.7.0).

### spdk is the only clone
<a href="#spdk-is-the-only-clone"></a>

Every other source build fetches a github archive of one revision, an artifact
with a sha256 and a stronger pin than a tag.  spdk's dependencies are git
submodules, which an archive leaves out, so it clones with `--branch`, and the
`install_script` citest checks that each clone names a revision.  Its fio
plugin compiles against the source tree the `fio` package keeps, since fio
refuses a plugin of another ioengine version; fio is a package of its own,
because one package pins one version.  The cost is an order: an image takes
fio before spdk, and `-check` fails spdk on a host without fio.

### A package compiles for its platform, never for the build host
<a href="#a-package-compiles-for-its-platform-never-for-the-build-host"></a>

Say a release host has AVX-512, and a customer runs the release on an AMD EPYC
of Zen 2.  SPDK's configure defaults to `--target-arch=native`, so SPDK and the
DPDK inside it compile for the release host's CPU.  A program that links them
then stops with SIGILL on the customer's host, and every test on the release
host passes.  So the spdk stage gives configure `--target-arch=x86-64-v2` on
x86_64, the SSE4.2 baseline that abt compiles the tree for.  DPDK still
compiles a few functions for AVX and AVX-512, with the extension in the
function's name, and calls them only after a CPU flag check.

An aarch64 build has the same defect.  On a Graviton4, DPDK compiles for
Neoverse V2 and SPDK's base64 for SVE, so the program stops at startup on a
Graviton2.  DPDK takes its ARM flags from its `platform` option, and SPDK sets
that option to `native` on a known core whatever configure says.  So the stage
adds `-Dplatform=generic` to the DPDK options line of SPDK's
`dpdkbuild/Makefile`, which compiles DPDK for `armv8-a+crc`, and gives SPDK
`--target-arch=armv8.2-a`, a subset of the Neoverse N1 that abt compiles the
tree for.  An SPDK release that moves that line stops the install with
`ainst.spdk_platform`.

A host that holds an SPDK from an older stage has spdk_tgt and the fio plugin,
so a probe that looks only for them keeps the old build.  So the stage writes
the pinned version to `/usr/local/share/spdk/ainst-baseline`, and the probe
asks for that version there.  An older install has no such file, and ainst
builds SPDK again.

### A payload is a file under conf/ainst
<a href="#a-payload-is-a-file-under-conf-ainst"></a>

An init script, a kernel module, a systemd unit or a Java source is shell, C or
yaml, and the source scanners read a raw string's lines as C++: the badline
check reported `hanging_else` in nginx's init script, and the baddecl check a
declaration in a kernel module.  So such a payload lives under
`conf/ainst/<inst>/`, and the generated script still carries its bytes.  A
one-line `sources.list` or a seven-line `dkms.conf` stays inline beside the
lines that use it.

### OFED is two packages
<a href="#ofed-is-two-packages"></a>

A host with a Mellanox card runs OFED's mlx5 and RDMA drivers in place of the
kernel's, and a container runs on its host's kernel and carries no driver.  So
`ofed` installs DOCA-OFED's user space, which every image takes, and
`ofed_kernel` the drivers DKMS builds, which only a host's image takes.  DKMS
leaves a kernel the drivers fail to compile for with no initramfs, so a host
that boots it panics; 6.8.0-147 removed `UDP_TUNNEL_NIC_INFO_MAY_SLEEP`, which
MLNX_OFED 24.10 uses unguarded.  So a host's kernel packages are held.

### Config and prerequisites
<a href="#config-and-prerequisites"></a>

- `ainst.config`: an empty output never replaces the live file.
- `ainst.prereq`: the `prereq_gen` citest and `checkclean` refuse a stale
  `bin/<package>-prereq`.
