/**
 * @file    runtime_core.cpp
 * @module  Boost.Framework (_frameworkboost.dll)
 * @purpose Boost çalışma zamanı (runtime) için UTF-8 güvenli konsol yazdırma,
 *          dinamik string birleştirme/kopyalama, temel tip dönüşümleri,
 *          iş parçacığı güvenli (thread-safe) UI bileşen metin deposu ile
 *          GUI olay (event) köprüsü, monotonik zaman/uyku yardımcıları ve
 *          sıralı UTF-8 sözlük (Dictionary) motorunu C-ABI üzerinden gerçekleştirir.
 *          Kritik bağımlılıklar: boost_framework.h, boost_utf.h, Windows Console/QPC API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_framework.h"
#include "boost_utf.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
  #include <windows.h>
#endif

namespace {

/// @brief UI durum/olay köprüsü sabit C-ABI dönüş kodları (boost_framework.h sözleşmesiyle eşleşir).
constexpr int32_t kRuntimeOk = 0;
constexpr int32_t kRuntimeErrInvalidArg = -1;
constexpr int32_t kRuntimeErrNotFound = -2;
constexpr int32_t kRuntimeErrBufferTooSmall = -3;
constexpr int32_t kRuntimeErrInternal = -4;

/// @brief Windows WriteConsoleW tek çağrı tampon sınırını aşmamak için güvenli parça (chunk) boyutu.
constexpr size_t kConsoleWriteChunkUnits = 16384u;

/// @brief Olay tetiklemesinde yaygın senaryolar (<= 8 dinleyici) için yığın (stack) anlık kopya boyutu.
constexpr size_t kInlineCallbackSnapshotCap = 8u;

/// @brief Büyük sahneler temizlenirken aşırı genişlemiş hash kovalarını (bucket) geri verme eşiği.
constexpr size_t kMaxRetainedBuckets = 64u;

/// @brief Framework tarafından tahsis edilip henüz serbest bırakılmamış dinamik string sayacı.
std::atomic<uint64_t> g_active_strings{0u};

/// @brief Framework tarafından oluşturulup henüz kapatılmamış aktif sözlük (BoostDict) sayacı.
std::atomic<uint64_t> g_active_dicts{0u};

/**
 * @brief std::string_view ile sıfır heap tahsisli (zero-allocation) heterojen arama sağlayan özetleyici.
 */
struct TransparentStringHash {
    using is_transparent = void;

    size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }

    size_t operator()(const std::string& s) const noexcept {
        return std::hash<std::string_view>{}(s);
    }

    size_t operator()(const char* s) const noexcept {
        return std::hash<std::string_view>{}(s);
    }
};

/**
 * @brief UI olay tablosunda (widget_id, event_name) ikilisini çakışmasız temsil eden sahipli anahtar.
 * @note  Ayırıcı karakter birleştirmesi yerine ayrı iki alan tutmak her türlü kimlikte çarpışmayı engeller.
 */
struct EventKey {
    std::string widget_id;
    std::string event_name;
};

/**
 * @brief Olay tetikleme sırasında sıfır tahsisle arama yapmayı sağlayan salt-okunur anahtar görünümü.
 */
struct EventKeyView {
    std::string_view widget_id;
    std::string_view event_name;
};

/**
 * @brief EventKey ve EventKeyView için heterojen özetleme (transparent hash) fonksiyon nesnesi.
 */
struct EventKeyHash {
    using is_transparent = void;

    static size_t HashPair(std::string_view widget_id, std::string_view event_name) noexcept {
        // 32-bit ve 64-bit hedeflerde daraltma (narrowing) uyarısı olmadan altın oran karıştırması yapılır.
        constexpr size_t kGoldenRatio =
            (sizeof(size_t) >= 8u)
                ? static_cast<size_t>(0x9E3779B97F4A7C15ull)
                : static_cast<size_t>(0x9E3779B9u);
        const size_t h1 = std::hash<std::string_view>{}(widget_id);
        const size_t h2 = std::hash<std::string_view>{}(event_name);
        return h1 ^ (h2 + kGoldenRatio + (h1 << 6u) + (h1 >> 2u));
    }

    size_t operator()(const EventKey& key) const noexcept {
        return HashPair(key.widget_id, key.event_name);
    }

    size_t operator()(const EventKeyView& key) const noexcept {
        return HashPair(key.widget_id, key.event_name);
    }
};

/**
 * @brief EventKey ve EventKeyView arasında heterojen eşitlik karşılaştırıcısı.
 */
struct EventKeyEqual {
    using is_transparent = void;

    bool operator()(const EventKey& lhs, const EventKey& rhs) const noexcept {
        return lhs.widget_id == rhs.widget_id && lhs.event_name == rhs.event_name;
    }

