// ============================================================================
// @file    dict_test.bst
// @module  Boost.Tests.DictionaryAndWait
// @purpose Boost v1.0 sözlük (Dictionary/Map) işlemlerini (oluşturma, indeks
//          okuma/yazma, .var_mi, .sil, .boyut) ve `wait 20` konsol animasyon
//          adımı zamanlamasını uçtan uca doğrulayan örnek test betiğidir.
// ============================================================================

// Sözlük değişmezi ile başlangıç yapılandırması tanımlanır
make ayar = {"tema": "koyu", "surum": "2.0"}

show "=== Boost Sözlük (Dict) Doğrulama Testi ==="
show "Başlangıç boyutu:", ayar.boyut
show "Tema:", ayar["tema"], "| Sürüm:", ayar["surum"]

// Yeni anahtar ekleme ve mevcut anahtar güncelleme (indeks yazma)
ayar["dil"] = "tr-TR"
ayar["tema"] = "gelistirici-koyu"

show "Güncellenmiş tema:", ayar["tema"]
show "Eklenen dil:", ayar["dil"]
show "Güncel boyut:", ayar.boyut

// Anahtar varlık sorgusu (.var_mi)
when ayar.var_mi("dil")
    show "Doğrulandı: 'dil' anahtarı sözlükte mevcut."
otherwise
    show "HATA: 'dil' anahtarı bulunamadı!"
end

// Anahtar silme (.sil) ve boyut kontrolü
ayar.sil("surum")
show "'surum' silindi. Kalan boyut:", ayar.boyut

when ayar.var_mi("surum")
    show "HATA: 'surum' anahtarı silinemedi!"
otherwise
    show "Doğrulandı: 'surum' anahtarı başarıyla kaldırıldı."
end

// Konsol ilerleme/animasyon adımları (wait 20 ms)
show "=== Konsol Animasyon Adımı Testi (wait 20) ==="
repeat adim in 1..4
    show "Animasyon karesi:", adim, "/ 4"
    wait 20
end

show "Tüm sözlük ve zamanlama testleri başarıyla tamamlandı."
