# The x2-server image: the X2 server release alone, laid out as on an x2 node:
# the smallest image that runs x2sup.
# Build it in a directory that holds this file, as Containerfile, a CA bundle
# as ca.crt, such as /etc/ssl/certs/ca-certificates.crt, and the
# tarball x2-server.tar.gz, downloaded from the release:
#     podman build --timestamp=$T --build-arg SOURCE_DATE_EPOCH=$T -t x2-server .
# T is a time in unix seconds.  The build reads the Ubuntu package archive as it
# stood at T and stamps every file with T, so two builds with one T give one
# image.  x2sdk -image takes T from the commit of the release.
FROM docker.io/library/ubuntu:24.04@sha256:fe81560990fae86dc4743202b2cb4d3df98d0bcf949173cecef15ce1127ef852
ARG SOURCE_DATE_EPOCH
# the server binaries' license, which LICENSE-server.md in the release gives
LABEL org.opencontainers.image.licenses="LicenseRef-AlgoX2-Evaluation-1.0"
# what the release needs to run, as its bin/x2-server-prereq installs it, and the
# user x2usr, which owns the release as on an x2 node
RUN --mount=type=bind,source=x2-server.tar.gz,target=/tmp/x2-server.tar.gz \
    --mount=type=bind,source=ca.crt,target=/tmp/ca.crt \
    if [ -n "$SOURCE_DATE_EPOCH" ]; then cp -p /etc/apt/sources.list.d/ubuntu.sources /tmp/ubuntu.sources && sed -i "s#^URIs: .*#URIs: https://snapshot.ubuntu.com/ubuntu/$(date -u -d @$SOURCE_DATE_EPOCH +%Y%m%dT%H%M%SZ)/#" /etc/apt/sources.list.d/ubuntu.sources; fi \
 && printf 'Acquire::https::CaInfo "/tmp/ca.crt";\n' >/etc/apt/apt.conf.d/50cainfo \
 && tar -C /tmp -xzf /tmp/x2-server.tar.gz ./bin/x2-server-prereq \
 && /tmp/bin/x2-server-prereq \
 && rm -rf /tmp/bin \
 && if [ -f /tmp/ubuntu.sources ]; then mv /tmp/ubuntu.sources /etc/apt/sources.list.d/ubuntu.sources; fi \
 && rm -rf /etc/apt/apt.conf.d/50cainfo /var/lib/apt/lists/* /var/log/apt /var/log/dpkg.log /var/log/alternatives.log /var/cache/ldconfig/aux-cache /var/cache/debconf/*-old /var/lib/dpkg/*-old \
 && userdel -r ubuntu \
 && useradd -m -u 1000 -s /bin/bash x2usr
USER x2usr
# the release at ~/reldir/x2-server, and ~/release linked to it, as x2rel places a
# release on a node; its data/ links to x2/data, so x2sup -temp reads it
RUN --mount=type=bind,source=x2-server.tar.gz,target=/tmp/x2-server.tar.gz \
    mkdir -p /home/x2usr/reldir/x2-server \
 && tar -C /home/x2usr/reldir/x2-server -xzf /tmp/x2-server.tar.gz \
 && ln -s x2/data /home/x2usr/reldir/x2-server/data \
 && ln -s reldir/x2-server /home/x2usr/release
WORKDIR /home/x2usr/release
ENV PATH=bin:$PATH
CMD ["/bin/bash"]
