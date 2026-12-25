/**
 * @file    std_gui_widgets.cpp
 * @module  Boost.StdLib.GuiWidgets
 * @purpose GUI pencere yönetimi, bileşen (widget) yaşam döngüsü, easing destekli
 *          animasyon motoru, 4px/8px grid yerleşim, modern developer-tool renk token'ları,
 *          yetenek/izin (permission) matrisi ve gerçek Win32 MessageBoxW / IFileOpenDialog /
 *          IFileSaveDialog / ChooseColorW diyaloglarını (125 C-ABI fonksiyonu) uygular.
 *          Bağımlılıklar: boost_stdlib.h, boost_utf.h, <windows.h>, <commdlg.h>, <shobjidl.h>.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>

#include "boost_stdlib.h"
#include "boost_utf.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

/// @brief GUI bileşen türleri (modern developer-tool temel bileşen seti).
enum class WidgetKind : int32_t {
  Button = 1,
  Label = 2,
  TextBox = 3,
  CheckBox = 4,
  Slider = 5,
  Progress = 6,
  Panel = 7,
  Divider = 8,
  Badge = 9
};

/// @brief Pencere durum kaydı. Sahiplik: GuiRegistry::windows haritasına aittir.
struct GuiWindowRecord {
  int32_t id = 0;
  std::string title;
  int32_t x = 100;
  int32_t y = 100;
  int32_t width = 800;
  int32_t height = 600;
  uint32_t bg_rgba = 0x0E1116FFU;  // Modern developer-tool katmanlı koyu yüzey (#0E1116)
  double opacity = 1.0;
  bool visible = true;
  bool resizable = true;
  bool topmost = false;
  bool minimized = false;
  bool maximized = false;
  bool open = true;
  bool close_requested = false;
};

/// @brief GUI bileşen durum kaydı. Sahiplik: GuiRegistry::widgets haritasına aittir.
struct GuiWidgetRecord {
  int32_t id = 0;
  int32_t win_id = 0;
  WidgetKind kind = WidgetKind::Panel;
  std::string text;
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
  bool visible = true;
  bool enabled = true;
  bool checked = false;
  double value = 0.0;
  double min_val = 0.0;
  double max_val = 1.0;
  uint32_t fg_rgba = 0xE6EDF3FFU;
  uint32_t bg_rgba = 0x151A22FFU;
  uint32_t border_rgba = 0x2A3241FFU;
  int32_t radius_px = 6;
  int32_t font_size_px = 14;
  double opacity = 1.0;
  bool focused = false;
};

/// @brief Animasyon hedef özelliği bağlama türü.
enum class AnimBindTarget : int32_t {
  None = 0,
  WidgetX = 1,
  WidgetY = 2,
  WidgetOpacity = 3
};

/// @brief Deterministik animasyon kaydı (150-250ms ease-out varsayılanlarıyla uyumlu).
struct GuiAnimRecord {
  int32_t id = 0;
  double from_val = 0.0;
  double to_val = 1.0;
  double current_val = 0.0;
  double duration_ms = 200.0;
  double elapsed_ms = 0.0;
  double delay_ms = 0.0;
  int32_t easing_id = 4;  // Varsayılan: ease_out_cubic
  bool running = false;
  bool finished = false;
  bool loop = false;
  bool pingpong = false;
  bool reverse_dir = false;
  AnimBindTarget bind_target = AnimBindTarget::None;
  int32_t bound_widget_id = 0;
};

/// @brief Tüm GUI pencere, bileşen, animasyon ve diyalog durumlarının tekil kayıt merkezi.
struct GuiRegistry {
  std::mutex mtx;
  int32_t next_win_id = 1;
  int32_t next_widget_id = 1;
  int32_t next_anim_id = 1;
  int32_t focused_widget_id = 0;
  std::unordered_map<int32_t, GuiWindowRecord> windows;
  std::unordered_map<int32_t, GuiWidgetRecord> widgets;
  std::unordered_map<int32_t, GuiAnimRecord> anims;
  bool dialog_headless = false;
  int32_t dialog_last_result = 0;
};

GuiRegistry& get_gui_registry() noexcept {
  static GuiRegistry reg;
  return reg;
}

/// @brief İzin bit maskesi sabitleri (boost_perm_* fonksiyonları için).
constexpr uint32_t PERM_BIT_FS = 1U << 0U;
constexpr uint32_t PERM_BIT_NET = 1U << 1U;
constexpr uint32_t PERM_BIT_CLIPBOARD = 1U << 2U;
constexpr uint32_t PERM_BIT_PROCESS = 1U << 3U;
constexpr uint32_t PERM_BIT_INPUT = 1U << 4U;
constexpr uint32_t PERM_BIT_AUDIO = 1U << 5U;
constexpr uint32_t PERM_BIT_ENV = 1U << 6U;
constexpr uint32_t PERM_BIT_GUI = 1U << 7U;
constexpr uint32_t PERM_BIT_REGISTRY = 1U << 8U;
constexpr uint32_t PERM_BIT_CAMERA = 1U << 9U;
constexpr uint32_t PERM_ALL_MASK =
    PERM_BIT_FS | PERM_BIT_NET | PERM_BIT_CLIPBOARD | PERM_BIT_PROCESS | PERM_BIT_INPUT |
    PERM_BIT_AUDIO | PERM_BIT_ENV | PERM_BIT_GUI | PERM_BIT_REGISTRY | PERM_BIT_CAMERA;

/// @brief Atomik izin maskesi (kilit gerektirmeden thread-safe okuma/yazma).
std::atomic<uint32_t>& get_perm_mask() noexcept {
  static std::atomic<uint32_t> mask{PERM_ALL_MASK};
  return mask;
}

void set_perm_bit(uint32_t bit, int32_t allowed) noexcept {
  if (allowed != 0) {
    get_perm_mask().fetch_or(bit, std::memory_order_relaxed);
  } else {
    get_perm_mask().fetch_and(~bit, std::memory_order_relaxed);
  }
}

int32_t check_perm_bit(uint32_t bit) noexcept {
  return (get_perm_mask().load(std::memory_order_relaxed) & bit) != 0U ? 1 : 0;
}

/// @brief C-ABI çıkış tamponuna '\0' sonlandırıcılı güvenli metin kopyalar.
size_t copy_str_out(const std::string& src, char* out_buf, size_t out_cap) noexcept {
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

/// @brief UTF-8 metni UTF.dll aracılığıyla UTF-16 std::wstring'e çevirir.
std::wstring utf8_to_wide_safe(const char* utf8) {
  if (utf8 == nullptr || utf8[0] == '\0') {
    return {};
  }
  const size_t len = std::strlen(utf8);
  size_t needed = 0U;
  if (boost_utf8_to_utf16(utf8, len, nullptr, 0U, &needed) != BOOST_UTF_OK) {
    return {};
  }
  std::vector<uint16_t> buf(needed + 1U, 0U);
  size_t written = 0U;
  if (boost_utf8_to_utf16(utf8, len, buf.data(), buf.size(), &written) != BOOST_UTF_OK) {
    return {};
  }
  return std::wstring(reinterpret_cast<const wchar_t*>(buf.data()), written);
}

/// @brief UTF-16 metni UTF.dll aracılığıyla UTF-8 std::string'e çevirir.
std::string wide_to_utf8_safe(const wchar_t* wide) {
  if (wide == nullptr || wide[0] == L'\0') {
    return {};
  }
  const size_t wlen = std::wcslen(wide);
  size_t needed = 0U;
  if (boost_utf16_to_utf8(reinterpret_cast<const uint16_t*>(wide), wlen, nullptr, 0U, &needed) !=
      BOOST_UTF_OK) {
    return {};
  }
  std::vector<char> buf(needed + 1U, '\0');
  size_t written = 0U;
  if (boost_utf16_to_utf8(
          reinterpret_cast<const uint16_t*>(wide), wlen, buf.data(), buf.size(), &written) !=
      BOOST_UTF_OK) {
    return {};
  }
  return std::string(buf.data(), written);
}

/// @brief Easing kimliğine göre [0, 1] aralığında eğri değeri hesaplar.
double eval_easing(int32_t easing_id, double t) noexcept {
  const double c = std::clamp(t, 0.0, 1.0);
  switch (easing_id) {
    case 0: return c;  // linear
    case 1: return c * c;  // ease_in_quad
    case 2: return 1.0 - (1.0 - c) * (1.0 - c);  // ease_out_quad
    case 3: return c < 0.5 ? 2.0 * c * c : 1.0 - std::pow(-2.0 * c + 2.0, 2.0) * 0.5;
    case 4: return 1.0 - std::pow(1.0 - c, 3.0);  // ease_out_cubic (UI varsayılanı)
    case 5: return c * c * c;  // ease_in_cubic
    case 6: return c < 0.5 ? 4.0 * c * c * c : 1.0 - std::pow(-2.0 * c + 2.0, 3.0) * 0.5;
    case 7: return std::sin(c * 1.5707963267948966);  // ease_out_sine
    case 8: return (c >= 1.0) ? 1.0 : 1.0 - std::pow(2.0, -10.0 * c);  // ease_out_expo
    default: return 1.0 - std::pow(1.0 - c, 3.0);
  }
}

/// @brief Animasyon değerini bağlı widget özelliğine yansıtır (kilit altında çağrılır).
void apply_anim_binding_locked(GuiRegistry& reg, const GuiAnimRecord& anim) noexcept {
  if (anim.bind_target == AnimBindTarget::None || anim.bound_widget_id <= 0) {
    return;
  }
  auto it = reg.widgets.find(anim.bound_widget_id);
  if (it == reg.widgets.end()) {
    return;
  }
  switch (anim.bind_target) {
    case AnimBindTarget::WidgetX:
      it->second.x = static_cast<int32_t>(std::llround(anim.current_val));
      break;
    case AnimBindTarget::WidgetY:
      it->second.y = static_cast<int32_t>(std::llround(anim.current_val));
      break;
    case AnimBindTarget::WidgetOpacity:
      it->second.opacity = std::clamp(anim.current_val, 0.0, 1.0);
      break;
    case AnimBindTarget::None:
      break;
  }
}

/// @brief Tek bir animasyon kaydını dt_ms kadar ilerletir (kilit altında çağrılır).
double step_anim_locked(GuiRegistry& reg, GuiAnimRecord& anim, double dt_ms) noexcept {
  if (!anim.running || dt_ms <= 0.0) {
    return anim.current_val;
  }
  anim.elapsed_ms += dt_ms;
  if (anim.elapsed_ms < anim.delay_ms) {
    return anim.current_val;
  }
  const double active_ms = anim.elapsed_ms - anim.delay_ms;
  const double dur = std::max(anim.duration_ms, 1e-6);
  double raw_t = active_ms / dur;

  if (raw_t >= 1.0) {
    if (anim.loop) {
      if (anim.pingpong) {
        anim.reverse_dir = !anim.reverse_dir;
      }
      anim.elapsed_ms = anim.delay_ms + std::fmod(active_ms, dur);
      raw_t = (anim.elapsed_ms - anim.delay_ms) / dur;
    } else {
      raw_t = 1.0;
      anim.running = false;
      anim.finished = true;
    }
  }

  const double dir_t = anim.reverse_dir ? (1.0 - raw_t) : raw_t;
  const double eased = eval_easing(anim.easing_id, dir_t);
  anim.current_val = anim.from_val + (anim.to_val - anim.from_val) * eased;
  apply_anim_binding_locked(reg, anim);
  return anim.current_val;
}

/// @brief COM başlatma ve kapatmayı RAII ile yönetir (IFileDialog çağrıları için).
class ScopedComApartment {
public:
  ScopedComApartment() noexcept {
    const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    should_uninit_ = (hr == S_OK || hr == S_FALSE);
    ready_ = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
  }
  ~ScopedComApartment() noexcept {
    if (should_uninit_) {
      ::CoUninitialize();
    }
  }
  ScopedComApartment(const ScopedComApartment&) = delete;
  ScopedComApartment& operator=(const ScopedComApartment&) = delete;

  bool is_ready() const noexcept { return ready_; }

private:
  bool should_uninit_ = false;
  bool ready_ = false;
};

/// @brief COM arayüz işaretçileri için hafif RAII Release sarmalayıcısı.
template <typename T>
class ScopedComPtr {
public:
  ScopedComPtr() noexcept = default;
  ~ScopedComPtr() noexcept { reset(); }
  ScopedComPtr(const ScopedComPtr&) = delete;
  ScopedComPtr& operator=(const ScopedComPtr&) = delete;

  T** put() noexcept {
    reset();
    return &ptr_;
  }
  T* get() const noexcept { return ptr_; }
  T* operator->() const noexcept { return ptr_; }
  explicit operator bool() const noexcept { return ptr_ != nullptr; }

  void reset() noexcept {
    if (ptr_ != nullptr) {
      ptr_->Release();
      ptr_ = nullptr;
    }
  }

private:
  T* ptr_ = nullptr;
};

/// @brief CoTaskMemFree ile serbest bırakılması gereken COM dizelerini RAII ile yönetir.
class ScopedCoTaskMemStr {
public:
  ScopedCoTaskMemStr() noexcept = default;
  ~ScopedCoTaskMemStr() noexcept {
    if (ptr_ != nullptr) {
      ::CoTaskMemFree(ptr_);
    }
  }
  ScopedCoTaskMemStr(const ScopedCoTaskMemStr&) = delete;
  ScopedCoTaskMemStr& operator=(const ScopedCoTaskMemStr&) = delete;

  PWSTR* put() noexcept { return &ptr_; }
  PCWSTR get() const noexcept { return ptr_; }

private:
  PWSTR ptr_ = nullptr;
};

/// @brief Yeni widget kaydı oluşturan ortak yardımcı fonksiyon.
int32_t create_widget_common(int32_t win_id, WidgetKind kind, const char* text, int32_t x,
                             int32_t y, int32_t w, int32_t h, double min_val, double max_val,
                             double initial_val) {
  GuiRegistry& reg = get_gui_registry();
  std::scoped_lock<std::mutex> lock(reg.mtx);
  if (reg.windows.find(win_id) == reg.windows.end()) {
    return 0;
  }
  GuiWidgetRecord rec{};
  rec.id = reg.next_widget_id++;
  rec.win_id = win_id;
  rec.kind = kind;
  rec.text = (text != nullptr) ? text : "";
  rec.x = x;
  rec.y = y;
  rec.w = std::max(0, w);
  rec.h = std::max(0, h);
  rec.min_val = min_val;
  rec.max_val = max_val;
  rec.value = std::clamp(initial_val, min_val, max_val);
  reg.widgets.emplace(rec.id, std::move(rec));
  return reg.next_widget_id - 1;
}

/// @brief Win32 MessageBoxW çağrısını headless ve izin denetimiyle sarmalar.
int32_t show_message_box(const char* title, const char* message, UINT flags, int32_t headless_ret) {
  GuiRegistry& reg = get_gui_registry();
  {
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.dialog_headless || boost_perm_check_gui() == 0) {
      reg.dialog_last_result = headless_ret;
      return headless_ret;
    }
  }
  const std::wstring wtitle = utf8_to_wide_safe(title != nullptr ? title : "Boost");
  const std::wstring wmsg = utf8_to_wide_safe(message != nullptr ? message : "");
  const int res = ::MessageBoxW(nullptr, wmsg.c_str(), wtitle.c_str(), flags);
  int32_t mapped = 0;
  if (res == IDOK || res == IDYES) {
    mapped = 1;
  } else if (res == IDCANCEL) {
    mapped = -1;
  } else {
    mapped = 0;
  }
  {
    std::scoped_lock<std::mutex> lock(reg.mtx);
    reg.dialog_last_result = mapped;
  }
  return mapped;
}

}  // namespace

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * Pencere Yönetimi (25)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_gui_win_create(const char* title, int32_t width, int32_t height) {
  try {
    if (boost_perm_check_gui() == 0) {
      return 0;
    }
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    GuiWindowRecord rec{};
    rec.id = reg.next_win_id++;
    rec.title = (title != nullptr) ? title : "Boost Window";
    rec.width = std::max(64, width);
    rec.height = std::max(64, height);
    reg.windows.emplace(rec.id, std::move(rec));
    return reg.next_win_id - 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_destroy(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.windows.erase(win_id) == 0U) {
      return 0;
    }
    // Pencereye bağlı tüm alt bileşenleri deterministik temizle (sızıntı önleme).
    for (auto it = reg.widgets.begin(); it != reg.widgets.end();) {
      if (it->second.win_id == win_id) {
        if (reg.focused_widget_id == it->first) {
          reg.focused_widget_id = 0;
        }
        it = reg.widgets.erase(it);
      } else {
        ++it;
      }
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_exists(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return reg.windows.find(win_id) != reg.windows.end() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_show(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.visible = true;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_hide(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.visible = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_title(int32_t win_id, const char* title) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.title = (title != nullptr) ? title : "";
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_gui_win_get_title(int32_t win_id, char* out_buf, size_t out_cap) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) {
      if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
      return 0U;
    }
    return copy_str_out(it->second.title, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_pos(int32_t win_id, int32_t x, int32_t y) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.x = x;
    it->second.y = y;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_get_x(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    return (it != reg.windows.end()) ? it->second.x : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_get_y(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    return (it != reg.windows.end()) ? it->second.y : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_size(int32_t win_id, int32_t w, int32_t h) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end() || w <= 0 || h <= 0) return 0;
    it->second.width = w;
    it->second.height = h;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_get_width(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    return (it != reg.windows.end()) ? it->second.width : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_get_height(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    return (it != reg.windows.end()) ? it->second.height : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_bg(int32_t win_id, uint32_t rgba) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.bg_rgba = rgba;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API uint32_t boost_gui_win_get_bg(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    return (it != reg.windows.end()) ? it->second.bg_rgba : 0U;
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_resizable(int32_t win_id, int32_t resizable) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.resizable = (resizable != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_topmost(int32_t win_id, int32_t topmost) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.topmost = (topmost != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_set_opacity(int32_t win_id, double opacity) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.opacity = std::clamp(opacity, 0.0, 1.0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_minimize(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.minimized = true;
    it->second.maximized = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_maximize(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.maximized = true;
    it->second.minimized = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_restore(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.minimized = false;
    it->second.maximized = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_is_open(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    return (it->second.open && !it->second.close_requested) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_request_close(int32_t win_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.windows.find(win_id);
    if (it == reg.windows.end()) return 0;
    it->second.close_requested = true;
    it->second.open = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_poll_events(int32_t win_id) {
  try {
    // Bekleyen Win32 pencere mesajlarını ana döngüyü bloke etmeden (non-blocking) pompalar.
    MSG msg{};
    int32_t processed = 0;
    while (::PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE) != FALSE) {
      if (msg.message == WM_QUIT) {
        GuiRegistry& reg = get_gui_registry();
        std::scoped_lock<std::mutex> lock(reg.mtx);
        auto it = reg.windows.find(win_id);
        if (it != reg.windows.end()) {
          it->second.close_requested = true;
          it->second.open = false;
        }
      }
      ::TranslateMessage(&msg);
      ::DispatchMessageW(&msg);
      ++processed;
    }
    return processed;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_win_count(void) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return static_cast<int32_t>(reg.windows.size());
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * GUI Bileşenleri / Widget API (35)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_gui_widget_create_button(int32_t win_id, const char* text, int32_t x,
                                                        int32_t y, int32_t w, int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Button, text, x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_label(int32_t win_id, const char* text, int32_t x,
                                                       int32_t y, int32_t w, int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Label, text, x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_textbox(int32_t win_id, const char* placeholder,
                                                         int32_t x, int32_t y, int32_t w,
                                                         int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::TextBox, placeholder, x, y, w, h, 0.0, 1.0,
                                0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_checkbox(int32_t win_id, const char* label,
                                                          int32_t x, int32_t y, int32_t w,
                                                          int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::CheckBox, label, x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_slider(int32_t win_id, double min_val,
                                                        double max_val, double initial, int32_t x,
                                                        int32_t y, int32_t w, int32_t h) {
  try {
    const double lo = std::min(min_val, max_val);
    const double hi = std::max(min_val, max_val);
    return create_widget_common(win_id, WidgetKind::Slider, "", x, y, w, h, lo, hi, initial);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_progress(int32_t win_id, double initial_0_1,
                                                          int32_t x, int32_t y, int32_t w,
                                                          int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Progress, "", x, y, w, h, 0.0, 1.0,
                                initial_0_1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_panel(int32_t win_id, int32_t x, int32_t y,
                                                       int32_t w, int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Panel, "", x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_divider(int32_t win_id, int32_t x, int32_t y,
                                                         int32_t w, int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Divider, "", x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_create_badge(int32_t win_id, const char* text, int32_t x,
                                                       int32_t y, int32_t w, int32_t h) {
  try {
    return create_widget_common(win_id, WidgetKind::Badge, text, x, y, w, h, 0.0, 1.0, 0.0);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_destroy(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.focused_widget_id == widget_id) {
      reg.focused_widget_id = 0;
    }
    return reg.widgets.erase(widget_id) > 0U ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_exists(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return reg.widgets.find(widget_id) != reg.widgets.end() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_text(int32_t widget_id, const char* text) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.text = (text != nullptr) ? text : "";
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_gui_widget_get_text(int32_t widget_id, char* out_buf,
                                                  size_t out_cap) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) {
      if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
      return 0U;
    }
    return copy_str_out(it->second.text, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_bounds(int32_t widget_id, int32_t x, int32_t y,
                                                     int32_t w, int32_t h) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.x = x;
    it->second.y = y;
    it->second.w = std::max(0, w);
    it->second.h = std::max(0, h);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_get_x(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end()) ? it->second.x : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_get_y(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end()) ? it->second.y : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_get_w(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end()) ? it->second.w : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_get_h(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end()) ? it->second.h : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_visible(int32_t widget_id, int32_t visible) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.visible = (visible != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_is_visible(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end() && it->second.visible) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_enabled(int32_t widget_id, int32_t enabled) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.enabled = (enabled != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_is_enabled(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end() && it->second.enabled) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_value(int32_t widget_id, double value) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.value = std::clamp(value, it->second.min_val, it->second.max_val);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_gui_widget_get_value(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end()) ? it->second.value : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_checked(int32_t widget_id, int32_t checked) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.checked = (checked != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_is_checked(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    return (it != reg.widgets.end() && it->second.checked) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_fg_color(int32_t widget_id, uint32_t rgba) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.fg_rgba = rgba;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_bg_color(int32_t widget_id, uint32_t rgba) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.bg_rgba = rgba;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_border_color(int32_t widget_id, uint32_t rgba) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.border_rgba = rgba;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_radius(int32_t widget_id, int32_t radius_px) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.radius_px = std::max(0, radius_px);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_set_font_size(int32_t widget_id, int32_t size_px) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end()) return 0;
    it->second.font_size_px = std::clamp(size_px, 8, 96);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_is_hovered(int32_t widget_id) {
  try {
    int32_t x = 0, y = 0, w = 0, h = 0;
    {
      GuiRegistry& reg = get_gui_registry();
      std::scoped_lock<std::mutex> lock(reg.mtx);
      auto it = reg.widgets.find(widget_id);
      if (it == reg.widgets.end() || !it->second.visible || !it->second.enabled) {
        return 0;
      }
      x = it->second.x;
      y = it->second.y;
      w = it->second.w;
      h = it->second.h;
    }
    return boost_input_mouse_in_rect(x, y, w, h);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_is_clicked(int32_t widget_id) {
  try {
    return (boost_gui_widget_is_hovered(widget_id) != 0 && boost_mouse_left_pressed() != 0) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_focus(int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.widgets.find(widget_id);
    if (it == reg.widgets.end() || !it->second.enabled) return 0;
    if (reg.focused_widget_id != 0) {
      auto prev = reg.widgets.find(reg.focused_widget_id);
      if (prev != reg.widgets.end()) {
        prev->second.focused = false;
      }
    }
    it->second.focused = true;
    reg.focused_widget_id = widget_id;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_widget_count(void) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return static_cast<int32_t>(reg.widgets.size());
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Animasyon ve Yerleşim Yardımcıları (25)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_gui_anim_create(double from_val, double to_val, double duration_ms,
                                               int32_t easing_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    GuiAnimRecord rec{};
    rec.id = reg.next_anim_id++;
    rec.from_val = from_val;
    rec.to_val = to_val;
    rec.current_val = from_val;
    rec.duration_ms = std::max(1.0, duration_ms);
    rec.easing_id = easing_id;
    reg.anims.emplace(rec.id, rec);
    return rec.id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_destroy(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return reg.anims.erase(anim_id) > 0U ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_start(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.elapsed_ms = 0.0;
    it->second.current_val = it->second.from_val;
    it->second.reverse_dir = false;
    it->second.finished = false;
    it->second.running = true;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_pause(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.running = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_resume(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end() || it->second.finished) return 0;
    it->second.running = true;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_reset(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.elapsed_ms = 0.0;
    it->second.current_val = it->second.from_val;
    it->second.reverse_dir = false;
    it->second.finished = false;
    apply_anim_binding_locked(reg, it->second);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_stop(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.running = false;
    it->second.elapsed_ms = 0.0;
    it->second.current_val = it->second.from_val;
    it->second.reverse_dir = false;
    it->second.finished = false;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_gui_anim_step(int32_t anim_id, double dt_ms) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0.0;
    return step_anim_locked(reg, it->second, dt_ms);
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_step_all(double dt_ms) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    int32_t stepped = 0;
    for (auto& kv : reg.anims) {
      if (kv.second.running) {
        step_anim_locked(reg, kv.second, dt_ms);
        ++stepped;
      }
    }
    return stepped;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_gui_anim_get_value(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    return (it != reg.anims.end()) ? it->second.current_val : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_gui_anim_get_progress(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0.0;
    const double active = std::max(0.0, it->second.elapsed_ms - it->second.delay_ms);
    return std::clamp(active / std::max(it->second.duration_ms, 1e-6), 0.0, 1.0);
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_is_running(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    return (it != reg.anims.end() && it->second.running) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_is_finished(int32_t anim_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    return (it != reg.anims.end() && it->second.finished) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_duration(int32_t anim_id, double duration_ms) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end() || duration_ms <= 0.0) return 0;
    it->second.duration_ms = duration_ms;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_range(int32_t anim_id, double from_val, double to_val) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.from_val = from_val;
    it->second.to_val = to_val;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_easing(int32_t anim_id, int32_t easing_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.easing_id = easing_id;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_loop(int32_t anim_id, int32_t loop) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.loop = (loop != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_pingpong(int32_t anim_id, int32_t pingpong) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.pingpong = (pingpong != 0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_set_delay(int32_t anim_id, double delay_ms) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end()) return 0;
    it->second.delay_ms = std::max(0.0, delay_ms);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_x(int32_t anim_id, int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end() || reg.widgets.find(widget_id) == reg.widgets.end()) return 0;
    it->second.bind_target = AnimBindTarget::WidgetX;
    it->second.bound_widget_id = widget_id;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_y(int32_t anim_id, int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end() || reg.widgets.find(widget_id) == reg.widgets.end()) return 0;
    it->second.bind_target = AnimBindTarget::WidgetY;
    it->second.bound_widget_id = widget_id;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_opacity(int32_t anim_id, int32_t widget_id) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.anims.find(anim_id);
    if (it == reg.anims.end() || reg.widgets.find(widget_id) == reg.widgets.end()) return 0;
    it->second.bind_target = AnimBindTarget::WidgetOpacity;
    it->second.bound_widget_id = widget_id;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_anim_count(void) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return static_cast<int32_t>(reg.anims.size());
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_layout_grid_snap(int32_t px, int32_t grid_step) {
  try {
    const int32_t step = (grid_step > 0) ? grid_step : 8;
    const double snapped = std::round(static_cast<double>(px) / static_cast<double>(step)) *
                           static_cast<double>(step);
    return static_cast<int32_t>(std::llround(snapped));
  } catch (...) {
    return px;
  }
}

BOOST_STDLIB_API uint32_t boost_gui_theme_token_color(int32_t token_id) {
  // Modern developer-tool katmanlı nötr yüzey ve WCAG AA kontrastlı vurgu paleti (neon/cyberpunk YOK).
  switch (token_id) {
    case 0: return 0x0E1116FFU;  // bg.canvas (#0E1116)
    case 1: return 0x151A22FFU;  // bg.surface (#151A22)
    case 2: return 0x1C222DFFU;  // bg.elevated (#1C222D)
    case 3: return 0x2A3241FFU;  // border.subtle (#2A3241)
    case 4: return 0xE6EDF3FFU;  // text.primary (#E6EDF3)
    case 5: return 0x8B949EFFU;  // text.secondary (#8B949E)
    case 6: return 0x3B82F6FFU;  // accent.primary (#3B82F6)
    case 7: return 0x22C55EFFU;  // status.success (#22C55E)
    case 8: return 0xF59E0BFFU;  // status.warning (#F59E0B)
    case 9: return 0xEF4444FFU;  // status.danger (#EF4444)
    default: return 0x151A22FFU;
  }
}

/* ============================================================================
 * Yetenek / İzin (Permission) Denetimi (24)
 * ============================================================================ */

