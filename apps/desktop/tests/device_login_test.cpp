// Checks that controller signaling logins carry the account token and that
// the server's ACCOUNT_REQUIRED refusal is reported to the account manager.
#include "runtime/device_login.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>

#include "runtime/trusted_devices.h"

namespace {
int failures = 0;

void Expect(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

nlohmann::json Prepare(crossdesk::DeviceLogin& login, const crossdesk::TrustedDevices& identity,
                       const std::string& user_id, const std::string& token) {
  char response[4096];
  const int size = login.Exchange(MiniRtcSignalExchangeStage::PrepareLogin,
                                  {{"type", "login"}, {"user_id", user_id}}, &identity, token,
                                  response, sizeof(response));
  return size > 0 ? nlohmann::json::parse(response, response + size) : nlohmann::json{};
}
}  // namespace

int main() {
  const auto directory = std::filesystem::temp_directory_path() /
      ("crossdesk_device_login_test_" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(directory);
  {
    crossdesk::TrustedDevices identity(directory / "trusted-devices", directory / "cache");

    crossdesk::DeviceLogin controller;
    auto request = Prepare(controller, identity, "C-123456789", "token-1");
    Expect(request.value("account_token", "") == "token-1",
           "controller login presents the account token");
    Expect(request.value("user_id", "") == "C-123456789", "controller identity is unchanged");

    crossdesk::DeviceLogin host;
    request = Prepare(host, identity, "123456789@Ab12Cd", "token-1");
    Expect(!request.contains("account_token"), "host login never carries the account token");

    crossdesk::DeviceLogin signed_out;
    request = Prepare(signed_out, identity, "C-123456789", "");
    Expect(!request.contains("account_token"), "no token is sent while signed out");

    // The server refuses the controller: the refusal is reported exactly once.
    char response[16];
    controller.Exchange(MiniRtcSignalExchangeStage::IncomingMessage,
                        {{"type", "login"}, {"status", "fail"}, {"error_code", "ACCOUNT_REQUIRED"},
                         {"user_id", ""}},
                        &identity, "token-1", response, sizeof(response));
    Expect(controller.TakeAccountRejected(), "ACCOUNT_REQUIRED is reported");
    Expect(!controller.TakeAccountRejected(), "the report is consumed once");
    Expect(!controller.IdentityRejected(),
           "an account refusal does not trigger device re-registration");
  }
  std::error_code ignored;
  std::filesystem::remove_all(directory, ignored);
  if (failures == 0) std::cout << "device_login_test passed\n";
  return failures == 0 ? 0 : 1;
}
