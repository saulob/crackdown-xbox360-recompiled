#include "launcher_http.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace crackdown {
namespace {

constexpr size_t kMaxResponseBytes = 256 * 1024;

bool HasContentType(const std::vector<std::pair<std::string, std::string>>& headers) {
  for (const auto& header : headers) {
    if (header.first.size() == 12 &&
        (header.first[0] == 'C' || header.first[0] == 'c') &&
        (header.first[1] == 'O' || header.first[1] == 'o') &&
        (header.first[2] == 'N' || header.first[2] == 'n') &&
        (header.first[3] == 'T' || header.first[3] == 't') &&
        (header.first[4] == 'E' || header.first[4] == 'e') &&
        (header.first[5] == 'N' || header.first[5] == 'n') &&
        (header.first[6] == 'T' || header.first[6] == 't') &&
        (header.first[7] == '-') &&
        (header.first[8] == 'T' || header.first[8] == 't') &&
        (header.first[9] == 'Y' || header.first[9] == 'y') &&
        (header.first[10] == 'P' || header.first[10] == 'p') &&
        (header.first[11] == 'E' || header.first[11] == 'e')) {
      return true;
    }
  }
  return false;
}

}  // namespace

#if defined(_WIN32)

HttpResponse HttpPost(const std::string& url, const std::string& body,
                      const std::vector<std::pair<std::string, std::string>>& headers, int timeout_ms,
                      std::string* error) {
  HttpResponse response;
  if (error) error->clear();

  const int wlen = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
  std::wstring wurl(wlen > 0 ? size_t(wlen - 1) : 0, L'\0');
  if (wlen > 1) MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wurl.data(), wlen);
  URL_COMPONENTSW parts{};
  parts.dwStructSize = sizeof(parts);
  wchar_t host[256], path[4096];
  parts.lpszHostName = host;
  parts.dwHostNameLength = 256;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 4096;
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) {
    if (error) *error = "Not a valid web address.";
    return response;
  }

  HINTERNET session = WinHttpOpen(L"TRG-Launcher/1.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    session = WinHttpOpen(L"TRG-Launcher/1.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (!session) {
    if (error) *error = "Could not start the request.";
    return response;
  }
  WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

  if (HINTERNET conn = WinHttpConnect(session, host, parts.nPort, 0)) {
    const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    if (HINTERNET req = WinHttpOpenRequest(conn, L"POST", path, nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags)) {
      // Never follow a redirect: the request body can carry a private receipt, and the report service never redirects.
      DWORD disable = WINHTTP_DISABLE_REDIRECTS;
      WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));
      std::wstring extra;
      if (!HasContentType(headers)) extra += L"Content-Type: application/json\r\n";
      for (const auto& header : headers) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, header.first.c_str(), -1, nullptr, 0);
        const int v = MultiByteToWideChar(CP_UTF8, 0, header.second.c_str(), -1, nullptr, 0);
        if (n > 0 && v > 0) {
          std::wstring wh(n > 0 ? size_t(n - 1) : 0, L'\0'), wv(v > 0 ? size_t(v - 1) : 0, L'\0');
          if (n > 1) MultiByteToWideChar(CP_UTF8, 0, header.first.c_str(), -1, wh.data(), n);
          if (v > 1) MultiByteToWideChar(CP_UTF8, 0, header.second.c_str(), -1, wv.data(), v);
          extra += wh + L": " + wv + L"\r\n";
        }
      }
      const DWORD body_len = static_cast<DWORD>(body.size());
      const void* body_ptr = body.empty() ? nullptr : body.data();
      if (WinHttpAddRequestHeaders(req, extra.empty() ? L"" : extra.c_str(), extra.empty() ? 0 : (DWORD)-1,
                                   WINHTTP_ADDREQ_FLAG_ADD_IF_NEW) &&
          WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, const_cast<void*>(body_ptr), body_len, body_len,
                             0) &&
          WinHttpReceiveResponse(req, nullptr)) {
        DWORD code = 0, len = sizeof(code);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &len,
                                nullptr)) {
          response.status = int(code);
          char buffer[4096];
          DWORD read = 0;
          while (response.body.size() < kMaxResponseBytes &&
                 WinHttpReadData(req, buffer, sizeof(buffer), &read) && read) {
            response.body.append(buffer, read);
          }
        } else if (error) {
          *error = "The server did not answer.";
        }
      } else if (error) {
        *error = "Could not reach the server. Check your internet connection and try again.";
      }
      WinHttpCloseHandle(req);
    }
    WinHttpCloseHandle(conn);
  } else if (error) {
    *error = "Could not reach the server. Check your internet connection and try again.";
  }
  WinHttpCloseHandle(session);
  return response;
}

#else

