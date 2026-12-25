//! @file    installer.rs
//! @module  boost_updater::installer
//! @purpose Doğrulanmış güncelleme dosyalarını Windows'ta çalışan `.exe`/`.dll` kilitlerine
//!          takılmadan `.old` yedekleme ve geri alma (rollback) güvencesiyle yerine taşır.
//!
//! Windows işletim sistemi çalışan bir ikili dosyanın üzerine doğrudan yazılmasına izin
//! vermez, ancak aynı birim (volume) içinde yeniden adlandırılmasına (`.old`) izin verir.
//! Bu modül tüm güncellemeyi bu mekanizma üzerine kurar; herhangi bir adımda hata olursa
//! tamamlanan önceki adımları ters sırada geri alır.

use std::fs;
use std::path::{Path, PathBuf};

/// Geri alma (rollback) sırasında kullanılmak üzere tamamlanan tek bir taşıma adımı.
struct AppliedStep {
    staged_source: PathBuf,
    target_path: PathBuf,
    backup_path: Option<PathBuf>,
    moved_with_rename: bool,
}

/// Sahnelenmiş `(kaynak_dosya, hedef_dosya)` çiftlerini atomik biçimde kurar.
///
/// Her mevcut hedef dosya önce `<hedef>.old` adına taşınır; ardından doğrulanmış yeni
/// dosya hedef konuma yerleştirilir. Farklı sürücüler arası (cross-volume) taşımada
/// hedef klasörde geçici kopya üzerinden geçiş yapılır.
///
/// Herhangi bir hata durumunda daha önce uygulanmış tüm adımlar ters sırada geri alınır
/// ve başarılı kurulan dosya sayısı yalnızca tüm liste tamamlandığında `Ok(adet)` olarak döner.
pub fn apply_staged_updates(staged_files: &[(PathBuf, PathBuf)]) -> Result<usize, String> {
    if staged_files.is_empty() {
        return Ok(0);
    }

    // Dosya sisteminde tek bir değişiklik yapmadan önce tüm girişleri doğrula.
    for (source, target) in staged_files {
        let meta = fs::metadata(source).map_err(|err| {
            format!(
                "Sahnelenmiş güncelleme dosyası bulunamadı ('{}'): {}",
                source.display(),
                err
            )
        })?;
        if !meta.is_file() {
            return Err(format!(
                "Sahnelenmiş yol normal bir dosya değil: '{}'.",
                source.display()
            ));
        }
        if target.file_name().is_none() {
            return Err(format!(
                "Geçersiz hedef dosya yolu: '{}'.",
                target.display()
            ));
        }
        if target.exists() && target.is_dir() {
            return Err(format!(
                "Hedef yol bir dosya değil, klasör: '{}'.",
                target.display()
            ));
        }
    }

    let mut applied_steps: Vec<AppliedStep> = Vec::with_capacity(staged_files.len());

    for (source, target) in staged_files {
        if let Some(parent) = target.parent() {
            if !parent.as_os_str().is_empty() {
                if let Err(err) = fs::create_dir_all(parent) {
                    let rollback_note = rollback_steps(&mut applied_steps);
                    return Err(format!(
                        "Hedef klasör oluşturulamadı ('{}'): {}{}",
                        parent.display(),
                        err,
                        rollback_note
                    ));
                }
            }
        }

        // Mevcut hedef varsa Windows kilit kuralına uygun şekilde `.old` adına taşı.
        let backup_path = if target.exists() {
            let candidate = match allocate_backup_path(target) {
                Ok(path) => path,
                Err(err) => {
                    let rollback_note = rollback_steps(&mut applied_steps);
                    return Err(format!("{}{}", err, rollback_note));
                }
            };
            if let Err(err) = fs::rename(target, &candidate) {
                let rollback_note = rollback_steps(&mut applied_steps);
                return Err(format!(
                    "Mevcut dosya yedeklenemedi ('{}' -> '{}'): {}{}",
                    target.display(),
                    candidate.display(),
                    err,
                    rollback_note
                ));
            }
            Some(candidate)
        } else {
            None
        };

        // Yeni dosyayı hedef konuma yerleştir (önce hızlı rename, gerekirse cross-volume copy).
        match move_into_target(source, target) {
            Ok(moved_with_rename) => {
                applied_steps.push(AppliedStep {
                    staged_source: source.clone(),
                    target_path: target.clone(),
                    backup_path,
                    moved_with_rename,
                });
            }
            Err(err) => {
                // Henüz listeye eklenmeyen mevcut hedefin yedeğini hemen eski adına döndür.
                let mut current_restore_note = String::new();
                if let Some(backup) = &backup_path {
                    if let Err(restore_err) = fs::rename(backup, target) {
                        current_restore_note = format!(
                            " [Mevcut yedek geri yüklenemedi: '{}' -> '{}': {}]",
                            backup.display(),
                            target.display(),
                            restore_err
                        );
                    }
                }
                let rollback_note = rollback_steps(&mut applied_steps);
                return Err(format!(
                    "Yeni dosya hedefe taşınamadı ('{}' -> '{}'): {}{}{}",
                    source.display(),
                    target.display(),
                    err,
                    current_restore_note,
                    rollback_note
                ));
            }
        }
    }

    Ok(applied_steps.len())
}

