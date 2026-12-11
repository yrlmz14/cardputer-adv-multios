#ifndef WIN32_RUNTIME_H
#define WIN32_RUNTIME_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Run a lightweight 32-bit Win32 PE32 binary using the shared 160 KB static SRAM arena.
 * If `exe_path` is NULL, runs embedded `test_apiset.exe` (mode 0) or `test_win7.exe` (mode 1).
 * Returns the guest process exit code (or negative on load error).
 */
int rt_win32_run(const char *exe_path, int embedded_id);

#ifdef __cplusplus
}
#endif

#endif /* WIN32_RUNTIME_H */
