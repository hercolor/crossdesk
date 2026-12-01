/*
 * Account and provisioning HTTP API of the CrossDesk server.
 */

#ifndef _ACCOUNT_API_H_
#define _ACCOUNT_API_H_

#include <cstdint>
#include <optional>
#include <string>

namespace crossdesk::account {

// status 0 means the request did not reach the server (network/TLS error).
struct ApiError {
  int status = 0;
  std::string code;
  int retry_after = 0;
};

template <typename T>
struct ApiResult {
  std::optional<T> value;
  ApiError error;
  bool ok() const { return value.has_value(); }
};

struct ClientConfig {
  std::string signal_host;
  int signal_port = 0;
  bool account_required = true;
  bool registration = true;
  std::string update_manifest_url;
  std::string min_client_version;
  bool operator==(const ClientConfig& other) const {
    return signal_host == other.signal_host && signal_port == other.signal_port &&
           account_required == other.account_required &&
           registration == other.registration &&
           update_manifest_url == other.update_manifest_url &&
           min_client_version == other.min_client_version;
  }
  bool operator!=(const ClientConfig& other) const { return !(*this == other); }
};

struct AccountInfo {
  int64_t id = 0;
  std::string username;
  std::string display_name;
};

struct Session {
  std::string token;
  int64_t expires_at = 0;
  AccountInfo account;
};

struct ClientInfo {
  std::string platform;
  std::string version;
  std::string device_id;
};

// https://host[:port] without a trailing slash. Empty when this build has no
// provisioning server; CROSSDESK_PROVISION_URL in the environment overrides it.
std::string ProvisionBaseUrl();
bool ValidBaseUrl(const std::string& url);

ApiResult<ClientConfig> FetchClientConfig(const std::string& base_url);
ApiResult<Session> Login(const std::string& base_url, const std::string& username,
                         const std::string& password, const ClientInfo& client);
// Success has no value beyond `ok()`; the account then awaits review.
ApiResult<bool> Register(const std::string& base_url, const std::string& username,
                         const std::string& password, const std::string& display_name,
                         const std::string& note);
// Returns the refreshed expiry with the account; token is left empty.
ApiResult<Session> CurrentSession(const std::string& base_url, const std::string& token);
void Logout(const std::string& base_url, const std::string& token);
ApiResult<bool> ChangePassword(const std::string& base_url, const std::string& token,
                               const std::string& old_password,
                               const std::string& new_password);

}  // namespace crossdesk::account

#endif
