/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>

#include "agent_sdk/detail/url.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::string base64_encode(const void *data, std::size_t length)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    if (length == 0 || data == nullptr)
        return {};

    const auto *bytes = static_cast<const unsigned char *>(data);
    std::string out;
    out.reserve(((length + 2) / 3) * 4);

    for (std::size_t i = 0; i < length; i += 3)
    {
        const unsigned int b0 = bytes[i];
        const bool has_b1 = (i + 1) < length;
        const bool has_b2 = (i + 2) < length;
        const unsigned int b1 = has_b1 ? bytes[i + 1] : 0U;
        const unsigned int b2 = has_b2 ? bytes[i + 2] : 0U;
        const unsigned int triple = (b0 << 16) | (b1 << 8) | b2;

        out.push_back(kAlphabet[(triple >> 18) & 0x3FU]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3FU]);
        out.push_back(has_b1 ? kAlphabet[(triple >> 6) & 0x3FU] : '=');
        out.push_back(has_b2 ? kAlphabet[triple & 0x3FU] : '=');
    }

    return out;
}

inline std::string base64_encode(const std::string &bytes)
{
    return base64_encode(bytes.data(), bytes.size());
}

inline int base64_decode_value(unsigned char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return static_cast<int>(ch - 'A');
    if (ch >= 'a' && ch <= 'z')
        return static_cast<int>(ch - 'a' + 26);
    if (ch >= '0' && ch <= '9')
        return static_cast<int>(ch - '0' + 52);
    if (ch == '+')
        return 62;
    if (ch == '/')
        return 63;
    return -1;
}

