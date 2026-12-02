/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/url.hpp"

namespace agent_sdk
{
namespace structured
{

/// Constrained output format mode sent to compatible LLM providers.
enum class ResponseFormatKind
{
    Text = 0,
    JsonObject = 1,
    JsonSchema = 2
};

inline const char *to_string(ResponseFormatKind kind)
{
    switch (kind)
    {
    case ResponseFormatKind::Text:
        return "text";
    case ResponseFormatKind::JsonObject:
        return "json_object";
    case ResponseFormatKind::JsonSchema:
        return "json_schema";
    }
    return "text";
}

inline ResponseFormatKind response_format_kind_from_string(const std::string &raw)
{
    const std::string lower = detail::to_lower_ascii(detail::trim_copy(raw));
    if (lower == "text")
        return ResponseFormatKind::Text;
    if (lower == "json_object")
        return ResponseFormatKind::JsonObject;
    if (lower == "json_schema")
        return ResponseFormatKind::JsonSchema;
    throw std::invalid_argument("unknown response_format type: " + raw);
}

namespace detail_structured
{

inline bool is_ascii_alnum(unsigned char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
}

inline bool is_ascii_digit(unsigned char ch)
{
    return ch >= '0' && ch <= '9';
}

} // namespace detail_structured

/// Sanitize a C++ type identifier or label into `[A-Za-z0-9_-]{1,64}`.
inline std::string sanitize_schema_name(const std::string &raw)
{
    std::string base = detail::trim_copy(raw);
    const std::size_t scope = base.rfind("::");
    if (scope != std::string::npos)
        base = base.substr(scope + 2);

    std::string out;
    out.reserve(base.size());
    for (unsigned char ch : base)
    {
        if (detail_structured::is_ascii_alnum(ch) || ch == '_' || ch == '-')
            out.push_back(static_cast<char>(ch));
        else
            out.push_back('_');
    }

    while (!out.empty() && out.front() == '_')
        out.erase(out.begin());
    while (!out.empty() && out.back() == '_')
        out.pop_back();

    if (out.empty())
        out = "structured_output";
    if (out.size() > 64)
        out.resize(64);
    return out;
}

inline bool is_valid_schema_name(const std::string &name)
{
    if (name.empty() || name.size() > 64)
        return false;
    for (unsigned char ch : name)
    {
        if (!detail_structured::is_ascii_alnum(ch) && ch != '_' && ch != '-')
            return false;
    }
    return true;
}

/// Provider response-format specification (plain text, JSON mode, or JSON Schema).
struct ResponseFormat
{
    ResponseFormatKind kind = ResponseFormatKind::Text;
    std::string name;
    std::string description;
    nlohmann::json schema = nlohmann::json::object();
    bool strict = true;

    static ResponseFormat text()
    {
        ResponseFormat rf;
        rf.kind = ResponseFormatKind::Text;
        return rf;
    }

    static ResponseFormat json_object()
    {
        ResponseFormat rf;
        rf.kind = ResponseFormatKind::JsonObject;
        return rf;
    }

    static ResponseFormat json_schema(std::string schema_name,
                                      nlohmann::json json_schema_obj,
                                      bool strict_mode = true,
                                      std::string desc = {})
    {
        ResponseFormat rf;
        rf.kind = ResponseFormatKind::JsonSchema;
        rf.name = std::move(schema_name);
        rf.description = std::move(desc);
        rf.schema = std::move(json_schema_obj);
        rf.strict = strict_mode;
        return rf;
    }

    void validate() const
    {
        if (kind == ResponseFormatKind::JsonSchema)
        {
            if (!is_valid_schema_name(name))
            {
                throw std::invalid_argument(
                    "ResponseFormat json_schema name must match [A-Za-z0-9_-]{1,64}");
            }
            if (!schema.is_object() || schema.empty())
            {
                throw std::invalid_argument(
                    "ResponseFormat json_schema requires a non-empty JSON object schema");
            }
        }
    }

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"type", to_string(kind)}};
        if (kind == ResponseFormatKind::JsonSchema)
        {
            nlohmann::json js = {
                {"name", name},
                {"schema", schema},
                {"strict", strict}};
            if (!description.empty())
                js["description"] = description;
            out["json_schema"] = std::move(js);
        }
        return out;
    }

    static ResponseFormat from_json(const nlohmann::json &j)
    {
        if (!j.is_object())
            throw std::invalid_argument("response_format must be a JSON object");
        if (!j.contains("type") || !j["type"].is_string())
            throw std::invalid_argument("response_format missing string 'type'");

        ResponseFormat out;
        out.kind = response_format_kind_from_string(j["type"].get<std::string>());
        if (out.kind != ResponseFormatKind::JsonSchema)
            return out;

        if (j.contains("json_schema") && !j["json_schema"].is_object())
            throw std::invalid_argument("json_schema response_format 'json_schema' must be a JSON object");
        const nlohmann::json &src = j.contains("json_schema") ? j["json_schema"] : j;
        if (!src.contains("name") || !src["name"].is_string())
            throw std::invalid_argument("json_schema response_format missing string 'name'");
        if (!src.contains("schema") || !src["schema"].is_object())
            throw std::invalid_argument("json_schema response_format missing object 'schema'");

        out.name = src["name"].get<std::string>();
        out.schema = src["schema"];
        if (src.contains("description"))
        {
            if (!src["description"].is_string())
                throw std::invalid_argument("json_schema 'description' must be a string");
            out.description = src["description"].get<std::string>();
        }
        if (src.contains("strict"))
        {
            if (!src["strict"].is_boolean())
                throw std::invalid_argument("json_schema 'strict' must be a boolean");
            out.strict = src["strict"].get<bool>();
        }
        out.validate();
        return out;
    }
};

namespace detail_structured
{

inline bool schema_allows_null(const nlohmann::json &s,
                               int depth = 0,
                               bool include_openapi_nullable = true)
{
    if (depth > 32 || !s.is_object())
        return false;
    if (s.contains("type"))
    {
        const auto &t = s["type"];
        if (t.is_string() && t.get_ref<const std::string &>() == "null")
            return true;
        if (t.is_array())
        {
            for (const auto &item : t)
            {
                if (item.is_string() && item.get_ref<const std::string &>() == "null")
                    return true;
            }
        }
    }
    if (include_openapi_nullable && detail::json_bool_or(s, "nullable", false))
        return true;
    for (const char *comb : {"anyOf", "oneOf"})
    {
        if (s.contains(comb) && s[comb].is_array())
        {
            for (const auto &branch : s[comb])
            {
                if (schema_allows_null(branch, depth + 1, include_openapi_nullable))
                    return true;
            }
        }
    }
    return false;
}

inline bool is_object_schema(const nlohmann::json &s)
{
    if (!s.is_object())
        return false;
    if (s.contains("properties") && s["properties"].is_object())
        return true;
    if (s.contains("type"))
    {
        const auto &t = s["type"];
        if (t.is_string() && t.get_ref<const std::string &>() == "object")
            return true;
        if (t.is_array())
        {
            for (const auto &item : t)
            {
                if (item.is_string() && item.get_ref<const std::string &>() == "object")
                    return true;
            }
        }
    }
    return false;
}

inline std::size_t utf8_codepoint_count(const std::string &s)
{
    std::size_t count = 0;
    const std::size_t n = s.size();
    std::size_t i = 0;
    while (i < n)
    {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 < 0x80U)
        {
            ++count;
            ++i;
        }
        else if (b0 >= 0xC2U && b0 <= 0xDFU)
        {
            if (i + 1 < n && (static_cast<unsigned char>(s[i + 1]) & 0xC0U) == 0x80U)
                i += 2;
            else
                ++i;
            ++count;
        }
        else if (b0 >= 0xE0U && b0 <= 0xEFU)
        {
            if (i + 2 < n)
            {
                const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
                const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
                const bool valid_b1 = (b1 & 0xC0U) == 0x80U &&
                                      !(b0 == 0xE0U && b1 < 0xA0U) &&
                                      !(b0 == 0xEDU && b1 >= 0xA0U);
                if (valid_b1 && (b2 & 0xC0U) == 0x80U)
                {
                    ++count;
                    i += 3;
                    continue;
                }
            }
            ++count;
            ++i;
        }
        else if (b0 >= 0xF0U && b0 <= 0xF4U)
        {
            if (i + 3 < n)
            {
                const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
                const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
                const unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
                const bool valid_b1 = (b1 & 0xC0U) == 0x80U &&
                                      !(b0 == 0xF0U && b1 < 0x90U) &&
                                      !(b0 == 0xF4U && b1 > 0x8FU);
                if (valid_b1 && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U)
                {
                    ++count;
                    i += 4;
                    continue;
                }
            }
            ++count;
            ++i;
        }
        else
        {
            ++count;
            ++i;
        }
    }
    return count;
}

