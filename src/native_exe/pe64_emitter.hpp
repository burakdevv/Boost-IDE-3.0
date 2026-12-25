/**
 * @file    pe64_emitter.hpp
 * @module  Boost.NativePE (exe.dll)
 * @purpose Harici derleyici (cl.exe / link.exe) kullanmadan doğrudan geçerli Windows x86-64
 *          PE32+ (AMD64) çalıştırılabilir (.exe) ve dinamik kütüphane (.dll) ikilileri üreten
 *          sıfır bağımlılıklı ikili üretici arayüzünü tanımlar.
 *          Bağımlılıklar: <cstdint>, <string>, <vector>.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace boost::native_pe {

/// @brief PE32+ bellek içi bölüm hizalaması (SectionAlignment = 4096 bayt).
inline constexpr uint32_t kPeSectionAlignment = 0x1000u;

/// @brief PE32+ disk içi bölüm hizalaması (FileAlignment = 512 bayt).
inline constexpr uint32_t kPeFileAlignment = 0x200u;

/// @brief EXE ikilileri için standart x64 yükleme taban adresi.
inline constexpr uint64_t kPeExeImageBase = 0x0000000140000000ull;

/// @brief DLL ikilileri için standart x64 yükleme taban adresi.
inline constexpr uint64_t kPeDllImageBase = 0x0000000180000000ull;

/**
 * @brief  Verilen boostcode.bib ikili yükünü `.bib` bölümüne gömerek doğrudan çalıştırılabilir
 *         geçerli bir Windows x64 PE32+ (.exe) görüntüsü üretir.
 * @param  bib_bytes    Gömülecek geçerli BOOSTBIB2 (boostcode.bib) bayt dizisi (boş olamaz).
 * @param  is_gui       true ise IMAGE_SUBSYSTEM_WINDOWS_GUI (2), false ise WINDOWS_CUI (3).
 * @param  out_pe_bytes Üretilen ham PE32+ .exe dosyasının tam bayt akışı.
 * @param  out_error    Hata durumunda UTF-8 hata açıklaması.
 * @return Başarıda true; geçersiz yük veya boyut sınırı aşımında false.
 */
bool EmitPe64Exe(
    const std::vector<uint8_t>& bib_bytes,
    bool                        is_gui,
    std::vector<uint8_t>&       out_pe_bytes,
    std::string&                out_error);

/**
 * @brief  Verilen boostcode.bib ikili yükünü `.bib` bölümüne gömerek `DllMain` giriş noktasına
 *         ve `boost_module_run` dışa aktarımına (Export Directory) sahip geçerli bir Windows x64
 *         PE32+ dinamik kütüphanesi (.dll) üretir.
 * @param  bib_bytes    Gömülecek geçerli BOOSTBIB2 (boostcode.bib) bayt dizisi (boş olamaz).
 * @param  out_pe_bytes Üretilen ham PE32+ .dll dosyasının tam bayt akışı.
 * @param  out_error    Hata durumunda UTF-8 hata açıklaması.
 * @return Başarıda true; geçersiz yük veya boyut sınırı aşımında false.
 */
bool EmitPe64Dll(
    const std::vector<uint8_t>& bib_bytes,
    std::vector<uint8_t>&       out_pe_bytes,
    std::string&                out_error);

} // namespace boost::native_pe