    bool operator()(const EventKey& lhs, const EventKeyView& rhs) const noexcept {
        return lhs.widget_id == rhs.widget_id && lhs.event_name == rhs.event_name;
    }

    bool operator()(const EventKeyView& lhs, const EventKey& rhs) const noexcept {
        return lhs.widget_id == rhs.widget_id && lhs.event_name == rhs.event_name;
    }
};

/**
 * @brief Çalışma zamanı UI bileşen metin deposu ve GUI olay dinleyici kayıt merkezi.
 * @note  Sahiplik (ownership): Tüm UTF-8 bileşen metinleri ve kayıtlı geri çağırım listeleri
 *        bu yapıya aittir; süreç/DLL kapanışında RAII ile deterministik temizlenir (sıfır sızıntı).
 *        İş parçacığı güvenliği (thread-safety): Tüm veri erişimleri mutex ile korunur;
 *        geri çağırımlar (callbacks) kilitlenme (deadlock) ve yeniden giriş (re-entrancy)
 *        riskini önlemek için daima kilit bırakıldıktan sonra anlık kopya (snapshot) ile yürütülür.
 */
struct RuntimeUiState {
    std::mutex mutex;
    std::unordered_map<std::string, std::string, TransparentStringHash, std::equal_to<>> ui_texts;
    std::unordered_map<EventKey, std::vector<BoostEventCallback>, EventKeyHash, EventKeyEqual> event_listeners;
};

/**
 * @brief Süreç içi tekil RuntimeUiState örneğini iş parçacığı güvenli (magic static) olarak döndürür.
 * @note  Fonksiyon içi statik başlatma, DLL yükleme sırasındaki static initialization order fiasco
 *        hatasını ortadan kaldırır ve kapanışta otomatik RAII temizliği garanti eder.
 */
RuntimeUiState& GetRuntimeUiState() {
    static RuntimeUiState instance{};
    return instance;
}

/**
 * @brief  UTF-8 metni etkileşimli Windows konsolunda WriteConsoleW, yönlendirilmiş/borulanmış (pipe)
 *         çıktıda ise doğrudan UTF-8 fwrite ile karakter bozulması (mojibake) olmadan yazar.
 * @param  text           Yazılacak UTF-8 tamponu.
 * @param  len            Yazılacak bayt uzunluğu.
 * @param  append_newline Sona '\n' eklenecekse true.
 */
void WriteUtf8Stdout(const char* text, size_t len, bool append_newline) noexcept {
    const char* safe_text = (text != nullptr) ? text : "";

#if defined(_WIN32)
    HANDLE stdout_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD console_mode = 0u;
    if (stdout_handle != INVALID_HANDLE_VALUE && stdout_handle != nullptr &&
        GetConsoleMode(stdout_handle, &console_mode) != 0) {
        size_t utf16_len = 0u;
        if (boost_utf8_to_utf16(safe_text, len, nullptr, 0u, &utf16_len) == BOOST_UTF_OK) {
            try {
                const size_t extra = append_newline ? 2u : 1u;
                if (utf16_len <= (SIZE_MAX - extra)) {
                    std::vector<uint16_t> wide_buf(utf16_len + extra, 0u);
                    if (boost_utf8_to_utf16(
                            safe_text,
                            len,
                            wide_buf.data(),
                            wide_buf.size(),
                            &utf16_len
                        ) == BOOST_UTF_OK) {
                        size_t write_count = utf16_len;
                        if (append_newline) {
                            wide_buf[write_count++] = static_cast<uint16_t>(L'\n');
                        }

                        // WriteConsoleW büyük tekil arabelleklerde (~64 KB) başarısız olabildiği için
                        // çıktı güvenli parçalar (chunk) halinde gönderilir.
                        size_t offset = 0u;
                        while (offset < write_count) {
                            const size_t remaining = write_count - offset;
                            const size_t chunk = (remaining > kConsoleWriteChunkUnits)
                                ? kConsoleWriteChunkUnits
                                : remaining;
                            DWORD written = 0u;
                            if (WriteConsoleW(
                                    stdout_handle,
                                    reinterpret_cast<const wchar_t*>(wide_buf.data() + offset),
                                    static_cast<DWORD>(chunk),
                                    &written,
                                    nullptr
                                ) == 0) {
                                break;
                            }
                            offset += chunk;
                        }
                        if (offset == write_count) {
                            return;
                        }
                    }
                }
            } catch (...) {
                // Bellek yetersizliğinde standart UTF-8 fwrite geri dönüşüne (fallback) düşülür.
            }
        }
    }
#endif

    if (len > 0u) {
        std::fwrite(safe_text, 1u, len, stdout);
    }
    if (append_newline) {
        std::fputc('\n', stdout);
    }
    std::fflush(stdout);
}

