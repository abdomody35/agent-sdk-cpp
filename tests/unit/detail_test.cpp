#include "doctest.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/detail/crypto.hpp"
#include "agent_sdk/detail/event_stream.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/line_buffer.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/sse.hpp"
#include "agent_sdk/detail/think_tag.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/history.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/providers/anthropic.hpp"
#include "agent_sdk/providers/azure_openai.hpp"
#include "agent_sdk/providers/bedrock.hpp"
#include "agent_sdk/providers/cohere.hpp"
#include "agent_sdk/providers/gemini.hpp"
#include "agent_sdk/providers/ollama.hpp"
#include "agent_sdk/providers/openai_compatible.hpp"
#include "agent_sdk/providers/openai_responses.hpp"
#include "agent_sdk/providers/vertex_ai.hpp"

using namespace agent_sdk;
using namespace agent_sdk::detail;

TEST_SUITE("url")
{
    TEST_CASE("parses http and https URLs")
    {
        ParsedUrl url;
        REQUIRE(parse_url("https://api.example.com/v1/chat?x=1", url));
        CHECK(url.scheme == "https");
        CHECK(url.secure);
        CHECK(url.host == "api.example.com");
        CHECK(url.port == "443");
        CHECK(url.port_number == 443);
        CHECK(url.path == "/v1/chat?x=1");
    }

    TEST_CASE("parses explicit ports, IPv6, and fragments")
    {
        ParsedUrl url;
        REQUIRE(parse_url("http://127.0.0.1:8888/v1/models#frag", url));
        CHECK(url.host == "127.0.0.1");
        CHECK(url.port_number == 8888);
        CHECK(url.path == "/v1/models");

        REQUIRE(parse_url("http://[::1]:1234/x", url));
        CHECK(url.host == "::1");
        CHECK(url.port_number == 1234);
        CHECK(url.path == "/x");
    }

    TEST_CASE("defaults the path and strips userinfo")
    {
        ParsedUrl url;
        REQUIRE(parse_url("http://user:pass@host", url));
        CHECK(url.host == "host");
        CHECK(url.path == "/");
    }

    TEST_CASE("rejects malformed URLs")
    {
        ParsedUrl url;
        std::string error;
        CHECK_FALSE(parse_url("example.com/v1", url, &error));
        CHECK(error.find("scheme") != std::string::npos);

        CHECK_FALSE(parse_url("ftp://example.com", url, &error));
        CHECK_FALSE(parse_url("http:///path", url, &error));
        CHECK_FALSE(parse_url("http://host:0", url, &error));
        CHECK_FALSE(parse_url("http://host:99999", url, &error));
        CHECK_FALSE(parse_url("http://host:abc", url, &error));
        CHECK_FALSE(parse_url("http://[::1", url, &error));
        CHECK_FALSE(parse_url("http://host:1:2", url, &error));
        CHECK_FALSE(parse_url("http://host:+80", url, &error));
        CHECK_FALSE(parse_url("http://host: 80", url, &error));
        CHECK_FALSE(parse_url("http://host:-1", url, &error));
    }

    TEST_CASE("joins URLs without duplicate slashes")
    {
        CHECK(join_url("http://h", "v1") == "http://h/v1");
        CHECK(join_url("http://h/", "v1") == "http://h/v1");
        CHECK(join_url("http://h", "/v1") == "http://h/v1");
        CHECK(join_url("http://h/", "/v1") == "http://h/v1");
        CHECK(join_url("", "v1") == "v1");
        CHECK(join_url("http://h", "") == "http://h");
    }

    TEST_CASE("percent-encodes unsafe characters")
    {
        CHECK(url_encode("a b/c?d") == "a%20b%2Fc%3Fd");
        CHECK(url_encode("safe-_.~AZaz09") == "safe-_.~AZaz09");
        CHECK(url_encode_path_segment("claude-sonnet-4-5@20250929") ==
              "claude-sonnet-4-5@20250929");
        CHECK(url_encode_path_segment("a/b c") == "a%2Fb%20c");
    }

    TEST_CASE("provider endpoints preserve query strings and strip fragments")
    {
        CHECK(openai_endpoint("https://example.openai.azure.com/openai/deployments/gpt4?api-version=2024-10-21#frag") ==
              "https://example.openai.azure.com/openai/deployments/gpt4/chat/completions?api-version=2024-10-21");
        CHECK(openai_endpoint("https://example.openai.azure.com/openai/deployments/gpt4/chat/completions?api-version=2024-10-21") ==
              "https://example.openai.azure.com/openai/deployments/gpt4/chat/completions?api-version=2024-10-21");
        CHECK(anthropic_endpoint("https://proxy.example/v1?api-version=1#x") ==
              "https://proxy.example/v1/messages?api-version=1");
        CHECK(ollama_endpoint("https://ollama.example/?proxy=1") ==
              "https://ollama.example/api/chat?proxy=1");
        CHECK(openai_responses_endpoint("https://api.openai.com/v1?x=1#frag") ==
              "https://api.openai.com/v1/responses?x=1");
        CHECK(gemini_endpoint("https://generativelanguage.googleapis.com/v1beta#frag", "models/gemini-2.5-flash") ==
              "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:streamGenerateContent?alt=sse");
        CHECK(gemini_endpoint("https://generativelanguage.googleapis.com/v1beta?default=1", "gemini-2.5-flash") ==
              "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:streamGenerateContent?default=1&alt=sse");
        CHECK(azure_openai_endpoint("https://res.openai.azure.com", "gpt-4o", "") ==
              "https://res.openai.azure.com/openai/deployments/gpt-4o/chat/completions?api-version=2024-10-21");
        CHECK(azure_openai_endpoint("https://res.openai.azure.com/openai/deployments/gpt-4o/chat/completions", "gpt-4o", "") ==
              "https://res.openai.azure.com/openai/deployments/gpt-4o/chat/completions?api-version=2024-10-21");
        CHECK(azure_openai_endpoint("https://res.openai.azure.com?x_api-version=1", "gpt-4o", "") ==
              "https://res.openai.azure.com/openai/deployments/gpt-4o/chat/completions?x_api-version=1&api-version=2024-10-21");
        CHECK(bedrock_endpoint("", "anthropic.claude-3:0", "eu-west-1") ==
              "https://bedrock-runtime.eu-west-1.amazonaws.com/model/anthropic.claude-3%3A0/converse-stream");
        CHECK(bedrock_endpoint("https://bedrock-runtime.eu-west-1.amazonaws.com/model/anthropic.claude-3:0/converse-stream", "anthropic.claude-3:0", "") ==
              "https://bedrock-runtime.eu-west-1.amazonaws.com/model/anthropic.claude-3%3A0/converse-stream");
        CHECK(infer_aws_region_from_url("https://bedrock-runtime.ap-southeast-1.amazonaws.com") ==
              "ap-southeast-1");
        CHECK(has_query_param("?default=1&alt=sse", "alt"));
        CHECK_FALSE(has_query_param("?default=1", "alt"));
        CHECK_FALSE(has_query_param("?x_api-version=1", "api-version"));
        CHECK(cohere_endpoint("https://api.cohere.com/v2?q=1#f") ==
              "https://api.cohere.com/v2/chat?q=1");
        CHECK(vertex_ai_endpoint("", "gemini-2.5-pro", "p1", "europe-west1") ==
              "https://europe-west1-aiplatform.googleapis.com/v1/projects/p1/locations/europe-west1/publishers/google/models/gemini-2.5-pro:streamGenerateContent?alt=sse");
        CHECK(vertex_ai_endpoint("", "models/claude-sonnet-4-5", "p1", "us-east5") ==
              "https://us-east5-aiplatform.googleapis.com/v1/projects/p1/locations/us-east5/publishers/anthropic/models/claude-sonnet-4-5:streamRawPredict");
    }
}

