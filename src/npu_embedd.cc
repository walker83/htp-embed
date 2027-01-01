// npu_embedd — 常驻 NPU embedding 服务（LiteRT-LM + QNN HTP v75, termux 非 root）
// 模型加载一次；HTTP 0.0.0.0:8819；OpenAI 兼容 /v1/embeddings；超长输入显式拒绝。
//
// 编译（termux）:
//   clang++ -O2 -std=c++17 npu_embedd.cc -o npu-embedd \
//     -I~/litert-include -L~/eg2/lib -llitert-lm -ldl -lm
// 运行环境（embed_npu.sh 同款）:
//   LIB_CDSPRPC=$HOME/eg2/libcdsprpc.so LD_LIBRARY_PATH=$HOME/eg2:$HOME/eg2/lib
//   ADSP_LIBRARY_PATH=$HOME/eg2/lib

#include "c/embedding_engine.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------- tiny JSON (parse: obj/arr/str/num/bool/null; build: escape) ----------------
namespace jmini {

struct Val;
using ValP = Val*;

struct Val {
  char kind = 'n';  // 'o' obj, 'a' arr, 's' str, 'n' num, 'b' bool, 'z' null
  std::string s;
  double num = 0;
  bool b = false;
  std::vector<std::pair<std::string, Val*>> obj;
  std::vector<Val*> arr;

  Val* get(const char* k) const {
    if (kind != 'o') return nullptr;
    for (auto& kv : obj)
      if (kv.first == k) return kv.second;
    return nullptr;
  }
};

static void skip_ws(const char*& p) {
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
}

static bool parse_val(const char*& p, Val*& out);

static std::string parse_str_raw(const char*& p) {  // at '"'
  std::string out;
  ++p;
  while (*p && *p != '"') {
    if (*p == '\\') {
      ++p;
      switch (*p) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u': {
          unsigned cp = 0;
          for (int i = 0; i < 4 && p[1]; ++i) {
            ++p;
            cp <<= 4;
            if (*p >= '0' && *p <= '9') cp += *p - '0';
            else if (*p >= 'a' && *p <= 'f') cp += *p - 'a' + 10;
            else if (*p >= 'A' && *p <= 'F') cp += *p - 'A' + 10;
          }
          // UTF-8 encode (BMP only; surrogates passed raw)
          if (cp < 0x80) out += (char)cp;
          else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
          } else {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
          }
          break;
        }
        default: out += *p; break;
      }
      ++p;
    } else {
      out += *p++;
    }
  }
  if (*p == '"') ++p;
  return out;
}

static bool parse_val(const char*& p, Val*& out) {
  skip_ws(p);
  out = new Val();
  if (*p == '{') {
    out->kind = 'o';
    ++p;
    skip_ws(p);
    if (*p == '}') { ++p; return true; }
    while (*p) {
      skip_ws(p);
      if (*p != '"') return false;
      std::string k = parse_str_raw(p);
      skip_ws(p);
      if (*p != ':') return false;
      ++p;
      Val* v = nullptr;
      if (!parse_val(p, v)) return false;
      out->obj.push_back({k, v});
      skip_ws(p);
      if (*p == ',') { ++p; continue; }
      if (*p == '}') { ++p; return true; }
      return false;
    }
    return false;
  }
  if (*p == '[') {
    out->kind = 'a';
    ++p;
    skip_ws(p);
    if (*p == ']') { ++p; return true; }
    while (*p) {
      Val* v = nullptr;
      if (!parse_val(p, v)) return false;
      out->arr.push_back(v);
      skip_ws(p);
      if (*p == ',') { ++p; continue; }
      if (*p == ']') { ++p; return true; }
      return false;
    }
    return false;
  }
  if (*p == '"') { out->kind = 's'; out->s = parse_str_raw(p); return true; }
  if (!strncmp(p, "true", 4)) { out->kind = 'b'; out->b = true; p += 4; return true; }
  if (!strncmp(p, "false", 5)) { out->kind = 'b'; out->b = false; p += 5; return true; }
  if (!strncmp(p, "null", 4)) { out->kind = 'z'; p += 4; return true; }
  char* end = nullptr;
  double d = strtod(p, &end);
  if (end == p) return false;
  out->kind = 'n';
  out->num = d;
  p = end;
  return true;
}

