#include "json.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace Hdc {
namespace Better {

namespace {

class Parser {
public:
    explicit Parser(const std::string &text) : input(text) {}

    bool Parse(JsonValue &out)
    {
        SkipWhitespace();
        if (!ParseValue(out)) {
            return false;
        }
        SkipWhitespace();
        return position == input.size();
    }

private:
    const std::string &input;
    size_t position = 0;

    void SkipWhitespace()
    {
        while (position < input.size() && std::isspace(static_cast<unsigned char>(input[position]))) {
            ++position;
        }
    }

    bool Consume(char expected)
    {
        if (position >= input.size() || input[position] != expected) {
            return false;
        }
        ++position;
        return true;
    }

    bool ParseValue(JsonValue &out)
    {
        if (position >= input.size()) {
            return false;
        }
        switch (input[position]) {
            case '{':
                return ParseObject(out);
            case '[':
                return ParseArray(out);
            case '"': {
                std::string text;
                if (!ParseString(text)) {
                    return false;
                }
                out = JsonValue(text);
                return true;
            }
            case 't':
                if (input.compare(position, 4, "true") == 0) {
                    position += 4;
                    out = JsonValue(true);
                    return true;
                }
                return false;
            case 'f':
                if (input.compare(position, 5, "false") == 0) {
                    position += 5;
                    out = JsonValue(false);
                    return true;
                }
                return false;
            case 'n':
                if (input.compare(position, 4, "null") == 0) {
                    position += 4;
                    out = JsonValue();
                    return true;
                }
                return false;
            default:
                return ParseNumber(out);
        }
    }

    bool ParseObject(JsonValue &out)
    {
        if (!Consume('{')) {
            return false;
        }
        JsonValue object = JsonValue::Object();
        SkipWhitespace();
        if (Consume('}')) {
            out = object;
            return true;
        }
        while (position < input.size()) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return false;
            }
            SkipWhitespace();
            JsonValue value;
            if (!ParseValue(value)) {
                return false;
            }
            object[key] = value;
            SkipWhitespace();
            if (Consume('}')) {
                out = object;
                return true;
            }
            if (!Consume(',')) {
                return false;
            }
        }
        return false;
    }

    bool ParseArray(JsonValue &out)
    {
        if (!Consume('[')) {
            return false;
        }
        JsonValue array = JsonValue::Array();
        SkipWhitespace();
        if (Consume(']')) {
            out = array;
            return true;
        }
        while (position < input.size()) {
            SkipWhitespace();
            JsonValue value;
            if (!ParseValue(value)) {
                return false;
            }
            array.MutableArray().push_back(value);
            SkipWhitespace();
            if (Consume(']')) {
                out = array;
                return true;
            }
            if (!Consume(',')) {
                return false;
            }
        }
        return false;
    }

    bool ParseString(std::string &out)
    {
        if (!Consume('"')) {
            return false;
        }
        out.clear();
        while (position < input.size()) {
            char ch = input[position++];
            if (ch == '"') {
                return true;
            }
            if (ch != '\\') {
                out.push_back(ch);
                continue;
            }
            if (position >= input.size()) {
                return false;
            }
            char escaped = input[position++];
            switch (escaped) {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u': {
                    if (position + 4 > input.size()) {
                        return false;
                    }
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        char digit = input[position++];
                        code <<= 4;
                        if (digit >= '0' && digit <= '9') {
                            code |= static_cast<unsigned>(digit - '0');
                        } else if (digit >= 'a' && digit <= 'f') {
                            code |= static_cast<unsigned>(digit - 'a' + 10);
                        } else if (digit >= 'A' && digit <= 'F') {
                            code |= static_cast<unsigned>(digit - 'A' + 10);
                        } else {
                            return false;
                        }
                    }
                    if (code < 0x80) {
                        out.push_back(static_cast<char>(code));
                    } else if (code < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    }
                    break;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue &out)
    {
        size_t begin = position;
        if (position < input.size() && (input[position] == '-' || input[position] == '+')) {
            ++position;
        }
        while (position < input.size() &&
               (std::isdigit(static_cast<unsigned char>(input[position])) || input[position] == '.' ||
                input[position] == 'e' || input[position] == 'E' || input[position] == '-' || input[position] == '+')) {
            ++position;
        }
        if (begin == position) {
            return false;
        }
        try {
            out = JsonValue(std::stod(input.substr(begin, position - begin)));
            return true;
        } catch (...) {
            return false;
        }
    }
};

std::string Escape(const std::string &text)
{
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                // 其余控制字符必须转义，否则整段输出不是合法 JSON。
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buffer[8] = {};
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned char>(ch));
                    out += buffer;
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

}  // namespace

bool JsonValue::Has(const std::string &key) const
{
    if (type != Type::Object) {
        return false;
    }
    return objectValue.find(key) != objectValue.end();
}

const JsonValue &JsonValue::Get(const std::string &key) const
{
    static const JsonValue empty;
    if (type != Type::Object) {
        return empty;
    }
    auto it = objectValue.find(key);
    return it == objectValue.end() ? empty : it->second;
}

std::string JsonValue::GetString(const std::string &key, const std::string &fallback) const
{
    const JsonValue &value = Get(key);
    if (value.type == Type::String) {
        return value.stringValue;
    }
    return fallback;
}

JsonValue &JsonValue::operator[](const std::string &key)
{
    if (type == Type::Null) {
        type = Type::Object;
    }
    return objectValue[key];
}

JsonValue JsonValue::Object()
{
    JsonValue value;
    value.type = Type::Object;
    return value;
}

JsonValue JsonValue::Array()
{
    JsonValue value;
    value.type = Type::Array;
    return value;
}

bool JsonValue::Parse(const std::string &text, JsonValue &out)
{
    Parser parser(text);
    return parser.Parse(out);
}

std::string JsonValue::Dump() const
{
    switch (type) {
        case Type::Null:
            return "null";
        case Type::Bool:
            return boolValue ? "true" : "false";
        case Type::Number: {
            std::ostringstream stream;
            stream << numberValue;
            return stream.str();
        }
        case Type::String:
            return "\"" + Escape(stringValue) + "\"";
        case Type::Array: {
            std::string out = "[";
            bool first = true;
            for (const auto &item : arrayValue) {
                if (!first) {
                    out += ",";
                }
                first = false;
                out += item.Dump();
            }
            out += "]";
            return out;
        }
        case Type::Object: {
            std::string out = "{";
            bool first = true;
            for (const auto &item : objectValue) {
                if (!first) {
                    out += ",";
                }
                first = false;
                out += "\"" + Escape(item.first) + "\":" + item.second.Dump();
            }
            out += "}";
            return out;
        }
    }
    return "null";
}

}  // namespace Better
}  // namespace Hdc
