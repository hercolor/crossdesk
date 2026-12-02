// Verifies signed update metadata against the build's download origin.
//
//   update_core_test                  self-contained checks with a throwaway key
//   update_core_test version.json     also verifies every signed desktop download
//                                     in a manifest from scripts/publish_release.py
//                                     against the public key built into clients
#include "updater/update_core.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace crossdesk::updater;

int failures = 0;

void Expect(const char* name, bool condition) {
  if (!condition) {
    std::cerr << "Failed: " << name << '\n';
    ++failures;
  }
}

std::string Hex(const unsigned char* data, std::size_t size) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  for (std::size_t i = 0; i < size; ++i) {
    result += digits[data[i] >> 4];
    result += digits[data[i] & 15];
  }
  return result;
}

struct Signer {
  std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key{nullptr, EVP_PKEY_free};

  Signer() {
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(
        EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
    EVP_PKEY* generated = nullptr;
    if (!context || EVP_PKEY_keygen_init(context.get()) != 1 ||
        EVP_PKEY_keygen(context.get(), &generated) != 1)
      throw std::runtime_error("Cannot generate a test key");
    key.reset(generated);
  }

  std::string PublicKey() const {
    unsigned char raw[32];
    std::size_t size = sizeof(raw);
    EVP_PKEY_get_raw_public_key(key.get(), raw, &size);
    return Hex(raw, size);
  }

  std::string Envelope(const nlohmann::json& payload_json) const {
    const auto payload = payload_json.dump();
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(),
                                                                    EVP_MD_CTX_free);
    unsigned char signature[64];
    std::size_t size = sizeof(signature);
    if (!context || EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1 ||
        EVP_DigestSign(context.get(), signature, &size,
                       reinterpret_cast<const unsigned char*>(payload.data()), payload.size()) != 1)
      throw std::runtime_error("Cannot sign the test payload");
    return nlohmann::json{{"payload", payload}, {"signature", Hex(signature, size)}}.dump();
  }
};

nlohmann::json Payload(const std::string& filename, const std::string& url) {
  return {{"schema", 1}, {"platform", "windows-x64"}, {"version", "2.0.0-20261202"},
          {"filename", filename}, {"url", url}, {"size", 1000},
          {"sha256", std::string(64, 'a')}};
}

bool Accepts(const std::string& envelope, const std::string& key,
             const std::string& platform = "windows-x64",
             const std::string& current = "1.0.0") {
  try {
    VerifyEnvelope(envelope, key, platform, current);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void SelfContained() {
  Expect("download origin is configured", !DownloadOrigin().empty());
  Expect("download page is the origin with a slash", DownloadPage() == DownloadOrigin() + "/");

  const Signer signer;
  const std::string filename = "ttremote-win-x64-v2.0.0-20261202.exe";
  const std::string url = DownloadPage() + filename;
  const auto envelope = signer.Envelope(Payload(filename, url));
  Expect("a signed package on the download server is accepted",
         Accepts(envelope, signer.PublicKey()));
  Expect("a different key is rejected", !Accepts(envelope, Signer().PublicKey()));
  Expect("another platform is rejected", !Accepts(envelope, signer.PublicKey(), "macos-arm64"));
  Expect("a downgrade is rejected", !Accepts(envelope, signer.PublicKey(), "windows-x64", "3.0.0"));
  Expect("the upstream download host is rejected",
         !Accepts(signer.Envelope(Payload(filename, "https://downloads.crossdesk.cn/" + filename)),
                  signer.PublicKey()));
  Expect("upstream package names are rejected",
         !Accepts(signer.Envelope(Payload("crossdesk-win-x64-v2.0.0-20261202.exe",
                                          DownloadPage() + "crossdesk-win-x64-v2.0.0-20261202.exe")),
                  signer.PublicKey()));

  auto tampered = nlohmann::json::parse(envelope);
  auto payload = nlohmann::json::parse(tampered["payload"].get<std::string>());
  payload["size"] = 1001;
  tampered["payload"] = payload.dump();
  Expect("a modified payload is rejected", !Accepts(tampered.dump(), signer.PublicKey()));

  const nlohmann::json manifest = {
      {"downloads", {{"windows-x64", {{"version", "2.0.0-20261202"},
                                      {"filename", filename}, {"url", url}}}}}};
  Expect("the manifest URL is used for a matching package",
         DownloadUrl(manifest.dump(), "windows-x64", "2.0.0-20261202") == url);
  Expect("a mismatched package falls back to the download page",
         DownloadUrl(manifest.dump(), "windows-x64", "2.0.1-20261202") == DownloadPage());
}

void Manifest(const char* path) {
  std::ifstream file(path);
  const auto manifest = nlohmann::json::parse(
      std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
  Expect("the client has an update public key", PublicKey().size() == 64);
  int verified = 0;
  for (const auto& [platform, download] : manifest.at("downloads").items()) {
    if (!download.contains("update")) continue;
    const bool ok = Accepts(download.at("update").dump(), PublicKey(), platform, "0.0.1");
    std::cout << (ok ? "verified " : "REJECTED ") << platform << '\n';
    Expect("manifest envelope verifies with the built-in key", ok);
    const auto version = download.at("version").get<std::string>();
    Expect("manifest download URL matches the download origin",
           DownloadUrl(manifest.dump(), platform, version) != DownloadPage());
    ++verified;
  }
  Expect("manifest contains signed downloads", verified > 0);
}
}  // namespace

int main(int argc, char** argv) {
  try {
    SelfContained();
    if (argc > 1) Manifest(argv[1]);
  } catch (const std::exception& error) {
    std::cerr << "Unexpected exception: " << error.what() << '\n';
    return 2;
  }
  if (failures) return 1;
  std::cout << "update_core_test passed\n";
  return 0;
}
