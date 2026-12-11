#!/bin/bash
# Entrypoint for the SmileInspector runtime image.
#
# Runs the prebuilt SmileInspector binary under a virtual X display (xvfb) so
# that a live GL context is available for compute stages that need it
# (e.g. the MatchingService console run). Any arguments passed to
# `docker run <image> ...` are forwarded to SmileInspector.
#
# MR_LOCAL_RESOURCES=1  - load themes/icons/JSON/fonts from next to the binary.
# LD_LIBRARY_PATH       - belt-and-suspenders fallback; the build already sets
#                         an $ORIGIN runpath on every .so via patchelf.
set -e

cd /app/bin

export MR_LOCAL_RESOURCES=1
export LD_LIBRARY_PATH="/app/bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

exec xvfb-run -a ./SmileInspector "$@"