inline std::optional<int> compare_int64_double(std::int64_t s, double d)
{
    if (std::isnan(d))
        return std::nullopt;
    const double neg_2_63 = -std::ldexp(1.0, 63);
    const double pos_2_63 = std::ldexp(1.0, 63);
    if (d < neg_2_63)
        return 1;
    if (d >= pos_2_63)
        return -1;
    const double t = std::trunc(d);
    const std::int64_t di = static_cast<std::int64_t>(t);
    if (s < di)
        return -1;
    if (s > di)
        return 1;
    if (d > t)
        return -1;
    if (d < t)
        return 1;
    return 0;
}

inline std::optional<int> compare_uint64_double(std::uint64_t u, double d)
{
    if (std::isnan(d))
        return std::nullopt;
    if (d < 0.0)
        return 1;
    const double pos_2_64 = std::ldexp(1.0, 64);
    if (d >= pos_2_64)
        return -1;
    const double t = std::trunc(d);
    const std::uint64_t du = static_cast<std::uint64_t>(t);
    if (u < du)
        return -1;
    if (u > du)
        return 1;
    if (d > t)
        return -1;
    return 0;
}

inline std::optional<int> compare_json_numbers(const nlohmann::json &a, const nlohmann::json &b)
{
    if (!a.is_number() || !b.is_number())
        return std::nullopt;

    if (a.is_number_float() || b.is_number_float())
    {
        if (a.is_number_unsigned() && b.is_number_float())
            return compare_uint64_double(a.get<std::uint64_t>(), b.get<double>());
        if (a.is_number_float() && b.is_number_unsigned())
        {
            const auto r = compare_uint64_double(b.get<std::uint64_t>(), a.get<double>());
            return r ? std::optional<int>(-(*r)) : std::nullopt;
        }
        if (a.is_number_integer() && b.is_number_float())
            return compare_int64_double(a.get<std::int64_t>(), b.get<double>());
        if (a.is_number_float() && b.is_number_integer())
        {
            const auto r = compare_int64_double(b.get<std::int64_t>(), a.get<double>());
            return r ? std::optional<int>(-(*r)) : std::nullopt;
        }
        const double da = a.get<double>();
        const double db = b.get<double>();
        if (std::isnan(da) || std::isnan(db))
            return std::nullopt;
        if (da < db)
            return -1;
        if (da > db)
            return 1;
        return 0;
    }

    if (a.is_number_unsigned() && b.is_number_unsigned())
    {
        const auto ua = a.get<std::uint64_t>();
        const auto ub = b.get<std::uint64_t>();
        return ua < ub ? -1 : (ua > ub ? 1 : 0);
    }
    if (a.is_number_unsigned() && b.is_number_integer())
    {
        const auto ua = a.get<std::uint64_t>();
        const auto sb = b.get<std::int64_t>();
        if (sb < 0)
            return 1;
        const auto ub = static_cast<std::uint64_t>(sb);
        return ua < ub ? -1 : (ua > ub ? 1 : 0);
    }
    if (a.is_number_integer() && b.is_number_unsigned())
    {
        const auto sa = a.get<std::int64_t>();
        const auto ub = b.get<std::uint64_t>();
        if (sa < 0)
            return -1;
        const auto ua = static_cast<std::uint64_t>(sa);
        return ua < ub ? -1 : (ua > ub ? 1 : 0);
    }

    const auto sa = a.get<std::int64_t>();
    const auto sb = b.get<std::int64_t>();
    return sa < sb ? -1 : (sa > sb ? 1 : 0);
}

inline bool json_values_equal(const nlohmann::json &a, const nlohmann::json &b)
{
    if (a.is_number() && b.is_number())
    {
        const auto cmp = compare_json_numbers(a, b);
        return cmp.has_value() && *cmp == 0;
    }
    if (a.is_array() && b.is_array())
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (!json_values_equal(a[i], b[i]))
                return false;
        }
        return true;
    }
    if (a.is_object() && b.is_object())
    {
        if (a.size() != b.size())
            return false;
        for (auto it = a.begin(); it != a.end(); ++it)
        {
            const auto bit = b.find(it.key());
            if (bit == b.end() || !json_values_equal(it.value(), bit.value()))
                return false;
        }
        return true;
    }
    return a.type() == b.type() && a == b;
}

inline const nlohmann::json *resolve_local_ref(const std::string &ref,
                                               const nlohmann::json &root)
{
    if (ref == "#")
        return &root;
    if (ref.size() < 2 || ref[0] != '#' || ref[1] != '/')
        return nullptr;

    const nlohmann::json *cur = &root;
    std::size_t pos = 2;
    while (pos <= ref.size())
    {
        const std::size_t slash = ref.find('/', pos);
        const std::string raw_seg =
            slash == std::string::npos ? ref.substr(pos) : ref.substr(pos, slash - pos);

        std::string token;
        token.reserve(raw_seg.size());
        for (std::size_t i = 0; i < raw_seg.size(); ++i)
        {
            if (raw_seg[i] == '~' && i + 1 < raw_seg.size())
            {
                if (raw_seg[i + 1] == '1')
                {
                    token.push_back('/');
                    ++i;
                    continue;
                }
                if (raw_seg[i + 1] == '0')
                {
                    token.push_back('~');
                    ++i;
                    continue;
                }
            }
            token.push_back(raw_seg[i]);
        }

        if (cur->is_object())
        {
            const auto it = cur->find(token);
            if (it == cur->end())
                return nullptr;
            cur = &(*it);
        }
        else if (cur->is_array())
        {
            if (token.empty())
                return nullptr;
            for (unsigned char ch : token)
            {
                if (!is_ascii_digit(ch))
                    return nullptr;
            }
            std::size_t idx = 0;
            try
            {
                idx = static_cast<std::size_t>(std::stoull(token));
            }
            catch (...)
            {
                return nullptr;
            }
            if (idx >= cur->size())
                return nullptr;
            cur = &((*cur)[idx]);
        }
        else
        {
            return nullptr;
        }

        if (slash == std::string::npos)
            break;
        pos = slash + 1;
    }
    return cur;
}

inline bool instance_matches_primitive_type(const nlohmann::json &instance,
                                            const std::string &expected)
{
    if (expected == "null")
        return instance.is_null();
    if (expected == "boolean")
        return instance.is_boolean();
    if (expected == "object")
        return instance.is_object();
    if (expected == "array")
        return instance.is_array();
    if (expected == "string")
        return instance.is_string();
    if (expected == "number")
        return instance.is_number();
    if (expected == "integer")
    {
        if (instance.is_number_integer())
            return true;
        if (instance.is_number_float())
        {
            const double v = instance.get<double>();
            return std::isfinite(v) && std::trunc(v) == v;
        }
        return false;
    }
    return false;
}

} // namespace detail_structured

