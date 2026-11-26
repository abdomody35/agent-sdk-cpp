/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/url.hpp"

namespace agent_sdk
{
namespace detail
{

/// IEEE 802.3 CRC-32 (`0xEDB88320` reflected polynomial).
inline std::uint32_t crc32(const void *data, std::size_t length, std::uint32_t seed = 0)
{
    std::uint32_t crc = seed ^ 0xFFFFFFFFu;
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    for (std::size_t i = 0; i < length; ++i)
    {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = (crc & 1u) != 0u ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

inline std::uint32_t sha256_rotr(std::uint32_t value, int bits)
{
    return (value >> bits) | (value << (32 - bits));
}

/// RFC 6234 SHA-256 digest in pure C++17 (no OpenSSL dependency).
inline std::array<std::uint8_t, 32> sha256(const void *data, std::size_t length)
{
    static constexpr std::uint32_t kRoundConstants[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    std::array<std::uint32_t, 8> state = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    const auto *bytes = static_cast<const std::uint8_t *>(data);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(length) * 8ULL;
    const std::size_t rem = length % 64;
    const std::size_t pad_len = (rem < 56) ? (56 - rem) : (120 - rem);
    const std::size_t total_len = length + pad_len + 8;

    std::vector<std::uint8_t> padded(total_len, 0);
    if (length > 0 && bytes != nullptr)
        std::memcpy(padded.data(), bytes, length);
    padded[length] = 0x80u;
    for (int i = 0; i < 8; ++i)
    {
        padded[total_len - 1 - static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t offset = 0; offset < total_len; offset += 64)
    {
        for (int i = 0; i < 16; ++i)
        {
            const std::size_t idx = offset + static_cast<std::size_t>(i) * 4;
            w[static_cast<std::size_t>(i)] =
                (static_cast<std::uint32_t>(padded[idx]) << 24) |
                (static_cast<std::uint32_t>(padded[idx + 1]) << 16) |
                (static_cast<std::uint32_t>(padded[idx + 2]) << 8) |
                static_cast<std::uint32_t>(padded[idx + 3]);
        }
        for (int i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 =
                sha256_rotr(w[static_cast<std::size_t>(i - 15)], 7) ^
                sha256_rotr(w[static_cast<std::size_t>(i - 15)], 18) ^
                (w[static_cast<std::size_t>(i - 15)] >> 3);
            const std::uint32_t s1 =
                sha256_rotr(w[static_cast<std::size_t>(i - 2)], 17) ^
                sha256_rotr(w[static_cast<std::size_t>(i - 2)], 19) ^
                (w[static_cast<std::size_t>(i - 2)] >> 10);
            w[static_cast<std::size_t>(i)] =
                w[static_cast<std::size_t>(i - 16)] + s0 +
                w[static_cast<std::size_t>(i - 7)] + s1;
        }

        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];

        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t s1 = sha256_rotr(e, 6) ^ sha256_rotr(e, 11) ^ sha256_rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[static_cast<std::size_t>(i)];
            const std::uint32_t s0 = sha256_rotr(a, 2) ^ sha256_rotr(a, 13) ^ sha256_rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    std::array<std::uint8_t, 32> digest{};
    for (int i = 0; i < 8; ++i)
    {
        digest[static_cast<std::size_t>(i) * 4] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 24) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 1] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 16) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 2] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 8) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 3] =
            static_cast<std::uint8_t>(state[static_cast<std::size_t>(i)] & 0xFFu);
    }
    return digest;
}

inline std::array<std::uint8_t, 32> sha256(const std::string &data)
{
    return sha256(data.data(), data.size());
}

inline std::string hex_lower(const std::uint8_t *data, std::size_t length)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(length * 2);
    for (std::size_t i = 0; i < length; ++i)
    {
        const std::uint8_t byte = data[i];
        out.push_back(kHex[(byte >> 4) & 0x0Fu]);
        out.push_back(kHex[byte & 0x0Fu]);
    }
    return out;
}

