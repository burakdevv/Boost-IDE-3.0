/**
 * @file    bash_ide_main.cpp
 * @module  Boost.Monolithic (bash-ide.exe)
 * @purpose Monolitik `bash-ide.dll` giriş noktasını (`boost_bash_ide_exec`) çağıran
 *          sıfır iş mantıklı ince yürütülebilir giriş dosyasıdır (Thin Entry).
 *          Bağımlılıklar: boost_shells.h, Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_shells.h"

#include <windows.h>

/**
 * @brief  Windows konsol UTF-8 kod sayfalarını etkinleştirir ve tüm CLI/etkileşimli
 *         komutları `bash-ide.dll` içindeki `boost_bash_ide_exec` fonksiyonuna devreder.
 * @param  argc Komut satırı argüman sayısı.
 * @param  argv Komut satırı argüman dizisi.
 * @return Alt komutun çıkış kodu (0 başarı, sıfır-dışı hata).
 */
int main(int argc, char** argv) {
    // Türkçe tanılayıcı mesajlar ve UTF-8 dosya yolları için konsol kod sayfaları sabitlenir.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    return static_cast<int>(boost_bash_ide_exec(argc, argv));
}
