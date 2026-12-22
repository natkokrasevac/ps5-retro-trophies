// ps5fwdgen - Automatic RetroAchievements trophy sync on forwarder exit.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later

#include "exit_sync.hpp"

#include "config.hpp"
#include "json.hpp"

#include <pthread.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#if !defined(EXIT_SYNC_HOST_TEST)
#include <ps5/kernel.h>
#include <sys/sysctl.h>
#include <sys/user.h>

extern "C"
{
    int sceKernelGetAppInfo(pid_t pid, void *info);
    int sceUserServiceInitialize(void *params);
    int sceUserServiceGetInitialUser(std::int32_t *user_id);
    int sceKernelLoadStartModule(const char *path, std::size_t args, const void *argp,
                                 std::uint32_t flags, const void *opt, int *res);
    int sceKernelDlsym(int handle, const char *symbol, void **addrp);

    int sceNetInit(void);
    int sceNetPoolCreate(const char *name, int size, int flags);
    int sceNetPoolDestroy(int memid);
    int sceSslInit(std::size_t pool_size);
    int sceSslTerm(int ssl_ctx_id);
    int sceHttp2Init(int net_mem_id, int ssl_ctx_id, std::size_t pool_size, int max_conc_req);
    int sceHttp2Term(int http2_ctx_id);
    int sceHttp2CreateTemplate(int http2_ctx_id, const char *user_agent, int http_ver,
                               int is_auto_proxy_conf);
    int sceHttp2DeleteTemplate(int tmpl_id);
    int sceHttp2SetAutoRedirect(int tmpl_id, int is_enable);
    int sceHttp2SetConnectTimeOut(int tmpl_id, std::uint32_t usec);
    int sceHttp2SetRecvTimeOut(int tmpl_id, std::uint32_t usec);
    int sceHttp2SetSendTimeOut(int tmpl_id, std::uint32_t usec);
    int sceHttp2SetSslCallback(int tmpl_id,
                               int (*cb)(int libssl_id, std::uint32_t verify_err,
                                         void *const ssl_cert[], int cert_num, void *user_arg),
                               void *user_arg);
    int sceHttp2CreateRequestWithURL(int tmpl_id, const char *method, const char *url,
                                     std::uint64_t content_len);
    int sceHttp2DeleteRequest(int req_id);
    int sceHttp2SendRequest(int req_id, const void *post_data, std::size_t size);
    int sceHttp2GetStatusCode(int req_id, int *status_code);
    int sceHttp2ReadData(int req_id, void *data, std::size_t size);
}
#endif

namespace exit_sync
{

namespace
{

constexpr std::uint32_t kTrpData = 0x400;
constexpr std::uint32_t kTrpBlock = 0x420;
constexpr std::uint32_t kTrpHead = 0x40;
constexpr std::int64_t kEpochOffsetSec = 62135596800LL; // 0001-01-01 to 1970-01-01
constexpr std::uint32_t kWarningAchId = 101000001u;

#if !defined(EXIT_SYNC_HOST_TEST)
// The 12 RA-capable emulators supported by Forwarder Manager (used to wait for
// legacy handoff forwarders to finish before syncing).
constexpr const char *kRaEmulatorTitles[] = {
    "PPSA99169", // RetroArch
    "PPSA99203", // PS5SX2
    "PPSA99249", // Crux2
    "PPSA99764", // Porpoise GameCube
    "PPSA99248", // PSSwanStation
    "PPSA98510", // SwanStationPS5
    "PPSA99247", // PSFlyCast
    "PPSA99922", // Snes9x PS5
    "PPSA99921", // Genesis Plus GX PS5
    "PPSA99924", // FBNeo PS5
    "PPSA99925", // Beetle PCE PS5
    "PPSA99927", // Stella PS5
};
#endif

std::uint32_t be32(const unsigned char *p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

std::uint64_t be64(const unsigned char *p)
{
    return (static_cast<std::uint64_t>(be32(p)) << 32) | static_cast<std::uint64_t>(be32(p + 4));
}

void put32(unsigned char *p, std::uint32_t v)
{
    p[0] = static_cast<unsigned char>(v >> 24);
    p[1] = static_cast<unsigned char>(v >> 16);
    p[2] = static_cast<unsigned char>(v >> 8);
    p[3] = static_cast<unsigned char>(v);
}

void put64(unsigned char *p, std::uint64_t v)
{
    put32(p, static_cast<std::uint32_t>(v >> 32));
    put32(p + 4, static_cast<std::uint32_t>(v));
}

std::uint32_t ror32(std::uint32_t v, int bits)
{
    return (v >> bits) | (v << (32 - bits));
}

void sha256(const unsigned char *data, std::size_t size, unsigned char out[32])
{
    static constexpr std::uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
        0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
        0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
        0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
        0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
        0xc67178f2u};

    std::uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    auto block = [&](const unsigned char *p) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = be32(p + i * 4);
        for (int i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], k = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t t1 = k + (ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25)) +
                                     ((e & f) ^ (~e & g)) + kK[i] + w[i];
            const std::uint32_t t2 =
                (ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            k = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += k;
    };

    std::size_t at = 0;
    for (; at + 64 <= size; at += 64)
        block(data + at);
    unsigned char tail[128] = {};
    const std::size_t rest = size - at;
    if (rest > 0)
        std::memcpy(tail, data + at, rest);
    tail[rest] = 0x80;
    const std::size_t tail_size = (rest + 9 <= 64) ? 64 : 128;
    const std::uint64_t bits = static_cast<std::uint64_t>(size) * 8u;
    for (int i = 0; i < 8; ++i)
        tail[tail_size - 1 - static_cast<std::size_t>(i)] =
            static_cast<unsigned char>(bits >> (i * 8));
    for (std::size_t o = 0; o < tail_size; o += 64)
        block(tail + o);
    for (int i = 0; i < 8; ++i)
        put32(out + i * 4, h[i]);
}

bool is_all_zero(const unsigned char *p, std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i)
        if (p[i] != 0)
            return false;
    return true;
}

bool read_file_bytes(const std::string &path, std::vector<unsigned char> &out)
{
    out.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    unsigned char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.insert(out.end(), buf, buf + n);
    ::close(fd);
    return !out.empty();
}

bool read_file_text(const std::string &path, std::string &out)
{
    out.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return true;
}

bool write_file_atomic(const std::string &path, const unsigned char *data, std::size_t size)
{
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    std::size_t off = 0;
    while (off < size)
    {
        const ssize_t w = ::write(fd, data + off, size - off);
        if (w <= 0)
        {
            ::close(fd);
            (void)::unlink(tmp.c_str());
            return false;
        }
        off += static_cast<std::size_t>(w);
    }
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0)
    {
        (void)::unlink(tmp.c_str());
        return false;
    }
    return true;
}

