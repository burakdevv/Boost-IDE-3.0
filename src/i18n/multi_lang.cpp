/**
 * @file    multi_lang.cpp
 * @module  Boost.I18n.MultiLang (CodeText.dll / Monolithic)
 * @purpose Boost IDE v5.5.0 ve BoostInstaller için 6 tam dilde (Türkçe, İngilizce,
 *          İspanyolca, Rusça, Almanca, Afrikanca) sıfır heap tahsisli, O(log N)
 *          ikili aramalı (binary search) ve iş parçacığı güvenli (thread-safe)
 *          yerelleştirme (i18n) C-ABI gerçekleştirimidir.
 *          Bağımlılıklar: boost_codetext.h, <array>, <atomic>, <cstddef>, <string_view>.
 */
#include "boost_codetext.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <string_view>

namespace {

/// @brief 6 dilde statik çeviri tutan sıfır tahsisli (immutable) sözlük satırı.
struct MultiLangEntry {
    std::string_view key;
    std::array<const char*, BOOST_LANG_COUNT> values; // [TR, EN, ES, RU, DE, AF]
};

/// @brief Aktif dil kimliği (atomik; UI ve arka plan iş parçacıkları arasında kilit gerektirmez).
std::atomic<int32_t> g_active_lang{BOOST_LANG_TR};

constexpr std::array<const char*, BOOST_LANG_COUNT> kLangCodes = {
    "TR", "EN", "ES", "RU", "DE", "AF"
};

constexpr std::array<const char*, BOOST_LANG_COUNT> kLangLabels = {
    "Türkçe",
    "English",
    "Español",
    "Русский",
    "Deutsch",
    "Afrikaans"
};

/**
 * @brief  Boost IDE ve BoostInstaller 6 dilli tam sözlük tablosu (katı ASCII alfabetik sırada).
 * @note   Sıralama ve benzersizlik derleme zamanı static_assert ile güvence altındadır.
 */
constexpr auto kEntries = std::to_array<MultiLangEntry>({
    {"act.build", {
        "Derle ve Çalıştır",
        "Build & Run",
        "Compilar y Ejecutar",
        "Сборка и запуск",
        "Erstellen & Ausführen",
        "Bou en Hardloop"
    }},
    {"act.designer", {
        "Görsel Tasarımcı",
        "Visual Designer",
        "Diseñador Visual",
        "Визуальный дизайнер",
        "Visueller Designer",
        "Visuele Ontwerper"
    }},
    {"act.explorer", {
        "Gezgin",
        "Explorer",
        "Explorador",
        "Проводник",
        "Explorer",
        "Verkenner"
    }},
    {"act.extensions", {
        "Eklentiler",
        "Extensions",
        "Extensiones",
        "Расширения",
        "Erweiterungen",
        "Uitbreidings"
    }},
    {"act.search", {
        "Ara",
        "Search",
        "Buscar",
        "Поиск",
        "Suchen",
        "Soek"
    }},
    {"app.name", {
        "Boost IDE",
        "Boost IDE",
        "Boost IDE",
        "Boost IDE",
        "Boost IDE",
        "Boost IDE"
    }},
    {"app.title", {
        "Boost IDE — Kod ve Görsel Tasarım Stüdyosu",
        "Boost IDE — Code & Visual Design Studio",
        "Boost IDE — Estudio de Código y Diseño Visual",
        "Boost IDE — Студия кода и визуального дизайна",
        "Boost IDE — Code- und Design-Studio",
        "Boost IDE — Kode- en Visuele Ontwerpstudio"
    }},
    {"app.version", {
        "Boost v5.5.0",
        "Boost v5.5.0",
        "Boost v5.5.0",
        "Boost v5.5.0",
        "Boost v5.5.0",
        "Boost v5.5.0"
    }},
    {"btn.code_mode", {
        "Kod Modu",
        "Code Mode",
        "Modo Código",
        "Режим кода",
        "Code-Modus",
        "Kode-modus"
    }},
    {"btn.visual_designer", {
        "Görsel Tasarımcı",
        "Visual Designer",
        "Diseñador Visual",
        "Визуальный дизайнер",
        "Visueller Designer",
        "Visuele Ontwerper"
    }},
    {"common.apply", {
        "Uygula",
        "Apply",
        "Aplicar",
        "Применить",
        "Anwenden",
        "Pas toe"
    }},
    {"common.cancel", {
        "İptal",
        "Cancel",
        "Cancelar",
        "Отмена",
        "Abbrechen",
        "Kanselleer"
    }},
    {"common.close", {
        "Kapat",
        "Close",
        "Cerrar",
        "Закрыть",
        "Schließen",
        "Sluit"
    }},
    {"common.ok", {
        "Tamam",
        "OK",
        "Aceptar",
        "ОК",
        "OK",
        "Goed"
    }},
    {"common.save", {
        "Kaydet",
        "Save",
        "Guardar",
        "Сохранить",
        "Speichern",
        "Stoor"
    }},
    {"common.search", {
        "Ara",
        "Search",
        "Buscar",
        "Поиск",
        "Suchen",
        "Soek"
    }},
    {"ext.add_local", {
        "Yerel Eklenti Ekle (.bpack)",
        "Add Local Extension (.bpack)",
        "Añadir Extensión Local (.bpack)",
        "Добавить локальное расширение (.bpack)",
        "Lokale Erweiterung hinzufügen (.bpack)",
        "Voeg Plaaslike Uitbreiding By (.bpack)"
    }},
    {"ext.install", {
        "Kur",
        "Install",
        "Instalar",
        "Установить",
        "Installieren",
        "Installeer"
    }},
    {"ext.installed", {
        "KURULU",
        "INSTALLED",
        "INSTALADAS",
        "УСТАНОВЛЕННЫЕ",
        "INSTALLIERT",
        "GEÏNSTALLEER"
    }},
    {"ext.recommended", {
        "ÖNERİLENLER",
        "RECOMMENDED",
        "RECOMENDADAS",
        "РЕКОМЕНДУЕМЫЕ",
        "EMPFOHLEN",
        "AANBEVEEL"
    }},
    {"ext.search_placeholder", {
        "Boost Paketlerinde Ara...",
        "Search Boost Packages...",
        "Buscar paquetes de Boost...",
        "Поиск пакетов Boost...",
        "Boost-Pakete durchsuchen...",
        "Soek Boost-pakkette..."
    }},
    {"ext.title", {
        "EKLENTİLER",
        "EXTENSIONS",
        "EXTENSIONES",
        "РАСШИРЕНИЯ",
        "ERWEITERUNGEN",
        "UITBREIDINGS"
    }},
    {"ext.uninstall", {
        "Kaldır",
        "Uninstall",
        "Desinstalar",
        "Удалить",
        "Deinstallieren",
        "Verwyder"
    }},
    {"installer.accept", {
        "Lisans koşullarını kabul ediyorum",
        "I accept the license terms",
        "Acepto los términos de licencia",
        "Я принимаю условия лицензии",
        "Ich akzeptiere die Lizenzbedingungen",
        "Ek aanvaar die lisensievoorwaardes"
    }},
    {"installer.browse", {
        "Gözat...",
        "Browse...",
        "Examinar...",
        "Обзор...",
        "Durchsuchen...",
        "Blaai..."
    }},
    {"installer.cancel", {
        "İptal",
        "Cancel",
        "Cancelar",
        "Отмена",
        "Abbrechen",
        "Kanselleer"
    }},
    {"installer.complete", {
        "Boost v5.5.0 kurulumu başarıyla tamamlandı.",
        "Boost v5.5.0 installation completed successfully.",
        "La instalación de Boost v5.5.0 se completó con éxito.",
        "Установка Boost v5.5.0 успешно завершена.",
        "Die Installation von Boost v5.5.0 wurde erfolgreich abgeschlossen.",
        "Boost v5.5.0-installasie is suksesvol voltooi."
    }},
    {"installer.finish", {
        "Bitir",
        "Finish",
        "Finalizar",
        "Готово",
        "Fertigstellen",
        "Voltooi"
    }},
    {"installer.install", {
        "Kurulumu Başlat",
        "Start Installation",
        "Iniciar Instalación",
        "Начать установку",
        "Installation starten",
        "Begin Installasie"
    }},
    {"installer.installing", {
        "Dosyalar kuruluyor...",
        "Installing files...",
        "Instalando archivos...",
        "Установка файлов...",
        "Dateien werden installiert...",
        "Installeer lêers..."
    }},
    {"installer.next", {
        "İleri",
        "Next",
        "Siguiente",
        "Далее",
        "Weiter",
        "Volgende"
    }},
    {"installer.path", {
        "Kurulum Klasörü",
        "Installation Folder",
        "Carpeta de Instalación",
        "Папка установки",
        "Installationsordner",
        "Installasiegids"
    }},
    {"installer.plugins", {
        "Başlangıç Paketleri ve Eklentiler",
        "Starter Packages & Extensions",
        "Paquetes y Extensiones Iniciales",
        "Стартовые пакеты и расширения",
        "Starter-Pakete & Erweiterungen",
        "Beginpakkette en Uitbreidings"
    }},
    {"installer.select_all", {
        "Önerilenleri Seç",
        "Select Recommended",
        "Seleccionar Recomendados",
        "Выбрать рекомендуемые",
        "Empfohlene auswählen",
        "Kies Aanbevole"
    }},
    {"installer.title", {
        "Boost v5.5.0 Kurulum Sihirbazı",
        "Boost v5.5.0 Setup Wizard",
        "Asistente de Instalación de Boost v5.5.0",
        "Мастер установки Boost v5.5.0",
        "Boost v5.5.0 Installationsassistent",
        "Boost v5.5.0 Opstelslimmerd"
    }},
    {"installer.warn_no_plugins", {
        "Uyarı: Hiçbir eklenti seçilmedi. Temel derleyici kurulacak, paketleri daha sonra IDE içinden ekleyebilirsin.",
        "Warning: No plugins selected. The core compiler will be installed; you can add packages later inside the IDE.",
        "Advertencia: No se seleccionaron complementos. Se instalará el compilador base; podrás añadir paquetes luego desde el IDE.",
        "Предупреждение: расширения не выбраны. Будет установлен базовый компилятор; пакеты можно добавить позже в IDE.",
        "Warnung: Keine Erweiterungen ausgewählt. Der Basis-Compiler wird installiert; Pakete können später in der IDE hinzugefügt werden.",
        "Waarskuwing: Geen uitbreidings gekies nie. Die kern-samesteller sal geïnstalleer word; jy kan later pakkette in die IDE byvoeg."
    }},
    {"lang.label", {
        "Dil",
        "Language",
        "Idioma",
        "Язык",
        "Sprache",
        "Taal"
    }},
    {"menu.author_plugin", {
        "Eklenti Oluştur",
        "Author Plugin",
        "Crear Complemento",
        "Создать плагин",
        "Plugin erstellen",
        "Skep Inprop"
    }},
    {"menu.build", {
        "Derle",
        "Build",
        "Compilar",
        "Сборка",
        "Erstellen",
        "Bou"
    }},
    {"menu.edit", {
        "Düzenle",
        "Edit",
        "Editar",
        "Правка",
        "Bearbeiten",
        "Redigeer"
    }},
    {"menu.file", {
        "Dosya",
        "File",
        "Archivo",
        "Файл",
        "Datei",
        "Lêer"
    }},
    {"menu.help", {
        "Yardım",
        "Help",
        "Ayuda",
        "Справка",
        "Hilfe",
        "Hulp"
    }},
    {"menu.run", {
        "Çalıştır",
        "Run",
        "Ejecutar",
        "Выполнить",
        "Ausführen",
        "Hardloop"
    }},
    {"menu.selection", {
        "Seçim",
        "Selection",
        "Selección",
        "Выделение",
        "Auswahl",
        "Keuse"
    }},
    {"menu.terminal", {
        "Terminal",
        "Terminal",
        "Terminal",
        "Терминал",
        "Terminal",
        "Terminaal"
    }},
    {"menu.view", {
        "Görünüm",
        "View",
        "Ver",
        "Вид",
        "Ansicht",
        "Aansig"
    }},
    {"panel.console", {
        "ÇIKTI",
        "OUTPUT",
        "SALIDA",
        "ВЫВОД",
        "AUSGABE",
        "AFVOER"
    }},
    {"panel.problems", {
        "SORUNLAR",
        "PROBLEMS",
        "PROBLEMAS",
        "ПРОБЛЕМЫ",
        "PROBLEME",
        "PROBLEME"
    }},
    {"panel.terminal", {
        "TERMİNAL",
        "TERMINAL",
        "TERMINAL",
        "ТЕРМИНАЛ",
        "TERMINAL",
        "TERMINAAL"
    }},
    {"plugin.build_triplet", {
        ".bpack + .bpackext + .b7zip Üret",
        "Build .bpack + .bpackext + .b7zip",
        "Generar .bpack + .bpackext + .b7zip",
        "Собрать .bpack + .bpackext + .b7zip",
        ".bpack + .bpackext + .b7zip erstellen",
        "Bou .bpack + .bpackext + .b7zip"
    }},
    {"plugin.category", {
        "Kategori",
        "Category",
        "Categoría",
        "Категория",
        "Kategorie",
        "Kategorie"
    }},
    {"plugin.display_name", {
        "Görünen Ad",
        "Display Name",
        "Nombre Visible",
        "Отображаемое имя",
        "Anzeigename",
        "Vertoonnaam"
    }},
    {"plugin.id", {
        "Paket Kimliği",
        "Package ID",
        "ID del Paquete",
        "ID пакета",
        "Paket-ID",
        "Pakket-ID"
    }},
    {"plugin.source", {
        "Boost Kaynak Kodu (.bst)",
        "Boost Source Code (.bst)",
        "Código Fuente Boost (.bst)",
        "Исходный код Boost (.bst)",
        "Boost-Quellcode (.bst)",
        "Boost-bronkode (.bst)"
    }},
    {"plugin.title", {
        "Yerel Boost Eklentisi Oluşturucu",
        "Local Boost Plugin Authoring Studio",
        "Estudio de Creación de Complementos Boost",
        "Студия создания локальных плагинов Boost",
        "Studio für lokale Boost-Plugins",
        "Plaaslike Boost-inprop Skepstudio"
    }},
    {"status.build_failed", {
        "Derleme başarısız",
        "Build failed",
        "Error de compilación",
        "Ошибка сборки",
        "Erstellung fehlgeschlagen",
        "Bou het misluk"
    }},
    {"status.build_ok", {
        "Derleme tamamlandı",
        "Build succeeded",
        "Compilación exitosa",
        "Сборка успешна",
        "Erstellung erfolgreich",
        "Bou suksesvol"
    }},
    {"status.building", {
        "Derleniyor...",
        "Building...",
        "Compilando...",
        "Сборка...",
        "Wird erstellt...",
        "Bou tans..."
    }},
    {"status.ready", {
        "Hazır",
        "Ready",
        "Listo",
        "Готово",
        "Bereit",
        "Gereed"
    }},
    {"status.running", {
        "Çalıştırılıyor...",
        "Running...",
        "Ejecutando...",
        "Выполнение...",
        "Wird ausgeführt...",
        "Hardloop tans..."
    }},
    {"status.saved", {
        "Kaydedildi",
        "Saved",
        "Guardado",
        "Сохранено",
        "Gespeichert",
        "Gestoor"
    }},
    {"tab.author_plugin", {
        "Eklenti Oluştur",
        "Author Plugin",
        "Crear Complemento",
        "Создать плагин",
        "Plugin erstellen",
        "Skep Inprop"
    }},
    {"tab.release_notes", {
        "Sürüm Notları: 5.5.0",
        "Release Notes: 5.5.0",
        "Notas de Versión: 5.5.0",
        "Примечания к выпуску: 5.5.0",
        "Versionshinweise: 5.5.0",
        "Vrystellingsnotas: 5.5.0"
    }},
    {"tab.welcome", {
        "Hoş Geldin",
        "Welcome",
        "Bienvenido",
        "Добро пожаловать",
        "Willkommen",
        "Welkom"
    }},
    {"welcome.new_file", {
        "Yeni Dosya...",
        "New File...",
        "Nuevo Archivo...",
        "Новый файл...",
        "Neue Datei...",
        "Nuwe Lêer..."
    }},
    {"welcome.open_file", {
        "Dosya Aç...",
        "Open File...",
        "Abrir Archivo...",
        "Открыть файл...",
        "Datei öffnen...",
        "Maak Lêer Oop..."
    }},
    {"welcome.open_folder", {
        "Klasör Aç...",
        "Open Folder...",
        "Abrir Carpeta...",
        "Открыть папку...",
        "Ordner öffnen...",
        "Maak Gids Oop..."
    }},
    {"welcome.recent", {
        "Son Kullanılanlar",
        "Recent",
        "Recientes",
        "Недавние",
        "Zuletzt verwendet",
        "Onlangs"
    }},
    {"welcome.start", {
        "Başla",
        "Start",
        "Iniciar",
        "Начать",
        "Starten",
        "Begin"
    }},
    {"welcome.subtitle", {
        "Sıfır cl.exe, Yerel PE64 / ELF64 / Mach-O64 ve Görsel Tasarım Stüdyosu",
        "Zero cl.exe, Native PE64 / ELF64 / Mach-O64 & Visual Design Studio",
        "Sin cl.exe, PE64 / ELF64 / Mach-O64 Nativo y Estudio Visual",
        "Без cl.exe, нативные PE64 / ELF64 / Mach-O64 и визуальная студия",
        "Ohne cl.exe, natives PE64 / ELF64 / Mach-O64 & Design-Studio",
        "Sonder cl.exe, Inheemse PE64 / ELF64 / Mach-O64 & Ontwerpstudio"
    }},
    {"welcome.title", {
        "Boost IDE v5.5.0",
        "Boost IDE v5.5.0",
        "Boost IDE v5.5.0",
        "Boost IDE v5.5.0",
        "Boost IDE v5.5.0",
        "Boost IDE v5.5.0"
    }},
    {"welcome.walkthroughs", {
        "Rehberler ve Hızlı Başlangıç",
        "Walkthroughs",
        "Guías Rápidas",
        "Руководства",
        "Einführungen",
        "Deurlope"
    }}
});

template <size_t N>
constexpr bool IsStrictlySorted(const std::array<MultiLangEntry, N>& entries) noexcept {
    for (size_t i = 1u; i < N; ++i) {
        if (!(entries[i - 1u].key < entries[i].key)) {
            return false;
        }
    }
    return true;
}

static_assert(IsStrictlySorted(kEntries),
              "multi_lang.cpp sozluk anahtarlari kesin artan ASCII alfabetik sirada olmalidir.");

const char* LookupMultiLang(std::string_view key, int32_t lang_id) noexcept {
    const size_t lang_idx = (lang_id >= 0 && lang_id < BOOST_LANG_COUNT)
                                ? static_cast<size_t>(lang_id)
                                : static_cast<size_t>(BOOST_LANG_TR);
    size_t low = 0u;
    size_t high = kEntries.size();
    while (low < high) {
        const size_t mid = low + ((high - low) / 2u);
        const int cmp = kEntries[mid].key.compare(key);
        if (cmp == 0) {
            return kEntries[mid].values[lang_idx];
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

BOOST_CODETEXT_API void boost_i18n_set_lang(int32_t lang_id) {
    if (lang_id >= 0 && lang_id < BOOST_LANG_COUNT) {
        g_active_lang.store(lang_id, std::memory_order_relaxed);
    }
}

BOOST_CODETEXT_API int32_t boost_i18n_get_lang(void) {
    return g_active_lang.load(std::memory_order_relaxed);
}

BOOST_CODETEXT_API const char* boost_i18n_lang_code(int32_t lang_id) {
    if (lang_id >= 0 && lang_id < BOOST_LANG_COUNT) {
        return kLangCodes[static_cast<size_t>(lang_id)];
    }
    return "TR";
}

BOOST_CODETEXT_API const char* boost_i18n_lang_label(int32_t lang_id) {
    if (lang_id >= 0 && lang_id < BOOST_LANG_COUNT) {
        return kLangLabels[static_cast<size_t>(lang_id)];
    }
    return "Türkçe";
}

BOOST_CODETEXT_API const char* boost_i18n_tr(const char* key) {
    try {
        if (key == nullptr) {
            return "";
        }
        const int32_t lang = g_active_lang.load(std::memory_order_relaxed);
        const char* found = LookupMultiLang(std::string_view(key), lang);
        return (found != nullptr) ? found : key;
    } catch (...) {
        return (key != nullptr) ? key : "";
    }
}

BOOST_EXTERN_C_END
