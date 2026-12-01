// End-to-end check of the desktop account API against a CrossDesk Server.
//
//   CROSSDESK_TEST_SERVER=https://localhost:19447 \
//   CROSSDESK_TEST_ADMIN=root:admin-secret \
//   SSL_CERT_FILE=/path/to/server/cert.pem  account_api_test
//
// The server must run with ADMIN_USERNAME/ADMIN_PASSWORD so the test can
// approve its registration. Without CROSSDESK_TEST_SERVER the test is skipped.
#include "account/account_api.h"

#include <httplib.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>

namespace {
int failures = 0;

void Expect(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

// Approves `username` through the administrator API, as the dashboard does.
bool Approve(const std::string& base, const std::string& admin, const std::string& username) {
  const auto colon = admin.find(':');
  httplib::Client client(base);
  if (const char* ca = std::getenv("SSL_CERT_FILE")) client.set_ca_cert_path(ca);
  const auto login = client.Post("/api/admin/login",
      nlohmann::json{{"username", admin.substr(0, colon)},
                     {"password", admin.substr(colon + 1)}}.dump(),
      "application/json");
  if (!login || login->status != 200) return false;
  const auto cookie = login->get_header_value("Set-Cookie");
  const httplib::Headers session{{"Cookie", cookie.substr(0, cookie.find(';'))}};
  const auto csrf = client.Get("/api/admin/data-session", session);
  const auto list = client.Get("/api/admin/accounts?status=pending&search=" + username, session);
  if (!csrf || !list || csrf->status != 200 || list->status != 200) return false;
  const auto items = nlohmann::json::parse(list->body)["items"];
  if (items.empty()) return false;
  auto headers = session;
  headers.emplace("X-CrossDesk-CSRF",
                  nlohmann::json::parse(csrf->body)["csrf_token"].get<std::string>());
  const auto approved = client.Post("/api/admin/accounts", headers,
      nlohmann::json{{"action", "approve"}, {"id", items[0]["id"]}}.dump(),
      "application/json");
  return approved && approved->status == 200;
}
}  // namespace

int main() {
  const char* server = std::getenv("CROSSDESK_TEST_SERVER");
  const char* admin = std::getenv("CROSSDESK_TEST_ADMIN");
  if (!server || !*server || !admin || !*admin) {
    std::cout << "account_api_test skipped: set CROSSDESK_TEST_SERVER and CROSSDESK_TEST_ADMIN\n";
    return 0;
  }
  using namespace crossdesk::account;
  const std::string base = server;
  Expect(ValidBaseUrl(base), "test server URL is accepted");
  Expect(!ValidBaseUrl("http://example.com") && !ValidBaseUrl("https://a/b"),
         "only bare https origins are accepted");

  const auto config = FetchClientConfig(base);
  Expect(config.ok() && config.value->signal_host == "localhost" &&
             config.value->signal_port > 0 && config.value->account_required,
         "client configuration is provisioned: " + config.error.code);

  const auto username = "tester" + std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count() % 1000000);
  Expect(Register(base, username, "password123", "Tester", "e2e").ok(), "registration accepted");
  const auto duplicate = Register(base, username, "password123", "Tester", "");
  Expect(!duplicate.ok() && duplicate.error.code == "username_taken", "duplicate username");

  const ClientInfo client{"linux", "test", "123456789"};
  auto login = Login(base, username, "password123", client);
  Expect(!login.ok() && login.error.code == "account_pending", "pending account cannot sign in");
  Expect(Approve(base, admin, username), "administrator approval");

  login = Login(base, username, "wrong-password", client);
  Expect(!login.ok() && login.error.status == 401 && login.error.code == "invalid_credentials",
         "wrong password is rejected");
  login = Login(base, username, "password123", client);
  Expect(login.ok() && login.value->token.size() == 64 &&
             login.value->account.username == username &&
             login.value->account.display_name == "Tester",
         "approved account signs in: " + login.error.code);
  if (!login.ok()) return 1;
  const auto token = login.value->token;

  const auto current = CurrentSession(base, token);
  Expect(current.ok() && current.value->account.username == username, "session is valid");
  Expect(ChangePassword(base, token, "password123", "password456").ok(), "password changed");
  Expect(Login(base, username, "password456", client).ok(), "new password signs in");
  Logout(base, token);
  const auto revoked = CurrentSession(base, token);
  Expect(!revoked.ok() && revoked.error.status == 401, "signed-out token is revoked");

  const auto offline = FetchClientConfig("https://127.0.0.1:1");
  Expect(!offline.ok() && offline.error.status == 0 && offline.error.code == "network_error",
         "unreachable server reports a network error");

  if (failures == 0) std::cout << "account_api_test passed\n";
  return failures == 0 ? 0 : 1;
}
