//! @file    lib.rs
//! @module  Boost.Security64
//! @purpose Boost IDE 3.0 için 64-bit bütünlük (CRC64-ECMA), akışlı dosya SHA-256,
//!          PBKDF2-HMAC-SHA256 anahtar türetme, manifest imza doğrulama, PE64 güvenlik
//!          analizi ve Encrypt-then-MAC (HMAC-SHA256) paket mühürleme/çözme C-ABI kütüphanesi.
//! @deps    sha2, hmac, hex; Windows üzerinde `bcrypt.dll` (`BCryptGenRandom`).

use core::ffi::c_char;
use core::hint::black_box;
use core::slice;
use hmac::{Hmac, Mac};
use sha2::{Digest, Sha256};
use std::ffi::CStr;
use std::fs::File;
use std::io::{Read, Seek, SeekFrom};

/// HMAC-SHA256 için tip takma adı (type alias).
type HmacSha256 = Hmac<Sha256>;

/// Kütüphane sürüm sabiti (`0x0000_0003_0000_0000` = v3.0.0.0).
pub const SEC64_VERSION: u64 = 0x0000_0003_0000_0000;

/// Başarılı işlem dönüş kodu.
pub const SEC64_OK: i32 = 0;
/// Zorunlu işaretçi (pointer) null olduğunda dönülen hata kodu.
pub const SEC64_ERR_NULL_PTR: i32 = -1;
/// Geçersiz uzunluk, iterasyon veya argüman.
pub const SEC64_ERR_INVALID_ARG: i32 = -2;
/// Geçersiz UTF-8 dosya yolu veya hex biçimi.
pub const SEC64_ERR_INVALID_FORMAT: i32 = -3;
/// Dosya okuma / açma (I/O) hatası.
pub const SEC64_ERR_IO: i32 = -4;
/// İşletim sistemi CSPRNG hatası.
pub const SEC64_ERR_CSPRNG: i32 = -5;
/// Çıkış tamponu yetersiz kapasiteye sahip.
pub const SEC64_ERR_BUFFER_TOO_SMALL: i32 = -6;
/// Paket bütünlük etiketi (HMAC tag) veya doğrulama başarısız (kurcalama tespiti).
pub const SEC64_ERR_AUTH_FAILED: i32 = -7;
/// Kriptografik anahtar/işlem hatası.
pub const SEC64_ERR_CRYPTO: i32 = -8;
/// İkili dosya (binary) güvenlik / PE64 doğrulama hatası.
pub const SEC64_ERR_BINARY_UNSAFE: i32 = -9;

/// PE64 doğrulaması geçti, normal entropi aralığında.
pub const SEC64_BINARY_SAFE: i32 = 1;
/// PE64 doğrulaması geçti ancak yüksek entropi tespit edildi (paketli/şifreli olabilir).
pub const SEC64_BINARY_HIGH_ENTROPY: i32 = 2;

/// Akışlı dosya okuma tampon boyutu (64 KiB — düşük RAM tüketimi, yüksek disk verimi).
const IO_CHUNK_SIZE: usize = 64 * 1024;
/// `sec64_verify_binary_safe` için izin verilen en küçük ve en büyük PE64 dosya boyutları.
const PE64_MIN_BYTES: u64 = 264;
const PE64_MAX_BYTES: u64 = 512 * 1024 * 1024; // 512 MiB üst sınırı.
/// Yüksek entropi uyarı eşiği (bit/bayt).
const HIGH_ENTROPY_THRESHOLD: f64 = 7.85;

/// Mühürlü paket (sealed packet) biçim sabitleri.
const PACKET_MAGIC: &[u8; 4] = b"BST6";
const PACKET_VERSION: u8 = 0x01;
const PACKET_NONCE_LEN: usize = 16;
const PACKET_HEADER_LEN: usize = 4 + 1 + 3 + PACKET_NONCE_LEN + 8; // 32 bayt.
const PACKET_TAG_LEN: usize = 32;
const PACKET_OVERHEAD: usize = PACKET_HEADER_LEN + PACKET_TAG_LEN; // 64 bayt.

/// Anahtardan şifreleme ve MAC alt anahtarlarını (subkey) ayıran alan etiketleri.
const DOMAIN_ENC_KEY: &[u8] = b"BOOST-SEC64-ENC-V1";
const DOMAIN_MAC_KEY: &[u8] = b"BOOST-SEC64-MAC-V1";

/// ECMA-182 CRC-64 polinomu (yansıtmasız / MSB-first).
/// Standart doğrulama vektörü: `"123456789"` -> `0x6C40_DF5F_0B49_7347`.
const CRC64_ECMA_POLY: u64 = 0x42F0_E1EB_A9EA_3693;

/// Derleme zamanında üretilen 256 elemanlı CRC-64/ECMA-182 arama tablosu.
const CRC64_ECMA_TABLE: [u64; 256] = {
    let mut table = [0u64; 256];
    let mut i = 0usize;
    while i < 256 {
        let mut crc = (i as u64) << 56;
        let mut bit = 0;
        while bit < 8 {
            if (crc & (1u64 << 63)) != 0 {
                crc = (crc << 1) ^ CRC64_ECMA_POLY;
            } else {
                crc <<= 1;
            }
            bit += 1;
        }
        table[i] = crc;
        i += 1;
    }
    table
};

