// ============================================================================
// @file    gui_demo.bst
// @module  Boost.Tests.WGuiLogic
// @purpose gui_demo.bsd tasarımına bağlanarak `btn_anim.press` olayında
//          220ms konum animasyonu (`animate btn_anim.at -> (220, 120) in 220`)
//          ve durum etiketi güncellemesi yapan bağımsız GUI test mantığıdır.
// ============================================================================

use "gui_demo.bsd"

make animasyon_sayaci = 0

on btn_anim.press
    animasyon_sayaci = animasyon_sayaci + 1
    animate btn_anim.at -> (220, 120) in 220
    lbl_bilgi.text = "Animasyon tamamlandı!"
    show "WGUI animasyon olayı tetiklendi. Sayaç:", animasyon_sayaci
end
