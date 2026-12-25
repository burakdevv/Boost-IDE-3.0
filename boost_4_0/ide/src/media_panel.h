/**
 * @file    media_panel.h
 * @module  BoostIDE.UI.MediaPanel
 * @purpose PNG/JPG DX12 doku goruntuleyici, MP3/WAV ses oynatici ve MP4 ilk kare video onizleyici.
 */
#pragma once

#include "bcs_bridge.h"
#include "dx12_context.h"

#include <string>

namespace boost_ide::media {

/// @brief Tum medya araclarini tek sekmede sunan panel (RAII doku sahiplikli).
class MediaPanel {
public:
    MediaPanel() = default;
    ~MediaPanel() = default;

    void Shutdown(dx12::Dx12Context& dx12) noexcept;

    /**
     * @brief  Goruntu / Ses / Video alt sekmelerini cizer.
     */
    void Render(dx12::Dx12Context& dx12, bcs::BcsBridge& bcs);

    bool LoadImagePath(dx12::Dx12Context& dx12, const bcs::BcsBridge& bcs, const std::wstring& path);
    bool LoadVideoPath(dx12::Dx12Context& dx12, const bcs::BcsBridge& bcs, const std::wstring& path);

private:
    // PNG / JPG goruntu durumu.
    dx12::TextureHandle m_imageTex;
    std::string         m_imagePath;
    std::string         m_imageStatus = "Goruntu secilmedi (PNG/JPG/BMP).";
    float               m_imageZoom = 1.0f;

    // MP3 / WAV ses durumu.
    std::string m_audioPath;
    std::string m_audioStatus = "Ses dosyasi secilmedi (MP3/WAV).";
    bool        m_audioLoaded = false;

    // MP4 video durumu.
    dx12::TextureHandle m_videoFrameTex;
    std::string         m_videoPath;
    std::string         m_videoStatus = "Video secilmedi (MP4).";
    uint32_t            m_videoW = 0;
    uint32_t            m_videoH = 0;
    double              m_videoDuration = 0.0;
    double              m_videoFps = 0.0;
    std::string         m_videoCodec;
};

} // namespace boost_ide::media
