// Small JSON parser for API responses. No exceptions, no platform code.
#pragma once

#include <string>
#include <vector>

class JsonValue
{
public:
    enum Type { Null, Bool, Number, String, Array, Object };

    Type type = Null;
    bool boolean = false;
    double number = 0;
    std::string str;
    std::vector<JsonValue> items;     // Array elements, or Object values
    std::vector<std::string> keys;    // Object keys (same order as items)

    bool is_null() const { return type == Null; }
    bool is_object() const { return type == Object; }
    bool is_array() const { return type == Array; }

    // Object lookup. Returns a shared Null value when missing.
    const JsonValue &operator[](const char *key) const;
    const JsonValue &operator[](const std::string &key) const { return (*this)[key.c_str()]; }

    // Array access. Returns a shared Null value when out of range.
    const JsonValue &at(size_t i) const;
    size_t size() const { return items.size(); }

    // Convenience accessors with defaults.
    std::string as_string(const std::string &def = "") const;
    long long as_int(long long def = 0) const;
    bool as_bool(bool def = false) const;
};

// Parses text. Returns false (and sets error) on invalid JSON.
bool json_parse(const std::string &text, JsonValue &out, std::string *error = nullptr);

// Escapes a string and wraps it in quotes, for building request bodies.
std::string json_quote(const std::string &s);
