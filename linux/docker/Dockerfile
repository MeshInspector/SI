# SmileInspector runtime images (Ubuntu 24.04), two from one build.
#
# Runs a *prebuilt* Linux build of SmileInspector. It does NOT build from
# source - build first on a Linux host (see linux/README.md), then bake the
# resulting bin/ directory into an image.
#
# Two targets share one base stage (the system libraries both binaries need):
#   full    - the application SmileInspector under xvfb, with the whole bin/:
#             every mode, the MatchingService run (--run) among them. The
#             default target.
#   console - SmileInspectorConsole alone, no xvfb, no GL, and of
#             bin/ only what it loads: the .so ldd finds for it, its JSON -
#             GeneralConfig and SmileInspectorConsoleConfig - and
#             locale/; no plugins, fonts or libraries of teeth. Its modes: -new, -open, -reset, -save, -collisions,
#             and the scenarios of the workflow, --run / --task fast-forward
#             and matching-service, which sign in and fetch the libraries of
#             the account themselves. It links no MRViewer, so the system
#             libraries of a window (install_runtime_viewer.sh) are not there.
#
# Build context must be the repository root so the prebuilt bin/ is reachable:
#
#   # from the repo root, after ./linux/build_source_ubuntu.sh
#   docker build -f linux/docker/Dockerfile -t smileinspector:latest .
#   docker build -f linux/docker/Dockerfile --target console -t smileinspector-console:latest .
#
# Override the bin path if your build output lives elsewhere:
#
#   docker build -f linux/docker/Dockerfile \
#       --build-arg BIN_DIR=build/linux-si-x64/Release/bin \
#       -t smileinspector:latest .
#
# Run (smoke test by default, see CMD of each target):
#
#   docker run --rm smileinspector:latest
#   docker run --rm smileinspector-console:latest
#
# Run the MatchingService workflow (mount your data in/out). The console image
# runs it with no display; the full image runs the same under xvfb:
#
#   docker run --rm \
#       -v "$PWD/data:/data" \
#       smileinspector-console:latest \
#       --run fast-forward --stop-after MatchTeeth \
#       --upper-scan /data/upper.stl --lower-scan /data/lower.stl \
#       --outputDirectory /data/out \
#       -config.technical.Plugins.Save.SerializeMeshFormat '".ply"' \
#       -config.technical.Plugins.Save.TemporaryMeshFaceCount 999999999

# The Linux build is an x86_64 ELF, so the base image must be amd64 too. This
# is a no-op on a native x86_64 host (e.g. WSL2) and triggers QEMU emulation on
# arm64 hosts (e.g. Apple Silicon). Override for a native arm64 build:
#   docker build --build-arg TARGETPLATFORM=linux/arm64 ...
ARG TARGETPLATFORM=linux/amd64

# Location of the prebuilt bin/ directory, relative to the build context (repo
# root). This is the default output path of build_source_ubuntu.sh. Declared
# here for every stage; a stage that copies it declares it again, bare.
ARG BIN_DIR=build/linux-si-x64/Release/bin

# ----------------------------------------------------------------------------
# base: the system libraries both binaries need, no bin/
FROM --platform=${TARGETPLATFORM} ubuntu:24.04 AS base

ENV DEBIAN_FRONTEND=noninteractive

# Runtime system libraries: compute and IO. The scripts detect root and skip
# sudo, so they work unchanged inside the image. tini is the PID 1 of both images:
# as PID 1 itself, xvfb-run waits for ever for the signal of Xvfb being ready,
# and the binary never starts.
COPY linux/install_runtime_core.sh /tmp/
RUN chmod +x /tmp/install_runtime_core.sh \
    && /tmp/install_runtime_core.sh \
    && apt-get install -y --no-install-recommends ca-certificates tini \
    && rm -rf /var/lib/apt/lists/* /tmp/install_runtime_core.sh

WORKDIR /app/bin

# ----------------------------------------------------------------------------
# console-files: of bin/, what the console loads and reads, picked into
# /app/console - not an image of its own, the console target copies from it.
# The .so are those ldd resolves in bin/, by the names the console asks for, so
# the list follows the build by itself; plugins, fonts, icons and libraries of
# teeth stay behind.
FROM base AS console-files
ARG BIN_DIR
COPY ${BIN_DIR}/ /tmp/bin/
RUN mkdir -p /app/console \
    && cp /tmp/bin/SmileInspectorConsole /app/console/ \
    && LD_LIBRARY_PATH=/tmp/bin ldd /tmp/bin/SmileInspectorConsole \
         | awk '$3 ~ "^/tmp/bin/" { print $1, $3 }' \
         | while read -r name path; do cp -L "$path" "/app/console/$name"; done \
    && cp /tmp/bin/GeneralConfig.json /tmp/bin/SmileInspectorConsoleConfig.json /app/console/ \
    && if [ -d /tmp/bin/locale ]; then cp -r /tmp/bin/locale /app/console/; fi

# ----------------------------------------------------------------------------
# console: SmileInspectorConsole, headless, no display at all
FROM base AS console

COPY --from=console-files /app/console/ /app/bin/

COPY linux/docker/console-entrypoint.sh /usr/local/bin/console-entrypoint.sh
RUN chmod +x /usr/local/bin/console-entrypoint.sh

# Sanity check: nothing the console loads may be missing, and MRViewer, which
# would bring the libraries of a window along, is not among it.
RUN cd /app/bin \
    && if [ -e libMRViewer.so ]; then \
         echo "ERROR: the console links MRViewer" >&2; exit 1; \
       fi \
    && if ldd SmileInspectorConsole 2>/dev/null | grep "not found"; then \
         echo "ERROR: missing shared libraries (see above)" >&2; exit 1; \
       fi

ENTRYPOINT ["/usr/bin/tini", "--", "/usr/local/bin/console-entrypoint.sh"]

# Default: print the usage and exit - the console starts without a display.
CMD ["--help"]

# ----------------------------------------------------------------------------
# full: the application under xvfb. Last, so that it stays the default target.
FROM base AS full
ARG BIN_DIR

# What only the application needs: the libraries MRViewer loads, and GL; xvfb
# provides the virtual X display the entrypoint runs the binary under.
COPY linux/install_runtime_viewer.sh linux/install_runtime_gui.sh /tmp/
RUN chmod +x /tmp/install_runtime_viewer.sh /tmp/install_runtime_gui.sh \
    && /tmp/install_runtime_viewer.sh \
    && /tmp/install_runtime_gui.sh \
    && apt-get install -y --no-install-recommends xvfb \
    && rm -rf /var/lib/apt/lists/* /tmp/install_runtime_viewer.sh /tmp/install_runtime_gui.sh

# Application binaries + assets. Application-private .so (libMR*, plugins, ...)
# ship inside this directory next to the executable.
COPY ${BIN_DIR}/ /app/bin/

COPY linux/docker/docker-entrypoint.sh /usr/local/bin/docker-entrypoint.sh
RUN chmod +x /usr/local/bin/docker-entrypoint.sh

# Sanity check: nothing should be missing from the dynamic-link graph.
RUN cd /app/bin \
    && if ldd SmileInspector *.so 2>/dev/null | grep "not found"; then \
         echo "ERROR: missing shared libraries (see above)" >&2; exit 1; \
       fi

ENTRYPOINT ["/usr/bin/tini", "--", "/usr/local/bin/docker-entrypoint.sh"]

# Default: the README smoke test - init and exit without the GUI loop.
CMD ["-tryHidden", "-noEventLoop", "-unloadPluginsAtEnd"]
