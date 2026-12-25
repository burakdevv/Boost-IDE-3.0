/**
 * @file    boost_stdlib.h
 * @module  Boost.StdLib
 * @purpose Boost Standart Kütüphanesi (boost_stdlib.dll) için 670 gerçek C-ABI
 *          fonksiyon bildirimini ve boost_c_core.h (335 fonksiyon) ile birlikte
 *          toplam 1005 fonksiyonluk kapsamlı standart kütüphane sözleşmesini tanımlar.
 *          Ayrıca C++20 modunda .bst kodundan doğal kısa adlarla doğrudan çağrılabilen
 *          inline sarıcıları sunar.
 *          Bağımlılıklar: boost_export.h, boost_c_core.h, <stddef.h>, <stdint.h>
 *                         (C++ modunda ek olarak <string>).
 */
#pragma once

#include "boost_export.h"
#include "boost_c_core.h"

#include <stddef.h>
#include <stdint.h>

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * KATEGORİ 1: MOUSE + KLAVYE + PANO (std_input) — 100 FONKSİYON
 * ============================================================================
 * Neden anlık durum (polling) + geçiş (pressed/released) ayrımı: Oyun ve
 * masaüstü GUI döngülerinde her karede (frame) deterministik girdi okuması
 * yapmak ve tuş tekrarlarını (key repeat) yanlışlıkla yeni basım saymamak için.
 */

/* --- Girdi Döngüsü ve Fare (Mouse) API (24) --- */
/** @brief Klavye ve fare durum tamponunu yeni kare (frame) için günceller. */
BOOST_STDLIB_API void boost_input_poll(void);
/** @brief Tüm girdi durumlarını ve fare delta değerlerini sıfırlar. */
BOOST_STDLIB_API void boost_input_reset(void);
BOOST_STDLIB_API int32_t boost_mouse_x(void);
BOOST_STDLIB_API int32_t boost_mouse_y(void);
BOOST_STDLIB_API int32_t boost_mouse_screen_x(void);
BOOST_STDLIB_API int32_t boost_mouse_screen_y(void);
BOOST_STDLIB_API int32_t boost_mouse_dx(void);
BOOST_STDLIB_API int32_t boost_mouse_dy(void);
/** @brief Belirtilen fare düğmesinin (0:Sol, 1:Sağ, 2:Orta, 3:X1, 4:X2) basılı olup olmadığını döndürür. */
BOOST_STDLIB_API int32_t boost_mouse_down(int32_t button);
BOOST_STDLIB_API int32_t boost_mouse_left_down(void);
BOOST_STDLIB_API int32_t boost_mouse_right_down(void);
BOOST_STDLIB_API int32_t boost_mouse_middle_down(void);
BOOST_STDLIB_API int32_t boost_mouse_x1_down(void);
BOOST_STDLIB_API int32_t boost_mouse_x2_down(void);
BOOST_STDLIB_API int32_t boost_mouse_pressed(int32_t button);
BOOST_STDLIB_API int32_t boost_mouse_released(int32_t button);
BOOST_STDLIB_API int32_t boost_mouse_left_pressed(void);
BOOST_STDLIB_API int32_t boost_mouse_right_pressed(void);
BOOST_STDLIB_API int32_t boost_mouse_left_released(void);
BOOST_STDLIB_API int32_t boost_mouse_right_released(void);
BOOST_STDLIB_API int32_t boost_mouse_wheel(void);
BOOST_STDLIB_API int32_t boost_mouse_set_pos(int32_t x, int32_t y);
BOOST_STDLIB_API void boost_mouse_show(void);
BOOST_STDLIB_API void boost_mouse_hide(void);

