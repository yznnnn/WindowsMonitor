#pragma once

#include <string>
#include <utility>
#include <vector>

namespace wm {

// Minimal UTF-8 JSON value used by the VNT adapter layer: HTTP API envelopes
// from vnt2_web and the local profile store. Objects keep insertion order and
// duplicate keys (last one wins on lookup), which is enough for these small
// payloads and keeps the model free of third-party dependencies.
class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<JsonValue>;
    using Member = std::pair<std::wstring, JsonValue>;
    using Object = std::vector<Member>;

    JsonValue();
    static JsonValue MakeBool(bool value);
    static JsonValue MakeNumber(double value);
    static JsonValue MakeString(std::wstring value);
    static JsonValue MakeArray(Array items);
    static JsonValue MakeObject(Object members);

    Type type() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsBool() const { return type_ == Type::Bool; }
    bool IsNumber() const { return type_ == Type::Number; }
    bool IsString() const { return type_ == Type::String; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }

    bool AsBool(bool fallback = false) const;
    double AsNumber(double fallback = 0.0) const;
    int AsInt(int fallback = 0) const;
    const std::wstring& AsString() const;
    const Array& Items() const;
    const Object& Members() const;

    // Object member helpers; return fallbacks for missing keys or wrong types.
    const JsonValue* Find(const std::wstring& key) const;
    std::wstring GetString(const std::wstring& key, const std::wstring& fallback = {}) const;
    int GetInt(const std::wstring& key, int fallback = 0) const;
    bool GetBool(const std::wstring& key, bool fallback = false) const;

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::wstring string_;
    Array array_;
    Object object_;
};

// Parses UTF-8 JSON. Returns false on malformed input or trailing content.
bool ParseJson(const std::string& utf8, JsonValue& out);
std::string JsonToUtf8(const JsonValue& value, bool pretty = false);

std::wstring Utf8ToWide(const std::string& text);
std::string WideToUtf8(const std::wstring& text);

}  // namespace wm