TEST_SUITE("line buffer")
{
    TEST_CASE("splits across arbitrary chunk boundaries")
    {
        LineBuffer buffer;
        std::vector<std::string> lines;
        auto collect = [&](const std::string &line) { lines.push_back(line); };

        buffer.feed("one\ntw", 6, collect);
        CHECK(lines.size() == 1);
        CHECK(lines[0] == "one");

        buffer.feed("o\r\nthree", 8, collect);
        REQUIRE(lines.size() == 2);
        CHECK(lines[1] == "two");

        buffer.flush(collect);
        REQUIRE(lines.size() == 3);
        CHECK(lines[2] == "three");
    }

    TEST_CASE("two objects keep independent state")
    {
        LineBuffer first;
        LineBuffer second;
        std::vector<std::string> first_lines;
        std::vector<std::string> second_lines;

        first.feed("alpha", 5, [&](const std::string &line) { first_lines.push_back(line); });
        second.feed("beta\n", 5, [&](const std::string &line) { second_lines.push_back(line); });
        first.feed("\n", 1, [&](const std::string &line) { first_lines.push_back(line); });

        REQUIRE(first_lines.size() == 1);
        CHECK(first_lines[0] == "alpha");
        REQUIRE(second_lines.size() == 1);
        CHECK(second_lines[0] == "beta");
    }
}

