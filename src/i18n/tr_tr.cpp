/**
 * @file    tr_tr.cpp
 * @module  Boost.I18n.TR (TR-tr.dll)
 * @purpose Boost IDE'nin tüm menü, araç çubuğu, durum mesajları, manifest alanları,
 *          sözdizimi renk seçicisi, BCFMLZU denetçisi, terminal ve "Tasarım Modu ile
 *          kodsuz tasarım" bileşeni için tam Türkçe (TR-tr) yerelleştirme sözlüğünü
 *          sıfır heap tahsisli ve O(log N) ikili arama (binary search) ile C-ABI
 *          üzerinden sunar.
 *          Bağımlılıklar: boost_codetext.h, <array>, <cstddef>, <string_view>.
 */
#include "boost_codetext.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace {

/**
 * @brief  Tek bir yerelleştirme anahtar-değer kaydı.
 * @note   Salt-okunur statik metin işaretçileri taşır; yaşam süresi program ömrüne
 *         eşittir ve iş parçacığı güvenlidir (thread-safe, immutable).
 */
struct I18nEntry {
    std::string_view key;
    const char* value;
};

/**
 * @brief  Boost IDE Türkçe (TR-tr) sözlük tablosu (katı ASCII alfabetik sırada).
 * @note   Sıralı dizi düzeni, başlatma sırasında std::unordered_map heap tahsisini
 *         ortadan kaldırır ve derleme zamanı static_assert ile bütünlüğü garantiler.
 */
