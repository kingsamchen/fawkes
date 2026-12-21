// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include <boost/core/ignore_unused.hpp>
#include <doctest/doctest.h>
#include <fmt/format.h>

#include "fawkes/multipart.hpp"
#include "test_utils/doctest_static_assert.hpp"

namespace {

constexpr std::string_view field_header = "Content-Disposition: form-data; name=\"field\"";

constexpr std::string_view two_parts_body =
    "--boundary\r\n"
    "Content-Disposition: form-data; name=\"first\"\r\n"
    "\r\n"
    "one\r\n"
    "--boundary\r\n"
    "Content-Disposition: form-data; name=\"second\"; filename=\"second.txt\"\r\n"
    "Content-Type: text/plain\r\n"
    "\r\n"
    "two\r\n"
    "--boundary--\r\n";

std::string make_body(std::string_view headers,
                      std::string_view data = "value",
                      std::string_view boundary = "boundary") {
    return fmt::format("--{}\r\n{}\r\n\r\n{}\r\n--{}--\r\n", boundary, headers, data, boundary);
}

TEST_SUITE_BEGIN("Multipart Boundary From Content-Type");

TEST_CASE("Extract token boundaries and decode quoted boundary values") {
    struct boundary_case {
        std::string_view content_type;
        std::string_view boundary;
    };

    constexpr boundary_case cases[] = {
        {.content_type = "multipart/form-data; boundary=Case-Sensitive",
         .boundary = "Case-Sensitive"},
        {.content_type = " \tMuLtiPaRt/FoRm-DaTa\t; charset=UTF-8;"
                         " BoUnDaRy \t= \tX\t; ext=v \t",
         .boundary = "X"},
        {.content_type = R"(multipart/form-data; note="x; boundary=ignored"; )"
                         R"(boundary="client@one two")",
         .boundary = "client@one two"},
        {.content_type = R"(multipart/form-data; boundary="ab\c\"\\d")", .boundary = "abc\"\\d"},
        {.content_type = "multipart/form-data; ; boundary=abc; \t;", .boundary = "abc"},
    };

    for (const auto& test : cases) {
        CAPTURE(test.content_type);
        CHECK_EQ(fawkes::parse_multipart_boundary(test.content_type), test.boundary);
    }
}

TEST_CASE("Enforce the 140-byte encoded and 70-byte decoded boundary limits") {
    const std::string boundary(70, 'b');
    const auto content_type =
        fmt::format(R"(multipart/form-data; boundary="\b{}")", boundary.substr(1));
    CHECK_EQ(fawkes::parse_multipart_boundary(content_type), boundary);
    CHECK_THROWS_WITH_AS(
        boost::ignore_unused(fawkes::parse_multipart_boundary(
            fmt::format("multipart/form-data; boundary={}b", boundary))),
        "invalid multipart boundary", fawkes::multipart_boundary_parse_error);

    const std::string oversized_encoded_boundary((2 * boundary.size()) + 1, 'b');
    CHECK_THROWS_WITH_AS(
        boost::ignore_unused(fawkes::parse_multipart_boundary(fmt::format(
            "multipart/form-data; boundary={}", oversized_encoded_boundary))),
        "oversized encoded multipart boundary", fawkes::multipart_boundary_parse_error);
}

TEST_CASE("Require multipart/form-data even when a boundary is present") {
    constexpr std::string_view headers[] = {
        "",
        "text/plain; boundary=value",
        "multipart/mixed; boundary=value",
        "multipart/form-data-other; boundary=value",
    };

    for (const auto content_type : headers) {
        CAPTURE(content_type);
        CHECK_THROWS_WITH_AS(
            boost::ignore_unused(fawkes::parse_multipart_boundary(content_type)),
            "expected multipart/form-data", fawkes::multipart_boundary_parse_error);
    }
}

TEST_CASE("Require exactly one boundary parameter, ignoring case in the name") {
    CHECK_THROWS_WITH_AS(
        boost::ignore_unused(fawkes::parse_multipart_boundary("multipart/form-data")),
        "missing multipart boundary", fawkes::multipart_boundary_parse_error);
    CHECK_THROWS_WITH_AS(boost::ignore_unused(fawkes::parse_multipart_boundary(
                             "multipart/form-data; charset=UTF-8")),
                         "missing multipart boundary", fawkes::multipart_boundary_parse_error);
    CHECK_THROWS_WITH_AS(boost::ignore_unused(fawkes::parse_multipart_boundary(
                             "multipart/form-data; boundary=one; BOUNDARY=two")),
                         "duplicate multipart boundary", fawkes::multipart_boundary_parse_error);
}