/// Bilinen 64-bit PE makine kodları ve OptionalHeader magic sabiti.
const IMAGE_FILE_MACHINE_AMD64: u16 = 0x8664;
const IMAGE_FILE_MACHINE_ARM64: u16 = 0xAA64;
const PE32_PLUS_MAGIC: u16 = 0x020B;

#[cfg(target_os = "windows")]
const BCRYPT_USE_SYSTEM_PREFERRED_RNG: u32 = 0x0000_0002;

#[cfg(target_os = "windows")]
#[link(name = "bcrypt")]
extern "system" {
    fn BCryptGenRandom(
        h_algorithm: *mut core::ffi::c_void,
        pb_buffer: *mut u8,
        cb_buffer: u32,
        dw_flags: u32,
    ) -> i32;
}

/// Ham C işaretçisinden salt-okunur dilim üretir (`len == 0` için null geçerlidir).
///
/// # Safety
/// `len > 0` ise `ptr` en az `len` baytlık geçerli belleği göstermelidir.
unsafe fn raw_to_slice<'a>(ptr: *const u8, len: usize) -> Result<&'a [u8], i32> {
    if len == 0 {
        return Ok(&[]);
    }
    if ptr.is_null() {
        return Err(SEC64_ERR_NULL_PTR);
    }
    Ok(slice::from_raw_parts(ptr, len))
}

/// NUL sonlandırmalı UTF-8 C dizesini güvenli Rust `&str` dilimine çevirir.
///
/// # Safety
/// `ptr` geçerli ve NUL karakteriyle sonlanmış bir C dizesini göstermelidir.
unsafe fn cstr_to_str<'a>(ptr: *const c_char) -> Result<&'a str, i32> {
    if ptr.is_null() {
        return Err(SEC64_ERR_NULL_PTR);
    }
    let s = CStr::from_ptr(ptr)
        .to_str()
        .map_err(|_| SEC64_ERR_INVALID_FORMAT)?;
    if s.is_empty() {
        return Err(SEC64_ERR_INVALID_ARG);
    }
    Ok(s)
}

/// Sabit zamanlı bayt karşılaştırması.
fn ct_equal_internal(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff: u8 = 0;
    for (&x, &y) in a.iter().zip(b.iter()) {
        diff |= x ^ y;
    }
    black_box(diff) == 0
}

/// İşletim sistemi güvenli rastgele bayt doldurucu.
#[cfg(target_os = "windows")]
fn fill_csprng(out: &mut [u8]) -> Result<(), i32> {
    for chunk in out.chunks_mut(u32::MAX as usize) {
        let status = unsafe {
            BCryptGenRandom(
                core::ptr::null_mut(),
                chunk.as_mut_ptr(),
                chunk.len() as u32,
                BCRYPT_USE_SYSTEM_PREFERRED_RNG,
            )
        };
        if status < 0 {
            return Err(SEC64_ERR_CSPRNG);
        }
    }
    Ok(())
}

#[cfg(not(target_os = "windows"))]
fn fill_csprng(out: &mut [u8]) -> Result<(), i32> {
    let mut file = File::open("/dev/urandom").map_err(|_| SEC64_ERR_CSPRNG)?;
    file.read_exact(out).map_err(|_| SEC64_ERR_CSPRNG)
}

/// Ana anahtardan belirli alan etiketi (domain separation) ile 32 baytlık alt anahtar türetir.
fn derive_subkey(master_key: &[u8], domain: &[u8]) -> Result<[u8; 32], i32> {
    let mut mac = HmacSha256::new_from_slice(master_key).map_err(|_| SEC64_ERR_CRYPTO)?;
    mac.update(domain);
    let mut key = [0u8; 32];
    key.copy_from_slice(&mac.finalize().into_bytes());
    Ok(key)
}

/// HMAC-SHA256 CTR-benzeri anahtar akışıyla kaynak dilimi hedef dilime XOR'lar.
fn apply_ctr_stream(enc_key: &[u8; 32], nonce: &[u8; PACKET_NONCE_LEN], src: &[u8], dst: &mut [u8]) -> Result<(), i32> {
    let mut processed = 0usize;
    let mut block_idx = 0u64;
    while processed < src.len() {
        let mut mac = HmacSha256::new_from_slice(enc_key).map_err(|_| SEC64_ERR_CRYPTO)?;
        mac.update(nonce);
        mac.update(&block_idx.to_le_bytes());
        let stream = mac.finalize().into_bytes();

        let chunk_len = (src.len() - processed).min(32);
        for i in 0..chunk_len {
            dst[processed + i] = src[processed + i] ^ stream[i];
        }
        processed += chunk_len;
        block_idx = block_idx.wrapping_add(1);
    }
    Ok(())
}

/// `u16` değerini küçük uçlu ve sınır kontrollü okur.
fn read_u16_le(data: &[u8], offset: usize) -> Option<u16> {
    let b = data.get(offset..offset.checked_add(2)?)?;
    Some(u16::from_le_bytes([b[0], b[1]]))
}

