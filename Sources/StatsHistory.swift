import Foundation

/// Local-only typing history for the Statistics panel: the Swift twin of `shared/StatsHistory.hpp`
/// with the same text format.
///
/// Only three counters are kept per day (keystrokes, petting sessions, fastest keystrokes per
/// minute). Which keys were typed is never recorded anywhere.
enum KuroStats {

    struct Day: Equatable {
        /// YYYYMMDD, local time.
        var ymd = 0
        var keys = 0
        var pets = 0
        /// Fastest keystrokes per minute.
        var bestKpm = 0
    }

    /// Days since 1970-01-01 for a proleptic Gregorian date.
    static func daysFromCivil(_ year: Int, _ month: Int, _ day: Int) -> Int {
        let y = month <= 2 ? year - 1 : year
        let era = (y >= 0 ? y : y - 399) / 400
        let yoe = y - era * 400 // [0, 399]
        let doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1
        let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy // [0, 146096]
        return era * 146097 + doe - 719468
    }

    static func civilFromDays(_ z0: Int) -> (year: Int, month: Int, day: Int) {
        let z = z0 + 719468
        let era = (z >= 0 ? z : z - 146096) / 146097
        let doe = z - era * 146097 // [0, 146096]
        let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365
        let year = yoe + era * 400
        let doy = doe - (365 * yoe + yoe / 4 - yoe / 100) // [0, 365]
        let mp = (5 * doy + 2) / 153 // [0, 11]
        let day = doy - (153 * mp + 2) / 5 + 1 // [1, 31]
        let month = mp + (mp < 10 ? 3 : -9) // [1, 12]
        return (year + (month <= 2 ? 1 : 0), month, day)
    }

    static func isValidYmd(_ ymd: Int) -> Bool { ymd >= 19000101 && ymd <= 21991231 }

    static func addDays(_ ymd: Int, _ delta: Int) -> Int {
        guard isValidYmd(ymd) else { return ymd }
        let y = ymd / 10000, mo = (ymd / 100) % 100, d = ymd % 100
        guard mo >= 1, mo <= 12, d >= 1, d <= 31 else { return ymd }
        let date = civilFromDays(daysFromCivil(y, mo, d) + delta)
        return date.year * 10000 + date.month * 100 + date.day
    }

    struct History {
        /// Entries are kept oldest first, at most this many days.
        static let maxDays = 62
        /// A day counts towards the streak from this many keystrokes on.
        static let activeDayKeys = 1000

        private var days: [Day] = []

        var count: Int { days.count }

        func at(_ index: Int) -> Day { days[index] }

        func find(_ ymd: Int) -> Day? { days.first { $0.ymd == ymd } }

        /// Text form, oldest first: "YYYYMMDD:keys:pets:kpm;YYYYMMDD:keys:pets:kpm".
        /// Anything malformed is skipped, so a damaged value only loses history.
        mutating func parse(_ text: String?) {
            days.removeAll()
            guard let src = text, !src.isEmpty else { return }
            for raw in src.split(separator: ";", omittingEmptySubsequences: false) {
                let item = String(raw)
                let scalars = Array(item.unicodeScalars)
                guard scalars.count >= 11 else { continue }
                guard scalars.prefix(8).allSatisfy({ $0.value >= 48 && $0.value <= 57 }) else { continue }
                guard let ymd = Int(String(item.prefix(8))), KuroStats.isValidYmd(ymd) else { continue }
                let mo = (ymd / 100) % 100, d = ymd % 100
                guard mo >= 1, mo <= 12, d >= 1, d <= 31 else { continue }
                var day = Day()
                day.ymd = ymd
                day.keys = readField(scalars, 1)
                day.pets = readField(scalars, 2)
                day.bestKpm = readField(scalars, 3)
                insert(day)
            }
        }

        func encode() -> String {
            days.map { String(format: "%08d:%d:%d:%d", $0.ymd, $0.keys, $0.pets, $0.bestKpm) }.joined(separator: ";")
        }

        /// Makes sure today has an entry and updates it. Entries dated after today are dropped
        /// (the clock was set back).
        mutating func updateToday(_ ymd: Int, _ update: (inout Day) -> Void) {
            while let last = days.last, last.ymd > ymd { days.removeLast() }
            if let index = days.indices.last, days[index].ymd == ymd {
                update(&days[index])
                return
            }
            if days.count >= Self.maxDays { days.removeFirst() }
            var day = Day()
            day.ymd = ymd
            days.append(day)
            update(&days[days.count - 1])
        }

        /// The `n` days ending at `today`, oldest first. Days without an entry stay zeroed but
        /// keep their date.
        func lastDays(_ n: Int, today: Int) -> [Day] {
            (0..<n).map { i in
                let date = KuroStats.addDays(today, i - (n - 1))
                return find(date) ?? Day(ymd: date)
            }
        }

        /// Consecutive active days ending today. A today that is still below the active threshold
        /// does not break a streak started on earlier days.
        func streak(_ today: Int) -> Int {
            var cursor = isActive(today) ? today : KuroStats.addDays(today, -1)
            var run = 0
            while isActive(cursor) {
                run += 1
                cursor = KuroStats.addDays(cursor, -1)
            }
            return run
        }

        func isActive(_ ymd: Int) -> Bool {
            guard let day = find(ymd) else { return false }
            return day.keys >= Self.activeDayKeys
        }

        func bestKpm() -> Int { days.map(\.bestKpm).max() ?? 0 }

        func totalKeys() -> Int { days.map(\.keys).reduce(0, +) }

        /// Zero-based field of "ymd:keys:pets:kpm"; anything but digits makes the field 0.
        private func readField(_ scalars: [Unicode.Scalar], _ field: Int) -> Int {
            var pos = 0
            for _ in 0..<field {
                var found: Int?
                for i in pos..<scalars.count where scalars[i] == ":" {
                    found = i
                    break
                }
                guard let colon = found else { return 0 }
                pos = colon + 1
            }
            var end = scalars.count
            for i in pos..<scalars.count where scalars[i] == ":" {
                end = i
                break
            }
            var value = 0
            for i in pos..<end {
                let c = Int(scalars[i].value)
                guard c >= 48, c <= 57 else { return 0 }
                if value > 100000000 { return 0 }
                value = value * 10 + (c - 48)
            }
            return value
        }

        /// Keeps the days sorted by date; a repeated date keeps the later entry.
        private mutating func insert(_ day: Day) {
            if let index = days.firstIndex(where: { $0.ymd == day.ymd }) {
                days[index] = day
                return
            }
            guard days.count < Self.maxDays else { return }
            let at = days.firstIndex(where: { $0.ymd > day.ymd }) ?? days.count
            days.insert(day, at: at)
        }
    }
}