inline bool base64_decode(const std::string &encoded, std::string &out)
{
    out.clear();

    std::string clean;
    clean.reserve(encoded.size());
    for (const char ch : encoded)
    {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            continue;
        clean.push_back(ch);
    }

    if (clean.empty())
        return true;

    if ((clean.size() % 4) != 0)
        return false;

    out.reserve((clean.size() / 4) * 3);
    for (std::size_t i = 0; i < clean.size(); i += 4)
    {
        const unsigned char c0 = static_cast<unsigned char>(clean[i]);
        const unsigned char c1 = static_cast<unsigned char>(clean[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(clean[i + 2]);
        const unsigned char c3 = static_cast<unsigned char>(clean[i + 3]);

        const int v0 = base64_decode_value(c0);
        const int v1 = base64_decode_value(c1);
        if (v0 < 0 || v1 < 0)
            return false;

        const bool last_quantum = (i + 4) == clean.size();
        const bool p2 = (c2 == '=');
        const bool p3 = (c3 == '=');

        if ((p2 || p3) && !last_quantum)
            return false;
        if (p2 && !p3)
            return false;

        const int v2 = p2 ? 0 : base64_decode_value(c2);
        const int v3 = p3 ? 0 : base64_decode_value(c3);
        if (v2 < 0 || v3 < 0)
            return false;

        const unsigned int triple =
            (static_cast<unsigned int>(v0) << 18) |
            (static_cast<unsigned int>(v1) << 12) |
            (static_cast<unsigned int>(v2) << 6) |
            static_cast<unsigned int>(v3);

        out.push_back(static_cast<char>((triple >> 16) & 0xFFU));
        if (!p2)
            out.push_back(static_cast<char>((triple >> 8) & 0xFFU));
        if (!p3)
            out.push_back(static_cast<char>(triple & 0xFFU));
    }

    return true;
}

inline bool parse_data_uri(const std::string &uri,
                           std::string &mime_type,
                           std::string &base64_data)
{
    mime_type.clear();
    base64_data.clear();

    if (uri.size() < 12)
        return false;
    if (to_lower_ascii(uri.substr(0, 5)) != "data:")
        return false;

    const auto comma = uri.find(',', 5);
    if (comma == std::string::npos)
        return false;

    const std::string header = uri.substr(5, comma - 5);
    const std::string lower_header = to_lower_ascii(header);
    constexpr const char *kBase64Suffix = ";base64";
    if (lower_header.size() < 7 ||
        lower_header.compare(lower_header.size() - 7, 7, kBase64Suffix) != 0)
    {
        return false;
    }

    const std::string meta = header.substr(0, header.size() - 7);
    const auto semi = meta.find(';');
    mime_type = semi == std::string::npos ? meta : meta.substr(0, semi);
    if (mime_type.empty())
        return false;

    base64_data = uri.substr(comma + 1);
    return !base64_data.empty();
}

inline std::string strip_url_query_and_fragment(const std::string &path)
{
    const auto end = path.find_first_of("?#");
    return end == std::string::npos ? path : path.substr(0, end);
}

inline std::string path_basename(const std::string &path)
{
    const std::string clean = strip_url_query_and_fragment(path);
    const auto pos = clean.find_last_of("/\\");
    return pos == std::string::npos ? clean : clean.substr(pos + 1);
}

inline std::string infer_mime_type_from_path(const std::string &path)
{
    const std::string name = path_basename(path);
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size())
        return {};

    const std::string ext = to_lower_ascii(name.substr(dot));
    if (ext == ".png")
        return "image/png";
    if (ext == ".jpg" || ext == ".jpeg")
        return "image/jpeg";
    if (ext == ".gif")
        return "image/gif";
    if (ext == ".webp")
        return "image/webp";
    if (ext == ".pdf")
        return "application/pdf";
    if (ext == ".wav")
        return "audio/wav";
    if (ext == ".mp3")
        return "audio/mpeg";
    if (ext == ".ogg")
        return "audio/ogg";
    if (ext == ".flac")
        return "audio/flac";
    if (ext == ".webm")
        return "audio/webm";
    if (ext == ".txt")
        return "text/plain";
    if (ext == ".csv")
        return "text/csv";
    if (ext == ".json")
        return "application/json";
    if (ext == ".html" || ext == ".htm")
        return "text/html";
    if (ext == ".md" || ext == ".markdown")
        return "text/markdown";
    return {};
}

inline std::string normalize_mime_type(const std::string &mime)
{
    const auto semi = mime.find(';');
    std::string base = semi == std::string::npos ? mime : mime.substr(0, semi);
    while (!base.empty() && std::isspace(static_cast<unsigned char>(base.front())))
        base.erase(base.begin());
    while (!base.empty() && std::isspace(static_cast<unsigned char>(base.back())))
        base.pop_back();
    return to_lower_ascii(base);
}

inline std::string mime_to_bedrock_image_format(const std::string &mime)
{
    const std::string clean = normalize_mime_type(mime);
    if (clean == "image/png")
        return "png";
    if (clean == "image/jpeg" || clean == "image/jpg")
        return "jpeg";
    if (clean == "image/gif")
        return "gif";
    if (clean == "image/webp")
        return "webp";
    return {};
}

inline std::string mime_to_bedrock_doc_format(const std::string &mime)
{
    const std::string clean = normalize_mime_type(mime);
    if (clean == "application/pdf")
        return "pdf";
    if (clean == "text/csv")
        return "csv";
    if (clean == "text/plain")
        return "txt";
    if (clean == "text/html")
        return "html";
    if (clean == "text/markdown")
        return "md";
    if (clean == "application/msword")
        return "doc";
    if (clean == "application/vnd.openxmlformats-officedocument.wordprocessingml.document")
        return "docx";
    if (clean == "application/vnd.ms-excel")
        return "xls";
    if (clean == "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
        return "xlsx";
    return {};
}

/// Bedrock document names only permit `[A-Za-z0-9 ()\[\]-]` with no consecutive spaces.
inline std::string sanitize_bedrock_doc_name(const std::string &filename)
{
    std::string stem = path_basename(filename);
    const auto dot = stem.rfind('.');
    if (dot != std::string::npos && dot > 0)
        stem.erase(dot);

    std::string clean;
    clean.reserve(stem.size());
    bool last_space = true;
    for (const char c : stem)
    {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc))
        {
            clean.push_back(c);
            last_space = false;
        }
        else if (c == '(' || c == ')' || c == '[' || c == ']' || c == '-')
        {
            clean.push_back(c);
            last_space = false;
        }
        else if (c == '_' || c == '.')
        {
            clean.push_back('-');
            last_space = false;
        }
        else if (std::isspace(uc) && !last_space)
        {
            clean.push_back(' ');
            last_space = true;
        }
    }

    if (clean.size() > 200)
        clean.resize(200);
    while (!clean.empty() && clean.back() == ' ')
        clean.pop_back();

    const bool has_alnum = std::any_of(
        clean.begin(), clean.end(),
        [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0; });
    if (clean.empty() || !has_alnum)
        return "document";
    return clean;
}

inline std::string mime_to_openai_audio_format(const std::string &mime)
{
    const std::string clean = normalize_mime_type(mime);
    if (clean == "audio/wav" || clean == "audio/x-wav" || clean == "audio/wave")
        return "wav";
    if (clean == "audio/mpeg" || clean == "audio/mp3")
        return "mp3";
    return {};
}

} // namespace detail
} // namespace agent_sdk
