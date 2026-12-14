// KuroCat `.kuroplugin` v1 parser, schema validator, permission whitelist, and config normalizer for macOS.
// Mirrors shared/PluginSpec.hpp and KuroCat-Workshop/plugin-schema.js (v1).
import Foundation

struct PluginError: Error {
    let message: String
}

enum PluginSettingType: String {
    case boolean
    case number
    case select
    case color
}

enum PluginConfigValue: Equatable {
    case bool(Bool)
    case number(Double)
    case string(String)

    var boolValue: Bool? {
        if case .bool(let v) = self { return v }
        return nil
    }
    var numberValue: Double? {
        if case .number(let v) = self { return v }
        return nil
    }
    var stringValue: String? {
        if case .string(let v) = self { return v }
        return nil
    }
    var jsonObject: Any {
        switch self {
        case .bool(let v): return v
        case .number(let v): return v
        case .string(let v): return v
        }
    }

    static func fromJSON(_ raw: Any) -> PluginConfigValue? {
        if let num = raw as? NSNumber {
            if CFGetTypeID(num) == CFBooleanGetTypeID() {
                return .bool(num.boolValue)
            }
            let d = num.doubleValue
            return d.isFinite ? .number(d) : nil
        }
        if let s = raw as? String {
            return .string(s)
        }
        return nil
    }
}

struct PluginSettingOption {
    let value: String
    let label: String
    let labelEn: String
}

struct PluginSettingItem {
    let key: String
    let type: PluginSettingType
    let label: String
    let labelEn: String
    let group: String
    let unit: String
    let widget: String
    let minVal: Double
    let maxVal: Double
    let stepVal: Double?
    let presets: [Double]
    let options: [PluginSettingOption]
}

struct PluginWebPreviewInfo {
    let supported: Bool
    let reason: String
    let reasonEn: String
    let requiredNativeCapabilities: [String]
}

struct PluginManifest {
    let formatVersion: Int
    let id: String
    let name: String
    let nameEn: String
    let version: String
    let author: String
    let authorUrl: String
    let category: String
    let description: String
    let descriptionEn: String
    let tags: [String]
    let tagsEn: [String]
    let permissions: [String]
    let interactiveOverlay: Bool
    let webPreview: PluginWebPreviewInfo
    let defaultConfig: [String: PluginConfigValue]
    let settingsSchema: [PluginSettingItem]
    let entry: String
    let createdAt: String
    let rawJSON: [String: Any]

    func hasPermission(_ perm: String) -> Bool {
        permissions.contains(perm)
    }

    func hasNativeCapability(_ cap: String) -> Bool {
        webPreview.requiredNativeCapabilities.contains(cap)
    }

    /// True when `s` carries CJK text (the UTF-8 lead bytes of U+3000–U+9FFF scripts and fullwidth forms).
    static func hasCjkText(_ s: String) -> Bool {
        s.utf8.contains { $0 == 0xE3 || ($0 >= 0xE4 && $0 <= 0xE9) || $0 == 0xEF }
    }

    // The interface is always Russian, so only the English variant of a manifest is ever shown;
    // a manifest that carries just a Chinese name falls back to the plugin id instead of CJK text.
    var localizedName: String {
        switch CatSettings.shared.appLanguage {
        case .zh: return name.isEmpty ? nameEn : name
        case .en, .ru:
            if !nameEn.isEmpty { return nameEn }
            if !Self.hasCjkText(name) { return name }
            return id.isEmpty ? "Без названия" : id
        }
    }

    var localizedDescription: String {
        switch CatSettings.shared.appLanguage {
        case .zh: return description.isEmpty ? descriptionEn : description
        case .en, .ru:
            if !descriptionEn.isEmpty { return descriptionEn }
            return Self.hasCjkText(description) ? "" : description
        }
    }
}

struct PluginSpec {
    static let formatVersion = 1
    static let maxEntryBytes = 256 * 1024
    static let maxBundleBytes = 512 * 1024

    static let allowedCategories: Set<String> = [
        "productivity", "fx", "visual", "privacy", "stream"
    ]

