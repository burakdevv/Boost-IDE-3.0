//! @file    semver.rs
//! @module  boost_updater::semver
//! @purpose SemVer 2.0.0 sürüm dizgelerini katı kurallarla ayrıştırır ve öncelik sıralaması yapar.
//!
//! Standart kütüphane dışında hiçbir bağımlılık kullanmaz; ön sürüm (`pre-release`)
//! etiketlerini ve yapı üst bilgisini (`build metadata`) SemVer 2.0.0 §11'e göre işler.

use std::cmp::Ordering;
use std::fmt;
use std::str::FromStr;

/// Bir SemVer ön sürüm (pre-release) belirteci.
///
/// SemVer 2.0.0 kuralına göre tamamen sayısal belirteçler sayısal olarak karşılaştırılır
/// ve her zaman alfasayısal belirteçlerden daha düşük önceliğe sahiptir.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum PreReleaseId {
    /// Yalnızca ASCII rakamlardan oluşan belirteç (örnek: `1`, `12`).
    Numeric(u64),
    /// En az bir harf veya tire içeren belirteç (örnek: `alpha`, `rc-1`).
    AlphaNumeric(String),
}

impl Ord for PreReleaseId {
    fn cmp(&self, other: &Self) -> Ordering {
        match (self, other) {
            (Self::Numeric(a), Self::Numeric(b)) => a.cmp(b),
            // SemVer 2.0.0 §11.4.3: Sayısal belirteç her zaman alfasayısaldan küçüktür.
            (Self::Numeric(_), Self::AlphaNumeric(_)) => Ordering::Less,
            (Self::AlphaNumeric(_), Self::Numeric(_)) => Ordering::Greater,
            (Self::AlphaNumeric(a), Self::AlphaNumeric(b)) => a.cmp(b),
        }
    }
}

impl PartialOrd for PreReleaseId {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

impl fmt::Display for PreReleaseId {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Numeric(n) => write!(f, "{}", n),
            Self::AlphaNumeric(s) => f.write_str(s),
        }
    }
}

/// Ayrıştırılmış SemVer 2.0.0 sürüm modeli.
///
/// Eşitlik ve sıralama (`Ord` / `PartialEq`) kurallarında `build_metadata` alanı
/// SemVer 2.0.0 şartnamesi gereği bilinçli olarak göz ardı edilir.
#[derive(Debug, Clone)]
pub struct SemVer {
    /// Kırıcı değişiklikleri ifade eden ana (major) sürüm numarası.
    pub major: u64,
    /// Geriye uyumlu yeni özellikleri ifade eden ara (minor) sürüm numarası.
    pub minor: u64,
    /// Hata düzeltmelerini ifade eden yama (patch) sürüm numarası.
    pub patch: u64,
    /// Boşsa kararlı (stable) sürüm; doluysa ön sürüm (pre-release) belirteçleri.
    pub pre_release: Vec<PreReleaseId>,
    /// Karşılaştırmaya katılmayan yapı üst bilgisi (`+build.123`).
    pub build_metadata: Option<String>,
}

impl SemVer {
    /// Bir sürüm dizgesini (`"3.1.0"`, `"v3.1.0-beta.2+sha.abc"` vb.) ayrıştırır.
    ///
    /// Başındaki tekil `'v'` veya `'V'` öneki isteğe bağlı olarak kabul edilir.
    pub fn parse(input: &str) -> Result<Self, String> {
        let trimmed = input.trim();
        if trimmed.is_empty() {
            return Err("Sürüm dizgesi boş olamaz.".to_string());
        }

        let without_v = trimmed
            .strip_prefix('v')
            .or_else(|| trimmed.strip_prefix('V'))
            .unwrap_or(trimmed);

        // Yapı üst bilgisini (`+...`) en başta ayırarak çekirdek ve ön sürüm çözümünü sadeleştir.
        let (before_build, build_metadata) = match without_v.split_once('+') {
            Some((left, build)) => {
                validate_build_metadata(build)?;
                (left, Some(build.to_string()))
            }
            None => (without_v, None),
        };

        // İlk `-` ayırıcısından sonrası ön sürüm belirteçleridir (içinde ek `-` bulunabilir).
        let (core, pre_release) = match before_build.split_once('-') {
            Some((left, pre)) => (left, parse_pre_release(pre)?),
            None => (before_build, Vec::new()),
        };

        let mut parts = core.split('.');
        let major_str = parts
            .next()
            .ok_or_else(|| format!("Geçersiz SemVer biçimi: '{}'.", input))?;
        let minor_str = parts
            .next()
            .ok_or_else(|| format!("Eksik minor sürüm numarası: '{}'.", input))?;
        let patch_str = parts
            .next()
            .ok_or_else(|| format!("Eksik patch sürüm numarası: '{}'.", input))?;

        if parts.next().is_some() {
            return Err(format!(
                "Geçersiz SemVer biçimi (3'ten fazla sayısal bölüm): '{}'.",
                input
            ));
        }

        let major = parse_core_number(major_str, input)?;
        let minor = parse_core_number(minor_str, input)?;
        let patch = parse_core_number(patch_str, input)?;

        Ok(Self {
            major,
            minor,
            patch,
            pre_release,
            build_metadata,
        })
    }

