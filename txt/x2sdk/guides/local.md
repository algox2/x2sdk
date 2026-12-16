## Running X2 on your machine
<a href="#running-x2-on-your-machine"></a>

The [Quick Start](/txt/x2sdk/README.md#quick-start) starts the SDK image with
`x2sdk-start`, which picks docker or podman, reads the CPU's TSC rate and gives
docker the SDK's seccomp profile.  It prints the line it runs, and the comment
at the top of `x2sdk/bin/x2sdk-start` says why each
setting is there.  This guide covers what the script does not: the image's
layout, a Kubernetes pod, userprocs under Docker's seccomp profile, and X2 on a
Linux host without a container.

### The image
<a href="#the-image"></a>

The image holds the SDK, built, with the server binaries, and opens a shell in
the SDK tree with the tools on `PATH`.  Run them from the top of the tree:
`PATH` names `bin` relative to it, and the tools read `data` and `temp/x2dir`
from it.

### A Kubernetes pod
<a href="#a-kubernetes-pod"></a>

The kubelet pulls the image from ghcr.io with no login.  On a host whose
kubelet runs static pods, write the image's manifest into the kubelet's
manifest directory, and open a shell in the container that the kubelet starts.  The `tsc=` line reads the CPU's TSC rate the way `x2sdk-start`
does; on an arm64 host it is empty, and X2 needs none.

```bash
tsc=$(cat /sys/devices/system/cpu/cpu0/tsc_freq_khz 2>/dev/null ||
  sudo journalctl -k -b 0 --no-pager | grep -oP 'tsc: (Refined TSC clocksource calibration|Detected) \K[0-9.]+(?= MHz)' |
  tail -1 | awk '{printf "%d", $1*1000}')
sudo tee /etc/kubernetes/manifests/x2sdk.yaml > /dev/null <<EOF
apiVersion: v1
kind: Pod
metadata:
  name: x2sdk
spec:
  containers:
  - name: x2
    image: ghcr.io/algox2/x2sdk:latest
    stdin: true
    tty: true
    env: [{name: X2TSCFREQKHZ, value: "$tsc"}]
    securityContext: {seccompProfile: {type: Unconfined}}
    volumeMounts: [{name: shm, mountPath: /dev/shm}]
  volumes: [{name: shm, emptyDir: {medium: Memory, sizeLimit: 4Gi}}]
EOF
sudo crictl exec -it $(sudo crictl ps -q --name x2) bash
```

To run the nodes as pods on Amazon EKS, see
[Deploying a cluster on Amazon EKS](/txt/x2sdk/guides/deploy-eks.md).

### Userprocs in Docker
<a href="#userprocs-in-docker"></a>

A userproc is a program the cluster runs for you, such as a sample's reader.
X2 runs each one in a user and pid namespace of its own, so that every process
it starts dies with it.  Docker's default seccomp profile allows `unshare` only
to a container with `CAP_SYS_ADMIN`, so under it no userproc starts.  Each
node tests the namespaces at boot, and on a node that refuses them
`userproc -create` fails with the node and the remedy:

```
userproc: the node refuses the user and pid namespaces a userproc runs in; -detach runs it outside them  node:dev1.node-0  reaper:container  remedy:"run the container under a seccomp profile that allows unshare(CLONE_NEWUSER|CLONE_NEWPID)"
```

The tutorials and samples that need a userproc say so and link here.

`x2sdk-start` gives the container the
SDK's profile, `x2sdk/conf/x2-seccomp.json`.  It is
Docker's default profile with one more rule, which allows
`unshare(CLONE_NEWUSER|CLONE_NEWPID)` to any process and no other `unshare`.
Podman's default profile and a Linux host allow the call already, so they need
none of this.  `--security-opt seccomp=unconfined` also lets a userproc start,
by turning off every rule of the profile.

### Starting a local X2
<a href="#starting-a-local-x2"></a>

You can also run X2 on a Linux host without Docker.  Each GitHub release carries three tarballs per platform: `x2sdk`, this tree with its tools built, `x2-server`, the server's binaries and data, and `x2-ui`, the web UI.  Unpack the first two into one directory, the server's over the SDK's, and the directory is the tree the image holds, less the UI.  On a clean Ubuntu, `x2sup` starts only once `sudo bin/x2sdk-prereq` has installed the libraries it links:

```bash
curl -LO https://github.com/algox2/x2sdk/releases/download/v<version>/x2sdk-<version>.Linux-x86_64.tar.gz
curl -LO https://github.com/algox2/x2sdk/releases/download/v<version>/x2-server-<version>.Linux-x86_64.tar.gz
mkdir x2sdk && cd x2sdk
tar -xzf ../x2sdk-<version>.Linux-x86_64.tar.gz
tar -xzf ../x2-server-<version>.Linux-x86_64.tar.gz
export PATH=bin:$PATH
x2sup -temp -daemon
x2cli
```

On an ARM host, write `Linux-aarch64` for `Linux-x86_64`.  To measure a workload of your own on this instance, see [Measuring your own workload](/txt/x2sdk/guides/performance.md#measuring-your-own-workload).  To add the `x2-ui` tarball and serve the UI on a host, see [Serving the UI](/txt/x2sdk/guides/ui.md#on-a-linux-host).

The sample walk-throughs run their commands against an instance like this one. `samp_fleet -start` and `samp_exch -start` bring up their own; for the other samples, start one and point the tools at it with `X2INITDIR`:

```bash
export X2INITDIR=temp/sdk
x2sup -temp -daemon -proc:dev1.x2sup-0-0 </dev/null
```

Stop it when you are done:

```bash
kill -TERM $(cat $X2INITDIR/dev1.x2sup-0-0.pid)
```

### Verifying a release
<a href="#verifying-a-release"></a>

AlgoX2 signs each image on ghcr.io and the `SHA256SUMS` of each release with one
key.  Its public half is `x2sdk/conf/x2release.pub` in the SDK repository, and each
release's notes print it too.  Check what you downloaded with
[cosign](https://github.com/sigstore/cosign) 2.6 and that key:

```bash
cosign verify --key x2release.pub ghcr.io/algox2/x2-ui:<version>
cosign verify-blob --key x2release.pub --signature SHA256SUMS.sig SHA256SUMS
sha256sum -c SHA256SUMS
```

The first line checks an image; name each image you pull.  The second checks
the sums against their signature, a file of the release, and the third checks
the tarballs against the sums.
