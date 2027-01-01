#!/usr/bin/env python3
"""htp-embed client example — keep-alive connection, base64 vectors, batched ingestion.

usage: client_example.py "查询一" ["查询二" ...]
env:   HTP_EMBED_HOST (default 127.0.0.1)  HTP_EMBED_PORT (default 8819)  HTP_EMBED_KEY
"""
import base64
import http.client
import json
import os
import struct
import sys
import time

HOST = os.environ.get("HTP_EMBED_HOST", "127.0.0.1")
PORT = int(os.environ.get("HTP_EMBED_PORT", "8819"))
KEY = os.environ.get("HTP_EMBED_KEY", "")
H = {"Authorization": "Bearer " + KEY, "Content-Type": "application/json"}


def decode_b64_vec(b):
    return struct.unpack("<%df" % (len(base64.b64decode(b)) // 4), base64.b64decode(b))


def main():
    texts = sys.argv[1:]
    if not texts:
        print(__doc__)
        return 1
    conn = http.client.HTTPConnection(HOST, PORT, timeout=30)

    body = json.dumps({"input": texts, "encoding_format": "base64"})
    t0 = time.time()
    conn.request("POST", "/v1/embeddings", body, H)
    r = conn.getresponse()
    d = json.loads(r.read())
    wall = (time.time() - t0) * 1000

    if r.status != 200:
        print("error %d: %s" % (r.status, d.get("error", d)))
        return 1

    vecs = [decode_b64_vec(item["embedding"]) for item in d["data"]]
    for text, v, ms in zip(texts, vecs, d["x_npu_ms"]):
        print("%s  dim=%d norm=%.4f  %s ms" % (text[:30], len(v),
              sum(x * x for x in v) ** 0.5, ms))
    print("engine %.1f ms / wall %.1f ms" % (d["x_npu_ms_total"], wall))

    # KB trick: cosine ranking among the just-embedded texts
    for i in range(len(vecs)):
        for j in range(i + 1, len(vecs)):
            a, b = vecs[i], vecs[j]
            cos = sum(x * y for x, y in zip(a, b)) / (
                sum(x * x for x in a) * sum(x * x for x in b)) ** 0.5
            print("cos(%d,%d) = %.4f" % (i, j, cos))
    return 0


if __name__ == "__main__":
    sys.exit(main())