inline std::string sha256_hex(const std::string &data)
{
    const auto digest = sha256(data);
    return hex_lower(digest.data(), digest.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const void *key,
                                                std::size_t key_len,
                                                const void *msg,
                                                std::size_t msg_len)
{
    std::array<std::uint8_t, 64> key_block{};
    if (key_len > 64)
    {
        const auto hashed = sha256(key, key_len);
        std::memcpy(key_block.data(), hashed.data(), hashed.size());
    }
    else if (key_len > 0 && key != nullptr)
    {
        std::memcpy(key_block.data(), key, key_len);
    }

    std::vector<std::uint8_t> inner(64 + msg_len);
    for (std::size_t i = 0; i < 64; ++i)
        inner[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x36u);
    if (msg_len > 0 && msg != nullptr)
        std::memcpy(inner.data() + 64, msg, msg_len);
    const auto inner_hash = sha256(inner.data(), inner.size());

    std::array<std::uint8_t, 64 + 32> outer{};
    for (std::size_t i = 0; i < 64; ++i)
        outer[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x5cu);
    std::memcpy(outer.data() + 64, inner_hash.data(), inner_hash.size());
    return sha256(outer.data(), outer.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const std::string &key, const std::string &msg)
{
    return hmac_sha256(key.data(), key.size(), msg.data(), msg.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const std::array<std::uint8_t, 32> &key,
                                                const std::string &msg)
{
    return hmac_sha256(key.data(), key.size(), msg.data(), msg.size());
}

/// Percent-encode a string per AWS SigV4 rules (uppercase hex; optionally keeps `/`).
inline std::string aws_uri_encode(const std::string &value, bool encode_slash = true)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (const char ch : value)
    {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (std::isalnum(byte) || ch == '-' || ch == '_' || ch == '.' || ch == '~' ||
            (!encode_slash && ch == '/'))
        {
            out.push_back(ch);
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[(byte >> 4) & 0x0Fu]);
            out.push_back(kHex[byte & 0x0Fu]);
        }
    }
    return out;
}

inline std::string aws_percent_decode(const std::string &value)
{
    auto hex_val = [](char ch) -> int
    {
        if (ch >= '0' && ch <= '9')
            return ch - '0';
        if (ch >= 'a' && ch <= 'f')
            return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F')
            return 10 + (ch - 'A');
        return -1;
    };

    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] == '%' && i + 2 < value.size())
        {
            const int hi = hex_val(value[i + 1]);
            const int lo = hex_val(value[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

inline std::string utc_amz_date_now()
{
    const std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
#ifdef _WIN32
    gmtime_s(&utc_tm, &now);
#else
    gmtime_r(&now, &utc_tm);
#endif
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer), "%Y%m%dT%H%M%SZ", &utc_tm) == 0)
        return "19700101T000000Z";
    return std::string(buffer);
}