/// `u32` değerini küçük uçlu ve sınır kontrollü okur.
fn read_u32_le(data: &[u8], offset: usize) -> Option<u32> {
    let b = data.get(offset..offset.checked_add(4)?)?;
    Some(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
}

/// RFC 2898 PBKDF2-HMAC-SHA256 ile 32 baytlık tek blok (DKLen=32) anahtar türetme.
fn pbkdf2_hmac_sha256_32(password: &[u8], salt: &[u8], iterations: u32) -> Result<[u8; 32], i32> {
    if iterations == 0 {
        return Err(SEC64_ERR_INVALID_ARG);
    }

    // Anahtar nesnesini döngü dışında bir kez kurmak ağır iterasyonlarda büyük hız kazandırır.
    let base_mac = HmacSha256::new_from_slice(password).map_err(|_| SEC64_ERR_CRYPTO)?;

    // U_1 = PRF(Password, Salt || INT_32_BE(1))
    let mut mac = base_mac.clone();
    mac.update(salt);
    mac.update(&1u32.to_be_bytes());
    let mut u = [0u8; 32];
    u.copy_from_slice(&mac.finalize().into_bytes());
    let mut derived = u;

    // T_1 = U_1 ^ U_2 ^ ... ^ U_c
    for _ in 1..iterations {
        let mut iter_mac = base_mac.clone();
        iter_mac.update(&u);
        u.copy_from_slice(&iter_mac.finalize().into_bytes());
        for i in 0..32 {
            derived[i] ^= u[i];
        }
    }

    Ok(derived)
}

/// Dosya üzerinden akışlı (streaming) Shannon entropisi hesaplar (64 KiB tampon).
fn compute_file_entropy(file: &mut File) -> Result<f64, i32> {
    file.seek(SeekFrom::Start(0)).map_err(|_| SEC64_ERR_IO)?;
    let mut counts = [0u64; 256];
    let mut total = 0u64;
    let mut buf = vec![0u8; IO_CHUNK_SIZE];

    loop {
        let n = file.read(&mut buf).map_err(|_| SEC64_ERR_IO)?;
        if n == 0 {
            break;
        }
        for &b in &buf[..n] {
            counts[b as usize] += 1;
        }
        total += n as u64;
    }

    if total == 0 {
        return Ok(0.0);
    }

    let total_f = total as f64;
    let mut entropy = 0.0f64;
    for &c in &counts {
        if c > 0 {
            let p = (c as f64) / total_f;
            entropy -= p * p.log2();
        }
    }
    Ok(entropy.clamp(0.0, 8.0))
}

/// Kütüphane sürümünü döndürür (`0x0000_0003_0000_0000` = v3.0.0.0).
#[no_mangle]
pub extern "C" fn sec64_version() -> u64 {
    SEC64_VERSION
}

/// Verilen bayt dizisi için CRC-64/ECMA-182 sağlama toplamını hesaplar.
///
/// # Dönüş
/// 64-bit CRC-64/ECMA-182 değeri (`len > 0` iken `data` null ise `0`).
#[no_mangle]
pub extern "C" fn sec64_crc64_ecma(data: *const u8, len: usize) -> u64 {
    let slice = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(_) => return 0,
    };

    let mut crc = 0u64;
    for &byte in slice {
        let idx = (((crc >> 56) as u8) ^ byte) as usize;
        crc = (crc << 8) ^ CRC64_ECMA_TABLE[idx];
    }
    crc
}

/// Belirtilen dosyanın SHA-256 özetini akışlı olarak hesaplar ve `out_hex_65` tamponuna
/// 64 küçük harf onaltılık (hex) karakter + NUL (`\0`) olarak yazar.
///
/// # Dönüş
/// `SEC64_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec64_sha256_file(path_utf8: *const c_char, out_hex_65: *mut c_char) -> i32 {
    if out_hex_65.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    let path = match unsafe { cstr_to_str(path_utf8) } {
        Ok(p) => p,
        Err(code) => return code,
    };

    let mut file = match File::open(path) {
        Ok(f) => f,
        Err(_) => return SEC64_ERR_IO,
    };

    // Büyük dosyaları belleğe tamamen yüklememek için 64 KiB bloklarla okuma yapılır.
    let mut hasher = Sha256::new();
    let mut buf = vec![0u8; IO_CHUNK_SIZE];
    loop {
        let read_n = match file.read(&mut buf) {
            Ok(n) => n,
            Err(_) => return SEC64_ERR_IO,
        };
        if read_n == 0 {
            break;
        }
        hasher.update(&buf[..read_n]);
    }

    let digest = hasher.finalize();
    let hex_str = hex::encode(digest);
    debug_assert_eq!(hex_str.len(), 64);

    unsafe {
        core::ptr::copy_nonoverlapping(hex_str.as_ptr(), out_hex_65 as *mut u8, 64);
        *(out_hex_65 as *mut u8).add(64) = 0;
    }
    SEC64_OK
}