namespace detail_structured
{

inline nlohmann::json normalize_schema_impl(nlohmann::json schema,
                                            bool rewrite_required_and_nullable,
                                            int max_depth)
{
    if (max_depth <= 0 || !schema.is_object())
        return schema;

    bool was_nullable = false;
    if (rewrite_required_and_nullable && schema.contains("nullable") &&
        schema["nullable"].is_boolean())
    {
        was_nullable = schema["nullable"].get<bool>();
        schema.erase("nullable");
    }

    if (schema.contains("properties") && schema["properties"].is_object())
    {
        std::set<std::string> orig_required_set;
        std::vector<std::string> orig_required_order;
        if (schema.contains("required") && schema["required"].is_array())
        {
            for (const auto &item : schema["required"])
            {
                if (item.is_string())
                {
                    const std::string &key = item.get_ref<const std::string &>();
                    if (orig_required_set.insert(key).second)
                        orig_required_order.push_back(key);
                }
            }
        }

        nlohmann::json &props = schema["properties"];
        nlohmann::json new_required = nlohmann::json::array();
        for (auto it = props.begin(); it != props.end(); ++it)
        {
            nlohmann::json norm =
                normalize_schema_impl(it.value(), rewrite_required_and_nullable, max_depth - 1);
            const bool allow_null_in_place =
                schema_allows_null(norm, 0, !rewrite_required_and_nullable);
            if (orig_required_set.find(it.key()) == orig_required_set.end() && !allow_null_in_place)
            {
                norm = nlohmann::json{
                    {"anyOf", nlohmann::json::array({std::move(norm), nlohmann::json{{"type", "null"}}})}};
            }
            it.value() = std::move(norm);
            if (rewrite_required_and_nullable)
                new_required.push_back(it.key());
        }
        if (rewrite_required_and_nullable)
        {
            for (const auto &key : orig_required_order)
            {
                if (!props.contains(key))
                    new_required.push_back(key);
            }
            schema["required"] = std::move(new_required);
        }
        if (!schema.contains("additionalProperties"))
            schema["additionalProperties"] = false;
    }
    else if (is_object_schema(schema) && !schema.contains("additionalProperties"))
    {
        if (rewrite_required_and_nullable)
        {
            schema["properties"] = nlohmann::json::object();
            if (!schema.contains("required"))
                schema["required"] = nlohmann::json::array();
        }
        schema["additionalProperties"] = false;
    }

    if (schema.contains("items") && schema["items"].is_object())
    {
        schema["items"] =
            normalize_schema_impl(schema["items"], rewrite_required_and_nullable, max_depth - 1);
    }

    if (schema.contains("additionalProperties") && schema["additionalProperties"].is_object())
    {
        schema["additionalProperties"] = normalize_schema_impl(
            schema["additionalProperties"], rewrite_required_and_nullable, max_depth - 1);
    }

    for (const char *arr_key : {"anyOf", "oneOf", "allOf"})
    {
        if (schema.contains(arr_key) && schema[arr_key].is_array())
        {
            for (auto &sub : schema[arr_key])
                sub = normalize_schema_impl(sub, rewrite_required_and_nullable, max_depth - 1);
        }
    }

    for (const char *defs_key : {"$defs", "definitions"})
    {
        if (schema.contains(defs_key) && schema[defs_key].is_object())
        {
            for (auto it = schema[defs_key].begin(); it != schema[defs_key].end(); ++it)
            {
                it.value() = normalize_schema_impl(
                    it.value(), rewrite_required_and_nullable, max_depth - 1);
            }
        }
    }

    if (was_nullable && !schema_allows_null(schema, 0, false))
    {
        nlohmann::json defs_hoist = nlohmann::json::object();
        for (const char *defs_key : {"$defs", "definitions"})
        {
            if (schema.contains(defs_key))
            {
                defs_hoist[defs_key] = std::move(schema[defs_key]);
                schema.erase(defs_key);
            }
        }
        nlohmann::json wrapped = {
            {"anyOf", nlohmann::json::array({std::move(schema), nlohmann::json{{"type", "null"}}})}};
        for (auto it = defs_hoist.begin(); it != defs_hoist.end(); ++it)
            wrapped[it.key()] = std::move(it.value());
        schema = std::move(wrapped);
    }

    return schema;
}

} // namespace detail_structured

/**
 * Recursively normalize an object JSON schema for strict provider decoding.
 *
 * Sets `"additionalProperties": false` on object schemas when omitted, ensures
 * `"required"` includes all property keys, converts `"nullable": true`, and
 * wraps previously-optional property schemas with `null`.
 */
inline nlohmann::json normalize_strict_object_schema(nlohmann::json schema, int max_depth = 64)
{
    return detail_structured::normalize_schema_impl(std::move(schema), true, max_depth);
}

/// Extract candidate JSON values from direct text, markdown code fences, or balanced spans.
inline std::vector<nlohmann::json> extract_json_candidates(const std::string &text, bool allow_fenced)
{
    std::vector<nlohmann::json> candidates;
    const std::string trimmed = detail::trim_copy(text);
    if (trimmed.empty())
        return candidates;

    {
        nlohmann::json parsed = nlohmann::json::parse(trimmed, nullptr, false);
        if (!parsed.is_discarded())
        {
            candidates.push_back(std::move(parsed));
            return candidates;
        }
    }

    if (allow_fenced)
    {
        std::size_t search = 0;
        while (search < text.size())
        {
            const std::size_t open = text.find("```", search);
            if (open == std::string::npos)
                break;

            const std::size_t after_ticks = open + 3;
            const std::size_t close = text.find("```", after_ticks);
            if (close == std::string::npos)
                break;

            std::size_t content_start = after_ticks;
            const std::size_t newline = text.find('\n', after_ticks);
            const bool has_header_newline = (newline != std::string::npos && newline < close);
            if (has_header_newline)
                content_start = newline + 1;

            const std::string inner =
                detail::trim_copy(text.substr(content_start, close - content_start));
            if (!inner.empty())
            {
                nlohmann::json parsed = nlohmann::json::parse(inner, nullptr, false);
                if (!parsed.is_discarded())
                {
                    candidates.push_back(std::move(parsed));
                }
                else if (!has_header_newline)
                {
                    std::size_t tag_end = 0;
                    while (tag_end < inner.size())
                    {
                        const unsigned char ch = static_cast<unsigned char>(inner[tag_end]);
                        if (!detail_structured::is_ascii_alnum(ch) && ch != '_' && ch != '-')
                            break;
                        ++tag_end;
                    }
                    if (tag_end > 0 && tag_end < inner.size() &&
                        (inner[tag_end] == ' ' || inner[tag_end] == '\t' || inner[tag_end] == '\r'))
                    {
                        const std::string untagged = detail::trim_copy(inner.substr(tag_end));
                        if (!untagged.empty())
                        {
                            nlohmann::json retry_parsed =
                                nlohmann::json::parse(untagged, nullptr, false);
                            if (!retry_parsed.is_discarded())
                                candidates.push_back(std::move(retry_parsed));
                        }
                    }
                }
            }
            search = close + 3;
        }
        if (!candidates.empty())
            return candidates;
    }

    struct Span
    {
        std::size_t begin;
        std::size_t end;
    };
    std::vector<std::pair<char, std::size_t>> stack;
    std::vector<Span> top_spans;
    std::vector<Span> inner_spans;
    bool in_str = false;
    bool escaped = false;

    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (stack.empty() && !allow_fenced && text.compare(i, 3, "```") == 0)
        {
            const std::size_t close = text.find("```", i + 3);
            if (close == std::string::npos)
                break;
            i = close + 2;
            continue;
        }

        const char ch = text[i];
        if (!stack.empty() && in_str)
        {
            if (escaped)
                escaped = false;
            else if (ch == '\\')
                escaped = true;
            else if (ch == '"')
                in_str = false;
            continue;
        }

        if (!stack.empty() && ch == '"')
        {
            in_str = true;
            continue;
        }

        if (ch == '{' || ch == '[')
        {
            stack.emplace_back(ch, i);
        }
        else if (ch == '}' || ch == ']')
        {
            if (!stack.empty())
            {
                const char expected_open = (ch == '}') ? '{' : '[';
                if (stack.back().first == expected_open)
                {
                    const std::size_t open_pos = stack.back().second;
                    stack.pop_back();
                    if (stack.empty())
                    {
                        if (top_spans.size() < 64)
                            top_spans.push_back({open_pos, i});
                    }
                    else if (inner_spans.size() < 32)
                    {
                        inner_spans.push_back({open_pos, i});
                    }
                }
                else
                {
                    stack.clear();
                    in_str = false;
                    escaped = false;
                }
            }
        }
    }

    for (const auto &sp : top_spans)
    {
        nlohmann::json parsed =
            nlohmann::json::parse(text.substr(sp.begin, sp.end - sp.begin + 1), nullptr, false);
        if (!parsed.is_discarded())
            candidates.push_back(std::move(parsed));
    }
    if (candidates.empty())
    {
        for (const auto &sp : inner_spans)
        {
            nlohmann::json parsed =
                nlohmann::json::parse(text.substr(sp.begin, sp.end - sp.begin + 1), nullptr, false);
            if (!parsed.is_discarded())
                candidates.push_back(std::move(parsed));
        }
    }
    return candidates;
}

