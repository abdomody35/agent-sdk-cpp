#include "doctest.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/detail/base64.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"

using namespace agent_sdk;

namespace
{

std::filesystem::path unique_temp_path(const std::string &suffix)
{
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           ("agent_sdk_test_" + std::to_string(stamp) + "_" + suffix);
}

} // namespace

TEST_SUITE("base64 and multimodal unit")
{
    TEST_CASE("RFC 4648 base64 encode and decode round-trip")
    {
        CHECK(detail::base64_encode("") == "");
        CHECK(detail::base64_encode("f") == "Zg==");
        CHECK(detail::base64_encode("fo") == "Zm8=");
        CHECK(detail::base64_encode("foo") == "Zm9v");
        CHECK(detail::base64_encode("foob") == "Zm9vYg==");
        CHECK(detail::base64_encode("fooba") == "Zm9vYmE=");
        CHECK(detail::base64_encode("foobar") == "Zm9vYmFy");

        std::string binary;
        for (int i = 0; i < 256; ++i)
            binary.push_back(static_cast<char>(static_cast<unsigned char>(i)));
        const std::string encoded = detail::base64_encode(binary);
        std::string decoded;
        CHECK(detail::base64_decode(encoded, decoded));
        CHECK(decoded == binary);

        std::string with_ws;
        CHECK(detail::base64_decode("Zm9v\n YmFy\r\t", with_ws));
        CHECK(with_ws == "foobar");

        std::string bad;
        CHECK_FALSE(detail::base64_decode("Zg=", bad));
        CHECK_FALSE(detail::base64_decode("Zm=v", bad));
        CHECK_FALSE(detail::base64_decode("Zm==YmFy", bad));
        CHECK_FALSE(detail::base64_decode("Zm9!", bad));
        CHECK_FALSE(detail::base64_decode("====", bad));
    }

    TEST_CASE("MIME inference, query stripping, Bedrock doc name sanitization, and audio formats")
    {
        std::string mime;
        std::string b64;
        CHECK(detail::parse_data_uri("data:image/png;base64,aGVsbG8=", mime, b64));
        CHECK(mime == "image/png");
        CHECK(b64 == "aGVsbG8=");
        CHECK_FALSE(detail::parse_data_uri("https://example.com/a.png", mime, b64));
        CHECK_FALSE(detail::parse_data_uri("data:image/png,raw", mime, b64));

        CHECK(detail::infer_mime_type_from_path("/tmp/photo.JPG") == "image/jpeg");
        CHECK(detail::infer_mime_type_from_path("https://cdn.example.com/img.png?sig=123#top") == "image/png");
        CHECK(detail::infer_mime_type_from_path("https://bucket.s3.amazonaws.com/rep.pdf?X-Amz-Signature=abc") ==
              "application/pdf");
        CHECK(detail::infer_mime_type_from_path("clip.wav") == "audio/wav");
        CHECK(detail::infer_mime_type_from_path("unknown.xyz").empty());

        CHECK(detail::mime_to_bedrock_image_format("image/jpeg;charset=binary") == "jpeg");
        CHECK(detail::mime_to_bedrock_doc_format("application/pdf") == "pdf");
        CHECK(detail::sanitize_bedrock_doc_name("/path/to/my_report_v2.pdf") == "my-report-v2");
        CHECK(detail::sanitize_bedrock_doc_name("   ...   ") == "document");

        const std::string spaced_200 = std::string(198, 'a') + " bcd.pdf";
        const std::string sanitized_200 = detail::sanitize_bedrock_doc_name(spaced_200);
        CHECK(sanitized_200.size() <= 200);
        CHECK_FALSE(sanitized_200.empty());
        CHECK(sanitized_200.back() != ' ');

        CHECK(detail::mime_to_openai_audio_format("audio/mpeg") == "mp3");
        CHECK(detail::mime_to_openai_audio_format("audio/wav") == "wav");
        CHECK(detail::mime_to_openai_audio_format("audio/ogg").empty());
        CHECK(detail::mime_to_openai_audio_format("audio/flac").empty());
        CHECK(detail::mime_to_openai_audio_format("audio/pcm").empty());
    }

    TEST_CASE("ContentPart builders, file loading, directory rejection, and JSON round-trip")
    {
        const ContentPart img = ContentPart::image_bytes("PNGDATA", "image/png", "high");
        const ContentPart url = ContentPart::image_url("https://example.com/cat.png", "low");
        const ContentPart pdf = ContentPart::pdf_bytes("%PDF-1.4", "invoice.pdf");
        const ContentPart aud = ContentPart::audio_bytes("RIFF", "audio/wav");
        const ContentPart uri = ContentPart::file_uri("s3://bucket/data.csv", "text/csv");

        const nlohmann::json arr = content_parts_to_json(
            {ContentPart::make_text("hi"), img, url, pdf, aud, uri});
        REQUIRE(arr.is_array());
        REQUIRE(arr.size() == 6);

        const auto round_tripped = content_parts_from_json(arr);
        REQUIRE(round_tripped.size() == 6);
        CHECK(round_tripped[0].is_text());
        CHECK(round_tripped[0].text == "hi");
        CHECK(round_tripped[1].type == ContentPartType::ImageBytes);
        CHECK(round_tripped[1].mime_type == "image/png");
        CHECK(round_tripped[1].detail == "high");
        CHECK(round_tripped[2].type == ContentPartType::ImageUrl);
        CHECK(round_tripped[2].url == "https://example.com/cat.png");
        CHECK(round_tripped[3].type == ContentPartType::DocumentBytes);
        CHECK(round_tripped[3].filename == "invoice.pdf");
        CHECK(round_tripped[4].type == ContentPartType::AudioBytes);
        CHECK(round_tripped[5].type == ContentPartType::FileUri);

        ContentPart parsed_data_url;
        CHECK(ContentPart::from_json(
            {{"type", "image_url"},
             {"image_url", {{"url", "data:image/webp;base64,V0VC"}, {"detail", "auto"}}}},
            parsed_data_url));
        CHECK(parsed_data_url.type == ContentPartType::ImageBytes);
        CHECK(parsed_data_url.mime_type == "image/webp");
        CHECK(parsed_data_url.data_base64 == "V0VC");
        CHECK(parsed_data_url.detail == "auto");

        const std::filesystem::path tmp_path = unique_temp_path("img.png");
        {
            std::ofstream out(tmp_path, std::ios::binary);
            out.write("\x89PNG\r\n\x1a\n", 8);
        }
        const ContentPart from_file = ContentPart::image_file(tmp_path.string());
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        CHECK(from_file.type == ContentPartType::ImageBytes);
        CHECK(from_file.mime_type == "image/png");

        const std::filesystem::path dir_path = unique_temp_path("dir");
        std::filesystem::create_directories(dir_path, ec);
        CHECK_THROWS_AS(detail::read_binary_file(dir_path.string()), std::runtime_error);
        std::filesystem::remove_all(dir_path, ec);

        CHECK_THROWS_AS(
            ContentPart::image_file(unique_temp_path("definitely_missing.png").string()),
            std::runtime_error);
        CHECK_THROWS_AS(ContentPart::image_url(""), std::invalid_argument);
    }

    TEST_CASE("message_content_text and make_multimodal_tool_result")
    {
        const nlohmann::json text_and_image = {
            {"role", "user"},
            {"content",
             {{{"type", "text"}, {"text", "first"}},
              {{"type", "image"}, {"mime_type", "image/png"}, {"data", "QUJD"}},
              {{"type", "text"}, {"text", "second"}}}}};
        CHECK(detail::message_content_text(text_and_image) == "first\nsecond");

        const nlohmann::json only_image = {
            {"role", "user"},
            {"content", {{{"type", "image"}, {"mime_type", "image/png"}, {"data", "QUJD"}}}}};
        CHECK(detail::message_content_text(only_image).empty());

        const nlohmann::json tool_res = make_multimodal_tool_result(
            {ContentPart::make_text("done"), ContentPart::image_bytes("abc", "image/png")},
            true,
            {{"width", 320}});
        CHECK(tool_res["ok"] == true);
        CHECK(tool_res["text"] == "done");
        CHECK(tool_res["width"] == 320);
        CHECK(has_non_text_parts(tool_res["_agent_sdk_content"]));

        const nlohmann::json merged_text = make_multimodal_tool_result(
            {ContentPart::make_text("from part"), ContentPart::image_bytes("abc", "image/png")},
            true,
            {{"text", "from meta"}});
        CHECK(merged_text["text"] == "from meta\nfrom part");
    }

    TEST_CASE("MCP Windows quoting, RPC float id keys, content round-trip, and secret headers")
    {
        CHECK(mcp::detail_mcp::quote_windows_arg("plain") == "plain");
        CHECK(mcp::detail_mcp::quote_windows_arg("") == "\"\"");
        CHECK(mcp::detail_mcp::quote_windows_arg("C:\\dir with space\\") ==
              "\"C:\\dir with space\\\\\"");
        CHECK(mcp::detail_mcp::quote_windows_arg("a\\\"b") == "\"a\\\\\\\"b\"");

        CHECK(mcp::rpc_id_key(nlohmann::json(1)) == "1");
        CHECK(mcp::rpc_id_key(nlohmann::json(1.0)) == "1");
        CHECK(mcp::rpc_id_key(nlohmann::json(-5.0)) == "-5");

        mcp::McpContentBlock link;
        link.type = "resource_link";
        link.uri = "mem://item/1";
        link.text = "Item 1";
        const nlohmann::json link_json = link.to_json();
        CHECK(link_json["name"] == "Item 1");
        const auto link_rt = mcp::McpContentBlock::from_json(link_json);
        CHECK(link_rt.text == "Item 1");
        CHECK(link_rt.uri == "mem://item/1");

        mcp::McpContentBlock unnamed_link;
        unnamed_link.type = "resource_link";
        unnamed_link.uri = "mem://unnamed";
        CHECK(unnamed_link.to_json()["name"] == "mem://unnamed");

        mcp::McpContentBlock empty_text_res;
        empty_text_res.type = "resource";
        empty_text_res.resource = {{"uri", "mem://empty"}, {"text", ""}};
        const auto empty_part = empty_text_res.to_content_part();
        REQUIRE(empty_part.has_value());
        CHECK(empty_part->is_text());
        CHECK(empty_part->text.empty());

        detail::register_header_secrets({
            {"Cookie", "session=cookie-secret-999"},
            {"Proxy-Authorization", "Bearer proxy-secret-888"},
            {"X-Custom-Token", "custom-tok-777"}});
        const std::string scrubbed = detail::redact_secrets(
            "c=session=cookie-secret-999 p=proxy-secret-888 t=custom-tok-777");
        CHECK(scrubbed.find("cookie-secret-999") == std::string::npos);
        CHECK(scrubbed.find("proxy-secret-888") == std::string::npos);
        CHECK(scrubbed.find("custom-tok-777") == std::string::npos);
    }
}
