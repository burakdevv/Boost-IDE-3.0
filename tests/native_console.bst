// ============================================================================
// @file    native_console.bst
// @module  Boost.Tests.NativeConsole
// @purpose boostmain.dll + boost45.dll + exe.dll yerel PE64/BIB konsol yürütme
//          hattını doğrulamak için make, lock, task, when, repeat, sözlük (dict),
//          bc_lerp, bc_crc32, boost_stdlib_total_function_count ve show yapılarını
//          tek akışta test eden kapsamlı doğrulama betiğidir.
// ============================================================================

// Değişmez (lock) ve değiştirilebilir (make) temel durum değişkenleri
lock motor_adi = "Boost Native 4.5"
lock beklenen_toplam = 15
make toplam_skor = 0

// Yardımcı hesaplama görevi (task ... give ... end)
task aralik_topla(ust_sinir)
    make biriken = 0
    repeat k in 1..ust_sinir
        biriken = biriken + k
    end
    give biriken
end

show "=== Boost Native Konsol Doğrulama Testi ==="
show "Motor:", motor_adi

// Görev ve döngü doğrulaması
toplam_skor = aralik_topla(5)
show "1..5 toplamı (task + repeat):", toplam_skor

// Sözlük (dict) oluşturma, okuma, güncelleme ve boyut sorgusu
make profil = {"hedef": "pe64-native", "mimari": "x64"}
profil["durum"] = "aktif"
show "Sözlük hedefi:", profil["hedef"], "| Mimari:", profil["mimari"], "| Boyut:", profil.boyut

// boost45.dll yerleşik (builtin) fonksiyon çağrıları
make ara_deger = bc_lerp(10, 50, 0.5)
make paket_crc = bc_crc32("boost-native-45")
make stdlib_sayisi = boost_stdlib_total_function_count()

show "bc_lerp(10, 50, 0.5) =", ara_deger
show "bc_crc32('boost-native-45') =", paket_crc
show "boost_stdlib_total_function_count() =", stdlib_sayisi

// Koşullu doğrulama (when ... otherwise ... end)
when toplam_skor == beklenen_toplam and ara_deger == 30 and stdlib_sayisi > 0 and profil.var_mi("durum")
    show "DOGRULAMA BASARILI: Tum native konsol ve boost45 testleri gecti."
otherwise
    show "DOGRULAMA HATASI: Beklenen sonuclarda uyusmazlik tespit edildi!"
end
