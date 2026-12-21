// Copyright 2023 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#include "fawkes/multipart.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <absl/strings/ascii.h>
#include <absl/strings/match.h>
#include <absl/strings/str_split.h>
#include <absl/strings/strip.h>
#include <boost/url/grammar.hpp>

namespace fawkes {

namespace urls = boost::urls;

namespace {

constexpr std::string_view crlf = "\r\n";
constexpr std::string_view dashes = "--";
constexpr std::string_view header_separator = "\r\n\r\n";
constexpr std::size_t max_boundary_length = 70;
constexpr auto token_chars =
    urls::grammar::lut_chars("!#$%&'*+-.^_`|~") + urls::grammar::alnum_chars;

void consume_ows(std::string_view& text) noexcept {
    const auto pos = text.find_first_not_of(" \t");
    text.remove_prefix(pos == std::string_view::npos ? text.size() : pos);
}

bool valid_boundary(std::string_view boundary) noexcept {
    return !boundary.empty() &&
           boundary.size() <= max_boundary_length &&
           !boundary.ends_with(' ');
}

// Allow HTAB and bytes >= SP, except DEL.
bool valid_header_value(std::string_view value) noexcept {
    return std::ranges::all_of(value, [](unsigned char ch) static noexcept {
        return ch == '\t' || (ch >= 0x20 && ch != 0x7F);
    });
}

// Throws `multipart_parse_error` if `text` is malformed.
std::string_view consume_token(std::string_view& text) {
    if (text.empty()) {
        throw multipart_parse_error("expected a multipart header token");
    }

    const auto* ptr =
        urls::grammar::find_if_not(text.data(), text.data() + text.size(), token_chars);
    const auto size = static_cast<std::size_t>(ptr - text.data());
    if (size == 0) {
        throw multipart_parse_error("expected a multipart header token");
    }

    const auto token = text.substr(0, size);
    text.remove_prefix(size);
    return token;
}

// Throws `multipart_parse_error` if `text` is malformed.
std::string_view consume_parameter_value(std::string_view& text) {
    if (!absl::ConsumePrefix(&text, "\"")) {
        return consume_token(text);
    }

    // Preserve the wire representation so every value remains a string_view.
    // Escaped quotes must not terminate a quoted value.
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (text[pos] == '"') {
            auto value = text.substr(0, pos);
            text.remove_prefix(pos + 1);
            return value;
        }
        if (text[pos] == '\\') {
            ++pos;
            if (pos == text.size()) {
                break;
            }
        }
        ++pos;
    }