TEST_CASE("Reject malformed parameters and forbidden bytes in Content-Type") {
    struct malformed_case {
        std::string_view content_type;
        const char* message;
    };

    constexpr const char* invalid_parameter = "invalid boundary parameter";
    constexpr malformed_case cases[] = {
        {.content_type = "multipart/form-data; boundary", .message = invalid_parameter},
        {.content_type = "multipart/form-data; boundary=", .message = invalid_parameter},
        {.content_type = R"(multipart/form-data; boundary="unterminated)",
         .message = invalid_parameter},
        {.content_type = R"(multipart/form-data; boundary="unterminated\")",
         .message = invalid_parameter},
        {.content_type = "multipart/form-data; charset; boundary=value",
         .message = invalid_parameter},
        {.content_type = "multipart/form-data; boundary=value; charset=",
         .message = invalid_parameter},
        {.content_type = "multipart/form-data; boundary=value garbage",
         .message = "missing boundary parameter"},
        {.content_type = "multipart/form-data; boundary=\"value\r\nextra\"",
         .message = "invalid header value"},
    };

    for (const auto& [content_type, message] : cases) {
        CAPTURE(content_type);
        CHECK_THROWS_WITH_AS(
            boost::ignore_unused(fawkes::parse_multipart_boundary(content_type)),
            message, fawkes::multipart_boundary_parse_error);
    }
}

TEST_CASE("Reject empty boundaries and boundaries ending with a space") {
    constexpr std::string_view headers[] = {
        R"(multipart/form-data; boundary="")",
        R"(multipart/form-data; boundary="value ")",
    };

    for (const auto content_type : headers) {
        CAPTURE(content_type);
        CHECK_THROWS_WITH_AS(
            boost::ignore_unused(fawkes::parse_multipart_boundary(content_type)),
            "invalid multipart boundary", fawkes::multipart_boundary_parse_error);
    }
}

TEST_SUITE_END();

TEST_SUITE_BEGIN("Multipart View");

TEST_CASE("Empty bodies and standalone closing boundaries yield no parts") {
    constexpr std::string_view bodies[] = {
        "",
        "--boundary--",
        "--boundary--\r\n",
        "--boundary-- \t",
        "preamble\r\n--boundary-- \t\r\nignored epilogue",
    };

    for (const auto body : bodies) {
        CAPTURE(body);
        const fawkes::multipart_view view(body, "boundary");
        CHECK(view.begin() == view.end());
    }
}

TEST_CASE("Invalid boundaries throw even for empty bodies") {
    const std::string boundaries[] = {
        "",
        std::string(71, 'b'),
        "boundary ",
    };

    for (const auto& boundary : boundaries) {
        CAPTURE(boundary);
        CHECK_THROWS_AS(fawkes::multipart_view("", boundary), fawkes::multipart_parse_error);
    }
}

TEST_CASE("Accept boundaries at the length limit and relaxed characters") {
    const std::string boundaries[] = {
        std::string(70, 'b'),
        "client@boundary",
        "two words",
    };

    for (const auto& boundary : boundaries) {
        CAPTURE(boundary);
        const auto body = make_body(field_header, "value", boundary);
        const fawkes::multipart_view view(body, boundary);
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->name, "field");
        CHECK_EQ(it->data, "value");
        ++it;
        CHECK(it == view.end());
    }
}

TEST_CASE("Field names and data reference the input body") {
    const auto body = make_body(field_header, "hello world");
    const fawkes::multipart_view view(body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());

    CHECK_EQ(it->name, "field");
    CHECK_FALSE(it->filename.has_value());
    CHECK(it->content_type.empty());
    CHECK_EQ(it->data, "hello world");
    CHECK_EQ(static_cast<const void*>(it->name.data()),
             static_cast<const void*>(body.data() + body.find("field")));
    CHECK_EQ(static_cast<const void*>(it->data.data()),
             static_cast<const void*>(body.data() + body.find("hello world")));

    ++it;
    CHECK(it == view.end());
}

