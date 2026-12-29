#include "cclash/engine/lan_qr_sync.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#endif

namespace cclash::engine {
namespace {

using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;
using View = std::span<const Byte>;
using Clock = std::chrono::steady_clock;

// Model 2, level L, indexed by version. Only v10 has unequal data block lengths.
struct QrSpec {
    int data_bytes, blocks, parity_bytes, middle_alignment;
};
constexpr QrSpec specs[] = {
    {}, {19, 1, 7, 0}, {34, 1, 10, 0}, {55, 1, 15, 0}, {80, 1, 20, 0},
    {108, 1, 26, 0}, {136, 2, 18, 0}, {156, 2, 20, 22}, {194, 2, 24, 24},
    {232, 2, 30, 26}, {274, 4, 18, 28},
};

Byte gf_product(int a, int b) {
    int product = 0;
    while (b) {
        if (b & 1) product ^= a;
        a <<= 1;
        if (a & 0x100) a ^= 0x11D;
        b >>= 1;
    }
    return static_cast<Byte>(product);
}

Bytes interleave(const Bytes& data, QrSpec spec) {
    Bytes generator{1};
    Byte root = 1;
    for (int i = 0; i < spec.parity_bytes; ++i) {
        generator.push_back(0);
        for (int j = i + 1; j > 0; --j) generator[j] ^= gf_product(generator[j - 1], root);
        root = gf_product(root, 2);
    }

    std::vector<View> blocks;
    std::vector<Bytes> parity;
    const int short_length = spec.data_bytes / spec.blocks;
    const int short_count = spec.blocks - spec.data_bytes % spec.blocks;
    std::size_t offset = 0;
    for (int i = 0; i < spec.blocks; ++i) {
        const int length = short_length + (i >= short_count);
        auto block = View(data).subspan(offset, length);
        blocks.push_back(block);
        offset += length;
        auto& remainder = parity.emplace_back(spec.parity_bytes, 0);
        for (Byte b : block) {
            const int factor = b ^ remainder.front();
            for (int j = 0; j < spec.parity_bytes; ++j) {
                const int next = j + 1 < spec.parity_bytes ? remainder[j + 1] : 0;
                remainder[j] = static_cast<Byte>(next ^ gf_product(generator[j + 1], factor));
            }
        }
    }
    Bytes result;
    result.reserve(data.size() + spec.blocks * spec.parity_bytes);
    for (std::size_t i = 0; i < blocks.back().size(); ++i) {
        for (auto block : blocks) if (i < block.size()) result.push_back(block[i]);
    }
    for (int i = 0; i < spec.parity_bytes; ++i) {
        for (const auto& block : parity) result.push_back(block[i]);
    }
    return result;
}

Bytes codewords(std::string_view payload, int version) {
    const auto spec = specs[version];
    Bytes data(spec.data_bytes);
    int bits = 0;
    auto append = [&](int value, int count) {
        for (int i = count - 1; i >= 0; --i, ++bits) {
            data[bits / 8] |= static_cast<Byte>(((value >> i) & 1) << (7 - bits % 8));
        }
    };
    append(4, 4);
    append(static_cast<int>(payload.size()), version == 10 ? 16 : 8);
    for (unsigned char c : payload) append(c, 8);
    // Byte-mode headers leave exactly four zero bits for the terminator.
    Byte pad = 0xEC;
    for (int i = (bits + 4) / 8; i < spec.data_bytes; ++i) {
        data[i] = pad;
        pad ^= 0xEC ^ 0x11;
    }
    return interleave(data, spec);
}

int bch(int value, int degree, int polynomial) {
    int remainder = value;
    for (int i = 0; i < degree; ++i) {
        remainder <<= 1;
        if (remainder & (1 << degree)) remainder ^= polynomial;
    }
    return (value << degree) | remainder;
}

bool masked(int x, int y, int mask) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (y / 2 + x / 3) % 2 == 0;
        case 5: return (x * y) % 2 + (x * y) % 3 == 0;
        case 6: return ((x * y) % 2 + (x * y) % 3) % 2 == 0;
        default: return ((x + y) % 2 + (x * y) % 3) % 2 == 0;
    }
}