/// Extract a JSON value from direct text, markdown code fences, or balanced braces/brackets.
inline bool extract_json_payload(const std::string &text,
                                 bool allow_fenced,
                                 nlohmann::json &out,
                                 std::string &error_out,
                                 const std::string &expected_type = {})
{
    out = nlohmann::json();
    error_out.clear();

    if (detail::trim_copy(text).empty())
    {
        error_out = "model response is empty";
        return false;
    }

    std::vector<nlohmann::json> candidates = extract_json_candidates(text, allow_fenced);
    if (candidates.empty())
    {
        error_out = "response did not contain valid JSON";
        return false;
    }

    if (!expected_type.empty())
    {
        for (auto &cand : candidates)
        {
            if (detail_structured::instance_matches_primitive_type(cand, expected_type))
            {
                out = std::move(cand);
                return true;
            }
        }
    }
    else if (candidates.size() > 1 && candidates[0].is_array() && candidates[0].size() == 1 &&
             candidates[0][0].is_number_integer())
    {
        // Prefer an object payload when prose starts with a citation marker such as `[1]`.
        for (auto &cand : candidates)
        {
            if (cand.is_object())
            {
                out = std::move(cand);
                return true;
            }
        }
    }

    out = std::move(candidates.front());
    return true;
}

/// Single JSON Schema validation diagnostic with JSON-pointer-like path.
struct ValidationError
{
    std::string path;
    std::string message;
};

/// Outcome of validating a JSON value against a JSON Schema.
struct ValidationResult
{
    bool valid = true;
    std::vector<ValidationError> errors;

    std::string summary() const
    {
        if (valid || errors.empty())
            return {};
        std::ostringstream oss;
        const std::size_t shown = std::min<std::size_t>(errors.size(), 5);
        for (std::size_t i = 0; i < shown; ++i)
        {
            if (i > 0)
                oss << "; ";
            oss << (errors[i].path.empty() ? "$" : errors[i].path) << ": " << errors[i].message;
        }
        if (errors.size() > shown)
            oss << " (+" << (errors.size() - shown) << " more)";
        return oss.str();
    }
};

namespace detail_structured
{

inline void validate_node(const nlohmann::json &instance,
                          const nlohmann::json &schema,
                          const nlohmann::json &root_schema,
                          const std::string &path,
                          int depth,
                          std::set<std::string> &active_refs,
                          std::vector<ValidationError> &errors)
{
    if (depth <= 0)
    {
        errors.push_back({path, "maximum schema validation depth exceeded"});
        return;
    }

    if (schema.is_boolean())
    {
        if (!schema.get<bool>())
            errors.push_back({path, "value rejected by false schema"});
        return;
    }

    if (!schema.is_object())
    {
        errors.push_back({path, "schema node must be an object or boolean"});
        return;
    }

    const bool nullable = detail::json_bool_or(schema, "nullable", false);
    if (nullable && instance.is_null())
        return;

    if (schema.contains("$ref"))
    {
        if (!schema["$ref"].is_string())
        {
            errors.push_back({path, "schema '$ref' must be a string"});
            return;
        }
        const std::string ref = schema["$ref"].get<std::string>();
        const std::string cycle_key = ref + "@" + path;
        if (!active_refs.insert(cycle_key).second)
        {
            errors.push_back({path, "cyclic '$ref' detected: " + ref});
            return;
        }
        const nlohmann::json *target = resolve_local_ref(ref, root_schema);
        if (!target)
        {
            active_refs.erase(cycle_key);
            errors.push_back({path, "unresolved '$ref': " + ref});
            return;
        }
        validate_node(instance, *target, root_schema, path, depth - 1, active_refs, errors);
        active_refs.erase(cycle_key);
    }

    if (schema.contains("type"))
    {
        bool type_ok = false;
        if (schema["type"].is_string())
        {
            type_ok = instance_matches_primitive_type(
                instance, schema["type"].get_ref<const std::string &>());
        }
        else if (schema["type"].is_array())
        {
            for (const auto &t : schema["type"])
            {
                if (t.is_string() &&
                    instance_matches_primitive_type(instance, t.get_ref<const std::string &>()))
                {
                    type_ok = true;
                    break;
                }
            }
        }
        else
        {
            errors.push_back({path, "schema 'type' must be a string or array"});
            return;
        }

        if (!type_ok)
        {
            errors.push_back({path, std::string("unexpected JSON type '") + instance.type_name() + "'"});
            return;
        }
    }

    if (schema.contains("const"))
    {
        if (!json_values_equal(instance, schema["const"]))
            errors.push_back({path, "value does not match schema 'const'"});
    }

    if (schema.contains("enum"))
    {
        if (!schema["enum"].is_array())
        {
            errors.push_back({path, "schema 'enum' must be an array"});
        }
        else
        {
            bool matched = false;
            for (const auto &allowed : schema["enum"])
            {
                if (json_values_equal(instance, allowed))
                {
                    matched = true;
                    break;
                }
            }
            if (!matched)
                errors.push_back({path, "value is not one of allowed 'enum' values"});
        }
    }

    if (instance.is_string())
    {
        const std::size_t cp_len = utf8_codepoint_count(instance.get_ref<const std::string &>());
        if (schema.contains("minLength"))
        {
            const std::size_t min_l = detail::json_size_or(schema, "minLength", 0);
            if (cp_len < min_l)
                errors.push_back({path, "string shorter than minLength"});
        }
        if (schema.contains("maxLength"))
        {
            const std::size_t max_l =
                detail::json_size_or(schema, "maxLength", std::numeric_limits<std::size_t>::max());
            if (cp_len > max_l)
                errors.push_back({path, "string longer than maxLength"});
        }
    }

    if (instance.is_number())
    {
        auto check_bound = [&](const char *kw, bool strict_ineq, bool lower, const char *msg)
        {
            if (!schema.contains(kw) || !schema[kw].is_number())
                return;
            const auto cmp = compare_json_numbers(instance, schema[kw]);
            const bool ok = cmp.has_value() &&
                            (lower ? (strict_ineq ? *cmp > 0 : *cmp >= 0)
                                   : (strict_ineq ? *cmp < 0 : *cmp <= 0));
            if (!ok)
                errors.push_back({path, msg});
        };

        const bool excl_min = detail::json_bool_or(schema, "exclusiveMinimum", false);
        const bool excl_max = detail::json_bool_or(schema, "exclusiveMaximum", false);
        check_bound("minimum", excl_min, true, "number violates minimum constraint");
        check_bound("maximum", excl_max, false, "number violates maximum constraint");
        check_bound("exclusiveMinimum", true, true, "number violates exclusiveMinimum constraint");
        check_bound("exclusiveMaximum", true, false, "number violates exclusiveMaximum constraint");
    }

    if (instance.is_array())
    {
        if (schema.contains("minItems"))
        {
            const std::size_t min_items = detail::json_size_or(schema, "minItems", 0);
            if (instance.size() < min_items)
                errors.push_back({path, "array has fewer items than minItems"});
        }
        if (schema.contains("maxItems"))
        {
            const std::size_t max_items =
                detail::json_size_or(schema, "maxItems", std::numeric_limits<std::size_t>::max());
            if (instance.size() > max_items)
                errors.push_back({path, "array exceeds maxItems"});
        }
        if (detail::json_bool_or(schema, "uniqueItems", false))
        {
            bool dup = false;
            for (std::size_t i = 0; i < instance.size() && !dup; ++i)
            {
                for (std::size_t j = i + 1; j < instance.size(); ++j)
                {
                    if (json_values_equal(instance[i], instance[j]))
                    {
                        dup = true;
                        break;
                    }
                }
            }
            if (dup)
                errors.push_back({path, "array items must be unique"});
        }
        if (schema.contains("items"))
        {
            if (schema["items"].is_object() || schema["items"].is_boolean())
            {
                for (std::size_t i = 0; i < instance.size(); ++i)
                {
                    validate_node(instance[i],
                                  schema["items"],
                                  root_schema,
                                  path + "[" + std::to_string(i) + "]",
                                  depth - 1,
                                  active_refs,
                                  errors);
                }
            }
            else if (schema["items"].is_array())
            {
                const std::size_t tuple_n = std::min(instance.size(), schema["items"].size());
                for (std::size_t i = 0; i < tuple_n; ++i)
                {
                    validate_node(instance[i],
                                  schema["items"][i],
                                  root_schema,
                                  path + "[" + std::to_string(i) + "]",
                                  depth - 1,
                                  active_refs,
                                  errors);
                }
            }
        }
    }

    if (instance.is_object())
    {
        if (schema.contains("minProperties"))
        {
            const std::size_t min_p = detail::json_size_or(schema, "minProperties", 0);
            if (instance.size() < min_p)
                errors.push_back({path, "object has fewer properties than minProperties"});
        }
        if (schema.contains("maxProperties"))
        {
            const std::size_t max_p =
                detail::json_size_or(schema, "maxProperties", std::numeric_limits<std::size_t>::max());
            if (instance.size() > max_p)
                errors.push_back({path, "object exceeds maxProperties"});
        }

        if (schema.contains("required") && schema["required"].is_array())
        {
            for (const auto &req_key : schema["required"])
            {
                if (!req_key.is_string())
                    continue;
                const std::string &k = req_key.get_ref<const std::string &>();
                if (!instance.contains(k))
                    errors.push_back({path, "missing required property '" + k + "'"});
            }
        }

        const nlohmann::json *props =
            (schema.contains("properties") && schema["properties"].is_object())
                ? &schema["properties"]
                : nullptr;

        if (props)
        {
            for (auto it = props->begin(); it != props->end(); ++it)
            {
                const auto inst_it = instance.find(it.key());
                if (inst_it != instance.end())
                {
                    validate_node(*inst_it,
                                  it.value(),
                                  root_schema,
                                  path + "." + it.key(),
                                  depth - 1,
                                  active_refs,
                                  errors);
                }
            }
        }

        if (schema.contains("additionalProperties"))
        {
            const auto &ap = schema["additionalProperties"];
            for (auto it = instance.begin(); it != instance.end(); ++it)
            {
                if (props && props->contains(it.key()))
                    continue;
                if (ap.is_boolean())
                {
                    if (!ap.get<bool>())
                    {
                        errors.push_back(
                            {path + "." + it.key(), "unexpected additional property"});
                    }
                }
                else if (ap.is_object())
                {
                    validate_node(it.value(),
                                  ap,
                                  root_schema,
                                  path + "." + it.key(),
                                  depth - 1,
                                  active_refs,
                                  errors);
                }
            }
        }
    }

    if (schema.contains("allOf") && schema["allOf"].is_array())
    {
        for (const auto &sub : schema["allOf"])
            validate_node(instance, sub, root_schema, path, depth - 1, active_refs, errors);
    }

    if (schema.contains("anyOf") && schema["anyOf"].is_array())
    {
        bool matched = false;
        for (const auto &sub : schema["anyOf"])
        {
            std::vector<ValidationError> sub_errors;
            validate_node(instance, sub, root_schema, path, depth - 1, active_refs, sub_errors);
            if (sub_errors.empty())
            {
                matched = true;
                break;
            }
        }
        if (!matched)
            errors.push_back({path, "value did not match any branch in 'anyOf'"});
    }

    if (schema.contains("oneOf") && schema["oneOf"].is_array())
    {
        int match_count = 0;
        for (const auto &sub : schema["oneOf"])
        {
            std::vector<ValidationError> sub_errors;
            validate_node(instance, sub, root_schema, path, depth - 1, active_refs, sub_errors);
            if (sub_errors.empty())
                ++match_count;
        }
        if (match_count != 1)
        {
            errors.push_back(
                {path,
                 "value matched " + std::to_string(match_count) + " branches in 'oneOf' (expected 1)"});
        }
    }
}

} // namespace detail_structured