/// Kurulum dizinindeki önceki güncelleme oturumlarından kalan `.old` yedeklerini temizler.
///
/// Hâlen çalışan bir süreç tarafından kilitli olan `.old` dosyaları sessizce atlanır;
/// bir sonraki uygulama açılışında tekrar denenir. Başarıyla silinen dosya sayısını döndürür.
pub fn cleanup_old_backups(install_dir: &Path) -> usize {
    let entries = match fs::read_dir(install_dir) {
        Ok(iter) => iter,
        Err(_) => return 0,
    };

    let mut removed_count = 0usize;
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() {
            continue;
        }
        let is_old_backup = path
            .extension()
            .and_then(|ext| ext.to_str())
            .map(|ext| ext.eq_ignore_ascii_case("old"))
            .unwrap_or(false);
        if is_old_backup && fs::remove_file(&path).is_ok() {
            removed_count += 1;
        }
    }

    removed_count
}

/// Çakışmasız `<dosya>.old` (gerekirse `<dosya>.1.old`, `<dosya>.2.old`...) yedek yolu üretir.
fn allocate_backup_path(target: &Path) -> Result<PathBuf, String> {
    let file_name = target
        .file_name()
        .and_then(|name| name.to_str())
        .ok_or_else(|| format!("Yedek adı üretilemedi: '{}'.", target.display()))?;
    let parent = target.parent().unwrap_or_else(|| Path::new("."));

    let primary = parent.join(format!("{}.old", file_name));
    if !primary.exists() || fs::remove_file(&primary).is_ok() {
        return Ok(primary);
    }

    // Birincil `.old` dosyası çalışan eski süreç tarafından kilitliyse benzersiz sonek dene.
    for index in 1..=1000u32 {
        let candidate = parent.join(format!("{}.{}.old", file_name, index));
        if !candidate.exists() {
            return Ok(candidate);
        }
    }

    Err(format!(
        "Uygun yedek dosya adı bulunamadı ('{}' için tüm .old yuvaları dolu).",
        target.display()
    ))
}