bool read_trptitle_stream(const std::vector<unsigned char> &raw, std::vector<unsigned char> &out)
{
    out.clear();
    if (raw.size() < kTrpHead + kTrpBlock || std::memcmp(raw.data(), "T2PD", 4) != 0)
        return false;
    const std::size_t body = raw.size() - kTrpHead;
    if ((body % kTrpBlock) != 0)
        return false;
    const std::size_t n = body / kTrpBlock;
    out.resize(kTrpHead + n * kTrpData);
    std::memcpy(out.data(), raw.data(), kTrpHead);
    for (std::size_t i = 0; i < n; ++i)
    {
        const unsigned char *blk = raw.data() + kTrpHead + i * kTrpBlock;
        const unsigned char *stored = blk + kTrpData;
        if (!is_all_zero(blk, kTrpData))
        {
            unsigned char calc[32];
            sha256(blk, kTrpData, calc);
            if (std::memcmp(calc, stored, 32) != 0)
                return false;
        }
        else if (!is_all_zero(stored, 32))
        {
            return false;
        }
        std::memcpy(out.data() + kTrpHead + i * kTrpData, blk, kTrpData);
    }
    return true;
}

bool write_trptitle_from_stream(const std::vector<unsigned char> &stream,
                                std::vector<unsigned char> &out_raw)
{
    if (stream.size() < kTrpHead + kTrpData || ((stream.size() - kTrpHead) % kTrpData) != 0)
        return false;
    const std::size_t n = (stream.size() - kTrpHead) / kTrpData;
    out_raw.assign(kTrpHead + n * kTrpBlock, 0);
    std::memcpy(out_raw.data(), stream.data(), kTrpHead);
    for (std::size_t i = 0; i < n; ++i)
    {
        const unsigned char *src = stream.data() + kTrpHead + i * kTrpData;
        unsigned char *dst = out_raw.data() + kTrpHead + i * kTrpBlock;
        std::memcpy(dst, src, kTrpData);
        if (!is_all_zero(src, kTrpData))
            sha256(src, kTrpData, dst + kTrpData);
    }
    return true;
}

std::size_t find_record(const unsigned char *s, std::size_t size, std::uint32_t kind,
                        std::uint32_t payload_size, std::size_t start)
{
    const std::size_t begin = start < kTrpHead ? kTrpHead : start;
    for (std::size_t p = begin; p + 0x10 <= size; p += 0x10)
    {
        if (be32(s + p) == kind && be32(s + p + 4) == payload_size &&
            be32(s + p + 8) == 0 && be32(s + p + 12) == 0)
            return p;
    }
    return 0;
}

bool is_earned_in_stream(const unsigned char *s, std::size_t size, std::uint32_t id)
{
    for (std::size_t at = find_record(s, size, 0x800, 0x50, 0); at != 0;
         at = find_record(s, size, 0x800, 0x50, at + 0x60))
    {
        if (at + 0x60 <= size && be32(s + at + 0x10) == id)
            return be32(s + at + 0x14) == 0x11;
    }
    return false;
}

bool unlock_in_stream(unsigned char *s, std::size_t size, std::uint32_t id, std::uint64_t when_us)
{
    const std::size_t h = find_record(s, size, 0x2, 0x60, 0);
    const std::size_t r6 = find_record(s, size, 0x600, 0x1f0, 0);
    const std::size_t r7 = find_record(s, size, 0x700, 0xb0, 0);
    if (h == 0 || r6 == 0 || r7 == 0 || id >= 128)
        return false;
    std::size_t o = 0;
    for (std::size_t at = find_record(s, size, 0x800, 0x50, 0); at != 0;
         at = find_record(s, size, 0x800, 0x50, at + 0x60))
    {
        if (at + 0x60 <= size && be32(s + at + 0x10) == id)
        {
            o = at;
            break;
        }
    }
    if (o == 0 || o + 0x60 > size || be32(s + o + 0x14) == 0x11)
        return false;
    static const unsigned char kTrailer[16] = {0x55, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 1};
    put32(s + o + 0x14, 0x11);
    put32(s + o + 0x18, 0x2000);
    put64(s + o + 0x20, when_us);
    put64(s + o + 0x30, when_us);
    std::memcpy(s + o + 0x40, kTrailer, 16);

    const std::size_t bitmaps[3] = {r6 + 0x80, r6 + 0x180, r7 + 0x40};
    for (std::size_t bm : bitmaps)
        s[bm + id / 8] |= static_cast<unsigned char>(1u << (id % 8));

    std::uint64_t last = be64(s + r6 + 0x40);
    if (when_us > last)
        last = when_us;
    const std::size_t lasts[3] = {r6 + 0x40, r6 + 0x70, r7 + 0x20};
    for (std::size_t lo : lasts)
        put64(s + lo, last);

    if (when_us > be64(s + h + 0x20))
    {
        put64(s + h + 0x20, when_us);
        put64(s + h + 0x28, 0);
    }
    put64(s + h + 0x18, be64(s + h + 0x18) + 2);
    put64(s + r6 + 0x10, be64(s + r6 + 0x10) + 1);
    return true;
}

std::string trim(const std::string &s)
{
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    std::string out = s.substr(a, b - a);
    if (out.size() >= 2 && out.front() == '"' && out.back() == '"')
        out = out.substr(1, out.size() - 2);
    return out;
}

std::string url_encode(const std::string &s)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

std::int64_t parse_ra_timestamp(std::string_view ts)
{
    const std::string copy(ts);
    int Y = 0, M = 0, D = 0, h = 0, m = 0, s = 0;
    if (std::sscanf(copy.c_str(), "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &s) != 6)
        return 0;
    if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31)
        return 0;
    std::int64_t y = Y - (M <= 2 ? 1 : 0);
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const std::int64_t yoe = y - era * 400;
    const std::int64_t doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const std::int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + static_cast<std::int64_t>(h) * 3600 +
           static_cast<std::int64_t>(m) * 60 + static_cast<std::int64_t>(s);
}

bool parse_ini_kv(const std::string &path, const char *k1, const char *k2, std::string &v1,
                  std::string &v2)
{
    std::string text;
    if (!read_file_text(path, text))
        return false;
    std::string a, b;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos)
            nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key == k1)
            a = val;
        else if (key == k2)
            b = val;
    }
    if (a.empty() || b.empty())
        return false;
    v1 = std::move(a);
    v2 = std::move(b);
    return true;
}

struct RaCreds
{
    std::string username;
    std::string token;
    std::string api_key;
    bool hardcore_only = false;
    bool native_toasts = true;
};

