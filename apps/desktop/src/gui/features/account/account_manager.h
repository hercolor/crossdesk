/*
 * Signed-in user of the desktop client. Controller features require a
 * session when the server demands one; hosting never does.
 */

#ifndef _ACCOUNT_MANAGER_H_
#define _ACCOUNT_MANAGER_H_

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>

#include "account/account_api.h"

namespace crossdesk {

class AccountManager {
 public:
  explicit AccountManager(std::filesystem::path session_file);
  ~AccountManager();
  AccountManager(const AccountManager&) = delete;
  AccountManager& operator=(const AccountManager&) = delete;

  // Selects the account server and restores a session saved for it.
  void Configure(const std::string& base_url);
  void SetRequired(bool required) { required_ = required; }
  void SetRegistrationEnabled(bool enabled) { registration_ = enabled; }

  bool Configured() const { return !base_url_.empty(); }
  bool Required() const { return required_; }
  bool RegistrationEnabled() const { return registration_; }
  bool SignedIn() const { return signed_in_; }
  // Controller features are available without an account only when the
  // server explicitly says accounts are optional.
  bool AllowsControl() const { return !required_ || signed_in_; }
  bool Busy() const { return task_.valid(); }
  const std::string& username() const { return username_; }
  const std::string& display_name() const { return display_name_; }
  // Error codes come from the server (e.g. "invalid_credentials") or are
  // "network_error" / "not_configured". Notices: "registered", "expired",
  // "password_changed".
  const std::string& error() const { return error_; }
  const std::string& notice() const { return notice_; }
  int retry_after() const { return retry_after_; }
  void ClearMessages();

  // Thread safe: used while signing controller connections in.
  std::string Token() const;
  // Thread safe: the server rejected this token on a signaling connection.
  void OnTokenRejected() { token_rejected_ = true; }

  bool RequestLogin(const std::string& username, const std::string& password,
                    const account::ClientInfo& client);
  bool RequestRegister(const std::string& username, const std::string& password,
                       const std::string& display_name, const std::string& note);
  bool RequestPasswordChange(const std::string& old_password,
                             const std::string& new_password);
  void SignOut();

  // Applies completed background work on the UI thread. Returns true when
  // anything visible changed.
  bool Poll();
  // True once after the session ended, so live controller sessions close.
  bool TakeSessionEnded();

 private:
  enum class Operation { None, Validate, Login, Register, ChangePassword };
  struct Outcome {
    Operation operation = Operation::None;
    account::ApiResult<account::Session> session;
    account::ApiResult<bool> acknowledged;
  };

  bool Start(Operation operation, std::function<Outcome()> work);
  void Adopt(const account::Session& session);
  void ClearSession(const char* notice);
  void Save() const;
  void Load();

  std::filesystem::path session_file_;
  std::string base_url_;
  bool required_ = true;
  bool registration_ = true;
  bool signed_in_ = false;
  bool session_ended_ = false;
  std::string username_, display_name_;
  int64_t account_id_ = 0, expires_at_ = 0;
  std::string error_, notice_;
  int retry_after_ = 0;
  std::future<Outcome> task_;
  std::atomic<bool> token_rejected_{false};
  mutable std::mutex token_mutex_;
  std::string token_;
};

// Fetches GET /api/client/config at startup and retries until it succeeds.
class ClientProvisioning {
 public:
  ~ClientProvisioning();
  void Start(const std::string& base_url);
  // Returns each successful response once.
  std::optional<account::ClientConfig> Poll();
  bool Succeeded() const { return succeeded_; }
  const std::string& base_url() const { return base_url_; }

 private:
  std::string base_url_;
  std::future<account::ApiResult<account::ClientConfig>> task_;
  std::chrono::steady_clock::time_point next_attempt_{};
  std::chrono::seconds backoff_{2};
  bool succeeded_ = false;
};

}  // namespace crossdesk

#endif
