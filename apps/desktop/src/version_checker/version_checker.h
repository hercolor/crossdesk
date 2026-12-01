/*
 * @Author: DI JUNKUN
 * @Date: 2025-11-11
 * Copyright (c) 2025 by DI JUNKUN, All Rights Reserved.
 */

#ifndef _VERSION_CHECKER_H_
#define _VERSION_CHECKER_H_

#include <nlohmann/json_fwd.hpp>
#include <app_version.h>

#include <string>

namespace crossdesk {

std::optional<VersionInfo> ParseVersionInfo(const nlohmann::json& json);
// The manifest URL comes from the provisioning server. While it is empty,
// CheckUpdate makes no request and reports no update.
void SetUpdateManifestUrl(const std::string& url);
std::optional<VersionInfo> CheckUpdate();

}  // namespace crossdesk

#endif
