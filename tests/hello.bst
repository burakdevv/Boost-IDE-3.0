// ============================================================================
// @file    hello.bst
// @module  Boost.Tests.Logic
// @purpose Özgün Boost v1.0 sözdiziminin (make, lock, task ->, task ... give
//          ... end, when ... otherwise ... end, repeat i in 1..5, keep, show
//          ve on btn_baslat.press ... end) uçtan uca çalışan doğrulama örneğidir.
// ============================================================================

// Sabit (lock) ve değiştirilebilir (make) üst düzey durum değişkenleri
lock uygulama_adi = "Boost v1.0 Çekirdek"
lock hedef_esik = 15
make tiklama_sayaci = 0
make aktif_durum = "Hazır"

// Tek satırlık ok gövdeli görev (task ... -> show)
task selamla(kisi) -> show "Merhaba " + kisi + " — " + uygulama_adi + " çalıştırıldı."

// Çok satırlı değer döndüren görev (task ... give ... end)
task faktoriyel(n)
    make sonuc = 1
    make adim = 2
    keep adim <= n
        sonuc = sonuc * adim
        adim = adim + 1
    end
    give sonuc
end

// Aralık döngüsü kullanan yardımcı hesaplama görevi
task seri_toplam(ust_sinir)
    make toplam = 0
    repeat k in 1..ust_sinir
        toplam = toplam + k
    end
    give toplam
end

// Ana uygulama akışı: fonksiyon çağrısı, döngüler, dallanma ve olay kaydı
selamla("Burak")

make bes_toplam = 0
repeat i in 1..5
    bes_toplam = bes_toplam + i
    show "Döngü adımı:", i, "| Ara toplam:", bes_toplam
end

make geri_sayim = 3
keep geri_sayim > 0
    show "Geri sayım:", geri_sayim
    geri_sayim = geri_sayim - 1
end

make f6 = faktoriyel(6)
make s5 = seri_toplam(5)

show "6! =", f6, "| 1..5 toplamı =", s5

when bes_toplam == hedef_esik and f6 == 720
    aktif_durum = "Doğrulandı"
    lbl_durum.text = "Durum: Tüm Boost v1.0 testleri geçti"
    show "Sonuç:", aktif_durum, "—", lbl_durum.text
otherwise
    aktif_durum = "Hatalı"
    show "Sonuç: Hesaplama uyuşmazlığı tespit edildi!"
end

// Arayüz bileşeni (sample.bsd -> btn_baslat) için çalışma zamanı olay bağlaması
on btn_baslat.press
    tiklama_sayaci = tiklama_sayaci + 1
    lbl_durum.text = "Çalışıyor — Tıklama: " + tiklama_sayaci
    show "Olay tetiklendi (btn_baslat.press):", lbl_durum.text
end
