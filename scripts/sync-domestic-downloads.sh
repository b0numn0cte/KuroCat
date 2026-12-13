#!/usr/bin/env bash
# Sync verified KuroCat release binaries from GitHub Releases (or a local staging folder)
# to the Beijing origin's isolated downloads directory (/srv/kurocat-site/downloads/<tag>/).
#
# Key guarantees:
# - Reads exact filenames, byte lengths, and SHA-256 digests from download-manifest.json
#   (or scripts/homepage/release.json).
# - Strictly verifies every binary's SHA-256 BEFORE publishing it into <dest>/<tag>/.
# - Completely isolated from /srv/kurocat-site/current and /srv/kurocat-site/releases/
#   so atomic website rollouts never wipe cached installers.
#
# Usage:
#   bash scripts/sync-domestic-downloads.sh [options]
#
# Options:
#   --manifest <path>       Path to download-manifest.json or release.json
#                           (default: homepage/download/download-manifest.json)
#   --dest <dir>            Target downloads root (default: /srv/kurocat-site/downloads)
#   --source-dir <dir>      Copy local pre-downloaded binaries from <dir> instead of curling GitHub
#   --github-proxy <prefix> Optional URL prefix prepended to GitHub download URLs
#   --verify-only           Verify existing files in <dest>/<tag>/ without downloading
#   --dry-run               Show planned actions without modifying the filesystem
#   -h, --help              Show this help text

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

MANIFEST="${ROOT_DIR}/homepage/download/download-manifest.json"
DEST_ROOT="/srv/kurocat-site/downloads"
SOURCE_DIR=""
GITHUB_PROXY=""
VERIFY_ONLY=0
DRY_RUN=0

usage() {
  sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --manifest)     MANIFEST="$2"; shift 2 ;;
    --dest)         DEST_ROOT="$2"; shift 2 ;;
    --source-dir)   SOURCE_DIR="$2"; shift 2 ;;
    --github-proxy) GITHUB_PROXY="$2"; shift 2 ;;
    --verify-only)  VERIFY_ONLY=1; shift ;;
    --dry-run)      DRY_RUN=1; shift ;;
    -h|--help)      usage; exit 0 ;;
    *)              echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [[ ! -f "${MANIFEST}" ]]; then
  echo "ERROR: manifest not found: ${MANIFEST}" >&2
  exit 1
fi

hash_file() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  else
    shasum -a 256 "$1" | awk '{print $1}'
  fi
}

file_size() {
  python3 -c 'import os, sys; print(os.path.getsize(sys.argv[1]))' "$1"
}

# Parse manifest (supports both homepage/download/download-manifest.json and scripts/homepage/release.json)
PARSED_LINES="$(python3 - "${MANIFEST}" <<'PY'
import json, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
tag = data["tag"]
gh_tpl = data.get("githubUrlTemplate") or data.get("github") or "https://github.com/chanke17/KuroCat/releases/download/{tag}/{file}"
print(f"TAG\t{tag}")
for key, asset in data["assets"].items():
    fname = asset["file"]
    size = asset["bytes"]
    sha = asset["sha256"].lower()
    url = asset.get("githubUrl") or gh_tpl.format(tag=tag, file=fname)
    print(f"ASSET\t{key}\t{fname}\t{size}\t{sha}\t{url}")
PY
)"

TAG=""
ASSET_ROWS=()
while IFS= read -r line; do
  [[ -z "${line}" ]] && continue
  kind="${line%%$'\t'*}"
  rest="${line#*$'\t'}"
  if [[ "${kind}" == "TAG" ]]; then
    TAG="${rest}"
  elif [[ "${kind}" == "ASSET" ]]; then
    ASSET_ROWS+=("${rest}")
  fi
done <<< "${PARSED_LINES}"

if [[ -z "${TAG}" || ! "${TAG}" =~ ^v[0-9]+\.[0-9]+\.[0-9]+([.-][0-9A-Za-z.-]+)?$ ]]; then
  echo "ERROR: invalid or missing release tag in manifest: '${TAG}'" >&2
  exit 1
fi

TARGET_DIR="${DEST_ROOT}/${TAG}"
STAGING_DIR="${TARGET_DIR}/.staging"

echo "KuroCat domestic download sync"
echo "  Manifest : ${MANIFEST}"
echo "  Tag      : ${TAG}"
echo "  Target   : ${TARGET_DIR}"
echo "  Assets   : ${#ASSET_ROWS[@]}"