RaCreds load_ra_creds(const std::string &root_prefix)
{
    RaCreds c;
    const std::string data_root = root_prefix + "/data";
    struct Candidate
    {
        const char *rel;
        const char *uk;
        const char *tk;
    };
    static constexpr Candidate kCandidates[] = {
        {"/PCSX2/achievements-secrets.ini", "Username", "Token"},
        {"/Crux2/achievements-secrets.ini", "Username", "Token"},
        {"/PSSwanStation/settings.ini", "Username", "Token"},
        {"/SwanStationPS5/settings.ini", "Username", "Token"},
        {"/retroarch/retroarch.cfg", "cheevos_username", "cheevos_token"},
    };
    for (const Candidate &cand : kCandidates)
    {
        if (parse_ini_kv(data_root + cand.rel, cand.uk, cand.tk, c.username, c.token))
            break;
    }

    // Overlay standalone ps5-retro-trophies settings (/data/ps5-retro-trophies/settings.ini)
    const rt::Config cfg = rt::load_config(root_prefix);
    if (!cfg.ra_username.empty())
    {
        if (cfg.ra_username != c.username)
            c.token.clear();
        c.username = cfg.ra_username;
    }
    if (!cfg.ra_api_key.empty())
        c.api_key = cfg.ra_api_key;
    c.hardcore_only = cfg.hardcore_only;
    c.native_toasts = cfg.native_trophy_popups;
    return c;
}

std::string json_escape(const std::string &s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c >= 0x20)
                out.push_back(static_cast<char>(c));
            break;
        }
    }
    return out;
}

struct UcpTrophyMeta
{
    std::string name;
    int grade = 4; // 1=P, 2=G, 3=S, 4=B
};

// Extract trophy names & grades from TROPHY.UCP (tropmeta_en-US.json + tropconf.json).
std::unordered_map<std::uint32_t, UcpTrophyMeta> load_ucp_meta(const std::string &ucp_path)
{
    std::unordered_map<std::uint32_t, UcpTrophyMeta> out;
    std::vector<unsigned char> ucp;
    if (!read_file_bytes(ucp_path, ucp) || ucp.size() < 0x40)
        return out;
    const std::uint32_t count = be32(ucp.data() + 0x10);
    if (count == 0 || count > 256 || 0x40u + static_cast<std::size_t>(count) * 0x40u > ucp.size())
        return out;

    auto extract_file = [&](const char *fname, std::string &text) -> bool {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const unsigned char *ent = ucp.data() + 0x40u + static_cast<std::size_t>(i) * 0x40u;
            if (std::strncmp(reinterpret_cast<const char *>(ent), fname, 32) == 0)
            {
                const std::uint64_t off = be64(ent + 0x20);
                const std::uint64_t sz = be64(ent + 0x28);
                if (off + sz <= ucp.size())
                {
                    text.assign(reinterpret_cast<const char *>(ucp.data() + off),
                                static_cast<std::size_t>(sz));
                    return true;
                }
            }
        }
        return false;
    };

    std::string meta_text;
    if (extract_file("tropmeta_en-US.json", meta_text))
    {
        json::Value root;
        if (json::parse(meta_text, root) && root.is_object())
        {
            const json::Value *md = root.find("metadata");
            const json::Value *arr = md && md->is_object() ? md->find("trophyMetadata") : nullptr;
            if (arr && arr->is_array())
            {
                for (const json::Value &v : arr->items())
                {
                    if (!v.is_object())
                        continue;
                    const json::Value *idv = v.find("id");
                    const json::Value *nv = v.find("name");
                    if (idv && idv->is_string() && nv && nv->is_string())
                    {
                        const auto tid = static_cast<std::uint32_t>(
                            std::strtoul(std::string(idv->as_string()).c_str(), nullptr, 10));
                        out[tid].name = std::string(nv->as_string());
                    }
                }
            }
        }
    }

    std::string conf_text;
    if (extract_file("tropconf.json", conf_text))
    {
        json::Value root;
        if (json::parse(conf_text, root) && root.is_object())
        {
            const json::Value *arr = root.find("trophies");
            if (arr && arr->is_array())
            {
                for (const json::Value &v : arr->items())
                {
                    if (!v.is_object())
                        continue;
                    const json::Value *idv = v.find("id");
                    const json::Value *gv = v.find("grade");
                    if (idv && idv->is_string() && gv && gv->is_string() && !gv->as_string().empty())
                    {
                        const auto tid = static_cast<std::uint32_t>(
                            std::strtoul(std::string(idv->as_string()).c_str(), nullptr, 10));
                        const char ch = gv->as_string()[0];
                        int g = 4;
                        if (ch == 'P')
                            g = 1;
                        else if (ch == 'G')
                            g = 2;
                        else if (ch == 'S')
                            g = 3;
                        out[tid].grade = g;
                    }
                }
            }
        }
    }
    return out;
}

