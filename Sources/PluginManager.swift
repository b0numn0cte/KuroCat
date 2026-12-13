// KuroCat `.kuroplugin` v1 library & minimalist management UI for macOS.
// Stores imported `.kuroplugin` bundles in ~/Library/Application Support/KuroCat/plugins/
// alongside skins/, with per-plugin enabled state & config persisted in plugins-state.json.
import AppKit
import UniformTypeIdentifiers

struct InstalledPlugin {
    let spec: PluginSpec
    var enabled: Bool
    var config: [String: PluginConfigValue]
    var sourceURL: URL

    var id: String { spec.manifest.id }
}

final class PluginManager {
    static let shared = PluginManager()
    static let marketURLString = "https://workshop.kurocat.cc/#plugins"

    private struct PersistedEntry {
        var enabled: Bool
        var config: [String: PluginConfigValue]
    }

    private(set) var plugins: [InstalledPlugin] = []
    private var stateById: [String: PersistedEntry] = [:]
    var onChange: (() -> Void)?

    static var directory: URL {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support")
        return base.appendingPathComponent("KuroCat/plugins", isDirectory: true)
    }

    private static var stateURL: URL {
        directory.appendingPathComponent("plugins-state.json")
    }

    private init() {
        reload()
    }

    var hasEnabledPlugins: Bool {
        plugins.contains(where: { $0.enabled })
    }

    func plugin(id: String) -> InstalledPlugin? {
        plugins.first(where: { $0.id == id })
    }

    func reload() {
        loadState()
        var loaded: [String: InstalledPlugin] = [:]
        if let files = try? FileManager.default.contentsOfDirectory(
            at: Self.directory,
            includingPropertiesForKeys: nil,
            options: [.skipsHiddenFiles]
        ) {
            for url in files where url.pathExtension.lowercased() == "kuroplugin" {
                guard let data = try? Data(contentsOf: url),
                      case .success(let spec) = PluginSpec.parse(data: data) else { continue }
                let st = stateById[spec.manifest.id]
                let merged = PluginSpec.normalizeConfig(
                    schema: spec.manifest.settingsSchema,
                    defaults: spec.manifest.defaultConfig,
                    patch: st?.config ?? [:]
                )
                loaded[spec.manifest.id] = InstalledPlugin(
                    spec: spec,
                    enabled: st?.enabled ?? false,
                    config: merged,
                    sourceURL: url
                )
            }
        }
        plugins = loaded.values.sorted { $0.id < $1.id }
    }

    @discardableResult
    func importFile(at url: URL, autoEnable: Bool = true) -> Result<PluginSpec, PluginError> {
        let data: Data
        do {
            data = try Data(contentsOf: url)
        } catch {
            return .failure(PluginError(message: L("无法读取这个插件文件", "Couldn't read this plugin file", "Не удалось прочитать файл плагина")))
        }
        let spec: PluginSpec
        switch PluginSpec.parse(data: data) {
        case .success(let parsed): spec = parsed
        case .failure(let err): return .failure(err)
        }
        do {
            try FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
            let target = Self.directory.appendingPathComponent("\(spec.manifest.id).kuroplugin")
            try data.write(to: target, options: .atomic)
        } catch {
            return .failure(PluginError(message: L("无法保存插件到插件目录", "Couldn't save plugin to the plugins folder", "Не удалось сохранить плагин в папку плагинов")))
        }
        var entry = stateById[spec.manifest.id] ?? PersistedEntry(enabled: autoEnable, config: [:])
        if autoEnable { entry.enabled = true }
        entry.config = PluginSpec.normalizeConfig(
            schema: spec.manifest.settingsSchema,
            defaults: spec.manifest.defaultConfig,
            patch: entry.config
        )
        stateById[spec.manifest.id] = entry
        saveState()
        reload()
        onChange?()
        return .success(spec)
    }

    @discardableResult
    func setEnabled(id: String, enabled: Bool) -> Bool {
        guard let idx = plugins.firstIndex(where: { $0.id == id }) else { return false }
        plugins[idx].enabled = enabled
        stateById[id] = PersistedEntry(enabled: enabled, config: plugins[idx].config)
        saveState()
        onChange?()
        return true
    }

    @discardableResult
    func patchConfig(id: String, patch: [String: Any]) -> [String: PluginConfigValue]? {
        guard let idx = plugins.firstIndex(where: { $0.id == id }) else { return nil }
        var merged = plugins[idx].config
        for (k, rawVal) in patch {
            if let cv = PluginConfigValue.fromJSON(rawVal) {
                merged[k] = cv
            }
        }
        let normalized = PluginSpec.normalizeConfig(
            schema: plugins[idx].spec.manifest.settingsSchema,
            defaults: plugins[idx].spec.manifest.defaultConfig,
            patch: merged
        )
        plugins[idx].config = normalized
        stateById[id] = PersistedEntry(enabled: plugins[idx].enabled, config: normalized)
        saveState()
        return normalized
    }

