//! @file    lib.rs
//! @module  Boost.Security32
//! @purpose Boost IDE 3.0 için 32-bit güvenlik, bütünlük kontrolü (integrity check),
//!          kriptografik özet (hash), sabit zamanlı karşılaştırma (constant-time compare),
//!          PE başlık doğrulama ve işletim sistemi entropisi (CSPRNG) sağlayan C-ABI kütüphanesi.
//! @deps    sha2, hmac, hex; Windows üzerinde sistem kütüphanesi `bcrypt.dll` (`BCryptGenRandom`).

use core::hint::black_box;
use core::slice;
use hmac::{Hmac, Mac};
use sha2::{Digest, Sha256};

/// HMAC-SHA256 için tip takma adı (type alias).
type HmacSha256 = Hmac<Sha256>;

/// Kütüphane sürüm sabiti (`0x0003_0000` = v3.0.0).
pub const SEC32_VERSION: u32 = 0x0003_0000;

/// Başarılı işlem dönüş kodu.
pub const SEC32_OK: i32 = 0;
/// Zorunlu işaretçi (pointer) null olduğunda dönülen hata kodu.
pub const SEC32_ERR_NULL_PTR: i32 = -1;
/// Geçersiz tampon uzunluğu (length) veya sıfır anahtar hatası.
pub const SEC32_ERR_INVALID_LEN: i32 = -2;
/// Geçersiz veri biçimi (ör. eksik MZ başlığı).
pub const SEC32_ERR_INVALID_FORMAT: i32 = -3;
/// PE `e_lfanew` ofsetinin tampon sınırlarını aşması.
pub const SEC32_ERR_PE_OFFSET: i32 = -4;
/// `PE\0\0` imzasının bulunamaması.
pub const SEC32_ERR_PE_SIGNATURE: i32 = -5;
/// Bilinmeyen veya desteklenmeyen PE `Machine` mimarisi.
pub const SEC32_ERR_PE_MACHINE: i32 = -6;
/// Geçersiz PE `OptionalHeader` sihirli değeri (magic).
pub const SEC32_ERR_PE_OPT_MAGIC: i32 = -7;
/// İşletim sistemi CSPRNG kaynağından rastgele bayt üretilememesi.
pub const SEC32_ERR_CSPRNG: i32 = -8;
/// Kriptografik anahtar başlatma hatası.
pub const SEC32_ERR_CRYPTO: i32 = -9;

/// Geçerli 32-bit PE (`PE32`) dönüş kodu.
pub const SEC32_PE32_VALID: i32 = 1;
/// Geçerli 64-bit PE (`PE32+`) dönüş kodu.
pub const SEC32_PE64_VALID: i32 = 2;

/// FNV-1a 32-bit başlangıç taban değeri (offset basis).
const FNV1A_32_OFFSET_BASIS: u32 = 0x811C_9DC5;
/// FNV-1a 32-bit asal çarpanı (prime).
const FNV1A_32_PRIME: u32 = 0x0100_0193;

/// IEEE 802.3 CRC32 yansıtılmış polinomu (`0xEDB8_8320`).
const CRC32_IEEE_POLY: u32 = 0xEDB8_8320;

/// Derleme zamanında (compile-time) üretilen 256 elemanlı IEEE CRC32 arama tablosu (lookup table).
/// Çalışma zamanında bellek tahsisi ve ilk çalıştırma kilidi gerektirmez.
const CRC32_TABLE: [u32; 256] = {
    let mut table = [0u32; 256];
    let mut i = 0usize;
    while i < 256 {
        let mut crc = i as u32;
        let mut bit = 0;
        while bit < 8 {
            if (crc & 1) != 0 {
                crc = (crc >> 1) ^ CRC32_IEEE_POLY;
            } else {
                crc >>= 1;
            }
            bit += 1;
        }
        table[i] = crc;
        i += 1;
    }
    table
};

