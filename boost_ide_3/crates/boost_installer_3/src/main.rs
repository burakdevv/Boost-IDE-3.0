//! @file    main.rs
//! @module  BoostInstaller3.Entry
//! @purpose `BoostInstaller-3.0.exe` giriş noktası. CLI bayraklarını ayrıştırır,
//!          hiç argüman verilmediğinde Türkçe etkileşimli kurulum sihirbazını başlatır.
//!          İş mantığı `installer`, `checks` ve `manifest` modüllerinde tutulur.

mod checks;
mod installer;
mod manifest;

use std::env;
use std::io::{self, Write};
use std::path::PathBuf;
use std::process::ExitCode;

use installer::{ComponentId, InstallOptions, DEFAULT_SOURCE_DIR, DEFAULT_TARGET_DIR};
use manifest::INSTALLER_VERSION;

/// Komut satırı argümanlarından ayrıştırılan çalışma kipi.
#[derive(Debug)]
enum CliAction {
    Wizard,
    Help,
    CheckUpdate {
        source: PathBuf,
        target: PathBuf,
    },
    SelfTest,
    Uninstall {
        target: PathBuf,
    },
    Install(InstallOptions),
}

/// Windows konsolunda Türkçe UTF-8 karakterlerin (`ç ğ ı İ ö ş ü`) bozulmadan
/// görünmesi için giriş/çıkış kod sayfasını 65001 olarak ayarlar.
#[cfg(windows)]
fn enable_utf8_console() {
    extern "system" {
        fn SetConsoleOutputCP(code_page: u32) -> i32;
        fn SetConsoleCP(code_page: u32) -> i32;
    }
    const CP_UTF8: u32 = 65001;
    // Güvenlik: Win32 kod sayfası ayarı iş parçacığı ve bellek açısından zararsızdır.
    unsafe {
        let _ = SetConsoleOutputCP(CP_UTF8);
        let _ = SetConsoleCP(CP_UTF8);
    }
}

#[cfg(not(windows))]
fn enable_utf8_console() {}

/// CLI kullanım kılavuzunu Türkçe olarak ekrana basar.
fn print_usage() {
    println!("Boost IDE 3.0 Kurulum Aracı (v{INSTALLER_VERSION})");
    println!();
    println!("Kullanım:");
    println!("  BoostInstaller-3.0.exe                            Etkileşimli Türkçe kurulum sihirbazı");
    println!("  BoostInstaller-3.0.exe --install [hedef_dizin]    Kurulum yapar (varsayılan: {DEFAULT_TARGET_DIR})");
    println!("  BoostInstaller-3.0.exe --source [kaynak_dizin]    Dağıtım kaynağı (varsayılan: {DEFAULT_SOURCE_DIR})");
    println!("  BoostInstaller-3.0.exe --components <liste>       ide,win,security,updater,linux,macos (veya all)");
    println!("  BoostInstaller-3.0.exe --dry-run                  Dosya yazmadan kurulum planını önizler");
    println!("  BoostInstaller-3.0.exe --check-update             Supabase üzerinde yeni sürüm kontrolü yapar");
    println!("  BoostInstaller-3.0.exe --self-test                Geçici klasörde bütünlük + manifest + rollback testi");
    println!("  BoostInstaller-3.0.exe --uninstall [hedef_dizin]  install_manifest.json ile temiz kaldırma");
    println!("  BoostInstaller-3.0.exe --help                     Bu yardım metnini gösterir");
}

/// Bir bayraktan sonraki isteğe bağlı değer argümanını (başka `--` bayrağı değilse) tüketir.
fn take_optional_value(args: &[String], index: &mut usize) -> Option<String> {
    if let Some(next) = args.get(*index + 1) {
        if !next.starts_with('-') {
            *index += 1;
            return Some(next.clone());
        }
    }
    None
}

/// `--flag=deger` biçimindeki argümanı anahtar ve değer olarak ayırır.
fn split_flag_value(arg: &str) -> (&str, Option<&str>) {
    match arg.split_once('=') {
        Some((flag, value)) => (flag, Some(value)),
        None => (arg, None),
    }
}

