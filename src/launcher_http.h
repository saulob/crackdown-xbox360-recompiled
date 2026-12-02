// One write-capable POST for the Bug Report page. trg::HttpGet is GET-only, so this adds the single verb the report
// API needs without touching the vendored TRG Launcher; the transport mirrors trg's download.cpp (WinHTTP on Windows,
// the system curl on Linux), so no new link dependency is introduced.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace crackdown {

struct HttpResponse {
  int status = 0;  // the HTTP status code, 0 only on a transport failure
  std::string body;
};

// POSTs `body` (already-encoded request bytes) to `url`. `headers` are added verbatim (the caller sets at least
// Content-Type: application/json); a Content-Type is supplied by default when none is given. Returns the status and
// the full response body (capped at 256 KB). On a transport failure `status` is 0 and `error` holds the reason; any
// HTTP answer, success or error, is reported through `status`/`body` with `error` left empty. Blocks up to about
// `timeout_ms` per step.
HttpResponse HttpPost(const std::string& url, const std::string& body,
                      const std::vector<std::pair<std::string, std::string>>& headers, int timeout_ms,
                      std::string* error);

// Standard base64 (with padding) of `size` bytes, as the crash-dump upload path expects.
std::string Base64Encode(const uint8_t* data, size_t size);

}  // namespace crackdown
