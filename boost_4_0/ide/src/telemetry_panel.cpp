/**
 * @file    telemetry_panel.cpp
 * @module  BoostIDE.UI.Telemetry
 * @purpose Win32 PSAPI bellek olcumu ve ImPlot 1.1 canli performans grafikleri.
 */
#include "telemetry_panel.h"
#include "theme.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

#include <imgui.h>
#include <implot.h>

#include <algorithm>

namespace boost_ide::telemetry {

namespace {

float QueryProcessMemoryMb() noexcept {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (::GetProcessMemoryInfo(::GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<float>(pmc.WorkingSetSize) / (1024.0f * 1024.0f);
    }
    return 0.0f;
}

} // namespace

TelemetryPanel::TelemetryPanel()
    : m_xAxis(kHistoryCapacity, 0.0f)
    , m_fpsHistory(kHistoryCapacity, 0.0f)
    , m_frameMsHistory(kHistoryCapacity, 0.0f)
    , m_memoryMbHistory(kHistoryCapacity, 0.0f) {
    for (int i = 0; i < kHistoryCapacity; ++i) {
        m_xAxis[i] = static_cast<float>(i);
    }
    m_buildMsHistory.reserve(64);
    m_lastMemoryMb = QueryProcessMemoryMb();
}

void TelemetryPanel::RecordFrame(float deltaSeconds) {
    const float clampedDt = std::max(deltaSeconds, 0.0001f);
    m_lastFrameMs = clampedDt * 1000.0f;
    m_lastFps     = 1.0f / clampedDt;

    m_sampleAccum += clampedDt;
    if (m_sampleAccum < 0.05f && m_offset > 0) {
        return;
    }
    m_sampleAccum = 0.0f;
    m_lastMemoryMb = QueryProcessMemoryMb();

    const int idx = m_offset % kHistoryCapacity;
    m_fpsHistory[idx]      = m_lastFps;
    m_frameMsHistory[idx]  = m_lastFrameMs;
    m_memoryMbHistory[idx] = m_lastMemoryMb;
    ++m_offset;
}

void TelemetryPanel::RecordBuildDuration(float durationMs) {
    m_lastBuildMs = durationMs;
    if (m_buildMsHistory.size() >= 64) {
        m_buildMsHistory.erase(m_buildMsHistory.begin());
    }
    m_buildMsHistory.push_back(durationMs);
}

void TelemetryPanel::Render() {
    ImGui::Text("FPS: %.1f", m_lastFps);
    ImGui::SameLine(140.0f);
    ImGui::Text("Kare: %.2f ms", m_lastFrameMs);
    ImGui::SameLine(290.0f);
    ImGui::Text("RAM: %.1f MB", m_lastMemoryMb);
    ImGui::SameLine(440.0f);
    ImGui::Text("Son Derleme: %.1f ms", m_lastBuildMs);
    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float halfW = std::max(160.0f, (avail.x - 10.0f) * 0.5f);
    const float halfH = std::max(130.0f, (avail.y - 10.0f) * 0.5f);

    const int startIdx = m_offset % kHistoryCapacity;

    // 1) FPS grafigi (ImPlot 1.1 ImPlotSpec API).
    if (ImPlot::BeginPlot("FPS##TeleFps", ImVec2(halfW, halfH))) {
        ImPlot::SetupAxes(nullptr, "fps", ImPlotAxisFlags_NoTickLabels, ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, kHistoryCapacity, ImGuiCond_Always);
        ImPlotSpec spec;
        spec.LineColor = theme::Palette::Success;
        spec.LineWeight = 1.8f;
        spec.Offset = startIdx;
        spec.Stride = sizeof(float);
        ImPlot::PlotLine("FPS", m_xAxis.data(), m_fpsHistory.data(), kHistoryCapacity, spec);
        ImPlot::EndPlot();
    }

    ImGui::SameLine();

    // 2) Kare suresi (ms).
    if (ImPlot::BeginPlot("Kare Suresi (ms)##TeleFrame", ImVec2(halfW, halfH))) {
        ImPlot::SetupAxes(nullptr, "ms", ImPlotAxisFlags_NoTickLabels, ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, kHistoryCapacity, ImGuiCond_Always);
        ImPlotSpec spec;
        spec.LineColor = theme::Palette::Accent;
        spec.LineWeight = 1.8f;
        spec.Offset = startIdx;
        spec.Stride = sizeof(float);
        ImPlot::PlotLine("Frame ms", m_xAxis.data(), m_frameMsHistory.data(), kHistoryCapacity, spec);
        ImPlot::EndPlot();
    }

    // 3) Bellek kullanimi (MB).
    if (ImPlot::BeginPlot("Bellek Kullanimi (MB)##TeleMem", ImVec2(halfW, halfH))) {
        ImPlot::SetupAxes(nullptr, "MB", ImPlotAxisFlags_NoTickLabels, ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, kHistoryCapacity, ImGuiCond_Always);
        ImPlotSpec spec;
        spec.LineColor = theme::Palette::Warning;
        spec.LineWeight = 1.8f;
        spec.Offset = startIdx;
        spec.Stride = sizeof(float);
        ImPlot::PlotLine("RAM MB", m_xAxis.data(), m_memoryMbHistory.data(), kHistoryCapacity, spec);
        ImPlot::EndPlot();
    }

    ImGui::SameLine();

    // 4) Derleme suresi (ms).
    if (ImPlot::BeginPlot("Derleme Suresi (ms)##TeleBuild", ImVec2(halfW, halfH))) {
        ImPlot::SetupAxes("Build #", "ms", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        if (!m_buildMsHistory.empty()) {
            ImPlotSpec spec;
            spec.FillColor = theme::Palette::Accent;
            spec.LineColor = theme::Palette::AccentHover;
            ImPlot::PlotBars("Build ms", m_buildMsHistory.data(),
                             static_cast<int>(m_buildMsHistory.size()), 0.6, 0.0, spec);
        }
        ImPlot::EndPlot();
    }
}

} // namespace boost_ide::telemetry
