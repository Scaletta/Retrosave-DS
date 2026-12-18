#include "http.h"

#include <curl/curl.h>

#include "ca_bundle.h"

static bool g_verify = true;

bool http_init(void)
{
    return curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK;
}

void http_cleanup(void)
{
    curl_global_cleanup();
}

void http_set_verify(bool verify)
{
    g_verify = verify;
}

static size_t write_cb(char *data, size_t size, size_t nmemb, void *userp)
{
    std::string *out = static_cast<std::string *>(userp);
    out->append(data, size * nmemb);
    return size * nmemb;
}

struct Sink
{
    HttpSinkFn fn;
    void *user;
};

static size_t sink_cb(char *data, size_t size, size_t nmemb, void *userp)
{
    Sink *s = static_cast<Sink *>(userp);
    return s->fn(data, size * nmemb, s->user) ? size * nmemb : 0;  // 0 aborts
}

static HttpResponse perform(const char *method, const std::string &url,
                            const std::string *post_body, const HttpHeaders &headers,
                            Sink *sink = NULL)
{
    HttpResponse resp;

    CURL *curl = curl_easy_init();
    if (curl == NULL)
    {
        resp.error = "curl_easy_init failed";
        return resp;
    }

    char errbuf[CURL_ERROR_SIZE] = { 0 };

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    if (sink)
    {
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, sink_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, sink);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        // Big files on slow WiFi: no overall limit, but give up when stalled.
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 256L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    }
    else
    {
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
    }
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetrosaveDS");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);

    if (g_verify)
    {
        struct curl_blob blob;
        blob.data = (void *)CA_BUNDLE;
        blob.len = sizeof(CA_BUNDLE);
        blob.flags = CURL_BLOB_NOCOPY;
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }
    else
    {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    struct curl_slist *list = NULL;
    for (const std::string &h : headers)
        list = curl_slist_append(list, h.c_str());
    if (list)
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);

    if (post_body)
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body->data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)post_body->size());
    }
    if (method)
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);

    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_OK)
    {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status);
    }
    else
    {
        resp.status = 0;
        resp.error = errbuf[0] ? errbuf : curl_easy_strerror(res);
    }

    if (list)
        curl_slist_free_all(list);
    curl_easy_cleanup(curl);

    return resp;
}

HttpResponse http_get(const std::string &url, const HttpHeaders &headers)
{
    return perform(NULL, url, NULL, headers);
}

HttpResponse http_post(const std::string &url, const std::string &body,
                       const HttpHeaders &headers)
{
    return perform(NULL, url, &body, headers);
}

HttpResponse http_post_form(const std::string &url, const FormFields &fields)
{
    std::string body;
    for (const auto &f : fields)
    {
        if (!body.empty())
            body += '&';
        char *k = curl_easy_escape(NULL, f.first.c_str(), (int)f.first.size());
        char *v = curl_easy_escape(NULL, f.second.c_str(), (int)f.second.size());
        body += k;
        body += '=';
        body += v;
        curl_free(k);
        curl_free(v);
    }

    return perform(NULL, url, &body,
                   { "Content-Type: application/x-www-form-urlencoded" });
}

HttpResponse http_request(const char *method, const std::string &url,
                          const std::string *body, const HttpHeaders &headers)
{
    return perform(method, url, body, headers);
}

HttpResponse http_download(const std::string &url, HttpSinkFn fn, void *user)
{
    Sink sink = { fn, user };
    return perform(NULL, url, NULL, {}, &sink);
}

std::string url_escape(const std::string &s)
{
    char *e = curl_easy_escape(NULL, s.c_str(), (int)s.size());
    std::string out = e ? e : "";
    curl_free(e);
    return out;
}
