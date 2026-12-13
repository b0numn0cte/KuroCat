import AppKit

/// The Statistics panel: day streak, today's keystrokes, best typing speed and a chart of the last
/// seven days. Everything shown is stored on this computer only, as daily counters.
final class StatsWindowController: NSWindowController, NSWindowDelegate {
    /// Called when the panel is closed, so the app can forget the controller.
    var onClosed: (() -> Void)?

    init(history: KuroStats.History, todayKeys: Int) {
        let panel = StatsPanelView(history: history, todayKeys: todayKeys)
        let window = NSWindow(
            contentRect: NSRect(origin: .zero, size: StatsPanelView.panelSize),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        window.title = L("KuroCat 统计", "KuroCat Statistics", "Статистика KuroCat")
        window.isReleasedWhenClosed = false
        window.level = .floating
        window.collectionBehavior = [.fullScreenAuxiliary]
        super.init(window: window)
        window.contentView = panel
        window.delegate = self
        window.center()
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func refresh(history: KuroStats.History, todayKeys: Int) {
        (window?.contentView as? StatsPanelView)?.update(history: history, todayKeys: todayKeys)
    }

    func windowWillClose(_ notification: Notification) {
        onClosed?()
    }
}

final class StatsPanelView: NSView {
    static let panelSize = NSSize(width: 440, height: 340)

    private var history = KuroStats.History()
    private var todayKeys = 0

    private let inkColor = NSColor(calibratedRed: 0.13, green: 0.13, blue: 0.15, alpha: 1)
    private let softColor = NSColor(calibratedRed: 0.50, green: 0.50, blue: 0.56, alpha: 1)
    private let borderColor = NSColor(calibratedRed: 0.86, green: 0.86, blue: 0.90, alpha: 1)
    private let pastBarColor = NSColor(calibratedRed: 0.74, green: 0.74, blue: 0.78, alpha: 1)

    init(history: KuroStats.History, todayKeys: Int) {
        self.history = history
        self.todayKeys = todayKeys
        super.init(frame: NSRect(origin: .zero, size: Self.panelSize))
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    /// Top-left origin, like the layout numbers below.
    override var isFlipped: Bool { true }

    func update(history: KuroStats.History, todayKeys: Int) {
        self.history = history
        self.todayKeys = todayKeys
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        NSColor(calibratedRed: 0.984, green: 0.984, blue: 0.992, alpha: 1).setFill()
        bounds.fill()

        let language = CatSettings.shared.appLanguage

        func label(_ zh: String, _ en: String, _ ru: String) -> String { L(zh, en, ru) }

        // Draws one line of text, centred vertically on `cy` and either on `cx` or starting at `left`.
        func text(_ string: String, _ cx: CGFloat?, _ left: CGFloat, _ cy: CGFloat, _ size: CGFloat, _ bold: Bool, _ color: NSColor) {
            let attrs: [NSAttributedString.Key: Any] = [
                .font: bold ? NSFont.boldSystemFont(ofSize: size) : NSFont.systemFont(ofSize: size),
                .foregroundColor: color,
            ]
            let extent = (string as NSString).size(withAttributes: attrs)
            let x: CGFloat
            if let center = cx {
                x = center - extent.width * 0.5
            } else {
                x = left
            }
            (string as NSString).draw(at: NSPoint(x: x, y: cy - extent.height * 0.5), withAttributes: attrs)
        }
        func card(_ rect: NSRect) {
            let path = NSBezierPath(roundedRect: rect, xRadius: 8, yRadius: 8)
            NSColor.white.setFill()
            path.fill()
            borderColor.setStroke()
            path.lineWidth = 1
            path.stroke()
        }

        let today = AppDelegate.currentYmdLocal
        let days = history.lastDays(7, today: today)
        let streak = history.streak(today)
        let todayRow = history.find(today)
        let shownTodayKeys = max(todayKeys, todayRow?.keys ?? 0)
        let bestKpm = history.bestKpm()

        text(label("统计", "Statistics", "Статистика"), nil, 24, 32, 18, true, inkColor)

        // Three numbers: the day streak, today's keystrokes and the best typing speed.
        let numbers = [streak, shownTodayKeys, bestKpm]
        let captions = [
            label("天连续", "day streak", "дней подряд"),
            label("今天击键", "keys today", "нажатий сегодня"),
            label("最高语速 (KPM)", "best speed (KPM)", "лучший темп (KPM)"),
        ]
        for index in 0..<3 {
            let x = 24 + 136 * CGFloat(index)
            let cardRect = NSRect(x: x, y: 56, width: 120, height: 62)
            card(cardRect)
            text(String(numbers[index]), x + 60, 0, 56 + 22, 20, true, inkColor)
            text(captions[index], x + 60, 0, 56 + 46, 10, false, softColor)
        }

        text(label("最近 7 天（击键数）", "Last 7 days (keystrokes)", "Последние 7 дней (нажатий)"),
             nil, 24, 137, 13, false, inkColor)

        // One bar per day, today's in the accent colour. A day without a row keeps its date and
        // shows a flat bar, so the seven days always line up with the calendar.
        let weekdayNames: [AppLanguage: [String]] = [
            .zh: ["日", "一", "二", "三", "四", "五", "六"],
            .en: ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"],
            .ru: ["Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"],
        ]
        let chartLeft: CGFloat = 24
        let chartRight: CGFloat = 416
        let chartBase: CGFloat = 272
        let chartTop: CGFloat = 170
        let maxKeys = max(1, days.map(\.keys).max() ?? 1)
        let column = (chartRight - chartLeft) / 7
        borderColor.setStroke()
        let baseline = NSBezierPath()
        baseline.move(to: NSPoint(x: chartLeft, y: chartBase + 0.5))
        baseline.line(to: NSPoint(x: chartRight, y: chartBase + 0.5))
        baseline.lineWidth = 1
        baseline.stroke()
        for (index, day) in days.enumerated() {
            let isToday = day.ymd == today
            let center = chartLeft + column * (CGFloat(index) + 0.5)
            let barWidth = min(34, column - 12)
            let barHeight = max(3, (chartBase - chartTop) * CGFloat(day.keys) / CGFloat(maxKeys))
            let top = chartBase - barHeight
            (isToday ? inkColor : pastBarColor).setFill()
            NSBezierPath(roundedRect: NSRect(x: center - barWidth * 0.5, y: top, width: barWidth, height: barHeight),
                         xRadius: min(4, barHeight * 0.5), yRadius: min(4, barHeight * 0.5)).fill()
            text(String(day.keys), center, 0, top - 12, 10, false, isToday ? inkColor : softColor)
            let y = day.ymd / 10000, m = (day.ymd / 100) % 100, d = day.ymd % 100
            let dayOfWeek = ((KuroStats.daysFromCivil(y, m, d) % 7) + 11) % 7 // 1970-01-01 was a Thursday
            let name = isToday ? label("今天", "Today", "Сегодня") : (weekdayNames[language] ?? weekdayNames[.en]!)[dayOfWeek]
            text(name, center, 0, chartBase + 16, 10, false, isToday ? inkColor : softColor)
        }

        // Footnote, wrapped inside its box.
        let paragraph = NSMutableParagraphStyle()
        paragraph.lineBreakMode = .byWordWrapping
        let noteAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 11),
            .foregroundColor: softColor,
            .paragraphStyle: paragraph,
        ]
        let note = label(
            "只在本机保存每日计数（击键、摸猫、最高语速），不会记录你按了哪些键。",
            "Only daily totals are kept on this computer (keys, pets, best speed). Which keys you typed is never recorded.",
            "На этом компьютере хранятся только дневные счётчики (нажатия, поглаживания, лучший темп). Какие клавиши вы нажимали — не записывается."
        )
        (note as NSString).draw(
            with: NSRect(x: 24, y: 296, width: 392, height: 38),
            options: [.usesLineFragmentOrigin, .usesFontLeading],
            attributes: noteAttrs
        )
    }
}
