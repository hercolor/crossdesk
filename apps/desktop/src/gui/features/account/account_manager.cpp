#include "features/account/account_manager.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <nlohmann/json.hpp>

#include "private_file.h"
#include "rd_log.h"

namespace crossdesk {
namespace {
using json = nlohmann::json;

int64_t NowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

template <typename T>
bool Ready(const std::future<T>& task) {
  return task.valid() &&
         task.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
}  // namespace

AccountManager::AccountManager(std::filesystem::path session_file)
    : session_file_(std::move(session_file)) {}

AccountManager::~AccountManager() {
  // Requests are bounded by the HTTP client's timeouts.
  if (task_.valid()) task_.wait();
}

void AccountManager::Configure(const std::string& base_url) {
  if (base_url == base_url_) return;
  base_url_ = base_url;
  Load();
}

void AccountManager::ClearMessages() {
  error_.clear();
  notice_.clear();
  retry_after_ = 0;
}

std::string AccountManager::Token() const {
  std::lock_guard<std::mutex> lock(token_mutex_);
  return token_;
}

bool AccountManager::Start(Operation operation, std::function<Outcome()> work) {
  if (task_.valid()) return false;
  if (base_url_.empty()) {
    error_ = "not_configured";
    return false;
  }
  error_.clear();
  retry_after_ = 0;
  if (operation != Operation::Validate) notice_.clear();
  task_ = std::async(std::launch::async, [operation, work = std::move(work)] {
    auto outcome = work();
    outcome.operation = operation;
    return outcome;
  });
  return true;
}

bool AccountManager::RequestLogin(const std::string& username,
                                  const std::string& password,
                                  const account::ClientInfo& client) {
  const auto base = base_url_;
  return Start(Operation::Login, [base, username, password, client] {
    Outcome outcome;
    outcome.session = account::Login(base, username, password, client);
    return outcome;
  });
}

bool AccountManager::RequestRegister(const std::string& username,
                                     const std::string& password,
                                     const std::string& display_name,
                                     const std::string& note) {
  const auto base = base_url_;
  return Start(Operation::Register, [base, username, password, display_name, note] {
    Outcome outcome;
    outcome.acknowledged =
        account::Register(base, username, password, display_name, note);
    return outcome;
  });
}

bool AccountManager::RequestPasswordChange(const std::string& old_password,
                                           const std::string& new_password) {
  if (!signed_in_) return false;
  const auto base = base_url_;
  const auto token = Token();
  return Start(Operation::ChangePassword, [base, token, old_password, new_password] {
    Outcome outcome;
    outcome.acknowledged =
        account::ChangePassword(base, token, old_password, new_password);
    return outcome;
  });
}

void AccountManager::SignOut() {
  if (!signed_in_) return;
  const auto base = base_url_;
  const auto token = Token();
  // Revoke on the server without delaying the local sign-out.
  std::thread([base, token] { account::Logout(base, token); }).detach();
  ClearSession(nullptr);
}

bool AccountManager::Poll() {
  bool changed = false;
  if (token_rejected_.exchange(false) && signed_in_) {
    LOG_WARN("The server rejected the account session; signing out");
    ClearSession("expired");
    changed = true;
  }
  if (!Ready(task_)) return changed;
  Outcome outcome;
  try {
    outcome = task_.get();
  } catch (const std::exception& error) {
    LOG_ERROR("Account request failed: {}", error.what());
    error_ = "network_error";
    return true;
  }
  switch (outcome.operation) {
    case Operation::Login:
      if (outcome.session.ok()) {
        Adopt(*outcome.session.value);
        LOG_INFO("Signed in as [{}]", username_);
      } else {
        error_ = outcome.session.error.code;
        retry_after_ = outcome.session.error.retry_after;
      }
      break;
    case Operation::Validate:
      if (outcome.session.ok()) {
        // Keep the token; refresh what the server reports about the account.
        display_name_ = outcome.session.value->account.display_name;
        expires_at_ = outcome.session.value->expires_at;
        Save();
      } else if (outcome.session.error.status == 401 && signed_in_) {
        LOG_WARN("The saved account session is no longer valid");
        ClearSession("expired");
      }
      // Network failures keep the saved session; signaling re-validates it.
      break;
    case Operation::Register:
      if (outcome.acknowledged.ok()) notice_ = "registered";
      else {
        error_ = outcome.acknowledged.error.code;
        retry_after_ = outcome.acknowledged.error.retry_after;
      }
      break;
    case Operation::ChangePassword:
      if (outcome.acknowledged.ok()) notice_ = "password_changed";
      else if (outcome.acknowledged.error.status == 401) ClearSession("expired");
      else {
        error_ = outcome.acknowledged.error.code;
        retry_after_ = outcome.acknowledged.error.retry_after;
      }
      break;
    case Operation::None:
      break;
  }
  return true;
}

bool AccountManager::TakeSessionEnded() {
  const bool ended = session_ended_;
  session_ended_ = false;
  return ended;
}

void AccountManager::Adopt(const account::Session& session) {
  {
    std::lock_guard<std::mutex> lock(token_mutex_);
    token_ = session.token;
  }
  account_id_ = session.account.id;
  username_ = session.account.username;
  display_name_ = session.account.display_name;
  expires_at_ = session.expires_at;
  signed_in_ = true;
  error_.clear();
  notice_.clear();
  Save();
}

void AccountManager::ClearSession(const char* notice) {
  {
    std::lock_guard<std::mutex> lock(token_mutex_);
    token_.clear();
  }
  const bool was_signed_in = signed_in_;
  signed_in_ = false;
  account_id_ = expires_at_ = 0;
  username_.clear();
  display_name_.clear();
  notice_ = notice ? notice : "";
  if (was_signed_in) session_ended_ = true;
  std::error_code ignored;
  std::filesystem::remove(session_file_, ignored);
}

void AccountManager::Save() const {
  const json session = {{"version", 1},
                        {"server", base_url_},
                        {"token", Token()},
                        {"expires_at", expires_at_},
                        {"account",
                         {{"id", account_id_},
                          {"username", username_},
                          {"display_name", display_name_}}}};
  try {
    private_file::Write(session_file_, session.dump());
  } catch (const std::exception& error) {
    // The session still works for this run; the user signs in next time.
    LOG_ERROR("Failed to save the account session: {}", error.what());
  }
}

void AccountManager::Load() {
  {
    std::lock_guard<std::mutex> lock(token_mutex_);
    token_.clear();
  }
  signed_in_ = false;
  std::error_code exists_error;
  if (base_url_.empty() || !std::filesystem::exists(session_file_, exists_error)) return;
  json saved;
  try {
    saved = json::parse(private_file::Read(session_file_), nullptr, false);
  } catch (const std::exception& error) {
    LOG_WARN("Ignoring unreadable account session: {}", error.what());
    return;
  }
  if (!saved.is_object() || saved.value("version", 0) != 1 ||
      saved.value("server", "") != base_url_ || !saved.contains("account") ||
      !saved["account"].is_object())
    return;
  account::Session session;
  session.token = saved.value("token", "");
  session.expires_at = saved.value("expires_at", int64_t{0});
  session.account.id = saved["account"].value("id", int64_t{0});
  session.account.username = saved["account"].value("username", "");
  session.account.display_name = saved["account"].value("display_name", "");
  if (session.token.empty() || session.account.username.empty() ||
      session.expires_at <= NowSeconds())
    return;
  Adopt(session);
  LOG_INFO("Restored the account session of [{}]", username_);
  // Confirm the saved session in the background; keep it if offline.
  const auto base = base_url_;
  const auto token = session.token;
  Start(Operation::Validate, [base, token] {
    Outcome outcome;
    outcome.session = account::CurrentSession(base, token);
    return outcome;
  });
}

ClientProvisioning::~ClientProvisioning() {
  if (task_.valid()) task_.wait();
}

void ClientProvisioning::Start(const std::string& base_url) {
  base_url_ = base_url;
  succeeded_ = false;
  backoff_ = std::chrono::seconds(2);
  next_attempt_ = {};
}

std::optional<account::ClientConfig> ClientProvisioning::Poll() {
  if (base_url_.empty()) return std::nullopt;
  const auto now = std::chrono::steady_clock::now();
  if (!task_.valid()) {
    if (succeeded_ || now < next_attempt_) return std::nullopt;
    const auto base = base_url_;
    task_ = std::async(std::launch::async,
                       [base] { return account::FetchClientConfig(base); });
    return std::nullopt;
  }
  if (!Ready(task_)) return std::nullopt;
  auto result = task_.get();
  if (result.ok()) {
    succeeded_ = true;
    return result.value;
  }
  LOG_WARN("Fetching client configuration from [{}] failed ({}); retrying in {}s",
           base_url_, result.error.code, backoff_.count());
  next_attempt_ = now + backoff_;
  backoff_ = std::min(backoff_ * 2, std::chrono::seconds(60));
  return std::nullopt;
}

}  // namespace crossdesk
