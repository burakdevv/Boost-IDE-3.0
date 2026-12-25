/**
 * @file    ast.hpp
 * @module  Boost.Compiler.AST
 * @purpose .bst, .bsd, .bsa ve .bscx kaynak kodları için soyut sözdizimi ağacı (AST)
 *          düğüm yapılarını ve _mym.dll arena belleği üzerinde sıfır yıkıcı maliyetli
 *          (trivially destructible) tahsis yardımcılarını tanımlar.
 *          Bağımlılıklar: boost_mym.h, token.hpp, <cstddef>, <cstdint>, <cstring>,
 *          <new>, <string_view>, <type_traits>.
 */
#pragma once

#include "boost_mym.h"
#include "token.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>
#include <type_traits>

namespace boost::compiler {

/**
 * @brief  _mym.dll arenası üzerinde yalnızca trivially-destructible düğüm, dizi ve
 *         metin tahsisi yapan sahipsiz (non-owning) yardımcı görünüm.
 * @note   Yaşam döngüsü: Arenanın kendisi dışarıdaki RAII ScopedArena tarafından yönetilir;
 *         bu sınıf tek başına bellek serbest bırakmaz. Tek izlek (single-thread) kullanımı içindir.
 */
class ArenaBuilder {
public:
    explicit ArenaBuilder(BoostArenaHandle arena) noexcept : m_arena(arena) {}

    /**
     * @brief  Arenadan hizalanmış tek bir AST düğümü ayırır ve placement-new ile kurar.
     * @return Kurulmuş düğüm işaretçisi; arena bellek tahsisi başarısızsa nullptr.
     */
    template <typename T>
    T* Make() noexcept {
        // Arena toplu sıfırlama/yok etme kullandığından yıkıcı çağrısı gerektiren tipler yasaktır.
        static_assert(std::is_trivially_destructible_v<T>,
                      "Arena AST düğümleri trivially destructible olmalıdır.");
        void* mem = boost_arena_alloc_aligned(m_arena, sizeof(T), alignof(T));
        if (mem == nullptr) {
            return nullptr;
        }
        return new (mem) T();
    }

    /**
     * @brief  Arenadan count elemanlı, tip hizalamasına uygun bitişik dizi ayırır.
     * @param  count Ayrılacak eleman sayısı.
     * @return Dizi başlangıç adresi; count == 0, taşma veya yetersiz bellekte nullptr.
     */
    template <typename T>
    T* AllocArray(size_t count) noexcept {
        static_assert(std::is_trivially_destructible_v<T>,
                      "Arena dizi elemanları trivially destructible olmalıdır.");
        if (count == 0u) {
            return nullptr;
        }
        // Çarpım taşmasını (integer overflow) tahsis öncesi engeller.
        if (count > (SIZE_MAX / sizeof(T))) {
            return nullptr;
        }
        void* mem = boost_arena_alloc_aligned(m_arena, sizeof(T) * count, alignof(T));
        if (mem == nullptr) {
            return nullptr;
        }
        return static_cast<T*>(mem);
    }

    /**
     * @brief  Verilen metin dilimini arenaya null-sonlandırmalı olarak kopyalar.
     * @param  src Kopyalanacak UTF-8 metin görünümü.
     * @return Arena içi salt-okunur string_view; bellek hatasında boş görünüm.
     */
    std::string_view CopyString(std::string_view src) noexcept {
        if (src.size() == SIZE_MAX) {
            return {};
        }
        char* buf = static_cast<char*>(boost_arena_alloc_aligned(m_arena, src.size() + 1u, 1u));
        if (buf == nullptr) {
            return {};
        }
        if (!src.empty()) {
            std::memcpy(buf, src.data(), src.size());
        }
        buf[src.size()] = '\0';
        return std::string_view(buf, src.size());
    }

private:
    BoostArenaHandle m_arena;
};

// =============================================================================
// 1. .bst (Özgün Boost v1.0 + Geriye Dönük v0.1 Mantık) AST Düğümleri
// =============================================================================

/// @brief Değişken, parametre ve fonksiyon dönüş tipleri.
enum class BstTypeKind : uint8_t {
    Inferred = 0, // make / lock / let / tipsiz task parametresi (-> auto)
    Int,
    Float,
    Bool,
    String,
    Void
};

/// @brief İfade (expression) düğüm türleri.
enum class ExprKind : uint8_t {
    IntLiteral = 0,
    FloatLiteral,
    StringLiteral,
    BoolLiteral,
    Identifier,
    MemberAccess, // nesne.uye (ör. lbl_durum.text, ayar.boyut)
    IndexAccess,  // nesne[anahtar] (ör. ayar["tema"])
    MethodCall,   // nesne.metod(arg...) (ör. ayar.var_mi("tema"), ayar.sil("tema"))
    DictLiteral,  // {"tema": "koyu", "port": 8080} veya {}
    Unary,
    Postfix,
    Binary,
    Assign,       // ident = expr, nesne.uye = expr veya nesne[anahtar] = expr
    Call          // fn(a, b)
};

struct ExprNode;

/// @brief Sözlük değişmezi (DictLiteral) içindeki tek bir anahtar-değer çifti (trivially destructible).
struct DictEntryAst {
    ExprNode* key = nullptr;
    ExprNode* value = nullptr;
};

/**
 * @brief .bst ifade ağacı düğümü (arena tahsisli, trivially destructible).
 */
struct ExprNode {
    ExprKind kind = ExprKind::IntLiteral;
    uint32_t line = 1u;
    uint32_t column = 1u;