TEST_CASE("Preserve part order and duplicate names with an empty part") {
    constexpr std::string_view body =
        "--boundary\r\n"
        "Content-Disposition: form-data; name=\"tag\"\r\n"
        "\r\n"
        "first\r\n"
        "--boundary \t\r\n"
        "Content-Disposition: form-data; name=\"tag\"\r\n"
        "\r\n"
        "\r\n"
        "--boundary\r\n"
        "Content-Disposition: form-data; name=\"tag\"; filename=\"a.txt\"\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "third\r\n"
        "--boundary--\r\n";

    std::vector<fawkes::form_part> parts;
    for (const auto& part : fawkes::multipart_view(body, "boundary")) {
        parts.push_back(part);
    }

    REQUIRE_EQ(parts.size(), 3);
    CHECK_EQ(parts[0].name, "tag");
    CHECK_EQ(parts[0].data, "first");
    CHECK_FALSE(parts[0].filename.has_value());
    CHECK_EQ(parts[1].name, "tag");
    CHECK(parts[1].data.empty());
    CHECK_FALSE(parts[1].filename.has_value());
    CHECK_EQ(parts[2].name, "tag");
    CHECK_EQ(parts[2].data, "third");
    REQUIRE(parts[2].filename.has_value());
    CHECK_EQ(*parts[2].filename, "a.txt");
    CHECK_EQ(parts[2].content_type, "text/plain");
}

TEST_CASE("Distinguish absent filename parameters from empty filenames") {
    struct filename_case {
        std::string_view parameter;
        bool has_filename;
        std::string_view filename;
        std::string_view data;
    };

    constexpr filename_case cases[] = {
        {.parameter = "", .has_filename = false, .filename = "", .data = "value"},
        {.parameter = "; filename=\"\"", .has_filename = true, .filename = "", .data = ""},
        {.parameter = "; filename=\"a.txt\"",
         .has_filename = true,
         .filename = "a.txt",
         .data = ""},
    };

    for (const auto& test : cases) {
        CAPTURE(test.parameter);
        const auto body = make_body(fmt::format("{}{}", field_header, test.parameter), test.data);
        const fawkes::multipart_view view(body, "boundary");
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->name, "field");
        CHECK_EQ(it->data, test.data);
        REQUIRE_EQ(it->filename.has_value(), test.has_filename);
        if (test.has_filename) {
            CHECK_EQ(*it->filename, test.filename);
        }
        ++it;
        CHECK(it == view.end());
    }
}

TEST_CASE("File parts reference the input body and preserve binary data") {
    constexpr char bytes[] = "before\0after\r\n\x7F\x80\xFF\r\n";
    const std::string_view data(bytes, std::size(bytes) - 1);
    const auto body = make_body(
        "Content-Disposition: form-data; name=\"file\"; filename=\"report.bin\"\r\n"
        "Content-Type: application/octet-stream",
        data);
    const fawkes::multipart_view view(body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());

    CHECK_EQ(it->name, "file");
    REQUIRE(it->filename.has_value());
    CHECK_EQ(*it->filename, "report.bin");
    CHECK_EQ(it->content_type, "application/octet-stream");
    CHECK_EQ(it->data, data);
    CHECK_EQ(static_cast<const void*>(it->filename->data()),
             static_cast<const void*>(body.data() + body.find("report.bin")));
    CHECK_EQ(static_cast<const void*>(it->content_type.data()),
             static_cast<const void*>(body.data() + body.find("application/octet-stream")));
    CHECK_EQ(static_cast<const void*>(it->data.data()),
             static_cast<const void*>(body.data() + body.find(data)));

    ++it;
    CHECK(it == view.end());
}

TEST_CASE("Parse headers and parameters with mixed case and optional whitespace") {
    const auto body = make_body(
        "cOnTeNt-dIsPoSiTiOn:\t FoRm-DaTa \t; custom=\"ignored;value\"; "
        "FiLeNaMe \t= \"a b.txt\" ;\t NaMe\t= upload \t\r\n"
        "cOnTeNt-TyPe:\t text/plain; charset=UTF-8 \t\r\n"
        "X-Ignored: opaque: value");
    const fawkes::multipart_view view(body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());

    CHECK_EQ(it->name, "upload");
    REQUIRE(it->filename.has_value());
    CHECK_EQ(*it->filename, "a b.txt");
    CHECK_EQ(it->content_type, "text/plain; charset=UTF-8");
    CHECK_EQ(it->data, "value");
    ++it;
    CHECK(it == view.end());
}

