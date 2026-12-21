// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#include "fawkes/error_response_writer.hpp"

#include <string_view>
#include <variant>

#include <absl/functional/overload.h>
#include <boost/json/object.hpp>
#include <boost/json/serialize.hpp>

#include "fawkes/response.hpp"

namespace fawkes {

namespace json = boost::json;

using errors::request_rejected;
using errors::route_not_found;
using errors::unexpected_error;
using errors::user_handler_error;

namespace {

json::object make_error_body(std::string_view message) {
    return json::object{{"error", json::object{{"message", message}}}};
}

} // namespace

// static
void error_response_writer::default_write(const error_case& error, response& resp) {
    const auto overloaded = absl::Overload{
        [&resp](const request_rejected& err) {
            const auto body = make_error_body(err.message);
            resp.json(err.status, json::serialize(body));
        },
        [&resp](const route_not_found& err) {
            const auto body = make_error_body(err.message);
            resp.json(route_not_found::status, json::serialize(body));
        },
        [&resp](const user_handler_error& err) {
            auto body = make_error_body(err.message);
            if (err.code.has_value()) {
                body.at("error").as_object().emplace("code", *err.code);
            }
            resp.json(err.status, json::serialize(body));
        },
        [&resp](const unexpected_error& err) {
            const auto body = make_error_body(err.message);
            resp.json(unexpected_error::status, json::serialize(body));
        }};
    std::visit(overloaded, error);
}

} // namespace fawkes
