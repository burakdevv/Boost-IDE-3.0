//! @file    oauth.rs
//! @module  boost_updater::oauth
//! @purpose Masaüstü uygulaması için istemci gizli anahtarı (client_secret) gömmeden
//!          RFC 7636 PKCE (S256) ve yerel `127.0.0.1:<port>/callback` geri dönüş sunucusu
//!          üzerinden güvenli Supabase Google OAuth 2.0 girişini uygular.

use crate::client::{parse_auth_response, AuthSession, SupabaseUpdaterClient};
use sha2::{Digest, Sha256};
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::process::Command;
use std::time::{Duration, Instant};

const CALLBACK_TIMEOUT: Duration = Duration::from_secs(180);

/// Base64URL (dolgusuz / no-pad) kodlama — RFC 7636 `code_verifier` / `code_challenge` için.
pub fn base64url_encode(input: &[u8]) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    let mut out = String::with_capacity((input.len() * 4 + 2) / 3);
    let mut i = 0;
    while i < input.len() {
        let b0 = input[i] as u32;
        let b1 = if i + 1 < input.len() { input[i + 1] as u32 } else { 0 };
        let b2 = if i + 2 < input.len() { input[i + 2] as u32 } else { 0 };
        let n = (b0 << 16) | (b1 << 8) | b2;
        out.push(TABLE[((n >> 18) & 0x3F) as usize] as char);
        out.push(TABLE[((n >> 12) & 0x3F) as usize] as char);
        if i + 1 < input.len() {
            out.push(TABLE[((n >> 6) & 0x3F) as usize] as char);
        }
        if i + 2 < input.len() {
            out.push(TABLE[(n & 0x3F) as usize] as char);
        }
        i += 3;
    }
    out
}

/// Kriptografik rastgele 32 bayttan `code_verifier` üretir (Windows `BCryptGenRandom`).
pub fn generate_pkce_verifier() -> Result<String, String> {
    let mut bytes = [0u8; 32];
    #[cfg(target_os = "windows")]
    {
        #[link(name = "bcrypt")]
        extern "system" {
            fn BCryptGenRandom(
                h_algorithm: isize,
                pb_buffer: *mut u8,
                cb_buffer: u32,
                dw_flags: u32,
            ) -> i32;
        }
        const BCRYPT_USE_SYSTEM_PREFERRED_RNG: u32 = 0x0000_0002;
        let status = unsafe {
            BCryptGenRandom(0, bytes.as_mut_ptr(), bytes.len() as u32, BCRYPT_USE_SYSTEM_PREFERRED_RNG)
        };
        if status != 0 {
            return Err(format!("PKCE rastgele sayı üretilemedi (NTSTATUS: 0x{:08X}).", status));
        }
    }
    #[cfg(not(target_os = "windows"))]
    {
        let mut f = std::fs::File::open("/dev/urandom")
            .map_err(|e| format!("PKCE entropi kaynağı açılamadı: {}", e))?;
        f.read_exact(&mut bytes)
            .map_err(|e| format!("PKCE entropi okunamadı: {}", e))?;
    }
    Ok(base64url_encode(&bytes))
}

/// `S256` yöntemiyle PKCE `code_challenge` üretir.
pub fn compute_pkce_challenge(verifier: &str) -> String {
    let hash = Sha256::digest(verifier.as_bytes());
    base64url_encode(&hash)
}

fn percent_encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 16);
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push('%');
            out.push_str(&format!("{:02X}", b));
        }
    }
    out
}

fn percent_decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let Ok(hex_str) = std::str::from_utf8(&bytes[i + 1..i + 3]) {
                if let Ok(val) = u8::from_str_radix(hex_str, 16) {
                    out.push(val);
                    i += 3;
                    continue;
                }
            }
        }
        out.push(if bytes[i] == b'+' { b' ' } else { bytes[i] });
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

fn open_system_browser(url: &str) -> Result<(), String> {
    #[cfg(target_os = "windows")]
    {
        // `cmd /C start` içinde `&` karakterlerini ayırmak için boş pencere başlığı kullanılır.
        let safe_url = url.replace('&', "^&");
        Command::new("cmd")
            .args(["/C", "start", "", &safe_url])
            .spawn()
            .map_err(|e| format!("Varsayılan tarayıcı açılamadı: {}", e))?;
        Ok(())
    }
    #[cfg(not(target_os = "windows"))]
    {
        Command::new("xdg-open")
            .arg(url)
            .spawn()
            .map_err(|e| format!("Varsayılan tarayıcı açılamadı: {}", e))?;
        Ok(())
    }
}

fn extract_query_param(query: &str, key: &str) -> Option<String> {
    for pair in query.split('&') {
        let mut it = pair.splitn(2, '=');
        let k = it.next()?;
        let v = it.next().unwrap_or("");
        if k == key {
            return Some(percent_decode(v));
        }
    }
    None
}