constexpr auto kTrEntries = std::to_array<I18nEntry>({
    {"app.name", "Boost IDE"},
    {"app.subtitle", "Boost Geliştirme ve Görsel Tasarım Ortamı"},
    {"app.title", "Boost IDE — Kod ve Görsel Tasarım Stüdyosu"},
    {"app.version", "Boost v1.0"},

    {"bcfmlzu.arch", "Mimari"},
    {"bcfmlzu.bit_count", "Zero-Unit Bit Sayısı"},
    {"bcfmlzu.crc64", "CRC-64 Bütünlük"},
    {"bcfmlzu.hash_invalid", "Bütünlük Hatası"},
    {"bcfmlzu.hash_valid", "Bütünlük Doğrulandı"},
    {"bcfmlzu.machine_bytes", "Makine Kodu Baytı"},
    {"bcfmlzu.magic", "Paket İmzası"},
    {"bcfmlzu.sha256", "SHA-256 Özeti"},
    {"bcfmlzu.title", "BCFMLZU Paket Denetçisi"},

    {"common.apply", "Uygula"},
    {"common.cancel", "İptal"},
    {"common.close", "Kapat"},
    {"common.disabled", "Kapalı"},
    {"common.enabled", "Açık"},
    {"common.no", "Hayır"},
    {"common.ok", "Tamam"},
    {"common.refresh", "Yenile"},
    {"common.reset", "Sıfırla"},
    {"common.save", "Kaydet"},
    {"common.search", "Ara"},
    {"common.yes", "Evet"},

    {"designer.add_box", "Kutu Ekle (box)"},
    {"designer.add_button", "Buton Ekle (button)"},
    {"designer.add_input", "Giriş Kutusu Ekle (input)"},
    {"designer.add_label", "Etiket Ekle (label)"},
    {"designer.add_panel", "Panel Ekle (panel)"},
    {"designer.apply_to_code", "Koda Aktar (.bsd)"},
    {"designer.back_to_code", "Kod Editörüne Dön"},
    {"designer.canvas", "Tasarım Tuvali"},
    {"designer.delete_widget", "Bileşeni Sil"},
    {"designer.duplicate_widget", "Bileşeni Çoğalt"},
    {"designer.empty_hint", "Sol paletten bir bileşen seçerek tuvale ekle."},
    {"designer.grid_snap", "Izgara Yapıştırma (8px)"},
    {"designer.inspector", "Özellik Denetçisi"},
    {"designer.nocode_button", "Tasarım Modu ile kodsuz tasarım"},
    {"designer.prop.dock", "Yerleşim (dock)"},
    {"designer.prop.fill", "Dolgu Rengi (fill)"},
    {"designer.prop.font_size", "Yazı Boyutu (font_size)"},
    {"designer.prop.height", "Yükseklik"},
    {"designer.prop.name", "Bileşen Adı"},
    {"designer.prop.position", "Konum (at)"},
    {"designer.prop.radius", "Köşe Yarıçapı (radius)"},
    {"designer.prop.size", "Boyut (size)"},
    {"designer.prop.text", "Etiket Metni"},
    {"designer.prop.text_color", "Metin Rengi (color)"},
    {"designer.prop.width", "Genişlik"},
    {"designer.prop.x", "X Konumu"},
    {"designer.prop.y", "Y Konumu"},
    {"designer.screen_header", "Ekran Başlığı"},
    {"designer.screen_name", "Ekran Adı"},
    {"designer.screen_size", "Tuval Boyutu"},
    {"designer.screen_theme", "Tema Rengi"},
    {"designer.title", "Görsel Tasarım Modu (.bsd)"},
    {"designer.toolbox", "Bileşen Paleti"},
    {"designer.widget.box", "Kutu"},
    {"designer.widget.button", "Buton"},
    {"designer.widget.input", "Metin Girişi"},
    {"designer.widget.label", "Etiket"},
    {"designer.widget.panel", "Panel"},

    {"dialog.confirm_close", "Kaydedilmemiş değişiklikler var. Kapatmadan önce kaydetmek ister misin?"},
    {"dialog.error_title", "Boost IDE — Hata"},
    {"dialog.info_title", "Boost IDE — Bilgi"},
    {"dialog.open_file_title", "Boost Kaynak Dosyası Aç"},
    {"dialog.save_file_title", "Boost Kaynak Dosyasını Kaydet"},
    {"dialog.warning_title", "Boost IDE — Uyarı"},

    {"editor.autocomplete", "Tamamlama Önerileri"},
    {"editor.col", "Sütun"},
    {"editor.encoding", "UTF-8"},
    {"editor.eol_crlf", "CRLF"},
    {"editor.eol_lf", "LF"},
    {"editor.file_type", "Dosya Türü"},
    {"editor.fold_collapse", "Bloğu Katla"},
    {"editor.fold_expand", "Bloğu Genişlet"},
    {"editor.line", "Satır"},
    {"editor.modified", "Değiştirildi"},
    {"editor.no_file", "Açık dosya yok"},
    {"editor.readonly", "Salt Okunur"},
    {"editor.selection", "Seçim"},
    {"editor.tab_size", "Girinti: 4 Boşluk"},
    {"editor.untitled", "Adsız.bst"},

    {"lang.code", "TR-tr"},
    {"lang.en", "İngilizce (EN-en)"},
    {"lang.name", "Türkçe"},
    {"lang.switch", "Dil Değiştir"},
    {"lang.tr", "Türkçe (TR-tr)"},

    {"manifest.app_name", "Uygulama Adı"},
    {"manifest.arch.w11", "Windows 11 Yerel (w11)"},
    {"manifest.arch.x64", "64-bit (x64)"},
    {"manifest.arch.x86", "32-bit (x86)"},
    {"manifest.backend.auto", "Otomatik (GPU + CPU Geri Dönüş)"},
    {"manifest.backend.cpu", "CPU Yazılım (AVX2)"},
    {"manifest.backend.d3d11", "Direct3D 11 GPU"},
    {"manifest.enable_cpu_fallback", "CPU Geri Dönüşü Etkin"},
    {"manifest.enable_gpu", "GPU Hızlandırma Etkin"},
    {"manifest.load", "Manifesti Yükle"},
    {"manifest.perm_console", "Konsol Çıktısı İzni"},
    {"manifest.perm_filesystem", "Dosya Sistemi İzni"},
    {"manifest.perm_network", "Ağ Erişimi İzni"},
    {"manifest.permissions", "Uygulama İzinleri"},
    {"manifest.render_backend", "Çizim Arka Ucu"},
    {"manifest.reset", "Varsayılanlara Sıfırla"},
    {"manifest.save", "Manifesti Kaydet"},
    {"manifest.section.general", "Genel Bilgiler"},
    {"manifest.section.graphics", "Grafik ve Donanım"},
    {"manifest.section.platform", "Windows Platformu"},
    {"manifest.target_arch", "Hedef Mimari"},
    {"manifest.title", "Proje Manifesti"},
    {"manifest.version", "Sürüm"},
    {"manifest.win11_mica", "Windows 11 Mica Arka Plan"},

    {"menu.build", "Derle"},
    {"menu.build.bcfmlzu", "BCFMLZU Paketi Oluştur"},
    {"menu.build.clean", "Derleme Çıktılarını Temizle"},
    {"menu.build.compile", "Derle"},
    {"menu.build.inspect_bcfmlzu", "BCFMLZU Bütünlüğünü Denetle"},
    {"menu.build.pack_bib", "Ara Paket Üret (.bib)"},
    {"menu.build.pack_dll", "Kütüphane Üret (.dll)"},
    {"menu.build.pack_exe", "Uygulama Üret (.exe)"},
    {"menu.build.run", "Derle ve Çalıştır"},
    {"menu.build.stop", "Çalıştırmayı Durdur"},
    {"menu.design", "Tasarım"},
    {"menu.design.export_bsd", ".bsd Olarak Dışa Aktar"},
    {"menu.design.open_mode", "Tasarım Modu ile kodsuz tasarım"},
    {"menu.design.snap_grid", "Izgaraya Yapıştır (8px)"},
    {"menu.edit", "Düzenle"},
    {"menu.edit.autocomplete", "Kod Tamamlama Önerileri"},
    {"menu.edit.copy", "Kopyala"},
    {"menu.edit.cut", "Kes"},
    {"menu.edit.delete", "Sil"},
    {"menu.edit.duplicate", "Çoğalt"},
    {"menu.edit.find", "Bul"},
    {"menu.edit.fold_all", "Tüm Blokları Katla"},
    {"menu.edit.format", "Kodu Biçimlendir"},
    {"menu.edit.goto_line", "Satıra Git"},
    {"menu.edit.paste", "Yapıştır"},
    {"menu.edit.redo", "Yinele"},
    {"menu.edit.replace", "Değiştir"},
    {"menu.edit.select_all", "Tümünü Seç"},
    {"menu.edit.undo", "Geri Al"},
    {"menu.edit.unfold_all", "Tüm Blokları Aç"},
    {"menu.file", "Dosya"},
    {"menu.file.close", "Dosyayı Kapat"},
    {"menu.file.exit", "Çıkış"},
    {"menu.file.new", "Yeni Dosya"},
    {"menu.file.new_bsa", "Yeni Donanım Betiği (.bsa)"},
    {"menu.file.new_bscx", "Yeni Manifest (.bscx)"},
    {"menu.file.new_bsd", "Yeni Arayüz Tasarımı (.bsd)"},
    {"menu.file.new_bst", "Yeni Boost Betiği (.bst)"},
    {"menu.file.open", "Dosya Aç..."},
    {"menu.file.open_folder", "Çalışma Alanı Aç..."},
    {"menu.file.recent", "Son Kullanılanlar"},
    {"menu.file.save", "Kaydet"},
    {"menu.file.save_all", "Tümünü Kaydet"},
    {"menu.file.save_as", "Farklı Kaydet..."},
    {"menu.help", "Yardım"},
    {"menu.help.about", "Boost IDE Hakkında"},
    {"menu.help.docs", "Boost Dil Referansı"},
    {"menu.help.shortcuts", "Klavye Kısayolları"},
    {"menu.project", "Proje"},
    {"menu.project.manifest", "Proje Manifesti (.bscx)"},
    {"menu.project.properties", "Proje Ayarları"},
    {"menu.project.reload", "Çalışma Alanını Yenile"},
    {"menu.tools", "Araçlar"},
    {"menu.tools.bash", "Bash Kabuğu"},
    {"menu.tools.cmd", "Windows CMD"},
    {"menu.tools.node", "Node.js Çalıştırıcı"},
    {"menu.tools.powershell", "PowerShell"},
    {"menu.tools.syntax_colors", "Sözdizimi Renkleri"},
    {"menu.view", "Görünüm"},
    {"menu.view.code_mode", "Kod Düzenleyici Modu"},
    {"menu.view.console", "Çıktı ve Terminal"},
    {"menu.view.design_mode", "Görsel Tasarım Modu"},
    {"menu.view.explorer", "Dosya Gezgini"},
    {"menu.view.inspector", "Özellik Denetçisi"},
    {"menu.view.language", "Arayüz Dili"},
    {"menu.view.manifest", "Manifest Paneli"},
    {"menu.view.outline", "Sembol Anahattı"},
    {"menu.view.split_mode", "Bölünmüş Kod + Tasarım"},
    {"menu.view.syntax_colors", "Sözdizimi Renk Seçici"},

    {"panel.console", "Çıktı Konsolu"},
    {"panel.designer", "Görsel Tasarımcı"},
    {"panel.editor", "Kod Editörü"},
    {"panel.explorer", "Dosya Gezgini"},
    {"panel.inspector", "Özellikler"},
    {"panel.manifest", "Manifest"},
    {"panel.outline", "Semboller"},
    {"panel.problems", "Sorunlar"},
    {"panel.syntax_colors", "Sözdizimi Renkleri"},
    {"panel.terminal", "Terminal"},

    {"status.backend_cpu", "Arka Uç: CPU (AVX2)"},
    {"status.backend_gpu", "Arka Uç: Direct3D 11 GPU"},
    {"status.bcfmlzu_failed", "BCFMLZU paketleme başarısız."},
    {"status.bcfmlzu_ok", "BCFMLZU paketi oluşturuldu ve doğrulandı."},
    {"status.build_failed", "Derleme başarısız."},
    {"status.build_ok", "Derleme başarıyla tamamlandı."},
    {"status.building", "Derleniyor..."},
    {"status.color_updated", "Sözdizimi rengi güncellendi."},
    {"status.design_mode_active", "Görsel Tasarım Modu etkin"},
    {"status.design_synced", "Görsel tasarım .bsd dosyasına aktarıldı."},
    {"status.error", "Hata oluştu."},
    {"status.file_created", "Yeni dosya oluşturuldu."},
    {"status.file_load_failed", "Dosya açılamadı."},
    {"status.file_loaded", "Dosya yüklendi."},
    {"status.file_save_failed", "Dosya kaydedilemedi."},
    {"status.file_saved", "Dosya kaydedildi."},
    {"status.language_changed", "Arayüz dili Türkçe (TR-tr) olarak güncellendi."},
    {"status.manifest_load_failed", "Manifest yüklenemedi."},
    {"status.manifest_loaded", "Proje manifesti yüklendi."},
    {"status.manifest_save_failed", "Manifest kaydedilemedi."},
    {"status.manifest_saved", "Proje manifesti kaydedildi."},
    {"status.ready", "Hazır"},
    {"status.run_failed", "Çalıştırma hata koduyla sonlandı."},
    {"status.run_ok", "Program başarıyla çalıştırıldı."},
    {"status.running", "Çalıştırılıyor..."},
    {"status.saved", "Kaydedildi"},
    {"status.stopped", "İşlem durduruldu."},
    {"status.unsaved_changes", "Kaydedilmemiş değişiklikler var"},
    {"status.workspace_loaded", "Çalışma alanı yüklendi."},

    {"syntax.apply", "Rengi Uygula"},
    {"syntax.category.command", "Komut (Command)"},
    {"syntax.category.comment", "Yorum (Comment)"},
    {"syntax.category.default", "Varsayılan (Default)"},
    {"syntax.category.environment", "Ortam (Environment)"},
    {"syntax.category.function", "Fonksiyon (Function)"},
    {"syntax.category.number", "Sayı (Number)"},
    {"syntax.category.special", "Özel (Special)"},
    {"syntax.category.string", "Metin (String)"},
    {"syntax.category.ui_node", "Arayüz Düğümü (UI Node)"},
    {"syntax.color_wheel", "Renk Çarkı"},
    {"syntax.hex_code", "Hex Renk Kodu"},
    {"syntax.reset_defaults", "Varsayılan Renklere Sıfırla"},
    {"syntax.title", "Sözdizimi Renkleri"},

    {"terminal.clear", "Çıktıyı Temizle"},
    {"terminal.command_placeholder", "Komut girin..."},
    {"terminal.run", "Komutu Çalıştır"},

    {"toolbar.build", "Derle"},
    {"toolbar.build_run", "Derle ve Çalıştır"},
    {"toolbar.code_mode", "Kod Modu"},
    {"toolbar.design_mode", "Tasarım Modu ile kodsuz tasarım"},
    {"toolbar.language", "Dil: TR"},
    {"toolbar.manifest", "Manifest"},
    {"toolbar.new_file", "Yeni"},
    {"toolbar.open_file", "Aç"},
    {"toolbar.package", "Paketle"},
    {"toolbar.redo", "Yinele"},
    {"toolbar.run", "Çalıştır"},
    {"toolbar.save", "Kaydet"},
    {"toolbar.settings", "Ayarlar"},
    {"toolbar.stop", "Durdur"},
    {"toolbar.syntax_colors", "Renkler"},
    {"toolbar.terminal", "Terminal"},
    {"toolbar.undo", "Geri Al"}
});

