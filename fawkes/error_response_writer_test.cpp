// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <boost/beast/http/field.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/json/parse.hpp>
#include <doctest/doctest.h>

#include "fawkes/error_response_writer.hpp"
#include "fawkes/response.hpp"

namespace {

namespace http = boost::beast::http;
namespace json = boost::json;

constexpr fawkes::errors::request_rejected rejection{
    .status = http::status::bad_request, .message = "Invalid request"};

void write_override(const fawkes::error_case& /*ec*/, fawkes::response& resp) {
    resp.text(http::status::bad_request, std::string_view{"custom rejection"});
}

TEST_CASE("Reset restores the default JSON writer after an override") {
    fawkes::error_response_writer writer;
    writer.set_writer(write_override);
    fawkes::response resp;
    writer(rejection, resp);
    CHECK_EQ(resp.header()[http::field::content_type], "text/plain");
    CHECK_EQ(resp.body(), "custom rejection");

    writer.reset();
    writer(rejection, resp);
    CHECK_EQ(resp.status(), http::status::bad_request);
    CHECK_EQ(resp.header()[http::field::content_type], "application/json");
    CHECK_EQ(json::parse(resp.body()), json::parse(R"({"error":{"message":"Invalid request"}})"));
}

TEST_CASE("Rejecting an empty writer preserves the installed override") {
    fawkes::error_response_writer writer;
    writer.set_writer(write_override);

    SUBCASE("empty function wrapper") {
        REQUIRE_THROWS_AS(writer.set_writer({}), std::invalid_argument);
    }

    SUBCASE("null function pointer") {
        const decltype(&write_override) null_writer = nullptr;
        REQUIRE_THROWS_AS(writer.set_writer(null_writer), std::invalid_argument);
    }

    fawkes::response resp;
    writer(rejection, resp);
    CHECK_EQ(resp.status(), http::status::bad_request);
    CHECK_EQ(resp.body(), "custom rejection");
}

TEST_CASE("Moving a writer transfers its move-only override") {
    fawkes::error_response_writer source;
    source.set_writer([message = std::make_unique<std::string_view>("move-only rejection")](
                          const fawkes::error_case&, fawkes::response& resp) {
        resp.text(http::status::bad_request, *message);
    });

    const fawkes::error_response_writer writer(std::move(source));
    fawkes::response resp;
    writer(rejection, resp);
    CHECK_EQ(resp.status(), http::status::bad_request);
    CHECK_EQ(resp.body(), "move-only rejection");
}

} // namespace
