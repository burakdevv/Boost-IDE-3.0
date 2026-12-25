/**
 * @file    ide_shell.hpp
 * @module  Boost.IDE.Shell (GUI-IDE.dll)
 * @purpose Boost IDE v5.5.0 (VS Code Modern Dark çizgisi) için renk token'larını,
 *          4px/8px ızgara yerleşim sabitlerini, Activity Bar ve orta alan görünüm
 *          modlarını, çapraz platform derleme hedef kimliklerini ve PIMPL korumalı
 *          ana pencere sınıfı (`IdeShellWindow`) bildirimini tanımlar.
 *          Not: Başlık dosyası `<windows.h>` içermez; tüm Win32/D2D/COM/D3D11
 *          ayrıntıları `ide_shell.cpp` içindeki `Impl` yapısında yalıtılır.
 *          Bağımlılıklar: <cstdint>, <memory>, <string>.
 */
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace boost::ide {

// `boost_ide.h` (0..4) ile geriye dönük uyumlu ek çapraz platform derleme hedefleri.
inline constexpr int32_t kIdeBuildLinuxElf64   = 5;
inline constexpr int32_t kIdeBuildMacosMacho64 = 6;

/**
 * @brief Boost IDE v5.5.0 VS Code Modern Dark renk paleti (0xRRGGBB sabitleri).
 * @note  Katı 4px/8px ızgara ve WCAG AA (>= 4.5:1) kontrastlı katmanlı nötr yüzeyler
 *        kullanır; cyberpunk, neon glow, hologram, scanline veya glitch renkleri yasaktır.
 */
struct IdePalette {
    // Ana Chrome Yüzeyleri (Başlık Çubuğu, Activity Bar, Sol Yan Panel, Durum Çubuğu)
    static constexpr uint32_t kChromeBg         = 0x181818u;
    static constexpr uint32_t kTitleBarBg       = 0x181818u;
    static constexpr uint32_t kActivityBarBg    = 0x181818u;
    static constexpr uint32_t kSideBarBg        = 0x181818u;
    static constexpr uint32_t kStatusBarBg      = 0x181818u;
    static constexpr uint32_t kTabBarBg         = 0x181818u;
    static constexpr uint32_t kBottomPanelBg    = 0x181818u;

    // Çalışma Alanı Yüzeyleri (Editör, Welcome, Release Notes, Eklenti Yaz, Tasarım Tuvali)
    static constexpr uint32_t kEditorBg         = 0x1F1F1Fu;
    static constexpr uint32_t kWelcomeBg        = 0x1F1F1Fu;
    static constexpr uint32_t kTabActiveBg      = 0x1F1F1Fu;
    static constexpr uint32_t kTabHoverBg       = 0x252526u;
    static constexpr uint32_t kEditorGutterBg   = 0x1F1F1Fu;
    static constexpr uint32_t kEditorLineActive = 0x262626u;
    static constexpr uint32_t kEditorSelection  = 0x264F78u;
    static constexpr uint32_t kCanvasBg         = 0x141414u;

    // Kartlar, Açılır Menüler, Girdi Alanları ve İnce 1px Ayırıcılar
    static constexpr uint32_t kCardBg           = 0x252526u;
    static constexpr uint32_t kCardHoverBg      = 0x2B2B2Du;
    static constexpr uint32_t kSurfaceElevated  = 0x252526u;
    static constexpr uint32_t kInputBg          = 0x222222u;
    static constexpr uint32_t kInputFocusBg     = 0x252526u;
    static constexpr uint32_t kBorderSubtle     = 0x2B2B2Bu;
    static constexpr uint32_t kBorderInput      = 0x3C3C3Cu;
    static constexpr uint32_t kBorderHover      = 0x4E4E4Eu;
    static constexpr uint32_t kRowHoverBg       = 0x2A2D2Eu;
    static constexpr uint32_t kRowSelectedBg    = 0x04395Eu;
    static constexpr uint32_t kShadowDark       = 0x0C0C0Cu;

    // Pencere Kontrolleri (—, □, ×)
    static constexpr uint32_t kWinBtnHover      = 0x2D2D2Du;
    static constexpr uint32_t kWinCloseHover    = 0xE81123u;

    // Tekil Teknik Vurgu Rengi (VS Code Mavi)
    static constexpr uint32_t kAccentPrimary    = 0x0078D4u;
    static constexpr uint32_t kAccentHover      = 0x026EC1u;
    static constexpr uint32_t kAccentPressed    = 0x005A9Eu;
    static constexpr uint32_t kStatusBadgeBg    = 0x007ACCu;

    // Tasarım Modu Sabit Alt Çubuk Butonu (Belirgin Gri + Net Beyaz Metin)
    static constexpr uint32_t kDesignBtnBg      = 0x4B5563u;
    static constexpr uint32_t kDesignBtnHover   = 0x6B7280u;
    static constexpr uint32_t kDesignBtnPressed = 0x374151u;

    // Tipografi Renkleri (WCAG AA >= 4.5:1)
    static constexpr uint32_t kTextPrimary      = 0xCCCCCCu;
    static constexpr uint32_t kTextWhite        = 0xFFFFFFu;
    static constexpr uint32_t kTextSecondary    = 0x8B949Eu;
    static constexpr uint32_t kTextMuted        = 0x6E7681u;

    // Semantik Durum Renkleri
    static constexpr uint32_t kStatusSuccess    = 0x22C55Eu;
    static constexpr uint32_t kStatusWarning    = 0xF59E0Bu;
    static constexpr uint32_t kStatusError      = 0xEF4444u;
    static constexpr uint32_t kStatusInfo       = 0x38BDF8u;

    // Inspector ve Tasarım Kılavuz Çizgisi
    static constexpr uint32_t kInspectorFieldBg = 0x222222u;
    static constexpr uint32_t kSnapGuideLine    = 0x38BDF8u;
};

/**
 * @brief 96 DPI (1.0x) tabanlı katı 4px/8px ızgara yerleşim ölçüleri.
 * @note  PerMonitorV2 DPI değişimlerinde tüm değerler aktif DPI ölçeğiyle çarpılır.
 */
struct IdeMetrics {
    static constexpr int32_t kTopBarHeight         = 36;
    static constexpr int32_t kLogoIconSize         = 20;
    static constexpr int32_t kWinBtnWidth          = 46;
    static constexpr int32_t kActivityBarWidth     = 48;
    static constexpr int32_t kSideBarWidth         = 276;
    static constexpr int32_t kRightPanelWidth      = 304;
    static constexpr int32_t kBottomPanelHeight    = 192;
    static constexpr int32_t kTabBarHeight         = 36;
    static constexpr int32_t kStatusBarHeight      = 24;
    static constexpr int32_t kDesignToggleHeight   = 36;
    static constexpr int32_t kDesignerToolHeight   = 36;
    static constexpr int32_t kManifestFieldHeight  = 36;
    static constexpr int32_t kInspectorRowHeight   = 32;
    static constexpr int32_t kExtCardHeight        = 76;
    static constexpr int32_t kSpace1               = 4;
    static constexpr int32_t kSpace2               = 8;
    static constexpr int32_t kSpace3               = 12;
    static constexpr int32_t kSpace4               = 16;
    static constexpr int32_t kDefaultWindowWidth   = 1400;
    static constexpr int32_t kDefaultWindowHeight  = 860;
    static constexpr int32_t kMinWindowWidth       = 980;
    static constexpr int32_t kMinWindowHeight      = 620;
};

/**
 * @brief Sol dikey Activity Bar'da seçilebilen 5 ana görünüm.
 */
enum class IdeActivityView : int32_t {
    Explorer   = 0,
    Search     = 1,
    Build      = 2,
    Designer   = 3,
    Extensions = 4
};

/**
 * @brief Orta ana çalışma alanının aktif sekme/görünüm modu.
 */
enum class IdeCenterMode : int32_t {
    Welcome        = 0,
    ReleaseNotes   = 1,
    CodeEditor     = 2,
    VisualDesigner = 3,
    ManifestEditor = 4,
    AuthorPlugin   = 5
};

/**
 * @brief Sağ yardımcı panelin aktif görünümü (Canlı Önizleme veya Inspector).
 */
enum class IdeRightPanelMode : int32_t {
    LivePreview = 0,
    Inspector   = 1
};

/**
 * @brief Özel koyu sağ tık bağlam menüsünün (context menu) aktif türü.
 */
enum class IdeContextMenuKind : int32_t {
    None     = 0,
    Explorer = 1,
    Editor   = 2
};

/**
 * @brief Özel koyu modal giriş/onay kutusu türü.
 */
enum class IdeModalKind : int32_t {
    None          = 0,
    NewFile       = 1,
    NewFolder     = 2,
    RenameItem    = 3,
    ConfirmDelete = 4
};

/**
 * @brief  Boost grafik masaüstü IDE ana pencere ve olay döngüsü yöneticisi.
 * @note   Sahiplik (ownership): `m_impl` üzerinden tüm Win32 HWND, çift tamponlu
 *         DIB/Direct2D kaynakları, `WindowsBoost` yüzeyleri, `Designer` belgesi,
 *         `BoostPackages` dinamik köprüsü ve arka plan derleme iş parçacığı
 *         deterministik (RAII) yönetilir. Kopyalanamaz.
 *         Thread-safety: Pencere oluşturma, mesaj döngüsü ve çizim yalnızca ana UI
 *         iş parçacığında yürütülür; derleme/çalıştırma arka plan `std::thread`
 *         içinde çalışıp `PostMessageW` ile sonucu UI izleğine iletir.
 */
class IdeShellWindow {
public:
    IdeShellWindow();
    ~IdeShellWindow() noexcept;

    IdeShellWindow(const IdeShellWindow&) = delete;
    IdeShellWindow& operator=(const IdeShellWindow&) = delete;
    IdeShellWindow(IdeShellWindow&&) noexcept;
    IdeShellWindow& operator=(IdeShellWindow&&) noexcept;

    /**
     * @brief  DPI farkındalığını açar, Win32 IDE penceresini kurar, Windows 11 koyu
     *         kromunu uygular, çalışma alanı dosyalarını özyinelemeli tarar ve alt
     *         sistemleri bağlar.
     * @param  workspaceDirUtf8 Açılacak proje klasörü (boşsa aktif çalışma dizini kullanılır).
     * @param  selfTestMode     true ise etkileşimsiz doğrulama turu için başlatılır.
     * @return Başarıda true, pencere veya temel alt sistem hatasında false.
     */
    bool Initialize(const std::string& workspaceDirUtf8, bool selfTestMode);

    /**
     * @brief  Etkileşimli Win32 mesaj döngüsünü pencere kapanana kadar yürütür.
     * @return Süreç çıkış kodu (normal kapanışta 0).
     */
    int32_t RunMessageLoop();

    /**
     * @brief  `BoostIDE.exe --self-test` uçtan uca doğrulama paketini çalıştırır:
     *         Splash video (`acilis.mp4`), Logo (`LogoLoaded=1`), 6 dil geçişi,
     *         45 paketlik katalog ve `"Boost Rules"` araması, Welcome / Release Notes /
     *         Extensions / Eklenti Yaz / CodeEditor / VisualDesigner görünüm geçişleri
     *         ve D3D11/Direct2D çizimini fiilen doğrulayıp 0 döner.
     * @return Tüm kontroller geçtiyse 0, hata durumunda negatif/sıfır-dışı doğrulama kodu.
     */
    int32_t RunSelfTest();

    /**
     * @brief  Arka plan derleme iş parçacığını güvenle bekler (join), tüm DLL tutamaçlarını
     *         ve Win32/GDI/Direct2D kaynaklarını ters sırada serbest bırakır.
     */
    void Shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace boost::ide
