// Renders the account sign-in surfaces offscreen and checks their wiring:
// the sign-in form replaces the connection form, submits the typed
// credentials, opens registration, and the menu offers sign-out.
// Set CROSSDESK_RENDER_DUMP_DIR to also write each frame as a PPM image.
#include "crossdesk_ui.h"
#include "slint_render_test_platform.h"
#include "ui/ui_localization.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace {
bool Check(bool value, const char* message) {
  if (!value) std::cerr << message << '\n';
  return value;
}

void Dump(const RenderTestWindow& screen, const std::string& name) {
  const char* directory = std::getenv("CROSSDESK_RENDER_DUMP_DIR");
  if (!directory || !*directory) return;
  std::ofstream out(std::string(directory) + "/" + name + ".ppm", std::ios::binary);
  out << "P6\n" << screen.extent.width << ' ' << screen.extent.height << "\n255\n";
  for (const auto& pixel : screen.pixels)
    out.put(static_cast<char>(pixel.r)).put(static_cast<char>(pixel.g)).put(static_cast<char>(pixel.b));
}

int Language() {
  const char* value = std::getenv("CROSSDESK_RENDER_LANGUAGE");
  return value && *value ? std::atoi(value) : 1;  // English by default.
}
}  // namespace

int main() {
  auto platform = std::make_unique<RenderTestPlatform>();
  auto* backend = platform.get();
  slint::platform::set_platform(std::move(platform));

  auto main = crossdesk::ui::MainWindow::create();
  crossdesk::ui_localization::ApplyMainWindowStrings(main, Language());
  main->set_language_index(Language());
  auto& screen = *backend->adapter;
  const float width = main->get_minimum_window_width();
  const float height = main->get_minimum_window_height();
  main->window().set_size(slint::LogicalSize({width, height}));
  main->set_local_id("123 456 789");
  main->set_local_password("Ab12Cd");
  main->show();
  screen.Settle();

  // The remote card sits right of the local card below the 40px toolbar.
  const int card_x = 20 + (int(width) - 56) / 2 + 16, card_y = 40;
  const int card_width = (int(width) - 56) / 2, card_height = 208;
  const auto connect_form = screen.Region(card_x, card_y, card_width, card_height);
  const auto recent = screen.Region(20, 300, int(width) - 40, 120);
  Dump(screen, "1-signed-in-connect");

  main->set_account_gate(true);
  screen.Settle();
  Dump(screen, "2-sign-in");
  if (!Check(screen.Region(card_x, card_y, card_width, card_height) != connect_form,
             "Signing out must replace the connection form with the sign-in form")) return 1;
  if (!Check(screen.Region(20, 300, int(width) - 40, 120) != recent,
             "Recent connections must be hidden while signed out")) return 2;

  std::string user, password;
  main->on_account_login([&](slint::SharedString u, slint::SharedString p) {
    user = std::string(u);
    password = std::string(p);
  });
  main->set_account_login_name("zhang.san");
  main->set_account_login_password("password123");
  screen.Settle();
  Dump(screen, "3-sign-in-filled");
  screen.Click(card_x + card_width / 2.f, card_y + 175.f);
  if (!Check(user == "zhang.san" && password == "password123",
             "The sign-in button must submit the typed credentials")) return 3;

  main->set_account_busy(true);
  main->set_account_error("Incorrect username or password");
  screen.Settle();
  Dump(screen, "4-sign-in-busy-error");
  main->set_account_busy(false);
  main->set_account_error("");

  // "Create account" is right-aligned on the card's title row.
  screen.Click(card_x + card_width - 40.f, card_y + 25.f);
  if (!Check(main->get_account_register_open(),
             "The registration link must open the registration dialog")) return 4;
  screen.Settle();
  Dump(screen, "5-register");
  main->set_account_register_open(false);

  int signed_out = 0;
  main->on_account_logout([&] { ++signed_out; });
  main->set_account_gate(false);
  main->set_account_signed_in(true);
  main->set_account_username("zhang.san");
  main->set_account_display_name("Zhang San");
  screen.Settle();
  screen.Click(width - 38, 20);  // Application menu.
  Dump(screen, "6-menu-signed-in");
  // Menu rows: 6px padding, 44px account summary, then "Sign out".
  screen.Click(width - 120, 40 + 6 + 44 + 15);
  if (!Check(signed_out == 1, "The application menu must offer sign-out")) return 5;

  std::cout << "Account UI rendering passed.\n";
  return 0;
}
