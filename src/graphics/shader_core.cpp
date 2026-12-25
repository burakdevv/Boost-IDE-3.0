/**
 * @file    shader_core.cpp
 * @module  Boost.Graphics.Shader (shader.dll)
 * @purpose Direct3D 11 (Shader Model 5.0 - vs_5_0 / ps_5_0) üzerinde AMD Radeon
 *          RX 580 ve uyumlu GPU'lar için derlenebilir yerleşik 2B arayüz quad,
 *          düz/dokulu renk ve yumuşatılmış (anti-aliased) yuvarlatılmış dikdörtgen
 *          SDF HLSL shader kaynak kodunu C-ABI üzerinden sunar.
 *          Bağımlılıklar: boost_graphics.h, <cstddef>, <cstdint>, <cstring>.
 */
#include "boost_graphics.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

/**
 * @brief  Yerleşik 2B arayüz çizimi için derlenebilir HLSL Shader Model 5.0 kaynağı.
 * @note   VSMain (vs_5_0): Piksel koordinatlı 2B dörtgeni (quad) NDC uzayına taşır.
 *         PSMain (ps_5_0): İşaretli uzaklık alanı (SDF) ile pürüzsüz yuvarlatılmış
 *         köşeler, opsiyonel kenarlık (stroke) ve doku örneklemesi uygular.
 *         SampleLevel(..., 0.0f) seçilerek akış kontrolü içi gradyan uyarısı önlenir.
 */
constexpr char kBuiltin2DUiHlsl[] =
R"HLSL(// Boost 2D UI Built-in Shader (HLSL SM 5.0 — Direct3D 11 / RX 580 uyumlu)
cbuffer BoostUiConstants : register(b0)
{
    float4 uViewportAndTime;   // xy: viewport boyutu (px), z: zaman (sn), w: DPI olcegi
    float4 uRectBounds;        // xy: sol-ust konum (px), zw: genislik/yukseklik (px)
    float4 uFillColor;         // rgba dolgu rengi (0.0 .. 1.0)
    float4 uBorderColor;       // rgba kenarlik rengi (0.0 .. 1.0)
    float4 uCornerParams;      // x: kose yaricapi (px), y: kenarlik (px), z: doku aktif (0/1), w: AA genisligi (px)
};

Texture2D    gUiTexture : register(t0);
SamplerState gUiSampler : register(s0);

struct VSInput
{
    float2 position : POSITION;
    float2 texCoord : TEXCOORD0;
    float4 color    : COLOR0;
};

struct PSInput
{
    float4 clipPos  : SV_POSITION;
    float2 texCoord : TEXCOORD0;
    float2 localPos : TEXCOORD1;
    float4 color    : COLOR0;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    float2 viewport = max(uViewportAndTime.xy, float2(1.0f, 1.0f));
    float2 ndc;
    ndc.x = (input.position.x / viewport.x) * 2.0f - 1.0f;
    ndc.y = 1.0f - (input.position.y / viewport.y) * 2.0f;
    output.clipPos  = float4(ndc, 0.0f, 1.0f);
    output.texCoord = input.texCoord;
    output.localPos = input.position - uRectBounds.xy;
    output.color    = input.color;
    return output;
}

float BoostRoundedBoxSdf(float2 p, float2 halfSize, float radius)
{
    float clampedRadius = clamp(radius, 0.0f, min(halfSize.x, halfSize.y));
    float2 q = abs(p) - (halfSize - float2(clampedRadius, clampedRadius));
    return length(max(q, 0.0f)) + min(max(q.x, q.y), 0.0f) - clampedRadius;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    float2 rectSize = max(uRectBounds.zw, float2(1.0f, 1.0f));
    float2 halfSize = rectSize * 0.5f;
    float2 centered = input.localPos - halfSize;

    float radius  = max(uCornerParams.x, 0.0f);
    float border  = max(uCornerParams.y, 0.0f);
    float aaWidth = max(uCornerParams.w, 0.75f);

    float dist = BoostRoundedBoxSdf(centered, halfSize, radius);
    float outerCoverage = 1.0f - smoothstep(-aaWidth, aaWidth, dist);

    float4 baseColor = input.color * uFillColor;
    if (uCornerParams.z > 0.5f)
    {
        baseColor *= gUiTexture.SampleLevel(gUiSampler, input.texCoord, 0.0f);
    }

    float4 finalColor = baseColor;
    if (border > 0.001f)
    {
        float innerCoverage = 1.0f - smoothstep(-aaWidth, aaWidth, dist + border);
        float borderMix = saturate(1.0f - innerCoverage);
        finalColor = lerp(baseColor, uBorderColor, borderMix * uBorderColor.a);
    }

    finalColor.a *= outerCoverage;
    return finalColor;
}
)HLSL";

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_SHADER_API int32_t boost_shader_get_builtin_2d_hlsl(char* out_buf, size_t cap) {
    try {
        // '\0' sonlandırıcı hariç tam kaynak uzunluğu derleme zamanında sabitlenir.
        constexpr size_t kSourceLen = sizeof(kBuiltin2DUiHlsl) - 1u;

        // Çağıran nullptr verirse yalnızca gereken bayt uzunluğu raporlanır.
        if (out_buf == nullptr) {
            return static_cast<int32_t>(kSourceLen);
        }

        // Null-sonlandırıcı dahil kapasite yetmiyorsa tamponu bozmadan hata döndürülür.
        if (cap < (kSourceLen + 1u)) {
            if (cap > 0u) {
                out_buf[0] = '\0';
            }
            return -2;
        }

        std::memcpy(out_buf, kBuiltin2DUiHlsl, kSourceLen + 1u);
        return static_cast<int32_t>(kSourceLen);
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