bool send_native_trophy_toast(const std::string &set_id, const std::string &game_name,
                              std::uint32_t trophy_id, const std::string &trophy_name,
                              int grade, int progress_percent,
                              const int unlocked_by_grade[5], const LogFn &log_fn)
{
#if !defined(EXIT_SYNC_HOST_TEST)
    using NotifyFn = int (*)(int user_id, bool is_logged, const char *payload);
    static NotifyFn fn = nullptr;
    static int s_handle = -1;
    static int s_dlsym_rc = -1;
    static bool resolved = false;
    if (!resolved)
    {
        resolved = true;
        s_handle = sceKernelLoadStartModule("/system/common/lib/libSceNotification.sprx", 0,
                                            nullptr, 0, nullptr, nullptr);
        void *sym = nullptr;
        if (s_handle >= 0)
        {
            s_dlsym_rc = sceKernelDlsym(s_handle, "sceNotificationSend", &sym);
            if (s_dlsym_rc == 0 && sym != nullptr)
            {
                fn = reinterpret_cast<NotifyFn>(sym);
            }
            else
            {
                const std::intptr_t kaddr = kernel_dynlib_dlsym(
                    ::getpid(), static_cast<std::uint32_t>(s_handle), "sceNotificationSend");
                if (kaddr != 0)
                {
                    fn = reinterpret_cast<NotifyFn>(kaddr);
                    s_dlsym_rc = 0;
                }
            }
        }
    }
    if (fn == nullptr)
    {
        if (log_fn)
        {
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "native-toast: resolve failed (handle=0x%x, dlsym_rc=0x%x)",
                          static_cast<unsigned>(s_handle), static_cast<unsigned>(s_dlsym_rc));
            log_fn(buf);
        }
        return false;
    }

    static constexpr const char *kGradeIcons[5] = {"", "trophy_grade1_platinum",
                                                   "trophy_grade2_gold", "trophy_grade3_silver",
                                                   "trophy_grade4_bronze"};
    const char *grade_icon = (grade >= 1 && grade <= 4) ? kGradeIcons[grade] : kGradeIcons[4];
    const char *sound = (grade == 1) ? "psfx_platinum_trophy_toast" : "psfx_trophy_toast";

    const std::time_t now = std::time(nullptr);
    char created[40] = {};
    std::tm utc = {};
    ::gmtime_r(&now, &utc);
    std::strftime(created, sizeof(created), "%Y-%m-%dT%H:%M:%S.000Z", &utc);

    char icon[128];
    char set_icon[128];
    std::snprintf(icon, sizeof(icon), "trp2://localfile/%s/trophies/%u/icon", set_id.c_str(),
                  trophy_id);
    std::snprintf(set_icon, sizeof(set_icon), "trp2://localfile/%s/icon", set_id.c_str());

    const std::string safe_name = json_escape(trophy_name.empty() ? "Trophy" : trophy_name);
    const std::string safe_game = json_escape(game_name);

    std::string payload;
    payload.reserve(1024);
    payload += "{\"rawData\":{\"bundleName\":\"local:Trophy\",\"channelType\":\"Trophies\","
               "\"isImmediate\":true,\"priority\":1,\"soundEffect\":\"";
    payload += sound;
    payload += "\",\"toastOverwriteType\":\"No\",\"useCaseId\":\"NUC55\","
               "\"platformViews\":{\"previewDisabled\":{\"viewData\":{\"icon\":{\"parameters\":{"
               "\"icon\":\"trophies\"},\"type\":\"Predefined\"},\"message\":{\"body\":\"Trophy "
               "earned!\"}}}},\"viewData\":{\"icon\":{\"parameters\":{\"url\":\"";
    payload += icon;
    payload += "\"},\"type\":\"Url\"},\"message\":{\"body\":\"\xEF\xA3\xA1 ";
    payload += safe_name;
    payload += "\"},\"parameters\":{\"game\":{\"progressText\":\"";
    payload += std::to_string(progress_percent);
    payload += "%\",\"trophySetIcon\":\"";
    payload += set_icon;
    payload += "\",\"trophySetName\":\"";
    payload += safe_game;
    payload += "\",\"unlockedBronze\":";
    payload += std::to_string(unlocked_by_grade[4]);
    payload += ",\"unlockedGold\":";
    payload += std::to_string(unlocked_by_grade[2]);
    payload += ",\"unlockedPlatinum\":";
    payload += std::to_string(unlocked_by_grade[1]);
    payload += ",\"unlockedSilver\":";
    payload += std::to_string(unlocked_by_grade[3]);
    payload += "},\"label\":{\"earned\":\"Earned\",\"progress\":\"Total trophy progress\"},"
               "\"secondaryText\":\"";
    payload += safe_game;
    payload += "\",\"trophy\":{\"gradeIcon\":\"";
    payload += grade_icon;
    payload += "\",\"name\":\"";
    payload += safe_name;
    payload += "\",\"uri\":\"";
    payload += icon;
    payload += "\"},\"useCaseId\":\"NUC55\"},\"subMessage\":{\"body\":\"Trophy earned!\"}},"
               "\"viewTemplateType\":\"InteractiveToastTrophy\"},\"createdDateTime\":\"";
    payload += created;
    payload += "\",\"localNotificationId\":\"";
    payload += std::to_string(static_cast<long>(now));
    payload += std::to_string(trophy_id);
    payload += "\"}";
    const int send_rc = fn(0xFE, true, payload.c_str());
    if (send_rc != 0 && log_fn)
    {
        char buf[192];
        std::snprintf(buf, sizeof(buf), "native-toast: set=%s tid=%u send_rc=0x%x",
                      set_id.c_str(), trophy_id, static_cast<unsigned>(send_rc));
        log_fn(buf);
    }
    return send_rc == 0;
#else
    (void)set_id;
    (void)game_name;
    (void)trophy_id;
    (void)trophy_name;
    (void)grade;
    (void)progress_percent;
    (void)unlocked_by_grade;
    (void)log_fn;
    return true;
#endif
}

std::string find_tile_dir(const std::string &root_prefix, const std::string &title_id)
{
    std::string lnk;
    if (read_file_text(root_prefix + "/user/app/" + title_id + "/mount.lnk", lnk))
    {
        lnk = trim(lnk);
        if (!lnk.empty())
        {
            struct stat st = {};
            if (::stat((lnk + "/ra-trophies.json").c_str(), &st) == 0)
                return lnk;
        }
    }
    const rt::Config cfg = rt::load_config(root_prefix);
    const std::string base = cfg.forwarders_root.empty() ? "/data/homebrew" : cfg.forwarders_root;
    return root_prefix + base + "/" + title_id;
}

std::string detect_user_hex_for_set(const std::string &root_prefix, const std::string &np_comm_id,
                                    const std::string &override_hex)
{
    if (!override_hex.empty())
        return override_hex;
#if !defined(EXIT_SYNC_HOST_TEST)
    static bool user_svc_init = false;
    if (!user_svc_init)
    {
        (void)sceUserServiceInitialize(nullptr);
        user_svc_init = true;
    }
    std::int32_t uid = 0;
    if (sceUserServiceGetInitialUser(&uid) == 0 && uid != 0)
    {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%08x", static_cast<unsigned>(uid));
        const std::string p = root_prefix + "/user/home/" + hex + "/trophy2/nobackup/data/" +
                              np_comm_id + "/TRPTITLE.DAT";
        struct stat st = {};
        if (::stat(p.c_str(), &st) == 0)
            return hex;
    }
#endif
    const std::string home = root_prefix + "/user/home";
    DIR *d = ::opendir(home.c_str());
    if (d == nullptr)
        return {};
    std::string found;
    while (const dirent *ent = ::readdir(d))
    {
        if (ent->d_name[0] == '.')
            continue;
        const std::string p = home + "/" + ent->d_name + "/trophy2/nobackup/data/" + np_comm_id +
                              "/TRPTITLE.DAT";
        struct stat st = {};
        if (::stat(p.c_str(), &st) == 0)
        {
            found = ent->d_name;
            break;
        }
    }
    ::closedir(d);
    return found;
}

#if !defined(EXIT_SYNC_HOST_TEST)
int accept_ssl_cb(int, std::uint32_t, void *const[], int, void *)
{
    return 0; // accept valid Cloudflare/RA chain even on older PS5 CA_LIST.cer / drifted RTC
}

bool buf_contains_title_id(const char *buf, std::size_t len, const char *title_id)
{
    const std::size_t tid_len = std::strlen(title_id);
    if (tid_len == 0 || len <= tid_len)
        return false;
    for (std::size_t i = 0; i + tid_len < len; ++i)
    {
        if (std::memcmp(buf + i, title_id, tid_len) == 0 && buf[i + tid_len] == '\0')
            return true;
    }
    return false;
}