/// Deterministically validate `instance` against a JSON Schema document.
inline ValidationResult validate_json_schema(const nlohmann::json &instance,
                                             const nlohmann::json &schema,
                                             int max_depth = 64)
{
    ValidationResult res;
    std::set<std::string> active_refs;
    detail_structured::validate_node(
        instance, schema, schema, "$", max_depth, active_refs, res.errors);
    res.valid = res.errors.empty();
    return res;
}

inline ValidationResult validate_structured_output(const nlohmann::json &instance,
                                                 const nlohmann::json &schema,
                                                 bool strict_schema = true,
                                                 int max_depth = 64)
{
    if (!strict_schema)
        return validate_json_schema(instance, schema, max_depth);
    return validate_json_schema(
        instance, detail_structured::normalize_schema_impl(schema, false, max_depth), max_depth);
}

/// Compile-time trait mapping between C++17 types and JSON Schema + conversion.
template <typename T, typename Enable = void>
struct SchemaTraits;

template <typename T>
struct is_optional : std::false_type
{
};

template <typename U>
struct is_optional<std::optional<U>> : std::true_type
{
};

namespace detail_structured
{

struct SchemaGenContext
{
    std::set<const void *> active_descriptors;
    std::set<const void *> referenced_descriptors;
    std::map<const void *, std::string> def_names;
    std::set<std::string> used_names;
    nlohmann::json defs = nlohmann::json::object();

    std::string name_for(const void *id, const std::string &base)
    {
        const auto it = def_names.find(id);
        if (it != def_names.end())
            return it->second;
        std::string candidate = base.empty() ? std::string("structured_output") : base;
        if (used_names.find(candidate) != used_names.end())
        {
            int suffix = 2;
            while (used_names.find(candidate + "_" + std::to_string(suffix)) != used_names.end())
                ++suffix;
            candidate += "_" + std::to_string(suffix);
        }
        used_names.insert(candidate);
        def_names.emplace(id, candidate);
        return candidate;
    }
};

template <typename T, typename = void>
struct HasBuildSchema : std::false_type
{
};

template <typename T>
struct HasBuildSchema<
    T,
    typename std::enable_if<std::is_same<
        decltype(SchemaTraits<T>::build_schema(std::declval<SchemaGenContext &>())),
        nlohmann::json>::value>::type> : std::true_type
{
};

template <typename T>
inline nlohmann::json build_schema_for(SchemaGenContext &ctx)
{
    if constexpr (HasBuildSchema<T>::value)
        return SchemaTraits<T>::build_schema(ctx);
    else
        return SchemaTraits<T>::schema();
}

template <typename T, typename = void>
struct HasFromJsonWithDepth : std::false_type
{
};

template <typename T>
struct HasFromJsonWithDepth<
    T,
    typename std::enable_if<std::is_same<
        decltype(SchemaTraits<T>::from_json(
            std::declval<const nlohmann::json &>(),
            std::declval<T &>(),
            std::declval<std::string &>(),
            0)),
        bool>::value>::type> : std::true_type
{
};

template <typename T>
inline bool from_json_with_depth(const nlohmann::json &j,
                                 T &out,
                                 std::string &err,
                                 int max_depth)
{
    if (max_depth <= 0)
    {
        err = "maximum deserialization depth exceeded";
        return false;
    }
    if constexpr (HasFromJsonWithDepth<T>::value)
        return SchemaTraits<T>::from_json(j, out, err, max_depth);
    else
        return SchemaTraits<T>::from_json(j, out, err);
}

} // namespace detail_structured

