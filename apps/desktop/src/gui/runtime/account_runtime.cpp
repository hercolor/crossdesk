#include "runtime/gui_runtime.h"
#include "path_manager.h"
#include "signal_server_settings.h"
#include "rd_log.h"

namespace crossdesk {

void GuiRuntime::InitializeAccount() {
  const auto base_url = account::ProvisionBaseUrl();
  account_ = std::make_unique<AccountManager>(path_manager_->GetConfigPath() /
                                              "account_session.json");
  account_->Configure(base_url);
  provisioning_.Start(base_url);
  if (base_url.empty())
    LOG_ERROR("This build has no provisioning server; set CROSSDESK_PROVISION_URL");
  else
    LOG_INFO("Provisioning server: {}", base_url);
}

bool GuiRuntime::ApplyClientConfig(const account::ClientConfig& config) {
  account_->SetRequired(config.account_required);
  account_->SetRegistrationEnabled(config.registration);
  const auto previous = GetSignalServerSettings(*config_center_);
  // The provisioned endpoint occupies the self-hosted slot, so its identity,
  // history and Windows host profile follow the existing server switching.
  if (config_center_->SetServerEndpoint(config.signal_host, config.signal_port) != 0 ||
      config_center_->SetSelfHosted(true) != 0) {
    LOG_ERROR("Cannot store the provisioned signaling server {}:{}",
              config.signal_host, config.signal_port);
    return false;
  }
  const bool changed = previous != GetSignalServerSettings(*config_center_);
  if (changed)
    LOG_INFO("Signaling server provisioned: {}:{}", config.signal_host,
             config.signal_port);
  return changed;
}

}  // namespace crossdesk
