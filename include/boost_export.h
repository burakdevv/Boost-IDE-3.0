/**
 * @file    boost_export.h
 * @module  Boost.ABI
 * @purpose Tüm Boost çekirdek, derleyici, grafik, tasarım, IDE ve kabuk (shell) DLL'leri
 *          için platform bağımsız sembol dışa/içe aktarma (dllexport/dllimport), statik
 *          bağlama (BOOST_STATIC), monolitik DLL paketi (BOOST_MONOLITHIC_BUILD) ve
 *          C-ABI (extern "C") makrolarını tek merkezde tanımlar.
 *          Dış başlık bağımlılığı yoktur; tüm ortak Boost başlıklarının temelidir.
 */
#pragma once

/*
 * Platform sembol görünürlüğü: Windows/Cygwin üzerinde açık __declspec(dllexport/dllimport),
 * GCC/Clang üzerinde ise varsayılan gizli görünürlük (-fvisibility=hidden) altından
 * yalnızca genel API sembollerini dışa açmak için visibility("default") seçilir.
 */
#if defined(_WIN32) || defined(__CYGWIN__)
  #define BOOST_SYMBOL_EXPORT __declspec(dllexport)
  #define BOOST_SYMBOL_IMPORT __declspec(dllimport)
#elif defined(__GNUC__) || defined(__clang__)
  #define BOOST_SYMBOL_EXPORT __attribute__((visibility("default")))
  #define BOOST_SYMBOL_IMPORT __attribute__((visibility("default")))
#else
  #define BOOST_SYMBOL_EXPORT
  #define BOOST_SYMBOL_IMPORT
#endif

/*
 * Genel BOOST_API makrosu: Tekil kütüphane bağlamları için standart sözleşmedir.
 * Statik veya monolitik derlemelerde (BOOST_STATIC / BOOST_MONOLITHIC_BUILD) her zaman
 * boş genişler; böylece yanlışlıkla dllimport/dllexport sızması önlenir.
 */
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
  #define BOOST_API
#elif defined(BOOST_EXPORTS)
  #define BOOST_API BOOST_SYMBOL_EXPORT
#else
  #define BOOST_API BOOST_SYMBOL_IMPORT
#endif

/*
 * Modül bazlı export/import makroları: Bir DLL derlenirken yalnızca kendi sembollerini
 * dışa aktarabilmesi (dllexport), aynı çeviri biriminde (translation unit) çağırdığı
 * diğer Boost DLL sembollerini ise doğru biçimde içe aktarabilmesi (dllimport) için
 * her kütüphane kendi bağımsız makro çiftine ayrılmıştır.
 *
 * - BOOST_MONOLITHIC_BUILD: Tüm iç modül makroları boş genişler (tek `bash-ide.dll`
 *   içine statik gömülür); yalnızca `BOOST_BASH_IDE_API` giriş noktası dışa aktarılır.
 * - BOOST_STATIC: Tüm makrolar boş genişler (tamamen statik bağlama).
 */
#if defined(BOOST_MONOLITHIC_BUILD)
  #define BOOST_UTF_API
  #define BOOST_MYM_API
  #define BOOST_FRAMEWORK_API
  #define BOOST_COMPILER_API
  #define BOOST_BCFMLZU_API
  #define BOOST_TO_EXE_API
  #define BOOST_TO_DLL_API
  #define BOOST_TO_BIB_API
  #define BOOST_WINDOWS_API
  #define BOOST_LOWWIN10_API
  #define BOOST_LOWWIN11_API
  #define BOOST_SHADER_API
  #define BOOST_D3DCOMP_API
  #define BOOST_ARCH64_API
  #define BOOST_ARCH32_API
  #define BOOST_ARCH86_API
  #define BOOST_GUI_IDE_API
  #define BOOST_IDE_WORK_API
  #define BOOST_CODETEXT_API
  #define BOOST_I18N_TR_API
  #define BOOST_I18N_EN_API
  #define BOOST_DESIGNER_API
  #define BOOST_CMP_BASH_API
  #define BOOST_CMP_CMD_API
  #define BOOST_CMP_PS_API
  #define BOOST_CMP_NODE_API
  #define BOOST_API_BRIDGE_API
  #define BOOST_APP3_API
  #define BOOST_HTTP_API
  #define BOOST_HTTPS_API
  #define BOOST_WWWROOT_API
  #define BOOST_WGUI_API
  #define BOOST_CCORE_API
  #define BOOST_STDLIB_API
  #define BOOST_MAIN_API
  #define BOOST_45_API
  #define BOOST_HYBRID_API
  #define BOOST_EXE_API
  #define BOOST_HASH_BCFMLZU_API
  #define BOOST_BIB_API
  #define BOOST_BIBCOMP_API
  #define BOOST_MAINBIB0_API
  #define BOOST_PACKAGES_API
  #define BOOST_CROSS_API
  #if defined(BOOST_BASH_IDE_EXPORTS)
    /* MSVC'de BOOST_STATIC + BOOST_BASH_IDE_EXPORTS birlikte tanımlıysa bash_ide_dll.cpp
       içindeki #pragma /EXPORT yönergesiyle çift ihraç uyarısı (LNK4197) önlenir. */
    #if defined(_MSC_VER) && defined(BOOST_STATIC)
      #define BOOST_BASH_IDE_API
    #else
      #define BOOST_BASH_IDE_API BOOST_SYMBOL_EXPORT
    #endif
  #else
    #define BOOST_BASH_IDE_API BOOST_SYMBOL_IMPORT
  #endif
