/**
 * @file    vm_native_exec.cpp
 * @module  Boost.Runtime.MainVM (boostmain.dll)
 * @purpose `BOOSTBIB2` ikili paket doğrulayıcısını (`boost_crc64` + Zero-Unit `'0'`/`'1'`)
 *          ve sıfır `cl.exe` bağımlılıklı tam yerel Boost (.bst) yürütme motorunu
 *          gerçekleştirir: değişken/sabit, gerçek `boost_dict_*` sözlükleri, özyinelemeli
 *          `task` fonksiyonları, `when/otherwise/repeat/keep` kontrol akışı, tam öncelikli
 *          ifade ayrıştırıcısı, `show`/`wait`/`animate`/`<widget>.text`/`on <w>.press`
 *          komutları ve `boost45_eval_builtin` stdlib çağrı köprüsü.
 *          Bağımlılıklar: vm_native_exec.hpp, boost_main45.h, boost_bcfmlzu.h,
 *                         boost_framework.h, boost_win_hybrid.h, C++20 STL.
 */

#include "vm_native_exec.hpp"

#include "boost_bcfmlzu.h"
#include "boost_framework.h"
#include "boost_main45.h"
#include "boost_win_hybrid.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace boost_vm {

namespace {

// =============================================================================
// 1. Güvenlik Limitleri ve Yardımcı Metin/Bayt Araçları
// =============================================================================

/// @brief Özyinelemeli fonksiyon çağrılarında yığın taşmasını (stack overflow) önleyen sınır.
constexpr uint32_t kMaxCallDepth = 128u;

/// @brief `keep` döngüsünde sonsuz kilitlenmeyi önleyen iterasyon üst sınırı.
constexpr uint64_t kMaxKeepIterations = 1000000ull;

/// @brief `self_test_mode` içindeki `wait` çağrılarının üst sınırı (milisaniye).
constexpr int64_t kSelfTestMaxWaitMs = 10;

/// @brief Küçük-uçlu (little-endian) 32-bit tam sayı okur.
uint32_t ReadU32Le(const uint8_t* ptr) noexcept {
    return static_cast<uint32_t>(ptr[0]) |
           (static_cast<uint32_t>(ptr[1]) << 8u) |
           (static_cast<uint32_t>(ptr[2]) << 16u) |
           (static_cast<uint32_t>(ptr[3]) << 24u);
}

/// @brief Küçük-uçlu (little-endian) 64-bit tam sayı okur.
uint64_t ReadU64Le(const uint8_t* ptr) noexcept {
    uint64_t out = 0ull;
    for (uint32_t i = 0u; i < 8u; ++i) {
        out |= (static_cast<uint64_t>(ptr[i]) << (i * 8u));
    }
    return out;
}

/// @brief Baştaki ve sondaki boşluk karakterlerini temizler.
std::string_view TrimView(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())) != 0) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())) != 0) {
        sv.remove_suffix(1u);
    }
    return sv;
}

/// @brief Karakterin Boost tanımlayıcı başlangıcı olup olmadığını denetler.
bool IsIdentStart(char ch) noexcept {
    const unsigned char u = static_cast<unsigned char>(ch);
    return (std::isalpha(u) != 0) || ch == '_' || u >= 0x80u;
}

/// @brief Karakterin Boost tanımlayıcı devamı olup olmadığını denetler.
bool IsIdentCont(char ch) noexcept {
    const unsigned char u = static_cast<unsigned char>(ch);
    return (std::isalnum(u) != 0) || ch == '_' || u >= 0x80u;
}

/// @brief Bir satırda tırnak dışındaki `//` ve `#` yorumlarını (renk `#RRGGBB` hariç) temizler.
std::string StripLineComment(std::string_view raw) {
    bool in_double = false;
    bool in_single = false;
    for (size_t i = 0u; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '\\' && (in_double || in_single) && i + 1u < raw.size()) {
            ++i;
            continue;
        }
        if (c == '"' && !in_single) {
            in_double = !in_double;
            continue;
        }
        if (c == '\'' && !in_double) {
            in_single = !in_single;
            continue;
        }
        if (!in_double && !in_single) {
            if (c == '/' && i + 1u < raw.size() && raw[i + 1u] == '/') {
                return std::string(TrimView(raw.substr(0u, i)));
            }
            if (c == '#') {
                // `#RRGGBB` hex renk literalini yorum olarak kesmemek için 6 hex hane kontrolü yapılır.
                bool is_hex_color = false;
                if (i + 7u <= raw.size()) {
                    is_hex_color = true;
                    for (size_t k = 1u; k <= 6u; ++k) {
                        if (std::isxdigit(static_cast<unsigned char>(raw[i + k])) == 0) {
                            is_hex_color = false;
                            break;
                        }
                    }
                    if (is_hex_color && i + 7u < raw.size() && IsIdentCont(raw[i + 7u])) {
                        is_hex_color = false;
                    }
                }
                if (!is_hex_color) {
                    return std::string(TrimView(raw.substr(0u, i)));
                }
            }
        }
    }
    return std::string(TrimView(raw));
}

/// @brief Metnin belirli bir anahtar kelimeyle (sonrasında tanımlayıcı devamı olmadan) başlayıp başlamadığını denetler.
bool StartsWithKeyword(std::string_view line, std::string_view kw) noexcept {
    if (line.size() < kw.size()) {
        return false;
    }
    if (line.substr(0u, kw.size()) != kw) {
        return false;
    }
    if (line.size() == kw.size()) {
        return true;
    }
    return !IsIdentCont(line[kw.size()]);
}

/// @brief Tırnak ve parantez derinliğine saygılı olarak üst düzey virgülle ayrılmış argümanları böler.
std::vector<std::string> SplitTopLevel(std::string_view text, char sep) {
    std::vector<std::string> parts;
    int32_t paren_depth   = 0;
    int32_t bracket_depth = 0;
    int32_t brace_depth   = 0;
    bool    in_double     = false;
    bool    in_single     = false;
    size_t  start         = 0u;

    for (size_t i = 0u; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' && (in_double || in_single) && i + 1u < text.size()) {
            ++i;
            continue;
        }
        if (c == '"' && !in_single) {
            in_double = !in_double;
            continue;
        }
        if (c == '\'' && !in_double) {
            in_single = !in_single;
            continue;
        }
        if (in_double || in_single) {
            continue;
        }
        if (c == '(') {
            ++paren_depth;
        } else if (c == ')') {
            --paren_depth;
        } else if (c == '[') {
            ++bracket_depth;
        } else if (c == ']') {
            --bracket_depth;
        } else if (c == '{') {
            ++brace_depth;
        } else if (c == '}') {
            --brace_depth;
        } else if (c == sep && paren_depth == 0 && bracket_depth == 0 && brace_depth == 0) {
            parts.emplace_back(TrimView(text.substr(start, i - start)));
            start = i + 1u;
        }
    }

    const std::string_view tail = TrimView(text.substr(start));
    if (!tail.empty() || !parts.empty()) {
        parts.emplace_back(tail);
    }
    return parts;
}

/// @brief Üst düzey (parantez/tırnak dışı) ilk karakter veya iki karakterli ayırıcıyı bulur.
size_t FindTopLevelToken(std::string_view text, std::string_view needle) noexcept {
    int32_t paren_depth   = 0;
    int32_t bracket_depth = 0;
    int32_t brace_depth   = 0;
    bool    in_double     = false;
    bool    in_single     = false;

    for (size_t i = 0u; i + needle.size() <= text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' && (in_double || in_single) && i + 1u < text.size()) {
            ++i;
            continue;
        }
        if (c == '"' && !in_single) {
            in_double = !in_double;
            continue;
        }
        if (c == '\'' && !in_double) {
            in_single = !in_single;
            continue;
        }
        if (in_double || in_single) {
            continue;
        }
        if (c == '(') {
            ++paren_depth;
        } else if (c == ')') {
            --paren_depth;
        } else if (c == '[') {
            ++bracket_depth;
        } else if (c == ']') {
            --bracket_depth;
        } else if (c == '{') {
            ++brace_depth;
        } else if (c == '}') {
            --brace_depth;
        } else if (paren_depth == 0 && bracket_depth == 0 && brace_depth == 0) {
            if (text.substr(i, needle.size()) == needle) {
                return i;
            }
        }
    }
    return std::string_view::npos;
}