TEST_SUITE("sse parser")
{
    TEST_CASE("accepts data lines, bare JSON, and ignores comments")
    {
        std::vector<std::string> payloads;
        SseParser collecting([&](const std::string &payload) { payloads.push_back(payload); });

        collecting.feed(": ping\n", 7);
        collecting.feed("data: {\"a\":1}\n\n", 14);
        collecting.feed("{\"b\":2}\n", 8);
        collecting.flush();

        REQUIRE(payloads.size() == 2);
        CHECK(payloads[0] == "{\"a\":1}");
        CHECK(payloads[1] == "{\"b\":2}");
    }
}

TEST_SUITE("think tag splitter")
{
    TEST_CASE("splits thinking from visible text across chunk boundaries")
    {
        ThinkTagSplitter splitter;
        std::string visible;
        std::string thinking;
        auto emit = [&](const std::string &text, bool is_thinking)
        {
            (is_thinking ? thinking : visible) += text;
        };

        splitter.feed("hello \x3Cthi", emit);
        splitter.feed("nk>reason", emit);
        splitter.feed("ing\x3C/thi", emit);
        splitter.feed("nk> world", emit);
        splitter.flush(emit);

        CHECK(visible == "hello  world");
        CHECK(thinking == "reasoning");
    }

    TEST_CASE("unterminated thinking block is flushed as thinking")
    {
        ThinkTagSplitter splitter;
        std::string thinking;
        splitter.feed("a \x3Cthink>never closed", [&](const std::string &text, bool is_thinking)
                      {
                          if (is_thinking)
                              thinking += text;
                      });
        splitter.flush([&](const std::string &text, bool is_thinking)
                       {
                           if (is_thinking)
                               thinking += text;
                       });
        CHECK(thinking == "never closed");
    }
}

TEST_SUITE("json utils")
{
    TEST_CASE("strictly rejects malformed and non-object tool arguments")
    {
        nlohmann::json parsed;
        std::string error;

        CHECK(parse_json_object("", parsed, error));
        CHECK(parsed.is_object());

        CHECK(parse_json_object("  {\"a\":1}  ", parsed, error));
        CHECK(parsed["a"] == 1);

        CHECK_FALSE(parse_json_object("{not json", parsed, error));
        CHECK_FALSE(error.empty());

        CHECK_FALSE(parse_json_object("[1,2]", parsed, error));
        CHECK(error.find("object") != std::string::npos);
    }

    TEST_CASE("canonical dumps are key-order independent")
    {
        nlohmann::json a = {{"b", 2}, {"a", {{"y", 2}, {"x", 1}}}};
        nlohmann::json b = {{"a", {{"x", 1}, {"y", 2}}}, {"b", 2}};
        CHECK(canonical_dump(a) == canonical_dump(b));
        CHECK(json_to_string(nlohmann::json("plain")) == "plain");
        CHECK(json_to_string(nlohmann::json(5)) == "5");
        CHECK(json_to_string(nlohmann::json(nullptr)) == "null");
    }
}