#elif defined(BOOST_STATIC)
  #define BOOST_UTF_API
  #define BOOST_MYM_API
  #define BOOST_FRAMEWORK_API
  #define BOOST_COMPILER_API
  #define BOOST_BCFMLZU_API
  #define BOOST_TO_EXE_API
  #define BOOST_TO_DLL_API
  #define BOOST_TO_BIB_API
  #define BOOST_WINDOWS_API
  #define BOOST_LOWWIN10_API
  #define BOOST_LOWWIN11_API
  #define BOOST_SHADER_API
  #define BOOST_D3DCOMP_API
  #define BOOST_ARCH64_API
  #define BOOST_ARCH32_API
  #define BOOST_ARCH86_API
  #define BOOST_GUI_IDE_API
  #define BOOST_IDE_WORK_API
  #define BOOST_CODETEXT_API
  #define BOOST_I18N_TR_API
  #define BOOST_I18N_EN_API
  #define BOOST_DESIGNER_API
  #define BOOST_CMP_BASH_API
  #define BOOST_CMP_CMD_API
  #define BOOST_CMP_PS_API
  #define BOOST_CMP_NODE_API
  #define BOOST_API_BRIDGE_API
  #define BOOST_APP3_API
  #define BOOST_HTTP_API
  #define BOOST_HTTPS_API
  #define BOOST_WWWROOT_API
  #define BOOST_WGUI_API
  #define BOOST_CCORE_API
  #define BOOST_STDLIB_API
  #define BOOST_MAIN_API
  #define BOOST_45_API
  #define BOOST_HYBRID_API
  #define BOOST_EXE_API
  #define BOOST_HASH_BCFMLZU_API
  #define BOOST_BIB_API
  #define BOOST_BIBCOMP_API
  #define BOOST_MAINBIB0_API
  #define BOOST_PACKAGES_API
  #define BOOST_CROSS_API
  #define BOOST_BASH_IDE_API
