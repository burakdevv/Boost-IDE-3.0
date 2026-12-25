/**
 * @file    compiler_cmd_runner_dll.cpp
 * @module  Compiler.CmdRunner
 * @purpose CreateProcessW ile guvenli CMD ve Bash alt surec calistiricisi; stdout/stderr
 *          akislarini deadlock olmadan okur ve zaman asimi (timeout) uygular.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

namespace {

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

void read_pipe_all(HANDLE pipe_read, std::string& out_buf) {
  char chunk[4096];
  DWORD bytes = 0;
  while (ReadFile(pipe_read, chunk, sizeof(chunk), &bytes, nullptr) && bytes > 0) {
    if (out_buf.size() < 2u * 1024u * 1024u) {
      out_buf.append(chunk, bytes);
    }
  }
}

int32_t run_process_impl(const std::wstring& cmd_line,
                         const char* cwd_utf8,
                         uint32_t timeout_ms,
                         char* out_stdout, size_t stdout_cap,
                         char* out_stderr, size_t stderr_cap,
                         B5CmdResult* out_result) {
  if (!out_result) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_result, 0, sizeof(*out_result));
  if (out_stdout && stdout_cap > 0) { out_stdout[0] = '\0'; }
  if (out_stderr && stderr_cap > 0) { out_stderr[0] = '\0'; }

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE out_r = nullptr, out_w = nullptr;
  HANDLE err_r = nullptr, err_w = nullptr;
  if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0)) {
    if (out_r) CloseHandle(out_r);
    if (out_w) CloseHandle(out_w);
    if (err_r) CloseHandle(err_r);
    if (err_w) CloseHandle(err_w);
    return B5_ERR_PROCESS;
  }
  SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = out_w;
  si.hStdError  = err_w;
  si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION pi{};
  std::wstring mutable_cmd = cmd_line;
  const std::wstring wcwd = (cwd_utf8 && *cwd_utf8) ? utf8_to_wide(cwd_utf8) : L"";

  const auto t0 = std::chrono::steady_clock::now();
  const BOOL created = CreateProcessW(
      nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr,
      wcwd.empty() ? nullptr : wcwd.c_str(),
      &si, &pi);

  // Alt surece gecen yazma uclari ebeveyn tarafta hemen kapatilmali ki EOF alinsin.
  CloseHandle(out_w);
  CloseHandle(err_w);

  if (!created) {
    CloseHandle(out_r);
    CloseHandle(err_r);
    return B5_ERR_PROCESS;
  }

  std::string captured_out;
  std::string captured_err;
  // Deadlock-i onlemek icin stdout ve stderr ayri is parcaciklarinda paralel okunur.
  std::thread t_out(read_pipe_all, out_r, std::ref(captured_out));
  std::thread t_err(read_pipe_all, err_r, std::ref(captured_err));

  const DWORD wait_ms = (timeout_ms == 0) ? 30000u : timeout_ms;
  const DWORD wr = WaitForSingleObject(pi.hProcess, wait_ms);
  if (wr == WAIT_TIMEOUT) {
    out_result->timed_out = 1u;
    TerminateProcess(pi.hProcess, 124);
    WaitForSingleObject(pi.hProcess, 2000);
  }

  DWORD exit_code = 1;
  GetExitCodeProcess(pi.hProcess, &exit_code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);

  t_out.join();
  t_err.join();
  CloseHandle(out_r);
  CloseHandle(err_r);

  const auto t1 = std::chrono::steady_clock::now();
  out_result->elapsed_ms = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
  out_result->exit_code  = static_cast<int32_t>(exit_code);
  out_result->stdout_len = static_cast<uint32_t>(captured_out.size());
  out_result->stderr_len = static_cast<uint32_t>(captured_err.size());

  if (out_stdout && stdout_cap > 0) {
    const size_t n = captured_out.size() < stdout_cap - 1 ? captured_out.size() : stdout_cap - 1;
    std::memcpy(out_stdout, captured_out.data(), n);
    out_stdout[n] = '\0';
  }
  if (out_stderr && stderr_cap > 0) {
    const size_t n = captured_err.size() < stderr_cap - 1 ? captured_err.size() : stderr_cap - 1;
    std::memcpy(out_stderr, captured_err.data(), n);
    out_stderr[n] = '\0';
  }
  return out_result->timed_out ? B5_ERR_PROCESS : B5_OK;
}

} // namespace

extern "C" {

B5_CMDRUN_API int32_t b5_cmd_run_shell(const char* command_utf8,
                                       const char* cwd_utf8,
                                       uint32_t timeout_ms,
                                       char* out_stdout, size_t stdout_cap,
                                       char* out_stderr, size_t stderr_cap,
                                       B5CmdResult* out_result) {
  if (!command_utf8 || !*command_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  const std::wstring cmd = L"cmd.exe /d /s /c \"" + utf8_to_wide(command_utf8) + L"\"";
  return run_process_impl(cmd, cwd_utf8, timeout_ms, out_stdout, stdout_cap, out_stderr, stderr_cap, out_result);
}

B5_CMDRUN_API int32_t b5_cmd_run_bash(const char* command_utf8,
                                      const char* cwd_utf8,
                                      uint32_t timeout_ms,
                                      char* out_stdout, size_t stdout_cap,
                                      char* out_stderr, size_t stderr_cap,
                                      B5CmdResult* out_result) {
  if (!command_utf8 || !*command_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  const std::wstring cmd = L"bash.exe -lc \"" + utf8_to_wide(command_utf8) + L"\"";
  return run_process_impl(cmd, cwd_utf8, timeout_ms, out_stdout, stdout_cap, out_stderr, stderr_cap, out_result);
}

} // extern "C"