TEST_CASE("Preserve escapes and percent encodings in parameter values") {
    struct parameter_case {
        std::string_view input;
        std::string_view expected;
    };

    constexpr parameter_case cases[] = {
        {.input = "report.txt", .expected = "report.txt"},
        {.input = R"("a\"b.txt")", .expected = R"(a\"b.txt)"},
        {.input = R"("C:\\tmp\\report.txt")", .expected = R"(C:\\tmp\\report.txt)"},
        {.input = R"("trailing\\")", .expected = R"(trailing\\)"},
        {.input = R"("a; b%2F+c.txt")", .expected = "a; b%2F+c.txt"},
    };

    for (const auto& test : cases) {
        CAPTURE(test.input);
        const auto body = make_body(fmt::format(
            "Content-Disposition: form-data; name=field%2F+name; filename={}", test.input));
        const fawkes::multipart_view view(body, "boundary");
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->name, "field%2F+name");
        REQUIRE(it->filename.has_value());
        CHECK_EQ(*it->filename, test.expected);
        CHECK_EQ(it->data, "value");
        ++it;
        CHECK(it == view.end());
    }
}

TEST_CASE("Accept tabs and bytes above 0x7F in header values") {
    constexpr std::string_view filename = "raw-\x80\xFF.txt";
    const auto body = make_body(fmt::format(
        "Content-Disposition:\tform-data; name=\"file\"; filename=\"{}\"\t\r\n"
        "X-Note:\topaque {}\t",
        filename, filename));
    const fawkes::multipart_view view(body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());
    CHECK_EQ(it->name, "file");
    REQUIRE(it->filename.has_value());
    CHECK_EQ(*it->filename, filename);
    CHECK_EQ(it->data, "value");
    ++it;
    CHECK(it == view.end());
}

TEST_CASE("Skip invalid boundary candidates in preamble and ignore epilogue") {
    constexpr std::string_view body =
        "--boundary-suffix\r\n"
        "preamble --boundary\r\n"
        "--boundary\r\n"
        "Content-Disposition: form-data; name=\"field\"\r\n"
        "\r\n"
        "value\r\n"
        "--boundary--\r\n"
        "ignored epilogue\r\n"
        "--boundary\r\n"
        "not a part";
    const fawkes::multipart_view view(body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());
    CHECK_EQ(it->name, "field");
    CHECK_EQ(it->data, "value");
    ++it;
    CHECK(it == view.end());
}

TEST_CASE("Accept boundary padding and a closing boundary at EOF") {
    constexpr std::string_view endings[] = {
        "--boundary--",
        "--boundary--\r\n",
        "--boundary-- \t",
        "--boundary-- \t\r\nignored epilogue",
    };

    for (const auto ending : endings) {
        CAPTURE(ending);
        const auto body =
            fmt::format("--boundary \t\r\n{}\r\n\r\nvalue\r\n{}", field_header, ending);
        const fawkes::multipart_view view(body, "boundary");
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->name, "field");
        CHECK_EQ(it->data, "value");
        ++it;
        CHECK(it == view.end());
    }
}

TEST_CASE("Keep false boundary prefixes in part data") {
    constexpr std::string_view payloads[] = {
        "--boundary",
        "prefix--boundary\r\nvalue",
        "prefix\n--boundary\r\nvalue",
        "prefix\r\n--boundary-suffix\r\nvalue",
        "prefix\r\n--boundary--suffix\r\nvalue",
        "prefix\r\n--boundary \tjunk\r\nvalue",
        "prefix\r\n--boundary-\r\nvalue\r\n",
    };

    for (const auto payload : payloads) {
        CAPTURE(payload);
        const auto body = make_body(field_header, payload);
        const fawkes::multipart_view view(body, "boundary");
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->data, payload);
        ++it;
        CHECK(it == view.end());
    }
}

TEST_CASE("Missing or malformed opening boundaries throw on begin()") {
    constexpr std::string_view bodies[] = {
        "no boundary",
        "--other--\r\n",
        "prefix--boundary\r\n",
        "--boundary",
        "--boundary\nContent-Disposition: form-data; name=field\n\nvalue",
    };

    for (const auto body : bodies) {
        CAPTURE(body);
        const fawkes::multipart_view view(body, "boundary");
        CHECK_THROWS_AS(boost::ignore_unused(view.begin()), fawkes::multipart_parse_error);
    }
}

TEST_CASE("Unterminated part headers throw on begin()") {
    constexpr std::string_view bodies[] = {
        "--boundary\r\n",
        "--boundary\r\nContent-Disposition: form-data; name=field\r\n"
        "value\r\n--boundary--",
    };

    for (const auto body : bodies) {
        CAPTURE(body);
        const fawkes::multipart_view view(body, "boundary");
        CHECK_THROWS_AS(boost::ignore_unused(view.begin()), fawkes::multipart_parse_error);
    }
}