/**
 * @brief  Sızıntı sayacıyla izlenen null-sonlandırmalı dinamik string tamponu ayırır.
 * @param  length Null-sonlandırıcı hariç karakter bayt uzunluğu.
 * @return Ayrılmış tampon adresi (boost_str_free ile kapatılmalı); hata/taşmada nullptr.
 */
char* AllocateTrackedString(size_t length) noexcept {
    if (length == SIZE_MAX) {
        return nullptr;
    }
    auto* buffer = static_cast<char*>(std::malloc(length + 1u));
    if (buffer == nullptr) {
        return nullptr;
    }
    buffer[length] = '\0';
    g_active_strings.fetch_add(1u, std::memory_order_relaxed);
    return buffer;
}

/**
 * @brief  snprintf dönüş değerini hedef tampon sınırına güvenli biçimde sıkıştırır.
 */
size_t SafeSnprintfLength(int written, size_t buffer_size) noexcept {
    if (written <= 0 || buffer_size == 0u) {
        return 0u;
    }
    const size_t count = static_cast<size_t>(written);
    return (count < buffer_size) ? count : (buffer_size - 1u);
}

} // namespace

/**
 * @brief  Opak Boost sözlük (UTF-8 anahtar-değer eşleme) iç veri yapısı.
 * @note   Sahiplik (ownership): boost_dict_create() ile tahsis edilir, tüm anahtar ve değer
 *         kopyalarının sahibidir; boost_dict_destroy() ile deterministik olarak serbest bırakılır.
 *         İş parçacığı güvenliği (thread-safety): Her sözlük örneği kendi std::mutex kilidiyle
 *         korunur; hızlı O(1) arama için std::unordered_map, deterministik ekleme sırası
 *         (insertion order) için std::vector<std::string> birlikte senkron tutulur.
 */
struct BoostDict {
    /// @brief std::string_view ile sıfır heap tahsisli heterojen arama özetleyicisi.
    struct KeyHash {
        using is_transparent = void;

        size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }

        size_t operator()(const std::string& s) const noexcept {
            return std::hash<std::string_view>{}(s);
        }

        size_t operator()(const char* s) const noexcept {
            return std::hash<std::string_view>{}(s);
        }
    };

    std::mutex mutex;
    std::unordered_map<std::string, std::string, KeyHash, std::equal_to<>> entries;
    std::vector<std::string> key_order;
};

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * 1. Konsol ve Temel Çıktı (UTF-8 Güvenli)
 * ============================================================================ */

/**
 * @brief Windows konsol çıktı ve girdi kod sayfalarını UTF-8 (CP_UTF8) olarak ayarlar.
 */
BOOST_FRAMEWORK_API void boost_runtime_init_utf8(void) {
    try {
#if defined(_WIN32)
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
#endif
    } catch (...) {
        // C-ABI sınırından istisna (exception) sızması engellenir.
    }
}

/**
 * @brief UTF-8 metni satır sonu eklemeden standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_str(const char* text) {
    try {
        const char* safe = (text != nullptr) ? text : "(null)";
        WriteUtf8Stdout(safe, std::strlen(safe), false);
    } catch (...) {
    }
}

/**
 * @brief UTF-8 metni satır sonu ('\n') ekleyerek standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_str(const char* text) {
    try {
        const char* safe = (text != nullptr) ? text : "(null)";
        WriteUtf8Stdout(safe, std::strlen(safe), true);
    } catch (...) {
    }
}

/**
 * @brief 64-bit işaretli tam sayıyı satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_i64(int64_t value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value));
        const size_t safe_len = SafeSnprintfLength(written, sizeof(buf));
        if (safe_len > 0u) {
            WriteUtf8Stdout(buf, safe_len, false);
        }
    } catch (...) {
    }
}

/**
 * @brief 64-bit işaretli tam sayıyı satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_i64(int64_t value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value));
        const size_t safe_len = SafeSnprintfLength(written, sizeof(buf));
        if (safe_len > 0u) {
            WriteUtf8Stdout(buf, safe_len, true);
        }
    } catch (...) {
    }
}

/**
 * @brief 64-bit kayan noktalı sayıyı satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_f64(double value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%.6g", value);
        const size_t safe_len = SafeSnprintfLength(written, sizeof(buf));
        if (safe_len > 0u) {
            WriteUtf8Stdout(buf, safe_len, false);
        }
    } catch (...) {
    }
}

/**
 * @brief 64-bit kayan noktalı sayıyı satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_f64(double value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%.6g", value);
        const size_t safe_len = SafeSnprintfLength(written, sizeof(buf));
        if (safe_len > 0u) {
            WriteUtf8Stdout(buf, safe_len, true);
        }
    } catch (...) {
    }
}

/**
 * @brief Mantıksal değeri ("true"/"false") satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_bool(int32_t value) {
    try {
        const char* lit = (value != 0) ? "true" : "false";
        WriteUtf8Stdout(lit, std::strlen(lit), false);
    } catch (...) {
    }
}

/**
 * @brief Mantıksal değeri ("true"/"false") satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_bool(int32_t value) {
    try {
        const char* lit = (value != 0) ? "true" : "false";
        WriteUtf8Stdout(lit, std::strlen(lit), true);
    } catch (...) {
    }
}

/* ============================================================================
 * 2. Dinamik String Yönetimi ve Tip Dönüşümleri
 * ============================================================================ */