    @discardableResult
    func remove(id: String) -> Bool {
        guard PluginSpec.isValidSlug(id) else { return false }
        var removed = false
        if let existing = plugin(id: id) {
            if (try? FileManager.default.removeItem(at: existing.sourceURL)) != nil {
                removed = true
            }
        }
        let canonical = Self.directory.appendingPathComponent("\(id).kuroplugin")
        if (try? FileManager.default.removeItem(at: canonical)) != nil {
            removed = true
        }
        stateById.removeValue(forKey: id)
        saveState()
        reload()
        onChange?()
        return removed
    }

    func openPluginsFolder() {
        try? FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
        NSWorkspace.shared.open(Self.directory)
    }

    func openPluginMarket() {
        if let url = URL(string: Self.marketURLString) {
            NSWorkspace.shared.open(url)
        }
    }

    func configJSON(for plugin: InstalledPlugin) -> [String: Any] {
        var dict: [String: Any] = [:]
        for (k, v) in plugin.config {
            dict[k] = v.jsonObject
        }
        return dict
    }

    private func loadState() {
        stateById.removeAll()
        guard let data = try? Data(contentsOf: Self.stateURL),
              let root = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any],
              let map = root["plugins"] as? [String: Any] else { return }
        for (id, rawEntry) in map {
            guard PluginSpec.isValidSlug(id), let dict = rawEntry as? [String: Any] else { continue }
            let enabled = PluginSpec.strictBool(dict["enabled"]) ?? false
            var cfg: [String: PluginConfigValue] = [:]
            if let cfgDict = dict["config"] as? [String: Any] {
                for (k, v) in cfgDict {
                    if let cv = PluginConfigValue.fromJSON(v) { cfg[k] = cv }
                }
            }
            stateById[id] = PersistedEntry(enabled: enabled, config: cfg)
        }
    }

    private func saveState() {
        try? FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
        var pluginsDict: [String: Any] = [:]
        for (id, entry) in stateById {
            var cfgObj: [String: Any] = [:]
            for (k, v) in entry.config { cfgObj[k] = v.jsonObject }
            pluginsDict[id] = [
                "enabled": entry.enabled,
                "config": cfgObj
            ]
        }
        let payload: [String: Any] = [
            "formatVersion": 1,
            "plugins": pluginsDict
        ]
        if let data = try? JSONSerialization.data(withJSONObject: payload, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: Self.stateURL, options: .atomic)
        }
    }
}

private final class FlippedPluginDocView: NSView {
    override var isFlipped: Bool { true }
}

/// Minimalist, clean macOS Plugins Manager window (import / toggle / delete / open folder / browse market).
final class PluginManagerWindowController: NSWindowController {
    private let scrollView = NSScrollView(frame: NSRect(x: 18, y: 58, width: 404, height: 254))
    private let docView = FlippedPluginDocView(frame: NSRect(x: 0, y: 0, width: 388, height: 254))
    private let emptyLabel = NSTextField(labelWithString: "")
    private var onRequestImport: (() -> Void)?

