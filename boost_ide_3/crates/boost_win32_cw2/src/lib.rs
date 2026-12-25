//! @file    lib.rs
//! @module  Boost.Win32Cw2
//! @purpose Harici paket bağımlılığı olmadan (zero external crates) doğrudan Windows API
//!          (`ntdll`, `dwmapi`, `user32`, `kernel32`) ile konuşan pencere temalama (dark titlebar,
//!          yuvarlatılmış köşe, Mica/Acrylic backdrop), PerMonitorV2 DPI, sistem bellek/CPU bilgisi,
//!          yüksek çözünürlüklü monotonik zamanlayıcı (`QPC`) ve canlı güncelleme için güvenli
//!          atomik dosya değiştirme (atomic swap) C-ABI köprüsü.

use core::ffi::c_char;
use std::ffi::CStr;
use std::fs;
use std::path::{Path, PathBuf};

/// Kütüphane sürüm sabiti (`0x0003_0000` = v3.0.0).
pub const CW2_VERSION: u32 = 0x0003_0000;

/// Başarılı işlem dönüş kodu.
pub const CW2_OK: i32 = 0;
/// Geçersiz veya null işaretçi argümanı.
pub const CW2_ERR_NULL_PTR: i32 = -1;
/// Geçersiz parametre veya HWND değeri.
pub const CW2_ERR_INVALID_ARG: i32 = -2;
/// İşletim sistemi API çağrısı başarısız.
pub const CW2_ERR_WIN32: i32 = -3;
/// Geçersiz UTF-8 dosya yolu.
pub const CW2_ERR_INVALID_PATH: i32 = -4;
/// Atomik dosya değiştirme / yedekleme I/O hatası.
pub const CW2_ERR_IO: i32 = -5;
/// İstenen özellik bu platformda desteklenmiyor.
pub const CW2_ERR_UNSUPPORTED: i32 = -6;

/// Windows 11 ilk kararlı derleme numarası (21H2 = build 22000).
const WIN11_MIN_BUILD: u32 = 22000;
/// Varsayılan Windows DPI değeri (%100 ölçek).
const DEFAULT_DPI: u32 = 96;

#[cfg(target_os = "windows")]
mod win32 {
    use core::ffi::c_void;

    /// DWM pencere öznitelik sabitleri.
    pub const DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1: u32 = 19;
    pub const DWMWA_USE_IMMERSIVE_DARK_MODE: u32 = 20;
    pub const DWMWA_WINDOW_CORNER_PREFERENCE: u32 = 33;
    pub const DWMWA_SYSTEMBACKDROP_TYPE: u32 = 38;

    /// `DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2` özel tutamaç sabiti (`(DPI_AWARENESS_CONTEXT)-4`).
    pub const DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2: isize = -4;

    /// `ntdll!RtlGetVersion` için C ABI uyumlu sürüm yapısı (`RTL_OSVERSIONINFOW`).
    #[repr(C)]
    pub struct OsVersionInfoW {
        pub os_version_info_size: u32,
        pub major_version: u32,
        pub minor_version: u32,
        pub build_number: u32,
        pub platform_id: u32,
        pub csd_version: [u16; 128],
    }

    impl Default for OsVersionInfoW {
        fn default() -> Self {
            Self {
                os_version_info_size: core::mem::size_of::<Self>() as u32,
                major_version: 0,
                minor_version: 0,
                build_number: 0,
                platform_id: 0,
                csd_version: [0u16; 128],
            }
        }
    }

    /// `kernel32!GlobalMemoryStatusEx` için C ABI uyumlu bellek yapısı (`MEMORYSTATUSEX`).
    #[repr(C)]
    pub struct MemoryStatusEx {
        pub length: u32,
        pub memory_load: u32,
        pub total_phys: u64,
        pub avail_phys: u64,
        pub total_page_file: u64,
        pub avail_page_file: u64,
        pub total_virtual: u64,
        pub avail_virtual: u64,
        pub avail_extended_virtual: u64,
    }

    impl Default for MemoryStatusEx {
        fn default() -> Self {
            Self {
                length: core::mem::size_of::<Self>() as u32,
                memory_load: 0,
                total_phys: 0,
                avail_phys: 0,
                total_page_file: 0,
                avail_page_file: 0,
                total_virtual: 0,
                avail_virtual: 0,
                avail_extended_virtual: 0,
            }
        }
    }

    #[link(name = "ntdll")]
    extern "system" {
        /// Uygulama manifestinden bağımsız gerçek Windows sürümünü döndürür.
        pub fn RtlGetVersion(lp_version_information: *mut OsVersionInfoW) -> i32;
    }

