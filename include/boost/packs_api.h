#pragma once
/**
 * @file    packs_api.h
 * @module  Boost.Packs.ABI
 * @purpose `boost_packs.dll` CMD paket kurucu ve yerel paket kayıt defteri
 *          C ABI sözleşmesi. `boost.exe` ve `boost-packs.exe` tarafından paylaşılır.
 */

#include <stddef.h>
#include <stdint.h>
#include "boost/export.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/* Katalog ve kurulu paketleri listeler */
BOOST_PACKS_API int32_t boost_packs_list_catalog(char* out_buf, size_t out_cap);
BOOST_PACKS_API int32_t boost_packs_list_installed(const char* packages_dir_utf8,
                                                   char* out_buf,
                                                   size_t out_cap);

/* Katalogda paket arar */
BOOST_PACKS_API int32_t boost_packs_search(const char* query_utf8,
                                           char* out_buf,
                                           size_t out_cap);

/* Katalog paketini veya doğrudan HTTP/HTTPS URL paketini kurar */
BOOST_PACKS_API int32_t boost_packs_install(const char* name_or_url_utf8,
                                            const char* packages_dir_utf8,
                                            char* out_msg,
                                            size_t msg_cap);

/* Kurulu paketi kaldırır */
BOOST_PACKS_API int32_t boost_packs_remove(const char* pack_name_utf8,
                                           const char* packages_dir_utf8,
                                           char* out_msg,
                                           size_t msg_cap);

/* Paket bilgisini ve SHA-256 doğrulamasını raporlar */
BOOST_PACKS_API int32_t boost_packs_info(const char* pack_name_utf8,
                                         const char* packages_dir_utf8,
                                         char* out_buf,
                                         size_t out_cap);

/* Kurulu tüm paketlerin SHA-256 bütünlüğünü doğrular */
BOOST_PACKS_API int32_t boost_packs_verify_all(const char* packages_dir_utf8,
                                               char* out_buf,
                                               size_t out_cap);

/* Yeni bir .bsm paket şablonu oluşturur */
BOOST_PACKS_API int32_t boost_packs_init(const char* pack_name_utf8,
                                         const char* target_dir_utf8,
                                         char* out_msg,
                                         size_t msg_cap);

/* `import "pack"` için paket giriş dosyası yolunu çözümler */
BOOST_PACKS_API int32_t boost_packs_resolve_entry(const char* pack_name_utf8,
                                                  const char* packages_dir_utf8,
                                                  char* out_path,
                                                  size_t path_cap);

#ifdef __cplusplus
}
#endif
