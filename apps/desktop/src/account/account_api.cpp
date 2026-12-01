#include "account/account_api.h"

#include <httplib.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <nlohmann/json.hpp>

#include "rd_log.h"

#ifndef CROSSDESK_PROVISION_URL
#define CROSSDESK_PROVISION_URL ""
#endif

namespace crossdesk::account {
namespace {
using json = nlohmann::json;

#if defined(__linux__) && defined(CPPHTTPLIB_OPENSSL_SUPPORT)
std::string FirstExisting(const char* env, std::initializer_list<const char*> paths) {
  std::error_code ec;
  if (const char* value = std::getenv(env); value && *value &&
      std::filesystem::exists(value, ec))
    return value;
  for (const char* candidate : paths)
    if (std::filesystem::exists(candidate, ec)) return candidate;
  return {};
}

// OpenSSL's compiled-in locations depend on the build machine; point it at
// the distribution's trust store, as the update checker does.
void ConfigureCaCerts(httplib::Client& client) {
  const auto file = FirstExisting("SSL_CERT_FILE",
      {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
       "/etc/ssl/cert.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"});
  const auto directory = FirstExisting("SSL_CERT_DIR",
      {"/etc/ssl/certs", "/etc/pki/tls/certs", "/etc/openssl/certs"});
  if (!file.empty() || !directory.empty()) client.set_ca_cert_path(file, directory);
}
#else
void ConfigureCaCerts(httplib::Client&) {}
#endif

std::unique_ptr<httplib::Client> MakeClient(const std::string& base_url) {
  auto client = std::make_unique<httplib::Client>(base_url);
  client->set_connection_timeout(5);
  client->set_read_timeout(10);
  client->set_write_timeout(10);
  client->set_max_timeout(20000);
  client->set_follow_location(false);
  ConfigureCaCerts(*client);
  return client;
}

ApiError ErrorFrom(const httplib::Result& response) {
  ApiError error;
  if (!response) {
    error.code = "network_error";
    LOG_WARN("Account server request failed: {}", httplib::to_string(response.error()));
    return error;
  }
  error.status = response->status;
  const auto body = json::parse(response->body, nullptr, false);
  if (body.is_object()) {
    error.code = body.value("error", "");
    error.retry_after = body.value("retry_after", 0);
  }
  if (error.code.empty()) error.code = "http_" + std::to_string(response->status);
  return error;
}

httplib::Headers Bearer(const std::string& token) {
  return {{"Authorization", "Bearer " + token}};
}

httplib::Result PostJson(const std::string& base_url, const std::string& path,
                         const json& body, const std::string& token = {}) {
  auto client = MakeClient(base_url);
  return client->Post(path, token.empty() ? httplib::Headers{} : Bearer(token),
                      body.dump(), "application/json");
}

std::optional<AccountInfo> ParseAccount(const json& body) {
  const auto it = body.find("account");
  if (it == body.end() || !it->is_object()) return std::nullopt;
  AccountInfo account;
  account.id = it->value("id", int64_t{0});
  account.username = it->value("username", "");
  account.display_name = it->value("display_name", "");
  if (account.username.empty()) return std::nullopt;
  return account;
}

ApiResult<Session> ParseSession(const httplib::Result& response, bool expect_token) {
  ApiResult<Session> result;
  if (!response || response->status != 200) {
    result.error = ErrorFrom(response);
    return result;
  }
  const auto body = json::parse(response->body, nullptr, false);
  if (!body.is_object()) {
    result.error = {response->status, "invalid_response", 0};
    return result;
  }
  Session session;
  session.token = body.value("token", "");
  session.expires_at = body.value("expires_at", int64_t{0});
  const auto account = ParseAccount(body);
  if (!account || (expect_token && session.token.empty())) {
    result.error = {response->status, "invalid_response", 0};
    return result;
  }
  session.account = *account;
  result.value = std::move(session);
  return result;
}

ApiResult<bool> Acknowledge(const httplib::Result& response, int success_status) {
  ApiResult<bool> result;
  if (response && response->status == success_status) result.value = true;
  else result.error = ErrorFrom(response);
  return result;
}
}  // namespace

bool ValidBaseUrl(const std::string& url) {
  constexpr char kScheme[] = "https://";
  if (url.rfind(kScheme, 0) != 0 || url.size() <= sizeof(kScheme) - 1) return false;
  const auto rest = url.substr(sizeof(kScheme) - 1);
  return rest.find('/') == std::string::npos && rest.find('?') == std::string::npos &&
         rest.find('@') == std::string::npos &&
         std::none_of(rest.begin(), rest.end(),
                      [](unsigned char c) { return c <= ' ' || c == 0x7f; });
}

std::string ProvisionBaseUrl() {
  std::string url;
  if (const char* value = std::getenv("CROSSDESK_PROVISION_URL"); value && *value)
    url = value;
  else
    url = CROSSDESK_PROVISION_URL;
  while (!url.empty() && url.back() == '/') url.pop_back();
  if (!url.empty() && !ValidBaseUrl(url)) {
    LOG_ERROR("Ignoring invalid provisioning URL [{}]; an https://host[:port] URL is required", url);
    return {};
  }
  return url;
}

ApiResult<ClientConfig> FetchClientConfig(const std::string& base_url) {
  ApiResult<ClientConfig> result;
  auto client = MakeClient(base_url);
  const auto response = client->Get("/api/client/config");
  if (!response || response->status != 200) {
    result.error = ErrorFrom(response);
    return result;
  }
  const auto body = json::parse(response->body, nullptr, false);
  if (!body.is_object() || !body.contains("signal") || !body["signal"].is_object()) {
    result.error = {response->status, "invalid_response", 0};
    return result;
  }
  ClientConfig config;
  const auto& signal = body["signal"];
  config.signal_host = signal.value("host", "");
  config.signal_port = signal.value("port", 0);
  if (const auto it = body.find("account"); it != body.end() && it->is_object()) {
    config.account_required = it->value("required", true);
    config.registration = it->value("registration", true);
  }
  if (const auto it = body.find("update"); it != body.end() && it->is_object())
    config.update_manifest_url = it->value("manifest_url", "");
  config.min_client_version = body.value("min_client_version", "");
  if (config.signal_host.empty() || config.signal_port <= 0 || config.signal_port > 65535) {
    result.error = {response->status, "invalid_response", 0};
    return result;
  }
  result.value = std::move(config);
  return result;
}

ApiResult<Session> Login(const std::string& base_url, const std::string& username,
                         const std::string& password, const ClientInfo& client) {
  const json body = {{"username", username},
                     {"password", password},
                     {"client",
                      {{"platform", client.platform},
                       {"version", client.version},
                       {"device_id", client.device_id}}}};
  return ParseSession(PostJson(base_url, "/api/account/login", body), true);
}

ApiResult<bool> Register(const std::string& base_url, const std::string& username,
                         const std::string& password, const std::string& display_name,
                         const std::string& note) {
  const json body = {{"username", username},
                     {"password", password},
                     {"display_name", display_name},
                     {"note", note}};
  return Acknowledge(PostJson(base_url, "/api/account/register", body), 202);
}

ApiResult<Session> CurrentSession(const std::string& base_url, const std::string& token) {
  auto client = MakeClient(base_url);
  return ParseSession(client->Get("/api/account/me", Bearer(token)), false);
}

void Logout(const std::string& base_url, const std::string& token) {
  const auto response = PostJson(base_url, "/api/account/logout", json::object(), token);
  if (!response) LOG_WARN("Sign-out request did not reach the server");
}

ApiResult<bool> ChangePassword(const std::string& base_url, const std::string& token,
                               const std::string& old_password,
                               const std::string& new_password) {
  const json body = {{"old_password", old_password}, {"new_password", new_password}};
  return Acknowledge(PostJson(base_url, "/api/account/password", body, token), 200);
}

}  // namespace crossdesk::account