    throw multipart_parse_error("unterminated multipart parameter value");
}

// Consumes `name=value` after the caller skips the leading `;` and whitespace,
// returning the name and value with outer quotes removed and escapes preserved.
// Throws `multipart_parse_error` if `text` is malformed.
std::pair<std::string_view, std::string_view> consume_parameter(std::string_view& text) {
    const auto name = consume_token(text);
    consume_ows(text);
    if (!absl::ConsumePrefix(&text, "=")) {
        throw multipart_parse_error("missing multipart parameter value");
    }
    consume_ows(text);
    const auto value = consume_parameter_value(text);
    consume_ows(text);
    return {name, value};
}

// Throws `multipart_parse_error` if `value` is malformed.
void read_content_disposition(std::string_view value, form_part& part) {
    if (!absl::EqualsIgnoreCase(consume_token(value), "form-data")) {
        throw multipart_parse_error("multipart disposition must be form-data");
    }

    bool has_name = false;
    consume_ows(value);
    while (!value.empty()) {
        if (!absl::ConsumePrefix(&value, ";")) {
            throw multipart_parse_error("invalid multipart disposition parameter");
        }

        consume_ows(value);
        const auto [name, parameter] = consume_parameter(value);
        if (absl::EqualsIgnoreCase(name, "name")) {
            if (has_name) {
                throw multipart_parse_error("duplicate multipart name parameter");
            }
            part.name = parameter;
            has_name = true;
        } else if (absl::EqualsIgnoreCase(name, "filename")) {
            if (part.filename.has_value()) {
                throw multipart_parse_error("duplicate multipart filename parameter");
            }
            part.filename.emplace(parameter);
        }
    }

    if (!has_name) {
        throw multipart_parse_error("missing multipart name parameter");
    }
}

// Throws `multipart_parse_error` if `headers` is malformed.
form_part read_headers(std::string_view headers) {
    form_part part;
    bool has_disposition = false;
    bool has_content_type = false;

    // Header `Content-Disposition` is mandatory, but `Content-Type` is optional,
    // and both of them must appear at most once.
    // RFC 7578 also requires ignoring other part headers.
    for (const std::string_view line : absl::StrSplit(headers, crlf)) {
        const auto colon_pos = line.find(':');
        if (colon_pos == std::string_view::npos) {
            throw multipart_parse_error("malformed multipart header");
        }

        const auto name = line.substr(0, colon_pos);
        if (name.empty() || !std::ranges::all_of(name, token_chars)) {
            throw multipart_parse_error("invalid multipart header name");
        }

        const auto raw_value = line.substr(colon_pos + 1);
        if (!valid_header_value(raw_value)) {
            throw multipart_parse_error("invalid multipart header value");
        }

        const auto value = absl::StripAsciiWhitespace(raw_value);

        if (absl::EqualsIgnoreCase(name, "Content-Disposition")) {
            if (has_disposition) {
                throw multipart_parse_error("duplicate multipart disposition header");
            }
            read_content_disposition(value, part);
            has_disposition = true;
        } else if (absl::EqualsIgnoreCase(name, "Content-Type")) {
            if (has_content_type) {
                throw multipart_parse_error("duplicate multipart content type header");
            }
            if (value.empty()) {
                throw multipart_parse_error("empty multipart content type header");
            }
            part.content_type = value;
            has_content_type = true;
        }
    }

    if (!has_disposition) {
        throw multipart_parse_error("missing multipart disposition header");
    }

    return part;
}

} // namespace

// Beast's `http::param_list` can silently truncate malformed parameter lists,
// so we're better to parse manually.
std::string parse_multipart_boundary(std::string_view content_type) {
    if (!valid_header_value(content_type)) {
        throw multipart_boundary_parse_error("invalid header value");
    }

    const auto sep_pos = content_type.find(';');
    if (!absl::EqualsIgnoreCase(absl::StripAsciiWhitespace(content_type.substr(0, sep_pos)),
                                "multipart/form-data")) {
        throw multipart_boundary_parse_error("expected multipart/form-data");
    }

    auto params = content_type.substr(std::min(sep_pos, content_type.size()));
    std::optional<std::string_view> boundary;
    try {
        while (absl::ConsumePrefix(&params, ";")) {
            consume_ows(params);
            // HTTP media types allow empty parameter entries.
            if (params.empty() || params.starts_with(';')) {
                continue;
            }
            const auto [name, value] = consume_parameter(params);
            if (!absl::EqualsIgnoreCase(name, "boundary")) {
                continue;
            }
            if (boundary.has_value()) {
                throw multipart_boundary_parse_error("duplicate multipart boundary");
            }
            boundary = value;
        }
    } catch (const multipart_parse_error&) {
        throw multipart_boundary_parse_error("invalid boundary parameter");
    }

    if (!params.empty()) {
        throw multipart_boundary_parse_error("missing boundary parameter");
    }

    if (!boundary.has_value()) {
        throw multipart_boundary_parse_error("missing multipart boundary");
    }

    const auto encoded = *boundary;
    if (encoded.size() > 2 * max_boundary_length) {
        throw multipart_boundary_parse_error("oversized encoded multipart boundary");
    }

    // Decoding quoted pairs can join non-adjacent bytes from the input.
    std::string decoded;
    decoded.reserve(encoded.size());
    for (std::size_t pos = 0; pos < encoded.size(); ++pos) {
        if (encoded[pos] == '\\') {
            // `consume_parameter_value` already verified that another byte follows the escape.
            ++pos;
        }
        decoded.push_back(encoded[pos]);
    }

    if (!valid_boundary(decoded)) {
        throw multipart_boundary_parse_error("invalid multipart boundary");
    }

    return decoded;
}

