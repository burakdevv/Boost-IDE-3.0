/**
 * @file    vm_native_exec.hpp
 * @module  Boost.Runtime.MainVM (boostmain.dll)
 * @purpose `BOOSTBIB2` ikili kapsayıcı ayrıştırma/bütünlük doğrulama (`boost_crc64` +
 *          Zero-Unit `'0'`/`'1'` denetimi) ile sıfır `cl.exe` bağımlılıklı yerel Boost
 *          (.bst) yürütme motorunun (`BoostNativeVm`) iç C++20 arayüzünü tanımlar.
 *          Bağımlılıklar: boost_framework.h, C++20 standart kütüphanesi.
 */
#pragma once

#include "boost_framework.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace boost_vm {

/**
 * @brief Animasyon özellik türü sabitleri (`boost_hybrid_queue_anim` ile ortak sözleşme).
 */
constexpr int32_t kAnimPropAt   = 0;
constexpr int32_t kAnimPropSize = 1;
constexpr int32_t kAnimPropFill = 2;

/**
 * @struct Bib2Package
 * @brief  Doğrulanmış bir `BOOSTBIB2` ikili paketinden çözümlenen yürütme verileri.
 *         Sahiplik: Tüm metin alanları değer tipidir (`std::string`), dış işaretçi barındırmaz.
 */
struct Bib2Package {
    uint32_t    version            = 0u;
    uint32_t    is_gui             = 0u;
    uint32_t    zero_unit_bits     = 0u;
    uint32_t    machine_code_bytes = 0u;
    uint64_t    crc64_stored       = 0ull;
    uint64_t    crc64_computed     = 0ull;
    std::string bst_source;
    std::string bsd_source;
};

/**
 * @struct VmValue
 * @brief  Boost yerel yorumlayıcısının dinamik çalışma zamanı değer temsili.
 *         Sözlük tutamaçları (`BoostDictHandle`) VM'nin merkezi RAII listesine aittir.
 */
struct VmValue {
    enum class Kind : uint8_t {
        Number = 0,
        Bool   = 1,
        String = 2,
        Dict   = 3
    };

    Kind            kind     = Kind::Number;
    double          num_val  = 0.0;
    bool            bool_val = false;
    std::string     str_val;
    BoostDictHandle dict_val = nullptr;

    static VmValue MakeNumber(double v) noexcept;
    static VmValue MakeBool(bool v) noexcept;
    static VmValue MakeString(std::string s);
    static VmValue MakeDict(BoostDictHandle h) noexcept;

    [[nodiscard]] bool        AsBool() const noexcept;
    [[nodiscard]] double      AsNumber() const noexcept;
    [[nodiscard]] std::string AsString() const;
};

/**
 * @struct VmFunctionDef
 * @brief  Kullanıcı tanımlı `task` fonksiyonunun parametre listesi ve gövde satır aralığı.
 */
struct VmFunctionDef {
    std::string              name;
    std::vector<std::string> params;
    bool                     is_inline_expr = false;
    std::string              inline_expr;
    size_t                   body_start = 0u;
    size_t                   body_end   = 0u;
};

/**
 * @struct VmEventHandlerDef
 * @brief  `on <widget>.<event> ... end` olay işleyicisinin satır aralığı kaydı.
 */
struct VmEventHandlerDef {
    std::string widget_name;
    std::string event_name;
    size_t      body_start = 0u;
    size_t      body_end   = 0u;
};

/**
 * @class  BoostNativeVm
 * @brief  Gömülü Boost (.bst) kaynak kodunu sıfır dış derleyiciyle doğrudan yürüten
 *         yerel yorumlayıcı ve olay (event) dağıtıcısı.
 *         Sahiplik: Çalışma sırasında oluşturulan tüm `BoostDictHandle` nesnelerinin
 *         sahibidir ve yıkıcıda (`~BoostNativeVm`) deterministik olarak serbest bırakır.
 *         Thread-safety: Tek iş parçacıklı (UI/ana yürütme iş parçacığı) kullanım içindir.
 */
class BoostNativeVm {
public:
    explicit BoostNativeVm(int32_t self_test_mode) noexcept;
    ~BoostNativeVm() noexcept;

