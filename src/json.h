#pragma once
// Minimal JSON reader for .glyph preset files. Pure C++ (no Windows headers) so it can be unit-tested anywhere.
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace glyphwall::json {

class Value {
 public:
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolean = false;
  double number = 0.0;
  std::string string;  // UTF-8
  std::vector<Value> array;
  std::map<std::string, Value> object;

  bool IsObject() const { return type == Type::Object; }
  // Member lookup; returns a shared Null value when missing or when this is not an object.
  const Value& operator[](const std::string& key) const;

  double AsNumber(double fallback) const { return type == Type::Number ? number : fallback; }
  bool AsBool(bool fallback) const { return type == Type::Bool ? boolean : fallback; }
  std::string AsString(const std::string& fallback) const {
    return type == Type::String ? string : fallback;
  }
};

// Parses UTF-8 JSON text. Allows // line comments and trailing commas, since presets are hand-edited.
// On failure returns false and sets `error` to a message with the line number.
bool Parse(const std::string& text, Value* out, std::string* error);

// A JSON string literal for UTF-8 `text`, with quotes and control characters escaped.
std::string Quote(const std::string& text);

}  // namespace glyphwall::json
