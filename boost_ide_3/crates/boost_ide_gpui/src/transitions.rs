//! # transitions.rs — Boost IDE 3.0 Yumuşak Panel, Modal ve Bildirim Geçişleri
//!
//! @file    transitions.rs
//! @module  UI.Transitions
//! @purpose `SKILLS.md` standartlarına uygun `150ms–220ms ease-out` kübik
//!          geçiş eğrisiyle yan panel açılış/kapanışlarını, modal saydamlık
//!          ve dikey oturma hareketlerini, sağ tık menü açılışlarını ve kısa
//!          süreli bildirim (toast) kapsülünü CPU dostu olarak canlandırır.

use std::time::{Duration, Instant};

/// Kübik `ease-out` zamanlama fonksiyonu (`t` in `0.0..=1.0`).
#[inline]
pub fn ease_out_cubic(t: f32) -> f32 {
    let clamped = t.clamp(0.0, 1.0);
    let inv = 1.0 - clamped;
    1.0 - inv * inv * inv
}

/// İki skaler değer arasında yumuşatılmış doğrusal geçiş (`0.0 -> 1.0`).
#[derive(Debug, Clone)]
pub struct AnimatedValue {
    current: f32,
    start: f32,
    target: f32,
    started_at: Instant,
    duration: Duration,
}

impl AnimatedValue {
    /// Verilen başlangıç değerinde durgun bir geçiş nesnesi oluşturur.
    pub fn new(initial: f32, duration_ms: u64) -> Self {
        Self {
            current: initial,
            start: initial,
            target: initial,
            started_at: Instant::now(),
            duration: Duration::from_millis(duration_ms.max(1)),
        }
    }

    /// Yeni bir hedef değere yumuşak geçiş başlatır (aynı hedef ise sıfırlamaz).
    pub fn set_target(&mut self, next_target: f32) {
        if (self.target - next_target).abs() < 0.001 {
            return;
        }
        self.start = self.current;
        self.target = next_target;
        self.started_at = Instant::now();
    }

    /// Anlık değeri yeniden hesaplar; hala hareket halindeyse `true` döndürür.
    pub fn tick(&mut self) -> bool {
        if (self.current - self.target).abs() < 0.001 {
            self.current = self.target;
            return false;
        }
        let elapsed = self.started_at.elapsed().as_secs_f32();
        let dur = self.duration.as_secs_f32();
        if elapsed >= dur {
            self.current = self.target;
            return true;
        }
        let p = ease_out_cubic(elapsed / dur);
        self.current = self.start + (self.target - self.start) * p;
        true
    }

    pub fn value(&self) -> f32 {
        self.current
    }

    pub fn is_animating(&self) -> bool {
        (self.current - self.target).abs() >= 0.001
    }
}

/// Kısa süreli bildirim (toast) kapsülü durumu.
#[derive(Debug, Clone)]
pub struct ToastState {
    pub message: String,
    pub is_error: bool,
    pub shown_at: Instant,
    pub duration: Duration,
}

impl ToastState {
    pub fn new(message: impl Into<String>, is_error: bool) -> Self {
        Self {
            message: message.into(),
            is_error,
            shown_at: Instant::now(),
            duration: Duration::from_millis(2400),
        }
    }

    /// Bildirimin anlık saydamlık değerini (`0.0..=1.0`) döndürür; süresi dolduysa `None`.
    pub fn opacity(&self) -> Option<f32> {
        let elapsed = self.shown_at.elapsed().as_secs_f32();
        let total = self.duration.as_secs_f32();
        if elapsed >= total {
            return None;
        }
        if elapsed < 0.16 {
            Some(ease_out_cubic(elapsed / 0.16))
        } else if elapsed > total - 0.28 {
            Some(ease_out_cubic((total - elapsed) / 0.28))
        } else {
            Some(1.0)
        }
    }
}

/// IDE'nin tüm panel/modal/menü geçiş değerlerini tek yapıda toplar.
pub struct UiTransitions {
    pub sidebar: AnimatedValue,
    pub inspector: AnimatedValue,
    pub terminal: AnimatedValue,
    pub modal_alpha: AnimatedValue,
    pub context_menu_alpha: AnimatedValue,
    pub toast: Option<ToastState>,
}

impl UiTransitions {
    pub fn new() -> Self {
        Self {
            sidebar: AnimatedValue::new(1.0, 180),
            inspector: AnimatedValue::new(1.0, 180),
            terminal: AnimatedValue::new(1.0, 180),
            modal_alpha: AnimatedValue::new(0.0, 160),
            context_menu_alpha: AnimatedValue::new(0.0, 120),
            toast: None,
        }
    }

    pub fn show_toast(&mut self, message: impl Into<String>, is_error: bool) {
        self.toast = Some(ToastState::new(message, is_error));
    }

    /// Her zamanlayıcı adımında tüm geçişleri ilerletir; yeniden çizim gerekiyorsa `true`.
    pub fn tick_all(&mut self) -> bool {
        let mut dirty = false;
        dirty |= self.sidebar.tick();
        dirty |= self.inspector.tick();
        dirty |= self.terminal.tick();
        dirty |= self.modal_alpha.tick();
        dirty |= self.context_menu_alpha.tick();
        if let Some(toast) = &self.toast {
            if toast.opacity().is_none() {
                self.toast = None;
            }
            dirty = true;
        }
        dirty
    }

    pub fn is_busy(&self) -> bool {
        self.sidebar.is_animating()
            || self.inspector.is_animating()
            || self.terminal.is_animating()
            || self.modal_alpha.is_animating()
            || self.context_menu_alpha.is_animating()
            || self.toast.is_some()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ease_out_cubic_bounds_and_monotonicity() {
        assert!((ease_out_cubic(0.0) - 0.0).abs() < 1e-5);
        assert!((ease_out_cubic(1.0) - 1.0).abs() < 1e-5);
        assert!(ease_out_cubic(0.5) > 0.5);
        assert!(ease_out_cubic(0.25) < ease_out_cubic(0.75));
    }
}