    BoostNativeVm(const BoostNativeVm&)            = delete;
    BoostNativeVm& operator=(const BoostNativeVm&) = delete;

    /**
     * @brief  Verilen `.bst` kaynak kodunu ayrıştırır, `task` ve `on` bloklarını indeksler
     *         ve tüm üst düzey (top-level) deyimleri yürütür.
     * @param  bst_source UTF-8 Boost kaynak kodu.
     * @return Başarıda 0; sözdizimi/yürütme hatasında negatif kod.
     */
    int32_t LoadAndExecuteTopLevel(std::string_view bst_source);

    /**
     * @brief  GUI penceresinden gelen widget olayını (`press` / `click`) ilgili `on` bloğuna iletir.
     * @param  widget_id  Olayı tetikleyen bileşen adı.
     * @param  event_name Olay türü ("press" vb.).
     */
    void DispatchEvent(std::string_view widget_id, std::string_view event_name);

    /**
     * @brief  Self-test modu aktif mi sorgular.
     */
    [[nodiscard]] int32_t SelfTestMode() const noexcept { return m_self_test_mode; }

private:
    struct ScopeFrame {
        std::unordered_map<std::string, VmValue> vars;
        std::unordered_set<std::string>          locked;
    };

    enum class FlowSignal : uint8_t {
        None     = 0,
        Return   = 1,
        Break    = 2,
        Continue = 3
    };

    struct ExecResult {
        FlowSignal signal = FlowSignal::None;
        VmValue    value;
    };

    int32_t                                           m_self_test_mode = 0;
    uint32_t                                          m_call_depth     = 0u;
    std::vector<std::string>                          m_lines;
    std::vector<ScopeFrame>                           m_scopes;
    std::unordered_map<std::string, VmFunctionDef>    m_functions;
    std::vector<VmEventHandlerDef>                    m_event_handlers;
    std::vector<BoostDictHandle>                      m_owned_dicts;
    std::unordered_set<std::string>                   m_active_packages;

    void            RegisterActivePackage(std::string_view pkg_name);
    BoostDictHandle CreateOwnedDict();
    bool            LookupVar(const std::string& name, VmValue& out_val) const;
    void            DefineVar(const std::string& name, VmValue val, bool is_locked);
    void            AssignVar(const std::string& name, VmValue val);

    size_t          FindMatchingEnd(size_t start_line, size_t limit_line) const;
    ExecResult      ExecuteBlock(size_t start_line, size_t end_line);
    ExecResult      ExecuteStatement(size_t& line_idx, size_t limit_line);

    VmValue         EvalExpr(std::string_view expr_text);
    VmValue         InvokeFunction(const std::string& name, const std::vector<VmValue>& args);

    friend class ExprParser;
};

/**
 * @brief  Bellekteki `BOOSTBIB2` ikili tamponunu ayrıştırır, Zero-Unit `'0'`/`'1'`
 *         bloğunu ve `boost_crc64` bütünlüğünü sıkı biçimde doğrular.
 * @param  bib_data Girdi ikili tamponu.
 * @param  bib_size Girdi boyutu (bayt).
 * @param  out_pkg  Doğrulanan paket bilgilerinin yazılacağı hedef yapı.
 * @return Başarıda 0; tahrif edilmiş veya geçersiz pakette -2; null/boş argümanda -1.
 */
int32_t ParseAndVerifyBib2(
    const uint8_t* bib_data,
    size_t         bib_size,
    Bib2Package&   out_pkg);

/**
 * @brief  Doğrulanmış bellekteki `.bib` paketini (`BOOSTBIB2`) tam yerel olarak yürütür.
 *         GUI paketi ise önce açılış deyimlerini çalıştırır, sonra hibrit GUI penceresini açar.
 * @param  bib_data       `.bib` ikili verisi.
 * @param  bib_size       `.bib` boyutu (bayt).
 * @param  self_test_mode 0 = normal, 1 = otomatik doğrulama.
 * @return Başarıda 0; bütünlük hatasında -2; diğer hatalarda sıfırdan farklı kod.
 */
int32_t RunBibMemoryInternal(
    const uint8_t* bib_data,
    size_t         bib_size,
    int32_t        self_test_mode);

} // namespace boost_vm
