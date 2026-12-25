/**
 * @file    tr_tr_dll.cpp
 * @module  I18N.TR
 * @purpose Boost 5.0 Turkce arayuz ve calisma zamani metin tablosu (UTF-8).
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
  { "app.title",          "Boost 5.0 Geliştirme Ortamı" },
  { "app.ready",          "Hazır" },
  { "menu.file",          "Dosya" },
  { "menu.edit",          "Düzenle" },
  { "menu.build",         "Derle" },
  { "menu.run",           "Çalıştır" },
  { "menu.packs",         "Paketler" },
  { "menu.help",          "Yardım" },
  { "action.new",         "Yeni Proje" },
  { "action.open",        "Aç" },
  { "action.save",        "Kaydet" },
  { "action.build_exe",   "EXE Oluştur" },
  { "action.build_dll",   "DLL Oluştur" },
  { "action.build_bib",   "BIB Oluştur" },
  { "action.verify",      "Doğrula" },
  { "action.update",      "Güncelleme Denetle" },
  { "status.compiling",   "Derleniyor..." },
  { "status.ok",          "İşlem tamamlandı" },
  { "status.error",       "Hata oluştu" },
  { "status.verified",    "CRC-64 ve SHA-256 doğrulandı" },
  { "panel.explorer",     "Dosya Gezgini" },
  { "panel.outline",      "Anahat" },
  { "panel.console",      "Konsol" },
  { "panel.viewport3d",   "3B Görünüm" },
  { "panel.inspector",    "Özellikler" },
  { "panel.packs",        "Kütüphane Mağazası" },
  { "auth.email",         "E-posta" },
  { "auth.password",      "Parola" },
  { "auth.login",         "Giriş Yap" },
  { "auth.signup",        "Kayıt Ol" },
  { "lang.switch",        "Dil" },
  { "lang.name",          "Türkçe (TR)" }
};

} // namespace

extern "C" {

B5_TR_API const char* b5_tr_tr_get(const char* key) {
  if (!key) { return ""; }
  for (const auto& e : kTable) {
    if (std::strcmp(e.key, key) == 0) {
      return reinterpret_cast<const char*>(e.val);
    }
  }
  return key;
}

B5_TR_API uint32_t b5_tr_tr_count(void) {
  return static_cast<uint32_t>(sizeof(kTable) / sizeof(kTable[0]));
}

B5_TR_API const char* b5_tr_tr_locale(void) {
  return "tr-TR";
}

} // extern "C"
