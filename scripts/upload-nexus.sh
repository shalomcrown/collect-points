#!/bin/bash
set -euo pipefail
# Upload a Linux .deb package to Nexus APT repo and keep only the last 4 versions
# when NEXUSLOGIN and NEXUSPASSWORD are set.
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
NEXUS_HOST="https://nexus.az.autodrones4biz.com"
NEXUS_REPO="apt-core-ci-1.12.1"
APT_URL="${NEXUS_HOST}/repository/${NEXUS_REPO}/"
KEEP_VERSIONS=4

echo "==> Uploading ${DEB_FILE} to Nexus (${NEXUS_REPO})"
curl --fail -sS -u "${NEXUSLOGIN}:${NEXUSPASSWORD}" \
    -H "Content-Type: multipart/form-data" \
    --data-binary "@${DEB_PATH}" \
    "${APT_URL}"

echo "==> Pruning old point-collector packages in ${NEXUS_REPO} (keeping last ${KEEP_VERSIONS})"
python3 - "$NEXUS_HOST" "$NEXUS_REPO" "$KEEP_VERSIONS" <<'PY'
import json
import os
import subprocess
import sys
import urllib.parse

nexus_host, repo, keep = sys.argv[1], sys.argv[2], int(sys.argv[3])
auth = f"{os.environ['NEXUSLOGIN']}:{os.environ['NEXUSPASSWORD']}"
base_url = f"{nexus_host}/service/rest/v1/search/assets?repository={urllib.parse.quote(repo)}"

items = []
token = None
while True:
    url = f"{base_url}&continuationToken={urllib.parse.quote(token)}" if token else base_url
    resp = subprocess.check_output(
        ["curl", "--fail", "-sS", "-u", auth, url],
        text=True,
    )
    data = json.loads(resp)
    for item in data.get("items", []):
        path = (item.get("path") or "").lstrip("/")
        name = path.rsplit("/", 1)[-1].lower()
        if name.startswith("point-collector") and name.endswith(".deb"):
            items.append(item)
    token = data.get("continuationToken")
    if not token:
        break

items.sort(
    key=lambda a: (a.get("lastModified") or "", a.get("path") or ""),
    reverse=True,
)
to_delete = items[keep:]
print(f"Found {len(items)} point-collector .deb asset(s); keeping {min(len(items), keep)}, deleting {len(to_delete)}")
for item in to_delete:
    print(f"Deleting {item.get('path')} ({item.get('id')})")
    subprocess.check_call(
        ["curl", "--fail", "-sS", "-X", "DELETE", "-u", auth, f"{nexus_host}/service/rest/v1/assets/{item['id']}"],
    )
PY