std::vector<std::string> running_title_ids(const std::vector<std::string> &candidates)
{
    std::vector<std::string> found;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    std::size_t buf_size = 0;
    if (::sysctl(mib, 4, nullptr, &buf_size, nullptr, 0) != 0 || buf_size == 0)
        return found;
    std::vector<char> buf(buf_size);
    if (::sysctl(mib, 4, buf.data(), &buf_size, nullptr, 0) != 0)
        return found;
    for (std::size_t off = 0; off + sizeof(struct kinfo_proc) <= buf_size;)
    {
        const auto *ki = reinterpret_cast<const struct kinfo_proc *>(buf.data() + off);
        if (ki->ki_structsize <= 0)
            break;
        off += static_cast<std::size_t>(ki->ki_structsize);
        if (ki->ki_pid <= 1 || ki->ki_stat == SZOMB)
            continue;
        char app_info[256] = {};
        if (sceKernelGetAppInfo(ki->ki_pid, app_info) != 0)
            continue;
        for (const std::string &tid : candidates)
        {
            if (buf_contains_title_id(app_info, sizeof(app_info), tid.c_str()))
            {
                if (std::find(found.begin(), found.end(), tid) == found.end())
                    found.push_back(tid);
            }
        }
    }
    return found;
}
#endif

} // namespace

bool apply_unlocks_to_trptitle_file(const std::string &trptitle_path,
                                    const std::vector<UnlockEntry> &unlocks,
                                    std::vector<std::uint32_t> &out_newly_unlocked_ids,
                                    int &out_total_unlocked, int &out_progress_percent,
                                    int out_unlocked_by_grade[5], std::string &error)
{
    out_newly_unlocked_ids.clear();
    out_total_unlocked = 0;
    out_progress_percent = 0;
    for (int i = 0; i < 5; ++i)
        out_unlocked_by_grade[i] = 0;

    std::vector<unsigned char> raw;
    if (!read_file_bytes(trptitle_path, raw))
    {
        error = "cannot read TRPTITLE.DAT";
        return false;
    }
    std::vector<unsigned char> s;
    if (!read_trptitle_stream(raw, s))
    {
        error = "invalid or corrupted TRPTITLE.DAT";
        return false;
    }

    const std::int64_t now_sec = static_cast<std::int64_t>(std::time(nullptr));
    std::int64_t latest_sec = now_sec;
    bool changed = false;
    for (const UnlockEntry &u : unlocks)
    {
        if (u.trophy_id == 0 || u.trophy_id >= 128)
            continue;
        const std::int64_t ts = u.unix_time > 0 ? u.unix_time : now_sec;
        if (ts > latest_sec)
            latest_sec = ts;
        const std::uint64_t when_us =
            static_cast<std::uint64_t>(ts + kEpochOffsetSec) * 1000000ULL;
        if (unlock_in_stream(s.data(), s.size(), u.trophy_id, when_us))
        {
            out_newly_unlocked_ids.push_back(u.trophy_id);
            changed = true;
        }
    }

    // Auto-unlock Platinum (0) if 0x500 defines it and all non-platinum trophies are unlocked.
    bool has_plat = false;
    bool all_non_plat = true;
    int non_plat_count = 0;
    for (std::size_t at = find_record(s.data(), s.size(), 0x500, 0xc0, 0); at != 0;
         at = find_record(s.data(), s.size(), 0x500, 0xc0, at + 0xd0))
    {
        if (at + 0xd0 > s.size())
            break;
        const std::uint32_t tid = be32(s.data() + at + 0x10);
        const std::uint32_t grade = be32(s.data() + at + 0x14);
        if (tid == 0 && grade == 1)
        {
            has_plat = true;
        }
        else if (tid < 128)
        {
            ++non_plat_count;
            if (!is_earned_in_stream(s.data(), s.size(), tid))
                all_non_plat = false;
        }
    }
    if (has_plat && non_plat_count > 0 && all_non_plat &&
        !is_earned_in_stream(s.data(), s.size(), 0))
    {
        const std::uint64_t when_us =
            static_cast<std::uint64_t>(latest_sec + kEpochOffsetSec) * 1000000ULL;
        if (unlock_in_stream(s.data(), s.size(), 0, when_us))
        {
            out_newly_unlocked_ids.push_back(0);
            changed = true;
        }
    }

    // Compute progress % and per-grade unlocked counts from 0x500 + 0x800
    static constexpr int kPoints[5] = {0, 0, 90, 30, 15};
    int earned_pts = 0;
    int total_pts = 0;
    for (std::size_t at = find_record(s.data(), s.size(), 0x500, 0xc0, 0); at != 0;
         at = find_record(s.data(), s.size(), 0x500, 0xc0, at + 0xd0))
    {
        if (at + 0xd0 > s.size())
            break;
        const std::uint32_t tid = be32(s.data() + at + 0x10);
        const std::uint32_t g = be32(s.data() + at + 0x14);
        if (tid < 128 && g >= 1 && g <= 4)
        {
            total_pts += kPoints[g];
            if (is_earned_in_stream(s.data(), s.size(), tid))
            {
                ++out_total_unlocked;
                ++out_unlocked_by_grade[g];
                earned_pts += kPoints[g];
            }
        }
    }
    out_progress_percent = total_pts > 0 ? (earned_pts * 100) / total_pts : 0;

    if (changed)
    {
        std::vector<unsigned char> packed;
        if (!write_trptitle_from_stream(s, packed))
        {
            error = "failed to re-hash TRPTITLE.DAT";
            return false;
        }
        if (!write_file_atomic(trptitle_path, packed.data(), packed.size()))
        {
            error = "failed to write TRPTITLE.DAT";
            return false;
        }
    }
    return true;
}