/// Aynı birimde doğrudan `rename`, farklı birimde geçici kopya + `rename` ile hedefe yerleştirir.
///
/// Dönüş değeri `true` ise doğrudan `rename` yapılmıştır (geri almada kaynak geri konabilir).
fn move_into_target(source: &Path, target: &Path) -> Result<bool, String> {
    match fs::rename(source, target) {
        Ok(()) => Ok(true),
        Err(rename_err) => {
            // Farklı disk bölümlerinde `rename` başarısız olur; hedef dizinde geçici kopya oluştur.
            let file_name = target
                .file_name()
                .and_then(|name| name.to_str())
                .ok_or_else(|| format!("Geçici hedef adı oluşturulamadı: '{}'.", target.display()))?;
            let temp_target = target
                .parent()
                .unwrap_or_else(|| Path::new("."))
                .join(format!("{}.updating.tmp", file_name));

            if let Err(copy_err) = fs::copy(source, &temp_target) {
                let _ = fs::remove_file(&temp_target);
                return Err(format!(
                    "rename hatası ({}); kopyalama yedek yolu da başarısız oldu ({})",
                    rename_err, copy_err
                ));
            }
            if let Err(final_err) = fs::rename(&temp_target, target) {
                let _ = fs::remove_file(&temp_target);
                return Err(format!(
                    "Geçici kopya hedefe taşınamadı: {}",
                    final_err
                ));
            }
            Ok(false)
        }
    }
}