int penalty(const Bytes& cells, int n) {
    int score = 0;
    int dark = 0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const int i = y * n + x;
            dark += cells[i];
            if (x && y && cells[i] == cells[i - 1] && cells[i] == cells[i - n] &&
                cells[i] == cells[i - n - 1]) score += 3;
        }
    }
    score += 10 * (std::abs(20 * dark - 10 * n * n) / (n * n));
    for (int line = 0; line < n; ++line) {
        for (bool vertical : {false, true}) {
            // Count monochrome runs and finder-like 1:1:3:1:1 patterns, including the quiet zone.
            std::array<int, 60> runs{};
            int r = 0;
            bool color = false;
            for (int j = 0; j < n; ++j) {
                const bool bit = cells[vertical ? j * n + line : line * n + j] != 0;
                if (bit != color) {
                    ++r;
                    color = bit;
                }
                if (++runs[r] >= 5) score += runs[r] == 5 ? 3 : 1;
            }
            if (color) ++r;
            runs[0] += n;
            runs[r] += n;
            for (int i = 1; i + 5 <= r; i += 2) {
                const int width = runs[i];
                if (runs[i + 1] == width && runs[i + 2] == 3 * width &&
                    runs[i + 3] == width && runs[i + 4] == width) {
                    if (runs[i - 1] >= 4 * width && runs[i + 5] >= width) score += 40;
                    if (runs[i + 5] >= 4 * width && runs[i - 1] >= width) score += 40;
                }
            }
        }
    }
    return score;
}

struct Symbol {
    int n;
    Bytes cells, reserved;

    explicit Symbol(int version) : n(17 + version * 4), cells(n * n), reserved(n * n) {
        for (int i = 0; i < n; ++i) {
            mark(i, 6, i % 2 == 0);
            mark(6, i, i % 2 == 0);
        }
        pattern(3, 3, true);
        pattern(n - 4, 3, true);
        pattern(3, n - 4, true);
        if (version >= 2) {
            const int mid = specs[version].middle_alignment;
            for (int x : {6, mid, n - 7}) {
                for (int y : {6, mid, n - 7}) {
                    if (!x || !y || (x == 6 && (y == 6 || y == n - 7)) || (x == n - 7 && y == 6)) continue;
                    pattern(x, y, false);
                }
            }
        }
        if (version >= 7) {
            const int info = bch(version, 12, 0x1F25);
            for (int i = 0; i < 18; ++i) {
                const int a = n - 11 + i % 3;
                const int b = i / 3;
                mark(a, b, (info >> i) & 1);
                mark(b, a, (info >> i) & 1);
            }
        }
        format_bits(0);
    }

    void mark(int x, int y, int bit) {
        cells[y * n + x] = static_cast<Byte>(bit);
        reserved[y * n + x] = 1;
    }

    void pattern(int cx, int cy, bool finder) {
        const int radius = finder ? 4 : 2;
        for (int y = std::max(0, cy - radius); y <= std::min(n - 1, cy + radius); ++y) {
            for (int x = std::max(0, cx - radius); x <= std::min(n - 1, cx + radius); ++x) {
                const int d = std::max(std::abs(x - cx), std::abs(y - cy));
                mark(x, y, finder ? d != 2 && d != 4 : d != 1);
            }
        }
    }

    void format_bits(int mask) {
        const int info = bch(8 | mask, 10, 0x537) ^ 0x5412;
        for (int i = 0; i < 15; ++i) {
            const int bit = (info >> i) & 1;
            if (i <= 7) mark(8, i < 6 ? i : i + 1, bit);
            else mark(i == 8 ? 7 : 14 - i, 8, bit);
            if (i < 8) mark(n - 1 - i, 8, bit);
            else mark(8, n - 15 + i, bit);
        }
        mark(8, n - 8, 1);
    }

    QrMatrix encode(View data) {
        std::size_t bit = 0;
        bool up = true;
        for (int right = n - 1; right > 0; right -= 2, up = !up) {
            if (right == 6) --right;
            for (int j = 0; j < n; ++j) {
                const int y = up ? n - 1 - j : j;
                for (int x = right; x >= right - 1; --x) {
                    const int index = y * n + x;
                    if (reserved[index] || bit >= data.size() * 8) continue;
                    cells[index] = (data[bit / 8] >> (7 - bit % 8)) & 1;
                    ++bit;
                }
            }
        }
        QrMatrix best{n, {}};
        int minimum = std::numeric_limits<int>::max();
        for (int mask = 0; mask < 8; ++mask) {
            format_bits(mask);
            auto candidate = cells;
            for (int i = 0; i < n * n; ++i) {
                if (!reserved[i] && masked(i % n, i / n, mask)) candidate[i] ^= 1;
            }
            if (const int score = penalty(candidate, n); score < minimum) {
                minimum = score;
                best.modules = std::move(candidate);
            }
        }
        return best;
    }
};

constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

} // namespace

std::expected<QrMatrix, std::string> encode_qr_matrix(std::string_view payload) {
    for (int v = 1; v <= 10; ++v) {
        if (payload.size() <= static_cast<std::size_t>(specs[v].data_bytes - (v == 10 ? 3 : 2))) {
            return Symbol(v).encode(codewords(payload, v));
        }
    }
    return std::unexpected("QR payload exceeds 271 bytes");
}

std::string base64url_encode(View input) {
    std::string result;
    result.reserve((input.size() * 4 + 2) / 3);
    unsigned buf = 0;
    int bits = 0;
    for (auto b : input) {
        buf = (buf << 8) | b;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            result.push_back(alphabet[(buf >> bits) & 63]);
        }
    }
    if (bits) result.push_back(alphabet[(buf << (6 - bits)) & 63]);
    return result;
}

std::expected<Bytes, std::string> base64url_decode(std::string_view input) {
    Bytes result;
    result.reserve(input.size() * 3 / 4);
    unsigned buf = 0;
    int bits = 0;
    for (char c : input) {
        const auto value = alphabet.find(c);
        if (value == alphabet.npos) return std::unexpected("Invalid base64url character");
        buf = (buf << 6) | static_cast<unsigned>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<Byte>(buf >> bits));
        }
    }
    if (bits >= 6 || (buf & ((1u << bits) - 1))) return std::unexpected("Invalid base64url tail");
    return result;
}

