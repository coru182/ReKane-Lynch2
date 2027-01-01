// reLynch: the app class for Kane & Lynch 2 (rex::ReXApp's hooks). Game-specific fixes (hooks, split-screen
// tweaks) go here once the game runs.

#pragma once

#include <rex/rex_app.h>

class Kl2App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Kl2App>(new Kl2App(ctx, "kl2", PPCImageConfig));
  }
};