/// Bellekteki bayt dizisinin SHA-256 özetini `out_32` tamponuna yazar.
#[no_mangle]
pub extern "C" fn sec64_sha256_bytes(data: *const u8, len: usize, out_32: *mut u8) -> i32 {
    if out_32.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    let slice = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let digest = Sha256::digest(slice);
    unsafe {
        core::ptr::copy_nonoverlapping(digest.as_ptr(), out_32, 32);
    }
    SEC64_OK
}

/// Verilen anahtar ve veri için HMAC-SHA256 değerini `out_32` tamponuna yazar.
#[no_mangle]
pub extern "C" fn sec64_hmac_sha256(
    key: *const u8,
    key_len: usize,
    data: *const u8,
    data_len: usize,
    out_32: *mut u8,
) -> i32 {
    if out_32.is_null() {
        return SEC64_ERR_NULL_PTR;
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
        Err(_) => return SEC64_ERR_CRYPTO,
    };
    mac.update(data_slice);
    let result = mac.finalize().into_bytes();

    unsafe {
        core::ptr::copy_nonoverlapping(result.as_ptr(), out_32, 32);
    }
    SEC64_OK
}

/// RFC 2898 PBKDF2-HMAC-SHA256 kullanarak paroladan 32 baytlık anahtar türetir.
///
/// # Dönüş
/// `SEC64_OK` (0) veya negatif hata kodu (`iterations == 0` -> `SEC64_ERR_INVALID_ARG`).
#[no_mangle]
pub extern "C" fn sec64_pbkdf2_iter(
    password: *const u8,
    pw_len: usize,
    salt: *const u8,
    salt_len: usize,
    iterations: u32,
    out_32: *mut u8,
) -> i32 {
    if out_32.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    let pw = match unsafe { raw_to_slice(password, pw_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let salt_slice = match unsafe { raw_to_slice(salt, salt_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let derived = match pbkdf2_hmac_sha256_32(pw, salt_slice, iterations) {
        Ok(d) => d,
        Err(code) => return code,
    };

    unsafe {
        core::ptr::copy_nonoverlapping(derived.as_ptr(), out_32, 32);
    }
    SEC64_OK
}

/// Manifest yükünün (payload) HMAC-SHA256 hex imzasını sabit zamanlı olarak doğrular.
///
/// # Dönüş
/// - `1`: İmza geçerli.
/// - `0`: İmza eşleşmiyor.
/// - Negatif hata kodu: Geçersiz argüman veya bozuk hex dizesi.
#[no_mangle]
pub extern "C" fn sec64_verify_manifest_sig(
    payload: *const u8,
    len: usize,
    secret: *const u8,
    secret_len: usize,
    expected_hex64: *const c_char,
) -> i32 {
    if secret_len == 0 {
        return SEC64_ERR_INVALID_ARG;
    }
    let payload_slice = match unsafe { raw_to_slice(payload, len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let secret_slice = match unsafe { raw_to_slice(secret, secret_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let expected_str = match unsafe { cstr_to_str(expected_hex64) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    if expected_str.len() != 64 {
        return SEC64_ERR_INVALID_FORMAT;
    }
    let mut expected_bytes = [0u8; 32];
    if hex::decode_to_slice(expected_str, &mut expected_bytes).is_err() {
        return SEC64_ERR_INVALID_FORMAT;
    }

    let mut mac = match HmacSha256::new_from_slice(secret_slice) {
        Ok(m) => m,
        Err(_) => return SEC64_ERR_CRYPTO,
    };
    mac.update(payload_slice);
    let actual_bytes = mac.finalize().into_bytes();

    if ct_equal_internal(&actual_bytes, &expected_bytes) {
        1
    } else {
        0
    }
}

/// Disk üzerindeki bir dosyanın geçerli ve boyut sınırları dahilinde bir PE64 ikilisi
/// olduğunu doğrular ve akışlı Shannon entropisini hesaplar.
///
/// # Dönüş
/// - `SEC64_BINARY_SAFE` (1): Geçerli PE64, normal entropi (`< 7.85`).
/// - `SEC64_BINARY_HIGH_ENTROPY` (2): Geçerli PE64, yüksek entropi (`>= 7.85`, paketlenmiş olabilir).
/// - Negatif hata kodu: Dosya yok, dizin, boyut sınırı dışı veya bozuk PE64 başlığı.
#[no_mangle]
pub extern "C" fn sec64_verify_binary_safe(path_utf8: *const c_char) -> i32 {
    let path = match unsafe { cstr_to_str(path_utf8) } {
        Ok(p) => p,
        Err(code) => return code,
    };

    let mut file = match File::open(path) {
        Ok(f) => f,
        Err(_) => return SEC64_ERR_IO,
    };

    let meta = match file.metadata() {
        Ok(m) => m,
        Err(_) => return SEC64_ERR_IO,
    };
    if !meta.is_file() {
        return SEC64_ERR_BINARY_UNSAFE;
    }
    let file_size = meta.len();
    if !(PE64_MIN_BYTES..=PE64_MAX_BYTES).contains(&file_size) {
        return SEC64_ERR_BINARY_UNSAFE;
    }

    // DOS başlığını oku (ilk 64 bayt).
    let mut dos_hdr = [0u8; 64];
    if file.read_exact(&mut dos_hdr).is_err() {
        return SEC64_ERR_IO;
    }
    if dos_hdr[0] != b'M' || dos_hdr[1] != b'Z' {
        return SEC64_ERR_BINARY_UNSAFE;
    }

    let e_lfanew = match read_u32_le(&dos_hdr, 0x3C) {
        Some(v) => v as u64,
        None => return SEC64_ERR_BINARY_UNSAFE,
    };
    // 4 bayt PE imza + 20 bayt IMAGE_FILE_HEADER + 2 bayt OptionalHeader.Magic = 26 bayt.
    let min_pe_end = match e_lfanew.checked_add(26) {
        Some(end) if e_lfanew >= 64 && end <= file_size => end,
        _ => return SEC64_ERR_BINARY_UNSAFE,
    };
    let _ = min_pe_end;

    if file.seek(SeekFrom::Start(e_lfanew)).is_err() {
        return SEC64_ERR_IO;
    }
    let mut pe_hdr = [0u8; 26];
    if file.read_exact(&mut pe_hdr).is_err() {
        return SEC64_ERR_IO;
    }
    if &pe_hdr[0..4] != b"PE\0\0" {
        return SEC64_ERR_BINARY_UNSAFE;
    }

    let machine = read_u16_le(&pe_hdr, 4).unwrap_or(0);
    if machine != IMAGE_FILE_MACHINE_AMD64 && machine != IMAGE_FILE_MACHINE_ARM64 {
        return SEC64_ERR_BINARY_UNSAFE;
    }

    let opt_magic = read_u16_le(&pe_hdr, 24).unwrap_or(0);
    if opt_magic != PE32_PLUS_MAGIC {
        return SEC64_ERR_BINARY_UNSAFE;
    }

    let entropy = match compute_file_entropy(&mut file) {
        Ok(e) => e,
        Err(code) => return code,
    };

    if entropy >= HIGH_ENTROPY_THRESHOLD {
        SEC64_BINARY_HIGH_ENTROPY
    } else {
        SEC64_BINARY_SAFE
    }
}

/// Veriyi başlık + CSPRNG nonce + HMAC-CTR akış şifreleme + HMAC-SHA256 bütünlük etiketi
/// (Encrypt-then-MAC) formatında mühürler.
///
/// Paket düzeni: `[BST6(4)][Ver(1)][Rsv(3)][Nonce(16)][LenLE(8)][Ciphertext(len)][Tag(32)]`.
///
/// # Dönüş
/// `SEC64_OK` (0) veya negatif hata kodu. Çıkış tamponu küçükse `out_len` içine gerekli boyut
/// yazılıp `SEC64_ERR_BUFFER_TOO_SMALL` döndürülür.
#[no_mangle]
pub extern "C" fn sec64_seal_packet(
    data: *const u8,
    len: usize,
    key: *const u8,
    key_len: usize,
    out_buf: *mut u8,
    out_cap: usize,
    out_len: *mut usize,
) -> i32 {
    if key_len == 0 {
        return SEC64_ERR_INVALID_ARG;
    }
    if out_len.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    let plain = match unsafe { raw_to_slice(data, len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let master_key = match unsafe { raw_to_slice(key, key_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let required = match len.checked_add(PACKET_OVERHEAD) {
        Some(r) => r,
        None => return SEC64_ERR_INVALID_ARG,
    };
    unsafe {
        *out_len = required;
    }
    if out_buf.is_null() || out_cap < required {
        return SEC64_ERR_BUFFER_TOO_SMALL;
    }

    let enc_key = match derive_subkey(master_key, DOMAIN_ENC_KEY) {
        Ok(k) => k,
        Err(code) => return code,
    };
    let mac_key = match derive_subkey(master_key, DOMAIN_MAC_KEY) {
        Ok(k) => k,
        Err(code) => return code,
    };

    let mut nonce = [0u8; PACKET_NONCE_LEN];
    if let Err(code) = fill_csprng(&mut nonce) {
        return code;
    }

    let out_slice = unsafe { slice::from_raw_parts_mut(out_buf, required) };
    // Başlık alanları doldurulur.
    out_slice[0..4].copy_from_slice(PACKET_MAGIC);
    out_slice[4] = PACKET_VERSION;
    out_slice[5..8].copy_from_slice(&[0u8; 3]);
    out_slice[8..24].copy_from_slice(&nonce);
    out_slice[24..32].copy_from_slice(&(len as u64).to_le_bytes());

    let ct_start = PACKET_HEADER_LEN;
    let ct_end = ct_start + len;
    if let Err(code) = apply_ctr_stream(&enc_key, &nonce, plain, &mut out_slice[ct_start..ct_end]) {
        return code;
    }

    // Encrypt-then-MAC: Hem başlık (nonce ve uzunluk dahil) hem şifreli yük doğrulanır.
    let mut mac = match HmacSha256::new_from_slice(&mac_key) {
        Ok(m) => m,
        Err(_) => return SEC64_ERR_CRYPTO,
    };
    mac.update(&out_slice[..ct_end]);
    let tag = mac.finalize().into_bytes();
    out_slice[ct_end..required].copy_from_slice(&tag);

    SEC64_OK
}

/// `sec64_seal_packet` ile üretilmiş bir paketi önce sabit zamanlı HMAC doğrulamasından geçirir,
/// ardından çözerek `out_buf` içine yazar. Tek bir bit dahi değiştirilmişse çözmeden reddeder.
///
/// # Dönüş
/// `SEC64_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn sec64_unseal_packet(
    packet: *const u8,
    packet_len: usize,
    key: *const u8,
    key_len: usize,
    out_buf: *mut u8,
    out_cap: usize,
    out_len: *mut usize,
) -> i32 {
    if key_len == 0 {
        return SEC64_ERR_INVALID_ARG;
    }
    if packet.is_null() || out_len.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    if packet_len < PACKET_OVERHEAD {
        return SEC64_ERR_INVALID_FORMAT;
    }
    let master_key = match unsafe { raw_to_slice(key, key_len) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let pkt = unsafe { slice::from_raw_parts(packet, packet_len) };

    if &pkt[0..4] != PACKET_MAGIC || pkt[4] != PACKET_VERSION || pkt[5..8] != [0, 0, 0] {
        return SEC64_ERR_INVALID_FORMAT;
    }

    let payload_len_u64 = u64::from_le_bytes([
        pkt[24], pkt[25], pkt[26], pkt[27], pkt[28], pkt[29], pkt[30], pkt[31],
    ]);
    let payload_len = match usize::try_from(payload_len_u64) {
        Ok(v) => v,
        Err(_) => return SEC64_ERR_INVALID_FORMAT,
    };
    let expected_total = match payload_len.checked_add(PACKET_OVERHEAD) {
        Some(v) if v == packet_len => v,
        _ => return SEC64_ERR_INVALID_FORMAT,
    };
    let _ = expected_total;

    let mac_key = match derive_subkey(master_key, DOMAIN_MAC_KEY) {
        Ok(k) => k,
        Err(code) => return code,
    };

    let ct_start = PACKET_HEADER_LEN;
    let ct_end = ct_start + payload_len;
    let mut mac = match HmacSha256::new_from_slice(&mac_key) {
        Ok(m) => m,
        Err(_) => return SEC64_ERR_CRYPTO,
    };
    mac.update(&pkt[..ct_end]);
    let computed_tag = mac.finalize().into_bytes();
    let stored_tag = &pkt[ct_end..packet_len];

    // Çözmeden önce sabit zamanlı etiket kontrolü (tamper rejection).
    if !ct_equal_internal(&computed_tag, stored_tag) {
        return SEC64_ERR_AUTH_FAILED;
    }

    unsafe {
        *out_len = payload_len;
    }
    if payload_len == 0 {
        return SEC64_OK;
    }
    if out_buf.is_null() || out_cap < payload_len {
        return SEC64_ERR_BUFFER_TOO_SMALL;
    }

    let enc_key = match derive_subkey(master_key, DOMAIN_ENC_KEY) {
        Ok(k) => k,
        Err(code) => return code,
    };
    let mut nonce = [0u8; PACKET_NONCE_LEN];
    nonce.copy_from_slice(&pkt[8..24]);

    let out_slice = unsafe { slice::from_raw_parts_mut(out_buf, payload_len) };
    if let Err(code) = apply_ctr_stream(&enc_key, &nonce, &pkt[ct_start..ct_end], out_slice) {
        return code;
    }
    SEC64_OK
}

/// İki bayt dizisini sabit zamanlı (constant-time) olarak karşılaştırır.
#[no_mangle]
pub extern "C" fn sec64_ct_equal(a: *const u8, b: *const u8, len: usize) -> i32 {
    if len == 0 {
        return 1;
    }
    if a.is_null() || b.is_null() {
        return SEC64_ERR_NULL_PTR;
    }
    let sa = unsafe { slice::from_raw_parts(a, len) };
    let sb = unsafe { slice::from_raw_parts(b, len) };
    if ct_equal_internal(sa, sb) {
        1
    } else {
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;
    use std::fs;
    use std::path::PathBuf;

    /// Benzersiz geçici test dosyası yolu üretir.
    fn temp_file_path(label: &str) -> PathBuf {
        let mut nonce = [0u8; 4];
        let _ = fill_csprng(&mut nonce);
        let id = u32::from_le_bytes(nonce);
        std::env::temp_dir().join(format!("boost_sec64_{label}_{}_{id}.bin", std::process::id()))
    }

    /// Test amaçlı sentetik PE64 ikili verisi oluşturur.
    fn build_synthetic_pe64(high_entropy: bool) -> Vec<u8> {
        let mut buf = vec![0u8; 1024];
        if high_entropy {
            let _ = fill_csprng(&mut buf);
        }
        buf[0] = b'M';
        buf[1] = b'Z';
        buf[0x3C..0x40].copy_from_slice(&0x80u32.to_le_bytes());
        buf[0x80..0x84].copy_from_slice(b"PE\0\0");
        buf[0x84..0x86].copy_from_slice(&IMAGE_FILE_MACHINE_AMD64.to_le_bytes());
        buf[0x94..0x96].copy_from_slice(&0xF0u16.to_le_bytes());
        buf[0x98..0x9A].copy_from_slice(&PE32_PLUS_MAGIC.to_le_bytes());
        buf
    }

    #[test]
    fn test_version_and_crc64_ecma() {
        assert_eq!(sec64_version(), 0x0000_0003_0000_0000);
        let v = b"123456789";
        // Standart ECMA-182 check değeri.
        assert_eq!(sec64_crc64_ecma(v.as_ptr(), v.len()), 0x6C40_DF5F_0B49_7347);
        assert_eq!(sec64_crc64_ecma(core::ptr::null(), 0), 0);
    }

    #[test]
    fn test_sha256_bytes_and_file() {
        let data = b"boost-ide-3-sha256-file-test";
        let mut bytes_out = [0u8; 32];
        assert_eq!(
            sec64_sha256_bytes(data.as_ptr(), data.len(), bytes_out.as_mut_ptr()),
            SEC64_OK
        );

        let path = temp_file_path("sha256");
        fs::write(&path, data).expect("geçici dosya yazılamadı");
        let c_path = CString::new(path.to_str().unwrap()).unwrap();
        let mut hex_out = [0u8; 65];
        let rc = sec64_sha256_file(c_path.as_ptr(), hex_out.as_mut_ptr() as *mut c_char);
        let _ = fs::remove_file(&path);

        assert_eq!(rc, SEC64_OK);
        assert_eq!(hex_out[64], 0);
        let hex_str = std::str::from_utf8(&hex_out[..64]).unwrap();
        assert_eq!(hex_str, hex::encode(bytes_out));
    }

    #[test]
    fn test_pbkdf2_hmac_sha256_known_vector() {
        // RFC / standart PBKDF2-HMAC-SHA256 vektörü: password="password", salt="salt", c=1
        let pw = b"password";
        let salt = b"salt";
        let mut out = [0u8; 32];
        assert_eq!(
            sec64_pbkdf2_iter(pw.as_ptr(), pw.len(), salt.as_ptr(), salt.len(), 1, out.as_mut_ptr()),
            SEC64_OK
        );
        assert_eq!(
            hex::encode(out),
            "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b"
        );

        // c=2 vektörü.
        assert_eq!(
            sec64_pbkdf2_iter(pw.as_ptr(), pw.len(), salt.as_ptr(), salt.len(), 2, out.as_mut_ptr()),
            SEC64_OK
        );
        assert_eq!(
            hex::encode(out),
            "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43"
        );

        // iterations=0 reddedilmeli.
        assert_eq!(
            sec64_pbkdf2_iter(pw.as_ptr(), pw.len(), salt.as_ptr(), salt.len(), 0, out.as_mut_ptr()),
            SEC64_ERR_INVALID_ARG
        );
    }

    #[test]
    fn test_manifest_signature_verification() {
        let payload = br#"{"name":"boost_ide","version":"3.0.0"}"#;
        let secret = b"release-signing-hmac-key";
        let mut tag = [0u8; 32];
        assert_eq!(
            sec64_hmac_sha256(
                secret.as_ptr(),
                secret.len(),
                payload.as_ptr(),
                payload.len(),
                tag.as_mut_ptr(),
            ),
            SEC64_OK
        );

        let good_hex = CString::new(hex::encode(tag)).unwrap();
        assert_eq!(
            sec64_verify_manifest_sig(
                payload.as_ptr(),
                payload.len(),
                secret.as_ptr(),
                secret.len(),
                good_hex.as_ptr(),
            ),
            1
        );

        let mut bad_tag = tag;
        bad_tag[31] ^= 0x01;
        let bad_hex = CString::new(hex::encode(bad_tag)).unwrap();
        assert_eq!(
            sec64_verify_manifest_sig(
                payload.as_ptr(),
                payload.len(),
                secret.as_ptr(),
                secret.len(),
                bad_hex.as_ptr(),
            ),
            0
        );

        let short_hex = CString::new("deadbeef").unwrap();
        assert_eq!(
            sec64_verify_manifest_sig(
                payload.as_ptr(),
                payload.len(),
                secret.as_ptr(),
                secret.len(),
                short_hex.as_ptr(),
            ),
            SEC64_ERR_INVALID_FORMAT
        );
    }

    #[test]
    fn test_verify_binary_safe_pe64_and_invalid() {
        let safe_path = temp_file_path("pe64_safe");
        fs::write(&safe_path, build_synthetic_pe64(false)).unwrap();
        let c_safe = CString::new(safe_path.to_str().unwrap()).unwrap();
        let rc_safe = sec64_verify_binary_safe(c_safe.as_ptr());
        let _ = fs::remove_file(&safe_path);
        assert_eq!(rc_safe, SEC64_BINARY_SAFE);

        let packed_path = temp_file_path("pe64_packed");
        fs::write(&packed_path, build_synthetic_pe64(true)).unwrap();
        let c_packed = CString::new(packed_path.to_str().unwrap()).unwrap();
        let rc_packed = sec64_verify_binary_safe(c_packed.as_ptr());
        let _ = fs::remove_file(&packed_path);
        // Rastgele 1024 bayt 256 kovada yaklaşık ~7.7-7.9 entropi verebilir; her iki pozitif değer geçerlidir.
        assert!(rc_packed == SEC64_BINARY_SAFE || rc_packed == SEC64_BINARY_HIGH_ENTROPY);

        let bad_path = temp_file_path("not_pe");
        fs::write(&bad_path, vec![0xAAu8; 512]).unwrap();
        let c_bad = CString::new(bad_path.to_str().unwrap()).unwrap();
        let rc_bad = sec64_verify_binary_safe(c_bad.as_ptr());
        let _ = fs::remove_file(&bad_path);
        assert_eq!(rc_bad, SEC64_ERR_BINARY_UNSAFE);

        let missing = CString::new("C:\\Boost\\nonexistent_binary_12345.exe").unwrap();
        assert_eq!(sec64_verify_binary_safe(missing.as_ptr()), SEC64_ERR_IO);
    }

    #[test]
    fn test_seal_unseal_roundtrip_and_tamper_rejection() {
        let key = b"boost-sec64-master-packet-key-v3";
        let payload = b"Authenticated Boost IDE 3.0 update packet payload with multi-block coverage!";

        // Önce boyut sorgulama (buffer too small davranışı).
        let mut out_len = 0usize;
        let probe = sec64_seal_packet(
            payload.as_ptr(),
            payload.len(),
            key.as_ptr(),
            key.len(),
            core::ptr::null_mut(),
            0,
            &mut out_len,
        );
        assert_eq!(probe, SEC64_ERR_BUFFER_TOO_SMALL);
        assert_eq!(out_len, payload.len() + PACKET_OVERHEAD);

        let mut packet = vec![0u8; out_len];
        let rc = sec64_seal_packet(
            payload.as_ptr(),
            payload.len(),
            key.as_ptr(),
            key.len(),
            packet.as_mut_ptr(),
            packet.len(),
            &mut out_len,
        );
        assert_eq!(rc, SEC64_OK);

        // Başarılı çözme (roundtrip).
        let mut opened = vec![0u8; payload.len()];
        let mut opened_len = 0usize;
        assert_eq!(
            sec64_unseal_packet(
                packet.as_ptr(),
                packet.len(),
                key.as_ptr(),
                key.len(),
                opened.as_mut_ptr(),
                opened.len(),
                &mut opened_len,
            ),
            SEC64_OK
        );
        assert_eq!(opened_len, payload.len());
        assert_eq!(opened.as_slice(), payload);

        // Şifreli yükteki tek bit değişikliği reddedilmeli.
        let mut tampered_ct = packet.clone();
        tampered_ct[PACKET_HEADER_LEN] ^= 0x80;
        assert_eq!(
            sec64_unseal_packet(
                tampered_ct.as_ptr(),
                tampered_ct.len(),
                key.as_ptr(),
                key.len(),
                opened.as_mut_ptr(),
                opened.len(),
                &mut opened_len,
            ),
            SEC64_ERR_AUTH_FAILED
        );

        // Nonce üzerindeki tek bit değişikliği reddedilmeli.
        let mut tampered_nonce = packet.clone();
        tampered_nonce[10] ^= 0x01;
        assert_eq!(
            sec64_unseal_packet(
                tampered_nonce.as_ptr(),
                tampered_nonce.len(),
                key.as_ptr(),
                key.len(),
                opened.as_mut_ptr(),
                opened.len(),
                &mut opened_len,
            ),
            SEC64_ERR_AUTH_FAILED
        );

        // Yanlış anahtar reddedilmeli.
        let wrong_key = b"wrong-boost-sec64-master-key!!!!";
        assert_eq!(
            sec64_unseal_packet(
                packet.as_ptr(),
                packet.len(),
                wrong_key.as_ptr(),
                wrong_key.len(),
                opened.as_mut_ptr(),
                opened.len(),
                &mut opened_len,
            ),
            SEC64_ERR_AUTH_FAILED
        );

        // Boş yük (empty payload) mühürleme/çözme doğrulaması.
        let mut empty_pkt = vec![0u8; PACKET_OVERHEAD];
        let mut empty_pkt_len = 0usize;
        assert_eq!(
            sec64_seal_packet(
                core::ptr::null(),
                0,
                key.as_ptr(),
                key.len(),
                empty_pkt.as_mut_ptr(),
                empty_pkt.len(),
                &mut empty_pkt_len,
            ),
            SEC64_OK
        );
        let mut empty_out_len = 99usize;
        assert_eq!(
            sec64_unseal_packet(
                empty_pkt.as_ptr(),
                empty_pkt.len(),
                key.as_ptr(),
                key.len(),
                core::ptr::null_mut(),
                0,
                &mut empty_out_len,
            ),
            SEC64_OK
        );
        assert_eq!(empty_out_len, 0);
    }

    #[test]
    fn test_ct_equal() {
        let a = b"constant-time-64";
        let b = b"constant-time-64";
        let c = b"constant-time-65";
        assert_eq!(sec64_ct_equal(a.as_ptr(), b.as_ptr(), a.len()), 1);
        assert_eq!(sec64_ct_equal(a.as_ptr(), c.as_ptr(), a.len()), 0);
        assert_eq!(sec64_ct_equal(core::ptr::null(), b.as_ptr(), 4), SEC64_ERR_NULL_PTR);
    }
}
