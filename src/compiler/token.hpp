/**
 * @file    token.hpp
 * @module  Boost.Compiler.Lexer
 * @purpose Boost v1.0 dil çekirdeği (.bst, .bsd, .bsa, .bscx) için kaynak dosya
 *          türlerini, sözcüksel birim (token) sınıflandırmasını ve sıfır kopyalı
 *          (zero-copy) kaynak konum (satır/sütun) veri yapısını tanımlar.
 *          Bağımlılıklar: <cstddef>, <cstdint>, <string_view>.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace boost::compiler {

/**
 * @brief Derleyici hattının (pipeline) desteklediği dört özgün Boost dosya türü.
 */
enum class SourceKind : uint8_t {
    Bst = 0,   // Özgün Boost mantık ve olay betiği (.bst)
    Bsd = 1,   // Arayüz tasarımı ve stil şeması (.bsd)
    Bsa = 2,   // Düşük seviye donanım/bellek/çizim komutları (.bsa)
    Bscx = 3   // JSON/XML tabanlı yapılandırma ve manifest (.bscx)
};

/**
 * @brief Tüm Boost sözdizimleri (.bst v1.0 + geriye dönük v0.1, .bsd, .bsa) için
 *        ortak sözcüksel birim (token) türleri.
 */
enum class TokenKind : uint16_t {
    EndOfFile = 0,
    Invalid,
    Newline,          // Satır sonu ayırıcısı (noktalı virgülsüz .bst/.bsd/.bsa için kritik)

    // Tanımlayıcı ve değişmezler (literals)
    Identifier,
    IntLiteral,
    FloatLiteral,
    StringLiteral,
    ColorLiteral,     // .bsd / .bsa renk değişmezi: #16181D, #2563EB
    DimensionLiteral, // .bsd / .bsa boyut değişmezi: 1280x720, 160x44
    PackageImport,    // .bst paket içe aktarma direktifi: $pack_paketadi

    // Özgün Boost v1.0 (.bst) anahtar sözcükleri
    KwMake,           // make (değiştirilebilir değişken)
    KwLock,           // lock (sabit değer)
    KwTask,           // task (fonksiyon / görev)
    KwEnd,            // end (blok sonu)
    KwWhen,           // when (koşul)
    KwOtherwise,      // otherwise (değilse / otherwise when)
    KwRepeat,         // repeat (aralık döngüsü)
    KwIn,             // in (repeat i in 1..10)
    KwKeep,           // keep (while döngüsü)
    KwShow,           // show (UTF-8 çıktı)
    KwGive,           // give (dönüş / return)
    KwOn,             // on (GUI olay bağlama: on btn.press)
    KwWait,           // wait (milisaniye bekleme: wait 250)
    KwUse,            // use (tasarım dosyası referansı: use "app.bsd")
    KwAnimate,        // animate (60 FPS ease-out animasyon: animate btn.at -> (x, y) in 200)

    // Geriye dönük uyumlu C-tarzı (.bst v0.1) anahtar sözcükleri
    KwInt,
    KwFloat,
    KwBool,
    KwString,
    KwVoid,
    KwLet,
    KwIf,
    KwElse,
    KwWhile,
    KwFor,
    KwReturn,
    KwBreak,
    KwContinue,
    KwTrue,
    KwFalse,
    KwPrint,
    KwPrintln,

    // .bsd (tasarım) anahtar sözcükleri
    KwScreen,
    KwStyle,
    KwComponent,
    KwPanel,
    KwButton,
    KwLabel,
    KwInput,
    KwBox,

    // .bsa (düşük seviye donanım/çizim) anahtar sözcükleri
    KwBuffer,
    KwShader,
    KwDraw,

    // Noktalama işaretleri (punctuation)
    LParen,           // (
    RParen,           // )
    LBrace,           // {
    RBrace,           // }
    LBracket,         // [
    RBracket,         // ]
    Comma,            // ,
    Semicolon,        // ;
    Colon,            // :
    Dot,              // .
    DotDot,           // .. (aralık operatörü: 1..10)
    Arrow,            // -> (tek satırlık görev gövdesi)

    // Operatörler
    Plus,             // +
    Minus,            // -
    Star,             // *
    Slash,            // /
    Percent,          // %
    PlusPlus,         // ++
    MinusMinus,       // --
    Assign,           // =
    PlusAssign,       // +=
    MinusAssign,      // -=
    StarAssign,       // *=
    SlashAssign,      // /=
    Equal,            // ==
    NotEqual,         // !=
    Less,             // <
    LessEqual,        // <=
    Greater,          // >
    GreaterEqual,     // >=
    AndAnd,           // && veya and
    OrOr,             // || veya or
    Bang              // ! veya not
};

/**
 * @brief  Kaynak metin üzerinde sıfır kopyalı (zero-copy) dilim tutan token kaydı.
 * @note   Sahiplik (ownership): lexeme kaynak tampona salt-okunur görünüm verir;
 *         çağıran taraf kaynak tamponu ayrıştırma (parsing) bitene kadar canlı tutmalıdır.
 *         İş parçacığı güvenliği (thread-safety): Salt değer tipidir (POD/trivially copyable).
 */
struct Token {
    TokenKind kind = TokenKind::EndOfFile;
    std::string_view lexeme{};
    uint32_t line = 1u;
    uint32_t column = 1u;
};

} // namespace boost::compiler
