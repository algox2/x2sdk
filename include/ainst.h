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
// Target: ainst (exe) -- Install third-party software described by dev.extpkg
// Exceptions: yes
// Header: include/ainst.h
//

#include "include/gen/ainst_gen.h"
#include "include/gen/ainst_gen.inl.h"

namespace ainst { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/ainst/ainst.cpp
    //

    // Select the installations, then do the one thing that the command line asked for.
    // Every action uses the same generated script: printed whole or as its function
    // library alone, run, run under a buildroot and packaged, or staged under scratch roots
    // to see which packages still build.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:ainst

    // -------------------------------------------------------------------
    // cpp/ainst/aws.cpp
    //

    // Install version 2 of the aws command line client.  The vendor's installer takes both
    // destinations as options, so it stages into a buildroot as it installs into a live
    // system.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_aws(ainst::FExtpkg &extpkg); // dev.extpkg:aws

    // -------------------------------------------------------------------
    // cpp/ainst/buildkit.cpp
    //

    // Install the buildkit daemon and its client, and the unit that runs the daemon.
    // buildkit is versioned by moby and nerdctl by containerd, so they are two packages,
    // each carrying one version.
    // The unit wants containerd and is PartOf it, so a containerd restart (the kubelet
    // routine does one) restarts buildkitd.  On a rebooted host containerd's first start
    // loses a race with loopback, and the retry five seconds later succeeds.  With Wants
    // that first failure leaves buildkit's own start job to run; Requires would fail it and
    // leave buildkit stopped.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_buildkit(ainst::FExtpkg &extpkg); // dev.extpkg:buildkit

    // -------------------------------------------------------------------
    // cpp/ainst/certbot.cpp
    //

    // Install certbot and its nginx plugin into a virtualenv of their own.  A virtualenv
    // records its creation path in every script it writes, so it cannot be built in a
    // buildroot and moved.  The whole installation is therefore a post step, and its rpm is
    // that scriptlet.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_certbot(ainst::FExtpkg &extpkg); // dev.extpkg:certbot

    // -------------------------------------------------------------------
    // cpp/ainst/chrome.cpp
    //

    // Install google chrome from the vendor apt repository.  The distro's chromium and
    // firefox on 24.04 are stub packages that pre-depend on snapd, which a container has no
    // daemon to run.  Chrome ships a real deb, and headless is a flag on it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_chrome(ainst::FExtpkg &extpkg); // dev.extpkg:chrome

    // -------------------------------------------------------------------
    // cpp/ainst/clickhouse.cpp
    //

    // Install the ClickHouse binary of the LTS release into $PREFIX/bin, with the server and
    // client names that select its mode, for the Langfuse trace store.  The binary is the
    // whole program; the omcli script of the clickhouse node writes its config and starts it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_clickhouse(ainst::FExtpkg &extpkg); // dev.extpkg:clickhouse

    // -------------------------------------------------------------------
    // cpp/ainst/confluent.cpp
    //

    // Install the Confluent Platform community release under /opt/confluent: Schema Registry
    // and the Avro console clients that the Kafka tests run against the gateway.  Each release
    // unpacks under its own versioned directory and a "current" symlink names the one in force.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_confluent(ainst::FExtpkg &extpkg); // dev.extpkg:confluent

    // -------------------------------------------------------------------
    // cpp/ainst/cosign.cpp
    //

    // Install cosign into $PREFIX/bin from the upstream release, which publishes
    // one static binary per platform.  A release host runs it to sign container
    // images and files with a key in a KMS, and to verify those signatures.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_cosign(ainst::FExtpkg &extpkg); // dev.extpkg:cosign

    // -------------------------------------------------------------------
    // cpp/ainst/docker.cpp
    //

    // Install the docker engine from the vendor's apt repository.  The vendor's script adds
    // one repository, so the key is an artifact with a sha256 and the sources.list line is
    // written directly.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_docker(ainst::FExtpkg &extpkg); // dev.extpkg:docker

    // -------------------------------------------------------------------
    // cpp/ainst/ena.cpp
    //

    // Install the ENA network driver from amzn-drivers, built with the PTP hardware clock.
    // An EC2 instance in a precision-time placement group reads the AWS reference clock
    // through its network adapter, which can stamp each received packet with it.  The
    // distribution kernel's driver reports no hardware stamp modes; the amzn-drivers release
    // adds them, and exposes the clock only when built with ENA_PHC_INCLUDE and loaded with
    // phc_enable=1.
    // dkms builds the module for every kernel and places it under updates/, ahead of the
    // kernel's own driver.  Rebuild the initramfs to carry the module and its option.  The
    // module takes effect at the next boot, because reloading here would drop the network.
    // The udev rule names the clock /dev/ptp_ena whatever index the kernel gives it.
    // The driver stamps packets only once SIOCSHWTSTAMP asks, and the request ends with the
    // interface.  A second udev rule sends it with hwstamp_ctl (linuxptp) as each ENA
    // interface appears, sorted after 80-net-setup-link.rules, which fixes the final name.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_ena(ainst::FExtpkg &extpkg); // dev.extpkg:ena