template <>
struct SchemaTraits<bool>
{
    static std::string schema_name() { return "boolean"; }
    static nlohmann::json schema() { return {{"type", "boolean"}}; }

    static bool from_json(const nlohmann::json &j, bool &out, std::string &err)
    {
        if (!j.is_boolean())
        {
            err = std::string("expected boolean, got ") + j.type_name();
            return false;
        }
        out = j.get<bool>();
        return true;
    }

    static nlohmann::json to_json(bool value) { return nlohmann::json(value); }
};

template <typename IntT>
struct SchemaTraits<
    IntT,
    typename std::enable_if<std::is_integral<IntT>::value &&
                            !std::is_same<typename std::remove_cv<IntT>::type, bool>::value>::type>
{
    static std::string schema_name() { return "integer"; }
    static nlohmann::json schema() { return {{"type", "integer"}}; }

    static bool from_json(const nlohmann::json &j, IntT &out, std::string &err)
    {
        if (j.is_boolean())
        {
            err = "expected integer, got boolean";
            return false;
        }
        if (j.is_number_integer())
        {
            if (j.is_number_unsigned())
            {
                const auto v = j.get<std::uint64_t>();
                if (v > static_cast<std::uint64_t>(std::numeric_limits<IntT>::max()))
                {
                    err = "integer value out of range";
                    return false;
                }
                out = static_cast<IntT>(v);
                return true;
            }
            const auto v = j.get<std::int64_t>();
            if constexpr (std::is_unsigned<IntT>::value)
            {
                if (v < 0 ||
                    static_cast<std::uint64_t>(v) >
                        static_cast<std::uint64_t>(std::numeric_limits<IntT>::max()))
                {
                    err = "integer value negative or out of range";
                    return false;
                }
                out = static_cast<IntT>(v);
                return true;
            }
            else
            {
                if (v < static_cast<std::int64_t>(std::numeric_limits<IntT>::min()) ||
                    v > static_cast<std::int64_t>(std::numeric_limits<IntT>::max()))
                {
                    err = "integer value out of range";
                    return false;
                }
                out = static_cast<IntT>(v);
                return true;
            }
        }
        if (j.is_number_float())
        {
            const double d = j.get<double>();
            if (!std::isfinite(d) || std::trunc(d) != d)
            {
                err = "expected whole integer, got non-integral float";
                return false;
            }
            if constexpr (std::is_unsigned<IntT>::value)
            {
                if (d < 0.0)
                {
                    err = "integer float out of range";
                    return false;
                }
                if constexpr (std::numeric_limits<IntT>::digits <= 53)
                {
                    if (d > static_cast<double>(std::numeric_limits<IntT>::max()))
                    {
                        err = "integer float out of range";
                        return false;
                    }
                }
                else
                {
                    if (d >= std::ldexp(1.0, std::numeric_limits<IntT>::digits))
                    {
                        err = "integer float out of range";
                        return false;
                    }
                }
            }
            else
            {
                if constexpr (std::numeric_limits<IntT>::digits <= 53)
                {
                    if (d < static_cast<double>(std::numeric_limits<IntT>::min()) ||
                        d > static_cast<double>(std::numeric_limits<IntT>::max()))
                    {
                        err = "integer float out of range";
                        return false;
                    }
                }
                else
                {
                    const double limit = std::ldexp(1.0, std::numeric_limits<IntT>::digits);
                    if (d < -limit || d >= limit)
                    {
                        err = "integer float out of range";
                        return false;
                    }
                }
            }
            out = static_cast<IntT>(d);
            return true;
        }
        err = std::string("expected integer, got ") + j.type_name();
        return false;
    }

    static nlohmann::json to_json(IntT value) { return nlohmann::json(value); }
};

template <typename FloatT>
struct SchemaTraits<
    FloatT,
    typename std::enable_if<std::is_floating_point<FloatT>::value>::type>
{
    static std::string schema_name() { return "number"; }
    static nlohmann::json schema() { return {{"type", "number"}}; }

    static bool from_json(const nlohmann::json &j, FloatT &out, std::string &err)
    {
        if (!j.is_number() || j.is_boolean())
        {
            err = std::string("expected number, got ") + j.type_name();
            return false;
        }
        const double d = j.get<double>();
        if (!std::isfinite(d))
        {
            err = "expected finite number";
            return false;
        }
        if constexpr (std::numeric_limits<FloatT>::max_exponent <
                      std::numeric_limits<double>::max_exponent)
        {
            if (d < static_cast<double>(std::numeric_limits<FloatT>::lowest()) ||
                d > static_cast<double>(std::numeric_limits<FloatT>::max()))
            {
                err = "number out of range";
                return false;
            }
        }
        const FloatT narrowed = static_cast<FloatT>(d);
        if (!std::isfinite(narrowed))
        {
            err = "expected finite number";
            return false;
        }
        out = narrowed;
        return true;
    }

    static nlohmann::json to_json(FloatT value) { return nlohmann::json(value); }
};

template <>
struct SchemaTraits<std::string>
{
    static std::string schema_name() { return "string"; }
    static nlohmann::json schema() { return {{"type", "string"}}; }

    static bool from_json(const nlohmann::json &j, std::string &out, std::string &err)
    {
        if (!j.is_string())
        {
            err = std::string("expected string, got ") + j.type_name();
            return false;
        }
        out = j.get<std::string>();
        return true;
    }

    static nlohmann::json to_json(const std::string &value) { return nlohmann::json(value); }
};

template <>
struct SchemaTraits<nlohmann::json>
{
    static std::string schema_name() { return "json_value"; }
    static nlohmann::json schema() { return nlohmann::json::object(); }

    static bool from_json(const nlohmann::json &j, nlohmann::json &out, std::string &)
    {
        out = j;
        return true;
    }

    static nlohmann::json to_json(const nlohmann::json &value) { return value; }
};

template <typename T>
struct SchemaTraits<std::vector<T>>
{
    static std::string schema_name() { return "array"; }

    static nlohmann::json build_schema(detail_structured::SchemaGenContext &ctx)
    {
        return {{"type", "array"}, {"items", detail_structured::build_schema_for<T>(ctx)}};
    }

    static nlohmann::json schema()
    {
        detail_structured::SchemaGenContext ctx;
        nlohmann::json root = build_schema(ctx);
        if (!ctx.defs.empty() && root.is_object())
            root["$defs"] = std::move(ctx.defs);
        return root;
    }

    static bool from_json(const nlohmann::json &j,
                          std::vector<T> &out,
                          std::string &err,
                          int max_depth = 64)
    {
        if (max_depth <= 0)
        {
            err = "maximum deserialization depth exceeded";
            return false;
        }
        if (!j.is_array())
        {
            err = std::string("expected array, got ") + j.type_name();
            return false;
        }
        std::vector<T> parsed;
        parsed.reserve(j.size());
        for (std::size_t i = 0; i < j.size(); ++i)
        {
            T item{};
            std::string sub_err;
            if (!detail_structured::from_json_with_depth<T>(j[i], item, sub_err, max_depth - 1))
            {
                err = "item[" + std::to_string(i) + "]: " + sub_err;
                return false;
            }
            parsed.push_back(std::move(item));
        }
        out = std::move(parsed);
        return true;
    }

    static nlohmann::json to_json(const std::vector<T> &value)
    {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto &item : value)
            arr.push_back(SchemaTraits<T>::to_json(item));
        return arr;
    }
};

template <typename T>
struct SchemaTraits<std::map<std::string, T>>
{
    static std::string schema_name() { return "map"; }

    static nlohmann::json build_schema(detail_structured::SchemaGenContext &ctx)
    {
        return {{"type", "object"},
                {"additionalProperties", detail_structured::build_schema_for<T>(ctx)}};
    }

