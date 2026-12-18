#include "version.h"

#include <cctype>
#include <cstdlib>
#include <vector>

namespace {

struct Parsed
{
    std::vector<long> nums;
    std::vector<std::string> pre;   // Dot-separated pre-release identifiers
};

std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true)
    {
        size_t p = s.find(sep, start);
        out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos)
            break;
        start = p + 1;
    }
    return out;
}

bool is_number(const std::string &s)
{
    if (s.empty())
        return false;
    for (char c : s)
        if (!isdigit((unsigned char)c))
            return false;
    return true;
}

Parsed parse(std::string v)
{
    Parsed p;
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
        v.erase(0, 1);
    size_t plus = v.find('+');          // Build metadata doesn't count
    if (plus != std::string::npos)
        v.erase(plus);
    size_t dash = v.find('-');
    std::string core = v.substr(0, dash);
    if (dash != std::string::npos)
        p.pre = split(v.substr(dash + 1), '.');
    for (const std::string &n : split(core, '.'))
        p.nums.push_back(strtol(n.c_str(), nullptr, 10));
    return p;
}

int cmp(long a, long b) { return a < b ? -1 : a > b ? 1 : 0; }

} // namespace

int version_compare(const std::string &a, const std::string &b)
{
    Parsed x = parse(a), y = parse(b);

    size_t n = x.nums.size() > y.nums.size() ? x.nums.size() : y.nums.size();
    for (size_t i = 0; i < n; i++)
    {
        int c = cmp(i < x.nums.size() ? x.nums[i] : 0, i < y.nums.size() ? y.nums[i] : 0);
        if (c)
            return c;
    }

    if (x.pre.empty() || y.pre.empty())
        return cmp(x.pre.empty(), y.pre.empty());   // Release > pre-release

    for (size_t i = 0; i < x.pre.size() && i < y.pre.size(); i++)
    {
        const std::string &p = x.pre[i], &q = y.pre[i];
        bool pn = is_number(p), qn = is_number(q);
        int c;
        if (pn && qn)
            c = cmp(strtol(p.c_str(), nullptr, 10), strtol(q.c_str(), nullptr, 10));
        else if (pn != qn)
            c = pn ? -1 : 1;                         // Numbers sort below words
        else
            c = p.compare(q) < 0 ? -1 : p.compare(q) > 0 ? 1 : 0;
        if (c)
            return c;
    }
    return cmp((long)x.pre.size(), (long)y.pre.size());
}
