/**
 * @file    media_panel.cpp
 * @module  BoostIDE.UI.MediaPanel
 * @purpose WIC->DX12 SRV goruntu goruntuleyici, WinMM MCI ses oynatici ve Media Foundation MP4 onizleme.
 */
#include "media_panel.h"
#include "theme.h"

#include <imgui.h>
#include <nfd.h>

#include <algorithm>
#include <cstdio>

namespace boost_ide::media {

void MediaPanel::Shutdown(dx12::Dx12Context& dx12) noexcept {
    dx12.DestroyTexture(m_imageTex);
    dx12.DestroyTexture(m_videoFrameTex);
}

bool MediaPanel::LoadImagePath(dx12::Dx12Context& dx12, const bcs::BcsBridge& bcs, const std::wstring& path) {
    bcs::ImageRGBA img;
    std::string err;
    if (!bcs.LoadImageRGBA(path, img, err)) {
        m_imageStatus = "Hata: " + err;
        return false;
    }
    if (!dx12.CreateTextureRGBA(img.pixels.data(), img.width, img.height, m_imageTex, err)) {
        m_imageStatus = "DX12 Doku Hatasi: " + err;
        return false;
    }
    m_imagePath = bcs::BcsBridge::WideToUtf8(path);
    m_imageStatus = std::to_string(img.width) + "x" + std::to_string(img.height) +
                    " RGBA8 | " + img.backend;
    return true;
}

bool MediaPanel::LoadVideoPath(dx12::Dx12Context& dx12, const bcs::BcsBridge& bcs, const std::wstring& path) {
    bcs::VideoInfo info;
    std::string err;
    if (!bcs.ProbeVideoMp4(path, info, err)) {
        m_videoStatus = "Hata: " + err;
        return false;
    }
    m_videoPath = bcs::BcsBridge::WideToUtf8(path);
    m_videoW = info.width;
    m_videoH = info.height;
    m_videoDuration = info.durationSec;
    m_videoFps = info.fps;
    m_videoCodec = info.codec;

    if (!info.firstFrame.pixels.empty()) {
        dx12.CreateTextureRGBA(info.firstFrame.pixels.data(),
                               info.firstFrame.width, info.firstFrame.height,
                               m_videoFrameTex, err);
    }
    char buf[256]{};
    std::snprintf(buf, sizeof(buf), "%ux%u | %.2f fps | %.1f sn | %s | %s",
                  m_videoW, m_videoH, m_videoFps, m_videoDuration,
                  m_videoCodec.c_str(), info.backend.c_str());
    m_videoStatus = buf;
    return true;
}

void MediaPanel::Render(dx12::Dx12Context& dx12, bcs::BcsBridge& bcs) {
    if (ImGui::BeginTabBar("##MediaTabs")) {
        // 1) Goruntu Goruntuleyici (PNG / JPG -> D3D12 SRV)
        if (ImGui::BeginTabItem("Goruntu (PNG/JPG)")) {
            if (ImGui::Button("Goruntu Ac...")) {
                nfdu8filteritem_t filters[1] = { { "Images", "png,jpg,jpeg,bmp" } };
                nfdu8char_t* outPath = nullptr;
                if (NFD_OpenDialogU8(&outPath, filters, 1, nullptr) == NFD_OKAY && outPath != nullptr) {
                    LoadImagePath(dx12, bcs, bcs::BcsBridge::Utf8ToWide(outPath));
                    NFD_FreePathU8(outPath);
                }
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderFloat("Yakinlastirma", &m_imageZoom, 0.1f, 4.0f, "%.2fx");
            ImGui::TextColored(theme::Palette::TextMuted, "%s", m_imageStatus.c_str());
            if (!m_imagePath.empty()) {
                ImGui::TextColored(theme::Palette::TextDisabled, "%s", m_imagePath.c_str());
            }
            ImGui::Separator();
            if (m_imageTex.valid()) {
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                const float fitScale = std::min(avail.x / static_cast<float>(m_imageTex.width),
                                                avail.y / static_cast<float>(m_imageTex.height));
                const float scale = std::max(0.05f, fitScale * m_imageZoom);
                const ImVec2 drawSize(static_cast<float>(m_imageTex.width) * scale,
                                      static_cast<float>(m_imageTex.height) * scale);
                ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_imageTex.gpuHandle.ptr)), drawSize);
            } else {
                ImGui::Spacing();
                ImGui::TextColored(theme::Palette::TextMuted,
                                   "Onizlemek icin yukaridan bir PNG, JPG veya BMP dosyasi sec.");
            }
            ImGui::EndTabItem();
        }

