/**
 * @file    std_input.cpp
 * @module  Boost.StdLib.Input
 * @purpose Win32 GetCursorPos, ScreenToClient, GetAsyncKeyState, SetCursorPos,
 *          ShowCursor ve OpenClipboard/GetClipboardData/SetClipboardData tabanlı
 *          gerçek Mouse, Klavye ve Pano (Clipboard) motorunu (100 C-ABI fonksiyonu)
 *          sıfır sızıntı, mutex güvenliği ve try/catch(...) kalkanıyla uygular.
 *          Bağımlılıklar: boost_stdlib.h, boost_utf.h, <windows.h>.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "boost_stdlib.h"
#include "boost_utf.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

/// @brief Girdi alt sisteminin kare (frame) tabanlı durum anlık görüntüsü.
/// Sahiplik: Süreç ömrü boyunca tekil (singleton) tutulur; tüm erişimler mtx ile korunur.
struct InputState {
  std::mutex mtx;
  std::array<uint8_t, 256> curr_keys{};
  std::array<uint8_t, 256> prev_keys{};
  int32_t mouse_client_x = 0;
  int32_t mouse_client_y = 0;
  int32_t mouse_screen_x = 0;
  int32_t mouse_screen_y = 0;
  int32_t prev_screen_x = 0;
  int32_t prev_screen_y = 0;
  int32_t mouse_dx = 0;
  int32_t mouse_dy = 0;
  int32_t mouse_wheel_delta = 0;
  int32_t last_vk = 0;
  bool initialized = false;
  bool cursor_visible = true;
};

InputState& get_input_state() noexcept {
  static InputState state;
  return state;
}

/// @brief Fare düğme indeksini (0..4) Win32 sanal tuş koduna (VK_*) dönüştürür.
int32_t mouse_button_to_vk(int32_t button) noexcept {
  switch (button) {
    case 0: return VK_LBUTTON;
    case 1: return VK_RBUTTON;
    case 2: return VK_MBUTTON;
    case 3: return VK_XBUTTON1;
    case 4: return VK_XBUTTON2;
    default: return 0;
  }
}

/// @brief C-ABI çıkış tamponuna '\0' sonlandırıcılı güvenli metin kopyalar.
size_t copy_utf8_out(const std::string& src, char* out_buf, size_t out_cap) noexcept {
  if (out_buf == nullptr || out_cap == 0U) {
    return src.size();
  }
  const size_t n = std::min(src.size(), out_cap - 1U);
  if (n > 0U) {
    std::memcpy(out_buf, src.data(), n);
  }
  out_buf[n] = '\0';
  return n;
}

/// @brief Win32 pano tutamacını RAII ile deterministik kapatan yardımcı sınıf.
class ScopedClipboard {
public:
  explicit ScopedClipboard(HWND owner = nullptr) noexcept
      : opened_(::OpenClipboard(owner) != FALSE) {}
  ~ScopedClipboard() noexcept {
    if (opened_) {
      ::CloseClipboard();
    }
  }
  ScopedClipboard(const ScopedClipboard&) = delete;
  ScopedClipboard& operator=(const ScopedClipboard&) = delete;

  bool is_open() const noexcept { return opened_; }

private:
  bool opened_ = false;
};

/// @brief GlobalLock / GlobalUnlock çiftini RAII ile garanti altına alır.
class ScopedGlobalLock {
public:
  explicit ScopedGlobalLock(HGLOBAL handle) noexcept
      : handle_(handle), ptr_(handle != nullptr ? ::GlobalLock(handle) : nullptr) {}
  ~ScopedGlobalLock() noexcept {
    if (ptr_ != nullptr && handle_ != nullptr) {
      ::GlobalUnlock(handle_);
    }
  }
  ScopedGlobalLock(const ScopedGlobalLock&) = delete;
  ScopedGlobalLock& operator=(const ScopedGlobalLock&) = delete;

  void* data() const noexcept { return ptr_; }

private:
  HGLOBAL handle_ = nullptr;
  void* ptr_ = nullptr;
};

/// @brief UTF-8 metni UTF.dll aracılığıyla UTF-16 (std::wstring) biçimine çevirir.
bool utf8_to_wide(const char* utf8, std::wstring& out_wide) {
  out_wide.clear();
  if (utf8 == nullptr || utf8[0] == '\0') {
    return true;
  }
  const size_t len = std::strlen(utf8);
  size_t needed = 0U;
  const int32_t probe = boost_utf8_to_utf16(utf8, len, nullptr, 0U, &needed);
  if (probe != BOOST_UTF_OK) {
    return false;
  }
  out_wide.resize(needed);
  size_t written = 0U;
  std::vector<uint16_t> tmp(needed + 1U, 0U);
  const int32_t rc = boost_utf8_to_utf16(utf8, len, tmp.data(), tmp.size(), &written);
  if (rc != BOOST_UTF_OK) {
    out_wide.clear();
    return false;
  }
  out_wide.assign(reinterpret_cast<const wchar_t*>(tmp.data()), written);
  return true;
}

/// @brief UTF-16 (wchar_t*) veriyi UTF.dll aracılığıyla UTF-8 std::string'e çevirir.
bool wide_to_utf8(const wchar_t* wide, size_t wlen, std::string& out_utf8) {
  out_utf8.clear();
  if (wide == nullptr || wlen == 0U) {
    return true;
  }
  size_t needed = 0U;
  const int32_t probe = boost_utf16_to_utf8(
      reinterpret_cast<const uint16_t*>(wide), wlen, nullptr, 0U, &needed);
  if (probe != BOOST_UTF_OK) {
    return false;
  }
  out_utf8.resize(needed);
  size_t written = 0U;
  std::vector<char> tmp(needed + 1U, '\0');
  const int32_t rc = boost_utf16_to_utf8(
      reinterpret_cast<const uint16_t*>(wide), wlen, tmp.data(), tmp.size(), &written);
  if (rc != BOOST_UTF_OK) {
    out_utf8.clear();
    return false;
  }
  out_utf8.assign(tmp.data(), written);
  return true;
}

/// @brief ASCII karakteri güvenli biçimde büyük harfe çevirir (yerel ayar bağımsız).
std::string to_upper_ascii(const char* text) {
  if (text == nullptr) {
    return {};
  }
  std::string out;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != 0U; ++p) {
    if (!std::isspace(*p)) {
      out.push_back(static_cast<char>(std::toupper(*p)));
    }
  }
  return out;
}

/// @brief Verilen VK kodunun o an basılı olup olmadığını donanım + önbellek üzerinden okur.
int32_t query_vk_down(int32_t vk) noexcept {
  if (vk <= 0 || vk >= 256) {
    return 0;
  }
  if (boost_perm_check_input() == 0) {
    return 0;
  }
  // GetAsyncKeyState MSB (0x8000) tuşun anlık fiziksel basılı durumunu verir.
  return (::GetAsyncKeyState(vk) & 0x8000) != 0 ? 1 : 0;
}

}  // namespace

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * Girdi Döngüsü ve Fare (Mouse) API (24)
 * ============================================================================ */

