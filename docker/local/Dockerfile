# Local-only Dockerfile for running the freshly-built transmission-daemon.
# Build context is the repo root, so the COPY paths reference build/ and web/.
#
#   docker build -f docker/local/Dockerfile -t transmission:local .

FROM debian:bookworm-slim

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        ca-certificates \
        libcurl3-gnutls \
        libdeflate0 \
        libssl3 \
 && rm -rf /var/lib/apt/lists/*

COPY build/daemon/transmission-daemon /usr/bin/transmission-daemon
COPY web/public_html /usr/share/transmission/web

ENV TRANSMISSION_WEB_HOME=/usr/share/transmission/web

# Match the existing on-disk ownership (drift uid/gid on the host).
RUN groupadd -g 1002 transmission \
 && useradd  -u 1001 -g 1002 -M -d /config -s /usr/sbin/nologin transmission

EXPOSE 9091/tcp 51413/tcp 51413/udp

USER 1001:1002

ENTRYPOINT ["/usr/bin/transmission-daemon", \
            "--foreground", \
            "--config-dir", "/config", \
            "--log-level", "info"]