    // -------------------------------------------------------------------
    // cpp/ainst/fio.cpp
    //

    // Install fio, built from the release dev.extpkgver pins, and keep its configured
    // source tree at $PREFIX/src/fio.  SPDK's fio plugin compiles against fio's source, and
    // fio refuses a plugin whose ioengine interface version differs from its own.  So the
    // spdk package builds its plugin against this tree, and an image installs fio before
    // spdk.  Copy the tree after configure, which writes the config-host.h the plugin
    // includes, and before make, so it holds no object files.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_fio(ainst::FExtpkg &extpkg); // dev.extpkg:fio

    // -------------------------------------------------------------------
    // cpp/ainst/gcloud.cpp
    //

    // Install the Google Cloud command line, whose Application Default Credentials
    // let a person's tools sign in to Google as that person.  The release is a tarball of
    // one directory that bundles its own Python, installed whole under /usr/local
    // with gcloud linked onto the path.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_gcloud(ainst::FExtpkg &extpkg); // dev.extpkg:gcloud

    // -------------------------------------------------------------------
    // cpp/ainst/gitlab_runner.cpp
    //

    // Install gitlab-runner, the agent that runs this project's CI jobs.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_gitlab_runner(ainst::FExtpkg &extpkg); // dev.extpkg:gitlab_runner

    // -------------------------------------------------------------------
    // cpp/ainst/gitleaks.cpp
    //

    // Install gitleaks, the secret scanner that the secscan cijob runs.  The release
    // archive holds the binary at its top level, beside the license.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_gitleaks(ainst::FExtpkg &extpkg); // dev.extpkg:gitleaks

    // -------------------------------------------------------------------
    // cpp/ainst/glow.cpp
    //

    // Install glow, which renders markdown in a terminal.  The release archive wraps its
    // files in one directory named for the release and architecture
    // (glow_3.0.0_Linux_x86_64), and the glob reaches the binary inside it, so the script
    // spells neither and -update can move the version alone.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_glow(ainst::FExtpkg &extpkg); // dev.extpkg:glow

    // -------------------------------------------------------------------
    // cpp/ainst/go.cpp
    //

    // Install the go toolchain under /opt/go, with go and gofmt on the path.  Each release
    // unpacks into its own versioned directory and a "current" symlink names the one in
    // force, so an upgrade moves the symlink.  The links in /usr/local/bin need no GOROOT,
    // because go resolves the symlinks above its binary and reads the root off the path.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_go(ainst::FExtpkg &extpkg); // dev.extpkg:go

    // -------------------------------------------------------------------
    // cpp/ainst/golang_migrate.cpp
    //

    // Build the migrate cli of golang-migrate from the release source, with the clickhouse
    // driver, which the Langfuse web runs to apply its ClickHouse migrations.  The version
    // goes into the binary, so migrate -version answers the probe.  go build downloads the
    // module dependencies, into a cache it leaves writable so the scratch directory goes on exit.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_golang_migrate(ainst::FExtpkg &extpkg); // dev.extpkg:golang_migrate

    // -------------------------------------------------------------------
    // cpp/ainst/grpcurl.cpp
    //

    // Install grpcurl, a grpc client for the command line.  The release is a deb carrying
    // one binary, so unpack it instead of giving it to dpkg: the file lands under the
    // staging root either way, and no package manager's database is needed.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_grpcurl(ainst::FExtpkg &extpkg); // dev.extpkg:grpcurl

    // -------------------------------------------------------------------
    // cpp/ainst/helm.cpp
    //

    // Install helm into $PREFIX/bin, which a deploy to Amazon EKS runs to install a
    // controller chart and its CRD.  The release is a tarball holding one directory, named for the
    // system and architecture, with the binary in it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_helm(ainst::FExtpkg &extpkg); // dev.extpkg:helm

    // -------------------------------------------------------------------
    // cpp/ainst/java.cpp
    //

    // Install a Java development kit under /opt/java, point /opt/java/current at its home,
    // and put its java and javac on PATH.  The kit is Temurin's build of the OpenJDK release
    // the distribution ships, so Linux and macOS run the same one.  Kafka's tools need the
    // runtime, and the Java client and its tests need javac too.  A macOS kit's home is
    // Contents/Home, so /opt/java/current names the home on both, and
    // JAVA_HOME=/opt/java/current serves either.  A runtime-only install of the same
    // release (the -jre name) is removed with the kit's old copy, since nothing points at it
    // once current names the kit.
    //
    // On Linux /usr/bin/java and /usr/bin/javac are the distribution's alternatives links,
    // which a JDK deb also claims, and a build tool such as maven finds its javac through
    // them.  So the kit joins the alternatives at the lowest priority: it provides java and
    // javac where nothing else does, and a JDK that the host carries stays the default.  On
    // macOS $PREFIX is /usr/local, which no package manager owns, so the links are plain.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_java(ainst::FExtpkg &extpkg); // dev.extpkg:java

    // -------------------------------------------------------------------
    // cpp/ainst/jq.cpp
    //