/// @brief Hex renk dizesini (`#RRGGBB` veya `0xRRGGBB`) `uint32_t` RGB değerine çevirir.
uint32_t ParseHexColor(std::string_view text) noexcept {
    text = TrimView(text);
    if (!text.empty() && text.front() == '#') {
        text.remove_prefix(1u);
    } else if (text.size() >= 2u && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text.remove_prefix(2u);
    }
    uint32_t rgb = 0u;
    for (char c : text) {
        uint32_t digit = 0u;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint32_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint32_t>(10 + (c - 'A'));
        } else {
            break;
        }
        rgb = (rgb << 4u) | digit;
    }
    return rgb & 0x00FFFFFFu;
}

/// @brief Sayının tam sayı olarak kayıpsız temsil edilip edilemeyeceğini denetler.
bool IsExactInteger(double v) noexcept {
    if (!std::isfinite(v)) {
        return false;
    }
    constexpr double kMaxSafe = 9007199254740992.0; // 2^53
    return std::fabs(v) <= kMaxSafe && std::floor(v) == v;
}

/// @brief Zero-Unit bit akışının yalnızca `'0'` ve `'1'` baytlarından oluştuğunu doğrular.
bool ValidateZeroUnitBits(const uint8_t* data, size_t len) noexcept {
    for (size_t i = 0u; i < len; ++i) {
        if (data[i] != static_cast<uint8_t>('0') && data[i] != static_cast<uint8_t>('1')) {
            return false;
        }
    }
    return true;
}

/// @brief GUI penceresinden gelen C-ABI olaylarını ilgili `BoostNativeVm` örneğine yönlendirir.
void DispatchGuiEventBridge(const char* widget_id, const char* event_name, void* user_ctx) {
    if (user_ctx == nullptr || widget_id == nullptr || event_name == nullptr) {
        return;
    }
    try {
        auto* vm = static_cast<BoostNativeVm*>(user_ctx);
        vm->DispatchEvent(widget_id, event_name);
    } catch (...) {
        // C-ABI callback sınırından C++ exception asla sızmaz.
    }
}

} // namespace

// =============================================================================
// 2. VmValue Uygulaması
// =============================================================================

VmValue VmValue::MakeNumber(double v) noexcept {
    VmValue out;
    out.kind    = Kind::Number;
    out.num_val = v;
    return out;
}

VmValue VmValue::MakeBool(bool v) noexcept {
    VmValue out;
    out.kind     = Kind::Bool;
    out.bool_val = v;
    out.num_val  = v ? 1.0 : 0.0;
    return out;
}

VmValue VmValue::MakeString(std::string s) {
    VmValue out;
    out.kind    = Kind::String;
    out.str_val = std::move(s);
    return out;
}

VmValue VmValue::MakeDict(BoostDictHandle h) noexcept {
    VmValue out;
    out.kind     = Kind::Dict;
    out.dict_val = h;
    return out;
}

bool VmValue::AsBool() const noexcept {
    switch (kind) {
        case Kind::Bool:   return bool_val;
        case Kind::Number: return num_val != 0.0;
        case Kind::String: return !str_val.empty();
        case Kind::Dict:   return dict_val != nullptr && boost_dict_count(dict_val) > 0u;
    }
    return false;
}

double VmValue::AsNumber() const noexcept {
    switch (kind) {
        case Kind::Number: return num_val;
        case Kind::Bool:   return bool_val ? 1.0 : 0.0;
        case Kind::String: {
            if (str_val.empty()) {
                return 0.0;
            }
            char* end_ptr = nullptr;
            const double parsed = std::strtod(str_val.c_str(), &end_ptr);
            return (end_ptr != str_val.c_str()) ? parsed : 0.0;
        }
        case Kind::Dict:
            return dict_val != nullptr ? static_cast<double>(boost_dict_count(dict_val)) : 0.0;
    }
    return 0.0;
}

std::string VmValue::AsString() const {
    switch (kind) {
        case Kind::String:
            return str_val;
        case Kind::Bool:
            return bool_val ? "true" : "false";
        case Kind::Number: {
            if (IsExactInteger(num_val)) {
                return std::to_string(static_cast<int64_t>(num_val));
            }
            std::ostringstream oss;
            oss << std::setprecision(12) << num_val;
            return oss.str();
        }
        case Kind::Dict: {
            if (dict_val == nullptr) {
                return "{}";
            }
            std::ostringstream oss;
            oss << "{";
            const size_t n = boost_dict_count(dict_val);
            for (size_t i = 0u; i < n; ++i) {
                if (i > 0u) {
                    oss << ", ";
                }
                const char* k = boost_dict_key_at(dict_val, i);
                const char* v = (k != nullptr) ? boost_dict_get(dict_val, k) : nullptr;
                oss << "\"" << (k != nullptr ? k : "") << "\": \"" << (v != nullptr ? v : "") << "\"";
            }
            oss << "}";
            return oss.str();
        }
    }
    return {};
}

// =============================================================================
// 3. Özyinelemeli İfade Ayrıştırıcısı (Recursive Descent Expression Parser)
// =============================================================================

/**
 * @class  ExprParser
 * @brief  Boost ifadelerini tam işlem önceliğiyle (mantıksal, karşılaştırma, aritmetik,
 *         tekli operatörler, sözlük literali/indeks/metod ve fonksiyon çağrıları) değerlendirir.
 */
class ExprParser {
public:
    ExprParser(BoostNativeVm& vm, std::string_view src) noexcept
        : m_vm(vm), m_src(src), m_pos(0u) {}

    VmValue ParseExpression() {
        return ParseOr();
    }

private:
    BoostNativeVm&   m_vm;
    std::string_view m_src;
    size_t           m_pos;

    void SkipWs() noexcept {
        while (m_pos < m_src.size() && std::isspace(static_cast<unsigned char>(m_src[m_pos])) != 0) {
            ++m_pos;
        }
    }