/* --- Klavye Genel ve Değiştirici Tuşlar (14) --- */
BOOST_STDLIB_API int32_t boost_key_down(int32_t vk);
BOOST_STDLIB_API int32_t boost_key_pressed(int32_t vk);
BOOST_STDLIB_API int32_t boost_key_released(int32_t vk);
BOOST_STDLIB_API int32_t boost_key_shift(void);
BOOST_STDLIB_API int32_t boost_key_ctrl(void);
BOOST_STDLIB_API int32_t boost_key_alt(void);
BOOST_STDLIB_API int32_t boost_key_caps(void);
BOOST_STDLIB_API int32_t boost_key_numlock(void);
BOOST_STDLIB_API int32_t boost_key_scrolllock(void);
BOOST_STDLIB_API int32_t boost_key_super(void);
BOOST_STDLIB_API int32_t boost_key_any_down(void);
BOOST_STDLIB_API int32_t boost_key_last_vk(void);
BOOST_STDLIB_API size_t boost_key_name(int32_t vk, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_key_from_name(const char* name);

/* --- Yön, Hareket ve Kontrol Tuşları (20) --- */
BOOST_STDLIB_API int32_t boost_key_w(void);
BOOST_STDLIB_API int32_t boost_key_a(void);
BOOST_STDLIB_API int32_t boost_key_s(void);
BOOST_STDLIB_API int32_t boost_key_d(void);
BOOST_STDLIB_API int32_t boost_key_up(void);
BOOST_STDLIB_API int32_t boost_key_down_arrow(void);
BOOST_STDLIB_API int32_t boost_key_left(void);
BOOST_STDLIB_API int32_t boost_key_right(void);
BOOST_STDLIB_API int32_t boost_key_space(void);
BOOST_STDLIB_API int32_t boost_key_enter(void);
BOOST_STDLIB_API int32_t boost_key_esc(void);
BOOST_STDLIB_API int32_t boost_key_tab(void);
BOOST_STDLIB_API int32_t boost_key_backspace(void);
BOOST_STDLIB_API int32_t boost_key_delete(void);
BOOST_STDLIB_API int32_t boost_key_insert(void);
BOOST_STDLIB_API int32_t boost_key_home(void);
BOOST_STDLIB_API int32_t boost_key_end(void);
BOOST_STDLIB_API int32_t boost_key_page_up(void);
BOOST_STDLIB_API int32_t boost_key_page_down(void);
BOOST_STDLIB_API int32_t boost_key_pause(void);

/* --- Fonksiyon Tuşları F1..F12 (12) --- */
BOOST_STDLIB_API int32_t boost_key_f1(void);
BOOST_STDLIB_API int32_t boost_key_f2(void);
BOOST_STDLIB_API int32_t boost_key_f3(void);
BOOST_STDLIB_API int32_t boost_key_f4(void);
BOOST_STDLIB_API int32_t boost_key_f5(void);
BOOST_STDLIB_API int32_t boost_key_f6(void);
BOOST_STDLIB_API int32_t boost_key_f7(void);
BOOST_STDLIB_API int32_t boost_key_f8(void);
BOOST_STDLIB_API int32_t boost_key_f9(void);
BOOST_STDLIB_API int32_t boost_key_f10(void);
BOOST_STDLIB_API int32_t boost_key_f11(void);
BOOST_STDLIB_API int32_t boost_key_f12(void);

/* --- Rakam Tuşları 0..9 (10) --- */
BOOST_STDLIB_API int32_t boost_key_0(void);
BOOST_STDLIB_API int32_t boost_key_1(void);
BOOST_STDLIB_API int32_t boost_key_2(void);
BOOST_STDLIB_API int32_t boost_key_3(void);
BOOST_STDLIB_API int32_t boost_key_4(void);
BOOST_STDLIB_API int32_t boost_key_5(void);
BOOST_STDLIB_API int32_t boost_key_6(void);
BOOST_STDLIB_API int32_t boost_key_7(void);
BOOST_STDLIB_API int32_t boost_key_8(void);
BOOST_STDLIB_API int32_t boost_key_9(void);

/* --- Sık Kullanılan Kısayol/Etkileşim Harf Tuşları (12) --- */
BOOST_STDLIB_API int32_t boost_key_e(void);
BOOST_STDLIB_API int32_t boost_key_q(void);
BOOST_STDLIB_API int32_t boost_key_r(void);
BOOST_STDLIB_API int32_t boost_key_f(void);
BOOST_STDLIB_API int32_t boost_key_c(void);
BOOST_STDLIB_API int32_t boost_key_v(void);
BOOST_STDLIB_API int32_t boost_key_x(void);
BOOST_STDLIB_API int32_t boost_key_z(void);
BOOST_STDLIB_API int32_t boost_key_i(void);
BOOST_STDLIB_API int32_t boost_key_m(void);
BOOST_STDLIB_API int32_t boost_key_p(void);
BOOST_STDLIB_API int32_t boost_key_g(void);

/* --- Pano (Clipboard) ve Eksen Yardımcıları (8) --- */
BOOST_STDLIB_API size_t boost_clipboard_get(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_clipboard_set(const char* text);
BOOST_STDLIB_API int32_t boost_clipboard_clear(void);
BOOST_STDLIB_API int32_t boost_clipboard_has_text(void);
BOOST_STDLIB_API double boost_input_axis_horizontal(void);
BOOST_STDLIB_API double boost_input_axis_vertical(void);
BOOST_STDLIB_API int32_t boost_input_is_combo_down(int32_t mod_vk, int32_t key_vk);
BOOST_STDLIB_API int32_t boost_input_mouse_in_rect(int32_t x, int32_t y, int32_t w, int32_t h);

/* ============================================================================
 * KATEGORİ 2: GUI, PENCERE, BİLEŞEN, ANİMASYON & İZİNLER (std_gui) — 125 FONKSİYON
 * ============================================================================
 * Neden tamsayı tanıtıcı (int32_t handle) modeli: DLL sınırından ham işaretçi
 * (raw pointer) veya Win32 HWND sızdırmadan güvenli nesne ömrü (use-after-free
 * koruması) ve 4px/8px grid hizalamalı modern developer-tool arayüzü sağlamak için.
 */

/* --- Pencere Yönetimi (25) --- */
BOOST_STDLIB_API int32_t boost_gui_win_create(const char* title, int32_t width, int32_t height);
BOOST_STDLIB_API int32_t boost_gui_win_destroy(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_exists(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_show(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_hide(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_set_title(int32_t win_id, const char* title);
BOOST_STDLIB_API size_t boost_gui_win_get_title(int32_t win_id, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_gui_win_set_pos(int32_t win_id, int32_t x, int32_t y);
BOOST_STDLIB_API int32_t boost_gui_win_get_x(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_get_y(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_set_size(int32_t win_id, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_win_get_width(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_get_height(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_set_bg(int32_t win_id, uint32_t rgba);
BOOST_STDLIB_API uint32_t boost_gui_win_get_bg(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_set_resizable(int32_t win_id, int32_t resizable);
BOOST_STDLIB_API int32_t boost_gui_win_set_topmost(int32_t win_id, int32_t topmost);
BOOST_STDLIB_API int32_t boost_gui_win_set_opacity(int32_t win_id, double opacity);
BOOST_STDLIB_API int32_t boost_gui_win_minimize(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_maximize(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_restore(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_is_open(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_request_close(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_poll_events(int32_t win_id);
BOOST_STDLIB_API int32_t boost_gui_win_count(void);

/* --- GUI Bileşenleri / Widget API (35) --- */
BOOST_STDLIB_API int32_t boost_gui_widget_create_button(int32_t win_id, const char* text, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_label(int32_t win_id, const char* text, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_textbox(int32_t win_id, const char* placeholder, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_checkbox(int32_t win_id, const char* label, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_slider(int32_t win_id, double min_val, double max_val, double initial, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_progress(int32_t win_id, double initial_0_1, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_panel(int32_t win_id, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_divider(int32_t win_id, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_create_badge(int32_t win_id, const char* text, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_destroy(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_exists(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_text(int32_t widget_id, const char* text);
BOOST_STDLIB_API size_t boost_gui_widget_get_text(int32_t widget_id, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_gui_widget_set_bounds(int32_t widget_id, int32_t x, int32_t y, int32_t w, int32_t h);
BOOST_STDLIB_API int32_t boost_gui_widget_get_x(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_get_y(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_get_w(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_get_h(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_visible(int32_t widget_id, int32_t visible);
BOOST_STDLIB_API int32_t boost_gui_widget_is_visible(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_enabled(int32_t widget_id, int32_t enabled);
BOOST_STDLIB_API int32_t boost_gui_widget_is_enabled(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_value(int32_t widget_id, double value);
BOOST_STDLIB_API double boost_gui_widget_get_value(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_checked(int32_t widget_id, int32_t checked);
BOOST_STDLIB_API int32_t boost_gui_widget_is_checked(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_set_fg_color(int32_t widget_id, uint32_t rgba);
BOOST_STDLIB_API int32_t boost_gui_widget_set_bg_color(int32_t widget_id, uint32_t rgba);
BOOST_STDLIB_API int32_t boost_gui_widget_set_border_color(int32_t widget_id, uint32_t rgba);
BOOST_STDLIB_API int32_t boost_gui_widget_set_radius(int32_t widget_id, int32_t radius_px);
BOOST_STDLIB_API int32_t boost_gui_widget_set_font_size(int32_t widget_id, int32_t size_px);
BOOST_STDLIB_API int32_t boost_gui_widget_is_hovered(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_is_clicked(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_focus(int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_widget_count(void);

/* --- Animasyon ve Yerleşim Yardımcıları (25) --- */
BOOST_STDLIB_API int32_t boost_gui_anim_create(double from_val, double to_val, double duration_ms, int32_t easing_id);
BOOST_STDLIB_API int32_t boost_gui_anim_destroy(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_start(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_pause(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_resume(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_reset(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_stop(int32_t anim_id);
BOOST_STDLIB_API double boost_gui_anim_step(int32_t anim_id, double dt_ms);
BOOST_STDLIB_API int32_t boost_gui_anim_step_all(double dt_ms);
BOOST_STDLIB_API double boost_gui_anim_get_value(int32_t anim_id);
BOOST_STDLIB_API double boost_gui_anim_get_progress(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_is_running(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_is_finished(int32_t anim_id);
BOOST_STDLIB_API int32_t boost_gui_anim_set_duration(int32_t anim_id, double duration_ms);
BOOST_STDLIB_API int32_t boost_gui_anim_set_range(int32_t anim_id, double from_val, double to_val);
BOOST_STDLIB_API int32_t boost_gui_anim_set_easing(int32_t anim_id, int32_t easing_id);
BOOST_STDLIB_API int32_t boost_gui_anim_set_loop(int32_t anim_id, int32_t loop);
BOOST_STDLIB_API int32_t boost_gui_anim_set_pingpong(int32_t anim_id, int32_t pingpong);
BOOST_STDLIB_API int32_t boost_gui_anim_set_delay(int32_t anim_id, double delay_ms);
BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_x(int32_t anim_id, int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_y(int32_t anim_id, int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_anim_bind_widget_opacity(int32_t anim_id, int32_t widget_id);
BOOST_STDLIB_API int32_t boost_gui_anim_count(void);
/** @brief Piksel değerini en yakın 4px/8px ızgara (grid) katına hizalar. */
BOOST_STDLIB_API int32_t boost_gui_layout_grid_snap(int32_t px, int32_t grid_step);
/** @brief Modern developer-tool tema token kimliğine karşılık gelen RGBA rengini döndürür. */
BOOST_STDLIB_API uint32_t boost_gui_theme_token_color(int32_t token_id);

/* --- Yetenek / İzin (Permission) Denetimi (24) --- */
BOOST_STDLIB_API void boost_perm_reset_all(void);
BOOST_STDLIB_API void boost_perm_grant_all(void);
BOOST_STDLIB_API void boost_perm_deny_all(void);
BOOST_STDLIB_API void boost_perm_set_fs(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_fs(void);
BOOST_STDLIB_API void boost_perm_set_net(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_net(void);
BOOST_STDLIB_API void boost_perm_set_clipboard(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_clipboard(void);
BOOST_STDLIB_API void boost_perm_set_process(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_process(void);
BOOST_STDLIB_API void boost_perm_set_input(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_input(void);
BOOST_STDLIB_API void boost_perm_set_audio(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_audio(void);
BOOST_STDLIB_API void boost_perm_set_env(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_env(void);
BOOST_STDLIB_API void boost_perm_set_gui(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_gui(void);
BOOST_STDLIB_API void boost_perm_set_registry(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_registry(void);
BOOST_STDLIB_API void boost_perm_set_camera(int32_t allowed);
BOOST_STDLIB_API int32_t boost_perm_check_camera(void);
BOOST_STDLIB_API uint32_t boost_perm_get_mask(void);

/* --- Diyaloglar, Bildirimler ve Ekran Ölçüleri (16) --- */
BOOST_STDLIB_API int32_t boost_dialog_alert(const char* title, const char* message);
BOOST_STDLIB_API int32_t boost_dialog_info(const char* title, const char* message);
BOOST_STDLIB_API int32_t boost_dialog_warn(const char* title, const char* message);
BOOST_STDLIB_API int32_t boost_dialog_error(const char* title, const char* message);
BOOST_STDLIB_API int32_t boost_dialog_confirm(const char* title, const char* message);
BOOST_STDLIB_API int32_t boost_dialog_yes_no_cancel(const char* title, const char* message);
BOOST_STDLIB_API size_t boost_dialog_pick_file(const char* title, const char* filter, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_dialog_save_file(const char* title, const char* default_name, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_dialog_pick_folder(const char* title, char* out_buf, size_t out_cap);
BOOST_STDLIB_API uint32_t boost_dialog_color_pick(uint32_t initial_rgba);
BOOST_STDLIB_API int32_t boost_dialog_notify(const char* title, const char* body);
/** @brief Otomatik testlerde pencere blokajını önlemek için headless (sessiz) modu açar/kapatır. */
BOOST_STDLIB_API void boost_dialog_set_headless(int32_t enabled);
BOOST_STDLIB_API int32_t boost_dialog_is_headless(void);
BOOST_STDLIB_API int32_t boost_dialog_last_result(void);
BOOST_STDLIB_API int32_t boost_gui_screen_width(void);
BOOST_STDLIB_API int32_t boost_gui_screen_height(void);

/* ============================================================================
 * KATEGORİ 3: DOSYA SİSTEMİ, YOL, ORTAM, SİSTEM, ZAMAN, JSON/INI/CSV (115)
 * ============================================================================
 */

/* --- Dosya Sistemi (25) --- */
BOOST_STDLIB_API int32_t boost_fs_exists(const char* path);
BOOST_STDLIB_API int32_t boost_fs_is_file(const char* path);
BOOST_STDLIB_API int32_t boost_fs_is_dir(const char* path);
BOOST_STDLIB_API int64_t boost_fs_file_size(const char* path);
BOOST_STDLIB_API size_t boost_fs_read_text(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_fs_write_text(const char* path, const char* text);
BOOST_STDLIB_API int32_t boost_fs_append_text(const char* path, const char* text);
BOOST_STDLIB_API size_t boost_fs_read_bytes(const char* path, uint8_t* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_fs_write_bytes(const char* path, const void* data, size_t len);
BOOST_STDLIB_API int32_t boost_fs_copy_file(const char* src, const char* dst, int32_t overwrite);
BOOST_STDLIB_API int32_t boost_fs_move_file(const char* src, const char* dst);
BOOST_STDLIB_API int32_t boost_fs_delete_file(const char* path);
BOOST_STDLIB_API int32_t boost_fs_mkdir(const char* path);
BOOST_STDLIB_API int32_t boost_fs_mkdir_all(const char* path);
BOOST_STDLIB_API int32_t boost_fs_rmdir(const char* path);
BOOST_STDLIB_API int32_t boost_fs_rmdir_all(const char* path);
BOOST_STDLIB_API size_t boost_fs_list_dir(const char* dir_path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_fs_list_count(const char* dir_path);
BOOST_STDLIB_API size_t boost_fs_cwd(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_fs_set_cwd(const char* path);
BOOST_STDLIB_API size_t boost_fs_temp_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_fs_home_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int64_t boost_fs_mtime_unix(const char* path);
BOOST_STDLIB_API int32_t boost_fs_touch(const char* path);
BOOST_STDLIB_API size_t boost_fs_read_line(const char* path, int32_t line_index, char* out_buf, size_t out_cap);

/* --- Yol (Path) İşlemleri (15) --- */
BOOST_STDLIB_API size_t boost_path_join(const char* a, const char* b, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_normalize(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_dirname(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_basename(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_stem(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_ext(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_replace_ext(const char* path, const char* new_ext, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_path_is_abs(const char* path);
BOOST_STDLIB_API int32_t boost_path_has_ext(const char* path, const char* ext);
BOOST_STDLIB_API size_t boost_path_to_slash(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_to_backslash(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_abs(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_relative(const char* path, const char* base, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_path_split_root(const char* path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_path_is_valid_name(const char* filename);

/* --- Ortam Değişkenleri (10) --- */
BOOST_STDLIB_API size_t boost_env_get(const char* name, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_env_set(const char* name, const char* value);
BOOST_STDLIB_API int32_t boost_env_unset(const char* name);
BOOST_STDLIB_API int32_t boost_env_has(const char* name);
BOOST_STDLIB_API size_t boost_env_expand(const char* input, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_env_user_name(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_env_computer_name(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_env_exe_path(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_env_exe_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_env_count(void);

/* --- Sistem ve Donanım Bilgisi (15) --- */
BOOST_STDLIB_API size_t boost_sys_os_name(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_sys_arch_name(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_sys_cpu_cores(void);
BOOST_STDLIB_API uint64_t boost_sys_ram_total_mb(void);
BOOST_STDLIB_API uint64_t boost_sys_ram_avail_mb(void);
BOOST_STDLIB_API uint32_t boost_sys_pid(void);
BOOST_STDLIB_API uint32_t boost_sys_tid(void);
BOOST_STDLIB_API uint64_t boost_sys_uptime_ms(void);
BOOST_STDLIB_API int32_t boost_sys_is_admin(void);
BOOST_STDLIB_API int32_t boost_sys_is_64bit(void);
BOOST_STDLIB_API uint32_t boost_sys_page_size(void);
BOOST_STDLIB_API uint64_t boost_sys_disk_free_mb(const char* path);
BOOST_STDLIB_API uint64_t boost_sys_disk_total_mb(const char* path);
BOOST_STDLIB_API void boost_sys_sleep_ms(uint32_t ms);
BOOST_STDLIB_API uint32_t boost_sys_last_error(void);

/* --- Zaman ve Yüksek Çözünürlüklü Monotonik Sayaç (15) --- */
BOOST_STDLIB_API int64_t boost_time_unix_sec(void);
BOOST_STDLIB_API int64_t boost_time_unix_ms(void);
BOOST_STDLIB_API int64_t boost_time_unix_us(void);
BOOST_STDLIB_API int64_t boost_time_monotonic_ms(void);
BOOST_STDLIB_API int64_t boost_time_monotonic_us(void);
BOOST_STDLIB_API int64_t boost_time_monotonic_ns(void);
BOOST_STDLIB_API int32_t boost_time_year(void);
BOOST_STDLIB_API int32_t boost_time_month(void);
BOOST_STDLIB_API int32_t boost_time_day(void);
BOOST_STDLIB_API int32_t boost_time_hour(void);
BOOST_STDLIB_API int32_t boost_time_minute(void);
BOOST_STDLIB_API int32_t boost_time_second(void);
BOOST_STDLIB_API int32_t boost_time_weekday(void);
BOOST_STDLIB_API size_t boost_time_format_iso8601(char* out_buf, size_t out_cap);
BOOST_STDLIB_API double boost_time_stopwatch_delta_ms(int64_t start_us);

/* --- JSON Yardımcıları (15) --- */
BOOST_STDLIB_API int32_t boost_json_validate(const char* json);
BOOST_STDLIB_API size_t boost_json_get_string(const char* json, const char* key, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_json_get_i64(const char* json, const char* key, int64_t* out_val);
BOOST_STDLIB_API int32_t boost_json_get_f64(const char* json, const char* key, double* out_val);
BOOST_STDLIB_API int32_t boost_json_get_bool(const char* json, const char* key, int32_t* out_val);
BOOST_STDLIB_API int32_t boost_json_has_key(const char* json, const char* key);
BOOST_STDLIB_API int32_t boost_json_type_of(const char* json, const char* key);
BOOST_STDLIB_API int32_t boost_json_array_len(const char* json_array);
BOOST_STDLIB_API size_t boost_json_array_get_str(const char* json_array, int32_t index, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_json_array_get_i64(const char* json_array, int32_t index, int64_t* out_val);
BOOST_STDLIB_API size_t boost_json_escape(const char* raw, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_json_build_kv_str(const char* key, const char* val, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_json_build_kv_i64(const char* key, int64_t val, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_json_build_kv_f64(const char* key, double val, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_json_minify(const char* json, char* out_buf, size_t out_cap);

/* --- INI Yapılandırma İşlemleri (10) --- */
BOOST_STDLIB_API size_t boost_ini_get_str(const char* ini_text, const char* section, const char* key, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_ini_get_i64(const char* ini_text, const char* section, const char* key, int64_t* out_val);
BOOST_STDLIB_API int32_t boost_ini_get_f64(const char* ini_text, const char* section, const char* key, double* out_val);
BOOST_STDLIB_API int32_t boost_ini_get_bool(const char* ini_text, const char* section, const char* key, int32_t* out_val);
BOOST_STDLIB_API int32_t boost_ini_has_key(const char* ini_text, const char* section, const char* key);
BOOST_STDLIB_API int32_t boost_ini_has_section(const char* ini_text, const char* section);
BOOST_STDLIB_API size_t boost_ini_set_str(const char* ini_text, const char* section, const char* key, const char* value, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_ini_remove_key(const char* ini_text, const char* section, const char* key, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_ini_section_count(const char* ini_text);
BOOST_STDLIB_API int32_t boost_ini_key_count(const char* ini_text, const char* section);

/* --- CSV Tablo İşlemleri (10) --- */
BOOST_STDLIB_API int32_t boost_csv_row_count(const char* csv_text);
BOOST_STDLIB_API int32_t boost_csv_col_count(const char* csv_text, int32_t row);
BOOST_STDLIB_API size_t boost_csv_get_cell(const char* csv_text, int32_t row, int32_t col, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_csv_get_i64(const char* csv_text, int32_t row, int32_t col, int64_t* out_val);
BOOST_STDLIB_API int32_t boost_csv_get_f64(const char* csv_text, int32_t row, int32_t col, double* out_val);
BOOST_STDLIB_API size_t boost_csv_escape_cell(const char* raw, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_csv_join_row(const char* const* cells, int32_t count, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_csv_find_row(const char* csv_text, int32_t col, const char* needle);
BOOST_STDLIB_API double boost_csv_sum_col(const char* csv_text, int32_t col, int32_t skip_header);
BOOST_STDLIB_API double boost_csv_avg_col(const char* csv_text, int32_t col, int32_t skip_header);

/* ============================================================================
 * KATEGORİ 4: KOLEKSİYONLAR, ALGORİTMALAR, FİZİK 2D & SES BİP (115)
 * ============================================================================
 */

/* --- Dinamik Liste (List<double>) ve Algoritmalar (30) --- */
BOOST_STDLIB_API int32_t boost_list_create(void);
BOOST_STDLIB_API int32_t boost_list_destroy(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_clear(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_len(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_capacity(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_is_empty(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_push(int32_t list_id, double value);
BOOST_STDLIB_API double boost_list_pop(int32_t list_id);
BOOST_STDLIB_API double boost_list_get(int32_t list_id, int32_t index);
BOOST_STDLIB_API int32_t boost_list_set(int32_t list_id, int32_t index, double value);
BOOST_STDLIB_API int32_t boost_list_insert(int32_t list_id, int32_t index, double value);
BOOST_STDLIB_API int32_t boost_list_remove_at(int32_t list_id, int32_t index);
BOOST_STDLIB_API double boost_list_front(int32_t list_id);
BOOST_STDLIB_API double boost_list_back(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_contains(int32_t list_id, double value);
BOOST_STDLIB_API int32_t boost_list_index_of(int32_t list_id, double value);
BOOST_STDLIB_API int32_t boost_list_last_index_of(int32_t list_id, double value);
BOOST_STDLIB_API int32_t boost_list_reverse(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_sort_asc(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_sort_desc(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_shuffle(int32_t list_id, uint64_t seed);
BOOST_STDLIB_API double boost_list_sum(int32_t list_id);
BOOST_STDLIB_API double boost_list_mean(int32_t list_id);
BOOST_STDLIB_API double boost_list_min(int32_t list_id);
BOOST_STDLIB_API double boost_list_max(int32_t list_id);
BOOST_STDLIB_API double boost_list_median(int32_t list_id);
BOOST_STDLIB_API double boost_list_variance(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_clone(int32_t list_id);
BOOST_STDLIB_API int32_t boost_list_binary_search(int32_t list_id, double value);
BOOST_STDLIB_API int32_t boost_list_unique(int32_t list_id);

/* --- Yığın (Stack<double>) (15) --- */
BOOST_STDLIB_API int32_t boost_stack_create(void);
BOOST_STDLIB_API int32_t boost_stack_destroy(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_clear(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_len(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_is_empty(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_push(int32_t stack_id, double value);
BOOST_STDLIB_API double boost_stack_pop(int32_t stack_id);
BOOST_STDLIB_API double boost_stack_peek(int32_t stack_id);
BOOST_STDLIB_API double boost_stack_peek_at(int32_t stack_id, int32_t depth);
BOOST_STDLIB_API int32_t boost_stack_swap_top(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_dup_top(int32_t stack_id);
BOOST_STDLIB_API int32_t boost_stack_contains(int32_t stack_id, double value);
BOOST_STDLIB_API double boost_stack_min(int32_t stack_id);
BOOST_STDLIB_API double boost_stack_max(int32_t stack_id);
BOOST_STDLIB_API double boost_stack_sum(int32_t stack_id);

/* --- Kuyruk (Queue<double>) (15) --- */
BOOST_STDLIB_API int32_t boost_queue_create(void);
BOOST_STDLIB_API int32_t boost_queue_destroy(int32_t queue_id);
BOOST_STDLIB_API int32_t boost_queue_clear(int32_t queue_id);
BOOST_STDLIB_API int32_t boost_queue_len(int32_t queue_id);
BOOST_STDLIB_API int32_t boost_queue_is_empty(int32_t queue_id);
BOOST_STDLIB_API int32_t boost_queue_enqueue(int32_t queue_id, double value);
BOOST_STDLIB_API double boost_queue_dequeue(int32_t queue_id);
BOOST_STDLIB_API double boost_queue_front(int32_t queue_id);
BOOST_STDLIB_API double boost_queue_back(int32_t queue_id);
BOOST_STDLIB_API int32_t boost_queue_contains(int32_t queue_id, double value);
BOOST_STDLIB_API double boost_queue_peek_at(int32_t queue_id, int32_t index);
BOOST_STDLIB_API int32_t boost_queue_reverse(int32_t queue_id);
BOOST_STDLIB_API double boost_queue_min(int32_t queue_id);
BOOST_STDLIB_API double boost_queue_max(int32_t queue_id);
BOOST_STDLIB_API double boost_queue_sum(int32_t queue_id);

/* --- Küme (Set<int64_t>) (15) --- */
BOOST_STDLIB_API int32_t boost_set_create(void);
BOOST_STDLIB_API int32_t boost_set_destroy(int32_t set_id);
BOOST_STDLIB_API int32_t boost_set_clear(int32_t set_id);
BOOST_STDLIB_API int32_t boost_set_len(int32_t set_id);
BOOST_STDLIB_API int32_t boost_set_is_empty(int32_t set_id);
BOOST_STDLIB_API int32_t boost_set_add(int32_t set_id, int64_t value);
BOOST_STDLIB_API int32_t boost_set_remove(int32_t set_id, int64_t value);
BOOST_STDLIB_API int32_t boost_set_contains(int32_t set_id, int64_t value);
BOOST_STDLIB_API int32_t boost_set_union(int32_t set_a, int32_t set_b);
BOOST_STDLIB_API int32_t boost_set_intersect(int32_t set_a, int32_t set_b);
BOOST_STDLIB_API int32_t boost_set_diff(int32_t set_a, int32_t set_b);
BOOST_STDLIB_API int32_t boost_set_is_subset(int32_t set_a, int32_t set_b);
BOOST_STDLIB_API int32_t boost_set_equals(int32_t set_a, int32_t set_b);
BOOST_STDLIB_API int64_t boost_set_min(int32_t set_id);
BOOST_STDLIB_API int64_t boost_set_max(int32_t set_id);

/* --- 2D Fizik Motoru (30) --- */
BOOST_STDLIB_API int32_t boost_phys_world_create(double gx, double gy);
BOOST_STDLIB_API int32_t boost_phys_world_destroy(int32_t world_id);
BOOST_STDLIB_API int32_t boost_phys_world_set_gravity(int32_t world_id, double gx, double gy);
BOOST_STDLIB_API double boost_phys_world_get_gx(int32_t world_id);
BOOST_STDLIB_API double boost_phys_world_get_gy(int32_t world_id);
BOOST_STDLIB_API int32_t boost_phys_world_step(int32_t world_id, double dt_sec);
BOOST_STDLIB_API int32_t boost_phys_world_body_count(int32_t world_id);
BOOST_STDLIB_API int32_t boost_phys_body_create(int32_t world_id, double x, double y, double mass);
BOOST_STDLIB_API int32_t boost_phys_body_destroy(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_body_set_pos(int32_t world_id, int32_t body_id, double x, double y);
BOOST_STDLIB_API double boost_phys_body_get_x(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API double boost_phys_body_get_y(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_body_set_vel(int32_t world_id, int32_t body_id, double vx, double vy);
BOOST_STDLIB_API double boost_phys_body_get_vx(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API double boost_phys_body_get_vy(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_body_set_mass(int32_t world_id, int32_t body_id, double mass);
BOOST_STDLIB_API double boost_phys_body_get_mass(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_body_set_restitution(int32_t world_id, int32_t body_id, double e);
BOOST_STDLIB_API int32_t boost_phys_body_set_friction(int32_t world_id, int32_t body_id, double mu);
BOOST_STDLIB_API int32_t boost_phys_body_set_damping(int32_t world_id, int32_t body_id, double damping);
BOOST_STDLIB_API int32_t boost_phys_body_set_static(int32_t world_id, int32_t body_id, int32_t is_static);
BOOST_STDLIB_API int32_t boost_phys_body_is_static(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_body_set_radius(int32_t world_id, int32_t body_id, double radius);
BOOST_STDLIB_API int32_t boost_phys_body_set_box(int32_t world_id, int32_t body_id, double width, double height);
BOOST_STDLIB_API int32_t boost_phys_body_apply_force(int32_t world_id, int32_t body_id, double fx, double fy);
BOOST_STDLIB_API int32_t boost_phys_body_apply_impulse(int32_t world_id, int32_t body_id, double ix, double iy);
BOOST_STDLIB_API double boost_phys_body_kinetic_energy(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API double boost_phys_body_speed(int32_t world_id, int32_t body_id);
BOOST_STDLIB_API int32_t boost_phys_bodies_overlap(int32_t world_id, int32_t body_a, int32_t body_b);
BOOST_STDLIB_API int32_t boost_phys_raycast_hit(int32_t world_id, double ox, double oy, double dx, double dy, double max_dist);

/* --- Ses Bip (Audio Beep) ve Kütüphane Meta Bilgisi (10) --- */
BOOST_STDLIB_API int32_t boost_audio_beep(uint32_t freq_hz, uint32_t duration_ms);
BOOST_STDLIB_API int32_t boost_audio_beep_note(int32_t midi_note, uint32_t duration_ms);
BOOST_STDLIB_API int32_t boost_audio_play_scale(int32_t base_midi, int32_t count, uint32_t step_ms);
BOOST_STDLIB_API void boost_audio_set_mute(int32_t muted);
BOOST_STDLIB_API int32_t boost_audio_is_muted(void);
BOOST_STDLIB_API double boost_audio_freq_from_midi(int32_t midi_note);
BOOST_STDLIB_API int32_t boost_stdlib_version_major(void);
BOOST_STDLIB_API int32_t boost_stdlib_version_minor(void);
BOOST_STDLIB_API int32_t boost_stdlib_c_core_function_count(void);
/** @brief boost_c_core (335) + boost_stdlib (670) = 1005 toplam gerçek fonksiyon sayısını döndürür. */
BOOST_STDLIB_API int32_t boost_stdlib_total_function_count(void);

/* ============================================================================
 * KATEGORİ 5: KRİPTO VE GÜVENLİK (std_crypto) — 35 FONKSİYON
 * ============================================================================
 * Neden sabit boyutlu hex tamponları ve sabit zamanlı karşılaştırma: DLL sınırında
 * bellek sahipliği belirsizliğini ve zamanlama yan kanal (timing side-channel)
 * sızıntılarını ortadan kaldırmak için.
 */
BOOST_STDLIB_API int32_t boost_crypto_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_sha256_str(const char* text, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_sha512_hex(const uint8_t* data, size_t len, char out_hex[129]);
BOOST_STDLIB_API int32_t boost_crypto_sha512_str(const char* text, char out_hex[129]);
BOOST_STDLIB_API int32_t boost_crypto_hmac_sha256_hex(const uint8_t* key, size_t key_len, const uint8_t* data, size_t data_len, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_hmac_sha256_str(const char* key, const char* text, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_pbkdf2_sha256_hex(const char* password, const uint8_t* salt, size_t salt_len, uint32_t iterations, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, const uint8_t* in_data, uint8_t* out_data, size_t len);
BOOST_STDLIB_API int32_t boost_crypto_random_bytes(uint8_t* out_buf, size_t len);
BOOST_STDLIB_API uint32_t boost_crypto_random_u32(void);
BOOST_STDLIB_API uint64_t boost_crypto_random_u64(void);
BOOST_STDLIB_API size_t boost_crypto_random_hex(size_t byte_len, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_crypto_random_token(size_t char_len, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_crypto_const_time_eq(const uint8_t* a, const uint8_t* b, size_t len);
BOOST_STDLIB_API int32_t boost_crypto_const_time_str_eq(const char* a, const char* b);
BOOST_STDLIB_API void boost_crypto_secure_zero(void* ptr, size_t len);
BOOST_STDLIB_API uint64_t boost_crypto_crc64(const uint8_t* data, size_t len);
BOOST_STDLIB_API uint64_t boost_crypto_crc64_str(const char* text);
BOOST_STDLIB_API int32_t boost_crypto_sha256_file(const char* path, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_sha512_file(const char* path, char out_hex[129]);
BOOST_STDLIB_API uint64_t boost_crypto_crc64_file(const char* path);
BOOST_STDLIB_API int32_t boost_crypto_verify_file_sha256(const char* path, const char* expected_hex);
BOOST_STDLIB_API int32_t boost_crypto_xor_cipher(const uint8_t* data, size_t len, const uint8_t* key, size_t key_len, uint8_t* out_buf);
BOOST_STDLIB_API uint32_t boost_crypto_rotl32(uint32_t x, uint32_t n);
BOOST_STDLIB_API uint32_t boost_crypto_rotr32(uint32_t x, uint32_t n);
BOOST_STDLIB_API uint64_t boost_crypto_rotl64(uint64_t x, uint32_t n);
BOOST_STDLIB_API uint64_t boost_crypto_rotr64(uint64_t x, uint32_t n);
BOOST_STDLIB_API size_t boost_crypto_base64url_encode(const uint8_t* data, size_t len, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_crypto_base64url_decode(const char* text, uint8_t* out_buf, size_t out_cap);
BOOST_STDLIB_API uint64_t boost_crypto_siphash24(const uint8_t key[16], const uint8_t* data, size_t len);
BOOST_STDLIB_API int32_t boost_crypto_blake2s_hex(const uint8_t* data, size_t len, char out_hex[65]);
BOOST_STDLIB_API int32_t boost_crypto_hkdf_sha256(const uint8_t* ikm, size_t ikm_len, const uint8_t* salt, size_t salt_len, const uint8_t* info, size_t info_len, uint8_t* out_okm, size_t okm_len);
BOOST_STDLIB_API double boost_crypto_shannon_entropy(const uint8_t* data, size_t len);
BOOST_STDLIB_API int32_t boost_crypto_password_strength(const char* password);
BOOST_STDLIB_API size_t boost_crypto_uuid_v4_secure(char* out_buf, size_t out_cap);

/* ============================================================================
 * KATEGORİ 6: WIN10 / WIN11 İŞLETİM SİSTEMİ GENİŞLETİLMİŞ API (std_winos) — 30 FONKSİYON
 * ============================================================================
 * Neden doğrudan Win32/HKCU/CPUID sarmalayıcıları: Boost uygulamalarının yönetici
 * izni gerektirmeden DPI, tema, kayıt defteri, özel dizin ve işlemci yeteneklerini
 * güvenli C-ABI üzerinden sorgulayabilmesi için.
 */
BOOST_STDLIB_API uint32_t boost_os_win_build_number(void);
BOOST_STDLIB_API int32_t boost_os_is_windows11(void);
BOOST_STDLIB_API int32_t boost_os_is_windows10(void);
BOOST_STDLIB_API int32_t boost_os_monitor_count(void);
BOOST_STDLIB_API int32_t boost_os_primary_dpi(void);
BOOST_STDLIB_API double boost_os_dpi_scale(void);
BOOST_STDLIB_API int32_t boost_os_battery_percent(void);
BOOST_STDLIB_API int32_t boost_os_is_on_ac_power(void);
BOOST_STDLIB_API int32_t boost_os_dark_theme_enabled(void);
BOOST_STDLIB_API int32_t boost_os_high_contrast_enabled(void);
BOOST_STDLIB_API int32_t boost_os_reduce_motion_enabled(void);
BOOST_STDLIB_API size_t boost_os_reg_read_hkcu(const char* subkey, const char* value_name, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_os_reg_write_hkcu(const char* subkey, const char* value_name, const char* value);
BOOST_STDLIB_API int32_t boost_os_reg_delete_hkcu_value(const char* subkey, const char* value_name);
BOOST_STDLIB_API int32_t boost_os_reg_key_exists_hkcu(const char* subkey);
BOOST_STDLIB_API size_t boost_os_locale_name(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_os_timezone_offset_min(void);
BOOST_STDLIB_API size_t boost_os_windows_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_os_system_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_os_appdata_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_os_local_appdata_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_os_desktop_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_os_documents_dir(char* out_buf, size_t out_cap);
BOOST_STDLIB_API uint64_t boost_os_process_memory_kb(void);
BOOST_STDLIB_API uint32_t boost_os_process_handle_count(void);
BOOST_STDLIB_API int32_t boost_os_cpu_has_avx2(void);
BOOST_STDLIB_API int32_t boost_os_cpu_has_sse42(void);
BOOST_STDLIB_API size_t boost_os_cpu_brand(char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_os_set_process_dpi_v2(void);
BOOST_STDLIB_API uint32_t boost_os_logical_drives_mask(void);

/* ============================================================================
 * KATEGORİ 7: MATRİS 2x2 / 3x3 / 4x4 LİNEER CEBİR (std_matrix) — 35 FONKSİYON
 * ============================================================================
 * Neden satır-öncelikli (row-major) düz double dizileri: Hem C11 hem C++20 hem
 * de AVX2 vektörleştirme döngülerinde sıfır yapı dolgusu (struct padding) ile
 * doğrudan bellek erişimi sağlamak için.
 */
BOOST_STDLIB_API void boost_mat2_identity(double out[4]);
BOOST_STDLIB_API void boost_mat2_add(const double a[4], const double b[4], double out[4]);
BOOST_STDLIB_API void boost_mat2_sub(const double a[4], const double b[4], double out[4]);
BOOST_STDLIB_API void boost_mat2_mul(const double a[4], const double b[4], double out[4]);
BOOST_STDLIB_API void boost_mat2_scale(const double a[4], double s, double out[4]);
BOOST_STDLIB_API void boost_mat2_transpose(const double a[4], double out[4]);
BOOST_STDLIB_API double boost_mat2_det(const double a[4]);
BOOST_STDLIB_API double boost_mat2_trace(const double a[4]);
BOOST_STDLIB_API int32_t boost_mat2_inverse(const double a[4], double out[4]);
BOOST_STDLIB_API void boost_mat2_rot(double rad, double out[4]);
BOOST_STDLIB_API void boost_mat2_mul_vec2(const double m[4], double x, double y, double* out_x, double* out_y);
BOOST_STDLIB_API void boost_mat3_identity(double out[9]);
BOOST_STDLIB_API void boost_mat3_add(const double a[9], const double b[9], double out[9]);
BOOST_STDLIB_API void boost_mat3_sub(const double a[9], const double b[9], double out[9]);
BOOST_STDLIB_API void boost_mat3_mul(const double a[9], const double b[9], double out[9]);
BOOST_STDLIB_API void boost_mat3_scale(const double a[9], double s, double out[9]);
BOOST_STDLIB_API void boost_mat3_transpose(const double a[9], double out[9]);
BOOST_STDLIB_API double boost_mat3_det(const double a[9]);
BOOST_STDLIB_API double boost_mat3_trace(const double a[9]);
BOOST_STDLIB_API int32_t boost_mat3_inverse(const double a[9], double out[9]);
BOOST_STDLIB_API void boost_mat3_rot_z(double rad, double out[9]);
BOOST_STDLIB_API void boost_mat3_mul_vec3(const double m[9], double x, double y, double z, double* out_x, double* out_y, double* out_z);
BOOST_STDLIB_API void boost_mat4_identity(double out[16]);
BOOST_STDLIB_API void boost_mat4_add(const double a[16], const double b[16], double out[16]);
BOOST_STDLIB_API void boost_mat4_sub(const double a[16], const double b[16], double out[16]);
BOOST_STDLIB_API void boost_mat4_mul(const double a[16], const double b[16], double out[16]);
BOOST_STDLIB_API void boost_mat4_transpose(const double a[16], double out[16]);
BOOST_STDLIB_API double boost_mat4_det(const double a[16]);
BOOST_STDLIB_API double boost_mat4_trace(const double a[16]);
BOOST_STDLIB_API int32_t boost_mat4_inverse(const double a[16], double out[16]);
BOOST_STDLIB_API void boost_mat4_translate(double tx, double ty, double tz, double out[16]);
BOOST_STDLIB_API void boost_mat4_scale_xyz(double sx, double sy, double sz, double out[16]);
BOOST_STDLIB_API void boost_mat4_rot_x(double rad, double out[16]);
BOOST_STDLIB_API void boost_mat4_rot_y(double rad, double out[16]);
BOOST_STDLIB_API void boost_mat4_perspective(double fov_y_rad, double aspect, double near_z, double far_z, double out[16]);

/* ============================================================================
 * KATEGORİ 8: SİNYAL İŞLEME VE DSP (std_dsp) — 30 FONKSİYON
 * ============================================================================
 * Neden yerinde (in-place) ve arabellekli DSP fonksiyonları: Gerçek zamanlı ses
 * ve sensör akışlarında döngü içi heap tahsisi yapmadan sıfır-gecikmeli işleme
 * sunmak için.
 */
BOOST_STDLIB_API double boost_dsp_sine(double phase_rad);
BOOST_STDLIB_API double boost_dsp_square(double phase_rad);
BOOST_STDLIB_API double boost_dsp_triangle(double phase_rad);
BOOST_STDLIB_API double boost_dsp_sawtooth(double phase_rad);
BOOST_STDLIB_API double boost_dsp_db_to_linear(double db);
BOOST_STDLIB_API double boost_dsp_linear_to_db(double amp);
BOOST_STDLIB_API double boost_dsp_rms(const double* samples, size_t count);
BOOST_STDLIB_API double boost_dsp_peak(const double* samples, size_t count);
BOOST_STDLIB_API double boost_dsp_energy(const double* samples, size_t count);
BOOST_STDLIB_API double boost_dsp_dc_offset(const double* samples, size_t count);
BOOST_STDLIB_API void boost_dsp_remove_dc(double* samples, size_t count);
BOOST_STDLIB_API void boost_dsp_normalize(double* samples, size_t count, double target_peak);
BOOST_STDLIB_API void boost_dsp_apply_gain(double* samples, size_t count, double gain);
BOOST_STDLIB_API void boost_dsp_clip(double* samples, size_t count, double min_val, double max_val);
BOOST_STDLIB_API double boost_dsp_soft_clip_tanh(double x);
BOOST_STDLIB_API double boost_dsp_zero_crossing_rate(const double* samples, size_t count);
BOOST_STDLIB_API double boost_dsp_window_hann(size_t index, size_t size);
BOOST_STDLIB_API double boost_dsp_window_hamming(size_t index, size_t size);
BOOST_STDLIB_API double boost_dsp_window_blackman(size_t index, size_t size);
BOOST_STDLIB_API void boost_dsp_apply_hann(double* samples, size_t count);
BOOST_STDLIB_API void boost_dsp_lowpass_1p(const double* in_buf, double* out_buf, size_t count, double cutoff_hz, double sample_rate);
BOOST_STDLIB_API void boost_dsp_highpass_1p(const double* in_buf, double* out_buf, size_t count, double cutoff_hz, double sample_rate);
BOOST_STDLIB_API void boost_dsp_moving_avg(const double* in_buf, double* out_buf, size_t count, size_t window_size);
BOOST_STDLIB_API void boost_dsp_convolve(const double* sig, size_t sig_len, const double* kernel, size_t kernel_len, double* out_buf, size_t out_cap);
BOOST_STDLIB_API double boost_dsp_dot(const double* a, const double* b, size_t count);
BOOST_STDLIB_API double boost_dsp_autocorr_lag(const double* samples, size_t count, size_t lag);
BOOST_STDLIB_API void boost_dsp_dft_mag(const double* samples, size_t count, double* out_mags, size_t out_bins);
BOOST_STDLIB_API double boost_dsp_dominant_freq(const double* samples, size_t count, double sample_rate);
BOOST_STDLIB_API void boost_dsp_mix(const double* a, const double* b, double* out_buf, size_t count, double mix_b);
BOOST_STDLIB_API void boost_dsp_fade_in_out(double* samples, size_t count, size_t fade_in_samples, size_t fade_out_samples);

/* ============================================================================
 * KATEGORİ 9: GELİŞMİŞ METİN VE DESEN İŞLEME (std_text) — 30 FONKSİYON
 * ============================================================================
 * Neden bağımsız desen/benzerlik/biçimlendirme katmanı: Harici regex kütüphanesi
 * şişkinliği olmadan glob, semver, case dönüşümü ve metin benzerliği sunmak için.
 */
BOOST_STDLIB_API int32_t boost_text_glob_match(const char* pattern, const char* text);
BOOST_STDLIB_API int32_t boost_text_glob_imatch(const char* pattern, const char* text);
BOOST_STDLIB_API size_t boost_text_slugify(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_snake_case(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_camel_case(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_pascal_case(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_kebab_case(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_truncate_ellipsis(const char* src, size_t max_len, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_wrap_lines(const char* src, size_t width, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_indent_lines(const char* src, size_t spaces, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_dedent_lines(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_normalize_newlines(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_strip_ansi(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_html_escape(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_html_unescape(const char* src, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_text_is_email_like(const char* s);
BOOST_STDLIB_API int32_t boost_text_is_uuid(const char* s);
BOOST_STDLIB_API int32_t boost_text_is_hex_string(const char* s);
BOOST_STDLIB_API int32_t boost_text_is_identifier(const char* s);
BOOST_STDLIB_API int32_t boost_text_is_semver(const char* s);
BOOST_STDLIB_API int32_t boost_text_compare_semver(const char* a, const char* b);
BOOST_STDLIB_API int32_t boost_text_natural_cmp(const char* a, const char* b);
BOOST_STDLIB_API double boost_text_jaccard_similarity(const char* a, const char* b);
BOOST_STDLIB_API double boost_text_dice_similarity(const char* a, const char* b);
BOOST_STDLIB_API size_t boost_text_hamming_distance(const char* a, const char* b);
BOOST_STDLIB_API size_t boost_text_soundex(const char* word, char out_code[5]);
BOOST_STDLIB_API size_t boost_text_extract_between(const char* src, const char* left_delim, const char* right_delim, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_text_get_token(const char* src, int32_t delim, int32_t index, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_text_count_tokens(const char* src, int32_t delim);
BOOST_STDLIB_API size_t boost_text_mask_secret(const char* src, size_t visible_tail, char* out_buf, size_t out_cap);

/* ============================================================================
 * KATEGORİ 10: AĞ VE URL YARDIMCILARI (std_neturl) — 25 FONKSİYON
 * ============================================================================
 * Neden saf ayrıştırıcı (socket gerektirmeyen) ağ yardımcıları: Çevrimdışı
 * doğrulama, URL yönlendirme, CIDR erişim denetimi ve HTTP durum sınıflaması için.
 */
BOOST_STDLIB_API int32_t boost_net_is_valid_ipv4(const char* ip);
BOOST_STDLIB_API int32_t boost_net_is_valid_ipv6(const char* ip);
BOOST_STDLIB_API uint32_t boost_net_ipv4_to_u32(const char* ip);
BOOST_STDLIB_API size_t boost_net_u32_to_ipv4(uint32_t ip_be, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_net_ipv4_is_private(uint32_t ip_be);
BOOST_STDLIB_API int32_t boost_net_ipv4_is_loopback(uint32_t ip_be);
BOOST_STDLIB_API int32_t boost_net_ipv4_in_cidr(const char* ip, const char* cidr);
BOOST_STDLIB_API int32_t boost_net_is_valid_port(int32_t port);
BOOST_STDLIB_API int32_t boost_net_is_valid_hostname(const char* host);
BOOST_STDLIB_API size_t boost_url_get_scheme(const char* url, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_url_get_host(const char* url, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_url_get_port(const char* url);
BOOST_STDLIB_API size_t boost_url_get_path(const char* url, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_url_get_query(const char* url, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_url_get_fragment(const char* url, char* out_buf, size_t out_cap);
BOOST_STDLIB_API size_t boost_url_query_get_param(const char* query, const char* key, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_url_query_has_param(const char* query, const char* key);
BOOST_STDLIB_API int32_t boost_url_query_param_count(const char* query);
BOOST_STDLIB_API size_t boost_url_join_path(const char* base_url, const char* rel_path, char* out_buf, size_t out_cap);
BOOST_STDLIB_API int32_t boost_url_is_http_or_https(const char* url);
BOOST_STDLIB_API size_t boost_net_mime_from_ext(const char* ext, char* out_buf, size_t out_cap);
BOOST_STDLIB_API const char* boost_net_http_status_reason(int32_t status_code);
BOOST_STDLIB_API int32_t boost_net_http_status_is_success(int32_t status_code);
BOOST_STDLIB_API int32_t boost_net_http_status_is_redirect(int32_t status_code);
BOOST_STDLIB_API int32_t boost_net_http_status_is_error(int32_t status_code);

/* ============================================================================
 * KATEGORİ 11: İSTATİSTİK VE SIRALAMA (std_stats) — 30 FONKSİYON
 * ============================================================================
 * Neden doğrudan ham dizi (const double* / int64_t*) istatistikleri: Koleksiyon
 * tutamacı oluşturma maliyeti olmadan büyük veri serilerinde hızlı analiz ve
 * yerinde sıralama (in-place sort) sağlamak için.
 */
BOOST_STDLIB_API double boost_stats_sum(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_mean(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_geometric_mean(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_harmonic_mean(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_min(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_max(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_range(const double* data, size_t n);
BOOST_STDLIB_API int64_t boost_stats_argmin(const double* data, size_t n);
BOOST_STDLIB_API int64_t boost_stats_argmax(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_variance_pop(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_variance_sample(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_stddev_pop(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_stddev_sample(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_median(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_percentile(const double* data, size_t n, double p_0_100);
BOOST_STDLIB_API double boost_stats_iqr(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_mad(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_skewness(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_kurtosis(const double* data, size_t n);
BOOST_STDLIB_API double boost_stats_covariance(const double* x, const double* y, size_t n);
BOOST_STDLIB_API double boost_stats_pearson_r(const double* x, const double* y, size_t n);
BOOST_STDLIB_API int32_t boost_stats_linear_regression(const double* x, const double* y, size_t n, double* out_slope, double* out_intercept);
BOOST_STDLIB_API double boost_stats_zscore(double value, double mean, double stddev);
BOOST_STDLIB_API void boost_sort_f64_asc(double* data, size_t n);
BOOST_STDLIB_API void boost_sort_f64_desc(double* data, size_t n);
BOOST_STDLIB_API void boost_sort_i64_asc(int64_t* data, size_t n);
BOOST_STDLIB_API void boost_sort_i64_desc(int64_t* data, size_t n);
BOOST_STDLIB_API int32_t boost_sort_is_sorted_f64(const double* data, size_t n);
BOOST_STDLIB_API int64_t boost_search_binary_f64(const double* sorted_data, size_t n, double target);
BOOST_STDLIB_API size_t boost_sort_unique_i64(int64_t* sorted_data, size_t n);

BOOST_EXTERN_C_END

/* ============================================================================
 * C++20 DOĞAL .bst SARICILARI (INLINE WRAPPERS)
 * ============================================================================
 * Neden ayrı #ifdef __cplusplus bloğu: C11 çeviri birimlerini bozmadan, .bst
 * transpile edilen C++20 kaynak dosyalarının kısa, okunaklı Türkçe/İngilizce
 * fonksiyon adlarını sıfır ek yükle (inline) doğrudan çağırabilmesi için.
 * Kural: Başlık dosyasında 'using namespace std;' KESİNLİKLE kullanılmaz.
 */
#ifdef __cplusplus
#include <string>

namespace boost_std {

/* --- Girdi (Mouse / Klavye / Pano) --- */
inline void input_poll() noexcept { boost_input_poll(); }
inline int32_t mouse_x() noexcept { return boost_mouse_x(); }
inline int32_t mouse_y() noexcept { return boost_mouse_y(); }
inline int32_t mouse_dx() noexcept { return boost_mouse_dx(); }
inline int32_t mouse_dy() noexcept { return boost_mouse_dy(); }
inline bool mouse_down(int32_t button) noexcept { return boost_mouse_down(button) != 0; }
inline bool mouse_left() noexcept { return boost_mouse_left_down() != 0; }
inline bool mouse_right() noexcept { return boost_mouse_right_down() != 0; }
inline bool key_down(int32_t vk) noexcept { return boost_key_down(vk) != 0; }
inline bool key_pressed(int32_t vk) noexcept { return boost_key_pressed(vk) != 0; }
inline bool key_released(int32_t vk) noexcept { return boost_key_released(vk) != 0; }
inline bool key_shift() noexcept { return boost_key_shift() != 0; }
inline bool key_ctrl() noexcept { return boost_key_ctrl() != 0; }
inline bool key_alt() noexcept { return boost_key_alt() != 0; }

inline std::string clipboard_get() {
  char buf[4096];
  const size_t n = boost_clipboard_get(buf, sizeof(buf));
  return std::string(buf, n);
}
inline bool clipboard_set(const std::string& text) noexcept {
  return boost_clipboard_set(text.c_str()) != 0;
}

/* --- Matematik, Easing, PRNG ve Çarpışma --- */
inline double lerp(double a, double b, double t) noexcept { return bc_lerp(a, b, t); }
inline double clamp(double x, double lo, double hi) noexcept { return bc_clamp_f64(x, lo, hi); }
inline double remap(double v, double a0, double a1, double b0, double b1) noexcept {
  return bc_remap(v, a0, a1, b0, b1);
}
inline double smoothstep(double e0, double e1, double x) noexcept { return bc_smoothstep(e0, e1, x); }
inline double ease_out_cubic(double t) noexcept { return bc_ease_out_cubic(t); }
inline int64_t rand_range(int64_t lo, int64_t hi) noexcept { return bc_rng_range_i64(lo, hi); }
inline double rand_range_f64(double lo, double hi) noexcept { return bc_rng_range_f64(lo, hi); }
inline bool aabb_overlap(double min_ax, double min_ay, double max_ax, double max_ay,
                         double min_bx, double min_by, double max_bx, double max_by) noexcept {
  return bc_aabb2d_overlap(min_ax, min_ay, max_ax, max_ay, min_bx, min_by, max_bx, max_by) != 0;
}

/* --- Metin Yardımcıları --- */
inline std::string str_upper(const std::string& s) {
  std::string out(s.size() + 1, '\0');
  const size_t n = bc_str_to_upper(s.c_str(), out.data(), out.size());
  out.resize(n);
  return out;
}
inline std::string str_lower(const std::string& s) {
  std::string out(s.size() + 1, '\0');
  const size_t n = bc_str_to_lower(s.c_str(), out.data(), out.size());
  out.resize(n);
  return out;
}
inline std::string str_trim(const std::string& s) {
  std::string out(s.size() + 1, '\0');
  const size_t n = bc_str_trim(s.c_str(), out.data(), out.size());
  out.resize(n);
  return out;
}

/* --- Dosya Sistemi, İzinler ve Diyaloglar --- */
inline bool fs_exists(const std::string& path) noexcept { return boost_fs_exists(path.c_str()) != 0; }
inline bool fs_is_file(const std::string& path) noexcept { return boost_fs_is_file(path.c_str()) != 0; }
inline bool fs_is_dir(const std::string& path) noexcept { return boost_fs_is_dir(path.c_str()) != 0; }
inline bool fs_write_text(const std::string& path, const std::string& text) noexcept {
  return boost_fs_write_text(path.c_str(), text.c_str()) != 0;
}
inline std::string fs_read_text(const std::string& path) {
  const int64_t sz = boost_fs_file_size(path.c_str());
  const size_t cap = (sz > 0) ? (static_cast<size_t>(sz) + 1) : 4096U;
  std::string out(cap, '\0');
  const size_t n = boost_fs_read_text(path.c_str(), out.data(), out.size());
  out.resize(n);
  return out;
}

inline bool perm_check_fs() noexcept { return boost_perm_check_fs() != 0; }
inline bool perm_check_net() noexcept { return boost_perm_check_net() != 0; }
inline bool perm_check_clipboard() noexcept { return boost_perm_check_clipboard() != 0; }
inline int32_t dialog_alert(const std::string& title, const std::string& message) noexcept {
  return boost_dialog_alert(title.c_str(), message.c_str());
}
inline bool dialog_confirm(const std::string& title, const std::string& message) noexcept {
  return boost_dialog_confirm(title.c_str(), message.c_str()) != 0;
}
inline int32_t audio_beep(uint32_t freq_hz, uint32_t duration_ms) noexcept {
  return boost_audio_beep(freq_hz, duration_ms);
}

/* --- Türkçe Doğal Takma Adlar (.bst kodları için) --- */
inline int32_t fare_x() noexcept { return mouse_x(); }
inline int32_t fare_y() noexcept { return mouse_y(); }
inline bool tus_basili(int32_t vk) noexcept { return key_down(vk); }
inline bool dosya_var(const std::string& yol) noexcept { return fs_exists(yol); }
inline int32_t uyari_goster(const std::string& baslik, const std::string& mesaj) noexcept {
  return dialog_alert(baslik, mesaj);
}

} /* namespace boost_std */

/* .bst transpile çıktısının ön-ek olmadan doğrudan erişebilmesi için global inline köprüler */
inline int32_t mouse_x() noexcept { return boost_std::mouse_x(); }
inline int32_t mouse_y() noexcept { return boost_std::mouse_y(); }
inline bool key_down(int32_t vk) noexcept { return boost_std::key_down(vk); }
inline double lerp(double a, double b, double t) noexcept { return boost_std::lerp(a, b, t); }
inline double clamp(double x, double lo, double hi) noexcept { return boost_std::clamp(x, lo, hi); }
inline bool fs_exists(const std::string& path) noexcept { return boost_std::fs_exists(path); }
inline std::string str_upper(const std::string& s) { return boost_std::str_upper(s); }
inline int64_t rand_range(int64_t lo, int64_t hi) noexcept { return boost_std::rand_range(lo, hi); }
inline bool aabb_overlap(double min_ax, double min_ay, double max_ax, double max_ay,
                         double min_bx, double min_by, double max_bx, double max_by) noexcept {
  return boost_std::aabb_overlap(min_ax, min_ay, max_ax, max_ay, min_bx, min_by, max_bx, max_by);
}
inline bool perm_check_fs() noexcept { return boost_std::perm_check_fs(); }
inline int32_t dialog_alert(const std::string& title, const std::string& message) noexcept {
  return boost_std::dialog_alert(title, message);
}

#endif /* __cplusplus */