/// Ham CLI argümanlarını doğrulanmış bir `CliAction` komutuna dönüştürür.
fn parse_cli(args: &[String]) -> Result<CliAction, String> {
    if args.is_empty() {
        return Ok(CliAction::Wizard);
    }

    let mut do_install = false;
    let mut do_uninstall = false;
    let mut do_check_update = false;
    let mut do_self_test = false;
    let mut dry_run = false;

    let mut target_dir = PathBuf::from(DEFAULT_TARGET_DIR);
    let mut source_dir = PathBuf::from(DEFAULT_SOURCE_DIR);
    let mut components = ComponentId::all().to_vec();

    let mut i = 0;
    while i < args.len() {
        let raw = &args[i];
        let (flag, inline_val) = split_flag_value(raw);

        match flag {
            "-h" | "--help" => return Ok(CliAction::Help),
            "--self-test" => do_self_test = true,
            "--check-update" => do_check_update = true,
            "--dry-run" => dry_run = true,
            "--install" => {
                do_install = true;
                if let Some(v) = inline_val.map(str::to_string).or_else(|| take_optional_value(args, &mut i)) {
                    if !v.trim().is_empty() {
                        target_dir = PathBuf::from(v);
                    }
                }
            }
            "--uninstall" => {
                do_uninstall = true;
                if let Some(v) = inline_val.map(str::to_string).or_else(|| take_optional_value(args, &mut i)) {
                    if !v.trim().is_empty() {
                        target_dir = PathBuf::from(v);
                    }
                }
            }
            "--source" => {
                let value = inline_val
                    .map(str::to_string)
                    .or_else(|| take_optional_value(args, &mut i))
                    .ok_or_else(|| "--source bayrağı için bir dizin yolu belirtilmelidir.".to_string())?;
                source_dir = PathBuf::from(value);
            }
            "--components" => {
                let value = inline_val
                    .map(str::to_string)
                    .or_else(|| take_optional_value(args, &mut i))
                    .ok_or_else(|| "--components bayrağı için virgülle ayrılmış bileşen listesi belirtilmelidir.".to_string())?;
                components = installer::parse_components(&value)?;
            }
            other => {
                return Err(format!(
                    "Bilinmeyen argüman: '{other}'. Kullanım için --help çalıştırın."
                ));
            }
        }
        i += 1;
    }

    if do_self_test {
        return Ok(CliAction::SelfTest);
    }
    if do_uninstall {
        return Ok(CliAction::Uninstall { target: target_dir });
    }
    if do_check_update && !do_install {
        return Ok(CliAction::CheckUpdate {
            source: source_dir,
            target: target_dir,
        });
    }
    if do_install || dry_run {
        return Ok(CliAction::Install(InstallOptions {
            source_dir,
            target_dir,
            components,
            dry_run,
        }));
    }

    Ok(CliAction::Wizard)
}

/// Standart girdiden tek satır metin okur; EOF durumunda boş dize döndürür.
fn prompt_line(prompt: &str) -> io::Result<String> {
    print!("{prompt}");
    io::stdout().flush()?;
    let mut input = String::new();
    io::stdin().read_line(&mut input)?;
    Ok(input.trim().to_string())
}

/// Evet/Hayır sorusunu Türkçe (`e`/`evet`/`y`/`yes`) veya Enter varsayılanına göre çözer.
fn parse_yes_no(input: &str, default_yes: bool) -> bool {
    let lower = input.trim().to_ascii_lowercase();
    if lower.is_empty() {
        return default_yes;
    }
    matches!(lower.as_str(), "e" | "evet" | "y" | "yes")
}

