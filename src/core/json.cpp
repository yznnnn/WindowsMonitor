#include "core/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace wm {
namespace {

constexpr int kMaxDepth = 64;

void AppendWideToUtf8(std::wstring_view text, std::string& out) {
    for (const wchar_t character : text) {
        unsigned long code = static_cast<unsigned long>(character);
        if (code >= 0xD800 && code <= 0xDBFF) {
            // Unpaired high surrogate: emit U+FFFD instead of invalid UTF-8.
            code = 0xFFFD;
        } else if (code >= 0xDC00 && code <= 0xDFFF) {
            code = 0xFFFD;
        }
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }
}

bool AppendUtf8BytesToWide(const std::string& text, std::size_t& index, std::wstring& out) {
    const auto byte = [&](std::size_t offset) -> unsigned int {
        return static_cast<unsigned int>(static_cast<unsigned char>(text[offset]));
    };
    const unsigned int lead = byte(index);
    unsigned long code = 0;
    std::size_t extra = 0;
    if (lead < 0x80) {
        code = lead;
        extra = 0;
    } else if ((lead & 0xE0) == 0xC0) {
        code = lead & 0x1F;
        extra = 1;
    } else if ((lead & 0xF0) == 0xE0) {
        code = lead & 0x0F;
        extra = 2;
    } else if ((lead & 0xF8) == 0xF0) {
        code = lead & 0x07;
        extra = 3;
    } else {
        out.push_back(static_cast<wchar_t>(0xFFFD));
        ++index;
        return true;
    }
    if (index + extra >= text.size()) {
        out.push_back(static_cast<wchar_t>(0xFFFD));
        index = text.size();
        return true;
    }
    for (std::size_t i = 1; i <= extra; ++i) {
        const unsigned int next = byte(index + i);
        if ((next & 0xC0) != 0x80) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            index += i;
            return true;
        }
        code = (code << 6) | (next & 0x3F);
    }
    index += extra + 1;
    constexpr unsigned long kMinCode[] = {0, 0x80, 0x800, 0x10000};
    if (code < kMinCode[extra] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
        out.push_back(static_cast<wchar_t>(0xFFFD));
        return true;
    }
    if (code <= 0xFFFF) {
        out.push_back(static_cast<wchar_t>(code));
    } else {
        code -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (code >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (code & 0x3FF)));
    }
    return true;
}

void AppendEscapedString(std::wstring_view text, std::string& out) {
    out.push_back('"');
    for (const wchar_t character : text) {
        const unsigned long code = static_cast<unsigned long>(character);
        switch (character) {
            case L'"':
                out += "\\\"";
                break;
            case L'\\':
                out += "\\\\";
                break;
            case L'\b':
                out += "\\b";
                break;
            case L'\f':
                out += "\\f";
                break;
            case L'\n':
                out += "\\n";
                break;
            case L'\r':
                out += "\\r";
                break;
            case L'\t':
                out += "\\t";
                break;
            default:
                if (code < 0x20) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(code >> 4) & 0xF]);
                    out.push_back(kHex[code & 0xF]);
                } else {
                    AppendWideToUtf8(std::wstring_view(&character, 1), out);
                }
                break;
        }
    }
    out.push_back('"');
}