    /// Bu sürümün kararlı (ön sürüm eki olmayan) olup olmadığını bildirir.
    pub fn is_stable(&self) -> bool {
        self.pre_release.is_empty()
    }
}

impl PartialEq for SemVer {
    fn eq(&self, other: &Self) -> bool {
        self.cmp(other) == Ordering::Equal
    }
}

impl Eq for SemVer {}

impl PartialOrd for SemVer {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

impl Ord for SemVer {
    fn cmp(&self, other: &Self) -> Ordering {
        let core_cmp = self
            .major
            .cmp(&other.major)
            .then_with(|| self.minor.cmp(&other.minor))
            .then_with(|| self.patch.cmp(&other.patch));
        if core_cmp != Ordering::Equal {
            return core_cmp;
        }

        // SemVer 2.0.0 §11.3: Aynı çekirdek sürümde kararlı sürüm, ön sürümden daha yenidir.
        match (self.pre_release.is_empty(), other.pre_release.is_empty()) {
            (true, true) => Ordering::Equal,
            (true, false) => Ordering::Greater,
            (false, true) => Ordering::Less,
            (false, false) => {
                for (left, right) in self.pre_release.iter().zip(other.pre_release.iter()) {
                    let ord = left.cmp(right);
                    if ord != Ordering::Equal {
                        return ord;
                    }
                }
                self.pre_release.len().cmp(&other.pre_release.len())
            }
        }
    }
}

impl fmt::Display for SemVer {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}.{}.{}", self.major, self.minor, self.patch)?;
        if !self.pre_release.is_empty() {
            f.write_str("-")?;
            for (index, id) in self.pre_release.iter().enumerate() {
                if index > 0 {
                    f.write_str(".")?;
                }
                write!(f, "{}", id)?;
            }
        }
        if let Some(build) = &self.build_metadata {
            write!(f, "+{}", build)?;
        }
        Ok(())
    }
}

impl FromStr for SemVer {
    type Err = String;

    fn from_str(s: &str) -> Result<Self, Self::Err> {
        Self::parse(s)
    }
}

/// İki SemVer sürüm dizgesini karşılaştırarak `remote` sürümünün `local` sürümüne göre
/// sıralamasını döndürür.
pub fn compare_versions(remote: &str, local: &str) -> Result<Ordering, String> {
    let remote_ver = SemVer::parse(remote)?;
    let local_ver = SemVer::parse(local)?;
    Ok(remote_ver.cmp(&local_ver))
}

/// Uzak sürüm (`remote`), yerel sürümden (`local`) kesinlikle daha yeniyse `true` döner.
///
/// Sürümlerden herhangi biri ayrıştırılamazsa güvenli tarafta kalarak `false` döner;
/// böylece bozuk bir sunucu yanıtı istemcide yanlış güncelleme veya panik tetiklemez.
pub fn is_newer(remote: &str, local: &str) -> bool {
    matches!(compare_versions(remote, local), Ok(Ordering::Greater))
}

fn parse_core_number(segment: &str, full_input: &str) -> Result<u64, String> {
    if segment.is_empty() || !segment.bytes().all(|b| b.is_ascii_digit()) {
        return Err(format!(
            "Geçersiz sayısal sürüm bölümü '{}' ('{}').",
            segment, full_input
        ));
    }
    // SemVer 2.0.0 §2: Sıfırdan farklı sayılarda baştaki sıfır yasaktır (`01` geçersiz).
    if segment.len() > 1 && segment.starts_with('0') {
        return Err(format!(
            "Sürüm bölümünde baştaki sıfır kullanılamaz: '{}' ('{}').",
            segment, full_input
        ));
    }
    segment.parse::<u64>().map_err(|err| {
        format!(
            "Sürüm numarası u64 sınırını aştı: '{}' ('{}'): {}",
            segment, full_input, err
        )
    })
}

