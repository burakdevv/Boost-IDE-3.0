// ============================================================================
// @file    yeni.bst
// @module  Boost.YeniProje.Logic
// @purpose Boost Pulse Studio v5.5 ana uygulama mantığı. Paket içe aktarma
//          (!paket_adi ve $pack_paketadi), tasarım bağlantısı (use "yeni.bsd"),
//          sözlük (dict), boost45.dll yardımcıları, görevler (task), koşullar
//          (when/otherwise), döngüler (repeat) ve 60 FPS ease-out animasyonlar.
// ============================================================================

!ui_kit
!ui_motion
!gfx_d3d11
!sec_hash_bcfmlzu
$pack_win_pe64_pack

use "yeni.bsd"

lock uygulama_adi = "Boost Pulse Studio v5.5"
lock taban_esik = 10

make islem_sayaci = 0
make turbo_aktif = 0
make son_skor = 0
make telemetri = {"mod": "standart", "hedef": "win-pe64", "motor": "d3d11-avx2"}

task durum_raporu(etiket) -> show "[BoostPulse]", etiket

task performans_puani(adim)
    make toplam = 0
    repeat i in 1..adim
        toplam = toplam + i * 5
    end
    give toplam
end

durum_raporu(uygulama_adi + " başlatılıyor...")

make ilk_lerp = bc_lerp(0, 100, 0.5)
make acilis_crc = bc_crc32("boost-pulse-v55")
make stdlib_toplam = boost_stdlib_total_function_count()

show "Başlangıç lerp:", ilk_lerp, "| CRC32:", acilis_crc, "| Stdlib:", stdlib_toplam
show "Profil hedefi:", telemetri["hedef"], "| Motor:", telemetri["motor"]

when stdlib_toplam > 0 and ilk_lerp == 50 and telemetri.var_mi("motor")
    durum_raporu("Tüm çekirdek modüller doğrulandı.")
otherwise
    durum_raporu("Uyarı: Başlangıç doğrulamasında eksiklik algılandı.")
end

animate kutu_hedef.at -> (560, 200) in 220

on btn_baslat.press
    islem_sayaci = islem_sayaci + 1
    son_skor = performans_puani(islem_sayaci + 3)
    make anlik_crc = bc_crc32("pulse-" + islem_sayaci)
    animate kutu_hedef.at -> (744, 200) in 220
    animate kutu_hedef.fill -> #2563EB in 180
    lbl_durum.text = "Durum: Motor aktif — İşlem #" + islem_sayaci
    lbl_metrik.text = "İşlem: " + islem_sayaci + " | Skor: " + son_skor + " | Stdlib: " + stdlib_toplam
    lbl_hash.text = "CRC32 Doğrulama: " + anlik_crc
    lbl_sahne_bilgi.text = "Koordinat: (744, 200) • 60 FPS Ease-Out"
    show "btn_baslat.press -> İşlem:", islem_sayaci, "| Skor:", son_skor, "| CRC32:", anlik_crc
end

on btn_hizlandir.press
    when turbo_aktif == 0
        turbo_aktif = 1
        telemetri["mod"] = "turbo"
        animate kutu_hedef.at -> (720, 312) in 180
        animate kutu_hedef.size -> (168, 56) in 180
        animate kutu_hedef.fill -> #22C55E in 160
        lbl_durum.text = "Durum: Turbo Mod AÇIK (D3D11/AVX2)"
        lbl_sahne_bilgi.text = "Koordinat: (720, 312) • Boyut: 168x56"
    otherwise
        turbo_aktif = 0
        telemetri["mod"] = "standart"
        animate kutu_hedef.at -> (560, 200) in 200
        animate kutu_hedef.size -> (120, 48) in 200
        animate kutu_hedef.fill -> #0078D4 in 180
        lbl_durum.text = "Durum: Standart Moda dönüldü"
        lbl_sahne_bilgi.text = "Koordinat: (560, 200) • Boyut: 120x48"
    end
    show "btn_hizlandir.press -> Mod:", telemetri["mod"]
end

on btn_sifirla.press
    islem_sayaci = 0
    turbo_aktif = 0
    son_skor = 0
    telemetri["mod"] = "standart"
    animate kutu_hedef.at -> (536, 176) in 200
    animate kutu_hedef.size -> (120, 48) in 200
    animate kutu_hedef.fill -> #0078D4 in 180
    lbl_durum.text = "Durum: Hazır — Başlat butonuna tıkla"
    lbl_metrik.text = "İşlem: 0 | Skor: 0 | Stdlib: " + stdlib_toplam
    lbl_hash.text = "CRC32 Doğrulama: Sıfırlandı"
    lbl_sahne_bilgi.text = "Koordinat: (536, 176) • 60 FPS Ease-Out"
    show "btn_sifirla.press -> Tüm durum sıfırlandı."
end

on kutu_hedef.press
    islem_sayaci = islem_sayaci + 1
    animate kutu_hedef.at -> (648, 248) in 180
    animate kutu_hedef.fill -> #F59E0B in 150
    lbl_durum.text = "Durum: PULSE hedefine tıklandı! (#" + islem_sayaci + ")"
    lbl_sahne_bilgi.text = "Koordinat: (648, 248) • Vurgu: #F59E0B"
    show "kutu_hedef.press -> Sayaç:", islem_sayaci
end
