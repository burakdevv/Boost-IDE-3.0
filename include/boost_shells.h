/**
 * @file    boost_shells.h
 * @module  Boost.Shells (cmp-bash.dll, cmp-cmd.dll, cmp-ps.dll, cmp-node.dll,
 *          api.dll, app3.dll, bash-ide.exe)
 * @purpose Harici ve yerel kabuk yürütücüleri (Bash, CMD, PowerShell, Node.js),
 *          ekosistem API özet köprüsü, App3 başlatıcısı ve monolitik `bash-ide`
 *          komut giriş noktası için C-ABI sözleşmelerini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Verilen Bash betiğini izole alt süreçte (subprocess) çalıştırıp çıktısını toplar.
 * @param  script_utf8 Çalıştırılacak UTF-8 Bash komutu/betiği.
 * @param  out_buf     Birleşik stdout/stderr çıktısının yazılacağı tampon (nullptr olabilir).
 * @param  cap         Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Alt süreç çıkış kodu (0 başarı); başlatma/argüman hatasında negatif hata kodu.
 */
BOOST_CMP_BASH_API int32_t boost_shell_run_bash(
    const char* script_utf8,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Verilen Windows CMD komutunu `cmd.exe /c` alt sürecinde çalıştırıp çıktısını toplar.
 * @param  cmd_utf8 Çalıştırılacak UTF-8 CMD komutu.
 * @param  out_buf  Çıktının yazılacağı tampon (nullptr olabilir).
 * @param  cap      Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Alt süreç çıkış kodu (0 başarı); başlatma/argüman hatasında negatif hata kodu.
 */
BOOST_CMP_CMD_API int32_t boost_shell_run_cmd(
    const char* cmd_utf8,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Verilen PowerShell komutunu `powershell.exe -NoProfile` ile çalıştırıp çıktısını toplar.
 * @param  ps_utf8 Çalıştırılacak UTF-8 PowerShell betiği.
 * @param  out_buf Çıktının yazılacağı tampon (nullptr olabilir).
 * @param  cap     Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Alt süreç çıkış kodu (0 başarı); başlatma/argüman hatasında negatif hata kodu.
 */
BOOST_CMP_PS_API int32_t boost_shell_run_ps(
    const char* ps_utf8,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Verilen JavaScript kodunu Node.js (`node -e`) alt sürecinde çalıştırıp çıktısını toplar.
 * @param  js_utf8 Çalıştırılacak UTF-8 JavaScript kodu.
 * @param  out_buf Çıktının yazılacağı tampon (nullptr olabilir).
 * @param  cap     Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Alt süreç çıkış kodu (0 başarı); Node.js bulunamazsa veya hatada negatif hata kodu.
 */
BOOST_CMP_NODE_API int32_t boost_shell_run_node(
    const char* js_utf8,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Aktif Boost modülleri, sürümleri, donanım ve yetenek özetini salt-okunur JSON
 *         metni olarak döndürür (statik bellek, serbest bırakılmaz).
 */
BOOST_API_BRIDGE_API const char* boost_api_get_ecosystem_json(void);

/**
 * @brief  App3 çalışma alanı başlatma (bootstrap) akışını yürütür ve gerekli çalışma
 *         zamanı ön kontrollerini doğrular.
 * @param  workspace_utf8 Hedef çalışma alanı dizini (UTF-8; nullptr ise aktif dizin).
 * @return Başarıda 0, ön koşul veya G/Ç hatasında negatif hata kodu.
 */
BOOST_APP3_API int32_t boost_app3_bootstrap(const char* workspace_utf8);

/**
 * @brief  Monolitik `bash-ide` komut satırı ve etkileşimli IDE giriş noktasını yürütür.
 * @param  argc Komut satırı argüman sayısı.
 * @param  argv UTF-8 komut satırı argüman dizisi.
 * @return Süreç çıkış kodu (0 başarı, sıfır-dışı hata).
 */
BOOST_BASH_IDE_API int32_t boost_bash_ide_exec(int argc, char** argv);

BOOST_EXTERN_C_END
