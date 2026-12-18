// Small HTTPS helper on top of libcurl + Mbed TLS.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

struct HttpResponse
{
    long status = 0;       // HTTP status code, 0 if the request failed
    std::string body;
    std::string error;     // libcurl error text if status == 0
};

using HttpHeaders = std::vector<std::string>;
using FormFields = std::vector<std::pair<std::string, std::string>>;

bool http_init(void);
void http_cleanup(void);

// When false, TLS certificates are not verified (debug only).
void http_set_verify(bool verify);

HttpResponse http_get(const std::string &url, const HttpHeaders &headers = {});
HttpResponse http_post(const std::string &url, const std::string &body,
                       const HttpHeaders &headers = {});
HttpResponse http_post_form(const std::string &url, const FormFields &fields);

// Any method (PATCH, DELETE...). body may be NULL.
HttpResponse http_request(const char *method, const std::string &url,
                          const std::string *body, const HttpHeaders &headers = {});

// Receives a download's data as it arrives. Return false to cancel.
typedef bool (*HttpSinkFn)(const char *data, size_t len, void *user);

// GET that hands the body to sink instead of keeping it in memory, for files
// too big for RAM. Follows redirects. The response body stays empty.
HttpResponse http_download(const std::string &url, HttpSinkFn sink, void *user);

std::string url_escape(const std::string &s);
