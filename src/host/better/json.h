#ifndef BETTERHDC_JSON_H
#define BETTERHDC_JSON_H

#include <map>
#include <string>
#include <vector>

namespace Hdc {
namespace Better {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    JsonValue() = default;
    explicit JsonValue(bool value) : type(Type::Bool), boolValue(value) {}
    explicit JsonValue(double value) : type(Type::Number), numberValue(value) {}
    explicit JsonValue(std::string value) : type(Type::String), stringValue(std::move(value)) {}
    explicit JsonValue(const char *value) : type(Type::String), stringValue(value) {}

    Type GetType() const { return type; }
    bool IsNull() const { return type == Type::Null; }
    bool IsObject() const { return type == Type::Object; }
    bool IsArray() const { return type == Type::Array; }
    bool IsString() const { return type == Type::String; }
    bool IsBool() const { return type == Type::Bool; }

    const std::string &AsString() const { return stringValue; }
    bool AsBool() const { return boolValue; }
    double AsNumber() const { return numberValue; }
    const std::vector<JsonValue> &AsArray() const { return arrayValue; }
    std::vector<JsonValue> &MutableArray() { return arrayValue; }
    const std::map<std::string, JsonValue> &AsObject() const { return objectValue; }

    bool Has(const std::string &key) const;
    const JsonValue &Get(const std::string &key) const;
    std::string GetString(const std::string &key, const std::string &fallback = "") const;
    JsonValue &operator[](const std::string &key);

    static JsonValue Object();
    static JsonValue Array();
    static bool Parse(const std::string &text, JsonValue &out);
    std::string Dump() const;

private:
    Type type = Type::Null;
    bool boolValue = false;
    double numberValue = 0;
    std::string stringValue;
    std::vector<JsonValue> arrayValue;
    std::map<std::string, JsonValue> objectValue;
};

}  // namespace Better
}  // namespace Hdc

#endif  // BETTERHDC_JSON_H