if [[ "${DRY_RUN}" -eq 1 ]]; then
  for row in "${ASSET_ROWS[@]}"; do
    IFS=$'\t' read -r key fname expected_bytes expected_sha gh_url <<< "${row}"
    fetch_url="${GITHUB_PROXY}${gh_url}"
    echo "  [dry-run] ${fname} (${expected_bytes} B, sha256:${expected_sha:0:12}...) <- ${SOURCE_DIR:+${SOURCE_DIR}/${fname}}${SOURCE_DIR:-${fetch_url}}"
  done
  exit 0
fi

if [[ "${VERIFY_ONLY}" -eq 1 ]]; then
  failures=0
  for row in "${ASSET_ROWS[@]}"; do
    IFS=$'\t' read -r key fname expected_bytes expected_sha gh_url <<< "${row}"
    dst="${TARGET_DIR}/${fname}"
    if [[ ! -f "${dst}" ]]; then
      echo "  [MISSING] ${dst}" >&2
      failures=$((failures + 1))
      continue
    fi
    actual_bytes="$(file_size "${dst}")"
    actual_sha="$(hash_file "${dst}")"
    if [[ "${actual_bytes}" != "${expected_bytes}" || "${actual_sha}" != "${expected_sha}" ]]; then
      echo "  [MISMATCH] ${fname}: bytes=${actual_bytes}/${expected_bytes} sha256=${actual_sha}/${expected_sha}" >&2
      failures=$((failures + 1))
    else
      echo "  [OK] ${fname} (${actual_bytes} B, sha256:${actual_sha:0:12}...)"
    fi
  done
  exit "${failures}"
fi

mkdir -p "${STAGING_DIR}"
trap 'rm -rf "${STAGING_DIR}"' EXIT

SUMS_TMP="${STAGING_DIR}/SHA256SUMS"
: > "${SUMS_TMP}"

for row in "${ASSET_ROWS[@]}"; do
  IFS=$'\t' read -r key fname expected_bytes expected_sha gh_url <<< "${row}"
  if [[ ! "${fname}" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "ERROR: unsafe filename in manifest: ${fname}" >&2
    exit 1
  fi

  dst="${TARGET_DIR}/${fname}"
  if [[ -f "${dst}" ]]; then
    cur_bytes="$(file_size "${dst}")"
    cur_sha="$(hash_file "${dst}")"
    if [[ "${cur_bytes}" == "${expected_bytes}" && "${cur_sha}" == "${expected_sha}" ]]; then
      echo "  [cached] ${fname} (${cur_bytes} B, verified)"
      printf '%s  %s\n' "${expected_sha}" "${fname}" >> "${SUMS_TMP}"
      continue
    fi
    echo "  [stale]  ${fname} checksum/size changed, re-syncing..."
  fi

  tmp="${STAGING_DIR}/${fname}.tmp"
  if [[ -n "${SOURCE_DIR}" ]]; then
    src_file="${SOURCE_DIR}/${fname}"
    if [[ ! -f "${src_file}" ]]; then
      echo "ERROR: missing local source file: ${src_file}" >&2
      exit 1
    fi
    cp -f "${src_file}" "${tmp}"
  else
    fetch_url="${GITHUB_PROXY}${gh_url}"
    echo "  [fetch]  ${fname} <- ${fetch_url}"
    curl -fsSL --retry 3 --retry-delay 2 --connect-timeout 15 --max-time 600 -o "${tmp}" "${fetch_url}"
  fi

  got_bytes="$(file_size "${tmp}")"
  got_sha="$(hash_file "${tmp}")"
  if [[ "${got_bytes}" != "${expected_bytes}" ]]; then
    echo "ERROR: byte size mismatch for ${fname}: got ${got_bytes}, expected ${expected_bytes}" >&2
    exit 1
  fi
  if [[ "${got_sha}" != "${expected_sha}" ]]; then
    echo "ERROR: SHA-256 mismatch for ${fname}: got ${got_sha}, expected ${expected_sha}" >&2
    exit 1
  fi

  chmod 0644 "${tmp}"
  mv -f "${tmp}" "${dst}"
  echo "  [ok]     ${fname} (${got_bytes} B, sha256:${got_sha:0:12}...)"
  printf '%s  %s\n' "${expected_sha}" "${fname}" >> "${SUMS_TMP}"
done

chmod 0644 "${SUMS_TMP}"
mv -f "${SUMS_TMP}" "${TARGET_DIR}/SHA256SUMS"
chmod 0755 "${DEST_ROOT}" "${TARGET_DIR}"
ln -sfn "${TAG}" "${DEST_ROOT}/latest"

echo "Done. All ${#ASSET_ROWS[@]} verified files are live in ${TARGET_DIR}"