TEST_SUITE("redaction")
{
    TEST_CASE("registered secrets never appear in log output")
    {
        register_secret("super-secret-token-value");
        const std::string message =
            "request authorization=Bearer super-secret-token-value x-api-key: super-secret-token-value";
        const std::string redacted = redact_secrets(message);
        CHECK(redacted.find("super-secret-token-value") == std::string::npos);
        CHECK(redacted.find("[REDACTED]") != std::string::npos);
    }

    TEST_CASE("known key shapes are redacted without registration")
    {
        const std::string redacted =
            redact_secrets("Authorization: Bearer abcdefghijklmnop api_key=sk-1234567890");
        CHECK(redacted.find("abcdefghijklmnop") == std::string::npos);
        CHECK(redacted.find("sk-1234567890") == std::string::npos);

        const std::string schemes = redact_secrets(
            "Authorization: Basic dXNlcjpwYXNz "
            "Authorization: Token tok_secret "
            "Authorization: ApiKey key_secret "
            "Authorization: Bearer short12");
        CHECK(schemes.find("dXNlcjpwYXNz") == std::string::npos);
        CHECK(schemes.find("tok_secret") == std::string::npos);
        CHECK(schemes.find("key_secret") == std::string::npos);
        CHECK(schemes.find("short12") == std::string::npos);

        const std::string single_and_escaped = redact_secrets(
            "{'x-api-key': 'secret12', 'Authorization': 'Basic dXNlcjpwYXNz'} "
            "Authorization: 'Bearer secret123456' "
            R"({\"x-api-key\": \"escaped_secret_12\"})");
        CHECK(single_and_escaped.find("secret12") == std::string::npos);
        CHECK(single_and_escaped.find("dXNlcjpwYXNz") == std::string::npos);
        CHECK(single_and_escaped.find("secret123456") == std::string::npos);
        CHECK(single_and_escaped.find("escaped_secret_12") == std::string::npos);
    }

    TEST_CASE("prefix-overlapping secrets redact longest match first")
    {
        register_secret("mykey");
        register_secret("mykey_prod_123");
        const std::string redacted = redact_secrets("token=mykey_prod_123 and mykey");
        CHECK(redacted.find("mykey") == std::string::npos);
        CHECK(redacted.find("_prod_123") == std::string::npos);
    }

    TEST_CASE("google and aws headers and key shapes are redacted")
    {
        const std::string text =
            "x-goog-api-key: AIzaSyDemoGoogleApiKey123456 "
            "x-amz-security-token: temp-sts-token-987 "
            "aws_secret_access_key=unregistered-secret-val "
            "\"aws_session_token\": \"unregistered-sts-val\" "
            "https://example.com/v1?key=url-secret-1&api_key=url-secret-2 "
            "Authorization: AWS4-HMAC-SHA256 Credential=AKIAIOSFODNN7EXAMPLE/20261126/us-east-1/bedrock/aws4_request, SignedHeaders=host, Signature=deadbeef123456";
        const std::string redacted = redact_secrets(text);
        CHECK(redacted.find("AIzaSyDemoGoogleApiKey123456") == std::string::npos);
        CHECK(redacted.find("temp-sts-token-987") == std::string::npos);
        CHECK(redacted.find("unregistered-secret-val") == std::string::npos);
        CHECK(redacted.find("unregistered-sts-val") == std::string::npos);
        CHECK(redacted.find("url-secret-1") == std::string::npos);
        CHECK(redacted.find("url-secret-2") == std::string::npos);
        CHECK(redacted.find("AKIAIOSFODNN7EXAMPLE") == std::string::npos);
        CHECK(redacted.find("deadbeef123456") == std::string::npos);
    }

    TEST_CASE("concurrent set_logger and logf do not race")
    {
        const auto previous_level = get_log_level();
        set_log_level(LogLevel::Trace);

        std::atomic<bool> stop{false};
        std::atomic<int> logged{0};

        std::thread writer([&]()
                           {
                               for (int i = 0; i < 200; ++i)
                               {
                                   if (i % 2 == 0)
                                   {
                                       set_logger([&](LogLevel, const std::string &)
                                                  { logged.fetch_add(1); });
                                   }
                                   else
                                   {
                                       set_logger(nullptr);
                                   }
                               }
                               stop.store(true);
                           });

        std::thread reader([&]()
                           {
                               while (!stop.load())
                                   logf(LogLevel::Info, "msg {}", 1);
                           });

        writer.join();
        reader.join();
        set_logger(nullptr);
        set_log_level(previous_level);
        CHECK(logged.load() >= 0);
    }

    TEST_CASE("logging callback receives redacted text")
    {
        std::vector<std::string> messages;
        const auto previous_level = get_log_level();
        set_log_level(LogLevel::Trace);
        set_logger([&](LogLevel, const std::string &message) { messages.push_back(message); });

        logf(LogLevel::Info, "connecting with key {}", std::string("sk-supersecretkey"));
        set_logger(nullptr);
        set_log_level(previous_level);

        REQUIRE(messages.size() == 1);
        CHECK(messages[0].find("sk-supersecretkey") == std::string::npos);
    }

    TEST_CASE("silent logging is safe and level-filtered")
    {
        std::vector<std::string> messages;
        set_logger([&](LogLevel, const std::string &message) { messages.push_back(message); });
        set_log_level(LogLevel::Warning);
        logf(LogLevel::Debug, "ignored");
        logf(LogLevel::Error, "kept");
        set_log_level(LogLevel::Info);
        set_logger(nullptr);

        REQUIRE(messages.size() == 1);
        CHECK(messages[0] == "kept");
    }
}