BOOST_STDLIB_API void boost_input_poll(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return;
    }
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);

    st.prev_keys = st.curr_keys;
    for (int32_t vk = 1; vk < 256; ++vk) {
      const uint8_t down = (::GetAsyncKeyState(vk) & 0x8000) != 0 ? 1U : 0U;
      st.curr_keys[static_cast<size_t>(vk)] = down;
      if (down != 0U && st.prev_keys[static_cast<size_t>(vk)] == 0U) {
        st.last_vk = vk;
      }
    }

    POINT pt{};
    if (::GetCursorPos(&pt) != FALSE) {
      if (!st.initialized) {
        st.prev_screen_x = pt.x;
        st.prev_screen_y = pt.y;
        st.initialized = true;
      } else {
        st.prev_screen_x = st.mouse_screen_x;
        st.prev_screen_y = st.mouse_screen_y;
      }
      st.mouse_screen_x = pt.x;
      st.mouse_screen_y = pt.y;
      st.mouse_dx = st.mouse_screen_x - st.prev_screen_x;
      st.mouse_dy = st.mouse_screen_y - st.prev_screen_y;

      // Aktif ön plan penceresi varsa istemci (client) koordinatlarına çevir.
      POINT client_pt = pt;
      HWND fg = ::GetForegroundWindow();
      if (fg != nullptr && ::ScreenToClient(fg, &client_pt) != FALSE) {
        st.mouse_client_x = client_pt.x;
        st.mouse_client_y = client_pt.y;
      } else {
        st.mouse_client_x = pt.x;
        st.mouse_client_y = pt.y;
      }
    }
    st.mouse_wheel_delta = 0;
  } catch (...) {
  }
}