    // Install jq into $PREFIX/bin from the upstream release, a static binary per system and
    // architecture.  It replaces the distribution's package, so Linux and macOS run the
    // same version.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_jq(ainst::FExtpkg &extpkg); // dev.extpkg:jq

    // -------------------------------------------------------------------
    // cpp/ainst/kafka.cpp
    //

    // Install the kafka broker under /opt/kafka, beside the jmx exporter it runs with.  Each
    // release unpacks under its own versioned directory and a "current" symlink names the
    // one in force, so an upgrade moves the symlink.  The directory and jar names come from
    // the files that the URLs end with, so an upgrade changes only the extpkgver and
    // extpkgsrc rows.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kafka(ainst::FExtpkg &extpkg); // dev.extpkg:kafka

    // -------------------------------------------------------------------
    // cpp/ainst/kafka_connectors.cpp
    //

    // Install the s3 and iceberg connectors that kafka connect loads from
    // /opt/kafka/plugins.  Iceberg reads its version from version.txt when present, and
    // otherwise derives one from the newest tag by bumping the minor and appending
    // -SNAPSHOT, so a tree at apache-iceberg-1.11.0 builds as 1.12.0-SNAPSHOT.  The apache
    // source release carries version.txt for that reason, and so does this.  Gradle builds
    // only the two outputs installed below, since a whole-tree build also format-checks and
    // tests every module and opens more files than a container build allows.  The build
    // writes git.properties into its jars from the .git directory, and a tarball has none,
    // so skip that task.  The iceberg tree and its version come from the file that the url
    // ends with, apache-iceberg-<version>.tar.gz.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kafka_connectors(ainst::FExtpkg &extpkg); // dev.extpkg:kafka_connectors

    // -------------------------------------------------------------------
    // cpp/ainst/kafkaui.cpp
    //

    // Install the kafka-ui web console and the account it runs as.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kafkaui(ainst::FExtpkg &extpkg); // dev.extpkg:kafkaui

    // -------------------------------------------------------------------
    // cpp/ainst/kcat.cpp
    //

    // Install kcat, a kafka producer and consumer for the command line.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kcat(ainst::FExtpkg &extpkg); // dev.extpkg:kcat

    // -------------------------------------------------------------------
    // cpp/ainst/kdi.cpp
    //

    // Install kafka-delta-ingest as /usr/bin/kdi, built from the commit its artifact names.
    // The project publishes no tag or release, so a commit is the only pin, and it is
    // stronger than a tag, which upstream can move.  Fetch the rust toolchain, use it, and
    // remove it, since nothing downstream wants cargo on the machine.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kdi(ainst::FExtpkg &extpkg); // dev.extpkg:kdi

    // -------------------------------------------------------------------
    // cpp/ainst/kubectl.cpp
    //

    // Install kubectl into $PREFIX/bin from the upstream release, a static binary per system
    // and architecture, which a deploy to Amazon EKS runs against the EKS cluster.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_kubectl(ainst::FExtpkg &extpkg); // dev.extpkg:kubectl

    // -------------------------------------------------------------------
    // cpp/ainst/langfuse.cpp
    //

    // Build the Langfuse web and worker from the release source, as that release's web and
    // worker Dockerfiles build them, and lay them out under /opt/langfuse/<version>: web/
    // holds the Next.js standalone server with the Prisma schema and the ClickHouse
    // migrations, which web/entrypoint.sh applies before it starts the server; worker/ holds
    // the production deploy of the worker.  /opt/langfuse/current names the version.
    // The build runs on the nodejs and rust packages (the worker's @langfuse/native addon), with
    // the pnpm the source's engines.pnpm names, put first on PATH, and turbo from the source's
    // own lockfile.  The web entrypoint runs the prisma and golang_migrate packages.  pnpm
    // install downloads the locked dependencies, as mvn does in the openmessaging build.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_langfuse(ainst::FExtpkg &extpkg); // dev.extpkg:langfuse

    // -------------------------------------------------------------------
    // cpp/ainst/librdkafka.cpp
    //

    // Install librdkafka, the C kafka client library, into $PREFIX.  On Linux remove the
    // distribution's copy, so nothing links against a second version.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_librdkafka(ainst::FExtpkg &extpkg); // dev.extpkg:librdkafka

    // -------------------------------------------------------------------
    // cpp/ainst/linux_tools.cpp
    //

    // Install cpupower and the other kernel tools for the running kernel.  The generic
    // metapackage linux-tools-generic tracks Ubuntu's newest generic kernel and moves
    // linux-image-generic with it, so on a host that runs another kernel (a vendor's HWE
    // kernel) it installs a second kernel, rebuilds every initramfs and dkms module, and
    // makes the next boot run a kernel nobody chose.  cpupower execs the tools of the
    // running kernel, so install that package.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_linux_tools(ainst::FExtpkg &extpkg); // dev.extpkg:linux_tools

    // -------------------------------------------------------------------
    // cpp/ainst/mc.cpp
    //

    // Install mc, the minio client.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_mc(ainst::FExtpkg &extpkg); // dev.extpkg:mc

    // -------------------------------------------------------------------
    // cpp/ainst/minio.cpp
    //

    // Install the minio object store server.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_minio(ainst::FExtpkg &extpkg); // dev.extpkg:minio

