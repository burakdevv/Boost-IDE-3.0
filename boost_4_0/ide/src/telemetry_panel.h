/**
 * @file    telemetry_panel.h
 * @module  BoostIDE.UI.Telemetry
 * @purpose `ImPlot` canli FPS, kare suresi (ms), RAM kullanimi (MB) ve derleme suresi grafikleri.
 */
#pragma once

#include <cstdint>
#include <vector>

namespace boost_ide::telemetry {

/// @brief Sabit boyutlu halka tampon (ring buffer) ile sifir heap tahsisli telemetri paneli.
class TelemetryPanel {
public:
    static constexpr int kHistoryCapacity = 180;

    TelemetryPanel();

    /// @brief Her karede gercek FPS, kare suresi (ms) ve surec RAM (MB) olcumu ekler.
    void RecordFrame(float deltaSeconds);

    /// @brief Tamamlanan bir derleme isleminin suresini (ms) kaydeder.
    void RecordBuildDuration(float durationMs);

    /// @brief ImPlot canli 2x2 grafik izgarasini cizer.
    void Render();

    float GetCurrentFps() const noexcept { return m_lastFps; }
    float GetCurrentFrameMs() const noexcept { return m_lastFrameMs; }
    float GetCurrentMemoryMb() const noexcept { return m_lastMemoryMb; }

private:
    std::vector<float> m_xAxis;
    std::vector<float> m_fpsHistory;
    std::vector<float> m_frameMsHistory;
    std::vector<float> m_memoryMbHistory;
    std::vector<float> m_buildMsHistory;

    int   m_offset = 0;
    float m_sampleAccum = 0.0f;
    float m_lastFps = 0.0f;
    float m_lastFrameMs = 0.0f;
    float m_lastMemoryMb = 0.0f;
    float m_lastBuildMs = 0.0f;
};

} // namespace boost_ide::telemetry