BOOST_STDLIB_API void boost_input_reset(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    st.curr_keys.fill(0U);
    st.prev_keys.fill(0U);
    st.mouse_dx = 0;
    st.mouse_dy = 0;
    st.mouse_wheel_delta = 0;
    st.last_vk = 0;
    st.initialized = false;
  } catch (...) {
  }
}

BOOST_STDLIB_API int32_t boost_mouse_x(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    POINT pt{};
    if (::GetCursorPos(&pt) == FALSE) {
      return 0;
    }
    HWND fg = ::GetForegroundWindow();
    if (fg != nullptr) {
      ::ScreenToClient(fg, &pt);
    }
    return static_cast<int32_t>(pt.x);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_y(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    POINT pt{};
    if (::GetCursorPos(&pt) == FALSE) {
      return 0;
    }
    HWND fg = ::GetForegroundWindow();
    if (fg != nullptr) {
      ::ScreenToClient(fg, &pt);
    }
    return static_cast<int32_t>(pt.y);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_screen_x(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    POINT pt{};
    return (::GetCursorPos(&pt) != FALSE) ? static_cast<int32_t>(pt.x) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_screen_y(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    POINT pt{};
    return (::GetCursorPos(&pt) != FALSE) ? static_cast<int32_t>(pt.y) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_dx(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    return st.mouse_dx;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_dy(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    return st.mouse_dy;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_down(int32_t button) {
  try {
    return query_vk_down(mouse_button_to_vk(button));
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_left_down(void) { return boost_mouse_down(0); }
BOOST_STDLIB_API int32_t boost_mouse_right_down(void) { return boost_mouse_down(1); }
BOOST_STDLIB_API int32_t boost_mouse_middle_down(void) { return boost_mouse_down(2); }
BOOST_STDLIB_API int32_t boost_mouse_x1_down(void) { return boost_mouse_down(3); }
BOOST_STDLIB_API int32_t boost_mouse_x2_down(void) { return boost_mouse_down(4); }

BOOST_STDLIB_API int32_t boost_mouse_pressed(int32_t button) {
  try {
    return boost_key_pressed(mouse_button_to_vk(button));
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_released(int32_t button) {
  try {
    return boost_key_released(mouse_button_to_vk(button));
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_left_pressed(void) { return boost_mouse_pressed(0); }
BOOST_STDLIB_API int32_t boost_mouse_right_pressed(void) { return boost_mouse_pressed(1); }
BOOST_STDLIB_API int32_t boost_mouse_left_released(void) { return boost_mouse_released(0); }
BOOST_STDLIB_API int32_t boost_mouse_right_released(void) { return boost_mouse_released(1); }

BOOST_STDLIB_API int32_t boost_mouse_wheel(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    return st.mouse_wheel_delta;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_mouse_set_pos(int32_t x, int32_t y) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    return ::SetCursorPos(x, y) != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API void boost_mouse_show(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    // Win32 ShowCursor dahili sayacı >= 0 olana kadar artırılır.
    while (::ShowCursor(TRUE) < 0) {
    }
    st.cursor_visible = true;
  } catch (...) {
  }
}

BOOST_STDLIB_API void boost_mouse_hide(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    // Win32 ShowCursor dahili sayacı < 0 olana kadar azaltılır.
    while (::ShowCursor(FALSE) >= 0) {
    }
    st.cursor_visible = false;
  } catch (...) {
  }
}

/* ============================================================================
 * Klavye Genel ve Değiştirici Tuşlar (14)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_key_down(int32_t vk) {
  try {
    return query_vk_down(vk);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_pressed(int32_t vk) {
  try {
    if (vk <= 0 || vk >= 256 || boost_perm_check_input() == 0) {
      return 0;
    }
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    const size_t idx = static_cast<size_t>(vk);
    return (st.curr_keys[idx] != 0U && st.prev_keys[idx] == 0U) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_released(int32_t vk) {
  try {
    if (vk <= 0 || vk >= 256 || boost_perm_check_input() == 0) {
      return 0;
    }
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    const size_t idx = static_cast<size_t>(vk);
    return (st.curr_keys[idx] == 0U && st.prev_keys[idx] != 0U) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_shift(void) { return boost_key_down(VK_SHIFT); }
BOOST_STDLIB_API int32_t boost_key_ctrl(void) { return boost_key_down(VK_CONTROL); }
BOOST_STDLIB_API int32_t boost_key_alt(void) { return boost_key_down(VK_MENU); }

BOOST_STDLIB_API int32_t boost_key_caps(void) {
  try {
    // Kilitleme (toggle) tuşlarında LSB (0x0001) açık/kapalı durumunu verir.
    return (::GetKeyState(VK_CAPITAL) & 0x0001) != 0 ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_numlock(void) {
  try {
    return (::GetKeyState(VK_NUMLOCK) & 0x0001) != 0 ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_scrolllock(void) {
  try {
    return (::GetKeyState(VK_SCROLL) & 0x0001) != 0 ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_super(void) {
  return (boost_key_down(VK_LWIN) != 0 || boost_key_down(VK_RWIN) != 0) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_key_any_down(void) {
  try {
    if (boost_perm_check_input() == 0) {
      return 0;
    }
    for (int32_t vk = 8; vk < 256; ++vk) {
      if ((::GetAsyncKeyState(vk) & 0x8000) != 0) {
        return 1;
      }
    }
    return 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_key_last_vk(void) {
  try {
    InputState& st = get_input_state();
    std::scoped_lock<std::mutex> lock(st.mtx);
    return st.last_vk;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_key_name(int32_t vk, char* out_buf, size_t out_cap) {
  try {
    std::string name;
    if (vk >= 'A' && vk <= 'Z') {
      name.push_back(static_cast<char>(vk));
    } else if (vk >= '0' && vk <= '9') {
      name.push_back(static_cast<char>(vk));
    } else if (vk >= VK_F1 && vk <= VK_F12) {
      name = "F" + std::to_string(vk - VK_F1 + 1);
    } else {
      switch (vk) {
        case VK_SPACE: name = "SPACE"; break;
        case VK_RETURN: name = "ENTER"; break;
        case VK_ESCAPE: name = "ESC"; break;
        case VK_TAB: name = "TAB"; break;
        case VK_BACK: name = "BACKSPACE"; break;
        case VK_DELETE: name = "DELETE"; break;
        case VK_INSERT: name = "INSERT"; break;
        case VK_HOME: name = "HOME"; break;
        case VK_END: name = "END"; break;
        case VK_PRIOR: name = "PAGE_UP"; break;
        case VK_NEXT: name = "PAGE_DOWN"; break;
        case VK_UP: name = "UP"; break;
        case VK_DOWN: name = "DOWN"; break;
        case VK_LEFT: name = "LEFT"; break;
        case VK_RIGHT: name = "RIGHT"; break;
        case VK_SHIFT: name = "SHIFT"; break;
        case VK_CONTROL: name = "CTRL"; break;
        case VK_MENU: name = "ALT"; break;
        case VK_LWIN:
        case VK_RWIN: name = "SUPER"; break;
        case VK_PAUSE: name = "PAUSE"; break;
        case VK_LBUTTON: name = "MOUSE_LEFT"; break;
        case VK_RBUTTON: name = "MOUSE_RIGHT"; break;
        case VK_MBUTTON: name = "MOUSE_MIDDLE"; break;
        default: {
          // Bilinmeyen kodlarda Win32 tarama kodu (scan code) üzerinden işletim sistemi adını sorgula.
          const UINT sc = ::MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
          wchar_t wname[64]{};
          const int len = ::GetKeyNameTextW(static_cast<LONG>(sc << 16), wname, 64);
          if (len > 0) {
            wide_to_utf8(wname, static_cast<size_t>(len), name);
          } else {
            name = "UNKNOWN";
          }
          break;
        }
      }
    }
    return copy_utf8_out(name, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_key_from_name(const char* name) {
  try {
    const std::string k = to_upper_ascii(name);
    if (k.empty()) {
      return 0;
    }
    if (k.size() == 1U) {
      const char ch = k[0];
      if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
        return static_cast<int32_t>(ch);
      }
    }
    if (k[0] == 'F' && k.size() >= 2U && k.size() <= 3U) {
      const int num = std::stoi(k.substr(1U));
      if (num >= 1 && num <= 12) {
        return VK_F1 + (num - 1);
      }
    }
    if (k == "SPACE") return VK_SPACE;
    if (k == "ENTER" || k == "RETURN") return VK_RETURN;
    if (k == "ESC" || k == "ESCAPE") return VK_ESCAPE;
    if (k == "TAB") return VK_TAB;
    if (k == "BACKSPACE" || k == "BACK") return VK_BACK;
    if (k == "DELETE" || k == "DEL") return VK_DELETE;
    if (k == "INSERT" || k == "INS") return VK_INSERT;
    if (k == "HOME") return VK_HOME;
    if (k == "END") return VK_END;
    if (k == "PAGE_UP" || k == "PGUP") return VK_PRIOR;
    if (k == "PAGE_DOWN" || k == "PGDN") return VK_NEXT;
    if (k == "UP") return VK_UP;
    if (k == "DOWN") return VK_DOWN;
    if (k == "LEFT") return VK_LEFT;
    if (k == "RIGHT") return VK_RIGHT;
    if (k == "SHIFT") return VK_SHIFT;
    if (k == "CTRL" || k == "CONTROL") return VK_CONTROL;
    if (k == "ALT" || k == "MENU") return VK_MENU;
    if (k == "SUPER" || k == "WIN") return VK_LWIN;
    if (k == "PAUSE") return VK_PAUSE;
    if (k == "MOUSE_LEFT") return VK_LBUTTON;
    if (k == "MOUSE_RIGHT") return VK_RBUTTON;
    if (k == "MOUSE_MIDDLE") return VK_MBUTTON;
    return 0;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Yön, Hareket ve Kontrol Tuşları (20)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_key_w(void) { return boost_key_down('W'); }
BOOST_STDLIB_API int32_t boost_key_a(void) { return boost_key_down('A'); }
BOOST_STDLIB_API int32_t boost_key_s(void) { return boost_key_down('S'); }
BOOST_STDLIB_API int32_t boost_key_d(void) { return boost_key_down('D'); }
BOOST_STDLIB_API int32_t boost_key_up(void) { return boost_key_down(VK_UP); }
BOOST_STDLIB_API int32_t boost_key_down_arrow(void) { return boost_key_down(VK_DOWN); }
BOOST_STDLIB_API int32_t boost_key_left(void) { return boost_key_down(VK_LEFT); }
BOOST_STDLIB_API int32_t boost_key_right(void) { return boost_key_down(VK_RIGHT); }
BOOST_STDLIB_API int32_t boost_key_space(void) { return boost_key_down(VK_SPACE); }
BOOST_STDLIB_API int32_t boost_key_enter(void) { return boost_key_down(VK_RETURN); }
BOOST_STDLIB_API int32_t boost_key_esc(void) { return boost_key_down(VK_ESCAPE); }
BOOST_STDLIB_API int32_t boost_key_tab(void) { return boost_key_down(VK_TAB); }
BOOST_STDLIB_API int32_t boost_key_backspace(void) { return boost_key_down(VK_BACK); }
BOOST_STDLIB_API int32_t boost_key_delete(void) { return boost_key_down(VK_DELETE); }
BOOST_STDLIB_API int32_t boost_key_insert(void) { return boost_key_down(VK_INSERT); }
BOOST_STDLIB_API int32_t boost_key_home(void) { return boost_key_down(VK_HOME); }
BOOST_STDLIB_API int32_t boost_key_end(void) { return boost_key_down(VK_END); }
BOOST_STDLIB_API int32_t boost_key_page_up(void) { return boost_key_down(VK_PRIOR); }
BOOST_STDLIB_API int32_t boost_key_page_down(void) { return boost_key_down(VK_NEXT); }
BOOST_STDLIB_API int32_t boost_key_pause(void) { return boost_key_down(VK_PAUSE); }

/* ============================================================================
 * Fonksiyon Tuşları F1..F12 (12)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_key_f1(void) { return boost_key_down(VK_F1); }
BOOST_STDLIB_API int32_t boost_key_f2(void) { return boost_key_down(VK_F2); }
BOOST_STDLIB_API int32_t boost_key_f3(void) { return boost_key_down(VK_F3); }
BOOST_STDLIB_API int32_t boost_key_f4(void) { return boost_key_down(VK_F4); }
BOOST_STDLIB_API int32_t boost_key_f5(void) { return boost_key_down(VK_F5); }
BOOST_STDLIB_API int32_t boost_key_f6(void) { return boost_key_down(VK_F6); }
BOOST_STDLIB_API int32_t boost_key_f7(void) { return boost_key_down(VK_F7); }
BOOST_STDLIB_API int32_t boost_key_f8(void) { return boost_key_down(VK_F8); }
BOOST_STDLIB_API int32_t boost_key_f9(void) { return boost_key_down(VK_F9); }
BOOST_STDLIB_API int32_t boost_key_f10(void) { return boost_key_down(VK_F10); }
BOOST_STDLIB_API int32_t boost_key_f11(void) { return boost_key_down(VK_F11); }
BOOST_STDLIB_API int32_t boost_key_f12(void) { return boost_key_down(VK_F12); }

/* ============================================================================
 * Rakam Tuşları 0..9 (10)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_key_0(void) { return boost_key_down('0'); }
BOOST_STDLIB_API int32_t boost_key_1(void) { return boost_key_down('1'); }
BOOST_STDLIB_API int32_t boost_key_2(void) { return boost_key_down('2'); }
BOOST_STDLIB_API int32_t boost_key_3(void) { return boost_key_down('3'); }
BOOST_STDLIB_API int32_t boost_key_4(void) { return boost_key_down('4'); }
BOOST_STDLIB_API int32_t boost_key_5(void) { return boost_key_down('5'); }
BOOST_STDLIB_API int32_t boost_key_6(void) { return boost_key_down('6'); }
BOOST_STDLIB_API int32_t boost_key_7(void) { return boost_key_down('7'); }
BOOST_STDLIB_API int32_t boost_key_8(void) { return boost_key_down('8'); }
BOOST_STDLIB_API int32_t boost_key_9(void) { return boost_key_down('9'); }

/* ============================================================================
 * Sık Kullanılan Kısayol/Etkileşim Harf Tuşları (12)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_key_e(void) { return boost_key_down('E'); }
BOOST_STDLIB_API int32_t boost_key_q(void) { return boost_key_down('Q'); }
BOOST_STDLIB_API int32_t boost_key_r(void) { return boost_key_down('R'); }
BOOST_STDLIB_API int32_t boost_key_f(void) { return boost_key_down('F'); }
BOOST_STDLIB_API int32_t boost_key_c(void) { return boost_key_down('C'); }
BOOST_STDLIB_API int32_t boost_key_v(void) { return boost_key_down('V'); }
BOOST_STDLIB_API int32_t boost_key_x(void) { return boost_key_down('X'); }
BOOST_STDLIB_API int32_t boost_key_z(void) { return boost_key_down('Z'); }
BOOST_STDLIB_API int32_t boost_key_i(void) { return boost_key_down('I'); }
BOOST_STDLIB_API int32_t boost_key_m(void) { return boost_key_down('M'); }
BOOST_STDLIB_API int32_t boost_key_p(void) { return boost_key_down('P'); }
BOOST_STDLIB_API int32_t boost_key_g(void) { return boost_key_down('G'); }

/* ============================================================================
 * Pano (Clipboard) ve Eksen Yardımcıları (8)
 * ============================================================================ */

BOOST_STDLIB_API size_t boost_clipboard_get(char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) {
      out_buf[0] = '\0';
    }
    if (boost_perm_check_clipboard() == 0) {
      return 0U;
    }
    if (::IsClipboardFormatAvailable(CF_UNICODETEXT) == FALSE) {
      return 0U;
    }
    ScopedClipboard clip(nullptr);
    if (!clip.is_open()) {
      return 0U;
    }
    HANDLE hdata = ::GetClipboardData(CF_UNICODETEXT);
    if (hdata == nullptr) {
      return 0U;
    }
    ScopedGlobalLock glock(static_cast<HGLOBAL>(hdata));
    const wchar_t* wtext = static_cast<const wchar_t*>(glock.data());
    if (wtext == nullptr) {
      return 0U;
    }
    std::string utf8;
    if (!wide_to_utf8(wtext, std::wcslen(wtext), utf8)) {
      return 0U;
    }
    return copy_utf8_out(utf8, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_clipboard_set(const char* text) {
  try {
    if (boost_perm_check_clipboard() == 0) {
      return 0;
    }
    std::wstring wide;
    if (!utf8_to_wide(text != nullptr ? text : "", wide)) {
      return 0;
    }
    ScopedClipboard clip(nullptr);
    if (!clip.is_open()) {
      return 0;
    }
    if (::EmptyClipboard() == FALSE) {
      return 0;
    }
    const size_t byte_size = (wide.size() + 1U) * sizeof(wchar_t);
    HGLOBAL hmem = ::GlobalAlloc(GMEM_MOVEABLE, byte_size);
    if (hmem == nullptr) {
      return 0;
    }
    {
      ScopedGlobalLock glock(hmem);
      void* dst = glock.data();
      if (dst == nullptr) {
        ::GlobalFree(hmem);
        return 0;
      }
      std::memcpy(dst, wide.c_str(), byte_size);
    }
    // SetClipboardData başarılı olduğunda hmem sahipliği Windows sistemine geçer.
    if (::SetClipboardData(CF_UNICODETEXT, hmem) == nullptr) {
      ::GlobalFree(hmem);
      return 0;
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_clipboard_clear(void) {
  try {
    if (boost_perm_check_clipboard() == 0) {
      return 0;
    }
    ScopedClipboard clip(nullptr);
    if (!clip.is_open()) {
      return 0;
    }
    return ::EmptyClipboard() != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_clipboard_has_text(void) {
  try {
    if (boost_perm_check_clipboard() == 0) {
      return 0;
    }
    return ::IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_input_axis_horizontal(void) {
  try {
    const double right = (boost_key_d() != 0 || boost_key_right() != 0) ? 1.0 : 0.0;
    const double left = (boost_key_a() != 0 || boost_key_left() != 0) ? 1.0 : 0.0;
    return right - left;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_input_axis_vertical(void) {
  try {
    const double up = (boost_key_w() != 0 || boost_key_up() != 0) ? 1.0 : 0.0;
    const double down = (boost_key_s() != 0 || boost_key_down_arrow() != 0) ? 1.0 : 0.0;
    return up - down;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_input_is_combo_down(int32_t mod_vk, int32_t key_vk) {
  try {
    return (boost_key_down(mod_vk) != 0 && boost_key_down(key_vk) != 0) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_input_mouse_in_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
  try {
    if (w <= 0 || h <= 0) {
      return 0;
    }
    const int32_t mx = boost_mouse_x();
    const int32_t my = boost_mouse_y();
    return (mx >= x && mx < (x + w) && my >= y && my < (y + h)) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_EXTERN_C_END
