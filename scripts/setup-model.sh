#!/usr/bin/env bash
# setup-model.sh — fetch the EmbeddingGemma-2 text-270m litertlm (HTP/SM8650 pre-compiled)
# and verify it by md5. Mirrors change; the hash is the contract.
#
#   usage: ./scripts/setup-model.sh [dst_dir]
#   env:   MODEL_URL  override the download URL
set -euo pipefail

DST="${1:-$HOME/htp-embed}"
mkdir -p "$DST"
OUT="$DST/embeddinggemma-2-text-270m_Qualcomm_SM8650.litertlm"

MD5="e9393f96c3dc268dde6770c36afa60f1"
URLS=(
  "${MODEL_URL:-}"
  "https://huggingface.co/google-ai-edge/GalleryModel/resolve/main/embeddinggemma-2-text-270m_Qualcomm_SM8650.litertlm"
)

if [ -f "$OUT" ]; then
  if echo "$MD5  $OUT" | md5sum -c - 2>/dev/null; then
    echo "model already present and verified: $OUT"; exit 0
  fi
  echo "existing file hash mismatch — re-downloading"
fi

ok=0
for u in "${URLS[@]}"; do
  [ -z "$u" ] && continue
  echo "trying $u"
  if curl -fL --connect-timeout 15 -o "$OUT.part" "$u"; then
    mv "$OUT.part" "$OUT"; ok=1; break
  fi
done

if [ "$ok" != 1 ]; then
  cat <<'EOF'

automatic download failed (HF reachability varies by region). Manual options:
  1. open the Google AI Edge Gallery app (Play Store) on ANY Android device, download
     the 'EmbeddingGemma-2 (text, 270m)' model, then pull the .litertlm from the app's
     data dir; or
  2. grab the file from your existing deployment.
place it at:  <runtime>/embeddinggemma-2-text-270m_Qualcomm_SM8650.litertlm
EOF
  exit 1
fi

if ! echo "$MD5  $OUT" | md5sum -c -; then
  echo "FATAL: md5 mismatch — do NOT use this file"; exit 1
fi
echo "verified: $OUT"