static std::string escape(const std::string& in) {
  std::string out;
  for (char c : in) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if ((unsigned char)c < 0x20) { char buf[8]; snprintf(buf, 8, "\\u%04x", c); out += buf; }
        else out += c;
    }
  }
  return out;
}

}  // namespace jmini

// ---------------- globals ----------------
static const char* g_key = nullptr;         // bearer token
static long g_max_chars = 1200;             // hard char guard per item (error strategy)
static LiteRtLmEmbeddingEngine* g_engine = nullptr;
static LiteRtLmEmbeddingOptions* g_opts_err = nullptr;
static LiteRtLmEmbeddingOptions* g_opts_avg = nullptr;
static LiteRtLmEmbeddingOptions* g_opts_trunc = nullptr;
static size_t g_dim = 768;

static double now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static void xlog(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "%8.3f ", now_ms() / 1000.0);
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
}

// ---------------- unsigned PD init (README: dlopen libcdsprpc -> remote_session_control(2,{3,1})) ----------------
static void open_unsigned_pd() {
  void* h = dlopen("libcdsprpc.so", RTLD_NOW);
  if (!h) {
    xlog("WARN dlopen(libcdsprpc.so) failed: %s (env LIB_CDSPRPC set?)", dlerror());
    return;
  }
  typedef int (*rsc_t)(uint32_t, void*);
  dlerror();
  rsc_t rsc = (rsc_t)dlsym(h, "remote_session_control");
  if (!rsc) {
    xlog("WARN dlsym(remote_session_control) failed: %s", dlerror());
    return;
  }
  struct { int domain; int enable; } args = {3, 1};  // domain 3 = CDSP
  int rc = rsc(2, &args);
  xlog("unsigned PD: remote_session_control(2,{cdsp,enable}) rc=%d", rc);
}

// ---------------- embedding ----------------
// returns 0 ok; fills vec
static int embed_one(const std::string& text, LiteRtLmEmbeddingOptions* opts,
                     std::vector<float>& out, double& ms) {
  LiteRtLmInputData* input = nullptr;
  LiteRtLmEmbeddingResponse* resp = nullptr;
  double t0 = now_ms();
  LiteRtLmStatusCode st = litert_lm_input_data_create(
      kLiteRtLmInputDataTypeText, text.data(), text.size(), &input);
  if (st != kLiteRtLmStatusOk) return (int)st;
  st = litert_lm_embedding_engine_compute_embedding(g_engine, (const LiteRtLmInputData* const*)&input,
                                                    1, opts, &resp);
  ms = now_ms() - t0;
  if (st != kLiteRtLmStatusOk) {
    litert_lm_input_data_delete(input);
    return (int)st;
  }
  size_t size = 0;
  const float* vals = nullptr;
  if (litert_lm_embedding_response_get_size(resp, &size) != kLiteRtLmStatusOk ||
      litert_lm_embedding_response_get_values(resp, &vals) != kLiteRtLmStatusOk || !vals) {
    litert_lm_embedding_response_delete(resp);
    litert_lm_input_data_delete(input);
    return -1;
  }
  out.assign(vals, vals + size);
  g_dim = size;
  litert_lm_embedding_response_delete(resp);
  litert_lm_input_data_delete(input);
  return 0;
}