bool ps5_https_get(const std::string &url, std::string &out_body, int &out_status,
                   std::string &out_err)
{
    out_body.clear();
    out_status = 0;
#if defined(EXIT_SYNC_HOST_TEST)
    (void)url;
    out_err = "ps5_https_get unavailable on host";
    return false;
#else
    static pthread_mutex_t s_http_mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&s_http_mu);
    struct UnlockGuard
    {
        pthread_mutex_t *m;
        ~UnlockGuard() { pthread_mutex_unlock(m); }
    } guard{&s_http_mu};

    (void)sceNetInit();
    const int net_id = sceNetPoolCreate("fwd_ra_sync", 64 * 1024, 0);
    if (net_id < 0)
    {
        out_err = "sceNetPoolCreate failed";
        return false;
    }
    const int ssl_id = sceSslInit(512 * 1024);
    if (ssl_id < 0)
    {
        (void)sceNetPoolDestroy(net_id);
        out_err = "sceSslInit failed";
        return false;
    }
    const int http_id = sceHttp2Init(net_id, ssl_id, 512 * 1024, 2);
    if (http_id < 0)
    {
        (void)sceSslTerm(ssl_id);
        (void)sceNetPoolDestroy(net_id);
        out_err = "sceHttp2Init failed";
        return false;
    }

    bool ok = false;
    const int tmpl_id = sceHttp2CreateTemplate(http_id, "ps5fwdgen/1.0", 3, 1);
    if (tmpl_id >= 0)
    {
        (void)sceHttp2SetAutoRedirect(tmpl_id, 1);
        (void)sceHttp2SetConnectTimeOut(tmpl_id, 8 * 1000000u);
        (void)sceHttp2SetSendTimeOut(tmpl_id, 10 * 1000000u);
        (void)sceHttp2SetRecvTimeOut(tmpl_id, 15 * 1000000u);
        (void)sceHttp2SetSslCallback(tmpl_id, &accept_ssl_cb, nullptr);

        const int req_id = sceHttp2CreateRequestWithURL(tmpl_id, "GET", url.c_str(), 0);
        if (req_id >= 0)
        {
            const int src = sceHttp2SendRequest(req_id, nullptr, 0);
            if (src == 0)
            {
                if (sceHttp2GetStatusCode(req_id, &out_status) == 0 && out_status == 200)
                {
                    char buf[4096];
                    int n = 0;
                    while ((n = sceHttp2ReadData(req_id, buf, sizeof(buf))) > 0)
                    {
                        out_body.append(buf, static_cast<std::size_t>(n));
                        if (out_body.size() > 16 * 1024 * 1024)
                            break;
                    }
                    ok = (n >= 0);
                    if (!ok)
                        out_err = "sceHttp2ReadData failed";
                }
                else
                {
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "HTTP status %d", out_status);
                    out_err = msg;
                }
            }
            else
            {
                char msg[64];
                std::snprintf(msg, sizeof(msg), "sceHttp2SendRequest rc=0x%x",
                              static_cast<unsigned>(src));
                out_err = msg;
            }
            (void)sceHttp2DeleteRequest(req_id);
        }
        else
        {
            out_err = "sceHttp2CreateRequestWithURL failed";
        }
        (void)sceHttp2DeleteTemplate(tmpl_id);
    }
    else
    {
        out_err = "sceHttp2CreateTemplate failed";
    }

    (void)sceHttp2Term(http_id);
    (void)sceSslTerm(ssl_id);
    (void)sceNetPoolDestroy(net_id);
    return ok;
#endif
}

