// KuroCat macOS Sandboxed WKWebView Plugin Host (compatible with `.kuroplugin` v1 & SDK v1.1).
// Zero external dependencies (uses system WebKit). Instantiates zero WKWebViews when no plugins are enabled.
import AppKit
import WebKit

private final class PluginOverlayWebView: WKWebView {
    var isInteractiveOverlay = false

    override func hitTest(_ point: NSPoint) -> NSView? {
        guard isInteractiveOverlay else { return nil }
        return super.hitTest(point)
    }

    override var isOpaque: Bool { false }
}

private final class WeakScriptMessageProxy: NSObject, WKScriptMessageHandler {
    weak var owner: PluginHost?
    let sessionId: String

    init(owner: PluginHost, sessionId: String) {
        self.owner = owner
        self.sessionId = sessionId
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {
        owner?.handleScriptMessage(sessionId: sessionId, body: message.body)
    }
}

final class PluginHost: NSObject, WKNavigationDelegate, WKUIDelegate {
    private struct VisualPatch {
        var opacity: CGFloat?
        var transitionMs: CGFloat?
        var privacyCover: Bool?
        var privacyStyle: Int? // 1=paws, 2=peek, 3=closedEyes
        var earFold: CGFloat?
        var mood: Int?         // 0=normal, 1=focused, 2=happy, 3=excited
    }

    private final class PomodoroRuntime {
        var mode = "pomodoro"
        var phase = "focus"
        var status = "idle" // idle, running, paused, completed
        var durationMs: Double = 25 * 60_000
        var remainingMs: Double = 25 * 60_000
        var deadlineMs: Double? = nil
        var accumulatedMs: Double = 0
        var startedAtMs: Double? = nil
        var laps: [Double] = []
        var cycleId: Int = 0
        var completionHandled = false
        var celebrateUntilMs: Double = 0

        func toJSON() -> [String: Any] {
            var dict: [String: Any] = [
                "mode": mode,
                "phase": phase,
                "status": status,
                "durationMs": Int(durationMs.rounded()),
                "remainingMs": Int(remainingMs.rounded()),
                "accumulatedMs": Int(accumulatedMs.rounded()),
                "laps": laps.map { Int($0.rounded()) },
                "cycleId": cycleId,
                "completionHandled": completionHandled,
                "celebrateUntilMs": Int(celebrateUntilMs.rounded())
            ]
            if let dl = deadlineMs { dict["deadlineMs"] = Int(dl.rounded()) } else { dict["deadlineMs"] = NSNull() }
            if let st = startedAtMs { dict["startedAtMs"] = Int(st.rounded()) } else { dict["startedAtMs"] = NSNull() }
            return dict
        }
    }

    private final class PluginSession {
        let id: String
        let sessionId: String
        var plugin: InstalledPlugin
        var webView: PluginOverlayWebView?
        var isLive = false
        var revision = 0
        var widgetWidth: CGFloat = 240
        var widgetHeight: CGFloat = 206
        var visualPatch = VisualPatch()
        var pomodoro: PomodoroRuntime?
        var msgWindowStart: CFTimeInterval = 0
        var msgCount = 0

        init(plugin: InstalledPlugin) {
            self.id = plugin.id
            self.sessionId = UUID().uuidString.replacingOccurrences(of: "-", with: "")
            self.plugin = plugin
            if plugin.id == "pomodoro-timer" {
                let rt = PomodoroRuntime()
                let mode = plugin.config["mode"]?.stringValue ?? "pomodoro"
                rt.mode = mode
                let mins = (mode == "countdown")
                    ? (plugin.config["countdownMinutes"]?.numberValue ?? 25)
                    : (plugin.config["focusMinutes"]?.numberValue ?? 25)
                let dur = max(60_000, min(720 * 60_000, mins * 60_000))
                rt.durationMs = (mode == "stopwatch") ? 0 : dur
                rt.remainingMs = rt.durationMs
                self.pomodoro = rt
            }
        }
    }

    private weak var containerView: NSView?
    private weak var physics: CatPhysics?
    private var sessionsById: [String: PluginSession] = [:]
    private var sessionsByToken: [String: PluginSession] = [:]
    private var pomoTimer: Timer?
    private var appObserver: NSObjectProtocol?
    private var toastLabel: NSTextField?
    private var toastHideWork: DispatchWorkItem?

    private var typingTimestamps: [Double] = []
    private var typingBeatSeq = 0
    private var lastHoverZone = "none"
    private var lastHoverCat = false
    private var lastHoverInside = false
    private var lastCapsOn: Bool? = nil
    private var lastPasswordFocused = false
    private var currentSkinId = "builtin:0"
    private var currentSkinName = "KuroCat"

    var hasActiveSessions: Bool { !sessionsById.isEmpty }

    init(containerView: NSView, physics: CatPhysics) {
        self.containerView = containerView
        self.physics = physics
        super.init()
    }

    deinit {
        teardownAll()
    }

    func attach(to containerView: NSView) {
        if self.containerView === containerView { return }
        self.containerView = containerView
        for session in sessionsById.values {
            if let wv = session.webView {
                wv.removeFromSuperview()
                containerView.addSubview(wv)
            }
        }
        if let toast = toastLabel {
            toast.removeFromSuperview()
            containerView.addSubview(toast)
        }
        relayoutOverlays()
    }

    /// Hit-tests ONLY interactive plugin WKWebViews (never non-interactive overlays or toastLabel).
    func hitTestInteractiveOverlay(at pointInContainer: NSPoint) -> Bool {
        for session in sessionsById.values {
            guard let wv = session.webView, wv.isInteractiveOverlay, !wv.isHidden else { continue }
            if wv.frame.contains(pointInContainer) {
                return true
            }
        }
        return false
    }

