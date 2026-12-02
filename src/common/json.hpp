#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace videsk::json {

struct Value;
using Object = std::map<std::string, Value>;
using Array = std::vector<Value>;

struct Value {
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Storage data{nullptr};

    Value() = default;
    Value(std::nullptr_t) : data(nullptr) {}
    Value(bool b) : data(b) {}
    Value(int i) : data(static_cast<double>(i)) {}
    Value(uint32_t u) : data(static_cast<double>(u)) {}
    Value(uint64_t u) : data(static_cast<double>(u)) {}
    Value(double d) : data(d) {}
    Value(const char* s) : data(std::string(s ? s : "")) {}
    Value(std::string s) : data(std::move(s)) {}
    Value(Array a) : data(std::move(a)) {}
    Value(Object o) : data(std::move(o)) {}

    bool IsNull() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool IsBool() const { return std::holds_alternative<bool>(data); }
    bool IsNumber() const { return std::holds_alternative<double>(data); }
    bool IsString() const { return std::holds_alternative<std::string>(data); }
    bool IsArray() const { return std::holds_alternative<Array>(data); }
    bool IsObject() const { return std::holds_alternative<Object>(data); }

    bool AsBool(bool def = false) const { return IsBool() ? std::get<bool>(data) : def; }
    double AsDouble(double def = 0.0) const { return IsNumber() ? std::get<double>(data) : def; }
    int64_t AsInt64(int64_t def = 0) const { return IsNumber() ? static_cast<int64_t>(std::get<double>(data)) : def; }
    uint32_t AsUInt32(uint32_t def = 0) const {
        if (!IsNumber()) return def;
        double d = std::get<double>(data);
        return d < 0.0 ? 0u : static_cast<uint32_t>(d);
    }
    uint64_t AsUInt64(uint64_t def = 0) const {
        if (!IsNumber()) return def;
        double d = std::get<double>(data);
        return d < 0.0 ? 0ull : static_cast<uint64_t>(d);
    }
    std::string AsString(const std::string& def = {}) const {
        return IsString() ? std::get<std::string>(data) : def;
    }
    const Array* AsArray() const { return IsArray() ? &std::get<Array>(data) : nullptr; }
    const Object* AsObject() const { return IsObject() ? &std::get<Object>(data) : nullptr; }

    const Value* Get(const std::string& key) const {
        const auto* obj = AsObject();
        if (!obj) return nullptr;
        auto it = obj->find(key);
        return it == obj->end() ? nullptr : &it->second;
    }
};

inline void EscapeString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

inline void DumpImpl(const Value& v, std::string& out, int indent, int depth) {
    if (v.IsNull()) {
        out += "null";
    } else if (v.IsBool()) {
        out += v.AsBool() ? "true" : "false";
    } else if (v.IsNumber()) {
        double d = v.AsDouble();
        char buf[64];
        if (d >= -9007199254740992.0 && d <= 9007199254740992.0 && static_cast<double>(static_cast<int64_t>(d)) == d) {
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(static_cast<int64_t>(d)));
        } else {
            std::snprintf(buf, sizeof(buf), "%.6g", d);
        }
        out += buf;
    } else if (v.IsString()) {
        EscapeString(v.AsString(), out);
    } else if (const auto* arr = v.AsArray()) {
        if (arr->empty()) {
            out += "[]";
            return;
        }
        out.push_back('[');
        for (size_t i = 0; i < arr->size(); ++i) {
            if (i > 0) out.push_back(',');
            if (indent > 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((depth + 1) * indent), ' ');
            }
            DumpImpl((*arr)[i], out, indent, depth + 1);
        }
        if (indent > 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(depth * indent), ' ');
        }
        out.push_back(']');
    } else if (const auto* obj = v.AsObject()) {
        if (obj->empty()) {
            out += "{}";
            return;
        }
        out.push_back('{');
        size_t idx = 0;
        for (const auto& [k, val] : *obj) {
            if (idx++ > 0) out.push_back(',');
            if (indent > 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((depth + 1) * indent), ' ');
            }
            EscapeString(k, out);
            out.push_back(':');
            if (indent > 0) out.push_back(' ');
            DumpImpl(val, out, indent, depth + 1);
        }
        if (indent > 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(depth * indent), ' ');
        }
        out.push_back('}');
    }
}

inline std::string Dump(const Value& v, int indent = 0) {
    std::string out;
    DumpImpl(v, out, indent, 0);
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& src) : src_(src) {}

    bool Parse(Value& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return pos_ == src_.size();
    }

private:
    const std::string& src_;
    size_t pos_ = 0;

    void SkipWs() {
        while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool Consume(char c) {
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseValue(Value& out) {
        SkipWs();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == '{') return ParseObject(out);
        if (c == '[') return ParseArray(out);
        if (c == '"') {
            std::string s;
            if (!ParseString(s)) return false;
            out = Value(std::move(s));
            return true;
        }
        if (c == 't' && src_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = Value(true);
            return true;
        }
        if (c == 'f' && src_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = Value(false);
            return true;
        }
        if (c == 'n' && src_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = Value(nullptr);
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return ParseNumber(out);
        }
        return false;
    }

    bool ParseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char esc = src_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > src_.size()) return false;
                        uint32_t cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = src_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                            else return false;
                        }
                        if (cp <= 0x7F) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp <= 0x7FF) {
                            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(Value& out) {
        const char* start = src_.c_str() + pos_;
        char* end = nullptr;
        double d = std::strtod(start, &end);
        if (end == start) return false;
        pos_ = static_cast<size_t>(end - src_.c_str());
        out = Value(d);
        return true;
    }

    bool ParseArray(Value& out) {
        if (!Consume('[')) return false;
        Array arr;
        if (Consume(']')) {
            out = Value(std::move(arr));
            return true;
        }
        while (true) {
            Value elem;
            if (!ParseValue(elem)) return false;
            arr.push_back(std::move(elem));
            if (Consume(']')) {
                out = Value(std::move(arr));
                return true;
            }
            if (!Consume(',')) return false;
        }
    }

    bool ParseObject(Value& out) {
        if (!Consume('{')) return false;
        Object obj;
        if (Consume('}')) {
            out = Value(std::move(obj));
            return true;
        }
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            if (!Consume(':')) return false;
            Value val;
            if (!ParseValue(val)) return false;
            obj[std::move(key)] = std::move(val);
            if (Consume('}')) {
                out = Value(std::move(obj));
                return true;
            }
            if (!Consume(',')) return false;
        }
    }
};

inline bool Parse(const std::string& src, Value& out) {
    Parser p(src);
    return p.Parse(out);
}

} // namespace videsk::json