SyncOutcome sync_title_on_exit(const std::string &title_id, const HttpGetFn &http_get,
                               const LogFn &log_fn, const std::string &root_prefix,
                               const std::string &user_hex_override)
{
    SyncOutcome res;
    auto log = [&](const std::string &s) {
        if (log_fn)
            log_fn(s.c_str());
    };

    const std::string tile_dir = find_tile_dir(root_prefix, title_id);
    const std::string state_path = tile_dir + "/ra-trophies.json";
    std::string state_text;
    json::Value state_json;
    bool has_state = read_file_text(state_path, state_text) &&
                     json::parse(state_text, state_json) && state_json.is_object();
    if (!has_state)
    {
        // Fall back to ps5-retro-trophies' central trophies.json for tiles linked via
        // the Web Dashboard that don't have a per-tile ra-trophies.json yet.
        std::string idx_text;
        json::Value idx_json;
        if ((read_file_text(root_prefix + "/user/data/ps5-retro-trophies/trophies.json", idx_text) ||
             read_file_text(root_prefix + "/data/ps5-retro-trophies/trophies.json", idx_text)) &&
            json::parse(idx_text, idx_json) && idx_json.is_object())
        {
            if (const json::Value *entry = idx_json.find(title_id); entry && entry->is_object())
            {
                state_json = *entry;
                has_state = true;
            }
        }
    }
    if (!has_state)
    {
        res.error = "missing ra-trophies.json for " + title_id;
        return res;
    }

    std::uint32_t game_id = 0;
    if (const json::Value *v = state_json.find("ra_game_id"); v && v->is_number())
        game_id = static_cast<std::uint32_t>(v->as_number());
    if (const json::Value *v = state_json.find("np_comm_id"); v && v->is_string())
        res.np_comm_id = std::string(v->as_string());
    if (const json::Value *v = state_json.find("game_title"); v && v->is_string())
        res.game_title = std::string(v->as_string());
    if (res.game_title.empty())
        res.game_title = title_id;

    if (game_id == 0 || res.np_comm_id.size() < 9 ||
        std::strncmp(res.np_comm_id.c_str(), "NPWR8", 5) != 0)
    {
        res.error = "invalid ra_game_id or non-NPWR8 set id";
        return res;
    }

    std::vector<std::uint32_t> ach_ids;
    if (const json::Value *arr = state_json.find("ach_ids"); arr && arr->is_array())
    {
        for (const json::Value &item : arr->items())
            if (item.is_number())
                ach_ids.push_back(static_cast<std::uint32_t>(item.as_number()));
    }

    const RaCreds creds = load_ra_creds(root_prefix);
    if (creds.username.empty() || (creds.api_key.empty() && creds.token.empty()))
    {
        res.error = "no RetroAchievements credentials found";
        return res;
    }

    std::vector<UnlockEntry> unlocks;
    bool fetched = false;
    bool ach_ids_updated = false;

    // Path 1: Web API key (single request gives exact sorted order + exact timestamps)
    if (!creds.api_key.empty())
    {
        const std::string url =
            "https://retroachievements.org/API/API_GetGameInfoAndUserProgress.php?g=" +
            std::to_string(game_id) + "&u=" + url_encode(creds.username) +
            "&y=" + url_encode(creds.api_key);
        std::string body, err;
        int status = 0;
        if (http_get(url, body, status, err))
        {
            json::Value root;
            if (json::parse(body, root) && root.is_object())
            {
                const json::Value *achs = root.find("Achievements");
                if (achs && achs->is_object())
                {
                    struct Item
                    {
                        std::uint32_t id = 0;
                        int order = 0;
                        std::int64_t earned = 0;
                    };
                    std::vector<Item> items;
                    for (const auto &[_, v] : achs->members())
                    {
                        if (!v.is_object())
                            continue;
                        Item it;
                        if (const json::Value *idv = v.find("ID"); idv && idv->is_number())
                            it.id = static_cast<std::uint32_t>(idv->as_number());
                        if (it.id == 0 || it.id == kWarningAchId)
                            continue;
                        if (const json::Value *ov = v.find("DisplayOrder"); ov && ov->is_number())
                            it.order = static_cast<int>(ov->as_number());
                        if (const json::Value *hc = v.find("DateEarnedHardcore");
                            hc && hc->is_string() && !hc->as_string().empty())
                            it.earned = parse_ra_timestamp(hc->as_string());
                        if (it.earned == 0 && !creds.hardcore_only)
                        {
                            if (const json::Value *sc = v.find("DateEarned");
                                sc && sc->is_string() && !sc->as_string().empty())
                                it.earned = parse_ra_timestamp(sc->as_string());
                        }
                        items.push_back(it);
                    }
                    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
                        return a.order != b.order ? a.order < b.order : a.id < b.id;
                    });
                    if (items.size() > 127)
                        items.resize(127);

                    if (ach_ids.empty())
                    {
                        ach_ids.reserve(items.size());
                        for (const Item &it : items)
                            ach_ids.push_back(it.id);
                        ach_ids_updated = true;
                    }
                    std::unordered_map<std::uint32_t, std::uint32_t> ra_to_ps5;
                    for (std::size_t i = 0; i < ach_ids.size(); ++i)
                        ra_to_ps5[ach_ids[i]] = static_cast<std::uint32_t>(i + 1);
                    for (const Item &it : items)
                    {
                        if (it.earned <= 0)
                            continue;
                        auto found = ra_to_ps5.find(it.id);
                        if (found != ra_to_ps5.end())
                            unlocks.push_back({found->second, it.earned});
                    }
                    fetched = true;
                }
            }
        }
        else
        {
            log("exit-sync Web API failed (" + err + "), trying token fallback");
        }
    }

    // Path 2: Emulator token (dorequest.php?r=unlocks; zero API key needed!)
    if (!fetched && !creds.token.empty())
    {
        if (ach_ids.empty())
        {
            const std::string patch_url = "https://retroachievements.org/dorequest.php?r=patch&u=" +
                                          url_encode(creds.username) +
                                          "&t=" + url_encode(creds.token) +
                                          "&g=" + std::to_string(game_id);
            std::string pbody, perr;
            int pstatus = 0;
            if (!http_get(patch_url, pbody, pstatus, perr))
            {
                res.error = "RA patch fetch failed: " + perr;
                return res;
            }
            json::Value proot;
            if (!json::parse(pbody, proot) || !proot.is_object())
            {
                res.error = "RA patch JSON invalid";
                return res;
            }
            const json::Value *pd = proot.find("PatchData");
            const json::Value *achs = pd && pd->is_object() ? pd->find("Achievements") : nullptr;
            if (!achs || !achs->is_array())
            {
                res.error = "RA patch missing Achievements";
                return res;
            }
            struct PItem
            {
                std::uint32_t id = 0;
                int order = 0;
            };
            std::vector<PItem> pitems;
            for (const json::Value &v : achs->items())
            {
                if (!v.is_object())
                    continue;
                int flags = 3;
                if (const json::Value *fv = v.find("Flags"); fv && fv->is_number())
                    flags = static_cast<int>(fv->as_number());
                if (flags != 3)
                    continue;
                PItem pi;
                if (const json::Value *idv = v.find("ID"); idv && idv->is_number())
                    pi.id = static_cast<std::uint32_t>(idv->as_number());
                if (pi.id == 0 || pi.id == kWarningAchId)
                    continue;
                if (const json::Value *ov = v.find("DisplayOrder"); ov && ov->is_number())
                    pi.order = static_cast<int>(ov->as_number());
                pitems.push_back(pi);
            }
            std::sort(pitems.begin(), pitems.end(), [](const PItem &a, const PItem &b) {
                return a.order != b.order ? a.order < b.order : a.id < b.id;
            });
            if (pitems.size() > 127)
                pitems.resize(127);
            for (const PItem &pi : pitems)
                ach_ids.push_back(pi.id);
            ach_ids_updated = !ach_ids.empty();
        }

        const std::string unlocks_url =
            "https://retroachievements.org/dorequest.php?r=unlocks&u=" +
            url_encode(creds.username) + "&t=" + url_encode(creds.token) +
            "&g=" + std::to_string(game_id) + "&h=" + (creds.hardcore_only ? "1" : "0");
        std::string ubody, uerr;
        int ustatus = 0;
        if (!http_get(unlocks_url, ubody, ustatus, uerr))
        {
            res.error = "RA unlocks fetch failed: " + uerr;
            return res;
        }
        json::Value uroot;
        if (!json::parse(ubody, uroot) || !uroot.is_object())
        {
            res.error = "RA unlocks JSON invalid";
            return res;
        }
        if (const json::Value *okv = uroot.find("Success"); okv && okv->is_bool() && !okv->as_bool())
        {
            res.error = "RA unlocks returned Success=false";
            return res;
        }
        std::unordered_map<std::uint32_t, std::uint32_t> ra_to_ps5;
        for (std::size_t i = 0; i < ach_ids.size(); ++i)
            ra_to_ps5[ach_ids[i]] = static_cast<std::uint32_t>(i + 1);
        if (const json::Value *uarr = uroot.find("UserUnlocks"); uarr && uarr->is_array())
        {
            const std::int64_t now_sec = static_cast<std::int64_t>(std::time(nullptr));
            for (const json::Value &v : uarr->items())
            {
                if (!v.is_number())
                    continue;
                const auto ra_id = static_cast<std::uint32_t>(v.as_number());
                auto it = ra_to_ps5.find(ra_id);
                if (it != ra_to_ps5.end())
                    unlocks.push_back({it->second, now_sec});
            }
        }
        fetched = true;
    }

    if (!fetched)
    {
        res.error = "could not fetch RetroAchievements unlocks";
        return res;
    }

    const std::string uid = detect_user_hex_for_set(root_prefix, res.np_comm_id, user_hex_override);
    if (uid.empty())
    {
        res.error = "cannot locate TRPTITLE.DAT for " + res.np_comm_id;
        return res;
    }
    const std::string trp_path = root_prefix + "/user/home/" + uid + "/trophy2/nobackup/data/" +
                                 res.np_comm_id + "/TRPTITLE.DAT";

    std::vector<std::uint32_t> newly_ids;
    int progress_pct = 0;
    int unlocked_by_grade[5] = {};
    if (!apply_unlocks_to_trptitle_file(trp_path, unlocks, newly_ids, res.total_unlocked,
                                        progress_pct, unlocked_by_grade, res.error))
        return res;
    res.newly_unlocked = static_cast<int>(newly_ids.size());

    // Fire Sony's native InteractiveToastTrophy banner + chime when enabled in Settings
    // (ra_native_toasts=1, default on; set ra_native_toasts=0 in Forwarder Manager Settings to disable).
    if (creds.native_toasts && !newly_ids.empty())
    {
        const std::string ucp_path =
            root_prefix + "/user/trophy2/nobackup/conf/" + res.np_comm_id + "/TROPHY.UCP";
        const auto meta = load_ucp_meta(ucp_path);
        const std::size_t max_banners = std::min<std::size_t>(newly_ids.size(), 6u);
        for (std::size_t i = 0; i < max_banners; ++i)
        {
            const std::uint32_t tid = newly_ids[i];
            std::string tname = (tid == 0) ? res.game_title : ("Trophy #" + std::to_string(tid));
            int grade = (tid == 0) ? 1 : 4;
            auto it = meta.find(tid);
            if (it != meta.end())
            {
                if (!it->second.name.empty())
                    tname = it->second.name;
                grade = it->second.grade;
            }
            if (send_native_trophy_toast(res.np_comm_id, res.game_title, tid, tname, grade,
                                         progress_pct, unlocked_by_grade, log_fn))
                res.native_toasts_sent = true;
            if (i + 1 < max_banners)
                ::usleep(1200 * 1000);
        }
    }

    // Persist ach_ids cache (if newly reconstructed) and updated unlocked_count / last_sync_unix
    if (ach_ids_updated || res.newly_unlocked > 0)
    {
        if (ach_ids_updated)
        {
            json::Value arr = json::Value::array();
            for (std::uint32_t id : ach_ids)
                arr.push(json::Value(static_cast<double>(id)));
            state_json.set("ach_ids", std::move(arr));
        }
        state_json.set("unlocked_count", json::Value(res.total_unlocked));
        state_json.set("progress", json::Value(progress_pct));
        state_json.set("last_sync_unix",
                       json::Value(static_cast<double>(static_cast<std::int64_t>(std::time(nullptr)))));
        const std::string dumped = state_json.dump(2) + "\n";
        (void)write_file_atomic(state_path, reinterpret_cast<const unsigned char *>(dumped.data()),
                                dumped.size());
    }

    res.ok = true;
    return res;
}

