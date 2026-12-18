// Portable SHA-256, used to detect changed saves. No platform dependencies.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class Sha256
{
public:
    Sha256();
    void update(const void *data, size_t len);
    // Returns the digest as 64 lowercase hex characters.
    std::string hex_digest();

    static std::string of(const void *data, size_t len);
    static std::string of(const std::string &data) { return of(data.data(), data.size()); }

private:
    void transform(const uint8_t *block);

    uint32_t state_[8];
    uint64_t bitlen_;
    uint8_t buffer_[64];
    size_t buflen_;
};

// Hashes a whole file. Returns an empty string if the file can't be read.
std::string sha256_file(const std::string &path);