//
// multipart_iterator
//

multipart_view::multipart_iterator::multipart_iterator(std::string_view body,
                                                       std::string_view boundary)
    : remaining_(body),
      boundary_(boundary) {
    advance();
}

multipart_view::iterator& multipart_view::multipart_iterator::operator++() {
    assert(state_ != scan_state::end);
    advance();
    return *this;
}

void multipart_view::multipart_iterator::advance() {
    if (state_ == scan_state::last) {
        current_ = {};
        remaining_ = {};
        state_ = scan_state::end;
        return;
    }

    auto input = remaining_;
    if (state_ == scan_state::initial) {
        if (input.empty()) {
            state_ = scan_state::end;
            return;
        }

        const auto first = first_boundary_line(input);
        if (!first.has_value()) {
            throw multipart_parse_error("missing opening multipart boundary");
        }

        // Some clients, such as Chrome, serialize an empty form body as
        // a standalone closing boundary, which is widely accepted as a zero-part multipart body.
        if (first->closing) {
            remaining_ = {};
            state_ = scan_state::end;
            return;
        }

        input.remove_prefix(first->match_end);
    }

    const auto hdr_sep_pos = input.find(header_separator);
    if (hdr_sep_pos == std::string_view::npos) {
        throw multipart_parse_error("missing multipart header terminator");
    }
    auto part = read_headers(input.substr(0, hdr_sep_pos));
    input.remove_prefix(hdr_sep_pos + header_separator.size());

    const auto next = next_boundary_line(input);
    if (!next.has_value()) {
        throw multipart_parse_error("missing next multipart boundary");
    }
    // The CRLF before the delimiter belongs to the delimiter, not the data.
    part.data = input.substr(0, next->match_start - crlf.size());
    current_ = part;
    remaining_ = input.substr(next->match_end);
    state_ = next->closing ? scan_state::last : scan_state::scanning;
}

// Match a complete boundary line, including optional transport padding.
// A closing boundary may end at EOF or be followed by CRLF and an epilogue.
auto multipart_view::multipart_iterator::match_boundary_line(std::string_view body,
                                                             std::size_t pos) const
    -> std::optional<boundary_line_match> {
    auto to_match = body.substr(pos);
    if (!absl::ConsumePrefix(&to_match, dashes) || !absl::ConsumePrefix(&to_match, boundary_)) {
        return std::nullopt;
    }

    const bool closing = absl::ConsumePrefix(&to_match, dashes);
    consume_ows(to_match);

    // RFC 2046 allows a closing boundary to end at EOF without a trailing CRLF,
    // provided no epilogue is present.
    if (closing && to_match.empty()) {
        return std::make_optional<boundary_line_match>(pos, body.size(), true);
    }

    if (!absl::ConsumePrefix(&to_match, crlf)) {
        return std::nullopt;
    }

    return std::make_optional<boundary_line_match>(pos, body.size() - to_match.size(), closing);
}

auto multipart_view::multipart_iterator::next_boundary_line(std::string_view body) const
    -> std::optional<boundary_line_match> {
    std::size_t pos = 0;
    while ((pos = body.find("\r\n--", pos)) != std::string_view::npos) {
        auto match = match_boundary_line(body, pos + crlf.size());
        if (match.has_value()) {
            return match;
        }
        // A boundary prefix followed by other bytes is still part of the data.
        pos += crlf.size();
    }
    return std::nullopt;
}

// Skip any preamble before the first boundary (RFC 2046)
auto multipart_view::multipart_iterator::first_boundary_line(std::string_view body) const
    -> std::optional<boundary_line_match> {
    // Normally no preamble is present, so avoid searching the body.
    if (auto first = match_boundary_line(body, 0); first.has_value()) {
        return first;
    }
    return next_boundary_line(body);
}

//
// multipart_view
//

multipart_view::multipart_view(std::string_view body, std::string_view boundary)
    : body_(body),
      boundary_(boundary) {
    if (!valid_boundary(boundary_)) {
        throw multipart_parse_error("invalid multipart boundary");
    }
}

} // namespace fawkes
