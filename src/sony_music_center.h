#pragma once

#include <windows.h>
#include <filesystem>
#include <string>

#pragma comment(lib, "advapi32.lib")

inline constexpr wchar_t music_center_settings[] = L"Software\\DSEE Capture";
inline constexpr wchar_t music_center_setting[] = L"MusicCenterDirectory";

inline std::wstring music_center_registry_string(HKEY key, const wchar_t* subkey, const wchar_t* name) {
  constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
  DWORD bytes = 0;
  if (RegGetValueW(key, subkey, name, flags, nullptr, nullptr, &bytes) != ERROR_SUCCESS || !bytes) return {};
  std::wstring result(bytes / sizeof(wchar_t), L'\0');
  if (RegGetValueW(key, subkey, name, flags, nullptr, result.data(), &bytes) != ERROR_SUCCESS) return {};
  result.resize(result.find(L'\0'));
  return result;
}

inline std::filesystem::path music_center_manifest_at(const std::filesystem::path& directory) {
  if (!directory.is_absolute()) return {};
  const auto earth = directory / L"Sony.Earth";
  const auto manifest = earth / L"Sony.Earth.manifest";
  std::error_code error;
  if (std::filesystem::is_regular_file(manifest, error) &&
      std::filesystem::is_regular_file(earth / L"OmgDseeHxFilter.ax", error)) return manifest;
  return {};
}

inline std::filesystem::path registered_music_center(HKEY hive) {
  HKEY uninstall{};
  if (RegOpenKeyExW(hive, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0,
                    KEY_READ | KEY_WOW64_32KEY, &uninstall) != ERROR_SUCCESS) return {};
  std::filesystem::path manifest;
  for (DWORD index = 0; ; ++index) {
    wchar_t item[256];
    DWORD length = ARRAYSIZE(item);
    if (RegEnumKeyExW(uninstall, index, item, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
    const auto name = music_center_registry_string(uninstall, item, L"DisplayName");
    if (name != L"Music Center for PC" && name != L"Sony Music Center for PC") continue;
    manifest = music_center_manifest_at(music_center_registry_string(uninstall, item, L"InstallLocation"));
    if (!manifest.empty()) break;
  }
  RegCloseKey(uninstall);
  return manifest;
}

inline std::filesystem::path music_center_manifest() {
  const auto configured = music_center_registry_string(HKEY_CURRENT_USER, music_center_settings, music_center_setting);
  if (!configured.empty()) return music_center_manifest_at(configured);

  wchar_t program_files[32768];
  const DWORD length = GetEnvironmentVariableW(L"ProgramFiles(x86)", program_files, ARRAYSIZE(program_files));
  if (length && length < ARRAYSIZE(program_files)) {
    const auto manifest = music_center_manifest_at(std::filesystem::path(program_files) / L"Sony" / L"Music Center");
    if (!manifest.empty()) return manifest;
  }
  const auto per_user = registered_music_center(HKEY_CURRENT_USER);
  return per_user.empty() ? registered_music_center(HKEY_LOCAL_MACHINE) : per_user;
}
