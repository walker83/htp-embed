#!/data/data/com.termux/files/usr/bin/bash
# npu-embed.sh — manage the htp-embed server under Termux.
#   start | stop | status | restart
#
# Runtime layout (override via env):  $HTP_EMBED_DIR (default $HOME/htp-embed)
#   $HTP_EMBED_DIR/npu-embedd                              server binary (make output)
#   $HTP_EMBED_DIR/embeddinggemma-2-text-270m_*.litertlm   model
#   $HTP_EMBED_DIR/lib/*.so                                Android libs (see scripts/extract-libs.sh)
#   $HTP_EMBED_DIR/api.key                                 bearer token (one line)
export PATH=$PREFIX/bin:$PATH
DIR="${HTP_EMBED_DIR:-$HOME/htp-embed}"
PORT="${HTP_EMBED_PORT:-8819}"
BIN="$DIR/npu-embedd"
KEYFILE="$DIR/api.key"

export LIB_CDSPRPC="${LIB_CDSPRPC:-$DIR/lib/libcdsprpc.so}"
export LD_LIBRARY_PATH="$DIR/lib:$LD_LIBRARY_PATH"
export ADSP_LIBRARY_PATH="${ADSP_LIBRARY_PATH:-$DIR/lib}"
export NPU_EMBED_DIR="$DIR"
export NPU_EMBED_PORT="$PORT"
export NPU_EMBED_KEYFILE="$KEYFILE"

svc_start() {
  [ -x "$BIN" ] || { echo "binary missing: $BIN (run make)"; exit 1; }
  [ -f "$KEYFILE" ] || { echo "no api key — creating one"; (od -An -N16 -tx1 /dev/urandom | tr -d ' \n') > "$KEYFILE" && chmod 600 "$KEYFILE"; }
  pkill -f "npu-embedd" 2>/dev/null; sleep 1
  termux-wake-lock
  if ! sv status npu-embed >/dev/null 2>&1; then
    mkdir -p "$PREFIX/var/service/npu-embed"
    cat > "$PREFIX/var/service/npu-embed/run" << RUN
#!/data/data/com.termux/files/usr/bin/sh
export PATH=$PREFIX/bin:\$PATH
export LIB_CDSPRPC=$LIB_CDSPRPC
export LD_LIBRARY_PATH=$DIR/lib
export ADSP_LIBRARY_PATH=$ADSP_LIBRARY_PATH
export NPU_EMBED_DIR=$DIR NPU_EMBED_PORT=$PORT NPU_EMBED_KEYFILE=$KEYFILE
termux-wake-lock
exec $BIN 2>>\$HOME/npu-embed.log
RUN
    chmod +x "$PREFIX/var/service/npu-embed/run"
  fi
  sv up npu-embed
  code=000
  for i in $(seq 1 45); do
    sleep 2
    code=$(curl -s -o /dev/null -w "%{http_code}" "localhost:$PORT/health" 2>/dev/null)
    [ "$code" = "200" ] && break
  done
  echo "htp-embed($PORT): $code"
}

case "${1:-}" in
  start)   svc_start ;;
  stop)    sv down npu-embed 2>/dev/null; pkill -f npu-embedd 2>/dev/null; echo stopped ;;
  restart) "$0" stop; sleep 2; "$0" start ;;
  status)
    curl -s -m 3 "localhost:$PORT/health" && echo
    echo "pid=$(ps -A | grep npu-embedd | grep -v grep | awk '{print $1}' | head -1)"
    sv status npu-embed 2>/dev/null ;;
  *) echo "usage: npu-embed.sh start|stop|status|restart";;
esac