    // Değişmez, tanımlayıcı, üye adı veya çağrı hedefi metni
    std::string_view text{};
    bool bool_value = false;

    // Tekli/ikili operatör ve alt ifadeler
    TokenKind op = TokenKind::Invalid;
    ExprNode* left = nullptr;
    ExprNode* right = nullptr;

    // Fonksiyon/metod çağrısı argümanları (arenada bitişik dizi)
    ExprNode** args = nullptr;
    size_t arg_count = 0u;

    // Sözlük değişmezi (DictLiteral) girişleri (arenada bitişik dizi)
    DictEntryAst* dict_entries = nullptr;
    size_t dict_entry_count = 0u;
};

/// @brief `animate` deyiminin hedeflediği görsel bileşen özelliği.
enum class AnimatePropKind : uint8_t {
    Pos = 0,  // <widget>.at -> (x, y) in <ms>
    Size = 1, // <widget>.size -> (w, h) in <ms>
    Fill = 2  // <widget>.fill -> #RRGGBB in <ms>
};

/// @brief Deyim (statement) düğüm türleri.
enum class StmtKind : uint8_t {
    Block = 0,
    VarDecl,      // make / lock / let / int x = ...
    ExprStmt,
    If,           // when / otherwise / if / else
    While,        // keep / while
    For,          // C-tarzı for (...)
    RepeatRange,  // repeat i in start..end
    Return,       // give / return
    Break,
    Continue,
    Print,        // show / print / println
    OnEvent,      // on widget.event ... end
    Wait,         // wait <ms>
    Use,          // use "dosya.bsd"
    Animate,      // animate <widget>.<prop> -> <target> in <ms>
    ImportPkg     // !paket_adi veya $pack_paketadi
};

/**
 * @brief .bst deyim ağacı düğümü (arena tahsisli, trivially destructible).
 */
struct StmtNode {
    StmtKind kind = StmtKind::Block;
    uint32_t line = 1u;
    uint32_t column = 1u;

    // Blok deyimleri (arenada bitişik işaretçi dizisi)
    StmtNode** statements = nullptr;
    size_t statement_count = 0u;

    // Değişken / sabit bildirimi ve repeat döngü değişkeni
    BstTypeKind var_type = BstTypeKind::Inferred;
    bool is_const = false; // lock anahtar sözcüğü için true
    std::string_view var_name{};
    ExprNode* init_expr = nullptr;

    // İfade / give / koşul / aralık başlangıcı
    ExprNode* expr = nullptr;
    StmtNode* then_branch = nullptr;
    StmtNode* else_branch = nullptr;

    // for ve repeat aralık döngüsü bileşenleri
    StmtNode* for_init = nullptr;
    ExprNode* for_cond = nullptr; // repeat için üst sınır (end) ifadesi olarak da kullanılır
    ExprNode* for_step = nullptr;
    StmtNode* loop_body = nullptr;

    // show / print / println argümanları
    bool print_newline = true;
    ExprNode** print_args = nullptr;
    size_t print_arg_count = 0u;

    // on <widget_id>.<event_name> olay bağlama bilgileri
    std::string_view event_widget{};
    std::string_view event_name{};

    // use "dosya.bsd" tasarım referansı yolu
    std::string_view use_path{};

    // !paket_adi / $pack_paketadi içe aktarılan paket kimliği
    std::string_view import_pkg_name{};