    static let allowedPermissions: Set<String> = [
        "events:typing-rhythm",
        "events:hover",
        "events:password-state",
        "events:capslock",
        "events:skin-swap",
        "overlay:render",
        "cat:visual-state"
    ]

    static let knownNativeCapabilities: Set<String> = [
        "os:active-window-process",
        "os:frontmost-app-bundle-id",
        "desktop:auto-skin-switcher",
        "desktop:always-on-top",
        "desktop:global-shortcut",
        "desktop:system-tray",
        "os:media-session"
    ]

    let format: String
    let formatVersion: Int
    let packageType: String
    let manifest: PluginManifest
    let pluginHtml: String
    let exportedAt: String

    static func isValidSlug(_ s: String) -> Bool {
        guard s.count >= 2 && s.count <= 49 else { return false }
        let scalars = Array(s.unicodeScalars)
        guard let first = scalars.first else { return false }
        let isAlnumLower: (UnicodeScalar) -> Bool = {
            ($0.value >= 97 && $0.value <= 122) || ($0.value >= 48 && $0.value <= 57)
        }
        guard isAlnumLower(first) else { return false }
        for sc in scalars.dropFirst() {
            if !isAlnumLower(sc) && sc != "-" { return false }
        }
        return true
    }

    static func isValidSemver(_ v: String) -> Bool {
        let pattern = #"^\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$"#
        return v.range(of: pattern, options: .regularExpression) != nil
    }

