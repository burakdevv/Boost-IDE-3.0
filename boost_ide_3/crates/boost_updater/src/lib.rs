//! @file    lib.rs
//! @module  boost_updater
//! @purpose Boost IDE için Supabase Auth, Storage, sürüm yayınlama ve Windows uyumlu
//!          güvenli otomatik güncelleme çekirdeğini dışa aktarır.
//!
//! Mimari dört bağımsız alt modülden oluşur:
//! - `config`: `supabase_config.json` yükleme, doğrulama ve varsayılan yayın (publishable) ayarları.
//! - `semver`: SemVer 2.0.0 ayrıştırma ve öncelik karşılaştırması.
//! - `client`: Supabase Auth, PostgREST, Storage yükleme ve SHA-256 doğrulamalı indirme.
//! - `installer`: Windows kilitli dosya (`.exe`/`.dll`) güvenli değişim, geri alma (rollback) ve `.old` temizliği.

pub mod client;
pub mod config;
pub mod installer;
pub mod libraries;
pub mod oauth;
pub mod semver;

pub use client::{
    compute_file_sha256_and_size, detect_file_kind, verify_file_sha256, AuthSession, ReleaseFile,
    ReleaseInfo, SignUpOutcome, SupabaseUpdaterClient, UserProfile,
};
pub use config::{
    is_admin_email, SupabaseConfig, ADMIN_EMAILS, DEFAULT_BUCKET, DEFAULT_CHANNEL,
    DEFAULT_CURRENT_VERSION, DEFAULT_LIBRARIES_BUCKET, DEFAULT_PROJECT_REF,
    DEFAULT_PUBLISHABLE_KEY, DEFAULT_SUPABASE_URL,
};
pub use installer::{apply_staged_updates, cleanup_old_backups};
pub use libraries::{
    is_valid_http_url, slugify_library_name, validate_library_submission, CommunityLibrary,
    LibrarySubmissionInput, ValidatedLibrarySubmission,
};
pub use semver::{compare_versions, is_newer, PreReleaseId, SemVer};
