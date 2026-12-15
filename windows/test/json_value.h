// A small JSON reader for the test fixtures (test/fixtures/*.json), so that
// the C++ tests read the same reference cases as the Dart tests without an
// extra dependency. Test-only: strict enough for hand-written fixtures, not
// meant for untrusted input. Portable C++17.

#ifndef OPENVPN_FLUTTER_WINDOWS_TEST_JSON_VALUE_H_
#define OPENVPN_FLUTTER_WINDOWS_TEST_JSON_VALUE_H_

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace openvpn_flutter_windows {
namespace test {

class JsonValue {
 public:
  enum class Type { kNull, kBool, kInteger, kDouble, kString, kArray, kObject };

  using Array = std::vector<JsonValue>;
  using Object = std::map<std::string, JsonValue>;

  JsonValue() = default;

  static JsonValue Parse(const std::string& text) {
    Parser parser{text, 0};
    JsonValue value = parser.ParseValue();
    parser.SkipSpaces();
    if (parser.position != text.size()) {
      parser.Fail("trailing characters");
    }
    return value;
  }

  static JsonValue ParseFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
      throw std::runtime_error("cannot open " + path);
    }
    std::ostringstream text;
    text << file.rdbuf();
    return Parse(text.str());
  }

  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::kNull; }

  bool AsBool() const {
    Expect(Type::kBool);
    return bool_;
  }
  int64_t AsInteger() const {
    Expect(Type::kInteger);
    return integer_;
  }
  const std::string& AsString() const {
    Expect(Type::kString);
    return string_;
  }
  const Array& AsArray() const {
    Expect(Type::kArray);
    return *array_;
  }
  const Object& AsObject() const {
    Expect(Type::kObject);
    return *object_;
  }

  // Member of an object; throws when it is missing.
  const JsonValue& operator[](const std::string& key) const {
    const Object& object = AsObject();
    const auto found = object.find(key);
    if (found == object.end()) {
      throw std::runtime_error("missing JSON member: " + key);
    }
    return found->second;
  }

  bool Has(const std::string& key) const {
    return type_ == Type::kObject && object_->count(key) != 0;
  }

 private:
  struct Parser {
    std::string_view text;
    size_t position;

    [[noreturn]] void Fail(const std::string& what) const {
      throw std::runtime_error("JSON: " + what + " at offset " +
                               std::to_string(position));
    }

    void SkipSpaces() {
      while (position < text.size() &&
             (text[position] == ' ' || text[position] == '\t' ||
              text[position] == '\n' || text[position] == '\r')) {
        ++position;
      }
    }

    char Peek() {
      SkipSpaces();
      if (position >= text.size()) {
        Fail("unexpected end");
      }
      return text[position];
    }

    void Consume(char expected) {
      if (Peek() != expected) {
        Fail(std::string("expected '") + expected + "'");
      }
      ++position;
    }

    bool ConsumeWord(std::string_view expected) {
      if (text.compare(position, expected.size(), expected) == 0) {
        position += expected.size();
        return true;
      }
      return false;
    }

    JsonValue ParseValue() {
      JsonValue value;
      const char next = Peek();
      if (next == '{') {
        value.type_ = Type::kObject;
        value.object_ = std::make_shared<Object>();
        ++position;
        if (Peek() == '}') {
          ++position;
          return value;
        }
        while (true) {
          if (Peek() != '"') {
            Fail("expected a member name");
          }
          std::string key = ParseString();
          Consume(':');
          (*value.object_)[key] = ParseValue();
          if (Peek() == ',') {
            ++position;
            continue;
          }
          Consume('}');
          return value;
        }
      }
      if (next == '[') {
        value.type_ = Type::kArray;
        value.array_ = std::make_shared<Array>();
        ++position;
        if (Peek() == ']') {
          ++position;
          return value;
        }
        while (true) {
          value.array_->push_back(ParseValue());
          if (Peek() == ',') {
            ++position;
            continue;
          }
          Consume(']');
          return value;
        }
      }
      if (next == '"') {
        value.type_ = Type::kString;
        value.string_ = ParseString();
        return value;
      }
      if (ConsumeWord("null")) {
        return value;
      }
      if (ConsumeWord("true")) {
        value.type_ = Type::kBool;
        value.bool_ = true;
        return value;
      }
      if (ConsumeWord("false")) {
        value.type_ = Type::kBool;
        return value;
      }
      return ParseNumber();
    }

    JsonValue ParseNumber() {
      const size_t start = position;
      bool is_double = false;
      if (position < text.size() && text[position] == '-') {
        ++position;
      }
      while (position < text.size()) {
        const char c = text[position];
        if (c >= '0' && c <= '9') {
          ++position;
        } else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
          is_double = true;
          ++position;
        } else {
          break;
        }
      }
      const std::string number(text.substr(start, position - start));
      if (number.empty() || number == "-") {
        Fail("unexpected character");
      }
      JsonValue value;
      if (is_double) {
        value.type_ = Type::kDouble;
        value.double_ = std::strtod(number.c_str(), nullptr);
      } else {
        value.type_ = Type::kInteger;
        value.integer_ = std::strtoll(number.c_str(), nullptr, 10);
      }
      return value;
    }

    static void AppendUtf8(std::string& out, uint32_t code_point) {
      if (code_point < 0x80) {
        out += static_cast<char>(code_point);
      } else if (code_point < 0x800) {
        out += static_cast<char>(0xC0 | (code_point >> 6));
        out += static_cast<char>(0x80 | (code_point & 0x3F));
      } else if (code_point < 0x10000) {
        out += static_cast<char>(0xE0 | (code_point >> 12));
        out += static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code_point & 0x3F));
      } else {
        out += static_cast<char>(0xF0 | (code_point >> 18));
        out += static_cast<char>(0x80 | ((code_point >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code_point & 0x3F));
      }
    }

    uint32_t ParseHex4() {
      if (position + 4 > text.size()) {
        Fail("short \\u escape");
      }
      const std::string digits(text.substr(position, 4));
      position += 4;
      char* end = nullptr;
      const unsigned long value = std::strtoul(digits.c_str(), &end, 16);
      if (end != digits.c_str() + 4) {
        Fail("bad \\u escape");
      }
      return static_cast<uint32_t>(value);
    }

    std::string ParseString() {
      Consume('"');
      std::string out;
      while (true) {
        if (position >= text.size()) {
          Fail("unterminated string");
        }
        const char c = text[position++];
        if (c == '"') {
          return out;
        }
        if (c != '\\') {
          out += c;
          continue;
        }
        if (position >= text.size()) {
          Fail("unterminated escape");
        }
        const char escape = text[position++];
        switch (escape) {
          case '"':
          case '\\':
          case '/':
            out += escape;
            break;
          case 'b':
            out += '\b';
            break;
          case 'f':
            out += '\f';
            break;
          case 'n':
            out += '\n';
            break;
          case 'r':
            out += '\r';
            break;
          case 't':
            out += '\t';
            break;
          case 'u': {
            uint32_t code_point = ParseHex4();
            if (code_point >= 0xD800 && code_point < 0xDC00 &&
                ConsumeWord("\\u")) {
              const uint32_t low = ParseHex4();
              code_point = 0x10000 + ((code_point - 0xD800) << 10) +
                           (low - 0xDC00);
            }
            AppendUtf8(out, code_point);
            break;
          }
          default:
            Fail("bad escape");
        }
      }
    }
  };

  void Expect(Type type) const {
    if (type_ != type) {
      throw std::runtime_error("unexpected JSON type");
    }
  }

  Type type_ = Type::kNull;
  bool bool_ = false;
  int64_t integer_ = 0;
  double double_ = 0;
  std::string string_;
  std::shared_ptr<Array> array_;
  std::shared_ptr<Object> object_;
};

// The reference cases shared with test/contract_test.dart. The build defines
// CONTRACT_CASES_PATH (see windows/CMakeLists.txt).
inline const JsonValue& ContractCases() {
  static const JsonValue cases = JsonValue::ParseFile(CONTRACT_CASES_PATH);
  return cases;
}

}  // namespace test
}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_TEST_JSON_VALUE_H_