fn is_valid_ident_byte(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || byte == b'-'
}

fn parse_pre_release(raw: &str) -> Result<Vec<PreReleaseId>, String> {
    if raw.is_empty() {
        return Err("Ön sürüm (pre-release) bölümü boş olamaz.".to_string());
    }
    let mut ids = Vec::new();
    for segment in raw.split('.') {
        if segment.is_empty() || !segment.bytes().all(is_valid_ident_byte) {
            return Err(format!("Geçersiz ön sürüm belirteci: '{}'.", segment));
        }
        if segment.bytes().all(|b| b.is_ascii_digit()) {
            if segment.len() > 1 && segment.starts_with('0') {
                return Err(format!(
                    "Sayısal ön sürüm belirtecinde baştaki sıfır kullanılamaz: '{}'.",
                    segment
                ));
            }
            let value = segment.parse::<u64>().map_err(|err| {
                format!("Sayısal ön sürüm belirteci ayrıştırılamadı '{}': {}", segment, err)
            })?;
            ids.push(PreReleaseId::Numeric(value));
        } else {
            ids.push(PreReleaseId::AlphaNumeric(segment.to_string()));
        }
    }
    Ok(ids)
}

fn validate_build_metadata(raw: &str) -> Result<(), String> {
    if raw.is_empty() {
        return Err("Yapı üst bilgisi (build metadata) boş olamaz.".to_string());
    }
    for segment in raw.split('.') {
        if segment.is_empty() || !segment.bytes().all(is_valid_ident_byte) {
            return Err(format!("Geçersiz yapı üst bilgisi belirteci: '{}'.", segment));
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn core_version_comparisons() {
        assert!(is_newer("3.0.1", "3.0.0"));
        assert!(is_newer("3.1.0", "3.0.99"));
        assert!(is_newer("4.0.0", "3.9.9"));
        assert!(is_newer("v3.2.0", "3.1.9"));
        assert!(!is_newer("3.0.0", "3.0.0"));
        assert!(!is_newer("2.9.9", "3.0.0"));
        assert!(!is_newer("v3.0.0", "3.0.0"));
    }

    #[test]
    fn prerelease_precedence_chain() {
        // SemVer 2.0.0 §11.4.4 resmi sıralama zinciri.
        let ordered = [
            "1.0.0-alpha",
            "1.0.0-alpha.1",
            "1.0.0-alpha.beta",
            "1.0.0-beta",
            "1.0.0-beta.2",
            "1.0.0-beta.11",
            "1.0.0-rc.1",
            "1.0.0",
            "1.0.1-alpha",
        ];

        for pair in ordered.windows(2) {
            assert!(
                is_newer(pair[1], pair[0]),
                "{} sürümü {} sürümünden daha yeni olmalı",
                pair[1],
                pair[0]
            );
            assert!(
                !is_newer(pair[0], pair[1]),
                "{} sürümü {} sürümünden daha yeni olmamalı",
                pair[0],
                pair[1]
            );
        }
    }

    #[test]
    fn build_metadata_is_ignored_in_ordering() {
        let ord = compare_versions("3.0.0+build.20261225", "3.0.0+build.1").expect("Geçerli olmalı");
        assert_eq!(ord, Ordering::Equal);
        assert!(!is_newer("3.0.0+build.999", "3.0.0+build.1"));
        assert_eq!(
            SemVer::parse("3.0.0+exp.sha.5114f85")
                .expect("Ayrıştırılmalı")
                .to_string(),
            "3.0.0+exp.sha.5114f85"
        );
    }

    #[test]
    fn invalid_versions_are_rejected_safely() {
        let invalid = [
            "",
            "3",
            "3.0",
            "3.0.0.1",
            "03.0.0",
            "3.01.0",
            "3.0.01",
            "3.0.0-",
            "3.0.0+",
            "3.0.0-01",
            "3.0.0-alpha..1",
            "3.0.0-alpha_1",
            "abc.def.ghi",
        ];
        for bad in invalid {
            assert!(SemVer::parse(bad).is_err(), "'{}' reddedilmeliydi", bad);
            assert!(!is_newer(bad, "1.0.0"));
            assert!(!is_newer("1.0.0", bad));
        }
    }
}
