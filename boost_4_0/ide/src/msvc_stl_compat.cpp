/**
 * @file    msvc_stl_compat.cpp
 * @module  BoostIDE.Compat
 * @purpose vcpkg ile MSVC 14.50 (vc145) uzerinde derlenen `imgui-node-editor.lib` icindeki
 *          iki eksik vektorlestirilmis STL sembolunu (`__std_rotate`, `__std_unique_8`)
 *          MSVC 14.44 (VS 2022) calisma zamaninda saglar.
 */
#if defined(_MSC_VER) && _MSC_VER < 1950

#include <algorithm>
#include <cstdint>

extern "C" {

/**
 * @brief  [_First, _Mid, _Last) bayt araligini yerinde (in-place) dondurur.
 */
void __std_rotate(void* first, void* mid, void* last) noexcept {
    if (first == nullptr || mid == nullptr || last == nullptr) {
        return;
    }
    auto* f = static_cast<uint8_t*>(first);
    auto* m = static_cast<uint8_t*>(mid);
    auto* l = static_cast<uint8_t*>(last);
    if (f < m && m < l) {
        std::rotate(f, m, l);
    }
}

/**
 * @brief  [_First, _Last) 64-bit eleman araligindaki ardisik yinelenenleri kaldirir.
 * @return Yeni mantiksal bitis isaretcisi.
 */
void* __std_unique_8(void* first, void* last) noexcept {
    if (first == nullptr || last == nullptr || first == last) {
        return last;
    }
    auto* f = static_cast<uint64_t*>(first);
    auto* l = static_cast<uint64_t*>(last);
    return std::unique(f, l);
}

} // extern "C"

#endif // _MSC_VER < 1950