TEST_CASE("Missing or malformed following boundaries throw on begin()") {
    constexpr std::string_view endings[] = {
        "",
        "\r\n--other--\r\n",
        "\r\n--boundary",
        "\r\n--boundary--epilogue",
        "\r\n--boundary--\n",
    };

    for (const auto ending : endings) {
        CAPTURE(ending);
        const auto body = fmt::format("--boundary\r\n{}\r\n\r\nvalue{}", field_header, ending);
        const fawkes::multipart_view view(body, "boundary");
        CHECK_THROWS_AS(boost::ignore_unused(view.begin()), fawkes::multipart_parse_error);
    }
}

TEST_CASE("Reject forbidden header bytes before trimming whitespace") {
    constexpr std::byte invalid_bytes[] = {
        std::byte{0x00},
        std::byte{0x0A},
        std::byte{0x0B},
        std::byte{0x0C},
        std::byte{0x0D},
        std::byte{0x1F},
        std::byte{0x7F},
    };

    for (const auto byte : invalid_bytes) {
        CAPTURE(std::to_integer<unsigned int>(byte));
        const auto ch = std::to_integer<char>(byte);
        const auto body = make_body(fmt::format("{}\r\nX-Note: {}value{}", field_header, ch, ch));
        const fawkes::multipart_view view(body, "boundary");
        CHECK_THROWS_AS(boost::ignore_unused(view.begin()), fawkes::multipart_parse_error);
    }
}

TEST_CASE("Malformed subsequent parts throw when iteration advances") {
    constexpr std::string_view tails[] = {
        "Content-Type: text/plain\r\n\r\nsecond\r\n--boundary--",
        "Content-Disposition: form-data; name=second\r\n\r\ntruncated",
    };

    for (const auto tail : tails) {
        CAPTURE(tail);
        const auto body =
            fmt::format("--boundary\r\n{}\r\n\r\nfirst\r\n--boundary\r\n{}", field_header, tail);
        const fawkes::multipart_view view(body, "boundary");
        auto it = view.begin();
        REQUIRE(it != view.end());
        CHECK_EQ(it->name, "field");
        CHECK_EQ(it->data, "first");
        CHECK_THROWS_AS(++it, fawkes::multipart_parse_error);
    }
}

TEST_CASE("Iterator copies and repeated begin() calls have independent state") {
    STATIC_CHECK(std::input_iterator<fawkes::multipart_view::iterator>);
    STATIC_CHECK(std::sentinel_for<std::default_sentinel_t, fawkes::multipart_view::iterator>);
    STATIC_CHECK_FALSE(std::default_initializable<fawkes::multipart_view::iterator>);

    const fawkes::multipart_view view(two_parts_body, "boundary");
    auto it = view.begin();
    REQUIRE(it != view.end());
    auto copy = it;
    auto previous = it++;
    REQUIRE(it != view.end());
    CHECK_EQ(it->name, "second");
    CHECK_EQ(it->data, "two");
    REQUIRE(copy != view.end());
    CHECK_EQ(copy->name, "first");
    CHECK_EQ(copy->data, "one");
    REQUIRE(previous != view.end());
    CHECK_EQ(previous->name, "first");
    CHECK_EQ(previous->data, "one");

    ++it;
    CHECK(it == view.end());
    ++copy;
    REQUIRE(copy != view.end());
    CHECK_EQ(copy->name, "second");
    CHECK_EQ(copy->data, "two");
    ++copy;
    CHECK(copy == view.end());

    auto restarted = view.begin();
    REQUIRE(restarted != view.end());
    CHECK_EQ(restarted->name, "first");
    CHECK_EQ(restarted->data, "one");
    REQUIRE(previous != view.end());
    CHECK_EQ(previous->name, "first");
    CHECK_EQ(previous->data, "one");
}

TEST_CASE("Copied parts outlive temporary views and iterators") {
    STATIC_CHECK(std::ranges::borrowed_range<fawkes::multipart_view>);

    fawkes::form_part retained;
    {
        auto it = std::ranges::find(fawkes::multipart_view(two_parts_body, "boundary"),
                                    std::string_view("second"), &fawkes::form_part::name);
        STATIC_CHECK(std::same_as<decltype(it), fawkes::multipart_view::iterator>);
        REQUIRE(it != std::default_sentinel);
        CHECK_EQ(it->data, "two");
        retained = *it;
        ++it;
        CHECK(it == std::default_sentinel);
    }

    CHECK_EQ(retained.name, "second");
    REQUIRE(retained.filename.has_value());
    CHECK_EQ(*retained.filename, "second.txt");
    CHECK_EQ(retained.content_type, "text/plain");
    CHECK_EQ(retained.data, "two");
}

TEST_SUITE_END(); // Multipart View

} // namespace
