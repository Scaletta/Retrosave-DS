// Tiny JSON field extractor. Only meant for flat values in small, trusted
// responses from Google (strings and integers). Replace with a real parser
// once the sync engine needs nested data.
#pragma once

#include <cstdlib>
#include <string>

// Finds "key": and returns the position just after the colon, or npos.
static inline size_t json_find_value(const std::string &json, const char *key)
{
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos)
    {
        size_t p = pos + needle.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' ||
                                   json[p] == '\n' || json[p] == '\r'))
            p++;
        if (p < json.size() && json[p] == ':')
        {
            p++;
            while (p < json.size() && (json[p] == ' ' || json[p] == '\t' ||
                                       json[p] == '\n' || json[p] == '\r'))
                p++;
            return p;
        }
        pos = p;
    }
    return std::string::npos;
}

static inline std::string json_get_string(const std::string &json, const char *key)
{
    size_t p = json_find_value(json, key);
    if (p == std::string::npos || p >= json.size() || json[p] != '"')
        return "";

    std::string out;
    for (p++; p < json.size(); p++)
    {
        char c = json[p];
        if (c == '"')
            return out;
        if (c == '\\' && p + 1 < json.size())
        {
            char e = json[++p];
            switch (e)
            {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': p += 4; out += '?'; break; // not needed for tokens
                default: out += e; break;
            }
            continue;
        }
        out += c;
    }
    return ""; // unterminated
}

static inline long json_get_int(const std::string &json, const char *key, long def)
{
    size_t p = json_find_value(json, key);
    if (p == std::string::npos)
        return def;
    char *end = NULL;
    long v = strtol(json.c_str() + p, &end, 10);
    if (end == json.c_str() + p)
        return def;
    return v;
}