    // -------------------------------------------------------------------
    // cpp/ainst/mosquitto.cpp
    //

    // Install the mosquitto command-line clients into $PREFIX/bin, built from source with
    // TLS and a static libmosquitto, so they need no library at run time.  The broker is
    // left out.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_mosquitto(ainst::FExtpkg &extpkg); // dev.extpkg:mosquitto

    // -------------------------------------------------------------------
    // cpp/ainst/nats.cpp
    //

    // Install the nats command line client into $PREFIX/bin.  Unpack the Linux deb instead
    // of installing it, because dpkg-deb is present in every image this runs in while unzip
    // is not, and the package would land the binary in /usr/local/bin.  The macOS release
    // is a zip, which macOS unpacks itself.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_nats(ainst::FExtpkg &extpkg); // dev.extpkg:nats

    // -------------------------------------------------------------------
    // cpp/ainst/nats_server.cpp
    //

    // Install the nats-server broker into $PREFIX/bin from the upstream release: a deb on
    // Linux, a tarball on macOS.  Unpack the deb instead of installing it, because dpkg-deb
    // is present in every image this runs in while unzip is not, and the package also
    // carries a /usr/local/bin symlink of the binary.
    // natsusr owns the running broker: omcli reaches the node over ssh as that account, and
    // nats-server keeps its JetStream store under that home.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_nats_server(ainst::FExtpkg &extpkg); // dev.extpkg:nats_server

    // -------------------------------------------------------------------
    // cpp/ainst/nerdctl.cpp
    //

    // Install nerdctl, the containerd command line client.  The builder it drives is the
    // separate buildkit package, which every image installing nerdctl installs beside it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_nerdctl(ainst::FExtpkg &extpkg); // dev.extpkg:nerdctl

    // -------------------------------------------------------------------
    // cpp/ainst/nodejs.cpp
    //

    // Install node, npm and npx under /opt/node from the nodejs.org release, point
    // /opt/node/current at it, and link each command into $PREFIX/bin.  The release tarball
    // is the same build on Linux and macOS, so both run one version.  The post step removes
    // a Debian nodejs and nodesource's apt line and keyring, because the deb owns
    // /usr/bin/node, and an upgrade or an apt install that pulls nodejs in would put its own
    // node back over the link.  Purging the deb deletes the paths it owned, so a purge links
    // the commands again.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_nodejs(ainst::FExtpkg &extpkg); // dev.extpkg:nodejs

    // -------------------------------------------------------------------
    // cpp/ainst/oauth2_proxy.cpp
    //

    // Install oauth2-proxy, the reverse proxy nginx authenticates through.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_oauth2_proxy(ainst::FExtpkg &extpkg); // dev.extpkg:oauth2_proxy

    // -------------------------------------------------------------------
    // cpp/ainst/ofed.cpp
    //

    // Add NVIDIA's DOCA apt repository for the release that EXTPKG's dev.extpkgver row pins,
    // keyed by the keyring that EXTPKG's "key" source fetches and checks.  The repository
    // path carries the release, so the version reaches apt from the table alone; ofed and
    // ofed_kernel each pin it, and a host that installs both reads one repository when the
    // rows agree.  An aarch64 machine reads NVIDIA's arm64-sbsa tree, which publishes the
    // same packages.
    void AddDocaRepo(ainst::FExtpkg &extpkg);

    // Install the DOCA-OFED user space stack and xlio from NVIDIA's apt repository:
    // rdma-core, the verbs providers and tools, and libxlio.  Every image that talks to a
    // Mellanox card takes this package, containers included, since it carries no kernel
    // driver; a host that runs OFED's drivers adds ofed_kernel.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_ofed(ainst::FExtpkg &extpkg); // dev.extpkg:ofed

    // -------------------------------------------------------------------
    // cpp/ainst/ofed_kernel.cpp
    //

    // Install the DOCA-OFED kernel drivers on a host: mlx5, the RDMA core, srp, iser, xpmem
    // and the mft driver, built by DKMS for every kernel whose headers the host holds, with
    // the user space they are released with.  A container never takes this package, since it
    // runs on its host's kernel.  A host with a Mellanox HCA runs OFED's drivers, and a
    // kernel that the drivers do not build for fails this install, so a host's kernel moves
    // only to a release whose DOCA-OFED builds for it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_ofed_kernel(ainst::FExtpkg &extpkg); // dev.extpkg:ofed_kernel

    // -------------------------------------------------------------------
    // cpp/ainst/osv_scanner.cpp
    //

    // Install osv-scanner, the dependency scanner the secscan cijob runs.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_osv_scanner(ainst::FExtpkg &extpkg); // dev.extpkg:osv_scanner

    // -------------------------------------------------------------------
    // cpp/ainst/otelcol_contrib.cpp
    //

    // Install the OpenTelemetry Collector's contrib build into $PREFIX/bin; the release
    // tarball holds the one static binary, which a test starts with a config of its own.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_otelcol_contrib(ainst::FExtpkg &extpkg); // dev.extpkg:otelcol_contrib