inline std::string normalize_header_value(const std::string &value)
{
    std::string out;
    out.reserve(value.size());
    bool pending_space = false;
    for (const char ch : value)
    {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (std::isspace(byte))
        {
            if (!out.empty())
                pending_space = true;
            continue;
        }
        if (pending_space)
        {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(ch);
    }
    return out;
}

inline std::string canonical_query_string(const std::string &raw_query)
{
    if (raw_query.empty())
        return {};

    const std::string query = raw_query.front() == '?' ? raw_query.substr(1) : raw_query;
    if (query.empty())
        return {};

    std::vector<std::pair<std::string, std::string>> params;
    std::size_t start = 0;
    while (start <= query.size())
    {
        const auto amp = query.find('&', start);
        const std::string token =
            amp == std::string::npos ? query.substr(start) : query.substr(start, amp - start);
        if (!token.empty())
        {
            const auto eq = token.find('=');
            const std::string raw_k = eq == std::string::npos ? token : token.substr(0, eq);
            const std::string raw_v = eq == std::string::npos ? std::string{} : token.substr(eq + 1);
            params.emplace_back(aws_uri_encode(aws_percent_decode(raw_k), true),
                                aws_uri_encode(aws_percent_decode(raw_v), true));
        }
        if (amp == std::string::npos)
            break;
        start = amp + 1;
    }

    std::sort(params.begin(), params.end());
    std::string canonical;
    for (std::size_t i = 0; i < params.size(); ++i)
    {
        if (i > 0)
            canonical.push_back('&');
        canonical += params[i].first;
        canonical.push_back('=');
        canonical += params[i].second;
    }
    return canonical;
}

inline std::string normalize_rfc3986_path(const std::string &path)
{
    if (path.empty())
        return "/";

    const bool trailing_slash = (path.back() == '/');
    std::vector<std::string> segments;
    std::size_t pos = 0;
    while (pos <= path.size())
    {
        const auto slash = path.find('/', pos);
        const std::string seg =
            slash == std::string::npos ? path.substr(pos) : path.substr(pos, slash - pos);
        if (!seg.empty() && seg != ".")
        {
            if (seg == "..")
            {
                if (!segments.empty())
                    segments.pop_back();
            }
            else
            {
                segments.push_back(seg);
            }
        }
        if (slash == std::string::npos)
            break;
        pos = slash + 1;
    }

    if (segments.empty())
        return "/";

    std::string out;
    for (const auto &seg : segments)
    {
        out.push_back('/');
        out += seg;
    }
    if (trailing_slash)
        out.push_back('/');
    return out;
}

/**
 * Sign an HTTP request in place using AWS Signature Version 4 (HMAC-SHA256).
 *
 * Sets `x-amz-date`, `x-amz-content-sha256`, optional `x-amz-security-token`,
 * and `Authorization`. Overwrites any previous `Authorization` header.
 */
inline void sign_aws_sigv4(const std::string &method,
                           const std::string &url,
                           std::map<std::string, std::string> &headers,
                           const std::string &body,
                           const std::string &access_key,
                           const std::string &secret_key,
                           const std::string &session_token,
                           const std::string &region,
                           const std::string &service,
                           const std::string &amz_date_override = {})
{
    ParsedUrl parsed;
    if (!parse_url(url, parsed))
        return;

    const std::string amz_date = amz_date_override.empty() ? utc_amz_date_now() : amz_date_override;
    const std::string date_stamp = amz_date.size() >= 8 ? amz_date.substr(0, 8) : amz_date;
    const std::string payload_hash = sha256_hex(body);

    const bool default_port =
        (!parsed.secure && parsed.port_number == 80) ||
        (parsed.secure && parsed.port_number == 443);
    std::string host_header =
        parsed.host.find(':') != std::string::npos ? "[" + parsed.host + "]" : parsed.host;
    if (!default_port)
        host_header += ":" + parsed.port;

    std::map<std::string, std::string> deduped_signed;
    for (auto it = headers.begin(); it != headers.end();)
    {
        const std::string lower = to_lower_ascii(it->first);
        if (lower == "authorization" || lower == "x-amz-date" ||
            lower == "x-amz-content-sha256" || lower == "x-amz-security-token")
        {
            it = headers.erase(it);
            continue;
        }
        if (lower == "host")
        {
            const std::string normalized_host = normalize_header_value(it->second);
            if (!normalized_host.empty())
                host_header = normalized_host;
            it = headers.erase(it);
            deduped_signed["host"] = host_header;
            continue;
        }
        if (lower == "content-type" || lower.rfind("x-amz-", 0) == 0)
        {
            deduped_signed[lower] = normalize_header_value(it->second);
            it = headers.erase(it);
            continue;
        }
        ++it;
    }

    for (const auto &entry : deduped_signed)
        headers[entry.first] = entry.second;

    headers["x-amz-date"] = amz_date;
    headers["x-amz-content-sha256"] = payload_hash;
    if (!session_token.empty())
        headers["x-amz-security-token"] = session_token;

    std::map<std::string, std::string> signed_map = deduped_signed;
    signed_map["host"] = host_header;
    signed_map["x-amz-date"] = amz_date;
    signed_map["x-amz-content-sha256"] = payload_hash;
    if (!session_token.empty())
        signed_map["x-amz-security-token"] = session_token;

    std::string canonical_headers;
    std::string signed_headers;
    for (const auto &entry : signed_map)
    {
        canonical_headers += entry.first + ":" + entry.second + "\n";
        if (!signed_headers.empty())
            signed_headers.push_back(';');
        signed_headers += entry.first;
    }

    std::string path_part;
    std::string query_part;
    split_url_query(parsed.path, path_part, query_part);
    path_part = normalize_rfc3986_path(path_part);

    // AWS SigV4 for non-S3 services double-encodes path segments.
    const std::string canonical_uri = aws_uri_encode(path_part, false);
    const std::string canonical_query = canonical_query_string(query_part);

    const std::string http_method = method.empty() ? "POST" : method;
    const std::string canonical_request =
        http_method + "\n" +
        canonical_uri + "\n" +
        canonical_query + "\n" +
        canonical_headers + "\n" +
        signed_headers + "\n" +
        payload_hash;

    const std::string scope = date_stamp + "/" + region + "/" + service + "/aws4_request";
    const std::string string_to_sign =
        "AWS4-HMAC-SHA256\n" +
        amz_date + "\n" +
        scope + "\n" +
        sha256_hex(canonical_request);

    const auto k_date = hmac_sha256("AWS4" + secret_key, date_stamp);
    const auto k_region = hmac_sha256(k_date, region);
    const auto k_service = hmac_sha256(k_region, service);
    const auto k_signing = hmac_sha256(k_service, "aws4_request");
    const auto sig = hmac_sha256(k_signing, string_to_sign);

    headers["Authorization"] =
        "AWS4-HMAC-SHA256 Credential=" + access_key + "/" + scope +
        ", SignedHeaders=" + signed_headers +
        ", Signature=" + hex_lower(sig.data(), sig.size());
}

} // namespace detail
} // namespace agent_sdk