namespace {

#ifdef _WIN32
template<std::size_t N>
std::expected<std::array<Byte, N>, std::string> random_bytes() {
    std::array<Byte, N> result{};
    if (BCryptGenRandom(nullptr, result.data(), static_cast<ULONG>(N), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        return std::unexpected("System random generator failed");
    }
    return result;
}

struct AesHandles {
    BCRYPT_ALG_HANDLE provider{};
    BCRYPT_KEY_HANDLE secret{};
    ~AesHandles() {
        if (secret) BCryptDestroyKey(secret);
        if (provider) BCryptCloseAlgorithmProvider(provider, 0);
    }
};

std::expected<Bytes, std::string> aes_gcm(View input, View key, bool encrypt) {
    constexpr ULONG nonce_size = 12, tag_size = 16, overhead = nonce_size + tag_size;
    if (key.size() != 32 || (!encrypt && input.size() < overhead) ||
        input.size() > std::numeric_limits<ULONG>::max() - overhead) {
        return std::unexpected("Invalid AES-256-GCM input");
    }
    AesHandles aes;
    if (BCryptOpenAlgorithmProvider(&aes.provider, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0 ||
        BCryptSetProperty(aes.provider, BCRYPT_CHAINING_MODE,
                          reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                          sizeof(BCRYPT_CHAIN_MODE_GCM), 0) < 0 ||
        BCryptGenerateSymmetricKey(aes.provider, &aes.secret, nullptr, 0,
                                   const_cast<PUCHAR>(key.data()), 32, 0) < 0) {
        return std::unexpected("AES-256-GCM initialization failed");
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.cbNonce = nonce_size;
    info.cbTag = tag_size;
    ULONG written = 0;
    if (encrypt) {
        auto nonce = random_bytes<nonce_size>();
        if (!nonce) return std::unexpected(nonce.error());
        Bytes result(input.size() + overhead);
        std::copy(nonce->begin(), nonce->end(), result.begin());
        info.pbNonce = result.data();
        info.pbTag = result.data() + nonce_size + input.size();
        if (BCryptEncrypt(aes.secret, const_cast<PUCHAR>(input.data()), static_cast<ULONG>(input.size()),
                          &info, nullptr, 0, result.data() + nonce_size, static_cast<ULONG>(input.size()),
                          &written, 0) < 0 || written != input.size()) {
            return std::unexpected("AES-256-GCM encryption failed");
        }
        return result;
    }

    const auto length = static_cast<ULONG>(input.size() - overhead);
    Bytes result(std::max(1UL, length)); // A null output would only query the required length.
    info.pbNonce = const_cast<PUCHAR>(input.data());
    info.pbTag = const_cast<PUCHAR>(input.data() + nonce_size + length);
    if (BCryptDecrypt(aes.secret, const_cast<PUCHAR>(input.data() + nonce_size), length,
                      &info, nullptr, 0, result.data(), length, &written, 0) < 0 || written != length) {
        SecureZeroMemory(result.data(), result.size());
        return std::unexpected("AES-256-GCM authentication failed");
    }
    result.resize(length);
    return result;
}
#else
std::expected<Bytes, std::string> aes_gcm(View, View, bool) {
    return std::unexpected("Use platform AES-GCM on this device");
}
#endif

} // namespace

std::expected<std::array<Byte, 32>, std::string> random_transfer_key() {
#ifdef _WIN32
    return random_bytes<32>();
#else
    return std::unexpected("Transfer hosting requires Windows");
#endif
}

std::expected<std::string, std::string> random_transfer_token() {
#ifdef _WIN32
    auto bytes = random_bytes<24>();
    if (!bytes) return std::unexpected(bytes.error());
    return base64url_encode(*bytes);
#else
    return std::unexpected("Transfer hosting requires Windows");
#endif
}

std::expected<Bytes, std::string> encrypt_aes256_gcm(View plaintext, View key) {
    return aes_gcm(plaintext, key, true);
}

std::expected<Bytes, std::string> decrypt_aes256_gcm(View envelope, View key) {
    return aes_gcm(envelope, key, false);
}

#ifdef _WIN32
namespace {

struct Socket {
    SOCKET value = INVALID_SOCKET;
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    bool nonblocking() const {
        u_long enabled = 1;
        return ioctlsocket(value, FIONBIO, &enabled) == 0;
    }
};

std::string ipv4_label(const sockaddr_in& addr) {
    const auto ip = ntohl(addr.sin_addr.s_addr);
    if (!ip || (ip >> 24) == 127 || (ip >> 24) >= 224) return {};
    char buf[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf))) return {};
    return buf;
}

std::string lan_address() {
    Socket probe{socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)};
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(53);
    remote.sin_addr.s_addr = htonl(0xC0000201); // Route lookup only, no datagram is sent.
    sockaddr_in local{};
    int size = sizeof(local);
    if (probe.value != INVALID_SOCKET &&
        connect(probe.value, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0 &&
        getsockname(probe.value, reinterpret_cast<sockaddr*>(&local), &size) == 0) {
        if (auto ip = ipv4_label(local); !ip.empty()) return ip;
    }

    ULONG bytes = 15000;
    Bytes storage(bytes);
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto* head = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        const ULONG status = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                                   GAA_FLAG_SKIP_DNS_SERVER, nullptr, head, &bytes);
        if (status == ERROR_BUFFER_OVERFLOW) {
            storage.resize(bytes);
            continue;
        }
        if (status != NO_ERROR) break;
        for (auto* adapter = head; adapter; adapter = adapter->Next) {
            if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK || adapter->OperStatus != IfOperStatusUp) continue;
            for (auto* u = adapter->FirstUnicastAddress; u; u = u->Next) {
                auto* addr = u->Address.lpSockaddr;
                if (!addr || addr->sa_family != AF_INET) continue;
                auto ip = ipv4_label(*reinterpret_cast<sockaddr_in*>(addr));
                if (!ip.empty()) return ip;
            }
        }
        break;
    }
    return {};
}

bool ready(SOCKET socket, short events, std::stop_token stop, Clock::time_point deadline) {
    WSAPOLLFD fd{socket, events, 0};
    while (!stop.stop_requested() && Clock::now() < deadline) {
        const int result = WSAPoll(&fd, 1, 50);
        if (result != 0) return result > 0 && (fd.revents & events) != 0;
    }
    return false;
}

bool send_all(SOCKET client, std::string_view data, std::stop_token stop, Clock::time_point deadline) {
    while (!data.empty()) {
        if (!ready(client, POLLWRNORM, stop, deadline)) return false;
        const auto count = static_cast<int>(std::min<std::size_t>(65536, data.size()));
        const int sent = send(client, data.data(), count, 0);
        if (sent < 0 && WSAGetLastError() == WSAEWOULDBLOCK) continue;
        if (sent <= 0) return false;
        data.remove_prefix(sent);
    }
    return true;
}

} // namespace
#endif

struct LanQrTransferServer::Impl {
    std::string label, link;
    Clock::time_point expires{};
    std::atomic<bool> used{false};
#ifdef _WIN32
    struct Winsock {
        WSADATA data{};
        bool initialized = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        ~Winsock() { if (initialized) WSACleanup(); }
    } winsock;
    Socket listener;
    std::jthread worker; // Joined before the listener and Winsock are destroyed.

