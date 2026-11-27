/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MULTIMODAL

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/base64.hpp"
#include "agent_sdk/detail/json_include.hpp"
#include "agent_sdk/detail/json_utils.hpp"

namespace agent_sdk
{

namespace detail
{

inline std::string read_binary_file(const std::string &path,
                                    std::size_t max_bytes = 64ULL * 1024ULL * 1024ULL)
{
    if (path.empty())
        throw std::invalid_argument("file path must not be empty");

    std::error_code ec;
    const std::filesystem::file_status st = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(st))
        throw std::runtime_error("failed to open file: " + path);
    if (!std::filesystem::is_regular_file(st))
        throw std::runtime_error("path is not a regular file: " + path);

    std::error_code size_ec;
    const std::uintmax_t fs_size = std::filesystem::file_size(path, size_ec);
    if (!size_ec && fs_size > static_cast<std::uintmax_t>(max_bytes))
    {
        throw std::runtime_error("file exceeds maximum supported size (" +
                                 std::to_string(max_bytes) + " bytes): " + path);
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        throw std::runtime_error("failed to open file: " + path);

    const std::ifstream::pos_type end_pos = file.tellg();
    if (end_pos < 0)
        throw std::runtime_error("failed to determine file size: " + path);

    const std::uintmax_t raw_size =
        static_cast<std::uintmax_t>(static_cast<std::streamoff>(end_pos));
    if (raw_size > static_cast<std::uintmax_t>(max_bytes) ||
        raw_size > static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max()) ||
        raw_size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max()))
    {
        throw std::runtime_error("file exceeds maximum supported size (" +
                                 std::to_string(max_bytes) + " bytes): " + path);
    }

    const std::size_t size = static_cast<std::size_t>(raw_size);
    std::string contents(size, '\0');
    file.seekg(0, std::ios::beg);
    if (size > 0 && !file.read(&contents[0], static_cast<std::streamsize>(size)))
        throw std::runtime_error("failed to read file: " + path);

    return contents;
}

} // namespace detail

/// Kind of multimodal payload carried in a `ContentPart`.
enum class ContentPartType
{
    Text = 0,
    ImageBytes,
    ImageUrl,
    AudioBytes,
    DocumentBytes,
    DocumentUrl,
    FileUri
};

/// A single text, image, audio, or document part inside a multimodal message.
struct ContentPart
{
    ContentPartType type = ContentPartType::Text;
    std::string text;
    std::string mime_type;
    std::string data_base64;
    std::string url;
    std::string filename;
    std::string detail;

    static ContentPart make_text(std::string value)
    {
        ContentPart part;
        part.type = ContentPartType::Text;
        part.text = std::move(value);
        return part;
    }

    static ContentPart image_bytes(const std::string &raw_bytes,
                                   std::string mime,
                                   std::string image_detail = {})
    {
        return image_base64(detail::base64_encode(raw_bytes), std::move(mime),
                            std::move(image_detail));
    }

    static ContentPart image_base64(std::string base64_data,
                                    std::string mime,
                                    std::string image_detail = {})
    {
        if (mime.empty())
            throw std::invalid_argument("image_base64 requires a non-empty mime_type");
        if (base64_data.empty())
            throw std::invalid_argument("image_base64 requires non-empty data");

        ContentPart part;
        part.type = ContentPartType::ImageBytes;
        part.mime_type = std::move(mime);
        part.data_base64 = std::move(base64_data);
        part.detail = std::move(image_detail);
        return part;
    }

    static ContentPart image_file(const std::string &path,
                                  std::string mime = {},
                                  std::string image_detail = {})
    {
        if (mime.empty())
            mime = detail::infer_mime_type_from_path(path);
        if (mime.empty())
            throw std::invalid_argument("could not infer image MIME type from path: " + path);

        return image_bytes(detail::read_binary_file(path), std::move(mime),
                           std::move(image_detail));
    }

    static ContentPart image_url(std::string target_url, std::string image_detail = {})
    {
        if (target_url.empty())
            throw std::invalid_argument("image_url requires a non-empty URL");

        ContentPart part;
        part.type = ContentPartType::ImageUrl;
        part.url = std::move(target_url);
        part.detail = std::move(image_detail);
        return part;
    }

    static ContentPart audio_bytes(const std::string &raw_bytes, std::string mime)
    {
        return audio_base64(detail::base64_encode(raw_bytes), std::move(mime));
    }

    static ContentPart audio_base64(std::string base64_data, std::string mime)
    {
        if (mime.empty())
            throw std::invalid_argument("audio_base64 requires a non-empty mime_type");
        if (base64_data.empty())
            throw std::invalid_argument("audio_base64 requires non-empty data");

        ContentPart part;
        part.type = ContentPartType::AudioBytes;
        part.mime_type = std::move(mime);
        part.data_base64 = std::move(base64_data);
        return part;
    }

    static ContentPart audio_file(const std::string &path, std::string mime = {})
    {
        if (mime.empty())
            mime = detail::infer_mime_type_from_path(path);
        if (mime.empty())
            throw std::invalid_argument("could not infer audio MIME type from path: " + path);

        return audio_bytes(detail::read_binary_file(path), std::move(mime));
    }