    bool MatchChar(char ch) noexcept {
        SkipWs();
        if (m_pos < m_src.size() && m_src[m_pos] == ch) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool MatchTwo(char a, char b) noexcept {
        SkipWs();
        if (m_pos + 1u < m_src.size() && m_src[m_pos] == a && m_src[m_pos + 1u] == b) {
            m_pos += 2u;
            return true;
        }
        return false;
    }

    bool MatchWord(std::string_view kw) noexcept {
        SkipWs();
        if (m_pos + kw.size() > m_src.size()) {
            return false;
        }
        if (m_src.substr(m_pos, kw.size()) != kw) {
            return false;
        }
        if (m_pos + kw.size() < m_src.size() && IsIdentCont(m_src[m_pos + kw.size()])) {
            return false;
        }
        m_pos += kw.size();
        return true;
    }

    std::string ReadIdent() {
        SkipWs();
        const size_t start = m_pos;
        if (m_pos < m_src.size() && IsIdentStart(m_src[m_pos])) {
            ++m_pos;
            while (m_pos < m_src.size() && IsIdentCont(m_src[m_pos])) {
                ++m_pos;
            }
        }
        return std::string(m_src.substr(start, m_pos - start));
    }

    VmValue ParseOr() {
        VmValue left = ParseAnd();
        while (true) {
            if (MatchTwo('|', '|') || MatchWord("or")) {
                VmValue right = ParseAnd();
                left = VmValue::MakeBool(left.AsBool() || right.AsBool());
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseAnd() {
        VmValue left = ParseEquality();
        while (true) {
            if (MatchTwo('&', '&') || MatchWord("and")) {
                VmValue right = ParseEquality();
                left = VmValue::MakeBool(left.AsBool() && right.AsBool());
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseEquality() {
        VmValue left = ParseComparison();
        while (true) {
            if (MatchTwo('=', '=')) {
                VmValue right = ParseComparison();
                bool eq = false;
                if (left.kind == VmValue::Kind::String || right.kind == VmValue::Kind::String) {
                    eq = (left.AsString() == right.AsString());
                } else {
                    eq = (std::fabs(left.AsNumber() - right.AsNumber()) <= 1e-12);
                }
                left = VmValue::MakeBool(eq);
            } else if (MatchTwo('!', '=')) {
                VmValue right = ParseComparison();
                bool eq = false;
                if (left.kind == VmValue::Kind::String || right.kind == VmValue::Kind::String) {
                    eq = (left.AsString() == right.AsString());
                } else {
                    eq = (std::fabs(left.AsNumber() - right.AsNumber()) <= 1e-12);
                }
                left = VmValue::MakeBool(!eq);
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseComparison() {
        VmValue left = ParseTerm();
        while (true) {
            if (MatchTwo('<', '=')) {
                VmValue right = ParseTerm();
                left = VmValue::MakeBool(left.AsNumber() <= right.AsNumber());
            } else if (MatchTwo('>', '=')) {
                VmValue right = ParseTerm();
                left = VmValue::MakeBool(left.AsNumber() >= right.AsNumber());
            } else if (MatchChar('<')) {
                VmValue right = ParseTerm();
                left = VmValue::MakeBool(left.AsNumber() < right.AsNumber());
            } else if (MatchChar('>')) {
                VmValue right = ParseTerm();
                left = VmValue::MakeBool(left.AsNumber() > right.AsNumber());
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseTerm() {
        VmValue left = ParseFactor();
        while (true) {
            if (MatchChar('+')) {
                VmValue right = ParseFactor();
                if (left.kind == VmValue::Kind::String || right.kind == VmValue::Kind::String) {
                    left = VmValue::MakeString(left.AsString() + right.AsString());
                } else {
                    left = VmValue::MakeNumber(left.AsNumber() + right.AsNumber());
                }
            } else if (MatchChar('-')) {
                VmValue right = ParseFactor();
                left = VmValue::MakeNumber(left.AsNumber() - right.AsNumber());
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseFactor() {
        VmValue left = ParseUnary();
        while (true) {
            if (MatchChar('*')) {
                VmValue right = ParseUnary();
                left = VmValue::MakeNumber(left.AsNumber() * right.AsNumber());
            } else if (MatchChar('/')) {
                VmValue right = ParseUnary();
                const double denom = right.AsNumber();
                left = VmValue::MakeNumber(denom != 0.0 ? (left.AsNumber() / denom) : 0.0);
            } else if (MatchChar('%')) {
                VmValue right = ParseUnary();
                const double denom = right.AsNumber();
                left = VmValue::MakeNumber(denom != 0.0 ? std::fmod(left.AsNumber(), denom) : 0.0);
            } else {
                break;
            }
        }
        return left;
    }

    VmValue ParseUnary() {
        if (MatchChar('!') || MatchWord("not")) {
            return VmValue::MakeBool(!ParseUnary().AsBool());
        }
        if (MatchChar('-')) {
            return VmValue::MakeNumber(-ParseUnary().AsNumber());
        }
        if (MatchChar('+')) {
            return VmValue::MakeNumber(ParseUnary().AsNumber());
        }
        return ParsePostfix();
    }

    std::vector<VmValue> ParseArgList() {
        std::vector<VmValue> args;
        SkipWs();
        if (MatchChar(')')) {
            return args;
        }
        while (m_pos < m_src.size()) {
            args.push_back(ParseExpression());
            if (MatchChar(',')) {
                continue;
            }
            MatchChar(')');
            break;
        }
        return args;
    }

    VmValue ParsePostfix() {
        VmValue val = ParsePrimary();
        while (true) {
            if (MatchChar('[')) {
                VmValue key = ParseExpression();
                MatchChar(']');
                if (val.kind == VmValue::Kind::Dict && val.dict_val != nullptr) {
                    const std::string k = key.AsString();
                    const char* found = boost_dict_get(val.dict_val, k.c_str());
                    val = VmValue::MakeString(found != nullptr ? std::string(found) : std::string());
                } else if (val.kind == VmValue::Kind::String) {
                    const auto idx = static_cast<int64_t>(key.AsNumber());
                    if (idx >= 0 && static_cast<size_t>(idx) < val.str_val.size()) {
                        val = VmValue::MakeString(std::string(1u, val.str_val[static_cast<size_t>(idx)]));
                    } else {
                        val = VmValue::MakeString("");
                    }
                } else {
                    val = VmValue::MakeString("");
                }
            } else if (MatchChar('.')) {
                const std::string member = ReadIdent();
                if (MatchChar('(')) {
                    const std::vector<VmValue> args = ParseArgList();
                    if (val.kind == VmValue::Kind::Dict && val.dict_val != nullptr) {
                        const std::string k = args.empty() ? std::string() : args[0].AsString();
                        if (member == "var_mi" || member == "has" || member == "contains") {
                            val = VmValue::MakeBool(boost_dict_has(val.dict_val, k.c_str()) != 0);
                        } else if (member == "sil" || member == "remove") {
                            val = VmValue::MakeBool(boost_dict_remove(val.dict_val, k.c_str()) > 0);
                        } else if (member == "al" || member == "get") {
                            const char* found = boost_dict_get(val.dict_val, k.c_str());
                            val = VmValue::MakeString(found != nullptr ? std::string(found) : std::string());
                        } else if (member == "ekle" || member == "set") {
                            const std::string v = (args.size() >= 2u) ? args[1].AsString() : std::string();
                            boost_dict_set(val.dict_val, k.c_str(), v.c_str());
                            val = VmValue::MakeBool(true);
                        } else if (member == "boyut" || member == "len" || member == "count") {
                            val = VmValue::MakeNumber(static_cast<double>(boost_dict_count(val.dict_val)));
                        } else {
                            val = VmValue::MakeNumber(0.0);
                        }
                    } else if (val.kind == VmValue::Kind::String) {
                        if (member == "boyut" || member == "len" || member == "length") {
                            val = VmValue::MakeNumber(static_cast<double>(val.str_val.size()));
                        } else {
                            val = VmValue::MakeNumber(0.0);
                        }
                    } else {
                        val = VmValue::MakeNumber(0.0);
                    }
                } else {
                    if (val.kind == VmValue::Kind::Dict && val.dict_val != nullptr) {
                        if (member == "boyut" || member == "len" || member == "count" || member == "size") {
                            val = VmValue::MakeNumber(static_cast<double>(boost_dict_count(val.dict_val)));
                        } else {
                            const char* found = boost_dict_get(val.dict_val, member.c_str());
                            val = VmValue::MakeString(found != nullptr ? std::string(found) : std::string());
                        }
                    } else if (val.kind == VmValue::Kind::String) {
                        if (member == "boyut" || member == "len" || member == "length") {
                            val = VmValue::MakeNumber(static_cast<double>(val.str_val.size()));
                        } else {
                            val = VmValue::MakeString("");
                        }
                    } else {
                        val = VmValue::MakeNumber(0.0);
                    }
                }
            } else {
                break;
            }
        }
        return val;
    }

    VmValue ParseStringLiteral(char quote) {
        std::string out;
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos++];
            if (c == quote) {
                break;
            }
            if (c == '\\' && m_pos < m_src.size()) {
                const char esc = m_src[m_pos++];
                switch (esc) {
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case '\\': out.push_back('\\'); break;
                    case '"':  out.push_back('"');  break;
                    case '\'': out.push_back('\''); break;
                    default:   out.push_back(esc);  break;
                }
            } else {
                out.push_back(c);
            }
        }
        return VmValue::MakeString(std::move(out));
    }

    VmValue ParseDictLiteral() {
        BoostDictHandle dict = m_vm.CreateOwnedDict();
        SkipWs();
        if (MatchChar('}')) {
            return VmValue::MakeDict(dict);
        }
        while (m_pos < m_src.size()) {
            VmValue key = ParseExpression();
            MatchChar(':');
            VmValue val = ParseExpression();
            if (dict != nullptr) {
                const std::string k = key.AsString();
                const std::string v = val.AsString();
                boost_dict_set(dict, k.c_str(), v.c_str());
            }
            if (MatchChar(',')) {
                SkipWs();
                if (MatchChar('}')) {
                    break;
                }
                continue;
            }
            MatchChar('}');
            break;
        }
        return VmValue::MakeDict(dict);
    }

    VmValue ParsePrimary() {
        SkipWs();
        if (m_pos >= m_src.size()) {
            return VmValue::MakeNumber(0.0);
        }

        const char ch = m_src[m_pos];

        // Parantezli alt ifade
        if (ch == '(') {
            ++m_pos;
            VmValue inner = ParseExpression();
            MatchChar(')');
            return inner;
        }

        // Sözlük literali: {"k": "v", ...}
        if (ch == '{') {
            ++m_pos;
            return ParseDictLiteral();
        }

        // Metin literali: "..." veya '...'
        if (ch == '"' || ch == '\'') {
            ++m_pos;
            return ParseStringLiteral(ch);
        }

        // Hex renk literali: #RRGGBB
        if (ch == '#') {
            const size_t start = m_pos++;
            while (m_pos < m_src.size() && std::isxdigit(static_cast<unsigned char>(m_src[m_pos])) != 0) {
                ++m_pos;
            }
            return VmValue::MakeNumber(static_cast<double>(ParseHexColor(m_src.substr(start, m_pos - start))));
        }

        // Sayı literali (onluk, ondalık veya 0x hex)
        if (std::isdigit(static_cast<unsigned char>(ch)) != 0 ||
            (ch == '.' && m_pos + 1u < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos + 1u])) != 0)) {
            const size_t start = m_pos;
            if (ch == '0' && m_pos + 1u < m_src.size() && (m_src[m_pos + 1u] == 'x' || m_src[m_pos + 1u] == 'X')) {
                m_pos += 2u;
                while (m_pos < m_src.size() && std::isxdigit(static_cast<unsigned char>(m_src[m_pos])) != 0) {
                    ++m_pos;
                }
                const std::string token(m_src.substr(start, m_pos - start));
                const unsigned long long val = std::strtoull(token.c_str(), nullptr, 16);
                return VmValue::MakeNumber(static_cast<double>(val));
            }
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos])) != 0) {
                ++m_pos;
            }
            if (m_pos < m_src.size() && m_src[m_pos] == '.' &&
                !(m_pos + 1u < m_src.size() && m_src[m_pos + 1u] == '.')) {
                ++m_pos;
                while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos])) != 0) {
                    ++m_pos;
                }
            }
            const std::string token(m_src.substr(start, m_pos - start));
            return VmValue::MakeNumber(std::strtod(token.c_str(), nullptr));
        }

        // Mantıksal sabitler, değişken veya fonksiyon çağrısı
        if (IsIdentStart(ch)) {
            const std::string ident = ReadIdent();
            if (ident == "true" || ident == "dogru") {
                return VmValue::MakeBool(true);
            }
            if (ident == "false" || ident == "yanlis") {
                return VmValue::MakeBool(false);
            }
            if (MatchChar('(')) {
                const std::vector<VmValue> args = ParseArgList();
                return m_vm.InvokeFunction(ident, args);
            }
            VmValue found;
            if (m_vm.LookupVar(ident, found)) {
                return found;
            }
            // Widget metnini çalışma zamanından okuyabilme desteği (<widget>.text okuma için).
            return VmValue::MakeString(ident);
        }

        // Beklenmeyen karakteri tüketip sıfır döndürerek sonsuz döngüyü önler.
        ++m_pos;
        return VmValue::MakeNumber(0.0);
    }
};

// =============================================================================
// 4. BoostNativeVm Uygulaması
// =============================================================================

BoostNativeVm::BoostNativeVm(int32_t self_test_mode) noexcept
    : m_self_test_mode(self_test_mode) {
    m_scopes.emplace_back();
}

BoostNativeVm::~BoostNativeVm() noexcept {
    // Tüm VM sözlük tutamaçları deterministik olarak kapatılır (sıfır bellek sızıntısı).
    for (BoostDictHandle h : m_owned_dicts) {
        if (h != nullptr) {
            boost_dict_destroy(h);
        }
    }
    m_owned_dicts.clear();
}

BoostDictHandle BoostNativeVm::CreateOwnedDict() {
    BoostDictHandle h = boost_dict_create();
    if (h != nullptr) {
        m_owned_dicts.push_back(h);
    }
    return h;
}

bool BoostNativeVm::LookupVar(const std::string& name, VmValue& out_val) const {
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
        const auto found = it->vars.find(name);
        if (found != it->vars.end()) {
            out_val = found->second;
            return true;
        }
    }
    return false;
}

void BoostNativeVm::DefineVar(const std::string& name, VmValue val, bool is_locked) {
    if (m_scopes.empty()) {
        m_scopes.emplace_back();
    }
    ScopeFrame& top = m_scopes.back();
    top.vars[name] = std::move(val);
    if (is_locked) {
        top.locked.insert(name);
    } else {
        top.locked.erase(name);
    }
}

void BoostNativeVm::AssignVar(const std::string& name, VmValue val) {
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
        const auto found = it->vars.find(name);
        if (found != it->vars.end()) {
            if (it->locked.find(name) != it->locked.end()) {
                return; // `lock` ile tanımlanan sabit değiştirilemez.
            }
            found->second = std::move(val);
            return;
        }
    }
    DefineVar(name, std::move(val), false);
}

VmValue BoostNativeVm::EvalExpr(std::string_view expr_text) {
    ExprParser parser(*this, expr_text);
    return parser.ParseExpression();
}

VmValue BoostNativeVm::InvokeFunction(const std::string& name, const std::vector<VmValue>& args) {
    // 1. Dahili tip dönüştürme yardımcıları
    if (name == "str" || name == "metin") {
        return VmValue::MakeString(args.empty() ? std::string() : args[0].AsString());
    }
    if (name == "int" || name == "tamsayi") {
        const double v = args.empty() ? 0.0 : args[0].AsNumber();
        return VmValue::MakeNumber(static_cast<double>(static_cast<int64_t>(v)));
    }
    if (name == "float" || name == "ondalik") {
        return VmValue::MakeNumber(args.empty() ? 0.0 : args[0].AsNumber());
    }
    if (name == "bool" || name == "mantik") {
        return VmValue::MakeBool(!args.empty() && args[0].AsBool());
    }

    // 2. Kullanıcı tanımlı `task` fonksiyonları (özyineleme destekli)
    const auto fn_it = m_functions.find(name);
    if (fn_it != m_functions.end()) {
        if (m_call_depth >= kMaxCallDepth) {
            return VmValue::MakeNumber(0.0);
        }
        const VmFunctionDef def = fn_it->second;
        ++m_call_depth;
        m_scopes.emplace_back();

        for (size_t i = 0u; i < def.params.size(); ++i) {
            VmValue arg_val = (i < args.size()) ? args[i] : VmValue::MakeNumber(0.0);
            DefineVar(def.params[i], std::move(arg_val), false);
        }

        VmValue ret = VmValue::MakeNumber(0.0);
        if (def.is_inline_expr) {
            ret = EvalExpr(def.inline_expr);
        } else {
            const ExecResult res = ExecuteBlock(def.body_start, def.body_end);
            if (res.signal == FlowSignal::Return) {
                ret = res.value;
            }
        }

        m_scopes.pop_back();
        --m_call_depth;
        return ret;
    }

    // 3. boost45.dll yerleşik (builtin) fonksiyon köprüsü
    std::vector<double>      num_args;
    std::vector<std::string> str_storage;
    std::vector<const char*> str_ptrs;
    num_args.reserve(args.size());
    str_storage.reserve(args.size());
    str_ptrs.reserve(args.size());

    for (const VmValue& a : args) {
        num_args.push_back(a.AsNumber());
        str_storage.push_back(a.AsString());
    }
    for (const std::string& s : str_storage) {
        str_ptrs.push_back(s.c_str());
    }

    double  out_num    = 0.0;
    int32_t out_is_str = 0;
    std::array<char, 2048u> out_str{};

    const int32_t rc = boost45_eval_builtin(
        name.c_str(),
        num_args.empty() ? nullptr : num_args.data(),
        str_ptrs.empty() ? nullptr : str_ptrs.data(),
        args.size(),
        &out_num,
        out_str.data(),
        out_str.size(),
        &out_is_str);

    if (rc == 0) {
        if (out_is_str != 0) {
            return VmValue::MakeString(std::string(out_str.data()));
        }
        return VmValue::MakeNumber(out_num);
    }

    return VmValue::MakeNumber(0.0);
}

size_t BoostNativeVm::FindMatchingEnd(size_t start_line, size_t limit_line) const {
    int32_t depth = 1;
    for (size_t i = start_line; i < limit_line; ++i) {
        const std::string_view l = m_lines[i];
        if (StartsWithKeyword(l, "when") ||
            StartsWithKeyword(l, "repeat") ||
            StartsWithKeyword(l, "keep") ||
            StartsWithKeyword(l, "on")) {
            ++depth;
        } else if (StartsWithKeyword(l, "task")) {
            // Tek satırlık `task f(x) -> expr` bloğu `end` gerektirmez.
            if (FindTopLevelToken(l, "->") == std::string_view::npos) {
                ++depth;
            }
        } else if (l == "end") {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return limit_line;
}

BoostNativeVm::ExecResult BoostNativeVm::ExecuteBlock(size_t start_line, size_t end_line) {
    size_t idx = start_line;
    while (idx < end_line) {
        ExecResult res = ExecuteStatement(idx, end_line);
        if (res.signal != FlowSignal::None) {
            return res;
        }
    }
    return {};
}

BoostNativeVm::ExecResult BoostNativeVm::ExecuteStatement(size_t& line_idx, size_t limit_line) {
    const std::string_view line = m_lines[line_idx];
    ++line_idx;

    if (line.empty() || line == "end") {
        return {};
    }

    // 0. `!paket_adi` veya `$pack_paketadi` paket içe aktarma direktifi -> aktif paket tablosuna eklenir
    if (line.size() > 1u && line[0] == '!' && line[1] != '=' && IsIdentStart(line[1])) {
        const std::string_view pkg = TrimView(line.substr(1u));
        bool valid_pkg = !pkg.empty();
        for (char c : pkg) {
            if (!IsIdentCont(c) && c != '-') {
                valid_pkg = false;
                break;
            }
        }
        if (valid_pkg) {
            RegisterActivePackage(pkg);
            return {};
        }
    }
    if (line.size() > 6u && line.substr(0u, 6u) == "$pack_") {
        const std::string_view pkg = TrimView(line.substr(6u));
        if (!pkg.empty()) {
            RegisterActivePackage(pkg);
            return {};
        }
    }

    // 1. `use "..."`
    if (StartsWithKeyword(line, "use")) {
        return {};
    }

    // 2. `task` tanımı (üst düzey veya iç blokta atlanır/kaydedilir)
    if (StartsWithKeyword(line, "task")) {
        const size_t arrow = FindTopLevelToken(line, "->");
        if (arrow == std::string_view::npos) {
            const size_t end_pos = FindMatchingEnd(line_idx, limit_line);
            line_idx = (end_pos < limit_line) ? (end_pos + 1u) : limit_line;
        }
        return {};
    }

    // 3. `on <widget>.<event> ... end` (ön geçişte zaten indekslendi, burada atla)
    if (StartsWithKeyword(line, "on")) {
        const size_t end_pos = FindMatchingEnd(line_idx, limit_line);
        line_idx = (end_pos < limit_line) ? (end_pos + 1u) : limit_line;
        return {};
    }

    // 4. `give expr` / `return expr`
    if (StartsWithKeyword(line, "give") || StartsWithKeyword(line, "return")) {
        const size_t kw_len = StartsWithKeyword(line, "give") ? 4u : 6u;
        const std::string_view expr = TrimView(line.substr(kw_len));
        ExecResult res;
        res.signal = FlowSignal::Return;
        res.value  = expr.empty() ? VmValue::MakeNumber(0.0) : EvalExpr(expr);
        return res;
    }

    // 5. `break` / `continue`
    if (line == "break") {
        ExecResult res;
        res.signal = FlowSignal::Break;
        return res;
    }
    if (line == "continue") {
        ExecResult res;
        res.signal = FlowSignal::Continue;
        return res;
    }

    // 6. `show expr1, expr2, ...`
    if (StartsWithKeyword(line, "show")) {
        const std::string_view rest = TrimView(line.substr(4u));
        if (rest.empty()) {
            boost_println_str("");
            return {};
        }
        const std::vector<std::string> parts = SplitTopLevel(rest, ',');
        for (size_t i = 0u; i < parts.size(); ++i) {
            if (i > 0u) {
                boost_print_str(" ");
            }
            const VmValue val = EvalExpr(parts[i]);
            switch (val.kind) {
                case VmValue::Kind::String:
                    boost_print_str(val.str_val.c_str());
                    break;
                case VmValue::Kind::Bool:
                    boost_print_bool(val.bool_val ? 1 : 0);
                    break;
                case VmValue::Kind::Number:
                    if (IsExactInteger(val.num_val)) {
                        boost_print_i64(static_cast<int64_t>(val.num_val));
                    } else {
                        boost_print_f64(val.num_val);
                    }
                    break;
                case VmValue::Kind::Dict: {
                    const std::string s = val.AsString();
                    boost_print_str(s.c_str());
                    break;
                }
            }
        }
        boost_println_str("");
        return {};
    }

    // 7. `wait <ms>`
    if (StartsWithKeyword(line, "wait")) {
        const std::string_view rest = TrimView(line.substr(4u));
        int64_t ms = static_cast<int64_t>(EvalExpr(rest).AsNumber());
        if (m_self_test_mode != 0 && ms > kSelfTestMaxWaitMs) {
            ms = kSelfTestMaxWaitMs;
        }
        if (ms > 0) {
            boost_runtime_sleep_ms(ms);
        }
        return {};
    }

    // 8. `animate <widget>.at -> (x, y) in <ms>` / `.size -> (w, h) in <ms>` / `.fill -> #RRGGBB in <ms>`
    if (StartsWithKeyword(line, "animate")) {
        const std::string_view rest = TrimView(line.substr(7u));
        const size_t dot_pos   = rest.find('.');
        const size_t arrow_pos = FindTopLevelToken(rest, "->");
        if (dot_pos != std::string_view::npos && arrow_pos != std::string_view::npos && dot_pos < arrow_pos) {
            const std::string widget(TrimView(rest.substr(0u, dot_pos)));
            const std::string_view prop = TrimView(rest.substr(dot_pos + 1u, arrow_pos - (dot_pos + 1u)));
            std::string_view rhs = TrimView(rest.substr(arrow_pos + 2u));

            int32_t duration_ms = 200;
            // Sondaki ` in <ms>` süresini ayır
            const size_t in_pos = rhs.rfind(" in ");
            if (in_pos != std::string_view::npos) {
                std::string_view dur_str = TrimView(rhs.substr(in_pos + 4u));
                if (dur_str.size() >= 2u && dur_str.substr(dur_str.size() - 2u) == "ms") {
                    dur_str.remove_suffix(2u);
                    dur_str = TrimView(dur_str);
                }
                duration_ms = static_cast<int32_t>(EvalExpr(dur_str).AsNumber());
                rhs = TrimView(rhs.substr(0u, in_pos));
            }

            if (prop == "at" || prop == "pos") {
                if (rhs.size() >= 2u && rhs.front() == '(' && rhs.back() == ')') {
                    rhs = TrimView(rhs.substr(1u, rhs.size() - 2u));
                }
                const auto coords = SplitTopLevel(rhs, ',');
                const int32_t tx = coords.size() >= 1u ? static_cast<int32_t>(EvalExpr(coords[0]).AsNumber()) : 0;
                const int32_t ty = coords.size() >= 2u ? static_cast<int32_t>(EvalExpr(coords[1]).AsNumber()) : 0;
                boost_hybrid_queue_anim(widget.c_str(), kAnimPropAt, tx, ty, 0u, duration_ms);
            } else if (prop == "size") {
                if (rhs.size() >= 2u && rhs.front() == '(' && rhs.back() == ')') {
                    rhs = TrimView(rhs.substr(1u, rhs.size() - 2u));
                }
                const auto dims = SplitTopLevel(rhs, ',');
                const int32_t tw = dims.size() >= 1u ? static_cast<int32_t>(EvalExpr(dims[0]).AsNumber()) : 100;
                const int32_t th = dims.size() >= 2u ? static_cast<int32_t>(EvalExpr(dims[1]).AsNumber()) : 40;
                boost_hybrid_queue_anim(widget.c_str(), kAnimPropSize, tw, th, 0u, duration_ms);
            } else if (prop == "fill" || prop == "color") {
                uint32_t rgb = 0u;
                if (!rhs.empty() && rhs.front() == '#') {
                    rgb = ParseHexColor(rhs);
                } else {
                    const VmValue cval = EvalExpr(rhs);
                    if (cval.kind == VmValue::Kind::String) {
                        rgb = ParseHexColor(cval.str_val);
                    } else {
                        rgb = static_cast<uint32_t>(cval.AsNumber()) & 0x00FFFFFFu;
                    }
                }
                boost_hybrid_queue_anim(widget.c_str(), kAnimPropFill, 0, 0, rgb, duration_ms);
            }
        }
        return {};
    }

    // 9. `when ... otherwise when ... otherwise ... end`
    if (StartsWithKeyword(line, "when")) {
        const size_t block_end = FindMatchingEnd(line_idx, limit_line);

        // Aynı derinlikteki `otherwise when` ve `otherwise` dallarını topla
        struct Branch {
            bool             has_cond = false;
            std::string_view cond_expr;
            size_t           start = 0u;
            size_t           end   = 0u;
        };
        std::vector<Branch> branches;
        Branch cur;
        cur.has_cond  = true;
        cur.cond_expr = TrimView(line.substr(4u));
        cur.start     = line_idx;

        int32_t nested = 0;
        for (size_t i = line_idx; i < block_end; ++i) {
            const std::string_view l = m_lines[i];
            if (StartsWithKeyword(l, "when") ||
                StartsWithKeyword(l, "repeat") ||
                StartsWithKeyword(l, "keep") ||
                StartsWithKeyword(l, "on")) {
                ++nested;
            } else if (StartsWithKeyword(l, "task") && FindTopLevelToken(l, "->") == std::string_view::npos) {
                ++nested;
            } else if (l == "end") {
                --nested;
            } else if (nested == 0 && StartsWithKeyword(l, "otherwise")) {
                cur.end = i;
                branches.push_back(cur);

                std::string_view after_ow = TrimView(l.substr(9u));
                cur = Branch{};
                if (StartsWithKeyword(after_ow, "when")) {
                    cur.has_cond  = true;
                    cur.cond_expr = TrimView(after_ow.substr(4u));
                } else {
                    cur.has_cond = false;
                }
                cur.start = i + 1u;
            }
        }
        cur.end = block_end;
        branches.push_back(cur);

        line_idx = (block_end < limit_line) ? (block_end + 1u) : limit_line;

        for (const Branch& b : branches) {
            if (!b.has_cond || EvalExpr(b.cond_expr).AsBool()) {
                return ExecuteBlock(b.start, b.end);
            }
        }
        return {};
    }

    // 10. `repeat i in a..b ... end`
    if (StartsWithKeyword(line, "repeat")) {
        const size_t block_end = FindMatchingEnd(line_idx, limit_line);
        const size_t body_start = line_idx;
        line_idx = (block_end < limit_line) ? (block_end + 1u) : limit_line;

        const std::string_view rest = TrimView(line.substr(6u));
        const size_t in_pos = rest.find(" in ");
        if (in_pos != std::string_view::npos) {
            const std::string var_name(TrimView(rest.substr(0u, in_pos)));
            const std::string_view range_str = TrimView(rest.substr(in_pos + 4u));
            const size_t dots = FindTopLevelToken(range_str, "..");
            if (dots != std::string_view::npos) {
                const auto lo = static_cast<int64_t>(EvalExpr(TrimView(range_str.substr(0u, dots))).AsNumber());
                const auto hi = static_cast<int64_t>(EvalExpr(TrimView(range_str.substr(dots + 2u))).AsNumber());
                for (int64_t v = lo; v <= hi; ++v) {
                    AssignVar(var_name, VmValue::MakeNumber(static_cast<double>(v)));
                    ExecResult res = ExecuteBlock(body_start, block_end);
                    if (res.signal == FlowSignal::Break) {
                        break;
                    }
                    if (res.signal == FlowSignal::Return) {
                        return res;
                    }
                }
            }
        }
        return {};
    }

    // 11. `keep <cond> ... end`
    if (StartsWithKeyword(line, "keep")) {
        const size_t block_end  = FindMatchingEnd(line_idx, limit_line);
        const size_t body_start = line_idx;
        const std::string_view cond_expr = TrimView(line.substr(4u));
        line_idx = (block_end < limit_line) ? (block_end + 1u) : limit_line;

        uint64_t iter = 0u;
        while (iter < kMaxKeepIterations && EvalExpr(cond_expr).AsBool()) {
            ++iter;
            ExecResult res = ExecuteBlock(body_start, block_end);
            if (res.signal == FlowSignal::Break) {
                break;
            }
            if (res.signal == FlowSignal::Return) {
                return res;
            }
        }
        return {};
    }

    // 12. `make x = expr` veya `lock x = expr`
    if (StartsWithKeyword(line, "make") || StartsWithKeyword(line, "lock")) {
        const bool is_locked = StartsWithKeyword(line, "lock");
        const std::string_view rest = TrimView(line.substr(4u));
        const size_t eq_pos = FindTopLevelToken(rest, "=");
        if (eq_pos != std::string_view::npos) {
            std::string_view lhs = TrimView(rest.substr(0u, eq_pos));
            // Opsiyonel tip ekini (`make x: int = 5`) ayır
            const size_t colon = lhs.find(':');
            if (colon != std::string_view::npos) {
                lhs = TrimView(lhs.substr(0u, colon));
            }
            const std::string_view rhs = TrimView(rest.substr(eq_pos + 1u));
            DefineVar(std::string(lhs), EvalExpr(rhs), is_locked);
        }
        return {};
    }

    // 13. Atama deyimleri: `d["k"] = expr`, `<widget>.text = expr`, `x = expr`, `x += expr` vb.
    {
        const auto TryCompoundAssign = [&](std::string_view op, char arith) -> bool {
            const size_t pos = FindTopLevelToken(line, op);
            if (pos == std::string_view::npos) {
                return false;
            }
            const std::string lhs(TrimView(line.substr(0u, pos)));
            const VmValue rhs = EvalExpr(TrimView(line.substr(pos + op.size())));
            VmValue cur;
            LookupVar(lhs, cur);
            if (arith == '+') {
                if (cur.kind == VmValue::Kind::String || rhs.kind == VmValue::Kind::String) {
                    AssignVar(lhs, VmValue::MakeString(cur.AsString() + rhs.AsString()));
                } else {
                    AssignVar(lhs, VmValue::MakeNumber(cur.AsNumber() + rhs.AsNumber()));
                }
            } else if (arith == '-') {
                AssignVar(lhs, VmValue::MakeNumber(cur.AsNumber() - rhs.AsNumber()));
            } else if (arith == '*') {
                AssignVar(lhs, VmValue::MakeNumber(cur.AsNumber() * rhs.AsNumber()));
            } else if (arith == '/') {
                const double d = rhs.AsNumber();
                AssignVar(lhs, VmValue::MakeNumber(d != 0.0 ? (cur.AsNumber() / d) : 0.0));
            }
            return true;
        };

        if (TryCompoundAssign("+=", '+') ||
            TryCompoundAssign("-=", '-') ||
            TryCompoundAssign("*=", '*') ||
            TryCompoundAssign("/=", '/')) {
            return {};
        }

        // Tek `=` kontrolü (`==`, `!=`, `<=`, `>=` hariç)
        size_t eq_pos = std::string_view::npos;
        {
            int32_t pd = 0;
            int32_t bd = 0;
            int32_t cd = 0;
            bool in_d = false;
            bool in_s = false;
            for (size_t i = 0u; i < line.size(); ++i) {
                const char c = line[i];
                if (c == '\\' && (in_d || in_s) && i + 1u < line.size()) {
                    ++i;
                    continue;
                }
                if (c == '"' && !in_s) { in_d = !in_d; continue; }
                if (c == '\'' && !in_d) { in_s = !in_s; continue; }
                if (in_d || in_s) { continue; }
                if (c == '(') { ++pd; }
                else if (c == ')') { --pd; }
                else if (c == '[') { ++bd; }
                else if (c == ']') { --bd; }
                else if (c == '{') { ++cd; }
                else if (c == '}') { --cd; }
                else if (c == '=' && pd == 0 && bd == 0 && cd == 0) {
                    const char prev = (i > 0u) ? line[i - 1u] : '\0';
                    const char next = (i + 1u < line.size()) ? line[i + 1u] : '\0';
                    if (prev != '=' && prev != '!' && prev != '<' && prev != '>' && next != '=') {
                        eq_pos = i;
                        break;
                    }
                }
            }
        }

        if (eq_pos != std::string_view::npos) {
            const std::string_view lhs = TrimView(line.substr(0u, eq_pos));
            const std::string_view rhs = TrimView(line.substr(eq_pos + 1u));
            const VmValue val = EvalExpr(rhs);

            // Sözlük anahtarı ataması: `d["k"] = expr`
            const size_t lb = lhs.find('[');
            if (lb != std::string_view::npos && lhs.back() == ']') {
                const std::string dict_var(TrimView(lhs.substr(0u, lb)));
                const std::string_view key_expr = TrimView(lhs.substr(lb + 1u, lhs.size() - lb - 2u));
                VmValue dict_val;
                if (LookupVar(dict_var, dict_val) && dict_val.kind == VmValue::Kind::Dict && dict_val.dict_val != nullptr) {
                    const std::string k = EvalExpr(key_expr).AsString();
                    const std::string v = val.AsString();
                    boost_dict_set(dict_val.dict_val, k.c_str(), v.c_str());
                }
                return {};
            }

            // Widget metin ataması: `<widget>.text = expr`
            const size_t dot = lhs.find('.');
            if (dot != std::string_view::npos) {
                const std::string widget(TrimView(lhs.substr(0u, dot)));
                const std::string_view prop = TrimView(lhs.substr(dot + 1u));
                if (prop == "text") {
                    const std::string s = val.AsString();
                    boost_hybrid_set_widget_text(widget.c_str(), s.c_str());
                    boost_runtime_set_ui_text(widget.c_str(), s.c_str());
                }
                return {};
            }

            AssignVar(std::string(lhs), val);
            return {};
        }
    }

    // 14. Serbest ifade deyimi (fonksiyon/metod çağrısı vb.)
    (void)EvalExpr(line);
    return {};
}

void BoostNativeVm::RegisterActivePackage(std::string_view pkg_name) {
    if (!pkg_name.empty()) {
        m_active_packages.emplace(pkg_name);
    }
}

int32_t BoostNativeVm::LoadAndExecuteTopLevel(std::string_view bst_source) {
    m_lines.clear();
    m_functions.clear();
    m_event_handlers.clear();
    m_active_packages.clear();

    // Satırlara böl ve yorumları temizle
    size_t pos = 0u;
    while (pos <= bst_source.size()) {
        const size_t nl = bst_source.find('\n', pos);
        const std::string_view raw = (nl == std::string_view::npos)
            ? bst_source.substr(pos)
            : bst_source.substr(pos, nl - pos);
        std::string cleaned = StripLineComment(raw);
        if (!cleaned.empty()) {
            m_lines.push_back(std::move(cleaned));
        }
        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1u;
    }

    // Ön geçiş: tüm `task` fonksiyonlarını ve `on <widget>.<event>` bloklarını kaydet
    for (size_t i = 0u; i < m_lines.size(); ++i) {
        const std::string_view l = m_lines[i];
        if (StartsWithKeyword(l, "task")) {
            const std::string_view rest = TrimView(l.substr(4u));
            const size_t lp = rest.find('(');
            const size_t rp = rest.find(')');
            if (lp != std::string_view::npos && rp != std::string_view::npos && lp < rp) {
                VmFunctionDef def;
                def.name = std::string(TrimView(rest.substr(0u, lp)));
                const std::string_view params_sv = TrimView(rest.substr(lp + 1u, rp - (lp + 1u)));
                if (!params_sv.empty()) {
                    for (const std::string& p : SplitTopLevel(params_sv, ',')) {
                        std::string_view pv = TrimView(p);
                        const size_t colon = pv.find(':');
                        if (colon != std::string_view::npos) {
                            pv = TrimView(pv.substr(0u, colon));
                        }
                        if (!pv.empty()) {
                            def.params.emplace_back(pv);
                        }
                    }
                }
                const size_t arrow = FindTopLevelToken(rest.substr(rp + 1u), "->");
                if (arrow != std::string_view::npos) {
                    def.is_inline_expr = true;
                    def.inline_expr    = std::string(TrimView(rest.substr(rp + 1u + arrow + 2u)));
                } else {
                    def.body_start = i + 1u;
                    def.body_end   = FindMatchingEnd(i + 1u, m_lines.size());
                    i              = def.body_end;
                }
                m_functions[def.name] = std::move(def);
            }
        } else if (StartsWithKeyword(l, "on")) {
            const std::string_view rest = TrimView(l.substr(2u));
            const size_t dot = rest.find('.');
            if (dot != std::string_view::npos) {
                VmEventHandlerDef ev;
                ev.widget_name = std::string(TrimView(rest.substr(0u, dot)));
                ev.event_name  = std::string(TrimView(rest.substr(dot + 1u)));
                ev.body_start  = i + 1u;
                ev.body_end    = FindMatchingEnd(i + 1u, m_lines.size());
                i              = ev.body_end;
                m_event_handlers.push_back(std::move(ev));
            }
        }
    }

    // Üst düzey deyimleri yürüt
    (void)ExecuteBlock(0u, m_lines.size());

    // Eğer `task main()` tanımlanmışsa otomatik çağır
    if (m_functions.find("main") != m_functions.end()) {
        (void)InvokeFunction("main", {});
    }

    return 0;
}

void BoostNativeVm::DispatchEvent(std::string_view widget_id, std::string_view event_name) {
    for (const VmEventHandlerDef& ev : m_event_handlers) {
        const bool event_matches =
            (ev.event_name == event_name) ||
            (event_name == "press" && ev.event_name == "click") ||
            (event_name == "click" && ev.event_name == "press");
        if (ev.widget_name == widget_id && event_matches) {
            (void)ExecuteBlock(ev.body_start, ev.body_end);
        }
    }
}

// =============================================================================
// 5. BOOSTBIB2 Ayrıştırıcı ve Kriptografik/CRC64 Bütünlük Doğrulayıcı
// =============================================================================

int32_t ParseAndVerifyBib2(
    const uint8_t* bib_data,
    size_t         bib_size,
    Bib2Package&   out_pkg) {
    out_pkg = Bib2Package{};
    if (bib_data == nullptr || bib_size < 40u) {
        return -2;
    }

    // 1. Sihirli imza: ilk 9 bayt kesinlikle "BOOSTBIB2" olmalıdır.
    static constexpr char kMagic9[9] = {'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B', '2'};
    if (std::memcmp(bib_data, kMagic9, 9u) != 0) {
        return -2;
    }

    // Yardımcı: belirli başlık ofsetinden (magic_len = 16, 12, 10 veya 9) düzeni doğrular.
    const auto TryParseLayout = [&](size_t magic_len, bool crc_in_footer, bool has_ir_len) -> bool {
        const size_t u32_count = has_ir_len ? 7u : 6u;
        const size_t header_base = magic_len + (u32_count * 4u);
        const size_t header_size = crc_in_footer ? header_base : (header_base + 8u);
        const size_t footer_size = crc_in_footer ? 8u : 0u;

        if (bib_size < header_size + footer_size) {
            return false;
        }

        // Magic sonrasındaki dolgu (padding) baytları varsa sıfır olmalıdır.
        for (size_t i = 9u; i < magic_len; ++i) {
            if (bib_data[i] != 0u) {
                return false;
            }
        }

        const uint8_t* meta = bib_data + magic_len;
        const uint32_t version  = ReadU32Le(meta + 0u);
        const uint32_t is_gui   = ReadU32Le(meta + 4u);
        const uint32_t zu_len   = ReadU32Le(meta + 8u);
        const uint32_t mc_len   = ReadU32Le(meta + 12u);
        const uint32_t src_len  = ReadU32Le(meta + 16u);
        const uint32_t bsd_len  = ReadU32Le(meta + 20u);
        const uint32_t ir_len   = has_ir_len ? ReadU32Le(meta + 24u) : 0u;

        if (version != 2u || is_gui > 1u) {
            return false;
        }

        const uint64_t payload_total =
            static_cast<uint64_t>(zu_len) +
            static_cast<uint64_t>(mc_len) +
            static_cast<uint64_t>(src_len) +
            static_cast<uint64_t>(bsd_len) +
            static_cast<uint64_t>(ir_len);

        if (header_size + payload_total + footer_size != static_cast<uint64_t>(bib_size)) {
            return false;
        }

        // CRC-64 bütünlük doğrulaması (tek bit tahrifatında kesinlikle reddeder!)
        uint64_t crc_stored   = 0ull;
        uint64_t crc_computed = 0ull;
        if (crc_in_footer) {
            crc_stored   = ReadU64Le(bib_data + bib_size - 8u);
            crc_computed = boost_crc64(bib_data, bib_size - 8u);
            if (crc_stored != crc_computed) {
                return false;
            }
        } else {
            crc_stored = ReadU64Le(bib_data + header_base);
            const uint64_t payload_crc = boost_crc64(bib_data + header_size, static_cast<size_t>(payload_total));
            if (crc_stored == payload_crc) {
                crc_computed = payload_crc;
            } else {
                // Alternatif: başlığın CRC öncesi + yük üzerinde CRC64 hesaplanmışsa
                std::vector<uint8_t> combined;
                combined.reserve(header_base + static_cast<size_t>(payload_total));
                combined.insert(combined.end(), bib_data, bib_data + header_base);
                combined.insert(combined.end(), bib_data + header_size, bib_data + bib_size);
                crc_computed = boost_crc64(combined.data(), combined.size());
                if (crc_stored != crc_computed) {
                    return false;
                }
            }
        }

        // Zero-Unit bloğu yalnızca '0' ve '1' karakterlerinden oluşmalıdır.
        const uint8_t* payload = bib_data + header_size;
        if (!ValidateZeroUnitBits(payload, zu_len)) {
            return false;
        }

        const uint8_t* src_ptr = payload + zu_len + mc_len;
        const uint8_t* bsd_ptr = src_ptr + src_len;

        out_pkg.version            = version;
        out_pkg.is_gui             = is_gui;
        out_pkg.zero_unit_bits     = zu_len;
        out_pkg.machine_code_bytes = mc_len;
        out_pkg.crc64_stored       = crc_stored;
        out_pkg.crc64_computed     = crc_computed;
        out_pkg.bst_source.assign(reinterpret_cast<const char*>(src_ptr), src_len);
        out_pkg.bsd_source.assign(reinterpret_cast<const char*>(bsd_ptr), bsd_len);
        return true;
    };

    constexpr std::array<size_t, 4u> kMagicLens = {16u, 12u, 10u, 9u};
    for (const bool crc_footer : {true, false}) {
        for (const bool has_ir : {false, true}) {
            for (const size_t mlen : kMagicLens) {
                if (TryParseLayout(mlen, crc_footer, has_ir)) {
                    return 0;
                }
            }
        }
    }

    return -2;
}

// =============================================================================
// 6. Ana Bellekten Yürütme Akışı
// =============================================================================

int32_t RunBibMemoryInternal(
    const uint8_t* bib_data,
    size_t         bib_size,
    int32_t        self_test_mode) {
    if (bib_data == nullptr || bib_size == 0u) {
        return -1;
    }

    Bib2Package pkg;
    const int32_t parse_rc = ParseAndVerifyBib2(bib_data, bib_size, pkg);
    if (parse_rc != 0) {
        return -2;
    }

    boost_runtime_init_utf8();
    (void)boost45_init();

    // RAII koruyucu: fonksiyon hangi yoldan çıkarsa çıksın boost45_shutdown çağrılır.
    struct Boost45Guard {
        ~Boost45Guard() noexcept { boost45_shutdown(); }
    } guard;

    BoostNativeVm vm(self_test_mode);
    const int32_t exec_rc = vm.LoadAndExecuteTopLevel(pkg.bst_source);
    if (exec_rc != 0) {
        return exec_rc;
    }

    // GUI uygulaması ve gömülü .bsd varsa yerel hibrit pencere döngüsünü başlat
    if (pkg.is_gui != 0u && !pkg.bsd_source.empty()) {
        return boost_hybrid_run_gui(
            pkg.bsd_source.c_str(),
            &DispatchGuiEventBridge,
            &vm,
            self_test_mode);
    }

    return 0;
}

} // namespace boost_vm