    // animate <widget>.<prop> -> <hedef> in <ms> bilgileri
    AnimatePropKind anim_prop = AnimatePropKind::Pos;
    std::string_view anim_widget{};
    ExprNode* anim_x = nullptr;
    ExprNode* anim_y = nullptr;
    uint32_t anim_color_rgb = 0u;
    ExprNode* anim_duration_ms = nullptr;
};

/// @brief Fonksiyon / görev parametre kaydı.
struct ParamDecl {
    BstTypeKind type = BstTypeKind::Inferred;
    std::string_view name{};
};

/// @brief Fonksiyon (task veya C-tarzı) bildirimi.
struct FunctionDecl {
    BstTypeKind return_type = BstTypeKind::Inferred;
    std::string_view name{};
    ParamDecl* params = nullptr;
    size_t param_count = 0u;
    StmtNode* body = nullptr;
    bool is_arrow_task = false;
    uint32_t line = 1u;
    uint32_t column = 1u;
};

/**
 * @brief Üst düzey .bst program kökü.
 * @note  pre_globals görevlerden önceki bildirimleri, post_globals görevlerden sonraki
 *        üst düzey bildirimleri, top_statements ise fonksiyon dışı çalıştırılabilir
 *        deyimleri (otomatik int main() içine sarılacak) taşır.
 */
struct BstProgramAst {
    StmtNode** import_directives = nullptr;
    size_t import_directive_count = 0u;
    StmtNode** use_directives = nullptr;
    size_t use_directive_count = 0u;
    StmtNode** globals = nullptr;
    size_t global_count = 0u;
    FunctionDecl** functions = nullptr;
    size_t function_count = 0u;
    StmtNode** post_globals = nullptr;
    size_t post_global_count = 0u;
    StmtNode** top_statements = nullptr;
    size_t top_statement_count = 0u;
};

// =============================================================================
// 2. .bsd (Boost Style & Design — Tasarım Modu Senkronlu UI Şeması) AST Düğümleri
// =============================================================================

/// @brief .bsd özellik çifti (ör. size: 1280x720, fill: #2563EB).
struct BsdProperty {
    std::string_view key{};
    std::string_view value{};
    uint32_t line = 1u;
};

/// @brief .bsd stil bloğu (style ThemeDark { ... }).
struct BsdStyleBlock {
    std::string_view name{};
    BsdProperty* properties = nullptr;
    size_t property_count = 0u;
    uint32_t line = 1u;
};

/// @brief .bsd bileşen / ekran / kontrol düğümü (screen, panel, button, label, input, box, component).
struct BsdUiNode {
    std::string_view kind{};
    std::string_view name{};
    BsdProperty* properties = nullptr;
    size_t property_count = 0u;
    BsdUiNode** children = nullptr;
    size_t child_count = 0u;
    uint32_t line = 1u;
};

/// @brief .bsd belge kökü.
struct BsdDocumentAst {
    BsdStyleBlock** styles = nullptr;
    size_t style_count = 0u;
    BsdUiNode** components = nullptr;
    size_t component_count = 0u;
};

// =============================================================================
// 3. .bsa (Düşük Seviye Donanım / Bellek / GPU-CPU Çizim Komutları) AST Düğümleri
// =============================================================================

/// @brief .bsa komut parametresi (ör. size: 1280x720, color: #2563EB).
struct BsaParam {
    std::string_view key{};
    std::string_view value{};
    uint32_t line = 1u;
};

/// @brief Tek bir .bsa komutu (buffer, shader, draw vb.).
struct BsaCommand {
    std::string_view op_kind{};
    std::string_view name{};
    BsaParam* params = nullptr;
    size_t param_count = 0u;
    uint32_t line = 1u;
};

/// @brief .bsa program kökü.
struct BsaProgramAst {
    BsaCommand** commands = nullptr;
    size_t command_count = 0u;
};

// =============================================================================
// 4. .bscx (JSON / XML Tabanlı Yapılandırma ve Manifest) AST Düğümleri
// =============================================================================

/// @brief .bscx manifest kaynağının biçimi.
enum class BscxFormat : uint8_t {
    Json = 0,
    Xml = 1
};

/// @brief .bscx değer türü sınıflandırması.
enum class BscxValueKind : uint8_t {
    String = 0,
    Number,
    Bool,
    Null,
    Section
};

/// @brief Düzleştirilmiş nokta yollu (dotted-path) .bscx yapılandırma kaydı.
struct BscxEntry {
    std::string_view key{};
    std::string_view value{};
    BscxValueKind value_kind = BscxValueKind::String;
    uint32_t line = 1u;
};

/// @brief .bscx manifest belge kökü.
struct BscxDocumentAst {
    BscxFormat format = BscxFormat::Json;
    std::string_view root_name{};
    BscxEntry* entries = nullptr;
    size_t entry_count = 0u;
};

} // namespace boost::compiler
