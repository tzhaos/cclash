#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cclash::engine {

struct QrMatrix {
    int size = 0;
    std::vector<std::uint8_t> modules; // Row major, 1 = dark. Renderer supplies the four-module quiet zone.
};

[[nodiscard]] std::expected<QrMatrix, std::string> encode_qr_matrix(std::string_view payload);
[[nodiscard]] std::string base64url_encode(std::span<const std::uint8_t> input);
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> base64url_decode(std::string_view input);
[[nodiscard]] std::expected<std::array<std::uint8_t, 32>, std::string> random_transfer_key();
[[nodiscard]] std::expected<std::string, std::string> random_transfer_token();

// Wire format shared with Android: 12-byte nonce, ciphertext, 16-byte authentication tag.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> encrypt_aes256_gcm(
    std::span<const std::uint8_t> plaintext, std::span<const std::uint8_t> key);
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> decrypt_aes256_gcm(
    std::span<const std::uint8_t> envelope, std::span<const std::uint8_t> key);

class LanQrTransferServer {
public:
    LanQrTransferServer();
    ~LanQrTransferServer();

    // One owner serializes start/stop and reads the status. The URI contains the key and must never be logged.
    [[nodiscard]] std::expected<void, std::string> start(std::vector<std::uint8_t> encrypted,
                                                        std::span<const std::uint8_t> key);
    void stop() noexcept;
    [[nodiscard]] std::string_view uri() const noexcept;
    [[nodiscard]] std::string_view host_label() const noexcept;
    [[nodiscard]] int remaining_secs() const noexcept;
    [[nodiscard]] bool consumed() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cclash::engine