    static ContentPart document_bytes(const std::string &raw_bytes,
                                      std::string mime,
                                      std::string doc_filename = {})
    {
        return document_base64(detail::base64_encode(raw_bytes), std::move(mime),
                               std::move(doc_filename));
    }

    static ContentPart document_base64(std::string base64_data,
                                       std::string mime,
                                       std::string doc_filename = {})
    {
        if (mime.empty())
            throw std::invalid_argument("document_base64 requires a non-empty mime_type");
        if (base64_data.empty())
            throw std::invalid_argument("document_base64 requires non-empty data");

        ContentPart part;
        part.type = ContentPartType::DocumentBytes;
        part.mime_type = std::move(mime);
        part.data_base64 = std::move(base64_data);
        part.filename = std::move(doc_filename);
        return part;
    }

    static ContentPart document_url(std::string target_url,
                                    std::string mime = "application/pdf",
                                    std::string doc_filename = {})
    {
        if (target_url.empty())
            throw std::invalid_argument("document_url requires a non-empty URL");

        ContentPart part;
        part.type = ContentPartType::DocumentUrl;
        part.url = std::move(target_url);
        part.mime_type = std::move(mime);
        part.filename = std::move(doc_filename);
        return part;
    }

    static ContentPart pdf_bytes(const std::string &raw_bytes,
                                 std::string doc_filename = "document.pdf")
    {
        return document_bytes(raw_bytes, "application/pdf", std::move(doc_filename));
    }

    static ContentPart pdf_file(const std::string &path, std::string doc_filename = {})
    {
        if (doc_filename.empty())
            doc_filename = detail::path_basename(path);
        return pdf_bytes(detail::read_binary_file(path), std::move(doc_filename));
    }

    static ContentPart file_uri(std::string target_uri, std::string mime = {})
    {
        if (target_uri.empty())
            throw std::invalid_argument("file_uri requires a non-empty URI");

        ContentPart part;
        part.type = ContentPartType::FileUri;
        part.url = std::move(target_uri);
        part.mime_type = std::move(mime);
        return part;
    }

    bool is_text() const { return type == ContentPartType::Text; }

    std::string describe_text() const
    {
        switch (type)
        {
        case ContentPartType::Text:
            return text;
        case ContentPartType::ImageBytes:
            return "[image: " + (mime_type.empty() ? std::string("binary") : mime_type) + "]";
        case ContentPartType::ImageUrl:
            return "[image_url: " + url + "]";
        case ContentPartType::AudioBytes:
            return "[audio: " + (mime_type.empty() ? std::string("binary") : mime_type) + "]";
        case ContentPartType::DocumentBytes:
            return "[document: " + (!filename.empty() ? filename : mime_type) + "]";
        case ContentPartType::DocumentUrl:
            return "[document_url: " + url + "]";
        case ContentPartType::FileUri:
            return "[file_uri: " + url + "]";
        }
        return {};
    }

    nlohmann::json to_json() const
    {
        switch (type)
        {
        case ContentPartType::Text:
            return {{"type", "text"}, {"text", text}};
        case ContentPartType::ImageBytes:
        {
            nlohmann::json out = {
                {"type", "image"},
                {"mime_type", mime_type},
                {"data", data_base64}};
            if (!detail.empty())
                out["detail"] = detail;
            return out;
        }
        case ContentPartType::ImageUrl:
        {
            nlohmann::json out = {{"type", "image_url"}, {"url", url}};
            if (!detail.empty())
                out["detail"] = detail;
            return out;
        }
        case ContentPartType::AudioBytes:
            return {{"type", "audio"}, {"mime_type", mime_type}, {"data", data_base64}};
        case ContentPartType::DocumentBytes:
        {
            nlohmann::json out = {
                {"type", "document"},
                {"mime_type", mime_type},
                {"data", data_base64}};
            if (!filename.empty())
                out["filename"] = filename;
            return out;
        }
        case ContentPartType::DocumentUrl:
        {
            nlohmann::json out = {
                {"type", "document_url"},
                {"url", url}};
            if (!mime_type.empty())
                out["mime_type"] = mime_type;
            if (!filename.empty())
                out["filename"] = filename;
            return out;
        }
        case ContentPartType::FileUri:
        {
            nlohmann::json out = {{"type", "file_uri"}, {"uri", url}};
            if (!mime_type.empty())
                out["mime_type"] = mime_type;
            return out;
        }
        }
        return {{"type", "text"}, {"text", text}};
    }

