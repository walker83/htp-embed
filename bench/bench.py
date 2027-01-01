import json, time, http.client, base64, struct, math, random, os, sys

# env-driven, no deployment specifics:  HTP_EMBED_HOST / HTP_EMBED_PORT / HTP_EMBED_KEY
HOST = os.environ.get('HTP_EMBED_HOST', '127.0.0.1')
PORT = int(os.environ.get('HTP_EMBED_PORT', '8819'))
KEY = os.environ.get('HTP_EMBED_KEY', '')
if not KEY:
    sys.exit('set HTP_EMBED_KEY (and optionally HTP_EMBED_HOST/PORT) first')
H = {'Authorization': 'Bearer ' + KEY, 'Content-Type': 'application/json'}

def req(conn, path, body=None):
    conn.request('POST' if body else 'GET', path, json.dumps(body) if body else None, H)
    r = conn.getresponse()
    data = r.read()
    return r.status, json.loads(data) if data[:1] == b'{' else data

# 1. keep-alive: 20 queries on ONE connection
c = http.client.HTTPConnection(HOST, PORT, timeout=30)
t0 = time.time()
for i in range(20):
    st, d = req(c, '/v1/embeddings', {'input': '查询 %d' % i, 'encoding_format': 'base64'})
    assert st == 200, (st, d[:100] if isinstance(d, bytes) else d)
t_ka = time.time() - t0
c.close()
# 20 queries, new connection each
t0 = time.time()
for i in range(20):
    c2 = http.client.HTTPConnection(HOST, PORT, timeout=30)
    st, d = req(c2, '/v1/embeddings', {'input': '查询 %d' % i, 'encoding_format': 'base64'})
    assert st == 200
    c2.close()
t_nc = time.time() - t0
print('20 queries keep-alive=%.2fs (%.0fms/q)  new-conn=%.2fs (%.0fms/q)  -> keep-alive %.1fx faster' %
      (t_ka, t_ka/20*1000, t_nc, t_nc/20*1000, t_nc/t_ka))

# 2. base64 vs float consistency
c = http.client.HTTPConnection(HOST, PORT, timeout=30)
st, d64 = req(c, '/v1/embeddings', {'input': '一致性探针', 'encoding_format': 'base64'})
st, dfl = req(c, '/v1/embeddings', {'input': '一致性探针'})
v64 = struct.unpack('<768f', base64.b64decode(d64['data'][0]['embedding']))
vfl = dfl['data'][0]['embedding']
maxdiff = max(abs(a-b) for a, b in zip(v64, vfl))
dot = sum(a*b for a, b in zip(v64, vfl))
cos = dot/(math.sqrt(sum(x*x for x in v64))*math.sqrt(sum(x*x for x in vfl)))
print('base64 vs float: cos=%.8f maxdiff=%.2e len_b64=%dB len_float=%dB (payload %.1fx smaller)' %
      (cos, maxdiff, len(d64['data'][0]['embedding']), len(json.dumps(vfl)), len(json.dumps(vfl))/len(d64['data'][0]['embedding'])))

# 3. big batch: 100 docs in ONE request, base64
docs = ['知识库文档块 %d，内容各异以保证长度。' % i + '补充文本' * (i % 7) for i in range(100)]
t0 = time.time()
st, d = req(c, '/v1/embeddings', {'input': docs, 'encoding_format': 'base64'})
wall = time.time() - t0
print('batch100: status=%d total_ms=%s wall=%.2fs (%.1fms/item incl LAN)' %
      (st, d['x_npu_ms_total'], wall, wall/100*1000))

# 4. oversize still rejected
st, d = req(c, '/v1/embeddings', {'input': '测' * 1500})
print('oversize: status=%d (expect 422)' % st)
c.close()