BOOST_STDLIB_API void boost_perm_reset_all(void) {
  get_perm_mask().store(PERM_ALL_MASK, std::memory_order_relaxed);
}

BOOST_STDLIB_API void boost_perm_grant_all(void) {
  get_perm_mask().store(PERM_ALL_MASK, std::memory_order_relaxed);
}

BOOST_STDLIB_API void boost_perm_deny_all(void) {
  get_perm_mask().store(0U, std::memory_order_relaxed);
}

BOOST_STDLIB_API void boost_perm_set_fs(int32_t allowed) { set_perm_bit(PERM_BIT_FS, allowed); }
BOOST_STDLIB_API int32_t boost_perm_check_fs(void) { return check_perm_bit(PERM_BIT_FS); }
BOOST_STDLIB_API void boost_perm_set_net(int32_t allowed) { set_perm_bit(PERM_BIT_NET, allowed); }
BOOST_STDLIB_API int32_t boost_perm_check_net(void) { return check_perm_bit(PERM_BIT_NET); }
BOOST_STDLIB_API void boost_perm_set_clipboard(int32_t allowed) {
  set_perm_bit(PERM_BIT_CLIPBOARD, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_clipboard(void) {
  return check_perm_bit(PERM_BIT_CLIPBOARD);
}
BOOST_STDLIB_API void boost_perm_set_process(int32_t allowed) {
  set_perm_bit(PERM_BIT_PROCESS, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_process(void) { return check_perm_bit(PERM_BIT_PROCESS); }
BOOST_STDLIB_API void boost_perm_set_input(int32_t allowed) {
  set_perm_bit(PERM_BIT_INPUT, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_input(void) { return check_perm_bit(PERM_BIT_INPUT); }
BOOST_STDLIB_API void boost_perm_set_audio(int32_t allowed) {
  set_perm_bit(PERM_BIT_AUDIO, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_audio(void) { return check_perm_bit(PERM_BIT_AUDIO); }
BOOST_STDLIB_API void boost_perm_set_env(int32_t allowed) { set_perm_bit(PERM_BIT_ENV, allowed); }
BOOST_STDLIB_API int32_t boost_perm_check_env(void) { return check_perm_bit(PERM_BIT_ENV); }
BOOST_STDLIB_API void boost_perm_set_gui(int32_t allowed) { set_perm_bit(PERM_BIT_GUI, allowed); }
BOOST_STDLIB_API int32_t boost_perm_check_gui(void) { return check_perm_bit(PERM_BIT_GUI); }
BOOST_STDLIB_API void boost_perm_set_registry(int32_t allowed) {
  set_perm_bit(PERM_BIT_REGISTRY, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_registry(void) {
  return check_perm_bit(PERM_BIT_REGISTRY);
}
BOOST_STDLIB_API void boost_perm_set_camera(int32_t allowed) {
  set_perm_bit(PERM_BIT_CAMERA, allowed);
}
BOOST_STDLIB_API int32_t boost_perm_check_camera(void) { return check_perm_bit(PERM_BIT_CAMERA); }
BOOST_STDLIB_API uint32_t boost_perm_get_mask(void) {
  return get_perm_mask().load(std::memory_order_relaxed);
}

/* ============================================================================
 * Diyaloglar, Bildirimler ve Ekran Ölçüleri (16)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_dialog_alert(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_OK | MB_SETFOREGROUND, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_info(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_warn(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_error(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_OK | MB_ICONERROR | MB_SETFOREGROUND, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_confirm(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_yes_no_cancel(const char* title, const char* message) {
  try {
    return show_message_box(title, message, MB_YESNOCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND, 1);
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API size_t boost_dialog_pick_file(const char* title, const char* filter, char* out_buf,
                                               size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    GuiRegistry& reg = get_gui_registry();
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      if (reg.dialog_headless || boost_perm_check_gui() == 0) {
        reg.dialog_last_result = 0;
        return 0U;
      }
    }
    ScopedComApartment com;
    if (!com.is_ready()) return 0U;

    ScopedComPtr<IFileOpenDialog> dlg;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(dlg.put())))) {
      return 0U;
    }
    if (title != nullptr && title[0] != '\0') {
      const std::wstring wtitle = utf8_to_wide_safe(title);
      dlg->SetTitle(wtitle.c_str());
    }
    std::wstring wfilter_spec;
    if (filter != nullptr && filter[0] != '\0') {
      wfilter_spec = utf8_to_wide_safe(filter);
      COMDLG_FILTERSPEC spec{L"Files", wfilter_spec.c_str()};
      dlg->SetFileTypes(1U, &spec);
    }
    if (FAILED(dlg->Show(nullptr))) {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 0;
      return 0U;
    }
    ScopedComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.put()))) return 0U;
    ScopedCoTaskMemStr path;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, path.put()))) return 0U;
    const std::string utf8 = wide_to_utf8_safe(path.get());
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 1;
    }
    return copy_str_out(utf8, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_dialog_save_file(const char* title, const char* default_name,
                                               char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    GuiRegistry& reg = get_gui_registry();
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      if (reg.dialog_headless || boost_perm_check_gui() == 0) {
        reg.dialog_last_result = 0;
        return 0U;
      }
    }
    ScopedComApartment com;
    if (!com.is_ready()) return 0U;

    ScopedComPtr<IFileSaveDialog> dlg;
    if (FAILED(::CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(dlg.put())))) {
      return 0U;
    }
    if (title != nullptr && title[0] != '\0') {
      const std::wstring wtitle = utf8_to_wide_safe(title);
      dlg->SetTitle(wtitle.c_str());
    }
    if (default_name != nullptr && default_name[0] != '\0') {
      const std::wstring wname = utf8_to_wide_safe(default_name);
      dlg->SetFileName(wname.c_str());
    }
    if (FAILED(dlg->Show(nullptr))) {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 0;
      return 0U;
    }
    ScopedComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.put()))) return 0U;
    ScopedCoTaskMemStr path;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, path.put()))) return 0U;
    const std::string utf8 = wide_to_utf8_safe(path.get());
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 1;
    }
    return copy_str_out(utf8, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_dialog_pick_folder(const char* title, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    GuiRegistry& reg = get_gui_registry();
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      if (reg.dialog_headless || boost_perm_check_gui() == 0) {
        reg.dialog_last_result = 0;
        return 0U;
      }
    }
    ScopedComApartment com;
    if (!com.is_ready()) return 0U;

    ScopedComPtr<IFileOpenDialog> dlg;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(dlg.put())))) {
      return 0U;
    }
    DWORD opts = 0U;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
      dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    if (title != nullptr && title[0] != '\0') {
      const std::wstring wtitle = utf8_to_wide_safe(title);
      dlg->SetTitle(wtitle.c_str());
    }
    if (FAILED(dlg->Show(nullptr))) {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 0;
      return 0U;
    }
    ScopedComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.put()))) return 0U;
    ScopedCoTaskMemStr path;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, path.put()))) return 0U;
    const std::string utf8 = wide_to_utf8_safe(path.get());
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 1;
    }
    return copy_str_out(utf8, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API uint32_t boost_dialog_color_pick(uint32_t initial_rgba) {
  try {
    GuiRegistry& reg = get_gui_registry();
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      if (reg.dialog_headless || boost_perm_check_gui() == 0) {
        reg.dialog_last_result = 1;
        return initial_rgba;
      }
    }
    static COLORREF custom_colors[16]{};
    const BYTE r = static_cast<BYTE>((initial_rgba >> 24U) & 0xFFU);
    const BYTE g = static_cast<BYTE>((initial_rgba >> 16U) & 0xFFU);
    const BYTE b = static_cast<BYTE>((initial_rgba >> 8U) & 0xFFU);
    const BYTE a = static_cast<BYTE>(initial_rgba & 0xFFU);

    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.lpCustColors = custom_colors;
    cc.rgbResult = RGB(r, g, b);
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;

    if (::ChooseColorW(&cc) == FALSE) {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 0;
      return initial_rgba;
    }
    const uint32_t nr = static_cast<uint32_t>(GetRValue(cc.rgbResult));
    const uint32_t ng = static_cast<uint32_t>(GetGValue(cc.rgbResult));
    const uint32_t nb = static_cast<uint32_t>(GetBValue(cc.rgbResult));
    {
      std::scoped_lock<std::mutex> lock(reg.mtx);
      reg.dialog_last_result = 1;
    }
    return (nr << 24U) | (ng << 16U) | (nb << 8U) | static_cast<uint32_t>(a);
  } catch (...) {
    return initial_rgba;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_notify(const char* title, const char* body) {
  try {
    return show_message_box(title, body, MB_OK | MB_ICONINFORMATION | MB_TASKMODAL, 1);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API void boost_dialog_set_headless(int32_t enabled) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    reg.dialog_headless = (enabled != 0);
  } catch (...) {
  }
}

BOOST_STDLIB_API int32_t boost_dialog_is_headless(void) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return reg.dialog_headless ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_dialog_last_result(void) {
  try {
    GuiRegistry& reg = get_gui_registry();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    return reg.dialog_last_result;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_screen_width(void) {
  try {
    return static_cast<int32_t>(::GetSystemMetrics(SM_CXSCREEN));
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_gui_screen_height(void) {
  try {
    return static_cast<int32_t>(::GetSystemMetrics(SM_CYSCREEN));
  } catch (...) {
    return 0;
  }
}

BOOST_EXTERN_C_END