    init(onRequestImport: @escaping () -> Void) {
        self.onRequestImport = onRequestImport
        let win = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 440, height: 360),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        win.title = L("插件管理", "Plugins", "Плагины")
        win.isReleasedWhenClosed = false
        win.center()
        super.init(window: win)
        setupUI()
        refresh()
    }

    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private func setupUI() {
        guard let content = window?.contentView else { return }

        let header = NSTextField(labelWithString: L(
            "导入从插件市场下载的 .kuroplugin 文件，或直接拖到小猫身上。",
            "Import .kuroplugin files from the Plugin Market, or drag them onto KuroCat.",
            "Импортируйте файлы .kuroplugin из магазина плагинов или перетащите их на кота."
        ))
        header.font = .systemFont(ofSize: 12)
        header.textColor = .secondaryLabelColor
        header.frame = NSRect(x: 18, y: 322, width: 404, height: 24)
        content.addSubview(header)

        scrollView.hasVerticalScroller = true
        scrollView.autohidesScrollers = true
        scrollView.borderType = .bezelBorder
        scrollView.drawsBackground = true
        scrollView.backgroundColor = .controlBackgroundColor
        scrollView.documentView = docView
        content.addSubview(scrollView)

        emptyLabel.stringValue = L(
            "还没有安装插件。点击下方「浏览插件市场」或导入 .kuroplugin 文件。",
            "No plugins installed yet. Browse the Plugin Market or import a .kuroplugin file.",
            "Плагины ещё не установлены. Откройте магазин или импортируйте .kuroplugin."
        )
        emptyLabel.font = .systemFont(ofSize: 12)
        emptyLabel.textColor = .secondaryLabelColor
        emptyLabel.alignment = .center
        emptyLabel.maximumNumberOfLines = 2
        emptyLabel.frame = NSRect(x: 34, y: 165, width: 372, height: 42)
        content.addSubview(emptyLabel)

        let importBtn = NSButton(title: L("导入插件…", "Import…", "Импорт…"), target: self, action: #selector(onImport))
        importBtn.bezelStyle = .rounded
        importBtn.frame = NSRect(x: 18, y: 16, width: 108, height: 28)
        content.addSubview(importBtn)

        let folderBtn = NSButton(title: L("打开目录", "Open Folder", "Папка"), target: self, action: #selector(onOpenFolder))
        folderBtn.bezelStyle = .rounded
        folderBtn.frame = NSRect(x: 134, y: 16, width: 104, height: 28)
        content.addSubview(folderBtn)

        let marketBtn = NSButton(title: L("浏览插件市场", "Plugin Market", "Магазин плагинов"), target: self, action: #selector(onOpenMarket))
        marketBtn.bezelStyle = .rounded
        marketBtn.keyEquivalent = "\r"
        marketBtn.frame = NSRect(x: 282, y: 16, width: 140, height: 28)
        content.addSubview(marketBtn)
    }

    func refresh() {
        window?.title = L("插件管理", "Plugins", "Плагины")
        for view in docView.subviews {
            view.removeFromSuperview()
        }
        let items = PluginManager.shared.plugins
        emptyLabel.isHidden = !items.isEmpty

        let pad: CGFloat = 10
        let rowH: CGFloat = 44
        let gap: CGFloat = 6
        let contentW = max(366, scrollView.contentSize.width)
        let totalH = max(scrollView.contentSize.height, pad * 2 + CGFloat(items.count) * rowH + CGFloat(max(0, items.count - 1)) * gap)
        docView.frame = NSRect(x: 0, y: 0, width: contentW, height: totalH)

        for (index, plugin) in items.enumerated() {
            let y = pad + CGFloat(index) * (rowH + gap)
            let row = NSView(frame: NSRect(x: pad, y: y, width: contentW - pad * 2, height: rowH))

            let toggle = NSButton(checkboxWithTitle: "\(plugin.spec.manifest.localizedName)  v\(plugin.spec.manifest.version)", target: self, action: #selector(onTogglePlugin(_:)))
            toggle.state = plugin.enabled ? .on : .off
            toggle.identifier = NSUserInterfaceItemIdentifier(plugin.id)
            toggle.font = .systemFont(ofSize: 12.5, weight: .medium)
            toggle.frame = NSRect(x: 2, y: 20, width: max(180, row.bounds.width - 70), height: 20)
            row.addSubview(toggle)

            let desc = NSTextField(labelWithString: plugin.spec.manifest.localizedDescription)
            desc.font = .systemFont(ofSize: 10.5)
            desc.textColor = .secondaryLabelColor
            desc.lineBreakMode = .byTruncatingTail
            desc.frame = NSRect(x: 20, y: 3, width: max(160, row.bounds.width - 88), height: 15)
            row.addSubview(desc)

            let delBtn = NSButton(title: L("删除", "Delete", "Удалить"), target: self, action: #selector(onDeletePlugin(_:)))
            delBtn.bezelStyle = .rounded
            delBtn.controlSize = .small
            delBtn.identifier = NSUserInterfaceItemIdentifier(plugin.id)
            delBtn.frame = NSRect(x: row.bounds.width - 60, y: 10, width: 58, height: 22)
            row.addSubview(delBtn)

            docView.addSubview(row)
        }
    }

    @objc private func onTogglePlugin(_ sender: NSButton) {
        guard let id = sender.identifier?.rawValue else { return }
        PluginManager.shared.setEnabled(id: id, enabled: sender.state == .on)
    }

    @objc private func onDeletePlugin(_ sender: NSButton) {
        guard let id = sender.identifier?.rawValue else { return }
        PluginManager.shared.remove(id: id)
        refresh()
    }

    @objc private func onImport() {
        onRequestImport?()
        refresh()
    }

    @objc private func onOpenFolder() {
        PluginManager.shared.openPluginsFolder()
    }

    @objc private func onOpenMarket() {
        PluginManager.shared.openPluginMarket()
    }
}