/// Bilinen PE makine (architecture) tanımlayıcıları.
const IMAGE_FILE_MACHINE_I386: u16 = 0x014C;
const IMAGE_FILE_MACHINE_ARMNT: u16 = 0x01C4;
const IMAGE_FILE_MACHINE_AMD64: u16 = 0x8664;
const IMAGE_FILE_MACHINE_ARM64: u16 = 0xAA64;

/// PE Optional Header sihirli değerleri (magic).
const PE32_MAGIC: u16 = 0x010B;
const PE32_PLUS_MAGIC: u16 = 0x020B;

#[cfg(target_os = "windows")]
/// Windows CNG (`BCryptGenRandom`) için sistem tercihli CSPRNG bayrağı.
const BCRYPT_USE_SYSTEM_PREFERRED_RNG: u32 = 0x0000_0002;

#[cfg(target_os = "windows")]
#[link(name = "bcrypt")]
extern "system" {
    /// Windows kriptografik rastgele sayı üreteci (CSPRNG).
    fn BCryptGenRandom(
        h_algorithm: *mut core::ffi::c_void,
        pb_buffer: *mut u8,
        cb_buffer: u32,
        dw_flags: u32,
    ) -> i32;
}

/// Ham C işaretçisinden güvenli bir salt-okunur dilim (slice) oluşturur.
/// `len == 0` durumunda null işaretçi geçerli kabul edilip boş dilim döndürülür;
/// böylece C/C++ çağıranları boş tampon için `(NULL, 0)` gönderebilir.
///
/// # Safety
/// `len > 0` ise `ptr` en az `len` baytlık geçerli, hizalı ve değiştirilmeyecek belleği göstermelidir.
unsafe fn raw_to_slice<'a>(ptr: *const u8, len: usize) -> Result<&'a [u8], i32> {
    if len == 0 {
        return Ok(&[]);
    }
    if ptr.is_null() {
        return Err(SEC32_ERR_NULL_PTR);
    }
    Ok(slice::from_raw_parts(ptr, len))
}

/// Sabit zamanlı (constant-time) iki bayt dilimi karşılaştırma iç yardımcısı.
/// Derleyicinin erken çıkış (short-circuit) optimizasyonu yapmasını `black_box` ile engeller.
fn ct_equal_internal(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff: u8 = 0;
    for (&x, &y) in a.iter().zip(b.iter()) {
        // Farklı olan her bit akümülatörde OR'lanarak zamanlama yan kanalı (timing side-channel) kapatılır.
        diff |= x ^ y;
    }
    black_box(diff) == 0
}

/// IEEE 802.3 CRC32 hesabının güvenli Rust iç uygulaması.
fn crc32_internal(data: &[u8]) -> u32 {
    let mut crc: u32 = 0xFFFF_FFFF;
    for &byte in data {
        let idx = ((crc ^ (byte as u32)) & 0xFF) as usize;
        crc = (crc >> 8) ^ CRC32_TABLE[idx];
    }
    !crc
}

/// FNV-1a 32-bit özet hesabının güvenli Rust iç uygulaması.
fn fnv1a_32_internal(data: &[u8]) -> u32 {
    let mut hash = FNV1A_32_OFFSET_BASIS;
    for &byte in data {
        // Önce XOR ardından asal çarpım (FNV-1a sırası) daha iyi çığ etkisi (avalanche effect) sağlar.
        hash ^= byte as u32;
        hash = hash.wrapping_mul(FNV1A_32_PRIME);
    }
    hash
}

/// Küçük uçlu (little-endian) `u16` değerini sınır kontrollü okur.
fn read_u16_le(data: &[u8], offset: usize) -> Option<u16> {
    let bytes = data.get(offset..offset.checked_add(2)?)?;
    Some(u16::from_le_bytes([bytes[0], bytes[1]]))
}

