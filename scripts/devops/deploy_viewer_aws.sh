#!/bin/bash
#
# Deploy an already-staged viewer build (output of deploy_viewer_local.sh) to
# AWS: sync to S3 and invalidate CloudFront. Mirrors aws-viewer-deployment.yml.
#
# Usage: deploy_viewer_aws.sh [target] [bucket] [distribution-id] [staged-dir]
#
# Defaults (tied to patient-viewer dev stand):
#   target          patient
#   bucket          patient-viewer-dev-smileinspector-frontend
#   distribution-id E2PKG9NUGH4B6B
#   staged-dir      ./build/aws-fetch/<bucket>    (if exists, for fetch->edit->push flow)
#                   ./build/local-deploy/<target> (otherwise, for build->push flow)
#   AWS_PROFILE     dev (unless already set in env)
#
# Env:
#   COGNITO_CLIENT_ID  optional; patches auth_config.js like CI does
#   KEYCLOAK_URL, KEYCLOAK_REALM, KEYCLOAK_WASM_CLIENT_ID
#                      optional, all three together; switches the staged build
#                      to Keycloak instead (takes precedence over Cognito)
#   UPLOAD_WASM=1      also upload *.wasm/*.data/*.gz (default: skipped to keep
#                      the html/css/js edit loop fast; excluded files stay
#                      untouched on the bucket — --delete does not remove them)
#
# Example:
#   ./scripts/devops/deploy_viewer_aws.sh                   # use all defaults
#   ./scripts/devops/deploy_viewer_aws.sh viewer my-bucket E1XXXXX
#   UPLOAD_WASM=1 ./scripts/devops/deploy_viewer_aws.sh     # full upload incl. wasm

set -euo pipefail
shopt -s nullglob

export AWS_PROFILE="${AWS_PROFILE:-dev}"

target="${1:-patient}"
bucket="${2:-patient-viewer-dev-smileinspector-frontend}"
dist="${3:-E2PKG9NUGH4B6B}"

# Prefer an already-fetched bucket mirror (round-trip edit flow), fall back to
# a fresh local build staging (deploy_viewer_local.sh output).
if [[ -n "${4:-}" ]]; then
  staged="$4"
elif [[ -d "./build/aws-fetch/${bucket}/mt32" ]]; then
  staged="./build/aws-fetch/${bucket}"
else
  staged="./build/local-deploy/${target}"
fi

case "$target" in viewer|embedded|patient) ;; *)
  echo "target must be 'viewer', 'embedded', or 'patient'" >&2; exit 1 ;;
esac
[[ -d "$staged/mt32" && -d "$staged/st" ]] || {
  echo "staged dir not found or incomplete: $staged (run deploy_viewer_local.sh first)" >&2
  exit 1
}

patch_auth_config() {
  local f="$1"
  if [[ -n "${KEYCLOAK_URL:-}${KEYCLOAK_REALM:-}${KEYCLOAK_WASM_CLIENT_ID:-}" ]]; then
    : "${KEYCLOAK_URL:?set KEYCLOAK_URL, KEYCLOAK_REALM and KEYCLOAK_WASM_CLIENT_ID together}"
    : "${KEYCLOAK_REALM:?set KEYCLOAK_URL, KEYCLOAK_REALM and KEYCLOAK_WASM_CLIENT_ID together}"
    : "${KEYCLOAK_WASM_CLIENT_ID:?set KEYCLOAK_URL, KEYCLOAK_REALM and KEYCLOAK_WASM_CLIENT_ID together}"
    sed -i "s|authProvider: 'cognito'|authProvider: 'keycloak'|" "$f"
    sed -i "s|keycloakUrl: ''|keycloakUrl: '${KEYCLOAK_URL}'|" "$f"
    sed -i "s|keycloakRealm: ''|keycloakRealm: '${KEYCLOAK_REALM}'|" "$f"
    sed -i "s|keycloakClientId: ''|keycloakClientId: '${KEYCLOAK_WASM_CLIENT_ID}'|" "$f"
    grep -q "authProvider: 'keycloak'" "$f"
    grep -q "keycloakUrl: '${KEYCLOAK_URL}'" "$f"
    grep -q "keycloakRealm: '${KEYCLOAK_REALM}'" "$f"
    grep -q "keycloakClientId: '${KEYCLOAK_WASM_CLIENT_ID}'" "$f"
  else
    sed -i "s|cognitoClientId: ''|cognitoClientId: '${COGNITO_CLIENT_ID}'|" "$f"
    grep -q "cognitoClientId: '${COGNITO_CLIENT_ID}'" "$f"
  fi
}

if [[ -n "${COGNITO_CLIENT_ID:-}${KEYCLOAK_URL:-}${KEYCLOAK_REALM:-}${KEYCLOAK_WASM_CLIENT_ID:-}" ]]; then
  patched=0
  for f in "$staged/mt32/auth_config.js" "$staged/st/auth_config.js"; do
    # The patient viewer ships no auth_config.js.
    [[ -f "$f" ]] || continue
    patch_auth_config "$f"
    patched=$(( patched + 1 ))
  done
  (( patched > 0 )) || {
    echo "no auth_config.js found under $staged/{mt32,st} — nothing to patch" >&2
    exit 1
  }
fi

upload_wasm="${UPLOAD_WASM:-0}"

sync_variant() {
  local prefix="$1"        # mt32 or st
  local dir="$staged/$prefix"
  local excludes=( --exclude "root-index.html" --exclude "*.py" --exclude "*.pem" --exclude "*.gz" )
  if [[ "$upload_wasm" != "1" ]]; then
    excludes+=( --exclude "*.wasm" --exclude "*.data" )
  fi
  aws s3 sync "$dir" "s3://${bucket}/${prefix}/" --delete "${excludes[@]}"

  if [[ "$upload_wasm" == "1" ]]; then
    for gz in "$dir"/*.gz; do
      aws s3 cp "$gz" "s3://${bucket}/${prefix}/$(basename "$gz")" --content-encoding gzip
    done
  fi
}

sync_variant mt32
sync_variant st

# Root-level files (index.html, wasm_runtime_redirect.js, and any other loose
# assets like eruda.js). Subdir contents are already handled by sync_variant.
root_excludes=( --exclude "mt32/*" --exclude "st/*" --exclude "*.py" --exclude "*.pem" )
if [[ "$upload_wasm" != "1" ]]; then
  root_excludes+=( --exclude "*.wasm" --exclude "*.data" --exclude "*.gz" )
fi
aws s3 sync "$staged" "s3://${bucket}/" --delete "${root_excludes[@]}"

aws cloudfront create-invalidation --distribution-id "$dist" --paths "/*" --no-cli-pager

echo "Deployed $target -> s3://${bucket}/ (invalidated $dist)"