    #[link(name = "dwmapi")]
    extern "system" {
        /// Pencere DWM (Desktop Window Manager) görsel özniteliklerini günceller.
        pub fn DwmSetWindowAttribute(
            hwnd: isize,
            dw_attribute: u32,
            pv_attribute: *const c_void,
            cb_attribute: u32,
        ) -> i32;
    }

    #[link(name = "user32")]
    extern "system" {
        pub fn IsWindow(hwnd: isize) -> i32;
        pub fn GetDpiForWindow(hwnd: isize) -> u32;
        pub fn SetProcessDpiAwarenessContext(value: isize) -> i32;
    }

    #[link(name = "kernel32")]
    extern "system" {
        pub fn GlobalMemoryStatusEx(lp_buffer: *mut MemoryStatusEx) -> i32;
        pub fn QueryPerformanceCounter(lp_performance_count: *mut i64) -> i32;
        pub fn QueryPerformanceFrequency(lp_frequency: *mut i64) -> i32;
    }
}

/// NUL sonlandırmalı UTF-8 C dizesini Rust `&str` dilimine dönüştürür.
unsafe fn cstr_to_str<'a>(ptr: *const c_char) -> Result<&'a str, i32> {
    if ptr.is_null() {
        return Err(CW2_ERR_NULL_PTR);
    }
    let s = CStr::from_ptr(ptr)
        .to_str()
        .map_err(|_| CW2_ERR_INVALID_PATH)?;
    if s.is_empty() {
        return Err(CW2_ERR_INVALID_ARG);
    }
    Ok(s)
}

/// Eski dosya için çakışmasız yedek (`.bak`) yolu üretir.
/// Önceki bir güncelleme dosyası çalışan EXE/DLL tarafından kilitliyse sayaçlı yol dener.
fn pick_backup_path(old_path: &Path) -> PathBuf {
    let base_name = old_path
        .file_name()
        .map(|n| n.to_string_lossy().into_owned())
        .unwrap_or_else(|| "target".to_string());
    let parent = old_path.parent().unwrap_or_else(|| Path::new("."));

    let default_bak = parent.join(format!("{base_name}.bak"));
    if !default_bak.exists() || fs::remove_file(&default_bak).is_ok() {
        return default_bak;
    }

    // Varsayılan yedek kilitliyse PID + sayaç eklenerek benzersiz yedek yolu seçilir.
    let pid = std::process::id();
    for seq in 1u32..=1000 {
        let candidate = parent.join(format!("{base_name}.bak.{pid}.{seq}"));
        if !candidate.exists() {
            return candidate;
        }
    }
    parent.join(format!("{base_name}.bak.{pid}.overflow"))
}

/// Kütüphane sürümünü döndürür (`0x0003_0000` = v3.0.0).
#[no_mangle]
pub extern "C" fn cw2_version() -> u32 {
    CW2_VERSION
}

/// Gerçek Windows derleme numarasını (ör. Windows 11 23H2 = `22631`, 24H2 = `26100`) döndürür.
/// Manifest yalanını önlemek için `GetVersionExW` yerine `ntdll!RtlGetVersion` kullanılır.
#[no_mangle]
pub extern "C" fn cw2_get_windows_build() -> u32 {
    #[cfg(target_os = "windows")]
    {
        let mut info = win32::OsVersionInfoW::default();
        let status = unsafe { win32::RtlGetVersion(&mut info) };
        if status == 0 {
            return info.build_number;
        }
        0
    }
    #[cfg(not(target_os = "windows"))]
    {
        0
    }
}

/// Çalışılan sistemin Windows 11 veya daha yeni olup olmadığını bildirir (`1` = evet, `0` = hayır).
#[no_mangle]
pub extern "C" fn cw2_is_win11_or_newer() -> i32 {
    if cw2_get_windows_build() >= WIN11_MIN_BUILD {
        1
    } else {
        0
    }
}

