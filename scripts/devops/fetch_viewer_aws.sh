#!/bin/bash
#
# Mirror an S3 viewer bucket into a local directory so you can edit files and
# re-upload them via deploy_viewer_aws.sh (pass the same dir as its 4th arg).
#
# Usage: fetch_viewer_aws.sh [bucket] [dest]
#
# Defaults (tied to patient-viewer dev stand):
#   bucket       patient-viewer-dev-smileinspector-frontend
#   dest         ./build/aws-fetch/<bucket>
#   AWS_PROFILE  dev (unless already set in env)
#
# Example (use all defaults):
#   ./scripts/devops/fetch_viewer_aws.sh
#   # edit files in ./build/aws-fetch/patient-viewer-dev-smileinspector-frontend ...
#   ./scripts/devops/deploy_viewer_aws.sh

set -euo pipefail

export AWS_PROFILE="${AWS_PROFILE:-dev}"

bucket="${1:-patient-viewer-dev-smileinspector-frontend}"
dest="${2:-./build/aws-fetch/${bucket}}"

mkdir -p "$dest"
aws s3 sync "s3://${bucket}/" "$dest" --delete

echo "Fetched s3://${bucket}/ -> $dest"
