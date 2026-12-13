// KuroCat `.kuroplugin` v1 persistent plugin library (shared by Windows, Linux & C++ tests).
// Stores imported `.kuroplugin` files in <appDataDir>/plugins/<id>.kuroplugin and per-plugin
// enabled/config state in <appDataDir>/plugins/plugins-state.json.
// Zero external dependencies and avoids <filesystem> so Debian 10 GCC 8 / MinGW / MSVC all build cleanly.
#pragma once
#include "PluginSpec.hpp"
#include <cstdlib>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <cerrno>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace kuro_plugin {

struct PluginPersistedState {
    bool enabled = false;
    ConfigMap config;
};

struct InstalledPlugin {
    PluginSpec spec;
    bool enabled = false;
    ConfigMap config; // normalized: defaults merged with persisted overrides
    std::string sourceFileName; // actual filename on disk inside plugins dir
};

class PluginLibrary {
public:
    std::vector<InstalledPlugin> plugins;

    void setDirectoryOverride(const std::string& dirUtf8) {
        dirOverride_ = trimTrailingSlashes(dirUtf8);
    }

    std::string directory() const {
        if (!dirOverride_.empty()) return dirOverride_;
        return defaultDirectory();
    }

    static std::string defaultDirectory() {
#ifdef _WIN32
        wchar_t path[MAX_PATH] = {0};
        std::wstring base;
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path)) && path[0]) {
            base = std::wstring(path) + L"\\KuroCat\\plugins";
        } else {
            wchar_t env[MAX_PATH] = {0};
            DWORD n = GetEnvironmentVariableW(L"APPDATA", env, MAX_PATH);
            base = (n > 0 && n < MAX_PATH ? std::wstring(env) : std::wstring(L".")) + L"\\KuroCat\\plugins";
        }
        return toUtf8(base);
#else
        const char* xdg = std::getenv("XDG_DATA_HOME");
        std::string base;
        if (xdg && xdg[0] == '/') {
            base = xdg;
        } else {
            const char* home = std::getenv("HOME");
            base = std::string(home && home[0] ? home : "/tmp") + "/.local/share";
        }
        return base + "/kurocat/plugins";
#endif
    }

#ifdef _WIN32
    std::wstring directoryWide() const {
        return toWide(directory());
    }