// ---------------- HTTP ----------------
static bool read_request(int fd, std::string& conn_buf, std::string& method, std::string& path,
                         std::string& auth, std::string& body, bool& keep_alive) {
  std::string req = conn_buf;  // carry pipelined bytes from the previous request
  conn_buf.clear();
  char buf[65536];
  size_t header_end = std::string::npos;
  size_t content_len = 0;
  while (header_end == std::string::npos) {
    ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) return false;
    req.append(buf, n);
    header_end = req.find("\r\n\r\n");
    if (req.size() > 1024 * 1024) return false;
  }
  // parse request line + headers
  bool conn_close = false;
  {
    size_t line_end = req.find("\r\n");
    std::string rl = req.substr(0, line_end);
    size_t sp1 = rl.find(' ');
    size_t sp2 = rl.rfind(' ');
    if (sp1 == std::string::npos || sp2 == sp1) return false;
    method = rl.substr(0, sp1);
    path = rl.substr(sp1 + 1, sp2 - sp1 - 1);
    bool http10 = rl.rfind("HTTP/1.0") != std::string::npos;
    size_t cl_off = req.find("Content-Length:");
    if (cl_off == std::string::npos) cl_off = req.find("content-length:");
    if (cl_off != std::string::npos) content_len = strtoul(req.c_str() + cl_off + 15, nullptr, 10);
    size_t au = req.find("Authorization: Bearer ");
    if (au == std::string::npos) au = req.find("authorization: Bearer ");
    if (au != std::string::npos) {
      size_t s = au + strlen("Authorization: Bearer ");
      size_t e = req.find("\r\n", s);
      auth = req.substr(s, e == std::string::npos ? std::string::npos : e - s);
    }
    size_t cc = req.find("Connection: close");
    if (cc == std::string::npos) cc = req.find("connection: close");
    if (cc != std::string::npos && cc < header_end) conn_close = true;
    keep_alive = !http10 && !conn_close;
  }
  size_t have = req.size() - (header_end + 4);
  while (have < content_len) {
    ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) return false;
    req.append(buf, n);
    have += n;
    if (req.size() > 64 * 1024 * 1024) return false;
  }
  body = req.substr(header_end + 4, content_len);
  conn_buf = req.substr(header_end + 4 + content_len);  // pipelined leftovers
  return true;
}

static void send_all(int fd, const std::string& s) {
  size_t off = 0;
  while (off < s.size()) {
    ssize_t n = send(fd, s.data() + off, s.size() - off, MSG_NOSIGNAL);
    if (n <= 0) return;
    off += n;
  }
}

static void respond(int fd, int code, const std::string& body, bool keep_alive) {
  const char* msg = code == 200 ? "OK" : code == 401 ? "Unauthorized" : code == 404 ? "Not Found" : code == 422 ? "Unprocessable" : "Invalid";
  char hdr[160];
  snprintf(hdr, sizeof(hdr),
           "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: %s\r\n\r\n",
           code, msg, body.size(), keep_alive ? "keep-alive" : "close");
  send_all(fd, std::string(hdr) + body);
}