    // -------------------------------------------------------------------
    // cpp/ainst/pnpm.cpp
    //

    // Install pnpm into $PREFIX with the npm of the nodejs package.  pnpm switches itself to
    // the version that each ts package's packageManager field names, so this copy only
    // bootstraps it.  npm writes outside any staging root, so run the install as a post step
    // on the target system.  An earlier install put pnpm under /usr/local on Linux too,
    // where it would stay first on PATH and answer the probe with its old version, so remove
    // that copy on a host whose prefix is elsewhere.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_pnpm(ainst::FExtpkg &extpkg); // dev.extpkg:pnpm

    // -------------------------------------------------------------------
    // cpp/ainst/postgresql.cpp
    //

    // Install the postgresql server and client, and the libpq headers that the tree builds
    // against.  Suppress the auto-created "main" cluster before the packages configure,
    // because postgresql-common runs initdb from its postinst otherwise.  libpq-dev carries
    // no version suffix: it tracks the distribution's libpq5, and cpp/ctxledger/pg.cpp
    // includes a header that ships in neither versioned package.  On macOS the same server
    // comes from Homebrew, as the mac image's postgresql@16 formula, so the install stops
    // there with a line that names it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_postgresql(ainst::FExtpkg &extpkg); // dev.extpkg:postgresql

    // -------------------------------------------------------------------
    // cpp/ainst/prisma.cpp
    //

    // Install the prisma cli into $PREFIX with the npm of the nodejs package; the Langfuse
    // web runs it to apply its Postgres migrations.  npm writes outside any staging root, so
    // the install is a post step on the target system, as the pnpm package's is.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_prisma(ainst::FExtpkg &extpkg); // dev.extpkg:prisma

    // -------------------------------------------------------------------
    // cpp/ainst/redis.cpp
    //

    // Install redis-cli and redis-benchmark into $PREFIX/bin, built from source with TLS.
    // The server is left out.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_redis(ainst::FExtpkg &extpkg); // dev.extpkg:redis

    // -------------------------------------------------------------------
    // cpp/ainst/redpanda.cpp
    //

    // Install the redpanda broker from the vendor's apt repository, which Google Artifact
    // Registry serves and signs.  The keyring and list keep the names of an earlier
    // repository, so staging over an older install replaces its source line.
    // The package's postinst runs /opt/redpanda/bin/rpk as user redpanda, so user
    // rdpusr, whose home is /opt/redpanda, is added after the install: useradd -m
    // on a missing home creates it mode 0750, which denies user redpanda the exec.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_redpanda(ainst::FExtpkg &extpkg); // dev.extpkg:redpanda

    // -------------------------------------------------------------------
    // cpp/ainst/rpm.cpp
    //