HttpResponse HttpPost(const std::string& url, const std::string& body,
                      const std::vector<std::pair<std::string, std::string>>& headers, int timeout_ms,
                      std::string* error) {
  HttpResponse response;
  if (error) error->clear();
  if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
    if (error) *error = "Not a valid web address.";
    return response;
  }
  for (char c : url) {
    if ((unsigned char)c < 0x21 || c == 0x7F) {
      if (error) *error = "Not a valid web address.";
      return response;
    }
  }

  std::error_code ec;
  const std::filesystem::path tmp_base = std::filesystem::temp_directory_path(ec);
  if (ec) {
    if (error) *error = "Could not open a temporary file.";
    return response;
  }
  std::string tmpl = (tmp_base / "crackdown_report_XXXXXX").string();
  char* created = mkdtemp(tmpl.data());
  if (!created) {
    if (error) *error = "Could not open a temporary file.";
    return response;
  }
  chmod(created, 0700);
  const std::filesystem::path dir(created);
  const std::filesystem::path body_file = dir / "body.bin";
  const std::filesystem::path resp_file = dir / "resp.bin";

  auto cleanup = [&]() {
    std::error_code ignore;
    std::filesystem::remove(body_file, ignore);
    std::filesystem::remove(resp_file, ignore);
    std::filesystem::remove(dir, ignore);
  };

  {
    FILE* f = std::fopen(body_file.string().c_str(), "wb");
    if (!f) {
      cleanup();
      if (error) *error = "Could not write the request.";
      return response;
    }
    chmod(body_file.string().c_str(), 0600);
    const bool wrote = body.empty() || std::fwrite(body.data(), 1, body.size(), f) == body.size();
    std::fclose(f);
    if (!wrote) {
      cleanup();
      if (error) *error = "Could not write the request.";
      return response;
    }
  }

  const int timeout_sec = std::max(1, (timeout_ms + 999) / 1000);
  const std::string timeout_str = std::to_string(timeout_sec);
  std::vector<std::string> args = {
      "curl",
      "-sS",
      "--proto",
      "=https,http",
      "--max-redirs",
      "0",
      "--connect-timeout",
      timeout_str,
      "--max-time",
      timeout_str,
      "-o",
      resp_file.string(),
      "-w",
      "%{http_code}",
      "-X",
      "POST",
  };
  if (!HasContentType(headers)) {
    args.push_back("-H");
    args.push_back("Content-Type: application/json");
  }
  for (const auto& header : headers) {
    const std::string field = header.first + ": " + header.second;
    bool safe = true;
    for (char c : field) {
      if (c == '\n' || c == '\r' || (unsigned char)c < 0x20) safe = false;
    }
    if (safe) {
      args.push_back("-H");
      args.push_back(field);
    }
  }
  args.push_back("--data-binary");
  args.push_back("@" + body_file.string());
  args.push_back("--");
  args.push_back(url);

  int pipefd[2]{-1, -1};
  if (pipe(pipefd) != 0) {
    cleanup();
    if (error) *error = "Could not start the request.";
    return response;
  }
  const pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    cleanup();
    if (error) *error = "Could not start the request.";
    return response;
  }
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    execvp("curl", argv.data());
    _exit(127);
  }
  close(pipefd[1]);
  std::string status_text;
  char buf[256];
  for (ssize_t n; (n = read(pipefd[0], buf, sizeof(buf))) > 0;) {
    status_text.append(buf, size_t(n));
  }
  close(pipefd[0]);
  int wstatus = 0;
  while (waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {}
  const bool exec_missing = WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 127;
  const int status = WIFEXITED(wstatus) ? WEXITSTATUS(wstatus) : -1;
  response.status = std::atoi(status_text.c_str());

  if (status == 0 && response.status != 0) {
    FILE* r = std::fopen(resp_file.string().c_str(), "rb");
    if (r) {
      char rbuf[4096];
      size_t got = 0;
      while (response.body.size() < kMaxResponseBytes && (got = std::fread(rbuf, 1, sizeof(rbuf), r)) > 0) {
        response.body.append(rbuf, got);
      }
      std::fclose(r);
    }
  } else if (error) {
    *error = exec_missing ? "curl is needed to send the report. Install it with your package manager."
                          : "Could not reach the server. Check your internet connection and try again.";
  }
  cleanup();
  return response;
}

#endif

std::string Base64Encode(const uint8_t* data, size_t size) {
  static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((size + 2) / 3) * 4);
  size_t i = 0;
  for (; i + 3 <= size; i += 3) {
    const uint32_t n = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8) | uint32_t(data[i + 2]);
    out.push_back(kTable[(n >> 18) & 0x3F]);
    out.push_back(kTable[(n >> 12) & 0x3F]);
    out.push_back(kTable[(n >> 6) & 0x3F]);
    out.push_back(kTable[n & 0x3F]);
  }
  if (i < size) {
    uint32_t n = uint32_t(data[i]) << 16;
    const bool two = i + 1 < size;
    if (two) n |= uint32_t(data[i + 1]) << 8;
    out.push_back(kTable[(n >> 18) & 0x3F]);
    out.push_back(kTable[(n >> 12) & 0x3F]);
    out.push_back(two ? kTable[(n >> 6) & 0x3F] : '=');
    out.push_back('=');
  }
  return out;
}

}  // namespace crackdown