void SerializeValue(const JsonValue& value, bool pretty, int depth, std::string& out) {
    const auto indent = [&](int level) {
        if (pretty) {
            out.append(static_cast<std::size_t>(level) * 2, ' ');
        }
    };
    switch (value.type()) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += value.AsBool() ? "true" : "false";
            break;
        case JsonValue::Type::Number: {
            const double number = value.AsNumber();
            if (!std::isfinite(number)) {
                out += "null";
            } else if (number == std::floor(number) && std::fabs(number) < 1e15) {
                out += std::to_string(static_cast<long long>(number));
            } else {
                char buffer[64]{};
                std::snprintf(buffer, sizeof(buffer), "%.17g", number);
                out += buffer;
            }
            break;
        }
        case JsonValue::Type::String:
            AppendEscapedString(value.AsString(), out);
            break;
        case JsonValue::Type::Array: {
            const auto& items = value.Items();
            if (items.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i != 0) {
                    out.push_back(',');
                }
                if (pretty) {
                    out.push_back('\n');
                    indent(depth + 1);
                }
                SerializeValue(items[i], pretty, depth + 1, out);
            }
            if (pretty) {
                out.push_back('\n');
                indent(depth);
            }
            out.push_back(']');
            break;
        }
        case JsonValue::Type::Object: {
            const auto& members = value.Members();
            if (members.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (std::size_t i = 0; i < members.size(); ++i) {
                if (i != 0) {
                    out.push_back(',');
                }
                if (pretty) {
                    out.push_back('\n');
                    indent(depth + 1);
                }
                AppendEscapedString(members[i].first, out);
                out.push_back(':');
                if (pretty) {
                    out.push_back(' ');
                }
                SerializeValue(members[i].second, pretty, depth + 1, out);
            }
            if (pretty) {
                out.push_back('\n');
                indent(depth);
            }
            out.push_back('}');
            break;
        }
    }
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    bool Parse(JsonValue& out) {
        SkipWhitespace();
        if (!ParseValue(out, 0)) {
            return false;
        }
        SkipWhitespace();
        return index_ == text_.size();
    }

