// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file json_util.hpp
 * @brief Lightweight zero-dependency JSON serialization helpers for ego-cli and MCAP metadata.
 */

#pragma once

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace roboparty::ego::json {

/**
 * @brief Escape and double-quote a UTF-8/ASCII string as a JSON string literal.
 * @param input Raw unescaped string.
 * @return Valid JSON string token including surrounding double quotes.
 * @note Pure function with no side effects.
 */
inline std::string escape(const std::string& input) {
    std::ostringstream oss;
    oss << '"';
    for (unsigned char c : input) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b"; break;
            case '\f': oss << "\\f"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (c < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<int>(c) << std::dec;
                } else {
                    oss << static_cast<char>(c);
                }
        }
    }
    oss << '"';
    return oss.str();
}

/**
 * @brief Alias of escape() that wraps a string in JSON double quotes.
 * @param input Raw string to quote.
 * @return Escaped JSON string literal.
 * @note Pure function with no side effects.
 */
inline std::string quote(const std::string& input) {
    return escape(input);
}

/**
 * @brief Format a boolean value as JSON ("true" or "false").
 * @param value Boolean input.
 * @return JSON boolean literal string ("true" or "false").
 * @note Pure function with no side effects.
 */
inline std::string boolean(bool value) {
    return value ? "true" : "false";
}

/**
 * @brief Format a signed 64-bit integer as a JSON number token.
 * @param value Signed 64-bit integer.
 * @return Decimal string representation.
 * @note Pure function with no side effects.
 */
inline std::string number(int64_t value) {
    return std::to_string(value);
}

/**
 * @brief Format an unsigned 64-bit integer as a JSON number token.
 * @param value Unsigned 64-bit integer.
 * @return Decimal string representation.
 * @note Pure function with no side effects.
 */
inline std::string number(uint64_t value) {
    return std::to_string(value);
}

/**
 * @brief Format a floating-point number with two decimal places for JSON output.
 * @param value Floating-point value.
 * @return Fixed-precision decimal string, or "0" when @p value is NaN or infinite.
 * @note Pure function with no side effects.
 */
inline std::string number(double value) {
    if (!std::isfinite(value)) {
        return "0";
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << value;
    return oss.str();
}

/**
 * @brief Deterministic key-order JSON object builder.
 * @note Preserves exact field insertion order for reproducible cross-platform output.
 */
class ObjectBuilder {
public:
    /**
     * @brief Append a string key-value field.
     * @param key Unescaped field name.
     * @param val Unescaped string value.
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& field(const std::string& key, const std::string& val) {
        entries_.emplace_back(key, escape(val));
        return *this;
    }

    /**
     * @brief Append a C-string key-value field (null treated as empty string).
     * @param key Unescaped field name.
     * @param val Null-terminated C string or nullptr.
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& field(const std::string& key, const char* val) {
        entries_.emplace_back(key, escape(val ? std::string(val) : std::string()));
        return *this;
    }

    /**
     * @brief Append a boolean field.
     * @param key Unescaped field name.
     * @param val Boolean value.
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& fieldBool(const std::string& key, bool val) {
        entries_.emplace_back(key, boolean(val));
        return *this;
    }

    /**
     * @brief Append a signed integer field.
     * @param key Unescaped field name.
     * @param val Signed 64-bit integer value.
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& fieldInt(const std::string& key, int64_t val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    /**
     * @brief Append an unsigned integer field.
     * @param key Unescaped field name.
     * @param val Unsigned 64-bit integer value.
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& fieldUint(const std::string& key, uint64_t val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    /**
     * @brief Append a floating-point field.
     * @param key Unescaped field name.
     * @param val Floating-point value (non-finite encoded as 0).
     * @return Reference to this builder for chaining.
     * @note Mutates internal field list.
     */
    ObjectBuilder& fieldDouble(const std::string& key, double val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    /**
     * @brief Append a pre-serialized JSON value without additional escaping.
     * @param key Unescaped field name.
     * @param raw_json Pre-formatted valid JSON fragment (object, array, or literal).
     * @return Reference to this builder for chaining.
     * @note Caller is responsible for ensuring @p raw_json is valid JSON.
     */
    ObjectBuilder& fieldRaw(const std::string& key, const std::string& raw_json) {
        entries_.emplace_back(key, raw_json);
        return *this;
    }

    /**
     * @brief Serialize accumulated fields into a compact JSON object string.
     * @return JSON string enclosed in '{' and '}'.
     * @note Const operation; does not modify internal state.
     */
    std::string build() const {
        std::ostringstream oss;
        oss << '{';
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (i > 0) {
                oss << ',';
            }
            oss << escape(entries_[i].first) << ':' << entries_[i].second;
        }
        oss << '}';
        return oss.str();
    }

private:
    std::vector<std::pair<std::string, std::string>> entries_;
};

/**
 * @brief Deterministic JSON array builder.
 */
class ArrayBuilder {
public:
    /**
     * @brief Append an escaped string element to the array.
     * @param val Unescaped string element.
     * @return Reference to this builder for chaining.
     * @note Mutates internal element list.
     */
    ArrayBuilder& addString(const std::string& val) {
        items_.push_back(escape(val));
        return *this;
    }

    /**
     * @brief Append a pre-serialized JSON element without additional escaping.
     * @param raw_json Pre-formatted valid JSON fragment.
     * @return Reference to this builder for chaining.
     * @note Caller is responsible for ensuring @p raw_json is valid JSON.
     */
    ArrayBuilder& addRaw(const std::string& raw_json) {
        items_.push_back(raw_json);
        return *this;
    }

    /**
     * @brief Serialize accumulated elements into a compact JSON array string.
     * @return JSON string enclosed in '[' and ']'.
     * @note Const operation; does not modify internal state.
     */
    std::string build() const {
        std::ostringstream oss;
        oss << '[';
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i > 0) {
                oss << ',';
            }
            oss << items_[i];
        }
        oss << ']';
        return oss.str();
    }

private:
    std::vector<std::string> items_;
};

} // namespace roboparty::ego::json
