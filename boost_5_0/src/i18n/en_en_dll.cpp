/**
 * @file    en_en_dll.cpp
 * @module  I18N.EN
 * @purpose Boost 5.0 Ingilizce arayuz ve calisma zamani metin tablosu (UTF-8).
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstring>

namespace {

struct Entry {
  const char* key;
  const char* val;
};

static constexpr Entry kTable[] = {
  { "app.title",          "Boost 5.0 Development Environment" },
  { "app.ready",          "Ready" },
  { "menu.file",          "File" },
  { "menu.edit",          "Edit" },
  { "menu.build",         "Build" },
  { "menu.run",           "Run" },
  { "menu.packs",         "Packs" },
  { "menu.help",          "Help" },
  { "action.new",         "New Project" },
  { "action.open",        "Open" },
  { "action.save",        "Save" },
  { "action.build_exe",   "Build EXE" },
  { "action.build_dll",   "Build DLL" },
  { "action.build_bib",   "Build BIB" },
  { "action.verify",      "Verify" },
  { "action.update",      "Check Updates" },
  { "status.compiling",   "Compiling..." },
  { "status.ok",          "Operation completed" },
  { "status.error",       "An error occurred" },
  { "status.verified",    "CRC-64 and SHA-256 verified" },
  { "panel.explorer",     "Explorer" },
  { "panel.outline",      "Outline" },
  { "panel.console",      "Console" },
  { "panel.viewport3d",   "3D Viewport" },
  { "panel.inspector",    "Inspector" },
  { "panel.packs",        "Library Store" },
  { "auth.email",         "Email" },
  { "auth.password",      "Password" },
  { "auth.login",         "Sign In" },
  { "auth.signup",        "Sign Up" },
  { "lang.switch",        "Language" },
  { "lang.name",          "English (EN)" }
};

} // namespace

extern "C" {

B5_EN_API const char* b5_en_en_get(const char* key) {
  if (!key) { return ""; }
  for (const auto& e : kTable) {
    if (std::strcmp(e.key, key) == 0) {
      return e.val;
    }
  }
  return key;
}

B5_EN_API uint32_t b5_en_en_count(void) {
  return static_cast<uint32_t>(sizeof(kTable) / sizeof(kTable[0]));
}

B5_EN_API const char* b5_en_en_locale(void) {
  return "en-EN";
}

} // extern "C"