private:
    void SkipWhitespace() {
        while (index_ < text_.size()) {
            const char c = text_[index_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++index_;
            } else {
                break;
            }
        }
    }

    bool Literal(const char* text) {
        const std::size_t length = std::char_traits<char>::length(text);
        if (text_.compare(index_, length, text) != 0) {
            return false;
        }
        index_ += length;
        return true;
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxDepth || index_ >= text_.size()) {
            return false;
        }
        const char c = text_[index_];
        switch (c) {
            case '{':
                return ParseObject(out, depth);
            case '[':
                return ParseArray(out, depth);
            case '"': {
                std::wstring value;
                if (!ParseString(value)) {
                    return false;
                }
                out = JsonValue::MakeString(std::move(value));
                return true;
            }
            case 't':
                if (Literal("true")) {
                    out = JsonValue::MakeBool(true);
                    return true;
                }
                return false;
            case 'f':
                if (Literal("false")) {
                    out = JsonValue::MakeBool(false);
                    return true;
                }
                return false;
            case 'n':
                if (Literal("null")) {
                    out = JsonValue();
                    return true;
                }
                return false;
            default:
                return ParseNumber(out);
        }
    }

    bool ParseObject(JsonValue& out, int depth) {
        ++index_;  // '{'
        JsonValue::Object members;
        SkipWhitespace();
        if (index_ < text_.size() && text_[index_] == '}') {
            ++index_;
            out = JsonValue::MakeObject(std::move(members));
            return true;
        }
        for (;;) {
            SkipWhitespace();
            if (index_ >= text_.size() || text_[index_] != '"') {
                return false;
            }
            std::wstring key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (index_ >= text_.size() || text_[index_] != ':') {
                return false;
            }
            ++index_;
            SkipWhitespace();
            JsonValue value;
            if (!ParseValue(value, depth + 1)) {
                return false;
            }
            members.emplace_back(std::move(key), std::move(value));
            SkipWhitespace();
            if (index_ >= text_.size()) {
                return false;
            }
            if (text_[index_] == ',') {
                ++index_;
                continue;
            }
            if (text_[index_] == '}') {
                ++index_;
                out = JsonValue::MakeObject(std::move(members));
                return true;
            }
            return false;
        }
    }

    bool ParseArray(JsonValue& out, int depth) {
        ++index_;  // '['
        JsonValue::Array items;
        SkipWhitespace();
        if (index_ < text_.size() && text_[index_] == ']') {
            ++index_;
            out = JsonValue::MakeArray(std::move(items));
            return true;
        }
        for (;;) {
            SkipWhitespace();
            JsonValue value;
            if (!ParseValue(value, depth + 1)) {
                return false;
            }
            items.push_back(std::move(value));
            SkipWhitespace();
            if (index_ >= text_.size()) {
                return false;
            }
            if (text_[index_] == ',') {
                ++index_;
                continue;
            }
            if (text_[index_] == ']') {
                ++index_;
                out = JsonValue::MakeArray(std::move(items));
                return true;
            }
            return false;
        }
    }

    bool ParseHex4(unsigned long& value) {
        if (index_ + 4 > text_.size()) {
            return false;
        }
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[index_ + static_cast<std::size_t>(i)];
            unsigned long digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<unsigned long>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<unsigned long>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<unsigned long>(c - 'A' + 10);
            } else {
                return false;
            }
            value = (value << 4) | digit;
        }
        index_ += 4;
        return true;
    }

    bool ParseString(std::wstring& out) {
        ++index_;  // opening quote
        out.clear();
        while (index_ < text_.size()) {
            const char c = text_[index_];
            if (c == '"') {
                ++index_;
                return true;
            }
            if (c == '\\') {
                ++index_;
                if (index_ >= text_.size()) {
                    return false;
                }
                const char escape = text_[index_++];
                switch (escape) {
                    case '"':
                        out.push_back(L'"');
                        break;
                    case '\\':
                        out.push_back(L'\\');
                        break;
                    case '/':
                        out.push_back(L'/');
                        break;
                    case 'b':
                        out.push_back(L'\b');
                        break;
                    case 'f':
                        out.push_back(L'\f');
                        break;
                    case 'n':
                        out.push_back(L'\n');
                        break;
                    case 'r':
                        out.push_back(L'\r');
                        break;
                    case 't':
                        out.push_back(L'\t');
                        break;
                    case 'u': {
                        unsigned long code = 0;
                        if (!ParseHex4(code)) {
                            return false;
                        }
                        if (code >= 0xD800 && code <= 0xDBFF && index_ + 1 < text_.size() &&
                            text_[index_] == '\\' && text_[index_ + 1] == 'u') {
                            const std::size_t saved = index_;
                            index_ += 2;
                            unsigned long low = 0;
                            if (ParseHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                            } else {
                                index_ = saved;
                            }
                        }
                        if (code <= 0xFFFF) {
                            out.push_back(static_cast<wchar_t>(code));
                        } else {
                            const unsigned long adjusted = code - 0x10000;
                            out.push_back(static_cast<wchar_t>(0xD800 + (adjusted >> 10)));
                            out.push_back(static_cast<wchar_t>(0xDC00 + (adjusted & 0x3FF)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            if (static_cast<unsigned char>(c) < 0x80) {
                out.push_back(static_cast<wchar_t>(c));
                ++index_;
            } else {
                AppendUtf8BytesToWide(text_, index_, out);
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        const std::size_t start = index_;
        if (index_ < text_.size() && text_[index_] == '-') {
            ++index_;
        }
        bool digits = false;
        while (index_ < text_.size() && text_[index_] >= '0' && text_[index_] <= '9') {
            digits = true;
            ++index_;
        }
        if (index_ < text_.size() && text_[index_] == '.') {
            ++index_;
            bool fractionDigits = false;
            while (index_ < text_.size() && text_[index_] >= '0' && text_[index_] <= '9') {
                fractionDigits = true;
                ++index_;
            }
            if (!fractionDigits) {
                return false;
            }
        }
        if (!digits) {
            return false;
        }
        if (index_ < text_.size() && (text_[index_] == 'e' || text_[index_] == 'E')) {
            ++index_;
            if (index_ < text_.size() && (text_[index_] == '+' || text_[index_] == '-')) {
                ++index_;
            }
            bool exponentDigits = false;
            while (index_ < text_.size() && text_[index_] >= '0' && text_[index_] <= '9') {
                exponentDigits = true;
                ++index_;
            }
            if (!exponentDigits) {
                return false;
            }
        }
        const std::string token = text_.substr(start, index_ - start);
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || *end != '\0' || !std::isfinite(value)) {
            return false;
        }
        out = JsonValue::MakeNumber(value);
        return true;
    }

    const std::string& text_;
    std::size_t index_ = 0;
};

}  // namespace

JsonValue::JsonValue() = default;

JsonValue JsonValue::MakeBool(bool value) {
    JsonValue result;
    result.type_ = Type::Bool;
    result.bool_ = value;
    return result;
}

JsonValue JsonValue::MakeNumber(double value) {
    JsonValue result;
    result.type_ = Type::Number;
    result.number_ = value;
    return result;
}

JsonValue JsonValue::MakeString(std::wstring value) {
    JsonValue result;
    result.type_ = Type::String;
    result.string_ = std::move(value);
    return result;
}

JsonValue JsonValue::MakeArray(Array items) {
    JsonValue result;
    result.type_ = Type::Array;
    result.array_ = std::move(items);
    return result;
}

JsonValue JsonValue::MakeObject(Object members) {
    JsonValue result;
    result.type_ = Type::Object;
    result.object_ = std::move(members);
    return result;
}

bool JsonValue::AsBool(bool fallback) const {
    return type_ == Type::Bool ? bool_ : fallback;
}

double JsonValue::AsNumber(double fallback) const {
    return type_ == Type::Number ? number_ : fallback;
}

int JsonValue::AsInt(int fallback) const {
    if (type_ != Type::Number) {
        return fallback;
    }
    if (number_ < static_cast<double>(std::numeric_limits<int>::min()) ||
        number_ > static_cast<double>(std::numeric_limits<int>::max())) {
        return fallback;
    }
    return static_cast<int>(number_);
}

const std::wstring& JsonValue::AsString() const {
    static const std::wstring kEmpty;
    return type_ == Type::String ? string_ : kEmpty;
}

const JsonValue::Array& JsonValue::Items() const {
    static const Array kEmpty;
    return type_ == Type::Array ? array_ : kEmpty;
}

const JsonValue::Object& JsonValue::Members() const {
    static const Object kEmpty;
    return type_ == Type::Object ? object_ : kEmpty;
}

const JsonValue* JsonValue::Find(const std::wstring& key) const {
    if (type_ != Type::Object) {
        return nullptr;
    }
    for (auto it = object_.rbegin(); it != object_.rend(); ++it) {
        if (it->first == key) {
            return &it->second;
        }
    }
    return nullptr;
}

std::wstring JsonValue::GetString(const std::wstring& key, const std::wstring& fallback) const {
    const JsonValue* value = Find(key);
    return value != nullptr && value->IsString() ? value->AsString() : fallback;
}

int JsonValue::GetInt(const std::wstring& key, int fallback) const {
    const JsonValue* value = Find(key);
    return value != nullptr ? value->AsInt(fallback) : fallback;
}

bool JsonValue::GetBool(const std::wstring& key, bool fallback) const {
    const JsonValue* value = Find(key);
    return value != nullptr && value->IsBool() ? value->AsBool(fallback) : fallback;
}

bool ParseJson(const std::string& utf8, JsonValue& out) {
    Parser parser(utf8);
    JsonValue value;
    if (!parser.Parse(value)) {
        return false;
    }
    out = std::move(value);
    return true;
}

std::string JsonToUtf8(const JsonValue& value, bool pretty) {
    std::string out;
    SerializeValue(value, pretty, 0, out);
    return out;
}

std::wstring Utf8ToWide(const std::string& text) {
    std::wstring out;
    out.reserve(text.size());
    std::size_t index = 0;
    while (index < text.size()) {
        AppendUtf8BytesToWide(text, index, out);
    }
    return out;
}

std::string WideToUtf8(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    AppendWideToUtf8(text, out);
    return out;
}

}  // namespace wm