#endif

    bool ensureDirectory() const {
        std::string d = directory();
        if (d.empty()) return false;
#ifdef _WIN32
        std::wstring wd = toWide(d);
        int rc = SHCreateDirectoryExW(nullptr, wd.c_str(), nullptr);
        if (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS) return true;
        DWORD attrs = GetFileAttributesW(wd.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
        for (size_t i = 1; i <= d.size(); ++i) {
            if (i == d.size() || d[i] == '/') {
                std::string part = d.substr(0, i);
                if (mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) return false;
            }
        }
        return true;
#endif
    }

    void reload() {
        loadState();
        plugins.clear();
        std::string d = directory();
#ifdef _WIN32
        std::wstring wd = toWide(d);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((wd + L"\\*.kuroplugin").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string bytes, err;
                PluginSpec spec;
                if (readFileWide(wd + L"\\" + fd.cFileName, bytes, err) && PluginSpec::parse(bytes, spec, err)) {
                    pushInstalled(std::move(spec), toUtf8(fd.cFileName));
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
#else
        DIR* dir = opendir(d.c_str());
        if (dir) {
            while (dirent* e = readdir(dir)) {
                std::string n = e->d_name;
                if (n.size() < 12 || n.compare(n.size() - 11, 11, ".kuroplugin") != 0) continue;
                PluginSpec spec;
                std::string err;
                if (PluginSpec::loadFile(d + "/" + n, spec, err)) {
                    pushInstalled(std::move(spec), n);
                }
            }
            closedir(dir);
        }
#endif
        std::sort(plugins.begin(), plugins.end(), [](const InstalledPlugin& a, const InstalledPlugin& b) {
            return a.spec.manifest.id < b.spec.manifest.id;
        });
    }

    const InstalledPlugin* find(const std::string& id) const {
        for (const auto& p : plugins) if (p.spec.manifest.id == id) return &p;
        return nullptr;
    }

    InstalledPlugin* findMutable(const std::string& id) {
        for (auto& p : plugins) if (p.spec.manifest.id == id) return &p;
        return nullptr;
    }

    bool hasEnabledPlugins() const {
        for (const auto& p : plugins) if (p.enabled) return true;
        return false;
    }

    bool isEnabled(const std::string& id) const {
        if (const auto* p = find(id)) return p->enabled;
        return false;
    }

    bool setEnabled(const std::string& id, bool enabled) {
        InstalledPlugin* p = findMutable(id);
        if (!p) return false;
        p->enabled = enabled;
        stateById_[id].enabled = enabled;
        stateById_[id].config = p->config;
        return saveState();
    }

    ConfigMap configFor(const std::string& id) const {
        if (const auto* p = find(id)) return p->config;
        return {};
    }

    bool patchConfig(const std::string& id, const ConfigMap& patch) {
        InstalledPlugin* p = findMutable(id);
        if (!p) return false;
        ConfigMap merged = p->config;
        for (const auto& kv : patch) merged[kv.first] = kv.second;
        p->config = PluginSpec::normalizeConfig(p->spec.manifest.settingsSchema, p->spec.manifest.defaultConfig, merged);
        stateById_[id].enabled = p->enabled;
        stateById_[id].config = p->config;
        return saveState();
    }

    bool importBytes(const std::string& bytes, std::string& idOut, std::string& error, bool autoEnable = true) {
        PluginSpec spec;
        if (!PluginSpec::parse(bytes, spec, error)) return false;
        if (!ensureDirectory()) {
            error = kuro_i18n::tr("无法创建插件文件夹", "Couldn't create the plugins folder", "Не удалось создать папку плагинов");
            return false;
        }
        std::string target = joinPath(directory(), spec.manifest.id + ".kuroplugin");
        if (!writeFileAtomic(target, bytes)) {
            error = kuro_i18n::tr("保存插件失败（磁盘已满或没有权限？）", "Couldn't save the plugin (disk full or no permission?)", "Не удалось сохранить плагин (диск заполнен или нет прав?)");
            return false;
        }
        idOut = spec.manifest.id;
        auto& st = stateById_[idOut];
        if (autoEnable) st.enabled = true;
        st.config = PluginSpec::normalizeConfig(spec.manifest.settingsSchema, spec.manifest.defaultConfig, st.config);
        saveState();
        reload();
        return true;
    }

    bool importFile(const std::string& pathUtf8, std::string& idOut, std::string& error, bool autoEnable = true) {
        std::string bytes;
#ifdef _WIN32
        if (!readFileWide(toWide(pathUtf8), bytes, error)) return false;
#else
        if (!readFilePosix(pathUtf8, bytes, error)) return false;
#endif
        return importBytes(bytes, idOut, error, autoEnable);
    }

#ifdef _WIN32
    bool importFileWide(const std::wstring& path, std::string& idOut, std::string& error, bool autoEnable = true) {
        std::string bytes;
        if (!readFileWide(path, bytes, error)) return false;
        return importBytes(bytes, idOut, error, autoEnable);
    }
#endif

    bool remove(const std::string& id) {
        if (!PluginSpec::isValidSlug(id)) return false;
        std::string fileName = id + ".kuroplugin";
        if (const auto* inst = find(id); inst && !inst->sourceFileName.empty()
            && inst->sourceFileName.find('/') == std::string::npos
            && inst->sourceFileName.find('\\') == std::string::npos
            && inst->sourceFileName.find("..") == std::string::npos) {
            fileName = inst->sourceFileName;
        }
        std::string target = joinPath(directory(), fileName);
        bool ok = false;
#ifdef _WIN32
        ok = DeleteFileW(toWide(target).c_str()) != FALSE;
        if (fileName != id + ".kuroplugin") {
            ok = (DeleteFileW(toWide(joinPath(directory(), id + ".kuroplugin")).c_str()) != FALSE) || ok;
        }
#else
        ok = (unlink(target.c_str()) == 0);
        if (fileName != id + ".kuroplugin") {
            ok = (unlink(joinPath(directory(), id + ".kuroplugin").c_str()) == 0) || ok;
        }
#endif
        stateById_.erase(id);
        saveState();
        reload();
        return ok;
    }

    bool saveState() const {
        if (!ensureDirectory()) return false;
        std::string json = "{\n  \"formatVersion\": 1,\n  \"plugins\": {";
        bool first = true;
        for (const auto& kv : stateById_) {
            if (!first) json += ",";
            first = false;
            json += "\n    ";
            json += PluginSpec::jsonEscape(kv.first);
            json += ": {\"enabled\": ";
            json += kv.second.enabled ? "true" : "false";
            json += ", \"config\": ";
            json += PluginSpec::serializeConfigJson(kv.second.config);
            json += "}";
        }
        if (!first) json += "\n  ";
        json += "}\n}\n";
        return writeFileAtomic(joinPath(directory(), "plugins-state.json"), json);
    }

    void loadState() {
        stateById_.clear();
        std::string bytes, err;
        std::string statePath = joinPath(directory(), "plugins-state.json");
#ifdef _WIN32
        if (!readFileWide(toWide(statePath), bytes, err)) return;
#else
        if (!readFilePosix(statePath, bytes, err)) return;
#endif
        skinjson::Value root;
        skinjson::Parser parser(bytes);
        if (!parser.parseDocument(root, err) || root.type != skinjson::Value::JObject) return;
        const auto* pluginsV = root.get("plugins");
        if (!pluginsV || pluginsV->type != skinjson::Value::JObject) return;
        for (size_t i = 0; i < pluginsV->keys.size(); ++i) {
            const std::string& id = pluginsV->keys[i];
            const auto& entry = pluginsV->items[i];
            if (!PluginSpec::isValidSlug(id) || entry.type != skinjson::Value::JObject) continue;
            PluginPersistedState st;
            if (const auto* enV = entry.get("enabled")) {
                if (enV->type == skinjson::Value::JBool) st.enabled = enV->b;
            }
            if (const auto* cfgV = entry.get("config")) {
                if (cfgV->type == skinjson::Value::JObject) {
                    for (size_t j = 0; j < cfgV->keys.size(); ++j) {
                        ConfigValue cv;
                        if (PluginSpec::jsonToConfigValue(cfgV->items[j], cv)) {
                            st.config[cfgV->keys[j]] = std::move(cv);
                        }
                    }
                }
            }
            stateById_[id] = std::move(st);
        }
    }

private:
    std::string dirOverride_;
    std::map<std::string, PluginPersistedState> stateById_;

    void pushInstalled(PluginSpec&& spec, const std::string& fileName) {
        // Deduplicate by manifest.id (prefer last/canonical file)
        for (auto& existing : plugins) {
            if (existing.spec.manifest.id == spec.manifest.id) {
                existing.spec = std::move(spec);
                existing.sourceFileName = fileName;
                auto it = stateById_.find(existing.spec.manifest.id);
                existing.enabled = (it != stateById_.end()) ? it->second.enabled : false;
                existing.config = PluginSpec::normalizeConfig(
                    existing.spec.manifest.settingsSchema,
                    existing.spec.manifest.defaultConfig,
                    it != stateById_.end() ? it->second.config : ConfigMap{});
                return;
            }
        }
        InstalledPlugin item;
        auto it = stateById_.find(spec.manifest.id);
        item.enabled = (it != stateById_.end()) ? it->second.enabled : false;
        item.config = PluginSpec::normalizeConfig(
            spec.manifest.settingsSchema,
            spec.manifest.defaultConfig,
            it != stateById_.end() ? it->second.config : ConfigMap{});
        item.spec = std::move(spec);
        item.sourceFileName = fileName;
        plugins.push_back(std::move(item));
    }

    static std::string trimTrailingSlashes(std::string s) {
        while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) {
#ifdef _WIN32
            if (s.size() <= 3 && s[1] == ':') break;
#endif
            s.pop_back();
        }
        return s;
    }

    static std::string joinPath(const std::string& dir, const std::string& name) {
#ifdef _WIN32
        return dir + "\\" + name;
#else
        return dir + "/" + name;
#endif
    }

#ifdef _WIN32
    static std::wstring toWide(const std::string& s) {
        if (s.empty()) return {};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
        std::wstring w((size_t)std::max(0, n), L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
        return w;
    }

    static std::string toUtf8(const std::wstring& w) {
        if (w.empty()) return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s((size_t)std::max(0, n), '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
        return s;
    }

    static bool readFileWide(const std::wstring& path, std::string& bytes, std::string& error) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            error = kuro_i18n::tr("无法打开这个插件文件", "Couldn't open this plugin file", "Не удалось открыть файл плагина");
            return false;
        }
        LARGE_INTEGER size = {};
        if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > (LONGLONG)PluginSpec::MaxBundleBytes) {
            CloseHandle(h);
            error = size.QuadPart > (LONGLONG)PluginSpec::MaxBundleBytes
                ? kuro_i18n::tr("插件文件超过 512 KB 上限", "The plugin file exceeds the 512 KB limit", "Файл плагина превышает лимит 512 КБ")
                : kuro_i18n::tr("无法读取这个插件文件", "Couldn't read this plugin file", "Не удалось прочитать файл плагина");
            return false;
        }
        bytes.assign((size_t)size.QuadPart, '\0');
        DWORD read = 0;
        BOOL ok = bytes.empty() || ReadFile(h, &bytes[0], (DWORD)bytes.size(), &read, nullptr);
        CloseHandle(h);
        if (!ok || read != bytes.size()) {
            error = kuro_i18n::tr("无法读取这个插件文件", "Couldn't read this plugin file", "Не удалось прочитать файл плагина");
            return false;
        }
        return true;
    }
#else
    static bool readFilePosix(const std::string& path, std::string& bytes, std::string& error) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) {
            error = kuro_i18n::tr("无法打开这个插件文件", "Couldn't open this plugin file", "Не удалось открыть файл плагина");
            return false;
        }
        bytes.clear();
        char buf[32768];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
            bytes.append(buf, n);
            if (bytes.size() > PluginSpec::MaxBundleBytes) {
                std::fclose(f);
                error = kuro_i18n::tr("插件文件超过 512 KB 上限", "The plugin file exceeds the 512 KB limit", "Файл плагина превышает лимит 512 КБ");
                return false;
            }
        }
        std::fclose(f);
        return true;
    }
#endif

    static bool writeFileAtomic(const std::string& path, const std::string& bytes) {
#ifdef _WIN32
        std::wstring wt = toWide(path);
        std::wstring wtmp = wt + L".tmp";
        HANDLE h = CreateFileW(wtmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = (bytes.empty() || WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr)) && written == bytes.size();
        ok = CloseHandle(h) && ok;
        if (!ok || !MoveFileExW(wtmp.c_str(), wt.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(wtmp.c_str());
            return false;
        }
        return true;
#else
        std::string tmp = path + ".tmp";
        FILE* f = std::fopen(tmp.c_str(), "wb");
        if (!f) return false;
        bool ok = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
        ok = (std::fclose(f) == 0) && ok;
        if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
            unlink(tmp.c_str());
            return false;
        }
        return true;
#endif
    }
};

} // namespace kuro_plugin
