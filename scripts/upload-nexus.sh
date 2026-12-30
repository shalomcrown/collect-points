#!/bin/bash
set -euo pipefail
# Upload a Linux .deb package to Nexus when NEXUSLOGIN and NEXUSPASSWORD are set.
#
# Usage: ./scripts/upload-nexus.sh <path-to-deb>

if [ "${SKIP_NEXUS_UPLOAD:-0}" = "1" ]; then
    exit 0
fi

if [ -z "${NEXUSLOGIN:-}" ] || [ -z "${NEXUSPASSWORD:-}" ]; then
    exit 0
fi

if [ "$#" -ne 1 ] || [ ! -f "$1" ]; then
    echo "Usage: $0 <path-to-deb>" >&2
    exit 1
fi

DEB_PATH="$1"
DEB_FILE="${DEB_PATH##*/}"
NEXUS_BASE="https://nexus.az.autodrones4biz.com/repository"
TOOLS_URL="${NEXUS_BASE}/tools-ci/point-collector/${DEB_FILE}"
APT_URL="${NEXUS_BASE}/apt-core-ci-1.12.1/"

echo "==> Uploading ${DEB_FILE} to Nexus (tools-ci)"
curl --fail -sS -u "${NEXUSLOGIN}:${NEXUSPASSWORD}" \
    -H "Content-Type: multipart/form-data" \
    --upload-file "${DEB_PATH}" \
    "${TOOLS_URL}"

echo "==> Uploading ${DEB_FILE} to Nexus (apt-core-ci-1.12.1)"
curl --fail -sS -u "${NEXUSLOGIN}:${NEXUSPASSWORD}" \
    -H "Content-Type: multipart/form-data" \
    --data-binary "@${DEB_PATH}" \
    "${APT_URL}"