fn write_html_response(mut stream: TcpStream, ok: bool, title: &str, message: &str) {
    let accent = if ok { "#22c55e" } else { "#ef4444" };
    let body = format!(
        "<!DOCTYPE html><html lang=\"tr\"><head><meta charset=\"utf-8\"><title>{}</title>\
        <style>body{{margin:0;background:#181818;color:#e5e7eb;font-family:'Segoe UI',sans-serif;\
        display:flex;align-items:center;justify-content:center;height:100vh;}}\
        .card{{background:#252526;border:1px solid #3c3c3c;border-top:3px solid {};\
        border-radius:10px;padding:28px 32px;max-width:460px;text-align:center;}}\
        h2{{margin:0 0 10px 0;font-size:19px;}}p{{margin:0;color:#94a3b8;font-size:14px;line-height:1.5;}}</style>\
        </head><body><div class=\"card\"><h2>{}</h2><p>{}</p></div></body></html>",
        title, accent, title, message
    );
    let resp = format!(
        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
        body.len(),
        body
    );
    let _ = stream.write_all(resp.as_bytes());
    let _ = stream.flush();
}

impl SupabaseUpdaterClient {
    /// Varsayılan tarayıcıyı açarak Google OAuth 2.0 + PKCE (`S256`) girişini başlatır,
    /// yerel `127.0.0.1:<port>/callback` adresinden `code` parametresini yakalar ve
    /// `POST /auth/v1/token?grant_type=pkce` ile doğrulanmış `AuthSession` döndürür.
    pub fn sign_in_google_oauth_pkce(&self) -> Result<AuthSession, String> {
        let verifier = generate_pkce_verifier()?;
        let challenge = compute_pkce_challenge(&verifier);

        let listener = TcpListener::bind("127.0.0.1:0")
            .map_err(|e| format!("Yerel OAuth callback sunucusu başlatılamadı: {}", e))?;
        let port = listener
            .local_addr()
            .map_err(|e| format!("Callback portu okunamadı: {}", e))?
            .port();
        listener
            .set_nonblocking(true)
            .map_err(|e| format!("Callback sunucusu ayarlanamadı: {}", e))?;

        let redirect_to = format!("http://127.0.0.1:{}/callback", port);
        let auth_url = format!(
            "{}/auth/v1/authorize?provider=google&redirect_to={}&code_challenge={}&code_challenge_method=S256",
            self.config.normalized_url(),
            percent_encode(&redirect_to),
            percent_encode(&challenge)
        );
        open_system_browser(&auth_url)?;

        let deadline = Instant::now() + CALLBACK_TIMEOUT;
        let auth_code = loop {
            if Instant::now() >= deadline {
                return Err("Google girişi zaman aşımına uğradı (180 sn).".to_string());
            }
            match listener.accept() {
                Ok((mut stream, _)) => {
                    let _ = stream.set_read_timeout(Some(Duration::from_secs(5)));
                    let mut buf = [0u8; 4096];
                    let n = match stream.read(&mut buf) {
                        Ok(n) if n > 0 => n,
                        _ => continue,
                    };
                    let req = String::from_utf8_lossy(&buf[..n]);
                    let first_line = req.lines().next().unwrap_or("");
                    let path = first_line.split_whitespace().nth(1).unwrap_or("");
                    if !path.starts_with("/callback") {
                        continue;
                    }
                    let query = path.splitn(2, '?').nth(1).unwrap_or("");
                    if let Some(err) = extract_query_param(query, "error_description")
                        .or_else(|| extract_query_param(query, "error"))
                    {
                        write_html_response(stream, false, "Giriş Başarısız", &err);
                        return Err(format!("Google OAuth hatası: {}", err));
                    }
                    if let Some(code) = extract_query_param(query, "code") {
                        write_html_response(
                            stream,
                            true,
                            "Giriş Başarılı",
                            "Google hesabın doğrulandı. Bu sekmeyi kapatıp Boost IDE 3.0 penceresine dönebilirsin.",
                        );
                        break code;
                    }
                    write_html_response(
                        stream,
                        false,
                        "Eksik Kod",
                        "Supabase PKCE yetkilendirme kodu alınamadı. Tekrar deneyin.",
                    );
                    return Err("OAuth dönüşünde 'code' parametresi bulunamadı.".to_string());
                }
                Err(ref e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                    std::thread::sleep(Duration::from_millis(120));
                }
                Err(e) => {
                    return Err(format!("Callback bağlantısı hatası: {}", e));
                }
            }
        };

        let token_url = format!(
            "{}/auth/v1/token?grant_type=pkce",
            self.config.normalized_url()
        );
        let payload = serde_json::json!({
            "auth_code": auth_code,
            "code_verifier": verifier
        });
        let response = self
            .agent
            .post(&token_url)
            .set("apikey", &self.config.publishable_key)
            .set("Content-Type", "application/json")
            .send_json(payload)
            .map_err(|err| format!("Supabase PKCE token takası başarısız: {}", err))?;

        parse_auth_response(response, "Google OAuth")
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pkce_challenge_matches_rfc7636_s256() {
        // RFC 7636 Ek B standart test vektörü
        let verifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk";
        let expected = "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM";
        assert_eq!(compute_pkce_challenge(verifier), expected);
    }

    #[test]
    fn query_param_parser_decodes_values() {
        let q = "state=abc&code=pkce%2F123%2Bxyz&ok=1";
        assert_eq!(extract_query_param(q, "code").as_deref(), Some("pkce/123+xyz"));
        assert_eq!(extract_query_param(q, "missing"), None);
    }
}