    static nlohmann::json schema()
    {
        detail_structured::SchemaGenContext ctx;
        nlohmann::json root = build_schema(ctx);
        if (!ctx.defs.empty() && root.is_object())
            root["$defs"] = std::move(ctx.defs);
        return root;
    }

    static bool from_json(const nlohmann::json &j,
                          std::map<std::string, T> &out,
                          std::string &err,
                          int max_depth = 64)
    {
        if (max_depth <= 0)
        {
            err = "maximum deserialization depth exceeded";
            return false;
        }
        if (!j.is_object())
        {
            err = std::string("expected object, got ") + j.type_name();
            return false;
        }
        std::map<std::string, T> parsed;
        for (auto it = j.begin(); it != j.end(); ++it)
        {
            T item{};
            std::string sub_err;
            if (!detail_structured::from_json_with_depth<T>(
                    it.value(), item, sub_err, max_depth - 1))
            {
                err = "key '" + it.key() + "': " + sub_err;
                return false;
            }
            parsed.emplace(it.key(), std::move(item));
        }
        out = std::move(parsed);
        return true;
    }

    static nlohmann::json to_json(const std::map<std::string, T> &value)
    {
        nlohmann::json obj = nlohmann::json::object();
        for (const auto &kv : value)
            obj[kv.first] = SchemaTraits<T>::to_json(kv.second);
        return obj;
    }
};

template <typename T>
struct SchemaTraits<std::optional<T>>
{
    static std::string schema_name() { return SchemaTraits<T>::schema_name(); }

    static nlohmann::json build_schema(detail_structured::SchemaGenContext &ctx)
    {
        nlohmann::json inner = detail_structured::build_schema_for<T>(ctx);
        if (detail_structured::schema_allows_null(inner))
            return inner;
        return {{"anyOf", nlohmann::json::array({std::move(inner), nlohmann::json{{"type", "null"}}})}};
    }

    static nlohmann::json schema()
    {
        detail_structured::SchemaGenContext ctx;
        nlohmann::json root = build_schema(ctx);
        if (!ctx.defs.empty() && root.is_object())
            root["$defs"] = std::move(ctx.defs);
        return root;
    }

    static bool from_json(const nlohmann::json &j,
                          std::optional<T> &out,
                          std::string &err,
                          int max_depth = 64)
    {
        if (max_depth <= 0)
        {
            err = "maximum deserialization depth exceeded";
            return false;
        }
        if (j.is_null())
        {
            out.reset();
            return true;
        }
        T inner{};
        if (!detail_structured::from_json_with_depth<T>(j, inner, err, max_depth - 1))
            return false;
        out = std::move(inner);
        return true;
    }

    static nlohmann::json to_json(const std::optional<T> &value)
    {
        return value.has_value() ? SchemaTraits<T>::to_json(*value) : nlohmann::json(nullptr);
    }
};

/// Descriptor binding one struct data member to its JSON Schema property and metadata.
template <typename Struct, typename Member>
struct FieldDescriptor
{
    using member_type = Member;

    const char *name = "";
    Member Struct::*ptr = nullptr;
    std::string description;
    std::vector<std::string> enum_values;
};

template <typename Struct, typename Member>
inline FieldDescriptor<Struct, Member> make_field(const char *name,
                                                  Member Struct::*ptr,
                                                  std::string description = {})
{
    return FieldDescriptor<Struct, Member>{name, ptr, std::move(description), {}};
}

template <typename Struct, typename Member>
inline FieldDescriptor<Struct, Member> make_enum_field(const char *name,
                                                       Member Struct::*ptr,
                                                       std::string description,
                                                       std::vector<std::string> enum_values)
{
    using PlainMember = typename std::remove_cv<Member>::type;
    static_assert(
        std::is_same<PlainMember, std::string>::value ||
            std::is_same<PlainMember, std::optional<std::string>>::value,
        "AGENT_SDK_FIELD_ENUM / make_enum_field requires a std::string or std::optional<std::string> member");
    return FieldDescriptor<Struct, Member>{
        name, ptr, std::move(description), std::move(enum_values)};
}

namespace detail_structured
{

template <typename T>
inline nlohmann::json apply_enum_to_schema(nlohmann::json s,
                                           const std::vector<std::string> &enum_values)
{
    if (enum_values.empty())
        return s;
    nlohmann::json enum_arr = nlohmann::json::array();
    for (const auto &v : enum_values)
        enum_arr.push_back(v);

    if (is_optional<T>::value && s.contains("anyOf") && s["anyOf"].is_array() &&
        !s["anyOf"].empty() && s["anyOf"][0].is_object())
    {
        s["anyOf"][0]["enum"] = std::move(enum_arr);
        return s;
    }
    if (s.is_object())
        s["enum"] = std::move(enum_arr);
    return s;
}

template <typename Struct, typename Field>
inline void add_field_schema(nlohmann::json &props,
                             nlohmann::json &req,
                             SchemaGenContext &ctx,
                             const Field &field)
{
    using Member = typename Field::member_type;
    nlohmann::json f_schema = build_schema_for<Member>(ctx);
    if (!field.description.empty() && f_schema.is_object())
        f_schema["description"] = field.description;
    f_schema = apply_enum_to_schema<Member>(std::move(f_schema), field.enum_values);

    props[field.name] = std::move(f_schema);
    if constexpr (!is_optional<Member>::value)
        req.push_back(field.name);
}

template <typename Struct, typename Field>
inline bool parse_field_value(const nlohmann::json &obj,
                              Struct &out,
                              const Field &field,
                              std::string &err,
                              int max_depth)
{
    using Member = typename Field::member_type;
    const auto it = obj.find(field.name);
    if (it == obj.end())
    {
        if constexpr (is_optional<Member>::value)
        {
            (out.*(field.ptr)).reset();
            return true;
        }
        else
        {
            err = std::string("missing required field '") + field.name + "'";
            return false;
        }
    }

    if (!field.enum_values.empty() && !it->is_null())
    {
        if (!it->is_string())
        {
            err = std::string("field '") + field.name + "' must be an enum string";
            return false;
        }
        const nlohmann::json &enum_entry = *it;
        const std::string &val = enum_entry.get_ref<const std::string &>();
        if (std::find(field.enum_values.begin(), field.enum_values.end(), val) ==
            field.enum_values.end())
        {
            err = std::string("field '") + field.name + "' has unexpected enum value '" + val + "'";
            return false;
        }
    }

    std::string field_err;
    if (!from_json_with_depth<Member>(*it, out.*(field.ptr), field_err, max_depth - 1))
    {
        err = std::string("field '") + field.name + "': " + field_err;
        return false;
    }
    return true;
}

template <typename Struct, typename Field>
inline void write_field_json(nlohmann::json &obj, const Struct &value, const Field &field)
{
    using Member = typename Field::member_type;
    obj[field.name] = SchemaTraits<Member>::to_json(value.*(field.ptr));
}

template <typename T, typename = void>
struct HasSchemaName : std::false_type
{
};

template <typename T>
struct HasSchemaName<
    T,
    typename std::enable_if<std::is_convertible<decltype(SchemaTraits<T>::schema_name()),
                                                std::string>::value>::type> : std::true_type
{
};

template <typename T>
inline std::string resolve_schema_name()
{
    if constexpr (HasSchemaName<T>::value)
        return sanitize_schema_name(SchemaTraits<T>::schema_name());
    else
        return "structured_output";
}

} // namespace detail_structured

/// C++17 compile-time descriptor driving `SchemaTraits<Struct>` without RTTI.
template <typename Struct, typename... Fields>
class StructDescriptor
{
public:
    StructDescriptor(std::string raw_name, Fields... fields)
        : schema_name_(sanitize_schema_name(raw_name)), fields_(std::move(fields)...)
    {
    }

    const std::string &schema_name() const { return schema_name_; }