/**
 * @brief Verilen C-string'in izlenen dinamik bir kopyasını üretir.
 */
BOOST_FRAMEWORK_API char* boost_str_copy(const char* src) {
    try {
        const char* safe = (src != nullptr) ? src : "";
        const size_t len = std::strlen(safe);
        char* copy = AllocateTrackedString(len);
        if (copy == nullptr) {
            return nullptr;
        }
        if (len > 0u) {
            std::memcpy(copy, safe, len);
        }
        return copy;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief İki C-string'i birleştirip yeni bir izlenen dinamik string döndürür.
 */
BOOST_FRAMEWORK_API char* boost_str_concat(const char* left, const char* right) {
    try {
        const char* safe_left = (left != nullptr) ? left : "";
        const char* safe_right = (right != nullptr) ? right : "";
        const size_t left_len = std::strlen(safe_left);
        const size_t right_len = std::strlen(safe_right);
        if (left_len > (SIZE_MAX - right_len - 1u)) {
            return nullptr;
        }

        char* combined = AllocateTrackedString(left_len + right_len);
        if (combined == nullptr) {
            return nullptr;
        }
        if (left_len > 0u) {
            std::memcpy(combined, safe_left, left_len);
        }
        if (right_len > 0u) {
            std::memcpy(combined + left_len, safe_right, right_len);
        }
        return combined;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief Null-sonlandırmalı UTF-8 string'in bayt uzunluğunu nullptr güvenli biçimde döndürür.
 */
BOOST_FRAMEWORK_API size_t boost_str_len(const char* text) {
    try {
        return (text != nullptr) ? std::strlen(text) : 0u;
    } catch (...) {
        return 0u;
    }
}

/**
 * @brief İki string'in içerik eşitliğini denetler (eşitse 1, değilse 0).
 */
BOOST_FRAMEWORK_API int32_t boost_str_eq(const char* left, const char* right) {
    try {
        if (left == right) {
            return 1;
        }
        if (left == nullptr || right == nullptr) {
            return 0;
        }
        return (std::strcmp(left, right) == 0) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

/**
 * @brief _frameworkboost.dll tarafından ayrılmış dinamik string belleğini serbest bırakır.
 */
BOOST_FRAMEWORK_API void boost_str_free(char* text) {
    try {
        if (text == nullptr) {
            return;
        }
        // Farklı CRT yığınları (heap) arasında bozulmayı önlemek için serbest bırakma bu DLL içinde yapılır.
        std::free(text);
        g_active_strings.fetch_sub(1u, std::memory_order_relaxed);
    } catch (...) {
    }
}

/**
 * @brief 64-bit tam sayıyı dinamik UTF-8 string'e çevirir.
 */
BOOST_FRAMEWORK_API char* boost_i64_to_str(int64_t value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value));
        if (written < 0) {
            return nullptr;
        }
        return boost_str_copy(buf);
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief 64-bit kayan noktalı sayıyı dinamik UTF-8 string'e çevirir.
 */
BOOST_FRAMEWORK_API char* boost_f64_to_str(double value) {
    try {
        char buf[64]{};
        const int written = std::snprintf(buf, sizeof(buf), "%.6g", value);
        if (written < 0) {
            return nullptr;
        }
        return boost_str_copy(buf);
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief Mantıksal değeri ("true"/"false") dinamik UTF-8 string'e çevirir.
 */
BOOST_FRAMEWORK_API char* boost_bool_to_str(int32_t value) {
    try {
        return boost_str_copy(value != 0 ? "true" : "false");
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief Henüz serbest bırakılmamış aktif framework string sayısını döndürür.
 */
BOOST_FRAMEWORK_API uint64_t boost_framework_active_strings(void) {
    try {
        return g_active_strings.load(std::memory_order_relaxed);
    } catch (...) {
        return 0u;
    }
}

/* ============================================================================
 * 3. Çalışma Zamanı UI Metin Durumu ve Olay (Event) Kayıt Köprüsü
 * ============================================================================ */

/**
 * @brief  Belirtilen UI bileşen kimliğine (widget_id) UTF-8 metin değeri atar veya günceller.
 * @param  widget_id Bileşenin benzersiz UTF-8 kimliği (nullptr/boş olamaz).
 * @param  text      Atanacak UTF-8 metin (nullptr ise boş string "" olarak saklanır).
 * @return Başarıda 0; geçersiz argümanda -1, bellek/iç hatada -4 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_set_ui_text(const char* widget_id, const char* text) {
    try {
        if (widget_id == nullptr || widget_id[0] == '\0') {
            return kRuntimeErrInvalidArg;
        }
        const char* safe_text = (text != nullptr) ? text : "";

        RuntimeUiState& state = GetRuntimeUiState();
        std::lock_guard<std::mutex> lock(state.mutex);

        // Mevcut bileşen güncellemesinde mevcut std::string kapasitesi korunarak gereksiz heap tahsisi önlenir.
        const auto it = state.ui_texts.find(std::string_view(widget_id));
        if (it != state.ui_texts.end()) {
            it->second.assign(safe_text);
        } else {
            state.ui_texts.emplace(std::string(widget_id), std::string(safe_text));
        }
        return kRuntimeOk;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Belirtilen UI bileşeninin kayıtlı UTF-8 metin değerini çıkış tamponuna kopyalar.
 * @param  widget_id Sorgulanacak bileşen kimliği (nullptr/boş olamaz).
 * @param  out_buf   Null-sonlandırmalı UTF-8 sonucun yazılacağı hedef tampon.
 * @param  out_cap   Hedef tampon kapasitesi (bayt; '\0' dahil, > 0 olmalıdır).
 * @return Başarıda 0; geçersiz argümanda -1, bileşen yoksa -2, tampon küçükse -3, iç hatada -4 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_get_ui_text(
    const char* widget_id,
    char* out_buf,
    size_t out_cap
) {
    try {
        if (out_buf != nullptr && out_cap > 0u) {
            // Hata yolunda çağıranın başlatılmamış bellek okumasını önlemek için tampon güvenle sıfırlanır.
            out_buf[0] = '\0';
        }
        if (widget_id == nullptr || widget_id[0] == '\0' || out_buf == nullptr || out_cap == 0u) {
            return kRuntimeErrInvalidArg;
        }

        RuntimeUiState& state = GetRuntimeUiState();
        std::lock_guard<std::mutex> lock(state.mutex);

        // Heterojen std::string_view araması okuma yolunda sıfır heap tahsisi (zero-allocation) sağlar.
        const auto it = state.ui_texts.find(std::string_view(widget_id));
        if (it == state.ui_texts.end()) {
            return kRuntimeErrNotFound;
        }

        const std::string& stored = it->second;
        // Null-sonlandırıcı dahil kapasite denetimi taşmasız (>= out_cap) yapılır.
        if (stored.size() >= out_cap) {
            return kRuntimeErrBufferTooSmall;
        }

        if (!stored.empty()) {
            std::memcpy(out_buf, stored.data(), stored.size());
        }
        out_buf[stored.size()] = '\0';
        return kRuntimeOk;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Bir UI bileşeni ve olay adı ("press", "click", "change" vb.) için geri çağırım kaydeder.
 * @param  widget_id  Hedef bileşen kimliği (nullptr/boş olamaz).
 * @param  event_name Olay adı (nullptr/boş olamaz).
 * @param  cb         Olay tetiklendiğinde çağrılacak C-ABI fonksiyon işaretçisi (nullptr olamaz).
 * @return Başarıda 0; geçersiz argümanda -1, bellek/iç hatada -4 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_register_event(
    const char* widget_id,
    const char* event_name,
    BoostEventCallback cb
) {
    try {
        if (widget_id == nullptr || widget_id[0] == '\0' ||
            event_name == nullptr || event_name[0] == '\0' ||
            cb == nullptr) {
            return kRuntimeErrInvalidArg;
        }

        RuntimeUiState& state = GetRuntimeUiState();
        std::lock_guard<std::mutex> lock(state.mutex);

        const auto it = state.event_listeners.find(EventKeyView{widget_id, event_name});
        if (it != state.event_listeners.end()) {
            it->second.push_back(cb);
        } else {
            std::vector<BoostEventCallback> list;
            list.reserve(2u);
            list.push_back(cb);
            state.event_listeners.emplace(
                EventKey{std::string(widget_id), std::string(event_name)},
                std::move(list)
            );
        }
        return kRuntimeOk;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Belirtilen bileşen ve olay adına kayıtlı tüm geri çağırımları kayıt sırasıyla tetikler.
 * @param  widget_id  Hedef bileşen kimliği (nullptr/boş olamaz).
 * @param  event_name Tetiklenecek olay adı (nullptr/boş olamaz).
 * @return Çalıştırılan geri çağırım sayısı (kayıt yoksa 0); geçersiz argümanda -1, iç hatada -4 döner.
 * @note   Kilitlenme (deadlock) oluşmadan geri çağırım içinden set_ui_text / trigger_event /
 *         clear_events çağrılabilmesi için dinleyici listesi kilit altında kopyalanır ve
 *         çağrılar kilit serbest bırakıldıktan sonra yapılır.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_trigger_event(
    const char* widget_id,
    const char* event_name
) {
    try {
        if (widget_id == nullptr || widget_id[0] == '\0' ||
            event_name == nullptr || event_name[0] == '\0') {
            return kRuntimeErrInvalidArg;
        }

        BoostEventCallback inline_snapshot[kInlineCallbackSnapshotCap]{};
        size_t inline_count = 0u;
        std::vector<BoostEventCallback> overflow_snapshot;

        {
            RuntimeUiState& state = GetRuntimeUiState();
            std::lock_guard<std::mutex> lock(state.mutex);

            const auto it = state.event_listeners.find(EventKeyView{widget_id, event_name});
            if (it == state.event_listeners.end() || it->second.empty()) {
                return 0;
            }

            const std::vector<BoostEventCallback>& listeners = it->second;
            if (listeners.size() <= kInlineCallbackSnapshotCap) {
                // Yaygın GUI olay akışında (<= 8 dinleyici) sıfır heap tahsisiyle yığına kopyalanır.
                inline_count = listeners.size();
                for (size_t i = 0u; i < inline_count; ++i) {
                    inline_snapshot[i] = listeners[i];
                }
            } else {
                overflow_snapshot = listeners;
            }
        }

        // Kilit artık serbesttir; geri çağırımlar güvenle UI metni güncelleyebilir veya zincir olay tetikleyebilir.
        const BoostEventCallback* callbacks = (inline_count > 0u) ? inline_snapshot : overflow_snapshot.data();
        const size_t callback_count = (inline_count > 0u) ? inline_count : overflow_snapshot.size();

        int32_t triggered = 0;
        for (size_t i = 0u; i < callback_count; ++i) {
            const BoostEventCallback cb = callbacks[i];
            if (cb == nullptr) {
                continue;
            }
            try {
                cb();
            } catch (...) {
                // Kullanıcı olay işleyicisindeki istisna DLL sınırından sızmaz ve kalan dinleyiciler korunur.
            }
            if (triggered < INT32_MAX) {
                ++triggered;
            }
        }
        return triggered;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Çalışma zamanındaki tüm kayıtlı olay dinleyicilerini ve UI metin durumlarını temizler.
 * @note   Sahne değişiminde veya süreç kapanışında hayalet olay (stale event) ve gereksiz
 *         bellek tutulumunu önlemek için tüm kayıtlar boşaltılır ve aşırı büyümüş kovalar daraltılır.
 */
BOOST_FRAMEWORK_API void boost_runtime_clear_events(void) {
    try {
        RuntimeUiState& state = GetRuntimeUiState();
        std::lock_guard<std::mutex> lock(state.mutex);

        state.ui_texts.clear();
        state.event_listeners.clear();

        if (state.ui_texts.bucket_count() > kMaxRetainedBuckets) {
            state.ui_texts.rehash(0u);
        }
        if (state.event_listeners.bucket_count() > kMaxRetainedBuckets) {
            state.event_listeners.rehash(0u);
        }
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

/* ============================================================================
 * 4. Zaman Ölçümü ve Animasyon Yardımcıları
 * ============================================================================ */

/**
 * @brief  Çağıran iş parçacığını (thread) belirtilen milisaniye kadar uyutur.
 * @param  ms Bekleme süresi (milisaniye). Sıfır veya negatif değerlerde beklemeden döner.
 * @note   Windows Sleep(DWORD) 0xFFFFFFFF (INFINITE) değerinde sonsuz beklemeye gireceği için
 *         büyük 64-bit süreler güvenli dilimler (chunk) halinde uyutulur.
 */
BOOST_FRAMEWORK_API void boost_runtime_sleep_ms(int64_t ms) {
    try {
        if (ms <= 0) {
            return;
        }
#if defined(_WIN32)
        // DWORD üst sınırı olan INFINITE (0xFFFFFFFF) değerinden kaçınmak için 0x7FFFFFFF dilimi seçilir.
        constexpr int64_t kMaxWin32SleepChunkMs = 0x7FFFFFFFll;
        int64_t remaining = ms;
        while (remaining > 0) {
            const int64_t chunk = (remaining > kMaxWin32SleepChunkMs)
                ? kMaxWin32SleepChunkMs
                : remaining;
            Sleep(static_cast<DWORD>(chunk));
            remaining -= chunk;
        }
#else
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
    } catch (...) {
        // C-ABI sınırından istisna (exception) sızması engellenir.
    }
}

/**
 * @brief  Monotonik yüksek çözünürlüklü saatten milisaniye cinsinden zaman damgası döndürür.
 * @return Sistem saati geri alınsa dahi azalmayan (monotonic) milisaniye değeri.
 * @note   Windows'ta QueryPerformanceCounter / QueryPerformanceFrequency kullanılır;
 *         uzun çalışma sürelerinde (ticks * 1000) taşmasını önlemek için tam saniye ve
 *         kalan tik (remainder) ayrıştırılarak hesaplanır.
 */
BOOST_FRAMEWORK_API int64_t boost_runtime_time_ms(void) {
    try {
#if defined(_WIN32)
        // QPC frekansı sistem açılışında sabittir; tek seferlik önbellekleme çağrı maliyetini düşürür.
        static const int64_t kQpcFrequency = []() noexcept -> int64_t {
            LARGE_INTEGER freq{};
            if (QueryPerformanceFrequency(&freq) != 0 && freq.QuadPart > 0) {
                return static_cast<int64_t>(freq.QuadPart);
            }
            return 0;
        }();

        if (kQpcFrequency > 0) {
            LARGE_INTEGER counter{};
            if (QueryPerformanceCounter(&counter) != 0) {
                const int64_t ticks = static_cast<int64_t>(counter.QuadPart);
                const int64_t whole_seconds = ticks / kQpcFrequency;
                const int64_t rem_ticks = ticks % kQpcFrequency;
                return (whole_seconds * 1000ll) + ((rem_ticks * 1000ll) / kQpcFrequency);
            }
        }
#endif
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now).count()
        );
    } catch (...) {
        return 0;
    }
}

/* ============================================================================
 * 5. Sözlük (Dictionary / Map) C-ABI Arayüzü
 * ============================================================================ */

/**
 * @brief  Yeni ve boş bir UTF-8 anahtar-değer sözlüğü oluşturur.
 * @return Geçerli BoostDictHandle; bellek yetersizliğinde nullptr döner.
 */
BOOST_FRAMEWORK_API BoostDictHandle boost_dict_create(void) {
    try {
        auto* dict = new (std::nothrow) BoostDict();
        if (dict == nullptr) {
            return nullptr;
        }
        g_active_dicts.fetch_add(1u, std::memory_order_relaxed);
        return dict;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief  Sözlüğü ve barındırdığı tüm anahtar/değer kopyalarını deterministik olarak serbest bırakır.
 * @param  dict Serbest bırakılacak sözlük tutamacı (nullptr geçilirse güvenli biçimde yoksayılır).
 */
BOOST_FRAMEWORK_API void boost_dict_destroy(BoostDictHandle dict) {
    try {
        if (dict == nullptr) {
            return;
        }
        // Farklı CRT yığınları (heap) arasında bozulmayı önlemek için silme işlemi bu DLL içinde yapılır.
        delete dict;
        g_active_dicts.fetch_sub(1u, std::memory_order_relaxed);
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

/**
 * @brief  Sözlüğe UTF-8 anahtar-değer çifti ekler veya mevcut anahtarın değerini günceller.
 * @param  dict  Hedef sözlük tutamacı (nullptr olamaz).
 * @param  key   Null-sonlandırmalı UTF-8 anahtar (nullptr olamaz).
 * @param  value Null-sonlandırmalı UTF-8 değer (nullptr ise boş string "" olarak saklanır).
 * @return Başarıda 0; geçersiz argümanda -1, bellek/iç hatada -4 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_set(
    BoostDictHandle dict,
    const char* key,
    const char* value
) {
    try {
        if (dict == nullptr || key == nullptr) {
            return kRuntimeErrInvalidArg;
        }
        const char* safe_value = (value != nullptr) ? value : "";

        std::lock_guard<std::mutex> lock(dict->mutex);

        // Mevcut anahtar güncellemesinde std::string kapasitesi yeniden kullanılır ve ekleme sırası korunur.
        const auto it = dict->entries.find(std::string_view(key));
        if (it != dict->entries.end()) {
            it->second.assign(safe_value);
            return kRuntimeOk;
        }

        // Güçlü istisna güvenliği (strong exception safety): key_order önce reserve edilir,
        // böylece emplace sonrası push_back(move) bellek hatası olmadan iki yapıyı senkron tutar.
        std::string key_copy(key);
        std::string val_copy(safe_value);
        dict->key_order.reserve(dict->key_order.size() + 1u);
        auto [inserted_it, inserted] = dict->entries.emplace(key_copy, std::move(val_copy));
        static_cast<void>(inserted_it);
        if (inserted) {
            dict->key_order.push_back(std::move(key_copy));
        }
        return kRuntimeOk;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Belirtilen anahtara karşılık gelen UTF-8 değerin kararlı C-string adresini döndürür.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Sorgulanacak UTF-8 anahtar.
 * @return Anahtar varsa sözlük içindeki std::string düğümüne ait null-sonlandırmalı C-string;
 *         anahtar yoksa veya argüman geçersizse boş string literal "".
 */
BOOST_FRAMEWORK_API const char* boost_dict_get(
    BoostDictHandle dict,
    const char* key
) {
    try {
        if (dict == nullptr || key == nullptr) {
            return "";
        }

        std::lock_guard<std::mutex> lock(dict->mutex);

        // Heterojen std::string_view araması okuma yolunda sıfır heap tahsisi (zero-allocation) sağlar.
        const auto it = dict->entries.find(std::string_view(key));
        if (it == dict->entries.end()) {
            return "";
        }
        return it->second.c_str();
    } catch (...) {
        return "";
    }
}

/**
 * @brief  Belirtilen anahtarın sözlükte bulunup bulunmadığını denetler.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Sorgulanacak UTF-8 anahtar.
 * @return Anahtar mevcutsa 1, değilse veya argüman geçersizse 0.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_has(
    BoostDictHandle dict,
    const char* key
) {
    try {
        if (dict == nullptr || key == nullptr) {
            return 0;
        }

        std::lock_guard<std::mutex> lock(dict->mutex);
        return (dict->entries.find(std::string_view(key)) != dict->entries.end()) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

/**
 * @brief  Belirtilen anahtarı ve ilişkili değerini sözlükten kaldırır.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Silinecek UTF-8 anahtar.
 * @return Anahtar bulunup silindiyse 1, bulunamadıysa 0, geçersiz argümanda -1, iç hatada -4 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_remove(
    BoostDictHandle dict,
    const char* key
) {
    try {
        if (dict == nullptr || key == nullptr) {
            return kRuntimeErrInvalidArg;
        }

        std::lock_guard<std::mutex> lock(dict->mutex);

        const std::string_view key_view(key);
        const auto it = dict->entries.find(key_view);
        if (it == dict->entries.end()) {
            return 0;
        }

        dict->entries.erase(it);
        const auto order_it = std::find(dict->key_order.begin(), dict->key_order.end(), key_view);
        if (order_it != dict->key_order.end()) {
            dict->key_order.erase(order_it);
        }
        return 1;
    } catch (...) {
        return kRuntimeErrInternal;
    }
}

/**
 * @brief  Sözlükteki toplam anahtar-değer çifti sayısını döndürür.
 * @param  dict Hedef sözlük tutamacı (nullptr ise 0 döner).
 * @return Kayıtlı öğe sayısı.
 */
BOOST_FRAMEWORK_API size_t boost_dict_count(BoostDictHandle dict) {
    try {
        if (dict == nullptr) {
            return 0u;
        }

        std::lock_guard<std::mutex> lock(dict->mutex);
        return dict->entries.size();
    } catch (...) {
        return 0u;
    }
}

/**
 * @brief  Sözlükteki anahtarlara ekleme sırasıyla (0 .. boost_dict_count(dict) - 1) erişir.
 * @param  dict  Hedef sözlük tutamacı.
 * @param  index Sıfır tabanlı anahtar indeksi.
 * @return Geçerli indekste salt-okunur UTF-8 anahtar işaretçisi; sınır dışı veya geçersiz
 *         tutamaçta nullptr.
 */
BOOST_FRAMEWORK_API const char* boost_dict_key_at(
    BoostDictHandle dict,
    size_t index
) {
    try {
        if (dict == nullptr) {
            return nullptr;
        }

        std::lock_guard<std::mutex> lock(dict->mutex);
        if (index >= dict->key_order.size()) {
            return nullptr;
        }
        return dict->key_order[index].c_str();
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief  Henüz boost_dict_destroy() ile kapatılmamış aktif sözlük sayısını döndürür.
 * @return Süreç genelindeki canlı BoostDict örneği sayısı (sızıntı doğrulama testleri için).
 */
BOOST_FRAMEWORK_API uint64_t boost_dict_active_count(void) {
    try {
        return g_active_dicts.load(std::memory_order_relaxed);
    } catch (...) {
        return 0u;
    }
}

BOOST_EXTERN_C_END