    func syncWithManager() {
        let enabledPlugins = PluginManager.shared.plugins.filter { $0.enabled }
        let enabledIds = Set(enabledPlugins.map { $0.id })

        // Unmount disabled or removed plugins
        for existingId in Array(sessionsById.keys) where !enabledIds.contains(existingId) {
            unmount(id: existingId)
        }

        // Mount newly enabled plugins, hot-reload upgraded bundles, or push real config diffs only
        for plugin in enabledPlugins {
            if let existing = sessionsById[plugin.id] {
                let bundleChanged = existing.plugin.spec.manifest.version != plugin.spec.manifest.version
                    || existing.plugin.spec.pluginHtml != plugin.spec.pluginHtml
                    || existing.plugin.spec.manifest.interactiveOverlay != plugin.spec.manifest.interactiveOverlay
                if bundleChanged {
                    unmount(id: plugin.id)
                    mount(plugin: plugin)
                    continue
                }
                let configChanged = (existing.plugin.config != plugin.config)
                existing.plugin = plugin
                if configChanged {
                    existing.revision += 1
                    if existing.id == "pomodoro-timer" {
                        reconcilePomodoroConfig(existing)
                    }
                    sendToSession(existing, payload: [
                        "type": "configChange",
                        "config": PluginManager.shared.configJSON(for: plugin),
                        "revision": existing.revision
                    ])
                    broadcastStateSync(existing, source: "host", configChanged: true)
                    layoutSession(existing)
                }
            } else {
                mount(plugin: plugin)
            }
        }

        updateAppObserverIfNeeded()
        recomputeVisuals()
    }

    func teardownAll() {
        for id in Array(sessionsById.keys) {
            unmount(id: id)
        }
        pomoTimer?.invalidate()
        pomoTimer = nil
        if let obs = appObserver {
            NSWorkspace.shared.notificationCenter.removeObserver(obs)
            appObserver = nil
        }
        recomputeVisuals()
    }

    func relayoutOverlays() {
        for session in sessionsById.values {
            layoutSession(session)
        }
        if let container = containerView, let toast = toastLabel, !toast.isHidden {
            toast.sizeToFit()
            let w = min(container.bounds.width - 20, max(96, toast.frame.width + 20))
            toast.frame = NSRect(x: (container.bounds.width - w) * 0.5, y: 12, width: w, height: 24)
        }
    }

    // MARK: - Host Event Dispatchers (strictly permission-gated & sanitized)

    func onTypingBeat(isLeft: Bool, suppressPrivacy: Bool) {
        guard !sessionsById.isEmpty, !suppressPrivacy, !lastPasswordFocused else { return }
        let nowMs = Date().timeIntervalSince1970 * 1000.0
        typingTimestamps.append(nowMs)
        let cutoff = nowMs - 8000.0
        typingTimestamps.removeAll { $0 < cutoff }
        let spanMs = max(1800.0, nowMs - (typingTimestamps.first ?? nowMs))
        let kpm = Int((Double(typingTimestamps.count) / spanMs * 60000.0).rounded())
        typingBeatSeq += 1
        let payload: [String: Any] = [
            "seq": typingBeatSeq,
            "ts": Int(nowMs),
            "hand": isLeft ? "left" : "right",
            "kpm": kpm,
            "intensity": min(1.5, 0.55 + Double(kpm) / 180.0)
        ]
        dispatchEvent("typingBeat", permission: "events:typing-rhythm", payload: payload)
    }

    func onMouseHover(pointerInside: Bool, zone: String) {
        guard !sessionsById.isEmpty else { return }
        let catHit = (zone == "head" || zone == "body")
        if lastHoverInside == pointerInside && lastHoverZone == zone && lastHoverCat == catHit { return }
        lastHoverInside = pointerInside
        lastHoverZone = zone
        lastHoverCat = catHit
        dispatchEvent("mouseHover", permission: "events:hover", payload: [
            "pointerInsideStage": pointerInside,
            "catHit": catHit,
            "zone": zone,
            "hovering": catHit
        ])
    }

    func onPasswordFocusChanged(_ active: Bool) {
        if lastPasswordFocused == active { return }
        lastPasswordFocused = active
        guard !sessionsById.isEmpty else { return }
        dispatchEvent("passwordFocus", permission: "events:password-state", payload: [
            "active": active
        ])
    }

    func onCapsLockChanged(_ active: Bool) {
        if lastCapsOn == active { return }
        lastCapsOn = active
        guard !sessionsById.isEmpty else { return }
        dispatchEvent("capsLock", permission: "events:capslock", payload: [
            "state": active ? "on" : "off",
            "active": active
        ])
    }

    private static func workshopSkinId(for desktopSkinId: String) -> String {
        switch desktopSkinId {
        case "builtin:0": return "black"
        case "builtin:1": return "siamese"
        case "builtin:2": return "shorthair"
        case "builtin:3": return "orangeWhite"
        default: return desktopSkinId
        }
    }

    func onSkinSwapped(fromId: String, fromName: String, toId: String, toName: String) {
        let mappedFrom = Self.workshopSkinId(for: fromId)
        let mappedTo = Self.workshopSkinId(for: toId)
        currentSkinId = mappedTo
        currentSkinName = toName
        guard !sessionsById.isEmpty else { return }
        let reqId = "swap-\(Int(Date().timeIntervalSince1970 * 1000))"
        dispatchEvent("skinSwap", permission: "events:skin-swap", payload: [
            "swapRequestId": reqId,
            "fromSkinId": mappedFrom,
            "fromSkinName": fromName,
            "toSkinId": mappedTo,
            "toSkinName": toName
        ])
    }

    func onLocaleChanged() {
        guard !sessionsById.isEmpty else { return }
        let loc = (CatSettings.shared.appLanguage == .zh) ? "zh" : "en"
        for session in sessionsById.values where session.isLive {
            sendToSession(session, payload: ["type": "localeChange", "locale": loc])
        }
    }

