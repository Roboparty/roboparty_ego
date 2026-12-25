#pragma once

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace roboparty::ego::json {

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

inline std::string quote(const std::string& input) {
    return escape(input);
}

inline std::string boolean(bool value) {
    return value ? "true" : "false";
}

inline std::string number(int64_t value) {
    return std::to_string(value);
}

inline std::string number(uint64_t value) {
    return std::to_string(value);
}

inline std::string number(double value) {
    if (!std::isfinite(value)) {
        return "0";
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << value;
    return oss.str();
}

class ObjectBuilder {
public:
    ObjectBuilder& field(const std::string& key, const std::string& val) {
        entries_.emplace_back(key, escape(val));
        return *this;
    }

    ObjectBuilder& field(const std::string& key, const char* val) {
        entries_.emplace_back(key, escape(val ? std::string(val) : std::string()));
        return *this;
    }

    ObjectBuilder& fieldBool(const std::string& key, bool val) {
        entries_.emplace_back(key, boolean(val));
        return *this;
    }

    ObjectBuilder& fieldInt(const std::string& key, int64_t val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    ObjectBuilder& fieldUint(const std::string& key, uint64_t val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    ObjectBuilder& fieldDouble(const std::string& key, double val) {
        entries_.emplace_back(key, number(val));
        return *this;
    }

    ObjectBuilder& fieldRaw(const std::string& key, const std::string& raw_json) {
        entries_.emplace_back(key, raw_json);
        return *this;
    }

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

class ArrayBuilder {
public:
    ArrayBuilder& addString(const std::string& val) {
        items_.push_back(escape(val));
        return *this;
    }

    ArrayBuilder& addRaw(const std::string& raw_json) {
        items_.push_back(raw_json);
        return *this;
    }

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