/**
 * @brief  Sözlük tablosunun kesin artan (strictly ascending) ASCII sırasında olduğunu
 *         derleme zamanında doğrular; yinelenen veya sırasız anahtarları engeller.
 */
template <size_t N>
constexpr bool IsStrictlySorted(const std::array<I18nEntry, N>& entries) noexcept {
    for (size_t i = 1u; i < N; ++i) {
        if (!(entries[i - 1u].key < entries[i].key)) {
            return false;
        }
    }
    return true;
}

static_assert(IsStrictlySorted(kTrEntries),
              "TR-tr sözlük anahtarları kesin artan ASCII alfabetik sırada olmalıdır.");

/**
 * @brief  Sıralı Türkçe sözlükte O(log N) ikili arama (binary search) yapar.
 * @param  key Aranacak anahtar görünümü.
 * @return Eşleşme varsa statik UTF-8 çeviri metni, yoksa nullptr.
 */
const char* LookupTrValue(std::string_view key) noexcept {
    size_t low = 0u;
    size_t high = kTrEntries.size();
    while (low < high) {
        // Taşmasız orta indeks hesabı (low + high taşmasını önler).
        const size_t mid = low + ((high - low) / 2u);
        const int cmp = kTrEntries[mid].key.compare(key);
        if (cmp == 0) {
            return kTrEntries[mid].value;
        }
        if (cmp < 0) {
            low = mid + 1u;
        } else {
            high = mid;
        }
    }
    return nullptr;
}

} // namespace

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Verilen sözlük anahtarının Türkçe (TR-tr) karşılığını döndürür.
 * @param  key Anahtar adı (ör. "menu.file", "status.ready", "designer.nocode_button").
 * @return Statik UTF-8 Türkçe metin; anahtar bulunamazsa anahtarın kendisi,
 *         nullptr geçilirse boş metin ("") döner (serbest bırakılmaz).
 */
BOOST_I18N_TR_API const char* boost_i18n_tr_get(const char* key) {
    try {
        if (key == nullptr) {
            return "";
        }
        const char* found = LookupTrValue(std::string_view(key));
        return (found != nullptr) ? found : key;
    } catch (...) {
        return (key != nullptr) ? key : "";
    }
}

BOOST_EXTERN_C_END