/// Küçük uçlu (little-endian) `u32` değerini sınır kontrollü okur.
fn read_u32_le(data: &[u8], offset: usize) -> Option<u32> {
    let bytes = data.get(offset..offset.checked_add(4)?)?;
    Some(u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]))
}

/// İşletim sistemi güvenli rastgele bayt üreteci (CSPRNG) iç uygulaması.
#[cfg(target_os = "windows")]
fn fill_csprng_bytes(out: &mut [u8]) -> Result<(), i32> {
    // BCryptGenRandom tek çağrıda en fazla u32::MAX bayt alır; büyük tamponlar bloklara bölünür.
    for chunk in out.chunks_mut(u32::MAX as usize) {
        let status = unsafe {
            BCryptGenRandom(
                core::ptr::null_mut(),
                chunk.as_mut_ptr(),
                chunk.len() as u32,
                BCRYPT_USE_SYSTEM_PREFERRED_RNG,
            )
        };
        // NTSTATUS >= 0 başarı (STATUS_SUCCESS = 0) anlamına gelir.
        if status < 0 {
            return Err(SEC32_ERR_CSPRNG);
        }
    }
    Ok(())
}

/// Unix tabanlı platformlar için `/dev/urandom` tabanlı CSPRNG yedeği (fallback).
#[cfg(not(target_os = "windows"))]
fn fill_csprng_bytes(out: &mut [u8]) -> Result<(), i32> {
    use std::fs::File;
    use std::io::Read;

    let mut file = File::open("/dev/urandom").map_err(|_| SEC32_ERR_CSPRNG)?;
    file.read_exact(out).map_err(|_| SEC32_ERR_CSPRNG)
}

/// Kütüphane sürümünü döndürür (`0x0003_0000` = v3.0.0).
#[no_mangle]
pub extern "C" fn sec32_version() -> u32 {
    SEC32_VERSION
}

/// Verilen bayt dizisi için IEEE 802.3 CRC32 sağlama toplamını (checksum) hesaplar.
///
/// # Parametreler
/// - `data`: Giriş verisi işaretçisi (`len == 0` ise null olabilir).
/// - `len`: Giriş verisinin bayt uzunluğu.
///
/// # Dönüş
/// CRC32 değeri; `len > 0` iken `data` null ise `0`.
#[no_mangle]
pub extern "C" fn sec32_crc32(data: *const u8, len: usize) -> u32 {
    let slice = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(_) => return 0,
    };
    crc32_internal(slice)
}

/// Verilen bayt dizisi için FNV-1a 32-bit hızlı özet değerini (non-cryptographic hash) hesaplar.
///
/// # Parametreler
/// - `data`: Giriş verisi işaretçisi (`len == 0` ise null olabilir).
/// - `len`: Giriş verisinin bayt uzunluğu.
///
/// # Dönüş
/// FNV-1a 32-bit özeti; `len > 0` iken `data` null ise `0`.
#[no_mangle]
pub extern "C" fn sec32_fnv1a_32(data: *const u8, len: usize) -> u32 {
    let slice = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(_) => return 0,
    };
    fnv1a_32_internal(slice)
}

/// Verilen bayt dizisinin SHA-256 özetini hesaplayıp `out_32` tamponuna yazar.
///
/// # Parametreler
/// - `data`: Özetlenecek veri işaretçisi (`len == 0` ise null olabilir).
/// - `len`: Giriş verisinin bayt uzunluğu.
/// - `out_32`: En az 32 baytlık çıkış tamponu.
///
/// # Dönüş
/// `SEC32_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec32_sha256(data: *const u8, len: usize, out_32: *mut u8) -> i32 {
    if out_32.is_null() {
        return SEC32_ERR_NULL_PTR;
    }
    let slice = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let digest = Sha256::digest(slice);
    unsafe {
        core::ptr::copy_nonoverlapping(digest.as_ptr(), out_32, 32);
    }
    SEC32_OK
}

