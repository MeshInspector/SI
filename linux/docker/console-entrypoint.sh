#!/bin/bash
# Entrypoint for the console image (target `console` of linux/docker/Dockerfile).
#
# Runs SmileInspectorConsole directly: it opens no window and needs no display,
# so there is no xvfb here. Any arguments passed to `docker run <image> ...` are
# forwarded to it. It reads GeneralConfig.json and SmileInspectorConsoleConfig.json
# from the current directory unless --config-dir says otherwise, hence the cd.
#
# LD_LIBRARY_PATH - belt-and-suspenders fallback; the build already sets an
#                   $ORIGIN runpath on every .so via patchelf.
set -e

cd /app/bin

export LD_LIBRARY_PATH="/app/bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

exec ./SmileInspectorConsole "$@"