    // MARK: - Mounting & Sandboxed WKWebView Shell

    private func mount(plugin: InstalledPlugin) {
        guard let container = containerView else { return }
        guard !plugin.spec.pluginHtml.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return }

        let session = PluginSession(plugin: plugin)
        let config = WKWebViewConfiguration()
        config.websiteDataStore = .nonPersistent()
        config.suppressesIncrementalRendering = false

        let ucc = WKUserContentController()
        let proxy = WeakScriptMessageProxy(owner: self, sessionId: session.sessionId)
        ucc.add(proxy, name: "kuroPlugin")
        config.userContentController = ucc

        let webView = PluginOverlayWebView(frame: container.bounds, configuration: config)
        webView.isInteractiveOverlay = plugin.spec.manifest.interactiveOverlay
        webView.navigationDelegate = self
        webView.uiDelegate = self
        webView.setValue(false, forKey: "drawsBackground")
        webView.autoresizingMask = plugin.spec.manifest.interactiveOverlay ? [] : [.width, .height]

        session.webView = webView
        sessionsById[plugin.id] = session
        sessionsByToken[session.sessionId] = session
        container.addSubview(webView)
        layoutSession(session)

        let html = buildSandboxedHTML(rawHtml: plugin.spec.pluginHtml, sessionId: session.sessionId)
        webView.loadHTMLString(html, baseURL: nil)

        if plugin.id == "pomodoro-timer" {
            ensurePomodoroTimer()
        }
    }

    private func unmount(id: String) {
        guard let session = sessionsById.removeValue(forKey: id) else { return }
        sessionsByToken.removeValue(forKey: session.sessionId)
        session.isLive = false
        if let wv = session.webView {
            wv.configuration.userContentController.removeScriptMessageHandler(forName: "kuroPlugin")
            wv.navigationDelegate = nil
            wv.uiDelegate = nil
            wv.stopLoading()
            wv.removeFromSuperview()
            session.webView = nil
        }
        if sessionsById["pomodoro-timer"] == nil {
            pomoTimer?.invalidate()
            pomoTimer = nil
        }
    }

    private func layoutSession(_ session: PluginSession) {
        guard let container = containerView, let wv = session.webView else { return }
        let bounds = container.bounds
        if !session.plugin.spec.manifest.interactiveOverlay {
            wv.pageZoom = 1.0
            wv.frame = bounds
            return
        }
        let pos = session.plugin.config["position"]?.stringValue ?? "top-right"
        let compact = session.plugin.config["compact"]?.boolValue ?? false
        let baseW = max(140, min(280, session.widgetWidth > 0 ? session.widgetWidth : (compact ? 192 : 240)))
        let baseH = max(96, min(340, session.widgetHeight > 0 ? session.widgetHeight : (compact ? 132 : 206)))
        let scale = max(0.60, min(1.0, bounds.width / 460.0))
        let w = min(bounds.width - 12, baseW * scale)
        let h = min(bounds.height - 12, baseH * scale)
        let pad: CGFloat = 8
        let x: CGFloat = (pos == "top-left" || pos == "bottom-left") ? pad : max(pad, bounds.width - w - pad)
        // Respect containerView.isFlipped (CatCanvasView is flipped: origin top-left, Y downward!)
        let isTop = (pos == "top-left" || pos == "top-right")
        let y: CGFloat = container.isFlipped
            ? (isTop ? pad : max(pad, bounds.height - h - pad))
            : (isTop ? max(pad, bounds.height - h - pad) : pad)
        wv.pageZoom = scale
        wv.frame = NSRect(x: x, y: y, width: w, height: h)
    }

    private func buildSandboxedHTML(rawHtml: String, sessionId: String) -> String {
        let csp = "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; base-uri 'none'; form-action 'none'; frame-src 'none'; connect-src 'none'; img-src data:; style-src 'unsafe-inline'; script-src 'unsafe-inline';\" />"
        let sdk = Self.desktopSdkScript(sessionId: sessionId)
        var cleaned = rawHtml
        let stripPatterns = [
            #"<!DOCTYPE[^>]*>"#,
            #"<meta\b[^>]*http-equiv\s*=\s*["']?\s*refresh\b[^>]*>"#,
            #"<base\b[^>]*>"#,
            #"</?html\b[^>]*>"#,
            #"</?head\b[^>]*>"#,
            #"</?body\b[^>]*>"#
        ]
        for pat in stripPatterns {
            cleaned = cleaned.replacingOccurrences(of: pat, with: "", options: [.regularExpression, .caseInsensitive])
        }
        let langAttr = (CatSettings.shared.appLanguage == .zh) ? "zh-CN" : "en"
        return "<!DOCTYPE html><html lang=\"\(langAttr)\"><head><meta charset=\"UTF-8\" />\(csp)<script>\(sdk)</script></head><body>\(cleaned)</body></html>"
    }