ExitWatcher::ExitWatcher(LogFn log_fn, NotifyFn notify_fn)
    : log_fn_(std::move(log_fn)), notify_fn_(std::move(notify_fn))
{
}

void ExitWatcher::refresh_tracked_titles()
{
    const std::int64_t fp = rt::mappings_fingerprint();
    if (fp == cards_fp_)
        return;
    cards_fp_ = fp;
    tracked_titles_.clear();
    for (const rt::TrophyMapping &m : rt::load_trophy_mappings())
    {
        if (m.title_id.size() == 9)
            tracked_titles_.push_back(m.title_id);
    }
    if (log_fn_)
    {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "exit-sync tracking %zu synced forwarder(s)",
                      tracked_titles_.size());
        log_fn_(msg);
    }
}

bool ExitWatcher::is_tracked(const std::string &tid) const
{
    return std::find(tracked_titles_.begin(), tracked_titles_.end(), tid) != tracked_titles_.end();
}

void ExitWatcher::poll_tick()
{
#if defined(EXIT_SYNC_HOST_TEST)
    return;
#else
    if (!rt::load_config().sync_on_exit)
        return;
    refresh_tracked_titles();
    if (tracked_titles_.empty() && active_title_.empty())
        return;

    std::vector<std::string> probe = tracked_titles_;
    if (!active_title_.empty())
    {
        if (std::find(probe.begin(), probe.end(), active_title_) == probe.end())
            probe.push_back(active_title_);
        for (const char *emu : kRaEmulatorTitles)
            probe.emplace_back(emu);
    }

    const std::vector<std::string> running = running_title_ids(probe);

    std::string running_tracked;
    bool any_emu_running = false;
    for (const std::string &tid : running)
    {
        if (is_tracked(tid))
        {
            running_tracked = tid;
        }
        else
        {
            for (const char *emu : kRaEmulatorTitles)
            {
                if (tid == emu)
                {
                    any_emu_running = true;
                    break;
                }
            }
        }
    }

    if (active_title_.empty())
    {
        if (!running_tracked.empty())
        {
            active_title_ = running_tracked;
            miss_ticks_ = 0;
            last_live_poll_ = static_cast<std::int64_t>(std::time(nullptr));
            if (log_fn_)
                log_fn_(("exit-sync: game started (" + active_title_ + ")").c_str());
        }
        return;
    }

    // Switched directly to a different synced forwarder
    if (!running_tracked.empty() && running_tracked != active_title_)
    {
        const std::string prev = active_title_;
        active_title_ = running_tracked;
        miss_ticks_ = 0;
        last_live_poll_ = static_cast<std::int64_t>(std::time(nullptr));
        if (log_fn_)
            log_fn_(("exit-sync: switched " + prev + " -> " + active_title_ + "; syncing " + prev)
                        .c_str());
        const SyncOutcome r = sync_title_on_exit(prev, &ps5_https_get, log_fn_);
        (void)r;
        return;
    }

    if (running_tracked == active_title_ || any_emu_running)
    {
        miss_ticks_ = 0;
        const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
        if (now - last_live_poll_ >= 10)
        {
            last_live_poll_ = now;
            const SyncOutcome r = sync_title_on_exit(active_title_, &ps5_https_get, log_fn_);
            if (r.ok && r.newly_unlocked > 0 && log_fn_)
            {
                char msg[256];
                std::snprintf(msg, sizeof(msg),
                              "live-sync: %s (%s) +%d new (%d total, toast=%d)",
                              active_title_.c_str(), r.np_comm_id.c_str(), r.newly_unlocked,
                              r.total_unlocked, r.native_toasts_sent ? 1 : 0);
                log_fn_(msg);
            }
            else if (!r.ok && log_fn_)
            {
                log_fn_(("live-sync: " + active_title_ + " failed: " + r.error).c_str());
            }
        }
        return;
    }

    // Wait 1 extra tick (~2s) so any final RA unlock request commits cleanly before we query.
    if (++miss_ticks_ < 2)
        return;

    const std::string finished = active_title_;
    active_title_.clear();
    miss_ticks_ = 0;
    if (log_fn_)
        log_fn_(("exit-sync: " + finished + " exited; syncing RetroAchievements unlocks").c_str());
    const SyncOutcome r = sync_title_on_exit(finished, &ps5_https_get, log_fn_);
    if (r.ok)
    {
        if (log_fn_)
        {
            char msg[256];
            std::snprintf(msg, sizeof(msg), "exit-sync: %s (%s) ok (+%d new, %d total, toast=%d)",
                          finished.c_str(), r.np_comm_id.c_str(), r.newly_unlocked,
                          r.total_unlocked, r.native_toasts_sent ? 1 : 0);
            log_fn_(msg);
        }
    }
    else if (log_fn_)
    {
        log_fn_(("exit-sync: " + finished + " failed: " + r.error).c_str());
    }
#endif
}

} // namespace exit_sync
