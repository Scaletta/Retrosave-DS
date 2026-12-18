#include "json.h"

#include <cstdlib>
#include <cstring>

static const JsonValue kNull;

const JsonValue &JsonValue::operator[](const char *key) const
{
    if (type != Object)
        return kNull;
    for (size_t i = 0; i < keys.size(); i++)
        if (keys[i] == key)
            return items[i];
    return kNull;
}

const JsonValue &JsonValue::at(size_t i) const
{
    if (type != Array || i >= items.size())
        return kNull;
    return items[i];
}

std::string JsonValue::as_string(const std::string &def) const
{
    if (type == String)
        return str;
    return def;
}

long long JsonValue::as_int(long long def) const
{
    if (type == Number)
        return (long long)number;
    if (type == String && !str.empty())
    {
        // Google returns some 64-bit numbers (like "size") as strings.
        char *end = nullptr;
        long long v = strtoll(str.c_str(), &end, 10);
        if (end && *end == '\0')
            return v;
    }
    return def;
}

bool JsonValue::as_bool(bool def) const
{
    if (type == Bool)
        return boolean;
    return def;
}

namespace {

struct Parser
{
    const char *p;
    const char *end;
    std::string error;
    int depth = 0;

    void ws()
    {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
            p++;
    }

    bool fail(const char *msg)
    {
        if (error.empty())
            error = msg;
        return false;
    }

    static void append_utf8(std::string &out, unsigned cp)
    {
        if (cp < 0x80)
            out += (char)cp;
        else if (cp < 0x800)
        {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

    bool hex4(unsigned &v)
    {
        if (end - p < 4)
            return fail("bad \\u escape");
        v = 0;
        for (int i = 0; i < 4; i++)
        {
            char c = *p++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return fail("bad \\u escape");
        }
        return true;
    }

    bool string(std::string &out)
    {
        if (p >= end || *p != '"')
            return fail("expected string");
        p++;
        while (p < end)
        {
            char c = *p++;
            if (c == '"')
                return true;
            if (c != '\\')
            {
                out += c;
                continue;
            }
            if (p >= end)
                break;
            char e = *p++;
            switch (e)
            {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                {
                    unsigned cp;
                    if (!hex4(cp))
                        return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 &&
                        p[0] == '\\' && p[1] == 'u')
                    {
                        p += 2;
                        unsigned lo;
                        if (!hex4(lo))
                            return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool literal(const char *word)
    {
        size_t n = strlen(word);
        if ((size_t)(end - p) < n || memcmp(p, word, n) != 0)
            return fail("bad literal");
        p += n;
        return true;
    }

    bool value(JsonValue &v)
    {
        if (++depth > 64)
            return fail("nesting too deep");
        ws();
        if (p >= end)
            return fail("unexpected end");

        bool ok = true;
        char c = *p;
        if (c == '{')
        {
            v.type = JsonValue::Object;
            p++;
            ws();
            if (p < end && *p == '}')
                p++;
            else
            {
                while (ok)
                {
                    ws();
                    std::string key;
                    if (!string(key))
                        return false;
                    ws();
                    if (p >= end || *p != ':')
                        return fail("expected ':'");
                    p++;
                    v.keys.push_back(key);
                    v.items.emplace_back();
                    if (!value(v.items.back()))
                        return false;
                    ws();
                    if (p < end && *p == ',')
                    {
                        p++;
                        continue;
                    }
                    if (p < end && *p == '}')
                    {
                        p++;
                        break;
                    }
                    return fail("expected ',' or '}'");
                }
            }
        }
        else if (c == '[')
        {
            v.type = JsonValue::Array;
            p++;
            ws();
            if (p < end && *p == ']')
                p++;
            else
            {
                while (true)
                {
                    v.items.emplace_back();
                    if (!value(v.items.back()))
                        return false;
                    ws();
                    if (p < end && *p == ',')
                    {
                        p++;
                        continue;
                    }
                    if (p < end && *p == ']')
                    {
                        p++;
                        break;
                    }
                    return fail("expected ',' or ']'");
                }
            }
        }
        else if (c == '"')
        {
            v.type = JsonValue::String;
            ok = string(v.str);
        }
        else if (c == 't')
        {
            v.type = JsonValue::Bool;
            v.boolean = true;
            ok = literal("true");
        }
        else if (c == 'f')
        {
            v.type = JsonValue::Bool;
            v.boolean = false;
            ok = literal("false");
        }
        else if (c == 'n')
        {
            v.type = JsonValue::Null;
            ok = literal("null");
        }
        else if (c == '-' || (c >= '0' && c <= '9'))
        {
            v.type = JsonValue::Number;
            std::string num;
            while (p < end && (strchr("+-0123456789.eE", *p) != nullptr))
                num += *p++;
            char *e = nullptr;
            v.number = strtod(num.c_str(), &e);
            if (e == num.c_str())
                ok = fail("bad number");
        }
        else
        {
            ok = fail("unexpected character");
        }

        depth--;
        return ok;
    }
};

} // namespace

bool json_parse(const std::string &text, JsonValue &out, std::string *error)
{
    out = JsonValue();
    Parser ps;
    ps.p = text.data();
    ps.end = text.data() + text.size();
    bool ok = ps.value(out);
    if (ok)
    {
        ps.ws();
        if (ps.p != ps.end)
            ok = ps.fail("trailing data");
    }
    if (!ok)
    {
        out = JsonValue();
        if (error)
            *error = ps.error;
    }
    return ok;
}

std::string json_quote(const std::string &s)
{
    std::string out = "\"";
    for (unsigned char c : s)
    {
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    static const char hex[] = "0123456789abcdef";
                    buf[0] = '\\'; buf[1] = 'u'; buf[2] = '0'; buf[3] = '0';
                    buf[4] = hex[c >> 4]; buf[5] = hex[c & 15]; buf[6] = 0;
                    out += buf;
                }
                else
                    out += (char)c;
        }
    }
    out += '"';
    return out;
}