TEST_SUITE("history")
{
    TEST_CASE("trims whole turns and keeps tool call result pairs together")
    {
        std::vector<nlohmann::json> messages = {
            {{"role", "system"}, {"content", "sys"}},
            {{"role", "user"}, {"content", "q1"}},
            {{"role", "assistant"}, {"content", "a1"}},
            {{"role", "user"}, {"content", "q2"}},
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls", nlohmann::json::array({{{"id", "c1"}, {"type", "function"}}})}},
            {{"role", "tool"}, {"tool_call_id", "c1"}, {"content", "r1"}},
            {{"role", "assistant"}, {"content", "a2"}},
        };

        trim_history(messages, 5);

        REQUIRE(messages.size() == 5);
        CHECK(messages.front()["role"] == "system");
        CHECK(messages[1]["role"] == "user");
        CHECK(messages[1]["content"] == "q2");
        CHECK_FALSE(has_orphan_tool_message(messages));
        // The newest assistant turn must survive.
        CHECK(messages.back()["content"] == "a2");
    }

    TEST_CASE("zero means unlimited and recent turns are always retained")
    {
        std::vector<nlohmann::json> messages = {
            {{"role", "user"}, {"content", "q"}},
            {{"role", "assistant"}, {"content", "a"}},
        };
        trim_history(messages, 0);
        CHECK(messages.size() == 2);

        trim_history(messages, 1);
        CHECK(messages.size() == 2);
        CHECK_FALSE(has_orphan_tool_message(messages));
    }

    TEST_CASE("trailing incomplete tool turns are removed")
    {
        std::vector<nlohmann::json> messages = {
            {{"role", "user"}, {"content", "q"}},
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls",
              nlohmann::json::array({{{"id", "c1"}}, {{"id", "c2"}}})}},
            {{"role", "tool"}, {"tool_call_id", "c1"}, {"content", "r1"}},
        };

        drop_incomplete_tool_turn(messages);
        REQUIRE(messages.size() == 1);
        CHECK(messages.back()["role"] == "user");

        std::vector<nlohmann::json> complete = {
            {{"role", "user"}, {"content", "q"}},
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls", nlohmann::json::array({{{"id", "c1"}}})}},
            {{"role", "tool"}, {"tool_call_id", "c1"}, {"content", "r1"}},
            {{"role", "assistant"}, {"content", "done"}},
        };
        drop_incomplete_tool_turn(complete);
        CHECK(complete.size() == 4);
    }

    TEST_CASE("drop_incomplete_tool_turn handles duplicate IDs and preserves earlier turns")
    {
        std::vector<nlohmann::json> duplicate_ids = {
            {{"role", "user"}, {"content", "q"}},
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls", nlohmann::json::array({{{"id", "dup"}}, {{"id", "dup"}}})}},
            {{"role", "tool"}, {"tool_call_id", "dup"}, {"content", "r1"}},
        };
        drop_incomplete_tool_turn(duplicate_ids);
        REQUIRE(duplicate_ids.size() == 1);
        CHECK(duplicate_ids[0]["role"] == "user");

        std::vector<nlohmann::json> earlier_unmatched = {
            {{"role", "user"}, {"content", "q1"}},
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls", nlohmann::json::array({{{"id", "missing"}}})}},
            {{"role", "user"}, {"content", "q2"}},
            {{"role", "assistant"}, {"content", "finished"}},
        };
        drop_incomplete_tool_turn(earlier_unmatched);
        REQUIRE(earlier_unmatched.size() == 4);
        CHECK(earlier_unmatched.back()["content"] == "finished");

        std::vector<nlohmann::json> empty_calls = {
            {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array()}},
            {{"role", "tool"}, {"tool_call_id", "x"}, {"content", "r"}},
        };
        CHECK(has_orphan_tool_message(empty_calls));

        std::vector<nlohmann::json> malformed_calls = {
            {{"role", "user"}, {"content", "q"}},
            {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array({42})}},
        };
        drop_incomplete_tool_turn(malformed_calls);
        REQUIRE(malformed_calls.size() == 1);
        CHECK(malformed_calls[0]["role"] == "user");
    }
}

