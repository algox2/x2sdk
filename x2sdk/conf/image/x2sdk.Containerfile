# The x2sdk image: the SDK tree of the x2sdk-full tarball, with the server and
# x2ui releases in it, at /x2sdk, and what its bin/x2sdk-prereq installs.
# Build it in a directory that holds this file, as Containerfile, a CA bundle
# as ca.crt, such as /etc/ssl/certs/ca-certificates.crt, and the
# tarballs it names, downloaded from the release:
#     podman build --timestamp=$T --build-arg SOURCE_DATE_EPOCH=$T -t x2sdk .
# T is a time in unix seconds.  The build reads the Ubuntu package archive as it
# stood at T and stamps every file with T, so two builds with one T give one
# image.  x2sdk -image takes T from the commit of the release.
FROM docker.io/library/ubuntu:24.04@sha256:fe81560990fae86dc4743202b2cb4d3df98d0bcf949173cecef15ce1127ef852
ARG SOURCE_DATE_EPOCH
# the SDK is Apache, and the server binaries in it carry LICENSE-server.md
LABEL org.opencontainers.image.licenses="Apache-2.0 AND LicenseRef-AlgoX2-Evaluation-1.0"
RUN --mount=type=bind,source=x2sdk-full.tar.gz,target=/tmp/x2sdk-full.tar.gz \
    mkdir /x2sdk && tar -C /x2sdk -xzf /tmp/x2sdk-full.tar.gz
WORKDIR /x2sdk
# what bin/x2sdk-prereq installs.  AINST_TMP fixes the directory each package
# builds in, since a compiler writes it into the files.  The cleanup removes what a
# package writes at random for one host: the machine id, the snakeoil key and
# certificate, a temp path in the debconf cache, and the compile cache of npm.
RUN --mount=type=bind,source=ca.crt,target=/tmp/ca.crt \
    if [ -n "$SOURCE_DATE_EPOCH" ]; then cp -p /etc/apt/sources.list.d/ubuntu.sources /tmp/ubuntu.sources && sed -i "s#^URIs: .*#URIs: https://snapshot.ubuntu.com/ubuntu/$(date -u -d @$SOURCE_DATE_EPOCH +%Y%m%dT%H%M%SZ)/#" /etc/apt/sources.list.d/ubuntu.sources; fi \
 && printf 'Acquire::https::CaInfo "/tmp/ca.crt";\n' >/etc/apt/apt.conf.d/50cainfo \
 && AINST_CACHE=/tmp/ainst-cache AINST_TMP=/tmp/ainst PREREQ_LOG=/tmp/x2sdk-prereq.log bin/x2sdk-prereq \
 && rm -rf /tmp/ainst-cache /tmp/x2sdk-prereq.log /root/.cache /root/.npm \
 && if [ -f /tmp/ubuntu.sources ]; then mv /tmp/ubuntu.sources /etc/apt/sources.list.d/ubuntu.sources; fi \
 && rm -rf /etc/apt/apt.conf.d/50cainfo /var/lib/apt/lists/* /var/log/apt /var/log/dpkg.log /var/log/alternatives.log /var/cache/ldconfig/aux-cache /var/cache/debconf/*-old /var/lib/dpkg/*-old \
      /tmp/node-compile-cache /etc/machine-id /var/lib/dbus/machine-id /etc/ssl/private/ssl-cert-snakeoil.key /etc/ssl/certs/ssl-cert-snakeoil.pem \
 && find /etc/ssl/certs -xtype l -delete \
 && sed -i '/^ NEW = \/tmp\//d' /var/cache/debconf/config.dat
ENV PATH=bin:$PATH
CMD ["/bin/bash"]