    private static func desktopSdkScript(sessionId: String) -> String {
        let escapedSession = sessionId.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"")
        return """
        (function(global){
          'use strict';
          var PROTOCOL_VERSION = 1;
          var sessionId = "\(escapedSession)";
          var initialized = false, readySent = false, initPayload = null;
          var manifest = null, config = {}, runtime = null, revision = 0, locale = 'zh', permissions = [], reqSeq = 0;
          var initListeners = [], configListeners = [], localeListeners = [], stateSyncListeners = [], resizeAckListeners = [];
          var eventListeners = new Map();

          function postToHost(payload) {
            try {
              var msg = Object.assign({ __kuroPlugin: 1, protocolVersion: PROTOCOL_VERSION, sessionId: sessionId }, payload);
              if (global.webkit && global.webkit.messageHandlers && global.webkit.messageHandlers.kuroPlugin) {
                global.webkit.messageHandlers.kuroPlugin.postMessage(msg);
              }
            } catch (_) {}
          }
          function safeInvoke(fn, a, b) {
            try { fn(a, b); } catch (err) {
              postToHost({ type: 'runtimeError', message: (err && err.message) ? String(err.message) : String(err || 'Plugin error') });
            }
          }
          global.addEventListener('error', function(e){
            postToHost({ type: 'runtimeError', message: (e && e.message) ? String(e.message) : 'Uncaught plugin error' });
          });
          global.addEventListener('unhandledrejection', function(e){
            var r = e && e.reason;
            postToHost({ type: 'runtimeError', message: (r && r.message) ? String(r.message) : String(r || 'Unhandled rejection') });
          });

          global.__kuroHostReceive = function(data) {
            if (!data || data.__kuroHost !== 1 || data.protocolVersion !== PROTOCOL_VERSION || data.sessionId !== sessionId) return;
            if (data.type === 'init') {
              if (initialized) return;
              manifest = data.manifest || null;
              config = Object.assign({}, data.config || {});
              runtime = data.runtime ? Object.assign({}, data.runtime) : null;
              revision = Number.isFinite(Number(data.revision)) ? Number(data.revision) : 0;
              locale = data.locale === 'en' ? 'en' : 'zh';
              permissions = Array.isArray(data.permissions) ? data.permissions.slice() : [];
              initPayload = {
                manifest: manifest, config: Object.assign({}, config),
                runtime: runtime ? Object.assign({}, runtime) : null,
                revision: revision, locale: locale, permissions: permissions.slice(),
                skin: data.skin || null, stage: data.stage || { width: 360, height: 320 }
              };
              initialized = true;
              for (var i = 0; i < initListeners.length; i++) safeInvoke(initListeners[i], initPayload);
            } else if (data.type === 'stateSync') {
              if (!initialized) return;
              var incRev = Number(data.revision);
              if (Number.isFinite(incRev) && incRev < revision) return;
              if (Number.isFinite(incRev)) revision = incRev;
              var prevCfg = Object.assign({}, config);
              if (data.config && typeof data.config === 'object') config = Object.assign({}, data.config);
              if (data.runtime !== undefined) runtime = (data.runtime && typeof data.runtime === 'object') ? Object.assign({}, data.runtime) : null;
              var pkt = { config: Object.assign({}, config), prevConfig: prevCfg, runtime: runtime ? Object.assign({}, runtime) : null, revision: revision, source: data.source || 'host' };
              for (var j = 0; j < stateSyncListeners.length; j++) safeInvoke(stateSyncListeners[j], pkt);
              if (data.configChanged) {
                for (var k = 0; k < configListeners.length; k++) safeInvoke(configListeners[k], Object.assign({}, config), prevCfg);
              }
            } else if (data.type === 'configChange') {
              if (!initialized) return;
              var prev = Object.assign({}, config);
              config = Object.assign({}, data.config || {});
              if (Number.isFinite(Number(data.revision))) revision = Number(data.revision);
              for (var m = 0; m < configListeners.length; m++) safeInvoke(configListeners[m], Object.assign({}, config), prev);
            } else if (data.type === 'localeChange') {
              if (!initialized) return;
              locale = data.locale === 'en' ? 'en' : 'zh';
              if (initPayload) initPayload.locale = locale;
              for (var n = 0; n < localeListeners.length; n++) safeInvoke(localeListeners[n], locale);
            } else if (data.type === 'resizeAck') {
              for (var r = 0; r < resizeAckListeners.length; r++) safeInvoke(resizeAckListeners[r], { accepted: Boolean(data.accepted), width: data.width, height: data.height });
            } else if (data.type === 'event') {
              if (!initialized) return;
              var list = eventListeners.get(data.event);
              if (list) for (var a = 0; a < list.length; a++) safeInvoke(list[a], data.payload || {});
              var wild = eventListeners.get('*');
              if (wild) for (var b = 0; b < wild.length; b++) safeInvoke(wild[b], { event: data.event, payload: data.payload || {} });
            }
          };

          var KuroPlugin = {
            version: '1.1.0',
            onInit: function(cb) { if (typeof cb === 'function') { initListeners.push(cb); if (initialized && initPayload) safeInvoke(cb, initPayload); } },
            onConfigChange: function(cb) { if (typeof cb === 'function') configListeners.push(cb); },
            onLocaleChange: function(cb) { if (typeof cb === 'function') localeListeners.push(cb); },
            onStateSync: function(cb) { if (typeof cb === 'function') stateSyncListeners.push(cb); },
            onResizeAck: function(cb) { if (typeof cb === 'function') resizeAckListeners.push(cb); },
            onEvent: function(ev, cb) { if (typeof ev === 'string' && typeof cb === 'function') { if (!eventListeners.has(ev)) eventListeners.set(ev, []); eventListeners.get(ev).push(cb); } },
            on: function(ev, cb) { this.onEvent(ev, cb); },
            patchConfig: function(patch) { if (patch && typeof patch === 'object' && !Array.isArray(patch)) { reqSeq += 1; postToHost({ type: 'configPatch', requestId: reqSeq, baseRevision: revision, patch: Object.assign({}, patch) }); } },
            sendCommand: function(cmd, payload) { if (typeof cmd === 'string' && cmd.trim()) { reqSeq += 1; postToHost({ type: 'command', requestId: reqSeq, baseRevision: revision, command: cmd.trim(), payload: (payload && typeof payload === 'object') ? Object.assign({}, payload) : {} }); } },
            setCatState: function(patch) { if (patch && typeof patch === 'object') postToHost({ type: 'catState', state: patch }); },
            requestResize: function(info) { if (info && typeof info === 'object') postToHost({ type: 'resize', width: Number.isFinite(Number(info.width)) ? Math.round(Number(info.width)) : undefined, height: Number.isFinite(Number(info.height)) ? Math.round(Number(info.height)) : undefined }); },
            toast: function(msg) { var t = String(msg || '').trim().slice(0, 140); if (t) postToHost({ type: 'toast', message: t }); },
            getConfig: function() { return Object.assign({}, config); },
            getRuntime: function() { return runtime ? Object.assign({}, runtime) : null; },
            getRevision: function() { return revision; },
            getManifest: function() { return manifest; },
            getLocale: function() { return locale; },
            hasPermission: function(p) { return permissions.indexOf(p) !== -1; }
          };
          global.KuroPlugin = KuroPlugin;

          function signalReady() {
            if (readySent) return;
            readySent = true;
            postToHost({ type: 'ready', sdkVersion: KuroPlugin.version });
          }
          if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', signalReady, { once: true });
          else setTimeout(signalReady, 0);
        })(window);
        """
    }

    // MARK: - WKNavigationDelegate & WKUIDelegate (Strict Navigation Lock)

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction, decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        if navigationAction.navigationType == .other,
           let url = navigationAction.request.url,
           url.absoluteString == "about:blank" {
            decisionHandler(.allow)
            return
        }
        decisionHandler(.cancel)
    }

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration, for navigationAction: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        return nil
    }

    // MARK: - Inbound Message Handling

    fileprivate func handleScriptMessage(sessionId: String, body: Any) {
        guard let session = sessionsByToken[sessionId],
              let data = body as? [String: Any],
              (data["__kuroPlugin"] as? Int) == 1,
              (data["protocolVersion"] as? Int) == 1,
              (data["sessionId"] as? String) == sessionId,
              let msgType = data["type"] as? String else { return }

        let now = CACurrentMediaTime()
        if now - session.msgWindowStart > 1.0 {
            session.msgWindowStart = now
            session.msgCount = 0
        }
        session.msgCount += 1
        if session.msgCount > 120 { return }

        if msgType == "ready" {
            guard !session.isLive else { return }
            session.isLive = true
            let stageSize = containerView?.bounds.size ?? CGSize(width: 360, height: 320)
            let loc = (CatSettings.shared.appLanguage == .zh) ? "zh" : "en"
            var initMsg: [String: Any] = [
                "type": "init",
                "manifest": session.plugin.spec.manifest.rawJSON,
                "config": PluginManager.shared.configJSON(for: session.plugin),
                "revision": session.revision,
                "locale": loc,
                "permissions": session.plugin.spec.manifest.permissions,
                "skin": ["id": Self.workshopSkinId(for: currentSkinId), "name": currentSkinName],
                "stage": ["width": Int(stageSize.width), "height": Int(stageSize.height)]
            ]
            if let rt = session.pomodoro {
                initMsg["runtime"] = rt.toJSON()
            } else {
                initMsg["runtime"] = NSNull()
            }
            sendToSession(session, payload: initMsg)

            // Push initial authorized states
            if session.plugin.spec.manifest.hasPermission("events:capslock") {
                let caps = lastCapsOn ?? NSEvent.modifierFlags.contains(.capsLock)
                sendToSession(session, payload: [
                    "type": "event",
                    "event": "capsLock",
                    "payload": ["state": caps ? "on" : "off", "active": caps]
                ])
            }
            if session.plugin.spec.manifest.hasPermission("events:password-state") {
                sendToSession(session, payload: [
                    "type": "event",
                    "event": "passwordFocus",
                    "payload": ["active": lastPasswordFocused]
                ])
            }
            if wantsAppFocus(session.plugin.spec.manifest), let front = NSWorkspace.shared.frontmostApplication {
                sendAppFocus(to: session, app: front)
            }
            return
        }

        if msgType == "runtimeError" {
            NSLog("KuroCat plugin [%@] runtime error: %@", session.id, (data["message"] as? String) ?? "unknown")
            return
        }

        guard session.isLive else { return }

        if msgType == "catState" {
            guard session.plugin.spec.manifest.hasPermission("cat:visual-state"),
                  let patch = data["state"] as? [String: Any] else { return }
            if let op = PluginSpec.strictNumber(patch["opacity"]) {
                session.visualPatch.opacity = CGFloat(max(0.12, min(1.0, op)))
            }
            if let tm = PluginSpec.strictNumber(patch["transitionMs"]) {
                session.visualPatch.transitionMs = CGFloat(max(40, min(1200, tm)))
            }
            if let pc = PluginSpec.strictBool(patch["privacyCover"]) {
                session.visualPatch.privacyCover = pc
            }
            if let ps = patch["privacyStyle"] as? String {
                switch ps {
                case "paws": session.visualPatch.privacyStyle = 1
                case "peek": session.visualPatch.privacyStyle = 2
                case "closedEyes": session.visualPatch.privacyStyle = 3
                default: break
                }
            }
            if let ef = PluginSpec.strictNumber(patch["earFold"]) {
                session.visualPatch.earFold = CGFloat(max(0.0, min(1.0, ef)))
            }
            if let mood = patch["mood"] as? String {
                switch mood {
                case "normal": session.visualPatch.mood = 0
                case "focused": session.visualPatch.mood = 1
                case "happy": session.visualPatch.mood = 2
                case "excited": session.visualPatch.mood = 3
                default: break
                }
            }
            if PluginSpec.strictBool(patch["bounce"]) == true {
                physics?.triggerPluginBounce()
            }
            recomputeVisuals()
            return
        }

        if msgType == "configPatch" {
            guard let patch = data["patch"] as? [String: Any] else { return }
            if let updated = PluginManager.shared.patchConfig(id: session.id, patch: patch) {
                session.plugin.config = updated
                session.revision += 1
                if session.id == "pomodoro-timer" {
                    reconcilePomodoroConfig(session)
                }
                layoutSession(session)
                broadcastStateSync(session, source: "plugin", configChanged: true)
            }
            return
        }

        if msgType == "command" {
            guard let cmd = data["command"] as? String else { return }
            if session.id == "pomodoro-timer" {
                handlePomodoroCommand(session, command: cmd, payload: (data["payload"] as? [String: Any]) ?? [:])
            }
            return
        }

        if msgType == "resize" {
            guard session.plugin.spec.manifest.interactiveOverlay else {
                sendToSession(session, payload: ["type": "resizeAck", "accepted": false])
                return
            }
            if let w = PluginSpec.strictNumber(data["width"]) {
                session.widgetWidth = CGFloat(max(140, min(280, w)))
            }
            if let h = PluginSpec.strictNumber(data["height"]) {
                session.widgetHeight = CGFloat(max(96, min(340, h)))
            }
            layoutSession(session)
            sendToSession(session, payload: [
                "type": "resizeAck",
                "accepted": true,
                "width": Int(session.widgetWidth),
                "height": Int(session.widgetHeight)
            ])
            return
        }

        if msgType == "toast" {
            if let text = (data["message"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !text.isEmpty {
                showToast(String(text.prefix(120)))
            }
        }
    }

    // MARK: - Outbound Helpers

    private func sendToSession(_ session: PluginSession, payload: [String: Any]) {
        guard let wv = session.webView else { return }
        var full = payload
        full["__kuroHost"] = 1
        full["protocolVersion"] = 1
        full["sessionId"] = session.sessionId
        guard let data = try? JSONSerialization.data(withJSONObject: full, options: []),
              let json = String(data: data, encoding: .utf8) else { return }
        wv.evaluateJavaScript("window.__kuroHostReceive && window.__kuroHostReceive(\(json));", completionHandler: nil)
    }

    private func broadcastStateSync(_ session: PluginSession, source: String, configChanged: Bool) {
        guard session.isLive else { return }
        var msg: [String: Any] = [
            "type": "stateSync",
            "config": PluginManager.shared.configJSON(for: session.plugin),
            "revision": session.revision,
            "source": source,
            "configChanged": configChanged
        ]
        if let rt = session.pomodoro { msg["runtime"] = rt.toJSON() } else { msg["runtime"] = NSNull() }
        sendToSession(session, payload: msg)
    }

    private func dispatchEvent(_ eventName: String, permission: String, payload: [String: Any]) {
        for session in sessionsById.values where session.isLive {
            guard session.plugin.spec.manifest.hasPermission(permission) else { continue }
            sendToSession(session, payload: [
                "type": "event",
                "event": eventName,
                "payload": payload
            ])
        }
    }

    // MARK: - Desktop-Exclusive App Focus Event

    private func wantsAppFocus(_ manifest: PluginManifest) -> Bool {
        manifest.id == "app-focus-mood"
            || manifest.hasNativeCapability("os:active-window-process")
            || manifest.hasNativeCapability("os:frontmost-app-bundle-id")
    }

    private func updateAppObserverIfNeeded() {
        let needed = sessionsById.values.contains { wantsAppFocus($0.plugin.spec.manifest) }
        if needed && appObserver == nil {
            appObserver = NSWorkspace.shared.notificationCenter.addObserver(
                forName: NSWorkspace.didActivateApplicationNotification,
                object: nil,
                queue: .main
            ) { [weak self] note in
                guard let self = self,
                      let app = note.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication else { return }
                for session in self.sessionsById.values where session.isLive && self.wantsAppFocus(session.plugin.spec.manifest) {
                    self.sendAppFocus(to: session, app: app)
                }
            }
        } else if !needed, let obs = appObserver {
            NSWorkspace.shared.notificationCenter.removeObserver(obs)
            appObserver = nil
        }
    }

    private func sendAppFocus(to session: PluginSession, app: NSRunningApplication) {
        let appName = app.localizedName ?? app.bundleIdentifier ?? ""
        guard !appName.isEmpty else { return }
        let bundleId = app.bundleIdentifier ?? ""
        let cat = Self.classifyAppCategory(name: appName, bundleId: bundleId)
        sendToSession(session, payload: [
            "type": "event",
            "event": "appFocus",
            "payload": [
                "appName": appName,
                "bundleId": bundleId,
                "category": cat
            ]
        ])
    }

    private static func classifyAppCategory(name: String, bundleId: String) -> String {
        let s = (name + " " + bundleId).lowercased()
        for kw in ["xcode", "vscode", "visual studio", "cursor", "terminal", "iterm", "alacritty", "kitty", "zed", "clion", "pycharm", "intellij", "sublime", "warp"] {
            if s.contains(kw) { return "code" }
        }
        for kw in ["figma", "photoshop", "illustrator", "sketch", "blender", "pixelmator", "affinity", "procreate", "aseprite", "clip studio"] {
            if s.contains(kw) { return "design" }
        }
        for kw in ["music", "spotify", "netease", "qqmusic", "logic", "garageband", "ableton", "vlc", "iina"] {
            if s.contains(kw) { return "music" }
        }
        for kw in ["safari", "chrome", "firefox", "arc", "edge", "brave"] {
            if s.contains(kw) { return "browser" }
        }
        return "other"
    }

    // MARK: - Canonical Pomodoro Host Reducer

    private func pomodoroTargetMs(cfg: [String: PluginConfigValue], mode: String, phase: String) -> Double {
        if mode == "stopwatch" { return 0 }
        if mode == "countdown" {
            let m = max(1, min(720, cfg["countdownMinutes"]?.numberValue ?? 25))
            return m * 60_000
        }
        if phase == "break" {
            let m = max(1, min(120, cfg["breakMinutes"]?.numberValue ?? 5))
            return m * 60_000
        }
        let m = max(1, min(720, cfg["focusMinutes"]?.numberValue ?? 25))
        return m * 60_000
    }

    private func reconcilePomodoroConfig(_ session: PluginSession) {
        guard let rt = session.pomodoro else { return }
        let mode = session.plugin.config["mode"]?.stringValue ?? "pomodoro"
        if rt.mode != mode {
            rt.mode = mode
            rt.phase = "focus"
            rt.status = "idle"
            rt.deadlineMs = nil
            rt.startedAtMs = nil
            rt.accumulatedMs = 0
            rt.laps.removeAll()
            rt.completionHandled = false
            rt.celebrateUntilMs = 0
            let target = pomodoroTargetMs(cfg: session.plugin.config, mode: mode, phase: "focus")
            rt.durationMs = target
            rt.remainingMs = target
        } else if rt.status == "idle" || rt.status == "completed" {
            let target = pomodoroTargetMs(cfg: session.plugin.config, mode: mode, phase: rt.phase)
            rt.durationMs = target
            rt.remainingMs = target
            if rt.status == "completed" { rt.status = "idle"; rt.completionHandled = false }
        }
        applyPomodoroMood(session, nowMs: Date().timeIntervalSince1970 * 1000.0)
    }

    private func applyPomodoroMood(_ session: PluginSession, nowMs: Double) {
        guard let rt = session.pomodoro else { return }
        if rt.celebrateUntilMs > 0 && nowMs < rt.celebrateUntilMs {
            session.visualPatch.mood = 2 // happy
        } else if rt.status == "running" && (rt.mode == "countdown" || (rt.mode == "pomodoro" && rt.phase == "focus")) {
            session.visualPatch.mood = 1 // focused
        } else {
            session.visualPatch.mood = 0 // normal
        }
        recomputeVisuals()
    }

    private func settlePomodoro(_ session: PluginSession, nowMs: Double, allowNotify: Bool) -> Bool {
        guard let rt = session.pomodoro else { return false }
        var changed = false
        if rt.celebrateUntilMs > 0 && nowMs >= rt.celebrateUntilMs {
            rt.celebrateUntilMs = 0
            applyPomodoroMood(session, nowMs: nowMs)
            changed = true
        }
        guard rt.status == "running", rt.mode != "stopwatch" else { return changed }
        if rt.deadlineMs == nil {
            rt.deadlineMs = nowMs + max(0, rt.remainingMs)
            changed = true
        }
        let rem = (rt.deadlineMs ?? nowMs) - nowMs
        if rem > 0 {
            rt.remainingMs = rem
            return changed
        }
        if rt.mode == "countdown" {
            if !rt.completionHandled {
                rt.remainingMs = 0
                rt.deadlineMs = nil
                rt.status = "completed"
                rt.completionHandled = true
                rt.cycleId += 1
                rt.celebrateUntilMs = nowMs + 5000
                physics?.triggerPluginBounce()
                applyPomodoroMood(session, nowMs: nowMs)
                if allowNotify {
                    showToast(L("倒计时完成啦！和小猫休息一下吧", "Countdown finished! Take a breather.", "Таймер завершён! Время отдохнуть."))
                }
                changed = true
            }
            return changed
        }
        // Pomodoro rollover
        let focusMs = pomodoroTargetMs(cfg: session.plugin.config, mode: "pomodoro", phase: "focus")
        let breakMs = pomodoroTargetMs(cfg: session.plugin.config, mode: "pomodoro", phase: "break")
        var cursor = rt.deadlineMs ?? nowMs
        var lastCompleted = rt.phase
        var guardCount = 0
        while cursor <= nowMs && guardCount < 400 {
            lastCompleted = rt.phase
            rt.phase = (rt.phase == "focus") ? "break" : "focus"
            let nextDur = (rt.phase == "break") ? breakMs : focusMs
            rt.durationMs = nextDur
            cursor += nextDur
            rt.cycleId += 1
            guardCount += 1
        }
        if cursor <= nowMs {
            let nextDur = (rt.phase == "break") ? breakMs : focusMs
            rt.durationMs = nextDur
            cursor = nowMs + nextDur
        }
        rt.deadlineMs = cursor
        rt.remainingMs = max(0, cursor - nowMs)
        rt.completionHandled = false
        rt.celebrateUntilMs = nowMs + 5000
        physics?.triggerPluginBounce()
        applyPomodoroMood(session, nowMs: nowMs)
        if allowNotify {
            showToast(lastCompleted == "focus"
                ? L("专注完成！进入小憩休息阶段", "Focus complete! Starting short break.", "Фокус завершён! Начинаем перерыв.")
                : L("休息结束，开始新一轮专注吧", "Break over! Starting next focus session.", "Перерыв окончен! Начинаем фокус."))
        }
        return true
    }

    private func handlePomodoroCommand(_ session: PluginSession, command: String, payload: [String: Any]) {
        guard let rt = session.pomodoro else { return }
        let nowMs = Date().timeIntervalSince1970 * 1000.0
        _ = settlePomodoro(session, nowMs: nowMs, allowNotify: false)
        switch command {
        case "start":
            if rt.status == "running" { return }
            if rt.mode == "stopwatch" {
                rt.startedAtMs = nowMs
                rt.status = "running"
            } else {
                if rt.status == "completed" || rt.remainingMs <= 0 {
                    let target = pomodoroTargetMs(cfg: session.plugin.config, mode: rt.mode, phase: rt.phase)
                    rt.durationMs = target
                    rt.remainingMs = target
                }
                rt.deadlineMs = nowMs + rt.remainingMs
                rt.status = "running"
                rt.completionHandled = false
            }
            ensurePomodoroTimer()
        case "pause":
            guard rt.status == "running" else { return }
            if rt.mode == "stopwatch" {
                if let st = rt.startedAtMs { rt.accumulatedMs += max(0, nowMs - st) }
                rt.startedAtMs = nil
            } else {
                if let dl = rt.deadlineMs { rt.remainingMs = max(0, dl - nowMs) }
                rt.deadlineMs = nil
            }
            rt.status = "paused"
            rt.celebrateUntilMs = 0
        case "restart":
            let target = pomodoroTargetMs(cfg: session.plugin.config, mode: rt.mode, phase: rt.phase)
            rt.durationMs = target
            rt.remainingMs = target
            rt.deadlineMs = nowMs + target
            rt.status = "running"
            rt.completionHandled = false
            rt.celebrateUntilMs = 0
            ensurePomodoroTimer()
        case "reset":
            rt.status = "idle"
            rt.deadlineMs = nil
            rt.startedAtMs = nil
            rt.completionHandled = false
            rt.celebrateUntilMs = 0
            if rt.mode == "stopwatch" {
                rt.accumulatedMs = 0
                rt.laps.removeAll()
            } else {
                rt.phase = "focus"
                let target = pomodoroTargetMs(cfg: session.plugin.config, mode: rt.mode, phase: "focus")
                rt.durationMs = target
                rt.remainingMs = target
            }
        case "addTime":
            guard rt.mode != "stopwatch" else { return }
            let delta = max(1, min(60, Int((PluginSpec.strictNumber(payload["deltaMinutes"]) ?? 1).rounded())))
            let maxMs: Double = (rt.mode == "pomodoro" && rt.phase == "break") ? 120 * 60_000 : 720 * 60_000
            let addMs = Double(delta) * 60_000
            let curRem = (rt.status == "running" && rt.deadlineMs != nil) ? max(0, rt.deadlineMs! - nowMs) : rt.remainingMs
            rt.remainingMs = min(maxMs, curRem + addMs)
            rt.durationMs = min(maxMs, max(rt.durationMs, rt.remainingMs))
            if rt.status == "running" { rt.deadlineMs = nowMs + rt.remainingMs }
            if rt.status == "completed" { rt.status = "paused"; rt.completionHandled = false }
        case "skipPhase":
            guard rt.mode == "pomodoro" else { return }
            rt.phase = (rt.phase == "focus") ? "break" : "focus"
            let target = pomodoroTargetMs(cfg: session.plugin.config, mode: "pomodoro", phase: rt.phase)
            rt.durationMs = target
            rt.remainingMs = target
            rt.deadlineMs = (rt.status == "running") ? (nowMs + target) : nil
            rt.celebrateUntilMs = 0
        case "lap":
            guard rt.mode == "stopwatch", rt.status == "running" else { return }
            let total = rt.accumulatedMs + max(0, nowMs - (rt.startedAtMs ?? nowMs))
            rt.laps.append(total)
            if rt.laps.count > 50 { rt.laps.removeFirst() }
        default:
            return
        }
        applyPomodoroMood(session, nowMs: nowMs)
        session.revision += 1
        broadcastStateSync(session, source: "command", configChanged: false)
    }

    private func ensurePomodoroTimer() {
        guard pomoTimer == nil else { return }
        pomoTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            guard let self = self, let session = self.sessionsById["pomodoro-timer"] else { return }
            guard session.isLive else { return }
            if self.settlePomodoro(session, nowMs: Date().timeIntervalSince1970 * 1000.0, allowNotify: true) {
                session.revision += 1
                self.broadcastStateSync(session, source: "tick", configChanged: false)
            }
        }
    }

    // MARK: - Aggregated Cat Visual State Arbitration

    private func recomputeVisuals() {
        guard let physics = physics else { return }
        var minOpacity: CGFloat = 1.0
        var transMs: CGFloat = 220.0
        var privacyCover = false
        var privacyStyle = 0
        var maxEarFold: CGFloat = 0.0
        var bestMood = 0
        let moodPrio: (Int) -> Int = { m in
            switch m {
            case 2: return 3 // happy
            case 3: return 2 // excited
            case 1: return 1 // focused
            default: return 0
            }
        }

        for session in sessionsById.values where session.isLive {
            let vp = session.visualPatch
            if let op = vp.opacity, op < minOpacity {
                minOpacity = op
                if let tm = vp.transitionMs { transMs = tm }
            }
            if vp.privacyCover == true {
                privacyCover = true
                if let ps = vp.privacyStyle { privacyStyle = ps }
                else if privacyStyle == 0 { privacyStyle = 1 }
            }
            if let ef = vp.earFold, ef > maxEarFold {
                maxEarFold = ef
            }
            if let m = vp.mood, moodPrio(m) > moodPrio(bestMood) {
                bestMood = m
            }
        }

        physics.pluginOpacityTarget = minOpacity
        physics.pluginOpacityTransitionMs = transMs
        physics.pluginPrivacyCover = privacyCover
        physics.pluginPrivacyStyle = privacyCover ? privacyStyle : 0
        physics.pluginEarFold = maxEarFold
        physics.pluginMood = bestMood
    }

    // MARK: - Lightweight Toast Pill

    private func showToast(_ text: String) {
        guard let container = containerView else { return }
        let label: NSTextField
        if let existing = toastLabel {
            label = existing
        } else {
            let lbl = NSTextField(labelWithString: "")
            lbl.font = .systemFont(ofSize: 11.5, weight: .semibold)
            lbl.textColor = .white
            lbl.alignment = .center
            lbl.wantsLayer = true
            lbl.layer?.backgroundColor = NSColor(calibratedWhite: 0.09, alpha: 0.86).cgColor
            lbl.layer?.cornerRadius = 12
            lbl.layer?.masksToBounds = true
            container.addSubview(lbl)
            toastLabel = lbl
            label = lbl
        }
        label.stringValue = "  \(text)  "
        label.isHidden = false
        relayoutOverlays()

        toastHideWork?.cancel()
        let work = DispatchWorkItem { [weak self] in
            self?.toastLabel?.isHidden = true
        }
        toastHideWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.6, execute: work)
    }
}
