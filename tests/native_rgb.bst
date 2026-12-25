// ============================================================================
// @file    native_rgb.bst
// @module  Boost.Tests.NativeHybridGuiLogic
// @purpose native_rgb.bsd tasarımına bağlanarak açılış konum animasyonunu
//          (`animate`), `btn_kirmizi.press` tıklama olayını ve `lbl_renk.text`
//          güncellemesini boostmain.dll + boostwindowshybrid.dll üzerinde doğrular.
// ============================================================================

use "native_rgb.bsd"

make tiklama_sayaci = 0

// Açılış animasyonu: buton başlangıç konumundan hizalı hedefe 220ms ease-out ile kayar
animate btn_kirmizi.at -> (64, 96) in 220

// Kırmızı buton tıklama olayı: sayaç artırılır, renk etiketi ve konum güncellenir
on btn_kirmizi.press
    tiklama_sayaci = tiklama_sayaci + 1
    animate btn_kirmizi.at -> (224, 96) in 200
    lbl_renk.text = "Aktif Renk: #DC2626 (Kırmızı Vurgu) — Tıklama: " + tiklama_sayaci
    show "Native RGB olayı (btn_kirmizi.press) işlendi. Sayaç:", tiklama_sayaci
end