TEST_SUITE("crypto and aws sigv4")
{
    TEST_CASE("crc32, sha256, and hmac_sha256 match standard test vectors")
    {
        const char check_bytes[] = "123456789";
        CHECK(crc32(check_bytes, 9) == 0xCBF43926u);

        CHECK(sha256_hex("") ==
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK(sha256_hex("abc") ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        const auto mac = hmac_sha256(
            std::string("key"), std::string("The quick brown fox jumps over the lazy dog"));
        CHECK(hex_lower(mac.data(), mac.size()) ==
              "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8");
    }

    TEST_CASE("aws_uri_encode and SigV4 match exact reference vectors and canonicalize headers/paths")
    {
        CHECK(aws_uri_encode("a:b/c", true) == "a%3Ab%2Fc");
        CHECK(aws_uri_encode("a:b/c", false) == "a%3Ab/c");
        CHECK(normalize_rfc3986_path("/v1//a/../model/m") == "/v1/model/m");

        std::map<std::string, std::string> headers1 = {{"Content-Type", "application/json"}};
        sign_aws_sigv4(
            "POST",
            "https://bedrock-runtime.us-east-1.amazonaws.com/model/anthropic.claude%3A0/converse-stream?b=2&a=hello%20world",
            headers1,
            R"({"hello":"world"})",
            "AKIDEXAMPLE",
            "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY",
            "sess-tok",
            "us-east-1",
            "bedrock",
            "20261126T120000Z");

        CHECK(headers1["x-amz-date"] == "20261126T120000Z");
        CHECK(headers1["x-amz-security-token"] == "sess-tok");
        CHECK(headers1["x-amz-content-sha256"] == sha256_hex(R"({"hello":"world"})"));
        CHECK(headers1["Authorization"] ==
              "AWS4-HMAC-SHA256 Credential=AKIDEXAMPLE/20261126/us-east-1/bedrock/aws4_request, "
              "SignedHeaders=content-type;host;x-amz-content-sha256;x-amz-date;x-amz-security-token, "
              "Signature=192d45d3a6b9d0dc3ff9144dbfa84b6d601d70a1f1e8c8062f6380f1379f1732");

        // Explicit Host header, case-variant Content-Type deduplication, and RFC 3986 path normalization.
        std::map<std::string, std::string> headers2 = {
            {"Host", "proxy.internal:8443"},
            {"Content-Type", "text/plain"},
            {"content-type", "application/json"}};
        sign_aws_sigv4(
            "POST",
            "https://bedrock-runtime.us-east-1.amazonaws.com/v1//a/../model/anthropic.claude%3A0/converse-stream",
            headers2,
            "{}",
            "AKIDEXAMPLE",
            "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY",
            "",
            "us-east-1",
            "bedrock",
            "20261126T120000Z");

        CHECK(headers2.count("Content-Type") == 0);
        CHECK(headers2["content-type"] == "application/json");
        CHECK(headers2.count("Host") == 0);
        CHECK(headers2["host"] == "proxy.internal:8443");
        CHECK(headers2["Authorization"] ==
              "AWS4-HMAC-SHA256 Credential=AKIDEXAMPLE/20261126/us-east-1/bedrock/aws4_request, "
              "SignedHeaders=content-type;host;x-amz-content-sha256;x-amz-date, "
              "Signature=7f10e29ef37d850bcd1dbbd0a7e173394194cae0c702072f6dbe1e33f23f3b79");
    }
}

TEST_SUITE("aws event stream")
{
    TEST_CASE("parses fragmented frames with typed headers")
    {
        auto append_be16 = [](std::string &s, std::uint16_t v)
        {
            s.push_back(static_cast<char>((v >> 8) & 0xFFu));
            s.push_back(static_cast<char>(v & 0xFFu));
        };
        auto append_be32 = [](std::string &s, std::uint32_t v)
        {
            s.push_back(static_cast<char>((v >> 24) & 0xFFu));
            s.push_back(static_cast<char>((v >> 16) & 0xFFu));
            s.push_back(static_cast<char>((v >> 8) & 0xFFu));
            s.push_back(static_cast<char>(v & 0xFFu));
        };

        std::string hdrs;
        const std::string name = ":event-type";
        const std::string val = "chunk";
        hdrs.push_back(static_cast<char>(name.size()));
        hdrs.append(name);
        hdrs.push_back(7);
        append_be16(hdrs, static_cast<std::uint16_t>(val.size()));
        hdrs.append(val);
        const std::string flag = "ok";
        hdrs.push_back(static_cast<char>(flag.size()));
        hdrs.append(flag);
        hdrs.push_back(0); // bool_true

        const std::string payload = R"({"x":1})";
        const std::uint32_t hlen = static_cast<std::uint32_t>(hdrs.size());
        const std::uint32_t tlen = 12u + hlen + static_cast<std::uint32_t>(payload.size()) + 4u;

        std::string frame;
        append_be32(frame, tlen);
        append_be32(frame, hlen);
        append_be32(frame, crc32(frame.data(), 8));
        frame.append(hdrs);
        frame.append(payload);
        append_be32(frame, crc32(frame.data(), frame.size()));

        std::vector<EventStreamFrame> frames;
        std::vector<std::string> errors;
        AwsEventStreamParser parser(
            [&](const EventStreamFrame &f) { frames.push_back(f); },
            [&](const std::string &e) { errors.push_back(e); });

        for (std::size_t i = 0; i < frame.size(); i += 3)
            parser.feed(frame.data() + i, std::min<std::size_t>(3, frame.size() - i));
        parser.flush();

        CHECK(errors.empty());
        REQUIRE(frames.size() == 1);
        CHECK(frames[0].headers[":event-type"] == "chunk");
        CHECK(frames[0].headers["ok"] == "true");
        CHECK(frames[0].payload == payload);
    }

    TEST_CASE("rejects bad CRCs, oversized lengths, and truncated frames")
    {
        auto append_be32 = [](std::string &s, std::uint32_t v)
        {
            s.push_back(static_cast<char>((v >> 24) & 0xFFu));
            s.push_back(static_cast<char>((v >> 16) & 0xFFu));
            s.push_back(static_cast<char>((v >> 8) & 0xFFu));
            s.push_back(static_cast<char>(v & 0xFFu));
        };

        // Bad prelude CRC
        {
            std::string frame;
            append_be32(frame, 16);
            append_be32(frame, 0);
            append_be32(frame, 0x12345678u);
            append_be32(frame, 0);

            std::vector<std::string> errors;
            AwsEventStreamParser parser([](const EventStreamFrame &) {},
                                        [&](const std::string &e) { errors.push_back(e); });
            parser.feed(frame.data(), frame.size());
            CHECK(parser.failed());
            REQUIRE(errors.size() == 1);
            CHECK(errors[0].find("prelude CRC") != std::string::npos);
        }

        // Bad message CRC
        {
            std::string frame;
            append_be32(frame, 16);
            append_be32(frame, 0);
            append_be32(frame, crc32(frame.data(), 8));
            append_be32(frame, 0xDEADBEEFu);

            std::vector<std::string> errors;
            AwsEventStreamParser parser([](const EventStreamFrame &) {},
                                        [&](const std::string &e) { errors.push_back(e); });
            parser.feed(frame.data(), frame.size());
            CHECK(parser.failed());
            REQUIRE(errors.size() == 1);
            CHECK(errors[0].find("message CRC") != std::string::npos);
        }

        // Oversized length
        {
            std::string frame;
            append_be32(frame, 64u * 1024u * 1024u);
            append_be32(frame, 0);
            append_be32(frame, 0);

            std::vector<std::string> errors;
            AwsEventStreamParser parser([](const EventStreamFrame &) {},
                                        [&](const std::string &e) { errors.push_back(e); });
            parser.feed(frame.data(), frame.size());
            CHECK(parser.failed());
            REQUIRE(errors.size() == 1);
            CHECK(errors[0].find("length") != std::string::npos);
        }

        // Truncated frame
        {
            std::string partial = "12345";
            std::vector<std::string> errors;
            AwsEventStreamParser parser([](const EventStreamFrame &) {},
                                        [&](const std::string &e) { errors.push_back(e); });
            parser.feed(partial.data(), partial.size());
            parser.flush();
            CHECK(parser.failed());
            REQUIRE(errors.size() == 1);
            CHECK(errors[0].find("truncated") != std::string::npos);
        }
    }
}