/// Uygulanmış tüm adımları ters sırada geri alır ve oluşabilecek geri alma hatalarını raporlar.
fn rollback_steps(steps: &mut Vec<AppliedStep>) -> String {
    let mut errors = Vec::new();

    while let Some(step) = steps.pop() {
        if step.moved_with_rename {
            if let Err(err) = fs::rename(&step.target_path, &step.staged_source) {
                // Kaynak konuma taşınamıyorsa en azından hedefi kaldır ki eski yedek geri konabilsin.
                if let Err(rm_err) = fs::remove_file(&step.target_path) {
                    errors.push(format!(
                        "'{}' geri alınamadı ({} / {})",
                        step.target_path.display(),
                        err,
                        rm_err
                    ));
                    continue;
                }
            }
        } else if step.target_path.exists() {
            if let Err(rm_err) = fs::remove_file(&step.target_path) {
                errors.push(format!(
                    "Kopyalanmış yeni dosya silinemedi ('{}'): {}",
                    step.target_path.display(),
                    rm_err
                ));
                continue;
            }
        }

        if let Some(backup) = step.backup_path {
            if let Err(err) = fs::rename(&backup, &step.target_path) {
                errors.push(format!(
                    "Yedek geri yüklenemedi ('{}' -> '{}'): {}",
                    backup.display(),
                    step.target_path.display(),
                    err
                ));
            }
        }
    }

    if errors.is_empty() {
        String::new()
    } else {
        format!(" [Geri alma uyarıları: {}]", errors.join("; "))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};
    use std::time::{SystemTime, UNIX_EPOCH};

    static TEST_COUNTER: AtomicU64 = AtomicU64::new(0);

    fn temp_workspace(label: &str) -> PathBuf {
        let seq = TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let root = std::env::temp_dir().join(format!(
            "boost_updater_inst_{}_{}_{}_{}",
            label,
            std::process::id(),
            nanos,
            seq
        ));
        fs::create_dir_all(&root).expect("Test klasörü oluşturulmalı");
        root
    }

    #[test]
    fn apply_updates_creates_old_backup_and_replaces_files() {
        let root = temp_workspace("replace");
        let staged_dir = root.join("staged");
        let install_dir = root.join("install");
        fs::create_dir_all(&staged_dir).expect("staged oluşturulmalı");
        fs::create_dir_all(&install_dir).expect("install oluşturulmalı");

        let staged_exe = staged_dir.join("boost_ide.exe");
        let target_exe = install_dir.join("boost_ide.exe");
        let staged_bib = staged_dir.join("core.bib");
        let target_bib = install_dir.join("core.bib");

        fs::write(&target_exe, b"OLD_EXE").expect("Eski exe yazılmalı");
        fs::write(&staged_exe, b"NEW_EXE").expect("Yeni exe yazılmalı");
        fs::write(&staged_bib, b"NEW_BIB").expect("Yeni bib yazılmalı");

        let count = apply_staged_updates(&[
            (staged_exe.clone(), target_exe.clone()),
            (staged_bib.clone(), target_bib.clone()),
        ])
        .expect("Güncelleme uygulanmalı");

        assert_eq!(count, 2);
        assert_eq!(fs::read(&target_exe).expect("Yeni exe okunmalı"), b"NEW_EXE");
        assert_eq!(
            fs::read(install_dir.join("boost_ide.exe.old")).expect("Yedek okunmalı"),
            b"OLD_EXE"
        );
        assert_eq!(fs::read(&target_bib).expect("Yeni bib okunmalı"), b"NEW_BIB");

        let removed = cleanup_old_backups(&install_dir);
        assert_eq!(removed, 1);
        assert!(!install_dir.join("boost_ide.exe.old").exists());
        assert!(target_exe.exists());
        assert!(target_bib.exists());

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn rollback_restores_previous_files_when_later_step_fails() {
        let root = temp_workspace("rollback");
        let staged_dir = root.join("staged");
        let install_dir = root.join("install");
        fs::create_dir_all(&staged_dir).expect("staged oluşturulmalı");
        fs::create_dir_all(&install_dir).expect("install oluşturulmalı");

        let staged_first = staged_dir.join("first.dll");
        let target_first = install_dir.join("first.dll");
        let staged_second = staged_dir.join("second.dll");
        // İkinci hedefin üst yolu olarak normal bir dosya oluştur; `create_dir_all`
        // ikinci adımda deterministik olarak başarısız olur ve ilk adım geri alınır.
        let blocker_file = install_dir.join("blocker");
        fs::write(&blocker_file, b"NOT_A_DIR").expect("Engelleyici dosya yazılmalı");
        let target_second = blocker_file.join("second.dll");

        fs::write(&target_first, b"ORIGINAL_V1").expect("Eski dll yazılmalı");
        fs::write(&staged_first, b"UPDATED_V2").expect("Yeni dll yazılmalı");
        fs::write(&staged_second, b"SECOND_V2").expect("İkinci dll yazılmalı");

        let err = apply_staged_updates(&[
            (staged_first.clone(), target_first.clone()),
            (staged_second.clone(), target_second),
        ]);
        assert!(err.is_err(), "İkinci adımda hata dönmeliydi");

        // İlk dosya tamamen orijinal içeriğine dönmüş olmalı ve yedek kalmamalı.
        assert_eq!(
            fs::read(&target_first).expect("İlk dll geri yüklenmiş olmalı"),
            b"ORIGINAL_V1"
        );
        assert!(!install_dir.join("first.dll.old").exists());
        assert!(staged_first.exists(), "İlk sahnelenmiş dosya geri konmalı");

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn prevalidation_rejects_missing_staged_file_without_mutation() {
        let root = temp_workspace("preval");
        let install_dir = root.join("install");
        fs::create_dir_all(&install_dir).expect("install oluşturulmalı");
        let target = install_dir.join("app.exe");
        fs::write(&target, b"SAFE").expect("Hedef yazılmalı");

        let missing = root.join("does_not_exist.exe");
        assert!(apply_staged_updates(&[(missing, target.clone())]).is_err());
        assert_eq!(fs::read(&target).expect("Hedef dokunulmamış olmalı"), b"SAFE");

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn cleanup_old_backups_handles_multiple_and_missing_dir() {
        let root = temp_workspace("cleanup");
        fs::write(root.join("a.exe.old"), b"1").expect("a.exe.old");
        fs::write(root.join("b.dll.1.old"), b"2").expect("b.dll.1.old");
        fs::write(root.join("c.exe"), b"3").expect("c.exe");
        fs::write(root.join("d.OLD"), b"4").expect("d.OLD");

        assert_eq!(cleanup_old_backups(&root), 3);
        assert!(root.join("c.exe").exists());
        assert_eq!(cleanup_old_backups(&root.join("nonexistent")), 0);

        let _ = fs::remove_dir_all(&root);
    }
}