    // Assemble the script that packages every selected installation as an rpm.  Each stages
    // into a buildroot of its own and rpmbuild turns that directory into a package, so an
    // rpm carries the files that a live install would have placed: the same shell function
    // produced both, called under a different root.
    void WriteRpmScript(algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/ainst/rsync.cpp
    //

    // Install rsync into $PREFIX, built from source.  Leave out the optional checksum,
    // compression and OpenSSL libraries, so the build needs none of their headers and comes
    // out the same on every system.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_rsync(ainst::FExtpkg &extpkg); // dev.extpkg:rsync

    // -------------------------------------------------------------------
    // cpp/ainst/runsc.cpp
    //

    // Install gVisor's runsc under /opt/gvisor/<version> from the pinned release tarball,
    // with the gvisor-bin directory this release keeps beside the binary (runsc finds its
    // helpers there), point /opt/gvisor/current at it, and link runsc into $PREFIX/bin.
    // Sandbox hosts run it as root with cgroups.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_runsc(ainst::FExtpkg &extpkg); // dev.extpkg:runsc

    // -------------------------------------------------------------------
    // cpp/ainst/rust.cpp
    //

    // Install the rust toolchain under /opt/rust, with cargo, rustc, rustfmt and clippy on
    // the path, and the standard library for wasm32-unknown-unknown beside the host's, so
    // cargo builds a wasm module with no other tool.  Each release unpacks into its own
    // versioned directory and a "current" symlink names the one in force, so an upgrade
    // moves the symlink.  The links in /usr/local/bin need no wrapper, because a rust binary
    // reads its resolved path from /proc/self/exe and finds its toolchain above it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_rust(ainst::FExtpkg &extpkg); // dev.extpkg:rust

    // -------------------------------------------------------------------
    // cpp/ainst/script.cpp
    //

    // Shell-safe spelling of INST's own key, which names its generated functions
    // inst_<symbol>_stage, inst_<symbol>_post and inst_<symbol>.  The rpm driver names the
    // first from another file.
    algo::tempstr GetExtpkgSymbol(ainst::FExtpkg &extpkg);

    // The release PKG is pinned to, or 0 when nothing pins it.  The version lives in
    // dev.extpkgver and not beside the package name, because dev.extpkg is compiled into
    // this program, and a version bump would rewrite generated source and rebuild the tree
    // for one row of data.
    algo::strptr GetExtpkgVersion(ainst::FExtpkg &extpkg);

    // Shell expression for the quoted local path of artifact NAME of INST.  The download
    // step assigns the variable this names, so an install line reads bytes that already
    // matched their sha256.  One variable serves every architecture, since the download step
    // picks the row of the machine it runs on.  An artifact that the table lacks is fatal
    // here, because an empty path in the script fails much later without naming the
    // installation.
    algo::tempstr GetExtpkgsrcVar(ainst::FExtpkg &extpkg, algo::strptr name);

    // Return the first row of artifact NAME of INST, and stop the run when INST has no
    // artifact of that name.
    ainst::FExtpkgsrc &GetExtpkgsrc(ainst::FExtpkg &extpkg, algo::strptr name);

    // Return the file name that the URL of artifact NAME of INST ends with, such as
    // kafka_2.13-3.9.0.tgz.  An install line that names a file or the directory an archive
    // unpacks to takes it from here, so a new URL and sha256 row is the whole upgrade.
    algo::strptr GetExtpkgsrcFile(ainst::FExtpkg &extpkg, algo::strptr name);

    // Append one line to the part of INST that places files under the staging root, which an
    // rpm packages.  A line here writes through ainst_install, ainst_mkdir or ainst_root and
    // names no absolute destination.
    void AddStage(ainst::FExtpkg &extpkg, algo::strptr line);

    // Write the lines that place CONTENT at PATH under the staging root, through a quoted
    // heredoc so the shell expands nothing.
    void AddStageFile(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr content);

    // Write the lines that place the payload at SRC at PATH under the staging root.  A
    // payload longer than a line or two (an init script, a kernel module, a systemd unit)
    // lives under conf/ainst, because it is shell or C or yaml and a C++ translation unit is
    // the wrong home.  The generated script carries the bytes, so an image still gets one
    // self-contained program.
    void AddStageFileFrom(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr src);

    // Write the lines that place the payload at SRC at the shell path expression PATH.
    void AddStageTextFrom(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr src);

    // Write the lines that place CONTENT at the shell path expression PATH.  StageFile
    // writes what the installation installs; this writes what it builds from (a source file
    // replaced inside an unpacked tree), so it skips the staging root.  PATH is written as
    // given, so a caller that needs quoting supplies it.
    void AddStageText(ainst::FExtpkg &extpkg, algo::strptr path, algo::strptr content);

    // Append one line to the part of INST that acts on the live system: adding a user,
    // enabling a unit, refreshing the linker cache.  None of these can be staged into a
    // directory, and the rpm carries these lines as its %post.
    void AddPost(ainst::FExtpkg &extpkg, algo::strptr line);

    // Write the vocabulary that every generated install function is written against.  Set the
    // frontend once, so no apt call stops to ask.
    // Eight verbs carry it.  ainst_fetch answers with the path of one verified artifact;
    // ainst_noarch stops an install whose artifact has no build for the machine; ainst_tmpdir
    // answers with a fresh working directory; ainst_unpack answers with the directory an
    // archive unpacks into; ainst_install places a file under the staging root; ainst_write
    // writes one from stdin; ainst_mkdir creates a directory; ainst_root turns a destination
    // into a path under that root.  Applying $ROOT in those four lets one function serve a
    // live install and an rpm build.
    // Every working directory lives under $AINST_TMP, which the script removes on exit, so an
    // image layer ships no leftover tree.
    // INTRO, when given, is a comment block after the generator's note.  Both comments follow
    // the first command, because src_ed -hdr replaces every comment above it.
    // The raw string's delimiter is SH, because the shell text holds a parenthesis followed
    // by a quote, which would end a bare R"( string.  Each verb is declared
    // "function ainst_x {", because src_ed parses "ainst_x() {" as a C++ signature.
    void WritePreamble(algo::cstring &out, algo::strptr intro = "");

    // Write the fetch of every artifact of INST, one shell variable per artifact.  Nothing
    // else in the script reaches the network, so an installation's whole download and all its
    // sha256 checks are these lines.
    //
    // An artifact built for any machine has one row and one fetch.  An artifact built per
    // architecture has a row for each, keyed <name>.<arch>, and the fetch picks the row of
    // the machine that runs the script, so one script serves every architecture.  A machine
    // with no row of its own stops the install by name.  Mixing the two would let an
    // architecture nobody built for fetch another's bytes, so refuse a name whose rows
    // disagree.
    void WriteFetch(ainst::FExtpkg &extpkg, algo::cstring &out);

    // Compose EXTPKG's stage and post text from scratch with its install function, at the
    // version its dev.extpkgver row holds now.  A second call replaces the text of the first.
    void BuildExtpkg(ainst::FExtpkg &extpkg);

    // Write the preamble and the functions of every selected installation.  The result is a
    // library of shell functions that calls none of them, and both the driver that runs an
    // install and the one that builds an rpm start from it, differing in what they call and
    // under which root.  INTRO is the preamble's opening comment.  Compose the stage and post
    // text from scratch each time, since -prereq writes one script per package and two
    // packages may name the same installation.
    void WriteFunc(algo::cstring &out, algo::strptr intro = "");

    // Assemble the script that performs every selected installation, in table order, with the
    // functions first and the calls last.
    void WriteScript(algo::cstring &out);

    // Return the files that the packages this tree installs ship, one per line: the output
    // of apm -installed -t -showfile.  apm runs only when a dev.pkgupstream row says
    // install:Y, so a tree that installs nothing gets an empty list.
    tempstr GetInstalledFiles();

    // Write bin/<package>-prereq for each open-source package, and print one ainst.prereq row
    // per file.  An open-source package is one that a developer clones on its own, without
    // this tree and so without ainst.  The package carries the file, and the developer runs
    // it to prepare a machine.  The package's dev.pkgextpkg rows add third-party packages to
    // its script.  The header of the file that the script replaces stays after the shebang.
    // A script that a package this tree installs ships stays as shipped: the tree from which
    // the package comes holds the installers it lists (GetInstalledFiles).
    void WritePrereq();

    // Assemble the script that stages every selected installation under a scratch root of its
    // own and reports which ones fail.  A stage fetches the artifacts, checks their sha256 and
    // builds, and writes only under $ROOT, so the check exercises everything that an install
    // depends on from outside while touching nothing on the host.  Each stage runs in a
    // subshell with its own errexit and scratch directory, removed once the package is
    // reported, so one failure ends that package alone and a large build does not hold its
    // disk for the rest of the run.  The driver prints one ainst.check line per package and
    // the log tail of a failure, and exits non-zero when any package failed.
    void WriteCheckScript(algo::cstring &out);

    // -------------------------------------------------------------------
    // cpp/ainst/shfmt.cpp
    //

    // Install shfmt, the shell formatter bin/bash-indent drives.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_shfmt(ainst::FExtpkg &extpkg); // dev.extpkg:shfmt

    // -------------------------------------------------------------------
    // cpp/ainst/spark.cpp
    //

    // Set up the spark account's home and add the jars that the image reads and writes s3 and
    // delta through.  Each jar keeps the file name its url ends with, behind the group prefix
    // that spark's own jar names carry.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_spark(ainst::FExtpkg &extpkg); // dev.extpkg:spark

    // -------------------------------------------------------------------
    // cpp/ainst/spdk.cpp
    //

    // Install the storage performance development kit, built from the release dev.extpkgver
    // pins, so -update moves the clone with the version it records.  This is the one
    // installation that clones instead of fetching an artifact, because spdk carries its
    // dependencies as git submodules, and a github release tarball carries none of them.  The
    // build dependencies (libaio-dev, libcunit1-dev, libnuma-dev, libssl-dev, uuid-dev, meson,
    // python3-pyelftools) are debs of the image that names this package, as for nginx and vma.
    // The clone and its build tree, two gigabytes, live in a scratch directory that goes when
    // the script exits.
    //
    // The build includes SPDK's fio plugins, which make install places in /usr/local/lib/fio:
    // spdk_nvme, the ioengine that drives a drive, and spdk_bdev.  The plugins compile against
    // the fio source tree that the fio package keeps at $PREFIX/src/fio, so fio installs first,
    // and the script stops with ainst.nofio when that tree is missing.  Look for the tree under
    // the staging root first, where an install of both packages under one -root put it, and on
    // the live system second, where an rpm of fio put it.
    //
    // Say a release machine has AVX-512, and a customer's host is an AMD EPYC of Zen 2,
    // which has none.  SPDK's configure targets the CPU that builds it unless told
    // otherwise, so SPDK and the DPDK inside it would carry AVX-512 into every binary that
    // links them, and such a binary would stop with SIGILL on the customer's host.  A
    // binary's instruction set is a property of the platform it ships for, never of the
    // machine that built it.  So an x86_64 build targets x86-64-v2, the SSE4.2 baseline that
    // abt compiles the tree for.  DPDK still compiles a few handlers for AVX and AVX-512, and
    // picks them at run time only on a CPU that has them.
    //
    // An aarch64 build has the same defect in a second form.  A build on a Graviton4 compiles
    // DPDK for Neoverse V2 and SPDK's base64 for SVE, and the program then stops with SIGILL
    // at startup on a Graviton2.  DPDK takes its ARM compiler flags from its platform option,
    // which SPDK sets to native on a known core whatever configure says.  So the stage adds
    // -Dplatform=generic to SPDK's DPDK options, and gives SPDK armv8.2-a, a subset of the
    // Neoverse N1 that abt compiles the tree for.  The edit names the line it changes, and a
    // release of SPDK that moves the line stops the install.
    //
    // Say a build host has an SPDK that an older stage compiled for the host's CPU.  spdk_tgt
    // and the fio plugin are there, so a probe that looks for them skips the step, and the
    // host keeps the old build.  So the stage writes the pinned version to
    // /usr/local/share/spdk/ainst-baseline, and the probe asks for that version there.  An
    // install from an older stage, or of an older pin, has no such file, and ainst builds
    // SPDK again.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_spdk(ainst::FExtpkg &extpkg); // dev.extpkg:spdk

    // -------------------------------------------------------------------
    // cpp/ainst/ssm_plugin.cpp
    //

    // Install the aws session-manager-plugin, which "aws ssm start-session" drives.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_ssm_plugin(ainst::FExtpkg &extpkg); // dev.extpkg:ssm_plugin

    // -------------------------------------------------------------------
    // cpp/ainst/tla.cpp
    //

    // Install the TLA+ tools jar as /opt/tla/tla2tools-<version>.jar and point
    // /opt/tla/tla2tools.jar at it, so atla finds the pinned release at one path and the probe
    // tells one release from another.  The jar runs on the runtime of the java package.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_tla(ainst::FExtpkg &extpkg); // dev.extpkg:tla

    // -------------------------------------------------------------------
    // cpp/ainst/toxiproxy.cpp
    //

    // Install toxiproxy-server, the fault proxy, and toxiproxy-cli, which adds and removes its
    // toxics, from the release tarball.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_toxiproxy(ainst::FExtpkg &extpkg); // dev.extpkg:toxiproxy

    // -------------------------------------------------------------------
    // cpp/ainst/tsc_freq_khz.cpp
    //

    // Install the tsc_freq_khz kernel module, which exports the kernel's boot-calibrated TSC
    // rate.  Stock kernels never expose tsc_khz, and an EC2 instance has no cpufreq sysfs, so
    // without this module userspace has no authoritative rate and algo::CpuHz guesses.
    // The source is vendored verbatim from the archived trailofbits/tsc_freq_khz (GPL-2.0,
    // commit f71e4ad, 2019-09-24).  dkms rebuilds it for every future kernel and modules-load.d
    // loads it at boot.
    // The Makefile recipes use the one-line "target: ; command" form, which make accepts
    // without a leading TAB, because a TAB would not survive this repo's indent pass.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_tsc_freq_khz(ainst::FExtpkg &extpkg); // dev.extpkg:tsc_freq_khz

    // -------------------------------------------------------------------
    // cpp/ainst/update.cpp
    //

    // Read the newest release of PKG from github, and record it as PKG's newver.  Ask the
    // releases endpoint first, because a release is what a maintainer declares current.  A
    // repository that publishes none answers 404, and then the tags endpoint supplies the
    // newest tag, ordered by version and not by github's order.
    //     (user-implemented function, prototype is in amc-generated header)
    // void upstreamtype_github(ainst::FExtpkg &extpkg); // dev.upstreamtype:github

    // Look for a newer release of every selected package, and record what is found.  Write
    // each package as it goes, so an interrupted run leaves the packages it moved correctly
    // pinned.  With -pin, ask no upstream: move the one package whose source names the local
    // tarball (PinExtpkg).
    void UpdateExtpkg();

    // -------------------------------------------------------------------
    // cpp/ainst/vfio_noiommu.cpp
    //

    // Let vfio hand a device to a userspace driver on a machine with no IOMMU.  SPDK drives
    // an NVMe drive, and DPDK a network adapter, through vfio-pci, and vfio refuses a device
    // that no IOMMU isolates.  A virtualized EC2 instance has no IOMMU, so vfio-pci binds
    // nothing there until no-IOMMU mode is on.  The mode gives the userspace driver DMA to all
    // of memory, which adds nothing to a process that already runs as root.  The option takes
    // effect whenever vfio loads, and vfio-pci loads at boot, so the mode is on before
    // anything binds a device.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_vfio_noiommu(ainst::FExtpkg &extpkg); // dev.extpkg:vfio_noiommu

    // -------------------------------------------------------------------
    // cpp/ainst/vma.cpp
    //

    // Install mellanox libvma, built from the release tag that its artifact url names.  The
    // script this replaced fetched refs/heads/master.zip, which names a different tree every
    // day; 9.8.84 is the newest upstream release and is newer than the OFED beside it.
    // conf/ainst/vma/scan-once.patch makes VMA's startup scan of the interfaces dump the
    // links once: stock VMA dumped every link about ten times per interface
    // (check_bond_device_exist, getifaddrs), and on a host with mlx5 representors each
    // dump reads firmware counters under the rtnl lock, so one VMA startup on a bench host
    // with 59 links took 5.7 s, and 0.6 s with the patch.  git applies it, since an image
    // carries git and lacks patch; the ceiling stops git at the source tree, since inside
    // a checkout (AINST_TMP under one) git apply skips every path outside the checkout's
    // top and exits 0.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_vma(ainst::FExtpkg &extpkg); // dev.extpkg:vma

    // -------------------------------------------------------------------
    // cpp/ainst/workerd.cpp
    //

    // Install Cloudflare's workerd binary from the pinned npm package of the platform build,
    // laid out as the worker runner looks for it: <dir>/node_modules/workerd/bin/workerd,
    // where <dir> is /opt/workerd/<version>, with /opt/workerd/current pointing at it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_workerd(ainst::FExtpkg &extpkg); // dev.extpkg:workerd

    // -------------------------------------------------------------------
    // cpp/ainst/wstunnel.cpp
    //

    // Install wstunnel, which carries a tcp connection over a websocket.
    //     (user-implemented function, prototype is in amc-generated header)
    // void extpkg_wstunnel(ainst::FExtpkg &extpkg); // dev.extpkg:wstunnel
}