#else
  /* --- Çekirdek Çalışma Zamanı ve Derleyici Katmanı --- */
  #if defined(BOOST_UTF_EXPORTS)
    #define BOOST_UTF_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_UTF_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_MYM_EXPORTS)
    #define BOOST_MYM_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_MYM_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_FRAMEWORK_EXPORTS)
    #define BOOST_FRAMEWORK_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_FRAMEWORK_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_COMPILER_EXPORTS)
    #define BOOST_COMPILER_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_COMPILER_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- BCFMLZU İkili Paketleme ve Hedef Üreticileri --- */
  #if defined(BOOST_BCFMLZU_EXPORTS)
    #define BOOST_BCFMLZU_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_BCFMLZU_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_TO_EXE_EXPORTS)
    #define BOOST_TO_EXE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_TO_EXE_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_TO_DLL_EXPORTS)
    #define BOOST_TO_DLL_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_TO_DLL_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_TO_BIB_EXPORTS)
    #define BOOST_TO_BIB_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_TO_BIB_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Grafik, Windows OS Köprüsü, Shader ve Mimari Katmanı --- */
  #if defined(BOOST_WINDOWS_EXPORTS)
    #define BOOST_WINDOWS_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_WINDOWS_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_LOWWIN10_EXPORTS)
    #define BOOST_LOWWIN10_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_LOWWIN10_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_LOWWIN11_EXPORTS)
    #define BOOST_LOWWIN11_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_LOWWIN11_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_SHADER_EXPORTS)
    #define BOOST_SHADER_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_SHADER_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_D3DCOMP_EXPORTS)
    #define BOOST_D3DCOMP_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_D3DCOMP_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_ARCH64_EXPORTS)
    #define BOOST_ARCH64_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_ARCH64_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_ARCH32_EXPORTS)
    #define BOOST_ARCH32_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_ARCH32_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_ARCH86_EXPORTS)
    #define BOOST_ARCH86_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_ARCH86_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- IDE, Kod Editörü, Yerelleştirme (i18n) ve Görsel Tasarımcı --- */
  #if defined(BOOST_GUI_IDE_EXPORTS)
    #define BOOST_GUI_IDE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_GUI_IDE_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_IDE_WORK_EXPORTS)
    #define BOOST_IDE_WORK_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_IDE_WORK_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_CODETEXT_EXPORTS)
    #define BOOST_CODETEXT_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CODETEXT_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_I18N_TR_EXPORTS)
    #define BOOST_I18N_TR_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_I18N_TR_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_I18N_EN_EXPORTS)
    #define BOOST_I18N_EN_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_I18N_EN_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_DESIGNER_EXPORTS)
    #define BOOST_DESIGNER_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_DESIGNER_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Kabuk (Shell) Yürütücüleri, API Köprüsü ve Monolitik Giriş --- */
  #if defined(BOOST_CMP_BASH_EXPORTS)
    #define BOOST_CMP_BASH_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CMP_BASH_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_CMP_CMD_EXPORTS)
    #define BOOST_CMP_CMD_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CMP_CMD_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_CMP_PS_EXPORTS)
    #define BOOST_CMP_PS_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CMP_PS_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_CMP_NODE_EXPORTS)
    #define BOOST_CMP_NODE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CMP_NODE_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_API_BRIDGE_EXPORTS)
    #define BOOST_API_BRIDGE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_API_BRIDGE_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_APP3_EXPORTS)
    #define BOOST_APP3_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_APP3_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_BASH_IDE_EXPORTS)
    #define BOOST_BASH_IDE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_BASH_IDE_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Ağ (HTTP/HTTPS), Yerel Statik Sunucu (wwwroot) ve WGUI Derleyici Katmanı --- */
  #if defined(BOOST_HTTP_EXPORTS)
    #define BOOST_HTTP_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_HTTP_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_HTTPS_EXPORTS)
    #define BOOST_HTTPS_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_HTTPS_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_WWWROOT_EXPORTS)
    #define BOOST_WWWROOT_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_WWWROOT_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_WGUI_EXPORTS)
    #define BOOST_WGUI_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_WGUI_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Saf C Çekirdek (boost_c_core.dll) ve Standart Kütüphane (boost_stdlib.dll) --- */
  #if defined(BOOST_CCORE_EXPORTS)
    #define BOOST_CCORE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CCORE_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_STDLIB_EXPORTS)
    #define BOOST_STDLIB_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_STDLIB_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Yerel PE/BIB Üretici (exe.dll), Çalışma Zamanı (boostmain/boost45) ve Hibrit GUI --- */
  #if defined(BOOST_MAIN_EXPORTS)
    #define BOOST_MAIN_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_MAIN_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_45_EXPORTS)
    #define BOOST_45_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_45_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_HYBRID_EXPORTS)
    #define BOOST_HYBRID_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_HYBRID_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_EXE_EXPORTS)
    #define BOOST_EXE_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_EXE_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Kriptografik Hash Manifesti (hash-bcfmlzu.dll) ve BIB v2 Motor Katmanı --- */
  #if defined(BOOST_HASH_BCFMLZU_EXPORTS)
    #define BOOST_HASH_BCFMLZU_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_HASH_BCFMLZU_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_BIB_EXPORTS)
    #define BOOST_BIB_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_BIB_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_BIBCOMP_EXPORTS)
    #define BOOST_BIBCOMP_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_BIBCOMP_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_MAINBIB0_EXPORTS)
    #define BOOST_MAINBIB0_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_MAINBIB0_API BOOST_SYMBOL_IMPORT
  #endif

  /* --- Paket Ekosistemi (BoostPackages.dll) ve Çapraz Platform Hedefleri (BoostCrossTarget.dll) --- */
  #if defined(BOOST_PACKAGES_EXPORTS)
    #define BOOST_PACKAGES_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_PACKAGES_API BOOST_SYMBOL_IMPORT
  #endif

  #if defined(BOOST_CROSS_EXPORTS)
    #define BOOST_CROSS_API BOOST_SYMBOL_EXPORT
  #else
    #define BOOST_CROSS_API BOOST_SYMBOL_IMPORT
  #endif
#endif

/*
 * C++ derleyicilerinde isim bozulmasını (name mangling) kapatmak ve tüm DLL
 * sınırlarını saf C-ABI uyumlu tutmak için koşullu extern "C" sarmalayıcıları.
 */
#ifdef __cplusplus
  #define BOOST_EXTERN_C_BEGIN extern "C" {
  #define BOOST_EXTERN_C_END   }
#else
  #define BOOST_EXTERN_C_BEGIN
  #define BOOST_EXTERN_C_END
#endif