// ---------------- base64 (OpenAI encoding_format=base64) ----------------
static std::string b64(const float* v, size_t n) {
  static const char* tab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const unsigned char* bytes = (const unsigned char*)v;
  size_t nb = n * 4;
  std::string out;
  out.reserve((nb + 2) / 3 * 4);
  for (size_t i = 0; i < nb; i += 3) {
    uint32_t x = bytes[i] << 16;
    if (i + 1 < nb) x |= bytes[i + 1] << 8;
    if (i + 2 < nb) x |= bytes[i + 2];
    out += tab[(x >> 18) & 63];
    out += tab[(x >> 12) & 63];
    out += (i + 1 < nb) ? tab[(x >> 6) & 63] : '=';
    out += (i + 2 < nb) ? tab[x & 63] : '=';
  }
  return out;
}

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  setvbuf(stderr, nullptr, _IOLBF, 0);

  const char* home = getenv("HOME");
  std::string dir = getenv("NPU_EMBED_DIR") ? getenv("NPU_EMBED_DIR") : std::string(home) + "/eg2";
  std::string model = dir + "/embeddinggemma-2-text-270m_Qualcomm_SM8650.litertlm";
  std::string libdir = dir + "/lib";
  int port = getenv("NPU_EMBED_PORT") ? atoi(getenv("NPU_EMBED_PORT")) : 8819;
  g_max_chars = getenv("NPU_EMBED_MAX_CHARS") ? atol(getenv("NPU_EMBED_MAX_CHARS")) : 1200;
  static std::string keyfile_storage =
      getenv("NPU_EMBED_KEYFILE") ? std::string(getenv("NPU_EMBED_KEYFILE"))
                                  : std::string(home) + "/gpu-embed.key";
  const char* keyfile = keyfile_storage.c_str();
  static std::string key_storage;
  {
    FILE* f = fopen(keyfile, "r");
    if (!f) { xlog("FATAL no key file %s", keyfile); return 1; }
    char buf[256];
    size_t n = fread(buf, 1, 255, f);
    fclose(f);
    while (n && (buf[n-1] == '\n' || buf[n-1] == '\r')) --n;
    key_storage.assign(buf, n);
    g_key = key_storage.c_str();
  }
  int max_input_len = getenv("NPU_EMBED_MAX_TOKENS") ? atoi(getenv("NPU_EMBED_MAX_TOKENS")) : 1024;

  open_unsigned_pd();

  LiteRtLmEmbeddingEngineSettings* settings = nullptr;
  LiteRtLmStatusCode st = litert_lm_embedding_engine_settings_create(model.c_str(), "npu", nullptr, nullptr, &settings);
  if (st != kLiteRtLmStatusOk) { xlog("FATAL settings_create %d", st); return 1; }
  litert_lm_embedding_engine_settings_set_litert_dispatch_lib_dir(settings, libdir.c_str());
  litert_lm_embedding_engine_settings_set_max_input_length(settings, max_input_len);
  st = litert_lm_embedding_engine_create(settings, &g_engine);
  litert_lm_embedding_engine_settings_delete(settings);
  if (st != kLiteRtLmStatusOk) { xlog("FATAL engine_create %d", st); return 1; }

  litert_lm_embedding_options_create(&g_opts_err);
  litert_lm_embedding_options_set_input_overflow_strategy(g_opts_err, kLiteRtLmInputOverflowStrategyError);
  litert_lm_embedding_options_create(&g_opts_avg);
  litert_lm_embedding_options_set_input_overflow_strategy(g_opts_avg, kLiteRtLmInputOverflowStrategyChunkAndAverage);
  litert_lm_embedding_options_create(&g_opts_trunc);
  litert_lm_embedding_options_set_input_overflow_strategy(g_opts_trunc, kLiteRtLmInputOverflowStrategyTruncate);

  xlog("engine ready model=%s max_tokens=%d dim=%zu", model.c_str(), max_input_len, g_dim);

  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(port);
  if (bind(srv, (sockaddr*)&addr, sizeof(addr)) < 0) { xlog("FATAL bind %d", port); return 1; }
  listen(srv, 16);
  xlog("listening on 0.0.0.0:%d", port);

  while (true) {
    int fd = accept(srv, nullptr, nullptr);
    if (fd < 0) continue;
    struct timeval tv = {120, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));  // no Nagle: small JSON out immediately
    std::string conn_buf;
    while (true) {
      std::string method, path, auth, body;
      bool keep = false;
      if (!read_request(fd, conn_buf, method, path, auth, body, keep)) break;
      const bool health_path = method == "GET" && (path == "/health" || path == "/");
      if (!health_path && g_key && auth != g_key) {
        respond(fd, 401, "{\"error\":\"bad key\"}", false);
        break;
      }

      if (health_path) {
        char buf[256];
        snprintf(buf, sizeof(buf), "{\"ok\":true,\"backend\":\"npu-htp-v75\",\"model\":\"embeddinggemma-2-text-270m\",\"dim\":%zu,\"max_chars\":%ld,\"max_tokens\":%d}", g_dim, g_max_chars, max_input_len);
        respond(fd, 200, buf, keep);
        if (keep) continue;
        break;
      }
      if (!(method == "POST" && path == "/v1/embeddings")) {
        respond(fd, 404, "{\"error\":\"use POST /v1/embeddings\"}", keep);
        if (keep) continue;
        break;
      }

      jmini::Val* root = nullptr;
      const char* p = body.c_str();
      if (!jmini::parse_val(p, root) || root->kind != 'o') {
        respond(fd, 400, "{\"error\":\"bad json\"}", keep);
        if (keep) continue;
        break;
      }

      // overflow strategy
      LiteRtLmEmbeddingOptions* opts = g_opts_err;
      const char* ov = "error";
      jmini::Val* ovv = root->get("overflow");
      if (ovv && ovv->kind == 's') {
        if (ovv->s == "chunk_avg") { opts = g_opts_avg; ov = "chunk_avg"; }
        else if (ovv->s == "truncate") { opts = g_opts_trunc; ov = "truncate"; }
      }
      // encoding_format: "float"(default) | "base64" (OpenAI compatible; compact vectors)
      bool use_b64 = false;
      jmini::Val* ef = root->get("encoding_format");
      if (ef && ef->kind == 's' && ef->s == "base64") use_b64 = true;

      // collect texts
      std::vector<std::string> texts;
      jmini::Val* inp = root->get("input");
      if (inp && inp->kind == 's') texts.push_back(inp->s);
      else if (inp && inp->kind == 'a') {
        for (auto* v : inp->arr)
          if (v && v->kind == 's') texts.push_back(v->s);
      }
      if (texts.empty() || texts.size() > 1024) {
        respond(fd, 400, "{\"error\":\"input must be string or array (1..1024)\"}", keep);
        if (keep) continue;
        break;
      }

      double t0 = now_ms();
      std::string data = "\"object\":\"list\",\"model\":\"eg2-npu-270m\",\"data\":[";
      bool bad = false, oversize = false;
      std::vector<double> mslist;
      for (size_t i = 0; i < texts.size(); ++i) {
        if (opts == g_opts_err && (long)texts[i].size() > g_max_chars) { oversize = true; break; }
        std::vector<float> vec;
        double ms = 0;
        int rc = embed_one(texts[i], opts, vec, ms);
        mslist.push_back(ms);
        if (rc != 0) { bad = true; xlog("embed fail idx=%zu st=%d len=%zu", i, rc, texts[i].size()); break; }
        if (i) data += ",";
        data += "{\"object\":\"embedding\",\"index\":" + std::to_string(i) + ",\"embedding\":";
        if (use_b64) {
          data += "\"" + b64(vec.data(), vec.size()) + "\"";
        } else {
          data += "[";
          char fbuf[32];
          for (size_t j = 0; j < vec.size(); ++j) {
            snprintf(fbuf, sizeof(fbuf), "%s%.6g", j ? "," : "", vec[j]);
            data += fbuf;
          }
          data += "]";
        }
        data += "}";
      }
      double total = now_ms() - t0;
      data += "]";

      if (oversize) {
        char buf[256];
        snprintf(buf, sizeof(buf), "{\"error\":\"input exceeds NPU_EMBED_MAX_CHARS=%ld; chunk client-side or pass overflow=chunk_avg\"}", g_max_chars);
        respond(fd, 422, buf, keep);
      } else if (bad) {
        respond(fd, 500, "{\"error\":\"engine compute failed\"}", keep);
      } else {
        std::string msarr = "\"x_npu_ms\":[";
        char fb[32];
        for (size_t i = 0; i < mslist.size(); ++i) {
          snprintf(fb, sizeof(fb), "%s%.1f", i ? "," : "", mslist[i]);
          msarr += fb;
        }
        msarr += "]";
        char tot[96];
        snprintf(tot, sizeof(tot), ",\"x_npu_ms_total\":%.1f,\"x_npu_overflow\":\"%s\"}", total, ov);
        respond(fd, 200, "{" + data + "," + msarr + tot, keep);
      }
      xlog("POST /v1/embeddings n=%zu total=%.1fms", texts.size(), total);
      if (!keep) break;
    }
    close(fd);
  }
  return 0;
}