/// Verilen anahtar ve veri için HMAC-SHA256 kimlik doğrulama kodunu `out_32` tamponuna yazar.
///
/// # Parametreler
/// - `key`, `key_len`: HMAC gizli anahtarı (`key_len == 0` ise `key` null olabilir).
/// - `data`, `data_len`: Doğrulanacak mesaj verisi.
/// - `out_32`: En az 32 baytlık çıkış tamponu.
///
/// # Dönüş
/// `SEC32_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec32_hmac_sha256(
    key: *const u8,
    key_len: usize,
    data: *const u8,
    data_len: usize,
    out_32: *mut u8,
) -> i32 {
    if out_32.is_null() {
        return SEC32_ERR_NULL_PTR;
    }
    let key_slice = match unsafe { raw_to_slice(key, key_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let data_slice = match unsafe { raw_to_slice(data, data_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let mut mac = match HmacSha256::new_from_slice(key_slice) {
        Ok(m) => m,
        Err(_) => return SEC32_ERR_CRYPTO,
    };
    mac.update(data_slice);
    let result = mac.finalize().into_bytes();

    unsafe {
        core::ptr::copy_nonoverlapping(result.as_ptr(), out_32, 32);
    }
    SEC32_OK
}

/// İki bayt dizisini sabit zamanlı (constant-time) olarak karşılaştırır.
///
/// # Dönüş
/// - `1`: İki tampon eşit (veya `len == 0`).
/// - `0`: İki tampon farklı.
/// - `SEC32_ERR_NULL_PTR` (-1): `len > 0` iken işaretçilerden biri null.
#[no_mangle]
pub extern "C" fn sec32_ct_equal(a: *const u8, b: *const u8, len: usize) -> i32 {
    if len == 0 {
        return 1;
    }
    if a.is_null() || b.is_null() {
        return SEC32_ERR_NULL_PTR;
    }
    let sa = unsafe { slice::from_raw_parts(a, len) };
    let sb = unsafe { slice::from_raw_parts(b, len) };
    if ct_equal_internal(sa, sb) {
        1
    } else {
        0
    }
}

/// HMAC-SHA256 sayaç modu (CTR-benzeri) anahtar akışı ile simetrik XOR mühürleme/çözme uygular.
/// Tekrarlayan basit XOR yerine her 32 baytlık blok `HMAC-SHA256(key, nonce || block_index)` ile
/// türetildiği için aynı anahtar + farklı `nonce` kombinasyonları tamamen bağımsız akış üretir.
/// Aynı `nonce` ve anahtarla tekrar çağrıldığında veriyi çözer (in-place `data == out_buf` desteklenir).
///
/// # Dönüş
/// `SEC32_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec32_xor_seal(
    data: *const u8,
    len: usize,
    key: *const u8,
    key_len: usize,
    nonce: u64,
    out_buf: *mut u8,
) -> i32 {
    if key_len == 0 {
        return SEC32_ERR_INVALID_LEN;
    }
    if key.is_null() {
        return SEC32_ERR_NULL_PTR;
    }
    if len == 0 {
        return SEC32_OK;
    }
    if data.is_null() || out_buf.is_null() {
        return SEC32_ERR_NULL_PTR;
    }

    let key_slice = unsafe { slice::from_raw_parts(key, key_len) };
    let nonce_bytes = nonce.to_le_bytes();

    // Rust aliasing UB riskini önlemek için giriş/çıkış dilim yerine ham işaretçi üzerinden blok bazlı işlenir.
    // Böylece çağıran `data == out_buf` (in-place) verdiğinde dahi tanımsız davranış oluşmaz.
    let mut processed = 0usize;
    let mut block_idx = 0u64;

    while processed < len {
        let mut mac = match HmacSha256::new_from_slice(key_slice) {
            Ok(m) => m,
            Err(_) => return SEC32_ERR_CRYPTO,
        };
        mac.update(&nonce_bytes);
        mac.update(&block_idx.to_le_bytes());
        let keystream = mac.finalize().into_bytes();

        let remaining = len - processed;
        let chunk_len = remaining.min(32);

        for i in 0..chunk_len {
            let offset = processed + i;
            unsafe {
                let b = *data.add(offset);
                *out_buf.add(offset) = b ^ keystream[i];
            }
        }

        processed += chunk_len;
        block_idx = block_idx.wrapping_add(1);
    }

    SEC32_OK
}

/// Bellekteki bir tamponun geçerli Windows PE (Portable Executable) başlığına sahip olup olmadığını doğrular.
/// `MZ` imzası, `e_lfanew` sınır güvenliği, `PE\0\0` imzası, bilinen `Machine` kodu ve varsa
/// `OptionalHeader` magic (`0x010B` PE32 / `0x020B` PE32+) denetlenir.
///
/// # Dönüş
/// - `SEC32_PE32_VALID` (1): Geçerli 32-bit PE başlığı.
/// - `SEC32_PE64_VALID` (2): Geçerli 64-bit PE+ başlığı.
/// - Negatif hata kodu: Geçersiz veya bozuk başlık.
#[no_mangle]
pub extern "C" fn sec32_validate_pe_header(data: *const u8, len: usize) -> i32 {
    if data.is_null() {
        return SEC32_ERR_NULL_PTR;
    }
    // DOS başlığı (IMAGE_DOS_HEADER) en az 64 bayt olmalıdır.
    if len < 64 {
        return SEC32_ERR_INVALID_LEN;
    }

    let bytes = unsafe { slice::from_raw_parts(data, len) };

    // DOS "MZ" imzası (0x5A4D little-endian).
    if bytes[0] != b'M' || bytes[1] != b'Z' {
        return SEC32_ERR_INVALID_FORMAT;
    }

    // e_lfanew ofseti 0x3C konumunda 4 baytlık little-endian işaretsiz tam sayıdır.
    let e_lfanew = match read_u32_le(bytes, 0x3C) {
        Some(v) => v as usize,
        None => return SEC32_ERR_PE_OFFSET,
    };

    // En az 4 bayt PE imzası + 20 bayt IMAGE_FILE_HEADER = 24 bayt bulunmalıdır.
    let file_header_end = match e_lfanew.checked_add(24) {
        Some(end) if e_lfanew >= 64 && end <= len => end,
        _ => return SEC32_ERR_PE_OFFSET,
    };

    // "PE\0\0" imzası kontrolü.
    if &bytes[e_lfanew..e_lfanew + 4] != b"PE\0\0" {
        return SEC32_ERR_PE_SIGNATURE;
    }

    let machine = match read_u16_le(bytes, e_lfanew + 4) {
        Some(m) => m,
        None => return SEC32_ERR_PE_OFFSET,
    };

    let known_machine = matches!(
        machine,
        IMAGE_FILE_MACHINE_I386
            | IMAGE_FILE_MACHINE_AMD64
            | IMAGE_FILE_MACHINE_ARMNT
            | IMAGE_FILE_MACHINE_ARM64
    );
    if !known_machine {
        return SEC32_ERR_PE_MACHINE;
    }

    let size_of_opt = match read_u16_le(bytes, e_lfanew + 20) {
        Some(sz) => sz as usize,
        None => return SEC32_ERR_PE_OFFSET,
    };

    // OptionalHeader tanımlıysa ilk 2 baytındaki magic değeri ile PE32 / PE32+ ayrımı yapılır.
    if size_of_opt >= 2 {
        let opt_end = match file_header_end.checked_add(2) {
            Some(end) if end <= len => end,
            _ => return SEC32_ERR_PE_OFFSET,
        };
        let _ = opt_end;
        let magic = match read_u16_le(bytes, file_header_end) {
            Some(m) => m,
            None => return SEC32_ERR_PE_OFFSET,
        };
        return match magic {
            PE32_MAGIC => SEC32_PE32_VALID,
            PE32_PLUS_MAGIC => SEC32_PE64_VALID,
            _ => SEC32_ERR_PE_OPT_MAGIC,
        };
    } else if size_of_opt == 1 {
        // 1 baytlık OptionalHeader geçerli bir PE yapısında olamaz.
        return SEC32_ERR_PE_OPT_MAGIC;
    }

    // Minimal sentetik MZ+PE+COFF başlıklarında (opt_size == 0) Machine mimarisine göre dönülür.
    match machine {
        IMAGE_FILE_MACHINE_AMD64 | IMAGE_FILE_MACHINE_ARM64 => SEC32_PE64_VALID,
        _ => SEC32_PE32_VALID,
    }
}

/// İşletim sistemi güvenli entropi kaynağından (`BCryptGenRandom` / `/dev/urandom`) rastgele bayt doldurur.
///
/// # Dönüş
/// `SEC32_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec32_csprng_bytes(out_buf: *mut u8, len: usize) -> i32 {
    if len == 0 {
        return SEC32_OK;
    }
    if out_buf.is_null() {
        return SEC32_ERR_NULL_PTR;
    }

    let out = unsafe { slice::from_raw_parts_mut(out_buf, len) };
    match fill_csprng_bytes(out) {
        Ok(()) => SEC32_OK,
        Err(code) => code,
    }
}

/// Verilen bayt dizisinin Shannon entropisini (bayt başına bit, `0.0 ..= 8.0`) hesaplar.
/// Sıkıştırılmış, şifrelenmiş veya paketlenmiş (packed) içerikleri tespit etmekte kullanılır.
/// Sıfır heap tahsisi (zero-allocation) ile çalışır.
#[no_mangle]
pub extern "C" fn sec32_entropy_score(data: *const u8, len: usize) -> f64 {
    if data.is_null() || len == 0 {
        return 0.0;
    }
    let slice = unsafe { slice::from_raw_parts(data, len) };

    let mut counts = [0u64; 256];
    for &b in slice {
        counts[b as usize] += 1;
    }

    let total = len as f64;
    let mut entropy = 0.0f64;
    for &c in &counts {
        if c > 0 {
            let p = (c as f64) / total;
            entropy -= p * p.log2();
        }
    }
    // Kayan nokta yuvarlamasında oluşan `-0.0` değerini temiz `0.0` yap.
    if entropy <= 0.0 {
        0.0
    } else if entropy > 8.0 {
        8.0
    } else {
        entropy
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Testler için minimal geçerli PE başlığı üretir.
    fn build_synthetic_pe(machine: u16, opt_magic: u16) -> Vec<u8> {
        let mut buf = vec![0u8; 256];
        buf[0] = b'M';
        buf[1] = b'Z';
        // e_lfanew = 0x80 (128)
        buf[0x3C..0x40].copy_from_slice(&0x80u32.to_le_bytes());
        buf[0x80..0x84].copy_from_slice(b"PE\0\0");
        buf[0x84..0x86].copy_from_slice(&machine.to_le_bytes());
        // SizeOfOptionalHeader
        let opt_size: u16 = if opt_magic == 0 { 0 } else { 0xF0 };
        buf[0x94..0x96].copy_from_slice(&opt_size.to_le_bytes());
        if opt_magic != 0 {
            buf[0x98..0x9A].copy_from_slice(&opt_magic.to_le_bytes());
        }
        buf
    }

    #[test]
    fn test_version() {
        assert_eq!(sec32_version(), 0x0003_0000);
    }

    #[test]
    fn test_crc32_known_vectors() {
        let sample = b"123456789";
        assert_eq!(sec32_crc32(sample.as_ptr(), sample.len()), 0xCBF4_3926);
        assert_eq!(sec32_crc32(core::ptr::null(), 0), 0);
        assert_eq!(sec32_crc32(core::ptr::null(), 10), 0);
    }

    #[test]
    fn test_fnv1a_32_known_vectors() {
        assert_eq!(sec32_fnv1a_32(core::ptr::null(), 0), 0x811C_9DC5);
        assert_eq!(sec32_fnv1a_32(b"foobar".as_ptr(), 6), 0xBF9C_F968);
        assert_eq!(sec32_fnv1a_32(core::ptr::null(), 4), 0);
    }

    #[test]
    fn test_sha256_known_vector() {
        let mut out = [0u8; 32];
        let rc = sec32_sha256(b"abc".as_ptr(), 3, out.as_mut_ptr());
        assert_eq!(rc, SEC32_OK);
        assert_eq!(
            hex::encode(out),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
        // Null çıkış tamponu hata vermeli.
        assert_eq!(
            sec32_sha256(b"abc".as_ptr(), 3, core::ptr::null_mut()),
            SEC32_ERR_NULL_PTR
        );
    }

    #[test]
    fn test_hmac_sha256_rfc4231_vector() {
        let key = [0x0bu8; 20];
        let data = b"Hi There";
        let mut out = [0u8; 32];
        let rc = sec32_hmac_sha256(key.as_ptr(), key.len(), data.as_ptr(), data.len(), out.as_mut_ptr());
        assert_eq!(rc, SEC32_OK);
        assert_eq!(
            hex::encode(out),
            "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
        );
    }

    #[test]
    fn test_ct_equal() {
        let a = b"boost-ide-3-security";
        let b = b"boost-ide-3-security";
        let c = b"boost-ide-3-securitx";
        assert_eq!(sec32_ct_equal(a.as_ptr(), b.as_ptr(), a.len()), 1);
        assert_eq!(sec32_ct_equal(a.as_ptr(), c.as_ptr(), a.len()), 0);
        assert_eq!(sec32_ct_equal(core::ptr::null(), core::ptr::null(), 0), 1);
        assert_eq!(sec32_ct_equal(core::ptr::null(), b.as_ptr(), 4), SEC32_ERR_NULL_PTR);
    }

    #[test]
    fn test_xor_seal_roundtrip_and_inplace() {
        let key = b"super-secret-boost-key-32bytes!!";
        let plaintext = b"Boost IDE 3.0 security32 CTR-HMAC seal payload spanning multiple 32-byte blocks!!";
        let nonce = 0xDEAD_BEEF_CAFE_BABEu64;

        let mut sealed = vec![0u8; plaintext.len()];
        let rc = sec32_xor_seal(
            plaintext.as_ptr(),
            plaintext.len(),
            key.as_ptr(),
            key.len(),
            nonce,
            sealed.as_mut_ptr(),
        );
        assert_eq!(rc, SEC32_OK);
        assert_ne!(sealed.as_slice(), plaintext);

        // Farklı nonce tamamen farklı şifreli çıktı üretmeli.
        let mut sealed_other = vec![0u8; plaintext.len()];
        assert_eq!(
            sec32_xor_seal(
                plaintext.as_ptr(),
                plaintext.len(),
                key.as_ptr(),
                key.len(),
                nonce + 1,
                sealed_other.as_mut_ptr(),
            ),
            SEC32_OK
        );
        assert_ne!(sealed, sealed_other);

        // Yerinde (in-place) çözme doğrulaması.
        let rc_open = sec32_xor_seal(
            sealed.as_ptr(),
            sealed.len(),
            key.as_ptr(),
            key.len(),
            nonce,
            sealed.as_mut_ptr(),
        );
        assert_eq!(rc_open, SEC32_OK);
        assert_eq!(sealed.as_slice(), plaintext);

        // Boş anahtar reddedilmeli.
        assert_eq!(
            sec32_xor_seal(
                plaintext.as_ptr(),
                plaintext.len(),
                key.as_ptr(),
                0,
                nonce,
                sealed.as_mut_ptr(),
            ),
            SEC32_ERR_INVALID_LEN
        );
    }

    #[test]
    fn test_validate_pe_header() {
        let pe32 = build_synthetic_pe(IMAGE_FILE_MACHINE_I386, PE32_MAGIC);
        assert_eq!(sec32_validate_pe_header(pe32.as_ptr(), pe32.len()), SEC32_PE32_VALID);

        let pe64 = build_synthetic_pe(IMAGE_FILE_MACHINE_AMD64, PE32_PLUS_MAGIC);
        assert_eq!(sec32_validate_pe_header(pe64.as_ptr(), pe64.len()), SEC32_PE64_VALID);

        let pe_arm64 = build_synthetic_pe(IMAGE_FILE_MACHINE_ARM64, PE32_PLUS_MAGIC);
        assert_eq!(sec32_validate_pe_header(pe_arm64.as_ptr(), pe_arm64.len()), SEC32_PE64_VALID);

        // Geçersiz MZ.
        let mut bad_mz = pe64.clone();
        bad_mz[0] = b'X';
        assert_eq!(sec32_validate_pe_header(bad_mz.as_ptr(), bad_mz.len()), SEC32_ERR_INVALID_FORMAT);

        // Taşan e_lfanew.
        let mut bad_off = pe64.clone();
        bad_off[0x3C..0x40].copy_from_slice(&0xFFFF_0000u32.to_le_bytes());
        assert_eq!(sec32_validate_pe_header(bad_off.as_ptr(), bad_off.len()), SEC32_ERR_PE_OFFSET);

        // Bozuk PE imzası.
        let mut bad_sig = pe64.clone();
        bad_sig[0x80] = b'Q';
        assert_eq!(sec32_validate_pe_header(bad_sig.as_ptr(), bad_sig.len()), SEC32_ERR_PE_SIGNATURE);

        // Bilinmeyen Machine değeri.
        let bad_mach = build_synthetic_pe(0x1234, PE32_PLUS_MAGIC);
        assert_eq!(sec32_validate_pe_header(bad_mach.as_ptr(), bad_mach.len()), SEC32_ERR_PE_MACHINE);

        // Geçersiz OptionalHeader magic.
        let bad_magic = build_synthetic_pe(IMAGE_FILE_MACHINE_AMD64, 0x9999);
        assert_eq!(sec32_validate_pe_header(bad_magic.as_ptr(), bad_magic.len()), SEC32_ERR_PE_OPT_MAGIC);
    }

    #[test]
    fn test_csprng_and_entropy() {
        let mut buf_a = [0u8; 256];
        let mut buf_b = [0u8; 256];
        assert_eq!(sec32_csprng_bytes(buf_a.as_mut_ptr(), buf_a.len()), SEC32_OK);
        assert_eq!(sec32_csprng_bytes(buf_b.as_mut_ptr(), buf_b.len()), SEC32_OK);
        assert_ne!(buf_a, buf_b);

        // Rastgele 256 bayt yüksek entropi (> 6.0) vermeli.
        let random_entropy = sec32_entropy_score(buf_a.as_ptr(), buf_a.len());
        assert!(random_entropy > 6.0, "Beklenenden düşük entropi: {random_entropy}");

        // Tek tip sıfır tamponu 0.0 entropi vermeli.
        let zeros = [0u8; 128];
        assert_eq!(sec32_entropy_score(zeros.as_ptr(), zeros.len()), 0.0);

        // Tüm 256 bayt değerini eşit içeren tampon tam 8.0 entropi vermeli.
        let uniform: Vec<u8> = (0u8..=255).collect();
        let full_entropy = sec32_entropy_score(uniform.as_ptr(), uniform.len());
        assert!((full_entropy - 8.0).abs() < 1e-9);
    }
}