/// Argümansız başlatıldığında çalışan etkileşimli Türkçe kurulum sihirbazı.
fn run_interactive_wizard() -> Result<(), String> {
    println!("==============================================================");
    println!("  Boost IDE 3.0 — Kurulum Sihirbazı (v{INSTALLER_VERSION})");
    println!("==============================================================");
    println!();

    // 1) Kurulacak bileşen seçimi
    println!("Kurulabilir Bileşenler:");
    let all = ComponentId::all();
    for (idx, comp) in all.iter().enumerate() {
        println!("  [{}] {:<8} - {}", idx + 1, comp.as_str(), comp.description_tr());
    }
    println!();
    let comp_input = prompt_line(
        "Kurulacak bileşenleri yazın (ör. ide,win,security veya 1,2,3; tümü için Enter): ",
    )
    .map_err(|e| format!("Kullanıcı girişi okunamadı: {e}"))?;

    let components = if comp_input.is_empty() {
        all.to_vec()
    } else {
        // Hem sayısal (`1,2,3`) hem ad bazlı (`ide,security`) girişi destekle.
        let mut mapped_tokens: Vec<String> = Vec::new();
        for raw in comp_input.split(',') {
            let token = raw.trim();
            if let Ok(num) = token.parse::<usize>() {
                if let Some(comp) = num.checked_sub(1).and_then(|i| all.get(i)) {
                    mapped_tokens.push(comp.as_str().to_string());
                    continue;
                }
            }
            if !token.is_empty() {
                mapped_tokens.push(token.to_string());
            }
        }
        installer::parse_components(&mapped_tokens.join(","))?
    };

    // 2) Kaynak ve hedef dizin doğrulaması
    let source_input = prompt_line(&format!("Kaynak dağıtım klasörü [{DEFAULT_SOURCE_DIR}]: "))
        .map_err(|e| format!("Kaynak dizin girişi okunamadı: {e}"))?;
    let source_dir = if source_input.is_empty() {
        PathBuf::from(DEFAULT_SOURCE_DIR)
    } else {
        PathBuf::from(source_input)
    };

    let target_input = prompt_line(&format!("Hedef kurulum klasörü [{DEFAULT_TARGET_DIR}]: "))
        .map_err(|e| format!("Hedef dizin girişi okunamadı: {e}"))?;
    let target_dir = if target_input.is_empty() {
        PathBuf::from(DEFAULT_TARGET_DIR)
    } else {
        PathBuf::from(target_input)
    };

    // 3) Supabase güncelleme kontrolü ("Güncellensinmi?")
    println!();
    let update_result = checks::check_supabase_update(Some(&source_dir), Some(&target_dir), None);
    checks::print_update_check_result(&update_result);
    if update_result.update_available {
        let answer = prompt_line("Güncellensinmi? (E/H) [E]: ")
            .map_err(|e| format!("Güncelleme onayı okunamadı: {e}"))?;
        if parse_yes_no(&answer, true) {
            println!(
                "Güncelleme onaylandı (hedef sürüm: v{}). Yerel kurulum tamamlandıktan sonra Supabase güncelleyicisi ile dosyalar eşitlenebilir.",
                update_result.latest_version.as_deref().unwrap_or(INSTALLER_VERSION)
            );
        } else {
            println!("Güncelleme atlandı; yerel v{INSTALLER_VERSION} paketi kurulacak.");
        }
    }

    // 4) Kurulum özeti ve kullanıcı onayı
    let comp_label = components
        .iter()
        .map(|c| c.as_str())
        .collect::<Vec<_>>()
        .join(", ");
    println!();
    println!("Kurulum Özeti:");
    println!("  Kaynak    : {}", source_dir.display());
    println!("  Hedef     : {}", target_dir.display());
    println!("  Bileşenler: {comp_label}");
    let confirm = prompt_line("Kurulum başlatılsın mı? (E/H) [E]: ")
        .map_err(|e| format!("Kurulum onayı okunamadı: {e}"))?;
    if !parse_yes_no(&confirm, true) {
        println!("Kurulum kullanıcı tarafından iptal edildi.");
        return Ok(());
    }

    execute_install(InstallOptions {
        source_dir,
        target_dir,
        components,
        dry_run: false,
    })
}

/// Kurulum raporunu kullanıcı dostu Türkçe biçimde basar.
fn execute_install(options: InstallOptions) -> Result<(), String> {
    let report = installer::install(&options)?;

    for warning in &report.warnings {
        println!("[UYARI] {warning}");
    }

    if report.dry_run {
        println!(
            "[DRY-RUN] Planlanan dosya sayısı: {} ({} bayt). Hiçbir dosya yazılmadı.",
            report.planned_file_count, report.total_bytes
        );
        return Ok(());
    }

    println!(
        "[TAMAMLANDI] Boost IDE v{INSTALLER_VERSION} kuruldu: {} dosya ({} bayt).",
        report.installed_file_count, report.total_bytes
    );
    if let Some(manifest_path) = &report.manifest_path {
        println!("  Manifest      : {}", manifest_path.display());
    }
    if let Some(verify) = &report.verification {
        println!(
            "  SHA-256 Onayı : {}/{} dosya doğrulandı.",
            verify.matched_files, verify.checked_files
        );
    }
    Ok(())
}