    void serve(std::stop_token stop, const std::string& token, View encrypted) {
        const auto target = "GET /transfer?t=" + token + " HTTP/1.";
        const auto end = expires + std::chrono::seconds(1);
        while (ready(listener.value, POLLRDNORM, stop, end)) {
            Socket client{accept(listener.value, nullptr, nullptr)};
            if (client.value == INVALID_SOCKET || !client.nonblocking()) continue;
            std::string request;
            const auto deadline = std::min(end, Clock::now() + std::chrono::seconds(3));
            while (request.size() < 8192 && !request.contains("\r\n\r\n") &&
                   ready(client.value, POLLRDNORM, stop, deadline)) {
                char buf[1024];
                const int count = recv(client.value, buf, sizeof(buf), 0);
                if (count <= 0) break;
                request.append(buf, static_cast<std::size_t>(count));
            }
            if (!request.contains("\r\n\r\n")) continue;
            const auto line = std::string_view(request).substr(0, request.find("\r\n"));
            const bool valid = line.size() == target.size() + 1 && line.starts_with(target) &&
                               (line.back() == '0' || line.back() == '1');
            if (!valid || used.load() || Clock::now() >= expires) {
                send_all(client.value, "HTTP/1.1 403 Forbidden\r\nCache-Control: no-store\r\n"
                         "Connection: close\r\nContent-Length: 0\r\n\r\n", stop, deadline);
                continue;
            }
            // A single accept loop reserves the token during the entire write. Publish completion
            // only after sending, so the UI timer cannot tear down an in-progress ZIP transfer.
            const auto header = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                                "Cache-Control: no-store\r\nConnection: close\r\nContent-Length: " +
                                std::to_string(encrypted.size()) + "\r\n\r\n";
            if (send_all(client.value, header, stop, expires)) {
                send_all(client.value, {reinterpret_cast<const char*>(encrypted.data()), encrypted.size()},
                         stop, expires);
            }
            shutdown(client.value, SD_SEND);
            used.store(true);
        }
    }
#endif
};

LanQrTransferServer::LanQrTransferServer() = default;
LanQrTransferServer::~LanQrTransferServer() = default;

std::expected<void, std::string> LanQrTransferServer::start(Bytes encrypted, View key) {
    stop();
    if (key.size() != 32 || encrypted.size() < 28) return std::unexpected("Invalid transfer envelope");
#ifdef _WIN32
    auto token = random_transfer_token();
    if (!token) return std::unexpected(token.error());
    auto state = std::make_unique<Impl>();
    if (!state->winsock.initialized) return std::unexpected("Winsock initialization failed");
    const auto ip = lan_address();
    if (ip.empty()) return std::unexpected("No LAN IPv4 address");
    auto& listener = state->listener;
    listener.value = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    int length = sizeof(addr);
    if (listener.value == INVALID_SOCKET || !listener.nonblocking() ||
        bind(listener.value, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        getsockname(listener.value, reinterpret_cast<sockaddr*>(&addr), &length) != 0 ||
        listen(listener.value, SOMAXCONN) != 0) {
        return std::unexpected("Cannot open LAN transfer port");
    }
    state->label = ip + ":" + std::to_string(ntohs(addr.sin_port));
    state->link = "cclash-sync://v1?host=" + state->label + "&t=" + *token + "&k=" + base64url_encode(key);
    state->expires = Clock::now() + std::chrono::seconds(180);
    state->worker = std::jthread([p = state.get(), t = std::move(*token), data = std::move(encrypted)]
                                 (std::stop_token stop_token) { p->serve(stop_token, t, data); });
    impl_ = std::move(state);
    return {};
#else
    return std::unexpected("Transfer hosting requires Windows");
#endif
}

void LanQrTransferServer::stop() noexcept { impl_.reset(); }

std::string_view LanQrTransferServer::uri() const noexcept {
    return impl_ ? std::string_view(impl_->link) : std::string_view{};
}

std::string_view LanQrTransferServer::host_label() const noexcept {
    return impl_ ? std::string_view(impl_->label) : std::string_view{};
}

int LanQrTransferServer::remaining_secs() const noexcept {
    if (!impl_ || consumed()) return 0;
    return std::max(0, static_cast<int>(std::chrono::ceil<std::chrono::seconds>(impl_->expires - Clock::now()).count()));
}

bool LanQrTransferServer::consumed() const noexcept { return impl_ && impl_->used.load(); }

} // namespace cclash::engine