    static bool from_json(const nlohmann::json &value, ContentPart &out)
    {
        if (!value.is_object())
            return false;

        out = ContentPart{};
        const std::string kind = detail::json_string_or(value, "type");
        if (kind == "text" || kind == "input_text")
        {
            out.type = ContentPartType::Text;
            out.text = detail::json_string_or(value, "text");
            return true;
        }

        if (kind == "image")
        {
            const std::string data = detail::json_string_or(value, "data");
            const std::string mime = detail::json_string_or(value, "mime_type");
            if (data.empty() || mime.empty())
                return false;
            out.type = ContentPartType::ImageBytes;
            out.data_base64 = data;
            out.mime_type = mime;
            out.detail = detail::json_string_or(value, "detail");
            return true;
        }

        if (kind == "image_url")
        {
            std::string target_url = detail::json_string_or(value, "url");
            std::string img_detail = detail::json_string_or(value, "detail");
            if (target_url.empty() && value.contains("image_url"))
            {
                if (value["image_url"].is_string())
                {
                    target_url = value["image_url"].get<std::string>();
                }
                else if (value["image_url"].is_object())
                {
                    target_url = detail::json_string_or(value["image_url"], "url");
                    if (img_detail.empty())
                        img_detail = detail::json_string_or(value["image_url"], "detail");
                }
            }
            if (target_url.empty())
                return false;

            std::string data_mime;
            std::string data_b64;
            if (detail::parse_data_uri(target_url, data_mime, data_b64))
            {
                out.type = ContentPartType::ImageBytes;
                out.mime_type = std::move(data_mime);
                out.data_base64 = std::move(data_b64);
                out.detail = std::move(img_detail);
                return true;
            }

            out.type = ContentPartType::ImageUrl;
            out.url = std::move(target_url);
            out.detail = std::move(img_detail);
            return true;
        }

        if (kind == "audio")
        {
            const std::string data = detail::json_string_or(value, "data");
            const std::string mime = detail::json_string_or(value, "mime_type");
            if (data.empty() || mime.empty())
                return false;
            out.type = ContentPartType::AudioBytes;
            out.data_base64 = data;
            out.mime_type = mime;
            return true;
        }

        if (kind == "document")
        {
            const std::string data = detail::json_string_or(value, "data");
            const std::string mime = detail::json_string_or(value, "mime_type");
            if (data.empty() || mime.empty())
                return false;
            out.type = ContentPartType::DocumentBytes;
            out.data_base64 = data;
            out.mime_type = mime;
            out.filename = detail::json_string_or(value, "filename");
            return true;
        }

        if (kind == "document_url")
        {
            const std::string target_url = detail::json_string_or(value, "url");
            if (target_url.empty())
                return false;
            out.type = ContentPartType::DocumentUrl;
            out.url = target_url;
            out.mime_type = detail::json_string_or(value, "mime_type", "application/pdf");
            out.filename = detail::json_string_or(value, "filename");
            return true;
        }

        if (kind == "file_uri")
        {
            const std::string uri = detail::json_string_or(value, "uri",
                                                           detail::json_string_or(value, "url"));
            if (uri.empty())
                return false;
            out.type = ContentPartType::FileUri;
            out.url = uri;
            out.mime_type = detail::json_string_or(value, "mime_type");
            return true;
        }

        return false;
    }
};

inline nlohmann::json content_parts_to_json(const std::vector<ContentPart> &parts)
{
    nlohmann::json result = nlohmann::json::array();
    for (const auto &part : parts)
        result.push_back(part.to_json());
    return result;
}

inline std::vector<ContentPart> content_parts_from_json(const nlohmann::json &value)
{
    std::vector<ContentPart> parts;
    if (!value.is_array())
        return parts;

    for (const auto &item : value)
    {
        ContentPart parsed;
        if (ContentPart::from_json(item, parsed))
            parts.push_back(std::move(parsed));
    }
    return parts;
}

inline bool has_non_text_parts(const nlohmann::json &content_array)
{
    if (!content_array.is_array())
        return false;
    for (const auto &item : content_array)
    {
        ContentPart parsed;
        if (ContentPart::from_json(item, parsed) && !parsed.is_text())
            return true;
    }
    return false;
}

inline nlohmann::json make_multimodal_tool_result(
    const std::vector<ContentPart> &parts,
    bool ok = true,
    nlohmann::json metadata = nlohmann::json::object())
{
    nlohmann::json out = metadata.is_object() ? std::move(metadata) : nlohmann::json::object();
    out["ok"] = ok;

    std::string part_text;
    for (const auto &part : parts)
    {
        if (!part.is_text() || part.text.empty())
            continue;
        if (!part_text.empty())
            part_text.push_back('\n');
        part_text += part.text;
    }

    if (!out.contains("text"))
    {
        out["text"] = !part_text.empty()
                          ? std::move(part_text)
                          : (!parts.empty() ? std::string("[multimodal tool output]") : std::string{});
    }
    else if (out["text"].is_string())
    {
        std::string existing = out["text"].get<std::string>();
        if (existing.empty())
        {
            out["text"] = !part_text.empty()
                              ? std::move(part_text)
                              : (!parts.empty() ? std::string("[multimodal tool output]") : std::string{});
        }
        else if (!part_text.empty() && existing != part_text)
        {
            out["text"] = existing + "\n" + part_text;
        }
    }

    out["_agent_sdk_content"] = content_parts_to_json(parts);
    return out;
}

} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MULTIMODAL
