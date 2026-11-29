// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#include "fawkes/response.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#include <doctest/doctest.h>

#include "test_utils/doctest_static_assert.hpp"

namespace {

namespace http = boost::beast::http;

struct json_payload {
    std::string body;
    std::int32_t* calls;
};

std::string to_json_string(const json_payload& value) {
    ++*value.calls;
    return value.body;
}

struct throwing_payload {
    friend std::string to_json_string(const throwing_payload& /*value*/) {
        throw std::runtime_error("serialization failed");
    }
};

struct borrowed_payload {
    friend std::string_view to_json_string(const borrowed_payload& /*value*/) {
        return "{}";
    }
};

struct string_like_payload {
    // The implicit conversion is the overload constraint being tested.
    // NOLINTNEXTLINE(google-explicit-constructor)
    operator std::string_view() const {
        return R"({"raw":true})";
    }

    friend std::string to_json_string(const string_like_payload& /*value*/) {
        throw std::runtime_error("string-like values must stay raw");
    }
};

TEST_SUITE_BEGIN("HTTP Response/JSON");

TEST_CASE("JSON serialization constraints accept only supported object types") {
    STATIC_CHECK(fawkes::json_serializable<json_payload>);
    STATIC_CHECK(fawkes::json_serializable<throwing_payload>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<borrowed_payload>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<std::int32_t>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<std::string>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<const std::string>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<std::string_view>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<const char*>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<char*>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<char[3]>);
    STATIC_CHECK_FALSE(fawkes::json_serializable<string_like_payload>);
}

TEST_CASE("ADL serialization writes JSON once and sets response metadata") {
    std::int32_t calls = 0;
    const json_payload payload{.body = R"({"message":"example"})",
                               .calls = &calls};
    fawkes::response resp;
    resp.json(http::status::bad_request, payload);
    CHECK_EQ(calls, 1);
    CHECK_EQ(resp.status(), http::status::bad_request);
    CHECK_EQ(resp.header()[http::field::content_type], "application/json");
    CHECK_EQ(resp.body(), payload.body);
}

TEST_CASE("A serializer exception preserves the existing response") {
    fawkes::response resp;
    resp.text(http::status::accepted, std::string_view{"existing body"});
    CHECK_THROWS_WITH_AS(resp.json(http::status::bad_request, throwing_payload{}),
                         "serialization failed",
                         std::runtime_error);
    CHECK_EQ(resp.status(), http::status::accepted);
    CHECK_EQ(resp.header()[http::field::content_type], "text/plain");
    CHECK_EQ(resp.body(), "existing body");
}

TEST_CASE("String inputs preserve their encoded JSON") {
    fawkes::response resp;
    const std::string raw = R"({"raw":true})";
    resp.json(http::status::ok, raw);
    CHECK_EQ(resp.body(), raw);
    resp.json(http::status::ok, std::string{raw});
    CHECK_EQ(resp.body(), raw);
    resp.json(http::status::ok, std::string_view{raw});
    CHECK_EQ(resp.body(), raw);
}

TEST_CASE("String-like inputs use the raw JSON overload") {
    fawkes::response resp;
    resp.json(http::status::ok, string_like_payload{});
    CHECK_EQ(resp.body(), R"({"raw":true})");
}

TEST_SUITE_END(); // HTTP Response/JSON

} // namespace
