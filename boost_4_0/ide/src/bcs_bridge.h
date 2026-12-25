/**
 * @file    bcs_bridge.h
 * @module  BoostIDE.Core.BCS
 * @purpose `bcs.dll` dinamik koprusu + gercek Windows yerel (WIC, WinMM MCI, Media Foundation) arka uclari.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace boost_ide::bcs {

/// @brief Sozdizimi vurgulamasi icin tek bir token araligi.
enum class TokenKind : uint8_t {
    Plain = 0,
    Keyword,
    Type,
    Function,
    String,
    Number,
    Comment,
    Preprocessor,
    Operator,
    Punctuation,
};

struct SyntaxToken {
    uint32_t start = 0;   ///< Satir ici baslangic bayt ofseti.
    uint32_t length = 0;  ///< Token uzunlugu (bayt).
    TokenKind kind = TokenKind::Plain;
};

/// @brief Cozulmus RGBA8 goruntu verisi.
struct ImageRGBA {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels; ///< width * height * 4 bayt RGBA8.
    std::string backend;         ///< "bcs.dll" veya "WIC".
};

/// @brief MP4 video meta bilgisi ve istege bagli ilk kare onizlemesi.
struct VideoInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    double durationSec = 0.0;
    double fps = 0.0;
    std::string codec;
    std::string backend;
    ImageRGBA firstFrame;
};

/// @brief `bcs.dll` durum bilgisi ve medya/token API sarmalayicisi (RAII, kopyalanamaz).
class BcsBridge {
public:
    BcsBridge() = default;
    ~BcsBridge();

    BcsBridge(const BcsBridge&) = delete;
    BcsBridge& operator=(const BcsBridge&) = delete;

    /// @brief `bcs.dll` dosyasini exe yaninda veya ../sdk yollarinda arayip yukler.
    void Initialize();
    void Shutdown() noexcept;

    bool IsDllLoaded() const noexcept { return m_module != nullptr; }
    const std::string& GetDllPath() const noexcept { return m_dllPath; }
    const std::string& GetStatusText() const noexcept { return m_statusText; }

    /**
     * @brief  Tek satiri dosya uzantisina gore tokenlara ayirir (`bcs_syntax_tokenize_line` veya yerlesik tokenizer).
     */
    void TokenizeLine(const std::string& line, const std::string& extension,
                      std::vector<SyntaxToken>& outTokens) const;

    /**
     * @brief  PNG / JPG / BMP dosyasini RGBA8 tamponuna cozer (`bcs_image_load_rgba` veya WIC).
     */
    bool LoadImageRGBA(const std::wstring& path, ImageRGBA& outImage, std::string& outError) const;

    /**
     * @brief  MP3 / WAV ses dosyasini calar (`bcs_audio_play_file` veya WinMM MCI).
     */
    bool PlayAudioFile(const std::wstring& path, std::string& outBackend, std::string& outError);

    /// @brief Aktif ses calmaya son verir.
    void StopAudio() noexcept;

    /// @brief Ses calmada olup olmadigini ve mevcut pozisyonu (saniye) dondurur.
    bool QueryAudioStatus(double& outPosSec, double& outDurationSec, bool& outPlaying) const;

    /**
     * @brief  MP4 video dosyasinin meta bilgisini ve ilk karesini okur (`bcs_video_probe_mp4` veya Media Foundation).
     */
    bool ProbeVideoMp4(const std::wstring& path, VideoInfo& outInfo, std::string& outError) const;

    /// @brief UTF-8 <-> UTF-16 yardimci donusturuculer.
    static std::wstring Utf8ToWide(const std::string& s);
    static std::string WideToUtf8(const std::wstring& w);

private:
    void* m_module = nullptr;           ///< Yuklenen bcs.dll HMODULE tutamaci.
    void* m_fnTokenize = nullptr;       ///< Opsiyonel bcs_syntax_tokenize_line
    void* m_fnImageLoad = nullptr;      ///< Opsiyonel bcs_image_load_rgba
    void* m_fnAudioPlay = nullptr;      ///< Opsiyonel bcs_audio_play_file
    void* m_fnAudioStop = nullptr;      ///< Opsiyonel bcs_audio_stop
    void* m_fnVideoProbe = nullptr;     ///< Opsiyonel bcs_video_probe_mp4
    bool  m_mciActive = false;
    bool  m_mfStarted = false;
    std::string m_dllPath;
    std::string m_statusText = "bcs.dll aranmadi";
};

} // namespace boost_ide::bcs
