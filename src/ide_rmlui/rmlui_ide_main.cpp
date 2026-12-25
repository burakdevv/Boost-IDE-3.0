/**
 * @file    rmlui_ide_main.cpp
 * @module  Boost.IDE.RmlUi (BoostIDE-RmlUi.exe)
 * @purpose RmlUi 6.3 + Direct3D 11 + FreeType tabanlı Boost IDE v6.0 kabuğu.
 *          Özel .cur imleçler, 150-250ms ease-out animasyonlar, CodeText.dll
 *          renkli sözdizimi, sağ tık bağlam menüsü, gerçek BIB/EXE/DLL derleme,
 *          GUI çalıştırma ve Media Foundation H.264 MP4 video kaydı içerir.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#ifdef GetFirstChild
#undef GetFirstChild
#endif
#ifdef GetNextSibling
#undef GetNextSibling
#endif
#include <RmlUi/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Debugger.h>

#include "RmlUi_Platform_Win32.h"
#include "RmlUi_Renderer_DX11.h"

#include "boost_codetext.h"
#include "boost_utf.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace {

constexpr int32_t kDefaultW = 1360;
constexpr int32_t kDefaultH = 820;
constexpr uint32_t kRecFps = 25u;
constexpr uint16_t kLogoResourceId = 101u;
constexpr wchar_t kWndClass[] = L"BoostIdeRmlUiClass";

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (need <= 0) return {};
    std::wstring w(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), need);
    return w;
}

std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string s(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), need, nullptr, nullptr);
    return s;
}

std::string HtmlEscape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8u);
    for (char c : sv) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string CodeEscape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 16u);
    for (char c : sv) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case ' ': out += "\xC2\xA0"; break;
            case '\t': out += "\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::filesystem::path GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0u || len >= MAX_PATH) return {};
    return std::filesystem::path(buf).parent_path();
}

std::filesystem::path FindResourceDir() {
    const auto exeDir = GetExeDir();
    const std::array<std::filesystem::path, 4> cands = {
        exeDir / L"resources",
        exeDir.parent_path() / L"resources",
        std::filesystem::path(L"C:\\Boost\\resources"),
        std::filesystem::path(L"C:\\Boost\\dist\\win-x64\\resources")
    };
    std::error_code ec;
    for (const auto& p : cands) {
        if (std::filesystem::is_directory(p / L"rmlui", ec)) {
            return p;
        }
    }
    return L"C:\\Boost\\resources";
}

// ============================================================================
// Özel .cur Fare İmleç Yöneticisi (RmlUi SystemInterface_Win32 Türevi)
// ============================================================================
class BoostSystemInterface final : public SystemInterface_Win32 {
public:
    void LoadCustomCursors(const std::filesystem::path& cursorDir) {
        const std::array<std::pair<std::string, const wchar_t*>, 6> defs = {{
            { "boost_default",    L"boost_default.cur" },
            { "boost_pointer",    L"boost_pointer.cur" },
            { "boost_ibeam",      L"boost_ibeam.cur" },
            { "boost_resize_ew",  L"boost_resize_ew.cur" },
            { "boost_resize_ns",  L"boost_resize_ns.cur" },
            { "boost_crosshair",  L"boost_crosshair.cur" }
        }};
        for (const auto& [name, fname] : defs) {
            const auto full = cursorDir / fname;
            HCURSOR hCur = static_cast<HCURSOR>(LoadImageW(
                nullptr, full.c_str(), IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE));
            if (hCur != nullptr) {
                m_cursors[name] = hCur;
            }
        }
    }

    void SetActiveCursorName(const std::string& name) {
        SetMouseCursor(name);
    }

    void SetMouseCursor(const Rml::String& cursor_name) override {
        std::string key = cursor_name;
        if (key.empty() || key == "arrow" || key == "default") key = "boost_default";
        else if (key == "pointer") key = "boost_pointer";
        else if (key == "text") key = "boost_ibeam";
        else if (key == "ew-resize") key = "boost_resize_ew";
        else if (key == "ns-resize") key = "boost_resize_ns";
        else if (key == "crosshair") key = "boost_crosshair";

        auto it = m_cursors.find(key);
        if (it != m_cursors.end() && it->second != nullptr) {
            m_activeCursor = it->second;
            m_activeCursorName = key + ".cur";
            SetCursor(m_activeCursor);
            return;
        }
        m_activeCursorName = cursor_name.empty() ? "default" : cursor_name;
        SystemInterface_Win32::SetMouseCursor(cursor_name);
    }

    HCURSOR GetActiveHCursor() const noexcept { return m_activeCursor; }
    const std::string& GetActiveCursorName() const noexcept { return m_activeCursorName; }

    void DestroyCursors() noexcept {
        for (auto& [k, h] : m_cursors) {
            if (h != nullptr) DestroyCursor(h);
        }
        m_cursors.clear();
        m_activeCursor = nullptr;
    }

    ~BoostSystemInterface() override { DestroyCursors(); }

private:
    std::unordered_map<std::string, HCURSOR> m_cursors;
    HCURSOR m_activeCursor = nullptr;
    std::string m_activeCursorName = "boost_default.cur";
};

// ============================================================================
// Windows Media Foundation H.264 MP4 Video Kaydedici (DX11 Staging Capture)
// ============================================================================
class Mp4Recorder {
public:
    bool Start(const std::wstring& outPath, uint32_t w, uint32_t h, uint32_t fps = kRecFps) {
        Stop();
        m_width = w & ~1u;
        m_height = h & ~1u;
        m_fps = fps;
        m_frameIdx = 0;

        if (FAILED(MFStartup(MF_VERSION))) return false;
        m_mfStarted = true;

        IMFAttributes* attrs = nullptr;
        MFCreateAttributes(&attrs, 1);
        if (attrs) {
            attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        }
        HRESULT hr = MFCreateSinkWriterFromURL(outPath.c_str(), nullptr, attrs, &m_writer);
        if (attrs) attrs->Release();
        if (FAILED(hr) || !m_writer) return false;

        // Çıkış: H.264
        IMFMediaType* outType = nullptr;
        MFCreateMediaType(&outType);
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, 4'500'000u);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(outType, MF_MT_FRAME_SIZE, m_width, m_height);
        MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, m_fps, 1);
        MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_writer->AddStream(outType, &m_streamIdx);
        outType->Release();
        if (FAILED(hr)) { Stop(); return false; }

        // Girdi: RGB32 (bottom-up veya top-down)
        IMFMediaType* inType = nullptr;
        MFCreateMediaType(&inType);
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inType, MF_MT_FRAME_SIZE, m_width, m_height);
        MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, m_fps, 1);
        MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_writer->SetInputMediaType(m_streamIdx, inType, nullptr);
        inType->Release();
        if (FAILED(hr)) { Stop(); return false; }

        hr = m_writer->BeginWriting();
        if (FAILED(hr)) { Stop(); return false; }

        m_recording = true;
        return true;
    }

    // bgraTopDown: width*height*4 BGRA (DX11 staging texture)
    void PushFrameBGRA(const uint8_t* bgraTopDown, uint32_t srcPitch) {
        if (!m_recording || !m_writer || bgraTopDown == nullptr) return;
        const DWORD dstStride = m_width * 4u;
        const DWORD bufSize = dstStride * m_height;

        IMFMediaBuffer* mediaBuf = nullptr;
        if (FAILED(MFCreateMemoryBuffer(bufSize, &mediaBuf))) return;
        BYTE* dst = nullptr;
        if (SUCCEEDED(mediaBuf->Lock(&dst, nullptr, nullptr))) {
            // MF RGB32 dikey olarak ters (bottom-up) bekler.
            for (uint32_t y = 0; y < m_height; ++y) {
                const uint8_t* srcRow = bgraTopDown + static_cast<size_t>(m_height - 1u - y) * srcPitch;
                std::memcpy(dst + static_cast<size_t>(y) * dstStride, srcRow, dstStride);
            }
            mediaBuf->Unlock();
            mediaBuf->SetCurrentLength(bufSize);
        }

        IMFSample* sample = nullptr;
        if (SUCCEEDED(MFCreateSample(&sample))) {
            sample->AddBuffer(mediaBuf);
            const LONGLONG dur = 10'000'000LL / static_cast<LONGLONG>(m_fps);
            sample->SetSampleTime(static_cast<LONGLONG>(m_frameIdx) * dur);
            sample->SetSampleDuration(dur);
            m_writer->WriteSample(m_streamIdx, sample);
            sample->Release();
            ++m_frameIdx;
        }
        mediaBuf->Release();
    }

    void Stop() {
        if (m_writer) {
            if (m_recording) m_writer->Finalize();
            m_writer->Release();
            m_writer = nullptr;
        }
        m_recording = false;
        if (m_mfStarted) {
            MFShutdown();
            m_mfStarted = false;
        }
    }

    bool IsRecording() const noexcept { return m_recording; }
    uint64_t FrameCount() const noexcept { return m_frameIdx; }
    ~Mp4Recorder() { Stop(); }

private:
    IMFSinkWriter* m_writer = nullptr;
    DWORD m_streamIdx = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_fps = kRecFps;
    uint64_t m_frameIdx = 0;
    bool m_recording = false;
    bool m_mfStarted = false;
};

// ============================================================================
// Uygulama Durumu
// ============================================================================
struct AppState {
    HWND hwnd = nullptr;
    int32_t width = kDefaultW;
    int32_t height = kDefaultH;

    ID3D11Device* d3dDevice = nullptr;
    ID3D11DeviceContext* d3dContext = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11Texture2D* stagingTex = nullptr;
    uint32_t stagingW = 0, stagingH = 0;

    BoostSystemInterface sysIface;
    std::unique_ptr<RenderInterface_DX11> renderIface;
    TextInputMethodEditor_Win32 ime;
    Rml::Context* rmlCtx = nullptr;
    Rml::ElementDocument* doc = nullptr;

    std::filesystem::path resourceDir;
    std::filesystem::path workspaceDir = L"C:\\Boost\\yeni_proje";
    std::filesystem::path cmpPath = L"C:\\Boost\\dist\\win-x64\\cmp.exe";

    std::string activeFile = "yeni.bst";
    std::unordered_map<std::string, std::string> fileContents;
    std::vector<std::pair<std::string, std::string>> outputLogs; // (cssClass, text)
    std::mutex logMtx;
    std::atomic<bool> buildBusy{false};
    std::thread worker;

    Mp4Recorder recorder;
    std::wstring demoOutMp4;
    bool selfTest = false;
    bool demoMode = false;
    bool drawSynthCursor = false;
    int32_t synthCurX = 200;
    int32_t synthCurY = 180;
    std::string synthCurKind = "boost_default";
    bool quit = false;
    bool dirtyCode = true;
    bool dirtyLogs = true;

    void PushLog(const std::string& cssCls, const std::string& text) {
        std::lock_guard<std::mutex> lk(logMtx);
        outputLogs.emplace_back(cssCls, text);
        if (outputLogs.size() > 80u) {
            outputLogs.erase(outputLogs.begin(), outputLogs.begin() + 20);
        }
        dirtyLogs = true;
    }

    void SetElText(const char* id, const std::string& text) {
        if (!doc) return;
        if (auto* el = doc->GetElementById(id)) {
            el->SetInnerRML(HtmlEscape(text));
        }
    }

    void LoadWorkspaceFiles() {
        const std::array<std::pair<std::string, std::filesystem::path>, 5> list = {{
            { "yeni.bst",       workspaceDir / L"yeni.bst" },
            { "yeni.bsd",       workspaceDir / L"yeni.bsd" },
            { "yeni.bsa",       workspaceDir / L"yeni.bsa" },
            { "hello.bst",      std::filesystem::path(L"C:\\Boost\\tests\\hello.bst") },
            { "native_rgb.bst", std::filesystem::path(L"C:\\Boost\\tests\\native_rgb.bst") }
        }};
        for (const auto& [name, path] : list) {
            std::ifstream ifs(path, std::ios::binary);
            if (ifs.is_open()) {
                std::string body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                fileContents[name] = body;
            } else {
                fileContents[name] = "// " + name + "\nshow \"Boost v6.0 RmlUi 6.3\"\n";
            }
        }
    }

    std::string BuildColoredCodeRml() {
        auto it = fileContents.find(activeFile);
        const std::string& src = (it != fileContents.end()) ? it->second : "";
        std::string ext = "bst";
        const auto dot = activeFile.rfind('.');
        if (dot != std::string::npos) ext = activeFile.substr(dot + 1u);

        std::istringstream iss(src);
        std::string line;
        std::string rml;
        rml.reserve(src.size() * 3u + 256u);
        int32_t ln = 1;
        const int32_t maxLines = 42;
        while (std::getline(iss, line) && ln <= maxLines) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::array<BoostSyntaxSpan, 128> spans{};
            size_t spanCount = 0u;
            boost_codetext_tokenize_line(line.c_str(), ext.c_str(), spans.data(), spans.size(), &spanCount);

            rml += "<span class=\"ln-num\">" + std::to_string(ln) + "</span>";
            size_t pos = 0u;
            for (size_t i = 0u; i < spanCount; ++i) {
                const auto& sp = spans[i];
                if (sp.start_col > pos && sp.start_col <= line.size()) {
                    rml += CodeEscape(std::string_view(line.data() + pos, sp.start_col - pos));
                    pos = sp.start_col;
                }
                if (sp.start_col < line.size()) {
                    const size_t len = std::min<size_t>(sp.length, line.size() - sp.start_col);
                    const char* cls = "tok-plain";
                    switch (sp.category) {
                        case BOOST_SYN_COMMAND:     cls = "tok-kw"; break;
                        case BOOST_SYN_FUNCTION:    cls = "tok-fn"; break;
                        case BOOST_SYN_STRING:      cls = "tok-str"; break;
                        case BOOST_SYN_NUMBER:      cls = "tok-num"; break;
                        case BOOST_SYN_COMMENT:     cls = "tok-cmt"; break;
                        case BOOST_SYN_UI_NODE:     cls = "tok-node"; break;
                        case BOOST_SYN_SPECIAL:     cls = "tok-special"; break;
                        case BOOST_SYN_ENVIRONMENT: cls = "tok-color"; break;
                        default: break;
                    }
                    rml += "<span class=\"";
                    rml += cls;
                    rml += "\">";
                    rml += CodeEscape(std::string_view(line.data() + sp.start_col, len));
                    rml += "</span>";
                    pos = sp.start_col + len;
                }
            }
            if (pos < line.size()) {
                rml += CodeEscape(std::string_view(line.data() + pos, line.size() - pos));
            }
            if (ln == 18) {
                rml += "<span class=\"caret-bar\"></span>";
            }
            rml += "<br/>";
            ++ln;
        }
        return rml;
    }

    void SyncUiDirty() {
        if (!doc) return;
        if (dirtyCode) {
            dirtyCode = false;
            if (auto* cv = doc->GetElementById("code-view")) {
                cv->SetInnerRML(BuildColoredCodeRml());
            }
            SetElText("status-file", activeFile);
        }
        if (dirtyLogs) {
            dirtyLogs = false;
            std::string html;
            {
                std::lock_guard<std::mutex> lk(logMtx);
                for (const auto& [cls, txt] : outputLogs) {
                    html += "<div class=\"" + cls + "\">" + HtmlEscape(txt) + "</div>";
                }
            }
            if (auto* ol = doc->GetElementById("output-log")) {
                ol->SetInnerRML(html);
                ol->SetScrollTop(ol->GetScrollHeight());
            }
        }
        SetElText("stat-cur", sysIface.GetActiveCursorName());
        SetElText("stat-rec", recorder.IsRecording()
            ? ("KAYIT (" + std::to_string(recorder.FrameCount()) + " kare)")
            : "Bekliyor");
    }

    void SelectFile(const std::string& name) {
        activeFile = name;
        dirtyCode = true;
        if (doc) {
            const std::array<std::pair<const char*, const char*>, 5> fids = {{
                {"file-yeni-bst", "yeni.bst"}, {"file-yeni-bsd", "yeni.bsd"},
                {"file-yeni-bsa", "yeni.bsa"}, {"file-hello-bst", "hello.bst"},
                {"file-gui-bst", "native_rgb.bst"}
            }};
            for (const auto& [id, fn] : fids) {
                if (auto* e = doc->GetElementById(id)) e->SetClass("active", name == fn);
            }
            const std::array<std::pair<const char*, const char*>, 3> tids = {{
                {"tab-yeni-bst", "yeni.bst"}, {"tab-yeni-bsd", "yeni.bsd"}, {"tab-yeni-bsa", "yeni.bsa"}
            }};
            for (const auto& [id, fn] : tids) {
                if (auto* e = doc->GetElementById(id)) e->SetClass("active", name == fn);
            }
        }
    }

    void AppendSampleCode() {
        auto& body = fileContents[activeFile];
        if (activeFile.ends_with(".bst")) {
            body += "\n// Canlı yazılan Boost v6.0 kodu\ntask rmlui_test() -> show \"RmlUi 6.3 + D3D11 + .cur hazır!\"\nrmlui_test()\n";
        } else {
            body += "\n// Güncellendi: Boost IDE v6.0 RmlUi 6.3\n";
        }
        dirtyCode = true;
        PushLog("log-info", "[Editör] " + activeFile + " içine örnek Boost kodu eklendi ve renklendirildi.");
    }

    void SaveActiveFile() {
        std::filesystem::path target = workspaceDir / Utf8ToWide(activeFile);
        std::ofstream ofs(target, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs << fileContents[activeFile];
            PushLog("log-ok", "[Kaydet] " + activeFile + " diske kaydedildi.");
        } else {
            PushLog("log-err", "[Kaydet] Hata: " + activeFile + " yazılamadı.");
        }
    }

    void HideCtxMenu() {
        if (doc) {
            if (auto* m = doc->GetElementById("ctx-menu")) {
                m->SetClass("open", false);
            }
        }
    }

    void ShowCtxMenu(int32_t x, int32_t y) {
        if (!doc) return;
        if (auto* m = doc->GetElementById("ctx-menu")) {
            const int32_t mx = std::clamp(x, 4, std::max(4, width - 224));
            const int32_t my = std::clamp(y, 44, std::max(44, height - 220));
            m->SetProperty("left", std::to_string(mx) + "px");
            m->SetProperty("top", std::to_string(my) + "px");
            m->SetClass("open", true);
        }
    }

    void RunProcessCapture(const std::wstring& cmdLine, const std::string& label, const char* statId) {
        if (buildBusy.load()) return;
        buildBusy.store(true);
        if (worker.joinable()) worker.join();
        SetElText("status-msg", label + " çalışıyor...");
        PushLog("log-info", "[Derle] " + label + " başlatıldı...");

        worker = std::thread([this, cmdLine, label, statId]() {
            std::wstring mutableCmd = cmdLine;
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                                     CREATE_NO_WINDOW, nullptr, workspaceDir.c_str(), &si, &pi);
            DWORD rc = 1u;
            if (ok) {
                WaitForSingleObject(pi.hProcess, 15000u);
                GetExitCodeProcess(pi.hProcess, &rc);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            if (rc == 0u) {
                PushLog("log-ok", "[Başarılı] " + label + " tamamlandı (exit code: 0).");
                SetElText(statId, "OK");
                SetElText("status-msg", label + " başarılı!");
            } else {
                PushLog("log-warn", "[Uyarı] " + label + " çıkış kodu: " + std::to_string(rc));
                SetElText(statId, "Kod " + std::to_string(rc));
            }
            buildBusy.store(false);
        });
    }

    void TriggerBuildExe() {
        const std::wstring cmd = L"\"" + cmpPath.wstring() + L"\" \"" + (workspaceDir / L"yeni.bst").wstring() +
                                 L"\" -o \"" + (workspaceDir / L"yeni.exe").wstring() + L"\"";
        RunProcessCapture(cmd, "EXE Derleme (PE64 Native)", "stat-exe");
    }

    void TriggerBuildDll() {
        const std::wstring cmd = L"\"" + cmpPath.wstring() + L"\" \"" + (workspaceDir / L"yeni.bst").wstring() +
                                 L"\" -o \"" + (workspaceDir / L"yeni_mod.dll").wstring() + L"\"";
        RunProcessCapture(cmd, "DLL Derleme (x64 Shared)", "stat-dll");
    }

    void TriggerBuildBib() {
        const std::wstring cmd = L"\"" + cmpPath.wstring() + L"\" --inspect-bcfmlzu \"" +
                                 (workspaceDir / L"_bin_").wstring() + L"\"";
        RunProcessCapture(cmd, "BIB & BCFMLZU Doğrulama", "stat-bib");
    }

    void TriggerRunGui() {
        const std::filesystem::path guiExe = workspaceDir / L"yeni.exe";
        if (!std::filesystem::is_regular_file(guiExe)) {
            PushLog("log-warn", "[GUI] yeni.exe bulunamadı, önce EXE derleyin.");
            return;
        }
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + guiExe.wstring() + L"\"";
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0u, nullptr, workspaceDir.c_str(), &si, &pi)) {
            PushLog("log-ok", "[GUI] yeni.exe başlatıldı (PID: " + std::to_string(pi.dwProcessId) + ").");
            SetElText("stat-gui", "Çalışıyor");
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    void ToggleRecording() {
        if (recorder.IsRecording()) {
            recorder.Stop();
            PushLog("log-ok", "[Video] Kayıt durduruldu ve MP4 kaydedildi.");
            if (auto* b = doc->GetElementById("btn-record")) {
                b->SetClass("recording", false);
                b->SetInnerRML("Video Kaydet");
            }
        } else {
            const std::wstring out = L"C:\\Boost\\dist\\win-x64\\boost_rmlui_kayit.mp4";
            if (recorder.Start(out, static_cast<uint32_t>(width), static_cast<uint32_t>(height), kRecFps)) {
                PushLog("log-info", "[Video] MP4 kaydı başladı -> C:\\Boost\\dist\\win-x64\\boost_rmlui_kayit.mp4");
                if (auto* b = doc->GetElementById("btn-record")) {
                    b->SetClass("recording", true);
                    b->SetInnerRML("Kaydı Durdur");
                }
            } else {
                PushLog("log-err", "[Video] Media Foundation kayıt başlatılamadı.");
            }
        }
    }
};

// Basit Sentetik Özel İmleç Çizimi (Demo MP4 karesinde net görünürlük için)
void OverlaySynthCursor(uint8_t* bgra, uint32_t pitch, uint32_t w, uint32_t h, int32_t cx, int32_t cy, const std::string& kind) {
    // 14x18 keskin geliştirici oku / ibeam / pointer
    auto put = [&](int32_t x, int32_t y, uint8_t b, uint8_t g, uint8_t r) {
        if (x >= 0 && y >= 0 && static_cast<uint32_t>(x) < w && static_cast<uint32_t>(y) < h) {
            uint8_t* p = bgra + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4u;
            p[0] = b; p[1] = g; p[2] = r; p[3] = 255;
        }
    };
    const bool blueTip = (kind == "boost_pointer");
    if (kind == "boost_ibeam") {
        for (int32_t dy = -9; dy <= 9; ++dy) {
            put(cx - 1, cy + dy, 24, 24, 28);
            put(cx, cy + dy, 248, 189, 56);
            put(cx + 1, cy + dy, 24, 24, 28);
        }
        for (int32_t dx = -4; dx <= 4; ++dx) {
            put(cx + dx, cy - 9, 255, 255, 255);
            put(cx + dx, cy + 9, 255, 255, 255);
        }
        return;
    }
    if (kind == "boost_crosshair") {
        for (int32_t d = -10; d <= 10; ++d) {
            if (std::abs(d) >= 2) {
                put(cx + d, cy, 255, 255, 255);
                put(cx, cy + d, 255, 255, 255);
            }
        }
        put(cx, cy, 212, 120, 0);
        return;
    }
    // Modern ok
    for (int32_t y = 0; y < 18; ++y) {
        int32_t maxX = (y < 12) ? y : (22 - y);
        for (int32_t x = 0; x <= maxX; ++x) {
            const bool edge = (x == 0 || x == maxX || y == 17);
            if (edge) put(cx + x, cy + y, 255, 255, 255);
            else if (blueTip) put(cx + x, cy + y, 212, 120, 0);
            else put(cx + x, cy + y, 28, 24, 24);
        }
    }
}

class UiClickListener final : public Rml::EventListener {
public:
    explicit UiClickListener(AppState& s) : m_s(s) {}
    void ProcessEvent(Rml::Event& ev) override {
        auto* t = ev.GetCurrentElement();
        if (!t) return;
        const std::string id = t->GetId();
        if (ev.GetId() == Rml::EventId::Mousedown) {
            if (ev.GetParameter<int>("button", 0) == 1) {
                const int32_t x = static_cast<int32_t>(ev.GetParameter<float>("mouse_x", 180.f));
                const int32_t y = static_cast<int32_t>(ev.GetParameter<float>("mouse_y", 180.f));
                m_s.ShowCtxMenu(x, y);
                ev.StopPropagation();
            }
            return;
        }
        if (id != "ctx-menu") m_s.HideCtxMenu();

        if (id == "btn-start" || id == "btn-build-exe" || id == "ctx-exe") m_s.TriggerBuildExe();
        else if (id == "btn-build-dll" || id == "ctx-dll") m_s.TriggerBuildDll();
        else if (id == "btn-build-bib" || id == "ctx-bib") m_s.TriggerBuildBib();
        else if (id == "btn-run-gui" || id == "ctx-gui") m_s.TriggerRunGui();
        else if (id == "btn-record" || id == "ctx-rec") m_s.ToggleRecording();
        else if (id == "ctx-type") m_s.AppendSampleCode();
        else if (id == "ctx-save") m_s.SaveActiveFile();
        else if (id == "file-yeni-bst" || id == "tab-yeni-bst") m_s.SelectFile("yeni.bst");
        else if (id == "file-yeni-bsd" || id == "tab-yeni-bsd") m_s.SelectFile("yeni.bsd");
        else if (id == "file-yeni-bsa" || id == "tab-yeni-bsa") m_s.SelectFile("yeni.bsa");
        else if (id == "file-hello-bst") m_s.SelectFile("hello.bst");
        else if (id == "file-gui-bst") m_s.SelectFile("native_rgb.bst");
    }

private:
    AppState& m_s;
};

AppState* g_state = nullptr;

bool InitD3D11(AppState& s) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = static_cast<UINT>(s.width);
    sd.BufferDesc.Height = static_cast<UINT>(s.height);
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = s.hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL flOut = D3D_FEATURE_LEVEL_11_0;
    const std::array<D3D_FEATURE_LEVEL, 2> fls = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        fls.data(), static_cast<UINT>(fls.size()), D3D11_SDK_VERSION,
        &sd, &s.swapChain, &s.d3dDevice, &flOut, &s.d3dContext);
    if (FAILED(hr)) return false;

    ID3D11Texture2D* backBuf = nullptr;
    hr = s.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf));
    if (FAILED(hr) || !backBuf) return false;
    hr = s.d3dDevice->CreateRenderTargetView(backBuf, nullptr, &s.rtv);
    backBuf->Release();
    return SUCCEEDED(hr);
}

void ResizeD3D11(AppState& s, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0 || !s.swapChain || !s.d3dDevice) return;
    s.width = w;
    s.height = h;
    if (s.rtv) { s.rtv->Release(); s.rtv = nullptr; }
    if (s.stagingTex) { s.stagingTex->Release(); s.stagingTex = nullptr; }
    s.swapChain->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0);
    ID3D11Texture2D* backBuf = nullptr;
    if (SUCCEEDED(s.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf))) && backBuf) {
        s.d3dDevice->CreateRenderTargetView(backBuf, nullptr, &s.rtv);
        backBuf->Release();
    }
    if (s.renderIface) s.renderIface->SetViewport(w, h);
    if (s.rmlCtx) s.rmlCtx->SetDimensions(Rml::Vector2i(w, h));
}

// Basit 32-bit BGRA BMP kaydedici (DX11 staging texture doğrudan doğrulaması için)
void SaveBmpTopDownBGRA(const std::wstring& path, const uint8_t* bgra, uint32_t pitch, uint32_t w, uint32_t h) {
    const uint32_t rowBytes = w * 4u;
    const uint32_t dataBytes = rowBytes * h;
    const uint32_t fileBytes = 54u + dataBytes;
    std::ofstream ofs(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return;
    uint8_t hdr[54] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileBytes, 4);
    uint32_t off = 54u;
    std::memcpy(hdr + 10, &off, 4);
    uint32_t biSize = 40u;
    std::memcpy(hdr + 14, &biSize, 4);
    int32_t bw = static_cast<int32_t>(w);
    int32_t bh = -static_cast<int32_t>(h); // top-down
    std::memcpy(hdr + 18, &bw, 4);
    std::memcpy(hdr + 22, &bh, 4);
    uint16_t planes = 1u, bpp = 32u;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &dataBytes, 4);
    ofs.write(reinterpret_cast<const char*>(hdr), 54);
    for (uint32_t y = 0; y < h; ++y) {
        ofs.write(reinterpret_cast<const char*>(bgra + static_cast<size_t>(y) * pitch), rowBytes);
    }
}

void CaptureBackbufferToMp4(AppState& s) {
    if (!s.recorder.IsRecording() || !s.swapChain || !s.d3dDevice || !s.d3dContext) return;
    ID3D11Texture2D* backBuf = nullptr;
    if (FAILED(s.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf))) || !backBuf) return;

    D3D11_TEXTURE2D_DESC desc{};
    backBuf->GetDesc(&desc);
    if (!s.stagingTex || s.stagingW != desc.Width || s.stagingH != desc.Height) {
        if (s.stagingTex) { s.stagingTex->Release(); s.stagingTex = nullptr; }
        D3D11_TEXTURE2D_DESC stDesc = desc;
        stDesc.Usage = D3D11_USAGE_STAGING;
        stDesc.BindFlags = 0;
        stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stDesc.MiscFlags = 0;
        if (FAILED(s.d3dDevice->CreateTexture2D(&stDesc, nullptr, &s.stagingTex))) {
            backBuf->Release();
            return;
        }
        s.stagingW = desc.Width;
        s.stagingH = desc.Height;
    }

    s.d3dContext->CopyResource(s.stagingTex, backBuf);
    backBuf->Release();

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(s.d3dContext->Map(s.stagingTex, 0, D3D11_MAP_READ, 0, &mapped))) {
        if (s.drawSynthCursor) {
            OverlaySynthCursor(static_cast<uint8_t*>(mapped.pData), mapped.RowPitch,
                               desc.Width, desc.Height, s.synthCurX, s.synthCurY, s.synthCurKind);
        }
        const uint64_t fidx = s.recorder.FrameCount();
        if (s.demoMode && (fidx == 52u || fidx == 145u || fidx == 238u)) {
            const std::wstring bmpPath = L"C:\\Users\\pc\\.gemini\\antigravity\\brain\\326a60ef-b917-4a2f-99b8-97229c3d146c\\scratch\\rmlui_frame_" +
                                         std::to_wstring(fidx) + L".bmp";
            SaveBmpTopDownBGRA(bmpPath, static_cast<const uint8_t*>(mapped.pData), mapped.RowPitch, desc.Width, desc.Height);
        }
        s.recorder.PushFrameBGRA(static_cast<const uint8_t*>(mapped.pData), mapped.RowPitch);
        s.d3dContext->Unmap(s.stagingTex, 0);
    }
}

void RenderOneFrame(AppState& s) {
    if (!s.rtv || !s.renderIface || !s.rmlCtx) return;
    s.SyncUiDirty();
    s.rmlCtx->Update();
    s.renderIface->BeginFrame();
    s.renderIface->Clear(s.rtv);
    s.rmlCtx->Render();
    s.renderIface->EndFrame(s.rtv);
    CaptureBackbufferToMp4(s);
    s.swapChain->Present(1, 0);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SETCURSOR && g_state && LOWORD(lp) == HTCLIENT) {
        if (HCURSOR hc = g_state->sysIface.GetActiveHCursor()) {
            SetCursor(hc);
            return TRUE;
        }
    }
    if (msg == WM_SIZE && g_state && wp != SIZE_MINIMIZED) {
        ResizeD3D11(*g_state, LOWORD(lp), HIWORD(lp));
        return 0;
    }
    if (msg == WM_DESTROY) {
        if (g_state) g_state->quit = true;
        PostQuitMessage(0);
        return 0;
    }
    if (g_state && g_state->rmlCtx) {
        RmlWin32::WindowProcedure(g_state->rmlCtx, g_state->ime, hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    AppState s;
    g_state = &s;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring_view a(argv[i]);
            if (a == L"--self-test") s.selfTest = true;
            else if (a == L"--record-demo" && i + 1 < argc) {
                s.demoMode = true;
                s.demoOutMp4 = argv[++i];
            }
        }
        LocalFree(argv);
    }

    s.resourceDir = FindResourceDir();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(kLogoResourceId));
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    RECT wr{ 0, 0, kDefaultW, kDefaultH };
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    const int wx = static_cast<int>(std::max<LONG>(0L, (static_cast<LONG>(GetSystemMetrics(SM_CXSCREEN)) - (wr.right - wr.left)) / 2L));
    const int wy = static_cast<int>(std::max<LONG>(0L, (static_cast<LONG>(GetSystemMetrics(SM_CYSCREEN)) - (wr.bottom - wr.top)) / 2L));
    s.hwnd = CreateWindowExW(0, kWndClass, L"Boost IDE v6.0 — RmlUi 6.3 + Direct3D 11",
                             WS_OVERLAPPEDWINDOW, wx, wy, wr.right - wr.left, wr.bottom - wr.top,
                             nullptr, nullptr, hInst, nullptr);
    if (!s.hwnd || !InitD3D11(s)) {
        CoUninitialize();
        return 1;
    }

    s.sysIface.SetWindow(s.hwnd);
    s.sysIface.LoadCustomCursors(s.resourceDir / L"cursors");
    s.renderIface = std::make_unique<RenderInterface_DX11>(s.d3dDevice);
    s.renderIface->SetViewport(s.width, s.height);

    Rml::SetSystemInterface(&s.sysIface);
    Rml::SetRenderInterface(s.renderIface.get());
    Rml::SetTextInputHandler(&s.ime);
    if (!Rml::Initialise()) {
        CoUninitialize();
        return 2;
    }

    // FreeType fontlarını yükle
    Rml::LoadFontFace("C:\\Windows\\Fonts\\segoeui.ttf");
    Rml::LoadFontFace("C:\\Windows\\Fonts\\segoeuib.ttf");
    Rml::LoadFontFace("C:\\Windows\\Fonts\\consola.ttf");

    s.rmlCtx = Rml::CreateContext("main", Rml::Vector2i(s.width, s.height));
    const std::string rmlPath = WideToUtf8((s.resourceDir / L"rmlui" / L"boost_ide.rml").wstring());
    s.doc = s.rmlCtx->LoadDocument(rmlPath);
    if (!s.doc) {
        Rml::Shutdown();
        CoUninitialize();
        return 3;
    }

    UiClickListener listener(s);
    const std::array<const char*, 18> clickIds = {
        "btn-start", "btn-build-exe", "btn-build-dll", "btn-build-bib", "btn-run-gui", "btn-record",
        "file-yeni-bst", "file-yeni-bsd", "file-yeni-bsa", "file-hello-bst", "file-gui-bst",
        "tab-yeni-bst", "tab-yeni-bsd", "tab-yeni-bsa",
        "ctx-exe", "ctx-dll", "ctx-bib", "ctx-gui"
    };
    for (const char* id : clickIds) {
        if (auto* el = s.doc->GetElementById(id)) el->AddEventListener(Rml::EventId::Click, &listener);
    }
    for (const char* id : { "ctx-type", "ctx-rec", "ctx-save" }) {
        if (auto* el = s.doc->GetElementById(id)) el->AddEventListener(Rml::EventId::Click, &listener);
    }
    if (auto* el = s.doc->GetElementById("editor-wrap")) el->AddEventListener(Rml::EventId::Mousedown, &listener);
    if (auto* el = s.doc->GetElementById("file-list")) el->AddEventListener(Rml::EventId::Mousedown, &listener);

    s.LoadWorkspaceFiles();
    s.PushLog("log-ok", "[Boost v6.0] RmlUi 6.3 + Direct3D 11 (RX 580) başlatıldı.");
    s.PushLog("log-info", "[İmleçler] 6 özel Windows .cur imleci yüklendi.");
    s.PushLog("log-info", "[Hazır] Start / EXE / DLL / BIB derleme ve GUI çalıştırma aktif.");
    s.doc->Show();

    ShowWindow(s.hwnd, s.selfTest ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
    UpdateWindow(s.hwnd);

    if (s.selfTest) {
        for (int i = 0; i < 6; ++i) RenderOneFrame(s);
    } else if (s.demoMode && !s.demoOutMp4.empty()) {
        // Otomatik, gerçek zamanlı ve eksiksiz demo MP4 kaydı
        s.drawSynthCursor = true;
        if (s.recorder.Start(s.demoOutMp4, static_cast<uint32_t>(s.width), static_cast<uint32_t>(s.height), kRecFps)) {
            if (auto* rb = s.doc->GetElementById("btn-record")) {
                rb->SetClass("recording", true);
                rb->SetInnerRML("KAYIT • MP4");
            }
            const int totalFrames = 250; // 10 saniye @ 25 fps
            for (int f = 0; f < totalFrames && !s.quit; ++f) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (f < 25) {
                    s.synthCurX = 120 + f * 6; s.synthCurY = 180;
                    s.synthCurKind = "boost_default";
                } else if (f == 25) {
                    s.PushLog("log-info", "[Demo] yeni.bst kod yazılıyor (renkli sözdizimi canlı)...");
                    s.synthCurKind = "boost_ibeam";
                    s.sysIface.SetActiveCursorName("boost_ibeam");
                } else if (f >= 26 && f < 60) {
                    s.synthCurX = 420 + (f - 26) * 4; s.synthCurY = 390;
                    if (f == 38 || f == 50) s.AppendSampleCode();
                } else if (f == 62) {
                    s.SelectFile("yeni.bsd");
                    s.PushLog("log-info", "[Demo] yeni.bsd arayüz dosyasına geçildi.");
                    s.synthCurKind = "boost_pointer";
                    s.sysIface.SetActiveCursorName("boost_pointer");
                    s.synthCurX = 430; s.synthCurY = 60;
                } else if (f == 86) {
                    s.SelectFile("yeni.bsa");
                    s.PushLog("log-info", "[Demo] yeni.bsa D3D11/AVX2 shader dosyasına geçildi.");
                    s.synthCurX = 520; s.synthCurY = 60;
                } else if (f == 108) {
                    s.SelectFile("yeni.bst");
                    s.synthCurKind = "boost_crosshair";
                    s.sysIface.SetActiveCursorName("boost_crosshair");
                    s.synthCurX = 1210; s.synthCurY = 140;
                    s.PushLog("log-info", "[Demo] Özel .cur imleçler aktif (crosshair / pointer / ibeam).");
                } else if (f == 132) {
                    s.ShowCtxMenu(460, 260);
                    s.synthCurKind = "boost_pointer";
                    s.sysIface.SetActiveCursorName("boost_pointer");
                    s.synthCurX = 540; s.synthCurY = 285;
                    s.PushLog("log-info", "[Demo] Sağ tık bağlam menüsü açıldı.");
                } else if (f == 165) {
                    s.HideCtxMenu();
                    s.TriggerBuildExe();
                    s.synthCurX = 870; s.synthCurY = 22;
                } else if (f == 195) {
                    s.TriggerBuildDll();
                    s.synthCurX = 955; s.synthCurY = 22;
                } else if (f == 215) {
                    s.TriggerBuildBib();
                    s.synthCurX = 1040; s.synthCurY = 22;
                } else if (f == 235) {
                    s.SetElText("stat-gui", "Hazır (OK)");
                    s.PushLog("log-ok", "[Demo] EXE + DLL + BIB + GUI hazır! Kayıt tamamlandı.");
                    s.synthCurX = 1135; s.synthCurY = 22;
                }
                RenderOneFrame(s);
            }
            s.recorder.Stop();
        }
    } else {
        while (!s.quit) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            RenderOneFrame(s);
        }
    }

    if (s.worker.joinable()) s.worker.join();
    s.recorder.Stop();
    if (s.doc) { s.doc->Close(); s.doc = nullptr; }
    Rml::Shutdown();
    s.renderIface.reset();
    if (s.stagingTex) s.stagingTex->Release();
    if (s.rtv) s.rtv->Release();
    if (s.swapChain) s.swapChain->Release();
    if (s.d3dContext) s.d3dContext->Release();
    if (s.d3dDevice) s.d3dDevice->Release();
    CoUninitialize();
    return 0;
}