fn run() -> Result<(), String> {
    let args: Vec<String> = env::args().skip(1).collect();
    match parse_cli(&args)? {
        CliAction::Help => {
            print_usage();
            Ok(())
        }
        CliAction::Wizard => run_interactive_wizard(),
        CliAction::CheckUpdate { source, target } => {
            let result = checks::check_supabase_update(Some(&source), Some(&target), None);
            checks::print_update_check_result(&result);
            Ok(())
        }
        CliAction::SelfTest => {
            let report = installer::run_self_test()?;
            println!("=== BoostInstaller-3.0 Self-Test Sonucu ===");
            println!("  Dry-run dosya planı    : {} dosya (GEÇTİ)", report.dry_run_files);
            println!("  Kurulum + SHA-256      : {} dosya (GEÇTİ)", report.installed_files);
            println!(
                "  Manifest doğrulama     : {}",
                if report.manifest_verified { "GEÇTİ" } else { "BAŞARISIZ" }
            );
            println!(
                "  Bozuk dosya algılama   : {}",
                if report.tamper_detected { "GEÇTİ" } else { "BAŞARISIZ" }
            );
            println!(
                "  Geri alma (rollback)   : {}",
                if report.rollback_verified { "GEÇTİ" } else { "BAŞARISIZ" }
            );
            println!(
                "  Temiz kaldırma         : {}",
                if report.uninstall_cleaned { "GEÇTİ" } else { "BAŞARISIZ" }
            );
            Ok(())
        }
        CliAction::Uninstall { target } => {
            let report = installer::uninstall(&target)?;
            println!("[KALDIRMA] Hedef: {}", target.display());
            println!("  Silinen dosya         : {}", report.removed_files);
            println!("  Zaten eksik dosya     : {}", report.already_missing_files);
            println!("  Silinen boş klasör    : {}", report.removed_dirs);
            println!(
                "  Manifest kaldırıldı   : {}",
                if report.manifest_removed { "evet" } else { "hayır" }
            );
            if !report.failed_entries.is_empty() {
                for err in &report.failed_entries {
                    eprintln!("[HATA] {err}");
                }
                return Err(format!(
                    "{} dosya/kayıt kaldırılırken hata oluştu.",
                    report.failed_entries.len()
                ));
            }
            Ok(())
        }
        CliAction::Install(options) => execute_install(options),
    }
}

fn main() -> ExitCode {
    enable_utf8_console();
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(err) => {
            eprintln!("[HATA] {err}");
            ExitCode::FAILURE
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cli_bayraklari_dogru_ayrisir() {
        assert!(matches!(parse_cli(&[]).unwrap(), CliAction::Wizard));
        assert!(matches!(
            parse_cli(&["--self-test".to_string()]).unwrap(),
            CliAction::SelfTest
        ));
        assert!(matches!(
            parse_cli(&["--check-update".to_string()]).unwrap(),
            CliAction::CheckUpdate { .. }
        ));

        let install_action = parse_cli(&[
            "--install".to_string(),
            r"C:\Temp\BoostTest".to_string(),
            "--source".to_string(),
            r"C:\Temp\Dist".to_string(),
            "--components".to_string(),
            "ide,security,win".to_string(),
            "--dry-run".to_string(),
        ])
        .unwrap();

        match install_action {
            CliAction::Install(opts) => {
                assert_eq!(opts.target_dir, PathBuf::from(r"C:\Temp\BoostTest"));
                assert_eq!(opts.source_dir, PathBuf::from(r"C:\Temp\Dist"));
                assert_eq!(
                    opts.components,
                    vec![ComponentId::Ide, ComponentId::Security, ComponentId::Win]
                );
                assert!(opts.dry_run);
            }
            other => panic!("Beklenen Install, gelen: {other:?}"),
        }

        // Değer verilmeden çağrılan --install varsayılan C:\BoostApp3 kullanmalıdır.
        match parse_cli(&["--install".to_string()]).unwrap() {
            CliAction::Install(opts) => {
                assert_eq!(opts.target_dir, PathBuf::from(DEFAULT_TARGET_DIR));
                assert_eq!(opts.source_dir, PathBuf::from(DEFAULT_SOURCE_DIR));
            }
            other => panic!("Beklenen Install, gelen: {other:?}"),
        }

        assert!(parse_cli(&["--tanimsiz-bayrak".to_string()]).is_err());
    }

    #[test]
    fn yes_no_ayristirici_turkce_ve_varsayilani_destekler() {
        assert!(parse_yes_no("e", false));
        assert!(parse_yes_no("Evet", false));
        assert!(parse_yes_no("Y", false));
        assert!(!parse_yes_no("h", true));
        assert!(!parse_yes_no("hayır", true));
        assert!(parse_yes_no("", true));
        assert!(!parse_yes_no("", false));
    }
}