    nlohmann::json build_schema(detail_structured::SchemaGenContext &ctx) const
    {
        const void *self_id = static_cast<const void *>(this);
        const std::string def_name = ctx.name_for(self_id, schema_name_);
        if (ctx.active_descriptors.find(self_id) != ctx.active_descriptors.end())
        {
            ctx.referenced_descriptors.insert(self_id);
            return {{"$ref", "#/$defs/" + def_name}};
        }

        struct ActiveGuard
        {
            std::set<const void *> &set;
            const void *id;
            explicit ActiveGuard(std::set<const void *> &s, const void *k) : set(s), id(k)
            {
                set.insert(id);
            }
            ~ActiveGuard() { set.erase(id); }
        } active_guard{ctx.active_descriptors, self_id};

        nlohmann::json props = nlohmann::json::object();
        nlohmann::json req = nlohmann::json::array();
        if constexpr (sizeof...(Fields) > 0)
        {
            std::apply(
                [&](const auto &...f)
                {
                    (detail_structured::add_field_schema<Struct>(props, req, ctx, f), ...);
                },
                fields_);
        }

        nlohmann::json obj = {
            {"type", "object"},
            {"properties", std::move(props)},
            {"required", std::move(req)},
            {"additionalProperties", false}};

        if (ctx.referenced_descriptors.find(self_id) != ctx.referenced_descriptors.end())
            ctx.defs[def_name] = obj;

        return obj;
    }

    nlohmann::json schema() const
    {
        detail_structured::SchemaGenContext ctx;
        nlohmann::json root = build_schema(ctx);
        if (!ctx.defs.empty() && root.is_object())
            root["$defs"] = std::move(ctx.defs);
        return root;
    }

    bool from_json(const nlohmann::json &j,
                   Struct &out,
                   std::string &err,
                   int max_depth = 64) const
    {
        if (max_depth <= 0)
        {
            err = "maximum deserialization depth exceeded";
            return false;
        }
        if (!j.is_object())
        {
            err = std::string("expected JSON object for '") + schema_name_ + "', got " +
                  j.type_name();
            return false;
        }
        for (auto it = j.begin(); it != j.end(); ++it)
        {
            bool known = false;
            if constexpr (sizeof...(Fields) > 0)
            {
                known = std::apply(
                    [&](const auto &...f)
                    {
                        return ((it.key() == f.name) || ...);
                    },
                    fields_);
            }
            if (!known)
            {
                err = std::string("unexpected field '") + it.key() + "' in '" + schema_name_ + "'";
                return false;
            }
        }

        Struct tmp{};
        bool ok = true;
        if constexpr (sizeof...(Fields) > 0)
        {
            ok = std::apply(
                [&](const auto &...f)
                {
                    return (detail_structured::parse_field_value<Struct>(
                                j, tmp, f, err, max_depth) &&
                            ...);
                },
                fields_);
        }
        if (ok)
            out = std::move(tmp);
        return ok;
    }

    nlohmann::json to_json(const Struct &value) const
    {
        nlohmann::json obj = nlohmann::json::object();
        if constexpr (sizeof...(Fields) > 0)
        {
            std::apply(
                [&](const auto &...f)
                {
                    (detail_structured::write_field_json<Struct>(obj, value, f), ...);
                },
                fields_);
        }
        else
        {
            (void)value;
        }
        return obj;
    }

private:
    std::string schema_name_;
    std::tuple<Fields...> fields_;
};

template <typename Struct, typename... Fields>
inline StructDescriptor<Struct, Fields...> make_struct_descriptor(std::string raw_name,
                                                                  Fields... fields)
{
    return StructDescriptor<Struct, Fields...>(std::move(raw_name), std::move(fields)...);
}

/// Build a `ResponseFormat` directly from any type specializing `SchemaTraits<T>`.
template <typename T>
inline ResponseFormat response_format_for(bool strict = true,
                                          std::string name_override = {},
                                          std::string description = {})
{
    nlohmann::json schema = SchemaTraits<T>::schema();
    if (schema.is_object() && schema.empty())
        return ResponseFormat::json_object();

    const std::string name = name_override.empty()
                                 ? detail_structured::resolve_schema_name<T>()
                                 : std::move(name_override);
    ResponseFormat rf = ResponseFormat::json_schema(
        name, std::move(schema), strict, std::move(description));
    rf.validate();
    return rf;
}

} // namespace structured
} // namespace agent_sdk

/// Declare a required/optional struct member inside `AGENT_SDK_STRUCT`.
#define AGENT_SDK_FIELD(member) \
    ::agent_sdk::structured::make_field(#member, &Self::member)

/// Declare a struct member with a schema description inside `AGENT_SDK_STRUCT`.
#define AGENT_SDK_FIELD_DESC(member, desc) \
    ::agent_sdk::structured::make_field(#member, &Self::member, (desc))

/// Declare a string (or optional string) member restricted to listed enum values.
#define AGENT_SDK_FIELD_ENUM(member, desc, ...) \
    ::agent_sdk::structured::make_enum_field(#member, &Self::member, (desc), {__VA_ARGS__})

/// Specialize `agent_sdk::structured::SchemaTraits<Type>` at global scope using ISO C++17.
#define AGENT_SDK_STRUCT(Type, ...)                                                        \
    namespace agent_sdk                                                                    \
    {                                                                                      \
    namespace structured                                                                   \
    {                                                                                      \
    template <>                                                                            \
    struct SchemaTraits<Type>                                                              \
    {                                                                                      \
        using Self = Type;                                                                 \
        static const auto &descriptor()                                                    \
        {                                                                                  \
            static const auto desc = make_struct_descriptor<Type>(#Type, __VA_ARGS__);     \
            return desc;                                                                   \
        }                                                                                  \
        static std::string schema_name() { return descriptor().schema_name(); }            \
        static nlohmann::json build_schema(                                                \
            ::agent_sdk::structured::detail_structured::SchemaGenContext &ctx)             \
        {                                                                                  \
            return descriptor().build_schema(ctx);                                         \
        }                                                                                  \
        static nlohmann::json schema() { return descriptor().schema(); }                   \
        static bool from_json(const nlohmann::json &j,                                     \
                              Type &out,                                                   \
                              std::string &err,                                            \
                              int max_depth = 64)                                          \
        {                                                                                  \
            return descriptor().from_json(j, out, err, max_depth);                         \
        }                                                                                  \
        static nlohmann::json to_json(const Type &value)                                   \
        {                                                                                  \
            return descriptor().to_json(value);                                            \
        }                                                                                  \
    };                                                                                     \
    }                                                                                      \
    }

/// Specialize `agent_sdk::structured::SchemaTraits<Type>` for a zero-field struct in ISO C++17.
#define AGENT_SDK_EMPTY_STRUCT(Type)                                                       \
    namespace agent_sdk                                                                    \
    {                                                                                      \
    namespace structured                                                                   \
    {                                                                                      \
    template <>                                                                            \
    struct SchemaTraits<Type>                                                              \
    {                                                                                      \
        using Self = Type;                                                                 \
        static const auto &descriptor()                                                    \
        {                                                                                  \
            static const auto desc = make_struct_descriptor<Type>(#Type);                  \
            return desc;                                                                   \
        }                                                                                  \
        static std::string schema_name() { return descriptor().schema_name(); }            \
        static nlohmann::json build_schema(                                                \
            ::agent_sdk::structured::detail_structured::SchemaGenContext &ctx)             \
        {                                                                                  \
            return descriptor().build_schema(ctx);                                         \
        }                                                                                  \
        static nlohmann::json schema() { return descriptor().schema(); }                   \
        static bool from_json(const nlohmann::json &j,                                     \
                              Type &out,                                                   \
                              std::string &err,                                            \
                              int max_depth = 64)                                          \
        {                                                                                  \
            return descriptor().from_json(j, out, err, max_depth);                         \
        }                                                                                  \
        static nlohmann::json to_json(const Type &value)                                   \
        {                                                                                  \
            return descriptor().to_json(value);                                            \
        }                                                                                  \
    };                                                                                     \
    }                                                                                      \
    }

#endif // AGENT_SDK_HAS_STRUCTURED_OUTPUT