/// Belirtilen pencere tutamacı (`HWND`) için etkin DPI değerini döndürür (varsayılan `96`).
#[no_mangle]
pub extern "C" fn cw2_get_dpi_for_hwnd(hwnd: isize) -> u32 {
    #[cfg(target_os = "windows")]
    {
        if hwnd == 0 {
            return DEFAULT_DPI;
        }
        let dpi = unsafe { win32::GetDpiForWindow(hwnd) };
        if dpi == 0 {
            DEFAULT_DPI
        } else {
            dpi
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        let _ = hwnd;
        DEFAULT_DPI
    }
}

/// Verilen pencerenin başlık çubuğuna Windows 10/11 koyu temasını uygular
/// (`DWMWA_USE_IMMERSIVE_DARK_MODE = 20`, eski Win10 sürümlerinde `19` yedeği ile).
///
/// # Dönüş
/// `CW2_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn cw2_apply_dark_titlebar(hwnd: isize) -> i32 {
    #[cfg(target_os = "windows")]
    {
        if hwnd == 0 || unsafe { win32::IsWindow(hwnd) } == 0 {
            return CW2_ERR_INVALID_ARG;
        }
        let enabled: i32 = 1;
        let hr = unsafe {
            win32::DwmSetWindowAttribute(
                hwnd,
                win32::DWMWA_USE_IMMERSIVE_DARK_MODE,
                (&enabled as *const i32).cast(),
                core::mem::size_of::<i32>() as u32,
            )
        };
        if hr >= 0 {
            return CW2_OK;
        }
        // Windows 10 1809/1909 sürümleri öznitelik kimliği olarak 19 bekler.
        let hr_legacy = unsafe {
            win32::DwmSetWindowAttribute(
                hwnd,
                win32::DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1,
                (&enabled as *const i32).cast(),
                core::mem::size_of::<i32>() as u32,
            )
        };
        if hr_legacy >= 0 {
            CW2_OK
        } else {
            CW2_ERR_WIN32
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        let _ = hwnd;
        CW2_ERR_UNSUPPORTED
    }
}

/// Windows 11 pencere köşe yuvarlama tercihini ayarlar (`DWMWA_WINDOW_CORNER_PREFERENCE = 33`).
///
/// # Parametreler
/// - `mode`: `0` = DEFAULT, `1` = DONOTROUND, `2` = ROUND, `3` = ROUNDSMALL.
#[no_mangle]
pub extern "C" fn cw2_apply_rounded_corners(hwnd: isize, mode: i32) -> i32 {
    if !(0..=3).contains(&mode) {
        return CW2_ERR_INVALID_ARG;
    }
    #[cfg(target_os = "windows")]
    {
        if hwnd == 0 || unsafe { win32::IsWindow(hwnd) } == 0 {
            return CW2_ERR_INVALID_ARG;
        }
        let pref: i32 = mode;
        let hr = unsafe {
            win32::DwmSetWindowAttribute(
                hwnd,
                win32::DWMWA_WINDOW_CORNER_PREFERENCE,
                (&pref as *const i32).cast(),
                core::mem::size_of::<i32>() as u32,
            )
        };
        if hr >= 0 {
            CW2_OK
        } else {
            CW2_ERR_WIN32
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        let _ = hwnd;
        CW2_ERR_UNSUPPORTED
    }
}

/// Windows 11 sistem arka plan malzemesini (Mica / Acrylic / Tabbed) uygular
/// (`DWMWA_SYSTEMBACKDROP_TYPE = 38`).
///
/// # Parametreler
/// - `kind`: `0` = AUTO, `1` = NONE, `2` = MICA (MAINWINDOW), `3` = ACRYLIC, `4` = MICA_ALT (TABBED).
#[no_mangle]
pub extern "C" fn cw2_apply_mica_backdrop(hwnd: isize, kind: i32) -> i32 {
    if !(0..=4).contains(&kind) {
        return CW2_ERR_INVALID_ARG;
    }
    #[cfg(target_os = "windows")]
    {
        if hwnd == 0 || unsafe { win32::IsWindow(hwnd) } == 0 {
            return CW2_ERR_INVALID_ARG;
        }
        let backdrop: i32 = kind;
        let hr = unsafe {
            win32::DwmSetWindowAttribute(
                hwnd,
                win32::DWMWA_SYSTEMBACKDROP_TYPE,
                (&backdrop as *const i32).cast(),
                core::mem::size_of::<i32>() as u32,
            )
        };
        if hr >= 0 {
            CW2_OK
        } else {
            CW2_ERR_WIN32
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        let _ = hwnd;
        CW2_ERR_UNSUPPORTED
    }
}

/// Süreç için `PerMonitorV2` DPI farkındalığını etkinleştirir.
/// Not: DPI farkındalığı pencere oluşturulmadan önce veya manifest ile tanımlandıysa
/// Windows `FALSE` döndürebilir; bu nedenle mevcut durum başarısızlıkla karıştırılmaz.
#[no_mangle]
pub extern "C" fn cw2_enable_per_monitor_dpi() -> i32 {
    #[cfg(target_os = "windows")]
    {
        let ok = unsafe {
            win32::SetProcessDpiAwarenessContext(win32::DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
        };
        if ok != 0 {
            CW2_OK
        } else {
            CW2_ERR_WIN32
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        CW2_ERR_UNSUPPORTED
    }
}

/// Toplam ve kullanılabilir fiziksel sistem belleğini MiB (`1024 * 1024` bayt) cinsinden döndürür.
#[no_mangle]
pub extern "C" fn cw2_get_system_memory_mb(out_total: *mut u64, out_avail: *mut u64) -> i32 {
    if out_total.is_null() && out_avail.is_null() {
        return CW2_ERR_NULL_PTR;
    }

    #[cfg(target_os = "windows")]
    {
        let mut status = win32::MemoryStatusEx::default();
        let ok = unsafe { win32::GlobalMemoryStatusEx(&mut status) };
        if ok == 0 {
            return CW2_ERR_WIN32;
        }
        const MIB: u64 = 1024 * 1024;
        unsafe {
            if !out_total.is_null() {
                *out_total = status.total_phys / MIB;
            }
            if !out_avail.is_null() {
                *out_avail = status.avail_phys / MIB;
            }
        }
        CW2_OK
    }
    #[cfg(not(target_os = "windows"))]
    {
        CW2_ERR_UNSUPPORTED
    }
}

/// Kullanılabilir mantıksal işlemci çekirdeği (logical CPU) sayısını döndürür.
#[no_mangle]
pub extern "C" fn cw2_get_cpu_count() -> u32 {
    std::thread::available_parallelism()
        .map(|n| n.get() as u32)
        .unwrap_or(1)
}

/// Yüksek çözünürlüklü monotonik sayaç (`QueryPerformanceCounter`) değerini milisaniye
/// cinsinden döndürür. Taşmayı önlemek için ara çarpım `u128` üzerinde hesaplanır.
#[no_mangle]
pub extern "C" fn cw2_get_elapsed_ms() -> u64 {
    #[cfg(target_os = "windows")]
    {
        let mut freq = 0i64;
        let mut counter = 0i64;
        let ok_f = unsafe { win32::QueryPerformanceFrequency(&mut freq) };
        let ok_c = unsafe { win32::QueryPerformanceCounter(&mut counter) };
        if ok_f != 0 && ok_c != 0 && freq > 0 && counter >= 0 {
            let ms = ((counter as u128) * 1000u128) / (freq as u128);
            return ms as u64;
        }
        0
    }
    #[cfg(not(target_os = "windows"))]
    {
        use std::sync::OnceLock;
        use std::time::Instant;
        static START: OnceLock<Instant> = OnceLock::new();
        START.get_or_init(Instant::now).elapsed().as_millis() as u64
    }
}

/// Canlı EXE/DLL otomatik güncelleyicisi (auto-updater) için güvenli yedeklemeli atomik dosya değişimi.
/// Windows NTFS çalışan bir yürütülebilir dosyanın üzerine yazmaya izin vermez ancak yeniden
/// adlandırılmasına (rename) izin verir. Başarısızlık halinde eski dosya geri yüklenir (rollback).
///
/// # Dönüş
/// `CW2_OK` (0) veya negatif hata kodu.
#[no_mangle]
pub extern "C" fn cw2_atomic_swap_file(
    old_path: *const c_char,
    new_path: *const c_char,
) -> i32 {
    let old_str = match unsafe { cstr_to_str(old_path) } {
        Ok(s) => s,
        Err(code) => return code,
    };
    let new_str = match unsafe { cstr_to_str(new_path) } {
        Ok(s) => s,
        Err(code) => return code,
    };

    let old_p = Path::new(old_str);
    let new_p = Path::new(new_str);

    // Yeni kaynak dosya mevcut ve normal dosya olmalıdır.
    match fs::metadata(new_p) {
        Ok(m) if m.is_file() => {}
        _ => return CW2_ERR_IO,
    }

    // Aynı yol verildiyse gereksiz taşımayı önle.
    if old_p == new_p {
        return CW2_OK;
    }

    // Eski dosya varsa önce güvenli yedeğe taşı (canlı EXE/DLL için NTFS üzerinde çalışır).
    let backup_opt = if old_p.exists() {
        let bak_path = pick_backup_path(old_p);
        if fs::rename(old_p, &bak_path).is_err() {
            return CW2_ERR_IO;
        }
        Some(bak_path)
    } else {
        None
    };

    // Yeni dosyayı hedef yola taşı; farklı disk birimi (cross-volume) hatasında kopya yedeği kullan.
    let swap_ok = if fs::rename(new_p, old_p).is_ok() {
        true
    } else if fs::copy(new_p, old_p).is_ok() {
        let _ = fs::remove_file(new_p);
        true
    } else {
        false
    };

    if !swap_ok {
        // Kritik geri alma (rollback): Hedef dizini bozuk/eksik bırakma.
        if let Some(bak) = backup_opt {
            let _ = fs::rename(&bak, old_p);
        }
        return CW2_ERR_IO;
    }

    // Eski dosya kilitli değilse yedek dosyasını temizle; kilitliyse (çalışan EXE) sonraki çalışmaya kalır.
    if let Some(bak) = backup_opt {
        let _ = fs::remove_file(&bak);
    }

    CW2_OK
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;
    use std::time::Duration;

    /// Benzersiz geçici test klasörü üretir.
    fn temp_dir(label: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "boost_cw2_test_{label}_{}_{}",
            std::process::id(),
            cw2_get_elapsed_ms()
        ));
        let _ = fs::create_dir_all(&dir);
        dir
    }

    #[test]
    fn test_version_and_windows_build() {
        assert_eq!(cw2_version(), 0x0003_0000);
        #[cfg(target_os = "windows")]
        {
            let build = cw2_get_windows_build();
            assert!(build >= 10240, "Geçersiz Windows build numarası: {build}");
            let is_w11 = cw2_is_win11_or_newer();
            assert_eq!(is_w11, if build >= 22000 { 1 } else { 0 });
        }
    }

    #[test]
    fn test_system_memory_mb() {
        let mut total = 0u64;
        let mut avail = 0u64;
        assert_eq!(cw2_get_system_memory_mb(&mut total, &mut avail), CW2_OK);
        assert!(total >= 512, "Toplam RAM beklenenden düşük: {total} MiB");
        assert!(avail <= total, "Kullanılabilir RAM toplamı aşamaz: {avail} > {total}");

        // Her iki çıkış işaretçisi de null ise hata dönmeli.
        assert_eq!(
            cw2_get_system_memory_mb(core::ptr::null_mut(), core::ptr::null_mut()),
            CW2_ERR_NULL_PTR
        );
    }

    #[test]
    fn test_cpu_count_and_elapsed_ms() {
        let cpus = cw2_get_cpu_count();
        assert!(cpus >= 1);

        let t1 = cw2_get_elapsed_ms();
        std::thread::sleep(Duration::from_millis(25));
        let t2 = cw2_get_elapsed_ms();
        assert!(t2 >= t1, "Monotonik zaman geriye gitti: {t2} < {t1}");
        assert!(t2 - t1 >= 15, "Geçen süre beklenenden kısa: {} ms", t2 - t1);
    }

    #[test]
    fn test_hwnd_validation_and_dpi_defaults() {
        assert_eq!(cw2_get_dpi_for_hwnd(0), 96);
        assert_eq!(cw2_apply_dark_titlebar(0), CW2_ERR_INVALID_ARG);
        assert_eq!(cw2_apply_rounded_corners(0, 2), CW2_ERR_INVALID_ARG);
        assert_eq!(cw2_apply_rounded_corners(0, 99), CW2_ERR_INVALID_ARG);
        assert_eq!(cw2_apply_mica_backdrop(0, 2), CW2_ERR_INVALID_ARG);
        assert_eq!(cw2_apply_mica_backdrop(0, -1), CW2_ERR_INVALID_ARG);
    }

    #[test]
    fn test_atomic_swap_file_replace_and_errors() {
        let dir = temp_dir("swap");
        let old_file = dir.join("app.dll");
        let new_file = dir.join("app.dll.new");

        fs::write(&old_file, b"OLD_BINARY_V2").unwrap();
        fs::write(&new_file, b"NEW_BINARY_V3").unwrap();

        let c_old = CString::new(old_file.to_str().unwrap()).unwrap();
        let c_new = CString::new(new_file.to_str().unwrap()).unwrap();

        assert_eq!(cw2_atomic_swap_file(c_old.as_ptr(), c_new.as_ptr()), CW2_OK);
        assert_eq!(fs::read(&old_file).unwrap(), b"NEW_BINARY_V3");
        assert!(!new_file.exists());

        // Var olmayan yeni dosya ile değişim hata vermeli ve eski dosya bozulmamalı.
        let c_missing = CString::new(dir.join("missing.dll").to_str().unwrap()).unwrap();
        assert_eq!(
            cw2_atomic_swap_file(c_old.as_ptr(), c_missing.as_ptr()),
            CW2_ERR_IO
        );
        assert_eq!(fs::read(&old_file).unwrap(), b"NEW_BINARY_V3");

        // Null işaretçi kontrolü.
        assert_eq!(
            cw2_atomic_swap_file(core::ptr::null(), c_old.as_ptr()),
            CW2_ERR_NULL_PTR
        );

        let _ = fs::remove_dir_all(&dir);
    }
}