    static func isValidCalendarDate(_ s: String) -> Bool {
        let parts = s.split(separator: "-")
        guard parts.count == 3, parts[0].count == 4, parts[1].count == 2, parts[2].count == 2,
              let y = Int(parts[0]), let mo = Int(parts[1]), let d = Int(parts[2]),
              y >= 2020, y <= 2100, mo >= 1, mo <= 12, d >= 1 else { return false }
        let mdays = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
        var maxD = mdays[mo - 1]
        if mo == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) { maxD = 29 }
        return d <= maxD
    }

    static func normalizeHexColor(_ raw: String) -> String? {
        let s = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard s.range(of: #"^#([0-9a-fA-F]{6}|[0-9a-fA-F]{3})$"#, options: .regularExpression) != nil else {
            return nil
        }
        if s.count == 4 {
            let chars = Array(s.uppercased())
            return "#\(chars[1])\(chars[1])\(chars[2])\(chars[2])\(chars[3])\(chars[3])"
        }
        return s.uppercased()
    }

    static func isStepAligned(_ value: Double, min: Double, step: Double?) -> Bool {
        guard let step = step, step.isFinite, step > 0 else { return true }
        let offset = (value - min) / step
        return abs(offset - offset.rounded()) < 1e-6
    }

    static func strictBool(_ raw: Any?) -> Bool? {
        guard let num = raw as? NSNumber, CFGetTypeID(num) == CFBooleanGetTypeID() else { return nil }
        return num.boolValue
    }

    static func strictNumber(_ raw: Any?) -> Double? {
        guard let num = raw as? NSNumber, CFGetTypeID(num) != CFBooleanGetTypeID() else { return nil }
        let d = num.doubleValue
        return d.isFinite ? d : nil
    }

    static func validatePluginHtml(_ html: String, required: Bool) -> String? {
        let byteLen = html.utf8.count
        if byteLen > maxEntryBytes {
            return L("插件入口 HTML 超过 256 KB 上限", "Plugin HTML exceeds the 256 KB limit", "HTML плагина превышает лимит 256 КБ")
        }
        if html.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            return required
                ? L("插件缺少有效的 plugin.html 内容", "Plugin is missing valid plugin.html content", "В плагине отсутствует содержимое plugin.html")
                : nil
        }
        let checks: [(pattern: String, caseInsensitive: Bool, msg: String)] = [
            (#"<script\b[^>]*\bsrc\s*="#, true, L("禁止引用外部脚本 (<script src>)", "External <script src> is not allowed", "Запрещён внешний <script src>")),
            (#"<link\b[^>]*\bhref\s*=\s*["']?\s*(?:https?:)?//"#, true, L("禁止外部远程样式或资源", "Remote stylesheets/resources are not allowed", "Запрещены удалённые стили и ресурсы")),
            (#"@import\s+(?:url\(\s*)?["']?\s*(?:https?:)?//"#, true, L("禁止外部 CSS @import", "Remote CSS @import is not allowed", "Запрещён удалённый CSS @import")),
            (#"\bimport(?:\s*\(\s*|\s+[\s\S]{0,256}?\s+from\s*|\s*)["'`]\s*(?:https?:)?//"#, false, L("禁止远程 ES Module import", "Remote ES module import is not allowed", "Запрещён удалённый ES Module import")),
            (#"\b(?:fetch|XMLHttpRequest|WebSocket|EventSource)\b|navigator\.sendBeacon\b"#, false, L("禁止网络请求 API", "Network request APIs are not allowed", "Запрещены сетевые API")),
            (#"\beval\s*\(|\bnew\s+Function\s*\("#, false, L("禁止动态执行代码 (eval / Function)", "Dynamic code execution is not allowed", "Запрещено динамическое выполнение кода")),
            (#"\b(?:window\.top|top\.document|parent\.document|document\.cookie|document\.domain)\b"#, false, L("禁止访问跨沙箱宿主上下文", "Cross-sandbox host access is not allowed", "Запрещён доступ к контексту хоста")),
            (#"<(?:iframe|object|embed)\b"#, true, L("禁止内嵌子帧或外部对象", "Nested <iframe>/<object>/<embed> is not allowed", "Запрещены <iframe>/<object>/<embed>")),
            (#"<meta\b[^>]*http-equiv\s*=\s*["']?\s*refresh\b|<base\b"#, true, L("禁止文档跳转或 <base>", "Meta refresh or <base> is not allowed", "Запрещены meta refresh и <base>")),
            (#"\b(?:location\.(?:href|assign|replace)|window\.open)\b"#, false, L("禁止脚本导航或弹窗", "Script navigation or window.open is not allowed", "Запрещена навигация скриптом или window.open"))
        ]
        for rule in checks {
            let opts: String.CompareOptions = rule.caseInsensitive ? [.regularExpression, .caseInsensitive] : [.regularExpression]
            if html.range(of: rule.pattern, options: opts) != nil {
                return L("插件安全检查未通过：", "Security check failed: ", "Проверка безопасности не пройдена: ") + rule.msg
            }
        }
        return nil
    }

    static func coerce(_ item: PluginSettingItem, raw: PluginConfigValue?, fallback: PluginConfigValue) -> PluginConfigValue {
        guard let raw = raw else { return fallback }
        switch item.type {
        case .boolean:
            if case .bool = raw { return raw }
            return fallback
        case .number:
            guard case .number(let n) = raw, n.isFinite else { return fallback }
            let clamped = max(item.minVal, min(item.maxVal, n))
            if let step = item.stepVal, step > 0 {
                let steps = ((clamped - item.minVal) / step).rounded()
                let snapped = max(item.minVal, min(item.maxVal, item.minVal + steps * step))
                return .number((snapped * 1_000_000.0).rounded() / 1_000_000.0)
            }
            return .number(clamped)
        case .color:
            if case .string(let s) = raw, let norm = normalizeHexColor(s) {
                return .string(norm)
            }
            if case .string(let fb) = fallback, let norm = normalizeHexColor(fb) {
                return .string(norm)
            }
            return .string("#B45309")
        case .select:
            if case .string(let s) = raw, item.options.contains(where: { $0.value == s }) {
                return raw
            }
            return fallback
        }
    }

    static func normalizeConfig(
        schema: [PluginSettingItem],
        defaults: [String: PluginConfigValue],
        patch: [String: PluginConfigValue]
    ) -> [String: PluginConfigValue] {
        var out: [String: PluginConfigValue] = [:]
        for item in schema {
            let defVal = defaults[item.key] ?? .bool(false)
            let normDef = coerce(item, raw: defVal, fallback: defVal)
            if let incoming = patch[item.key] {
                out[item.key] = coerce(item, raw: incoming, fallback: normDef)
            } else {
                out[item.key] = normDef
            }
        }
        return out
    }

    static func parse(data: Data) -> Result<PluginSpec, PluginError> {
        func fail(_ msg: String) -> Result<PluginSpec, PluginError> { .failure(PluginError(message: msg)) }
        guard !data.isEmpty else {
            return fail(L("插件文件为空", "The plugin file is empty", "Файл плагина пуст"))
        }
        guard data.count <= maxBundleBytes else {
            return fail(L("插件文件超过 512 KB 上限", "The plugin file exceeds the 512 KB limit", "Файл плагина превышает лимит 512 КБ"))
        }
        let obj: Any
        do {
            obj = try JSONSerialization.jsonObject(with: data, options: [])
        } catch {
            return fail(L("不是有效的 JSON 插件文件", "Not a valid JSON plugin file", "Некорректный JSON-файл плагина"))
        }
        guard let root = obj as? [String: Any] else {
            return fail(L("插件包必须是 JSON 对象", "The plugin bundle must be a JSON object", "Пакет плагина должен быть объектом JSON"))
        }
        guard let fmt = root["format"] as? String, fmt == "kuroplugin" else {
            return fail(L("不是有效的 .kuroplugin 文件（format 必须为 \"kuroplugin\"）", "Not a valid .kuroplugin file (format must be \"kuroplugin\")", "Некорректный файл .kuroplugin (format должен быть \"kuroplugin\")"))
        }
        guard let fv = strictNumber(root["formatVersion"]), abs(fv - Double(formatVersion)) < 1e-9 else {
            return fail(L("不支持的 .kuroplugin 格式版本（当前支持 v1）", "Unsupported .kuroplugin formatVersion (v1 is supported)", "Неподдерживаемая версия .kuroplugin (поддерживается v1)"))
        }
        guard let manRaw = root["manifest"] as? [String: Any] else {
            return fail(L("插件包缺少 manifest 字段", "The plugin bundle is missing manifest", "В пакете плагина отсутствует manifest"))
        }

        let manifest: PluginManifest
        switch parseManifest(manRaw) {
        case .success(let m): manifest = m
        case .failure(let err): return .failure(err)
        }

        var html = ""
        if let h = root["pluginHtml"] {
            guard let hs = h as? String else {
                return fail(L("pluginHtml 必须是字符串", "pluginHtml must be a string", "pluginHtml должен быть строкой"))
            }
            html = hs
        } else if let files = root["files"] as? [String: Any], let fh = files["plugin.html"] as? String {
            html = fh
        }

        if let htmlErr = validatePluginHtml(html, required: manifest.webPreview.supported) {
            return fail(htmlErr)
        }

        return .success(PluginSpec(
            format: fmt,
            formatVersion: formatVersion,
            packageType: (root["packageType"] as? String) ?? "",
            manifest: manifest,
            pluginHtml: html,
            exportedAt: (root["exportedAt"] as? String) ?? ""
        ))
    }

    private static func parseManifest(_ raw: [String: Any]) -> Result<PluginManifest, PluginError> {
        func fail(_ msg: String) -> Result<PluginManifest, PluginError> { .failure(PluginError(message: msg)) }
        guard let fv = strictNumber(raw["formatVersion"]), abs(fv - Double(formatVersion)) < 1e-9 else {
            return fail(L("不支持的插件 manifest formatVersion（仅支持 v1）", "Unsupported manifest formatVersion (only v1 is supported)", "Неподдерживаемая версия formatVersion плагина (только v1)"))
        }
        func reqStr(_ key: String, maxLen: Int) -> String? {
            guard let s = (raw[key] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines),
                  !s.isEmpty, s.count <= maxLen else { return nil }
            return s
        }
        guard let id = reqStr("id", maxLen: 49), isValidSlug(id) else {
            return fail(L("插件 id 缺失或格式无效", "Plugin id is missing or invalid", "Отсутствует или некорректен id плагина"))
        }
        guard let name = reqStr("name", maxLen: 40),
              let nameEn = reqStr("nameEn", maxLen: 60),
              let version = reqStr("version", maxLen: 48), isValidSemver(version),
              let author = reqStr("author", maxLen: 40),
              let category = reqStr("category", maxLen: 24), allowedCategories.contains(category),
              let description = reqStr("description", maxLen: 180),
              let descriptionEn = reqStr("descriptionEn", maxLen: 220) else {
            return fail(L("插件 manifest 缺少必填字段或格式无效", "Plugin manifest is missing required fields or has invalid format", "В manifest плагина отсутствуют обязательные поля или неверный формат"))
        }

        var authorUrl = ""
        if let auRaw = raw["authorUrl"] {
            guard let au = auRaw as? String else {
                return fail(L("authorUrl 必须是字符串", "authorUrl must be a string", "authorUrl должен быть строкой"))
            }
            let trimmed = au.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmed.isEmpty {
                let low = trimmed.lowercased()
                guard low.hasPrefix("http://") || low.hasPrefix("https://") else {
                    return fail(L("authorUrl 必须是 http(s):// 链接或空字符串", "authorUrl must be http(s):// URL or empty", "authorUrl должен быть ссылкой http(s):// или пустой строкой"))
                }
            }
            authorUrl = trimmed
        }

        let tags = ((raw["tags"] as? [String]) ?? []).map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
        let tagsEnRaw = ((raw["tagsEn"] as? [String]) ?? []).map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
        let tagsEn = tagsEnRaw.isEmpty ? tags : tagsEnRaw

        guard let permsRaw = raw["permissions"] as? [Any], !permsRaw.isEmpty else {
            return fail(L("permissions 必须是非空权限数组", "permissions must be a non-empty array", "permissions должен быть непустым массивом"))
        }
        var permissions: [String] = []
        var permSet = Set<String>()
        for pRaw in permsRaw {
            guard let p = pRaw as? String, allowedPermissions.contains(p) else {
                return fail(L("插件申请了未授权的权限", "Plugin requested a permission outside the allowed whitelist", "Плагин запросил неразрешённое право доступа"))
            }
            guard permSet.insert(p).inserted else {
                return fail(L("插件权限列表存在重复项", "Plugin permissions contain duplicate entries", "Список разрешений плагина содержит дубликаты"))
            }
            permissions.append(p)
        }

        var interactiveOverlay = false
        if let ioRaw = raw["interactiveOverlay"] {
            guard let b = strictBool(ioRaw) else {
                return fail(L("interactiveOverlay 必须是布尔值", "interactiveOverlay must be a boolean", "interactiveOverlay должен быть булевым значением"))
            }
            interactiveOverlay = b
            if interactiveOverlay && !permSet.contains("overlay:render") {
                return fail(L("interactiveOverlay 为 true 时必须声明 overlay:render 权限", "interactiveOverlay=true requires overlay:render permission", "interactiveOverlay=true требует право overlay:render"))
            }
        }

        var webPreview = PluginWebPreviewInfo(supported: true, reason: "", reasonEn: "", requiredNativeCapabilities: [])
        if let wpRaw = raw["webPreview"] {
            guard let wp = wpRaw as? [String: Any], let sup = strictBool(wp["supported"]) else {
                return fail(L("webPreview 必须是对象且包含布尔字段 supported", "webPreview must be an object with boolean supported", "webPreview должен быть объектом с булевым supported"))
            }
            let r = (wp["reason"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            let re = (wp["reasonEn"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            var caps: [String] = []
            if !sup {
                guard !r.isEmpty, !re.isEmpty else {
                    return fail(L("webPreview.supported 为 false 时必须提供 reason 与 reasonEn", "webPreview.supported=false requires reason and reasonEn", "При webPreview.supported=false требуются reason и reasonEn"))
                }
                guard let capsRaw = wp["requiredNativeCapabilities"] as? [String], !capsRaw.isEmpty, capsRaw.count <= 10 else {
                    return fail(L("webPreview.supported 为 false 时必须声明 1–10 项原生能力", "webPreview.supported=false requires 1–10 requiredNativeCapabilities", "При webPreview.supported=false требуется 1–10 элементов requiredNativeCapabilities"))
                }
                for c in capsRaw {
                    let tc = c.trimmingCharacters(in: .whitespacesAndNewlines)
                    guard knownNativeCapabilities.contains(tc) else {
                        return fail(L("插件声明了未知的桌面原生能力", "Plugin declares an unknown native capability", "Плагин указывает неизвестную системную возможность"))
                    }
                    if !caps.contains(tc) { caps.append(tc) }
                }
            }
            webPreview = PluginWebPreviewInfo(supported: sup, reason: r, reasonEn: re, requiredNativeCapabilities: caps)
        }

        let entry = (raw["entry"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        if webPreview.supported {
            if !permSet.contains("overlay:render") && !interactiveOverlay {
                return fail(L("支持网页预览的插件必须声明 overlay:render 权限", "Web-previewable plugins must declare overlay:render permission", "Плагины с веб-предпросмотром должны запрашивать overlay:render"))
            }
            if entry != "plugin.html" {
                return fail(L("插件 entry 必须为 \"plugin.html\"", "Plugin entry must be \"plugin.html\"", "entry плагина должен быть \"plugin.html\""))
            }
        } else if !entry.isEmpty && entry != "plugin.html" {
            return fail(L("插件 entry 若填写则必须为 \"plugin.html\"", "Plugin entry, if provided, must be \"plugin.html\"", "Если entry указан, он должен быть \"plugin.html\""))
        }

        var createdAt = ""
        if let ca = raw["createdAt"] as? String {
            let trimmed = ca.trimmingCharacters(in: .whitespacesAndNewlines)
            guard isValidCalendarDate(trimmed) else {
                return fail(L("createdAt 必须是有效的 YYYY-MM-DD 日期", "createdAt must be a valid YYYY-MM-DD date", "createdAt должна быть корректной датой YYYY-MM-DD"))
            }
            createdAt = trimmed
        }

        guard let defRaw = raw["defaultConfig"] as? [String: Any] else {
            return fail(L("defaultConfig 必须是 JSON 对象", "defaultConfig must be a JSON object", "defaultConfig должен быть объектом JSON"))
        }
        guard let schemaRaw = (raw["settingsSchema"] ?? raw["configSchema"]) as? [Any], schemaRaw.count <= 24 else {
            return fail(L("settingsSchema 必须是最多 24 项的数组", "settingsSchema must be an array of at most 24 items", "settingsSchema должен быть массивом не более 24 элементов"))
        }

        var schema: [PluginSettingItem] = []
        var normalizedDef: [String: PluginConfigValue] = [:]
        var seenKeys = Set<String>()

        for entryRaw in schemaRaw {
            guard let itemDict = entryRaw as? [String: Any],
                  let key = (itemDict["key"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines),
                  key.range(of: #"^[a-zA-Z][a-zA-Z0-9_]{0,39}$"#, options: .regularExpression) != nil,
                  seenKeys.insert(key).inserted,
                  let typeStr = itemDict["type"] as? String,
                  let stype = PluginSettingType(rawValue: typeStr),
                  let label = (itemDict["label"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !label.isEmpty,
                  let labelEn = (itemDict["labelEn"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !labelEn.isEmpty else {
                return fail(L("settingsSchema 中存在无效配置项", "Invalid setting item in settingsSchema", "Некорректный элемент в settingsSchema"))
            }
            guard let defValRaw = defRaw[key] else {
                return fail(L("defaultConfig 缺少与配置项对应的默认值", "defaultConfig is missing a default value for a schema key", "В defaultConfig отсутствует значение по умолчанию"))
            }

            let group = (itemDict["group"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            let unit = (itemDict["unit"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            let widget = (itemDict["widget"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            var minVal = 0.0, maxVal = 1.0
            var stepVal: Double? = nil
            var presets: [Double] = []
            var options: [PluginSettingOption] = []

            switch stype {
            case .boolean:
                guard let b = strictBool(defValRaw) else {
                    return fail(L("布尔配置默认值类型错误", "Boolean setting default must be a boolean", "Значение по умолчанию для boolean должно быть булевым"))
                }
                normalizedDef[key] = .bool(b)
            case .number:
                guard let mn = strictNumber(itemDict["min"]), let mx = strictNumber(itemDict["max"]), mn < mx else {
                    return fail(L("数值配置必须提供有效范围 min < max", "Number setting requires valid min < max", "Числовой параметр требует корректных min < max"))
                }
                minVal = mn; maxVal = mx
                if let stRaw = itemDict["step"] {
                    guard let st = strictNumber(stRaw), st > 0 else {
                        return fail(L("数值配置 step 必须是正数", "Number setting step must be positive", "Шаг step должен быть положительным"))
                    }
                    stepVal = st
                }
                if let preArr = itemDict["presets"] as? [Any] {
                    presets = preArr.compactMap { strictNumber($0) }
                }
                guard let dv = strictNumber(defValRaw), dv >= mn, dv <= mx, isStepAligned(dv, min: mn, step: stepVal) else {
                    return fail(L("数值配置默认值超出范围或未对齐步进", "Number setting default is out of range or not step-aligned", "Числовое значение по умолчанию вне диапазона"))
                }
                normalizedDef[key] = .number(dv)
            case .color:
                guard let cs = defValRaw as? String, let norm = normalizeHexColor(cs) else {
                    return fail(L("颜色配置默认值必须是合法 #RRGGBB 或 #RGB", "Color setting default must be a valid #RRGGBB or #RGB hex", "Цвет по умолчанию должен быть корректным #RRGGBB или #RGB"))
                }
                normalizedDef[key] = .string(norm)
            case .select:
                guard let optsRaw = itemDict["options"] as? [[String: Any]], optsRaw.count >= 2, optsRaw.count <= 12 else {
                    return fail(L("select 配置必须包含 2–12 个选项", "Select setting requires 2–12 options", "Параметр select должен содержать от 2 до 12 вариантов"))
                }
                var optVals = Set<String>()
                for ov in optsRaw {
                    guard let val = (ov["value"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !val.isEmpty,
                          let ol = (ov["label"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !ol.isEmpty,
                          let ole = (ov["labelEn"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !ole.isEmpty,
                          optVals.insert(val).inserted else {
                        return fail(L("select 选项无效或重复", "Select option is invalid or duplicated", "Вариант select некорректен или повторяется"))
                    }
                    options.append(PluginSettingOption(value: val, label: ol, labelEn: ole))
                }
                guard let dv = defValRaw as? String, optVals.contains(dv) else {
                    return fail(L("select 默认值不在 options 列表中", "Select default value is not in options", "Значение по умолчанию select отсутствует в options"))
                }
                normalizedDef[key] = .string(dv)
            }

            schema.append(PluginSettingItem(
                key: key, type: stype, label: label, labelEn: labelEn,
                group: group, unit: unit, widget: widget,
                minVal: minVal, maxVal: maxVal, stepVal: stepVal,
                presets: presets, options: options
            ))
        }

        for dk in defRaw.keys {
            if !seenKeys.contains(dk) {
                return fail(L("defaultConfig 包含未在 settingsSchema 中声明的字段", "defaultConfig contains an undeclared key", "defaultConfig содержит необъявленный ключ"))
            }
        }

        return .success(PluginManifest(
            formatVersion: formatVersion,
            id: id, name: name, nameEn: nameEn,
            version: version, author: author, authorUrl: authorUrl,
            category: category, description: description, descriptionEn: descriptionEn,
            tags: Array(tags.prefix(6)), tagsEn: Array(tagsEn.prefix(6)),
            permissions: permissions, interactiveOverlay: interactiveOverlay,
            webPreview: webPreview, defaultConfig: normalizedDef,
            settingsSchema: schema, entry: entry, createdAt: createdAt,
            rawJSON: raw
        ))
    }
}
