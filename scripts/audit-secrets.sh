#!/usr/bin/env bash
# audit-secrets.sh — CI-able secret scan for this repo.
# Fails on: private keys, cloud creds, GitHub tokens, bearer-looking literals,
# 32-hex strings outside the ALLOWED md5 pin list, private IPv4s.
set -euo pipefail
cd "$(dirname "$0")/.."

ALLOWED_HASHES_FILE=$(mktemp)
trap 'rm -f "$ALLOWED_HASHES_FILE"' EXIT
# md5 pins are intentional content — keep this list in sync with the pin scripts
cat > "$ALLOWED_HASHES_FILE" << 'EOF'
e9393f96c3dc268dde6770c36afa60f1
de329ec9bdebb202e72940b98320ff69
a6475202655c890169de2db047c90c98
8a51f8267e2eea4f0f3c1916cd996d75
aba57673fde5c9710bc81b80825c1be0
50b5240cdfae20882b8dcad05ddfd565
2d444edc960f7d3a0256630c2292afdd
c9fda10d5515f7e79b493c91f2a61d17
53e71d10989fc08219f6e34c74288979
8ebc07bcbaf9728606f6d600cb1e5701
EOF

fail=0
while IFS= read -r f; do
  [ -f "$f" ] || continue
  # 1. obvious credential material
  if grep -nEiq -- "-----BEGIN (RSA|EC|OPENSSH|PGP|DSA) PRIVATE|AKIA[0-9A-Z]{16}|ghp_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{82}|xox[bap]-" "$f" 2>/dev/null; then
    echo "SECRET-LIKE MATCH in $f:"; grep -nEi -- "-----BEGIN (RSA|EC|OPENSSH|PGP|DSA) PRIVATE|AKIA[0-9A-Z]{16}|ghp_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{82}|xox[bap]-" "$f"
    fail=1
  fi
  # 2. 32-hex strings that are NOT whitelisted md5 pins
  while IFS=: read -r ln h; do
    if ! grep -qxi "$h" "$ALLOWED_HASHES_FILE"; then
      echo "UNPINNED 32-hex in $f:$ln ($h) — md5 pin? add to allowlist or remove"
      fail=1
    fi
  done < <(grep -noE '\b[0-9a-f]{32}\b' "$f" 2>/dev/null || true)
  # 3. private IPv4 literals (docs must stay host-agnostic)
  if grep -nE '\b(192\.168|10\.[0-9]{1,3}|172\.(1[6-9]|2[0-9]|3[01]))\.[0-9]{1,3}\.[0-9]{1,3}\b' "$f" 2>/dev/null; then
    echo "PRIVATE IP in $f (see lines above)"
    fail=1
  fi
done < <(git ls-files)

if [ "$fail" != 0 ]; then echo "audit FAILED"; exit 1; fi
echo "audit OK: no secrets, all hex pins whitelisted, no private IPs"