        // 2) Ses Oynatici (MP3 / WAV)
        if (ImGui::BeginTabItem("Ses (MP3/WAV)")) {
            if (ImGui::Button("Ses Ac & Cal...")) {
                nfdu8filteritem_t filters[1] = { { "Audio", "mp3,wav" } };
                nfdu8char_t* outPath = nullptr;
                if (NFD_OpenDialogU8(&outPath, filters, 1, nullptr) == NFD_OKAY && outPath != nullptr) {
                    std::string backend, err;
                    m_audioPath = outPath;
                    if (bcs.PlayAudioFile(bcs::BcsBridge::Utf8ToWide(outPath), backend, err)) {
                        m_audioLoaded = true;
                        m_audioStatus = "Caliniyor (" + backend + ")";
                    } else {
                        m_audioLoaded = false;
                        m_audioStatus = "Hata: " + err;
                    }
                    NFD_FreePathU8(outPath);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Durdur")) {
                bcs.StopAudio();
                m_audioStatus = "Durduruldu.";
            }
            ImGui::TextColored(theme::Palette::TextMuted, "%s", m_audioStatus.c_str());
            if (!m_audioPath.empty()) {
                ImGui::TextWrapped("Dosya: %s", m_audioPath.c_str());
            }
            double pos = 0.0, dur = 0.0;
            bool playing = false;
            if (bcs.QueryAudioStatus(pos, dur, playing)) {
                const float frac = (dur > 0.01) ? static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)) : 0.0f;
                char overlay[64]{};
                std::snprintf(overlay, sizeof(overlay), "%.1f / %.1f sn (%s)", pos, dur,
                              playing ? "Oynuyor" : "Bekliyor");
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 18.0f), overlay);
            }
            ImGui::EndTabItem();
        }

        // 3) Video Onizleme (MP4 -> Media Foundation + DX12 SRV ilk kare)
        if (ImGui::BeginTabItem("Video (MP4)")) {
            if (ImGui::Button("MP4 Ac...")) {
                nfdu8filteritem_t filters[1] = { { "Video", "mp4" } };
                nfdu8char_t* outPath = nullptr;
                if (NFD_OpenDialogU8(&outPath, filters, 1, nullptr) == NFD_OKAY && outPath != nullptr) {
                    LoadVideoPath(dx12, bcs, bcs::BcsBridge::Utf8ToWide(outPath));
                    NFD_FreePathU8(outPath);
                }
            }
            ImGui::TextColored(theme::Palette::TextMuted, "%s", m_videoStatus.c_str());
            if (!m_videoPath.empty()) {
                ImGui::TextColored(theme::Palette::TextDisabled, "%s", m_videoPath.c_str());
            }
            ImGui::Separator();
            if (m_videoFrameTex.valid()) {
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                const float scale = std::min(avail.x / static_cast<float>(m_videoFrameTex.width),
                                             avail.y / static_cast<float>(m_videoFrameTex.height));
                const ImVec2 drawSize(static_cast<float>(m_videoFrameTex.width) * std::max(0.05f, scale),
                                      static_cast<float>(m_videoFrameTex.height) * std::max(0.05f, scale));
                ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_videoFrameTex.gpuHandle.ptr)), drawSize);
            } else {
                ImGui::Spacing();
                ImGui::TextColored(theme::Palette::TextMuted,
                                   "Meta bilgi ve ilk kare onizlemesi icin bir MP4 dosyasi sec.");
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

} // namespace boost_ide::media
