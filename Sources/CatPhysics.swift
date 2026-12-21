import Foundation
import CoreGraphics
import AppKit

// MARK: - Companion routine

/// KuroCat companion routine: the Swift twin of `shared/CompanionRoutine.hpp`, with the same numbers
/// (pinned by `tests/companion-routine`). It keeps the cat alive between input events:
///
/// - bedtime presets, so the cat gets sleepy much sooner at night
/// - a short startle when new input wakes a dozing cat
/// - idle fidgets: looks around, ear flicks, sniffs, tail curls and paw grooming
/// - a reminder after long uninterrupted typing
/// - the red-dot toy the cat chases and pounces on
enum Companion {

    /// Small deterministic generator, so a scripted seed replays exactly the same routine.
    struct Rng {
        private var s: UInt32

        init(seed: UInt32 = 0x6D2B79F5) {
            s = seed != 0 ? seed : 1
        }

        mutating func next() -> UInt32 {
            s ^= s << 13
            s ^= s >> 17
            s ^= s << 5
            return s
        }

        /// Uniform in [0, 1).
        mutating func unit() -> CGFloat { CGFloat(next() & 0x00FF_FFFF) * (1.0 / 16777216.0) }

        mutating func range(_ lo: CGFloat, _ hi: CGFloat) -> CGFloat { lo + (hi - lo) * unit() }

        /// Uniform integer in [0, n).
        mutating func below(_ n: Int) -> Int { n > 0 ? Int(next() % UInt32(n)) : 0 }
    }

    // MARK: - Night schedule

    /// Bedtime preset: 0 = off, 1 = 21:00-07:00, 2 = 22:00-08:00, 3 = 23:00-09:00,
    /// 4 = 00:00-08:00, 5 = 01:00-10:00.
    static func clampNightMode(_ mode: Int) -> Int { min(5, max(0, mode)) }

    private static let nightWindows = [[21, 7], [21, 7], [22, 8], [23, 9], [0, 8], [1, 10]]

    /// `hour` is local wall-clock time (0...23; other values wrap).
    static func isNightHour(_ mode: Int, _ hour: Int) -> Bool {
        if mode <= 0 { return false }
        let window = nightWindows[clampNightMode(mode)]
        let h = ((hour % 24) + 24) % 24
        let start = window[0], end = window[1]
        return start <= end ? (h >= start && h < end) : (h >= start || h < end)
    }

    struct SleepThresholds {
        /// Idle seconds before the yawn.
        var yawnAfter: CGFloat
        /// Idle seconds when sleepiness starts rising.
        var sleepAfter: CGFloat
        /// Idle seconds from the first drowsiness to a full nap.
        var sleepRamp: CGFloat
    }

    /// Daytime keeps the classic 42 s yawn / 45-80 s nap. At night the cat settles down quickly.
    static func sleepThresholds(night: Bool) -> SleepThresholds {
        if night {
            return SleepThresholds(yawnAfter: 10, sleepAfter: 12, sleepRamp: 12)
        }
        return SleepThresholds(yawnAfter: 42, sleepAfter: 45, sleepRamp: 35)
    }

    // MARK: - Wake startle

    struct WakeStartle {
        private var armed = false
        /// 1 right after the startle, easing to 0 over 0.75 s.
        private(set) var amount: CGFloat = 0

        /// Call only on a frame with new input (key, mouse move, pet or gamepad button).
        /// Returns true once, when that input disturbs a dozing cat.
        mutating func onActivity(sleepiness: CGFloat) -> Bool {
            guard armed, sleepiness >= 0.35 else { return false }
            armed = false
            amount = 1
            return true
        }

        mutating func step(dt: CGFloat, sleepiness: CGFloat) {
            if sleepiness > 0.50 {
                armed = true
            } else if sleepiness < 0.30 {
                armed = false
            }
            amount = max(0, amount - dt / 0.75)
        }
    }

    // MARK: - Idle fidgets

    // New kinds go at the end: the raw values are the ordinals of FidgetKind in shared/CompanionRoutine.hpp.
    enum FidgetKind: UInt8 {
        case none = 0, lookAround, earFlicks, sniff, tailCurl, groom, wash, earScratch
    }

    struct IdleFidgets {
        static let firstMin: CGFloat = 5
        static let firstMax: CGFloat = 9
        static let gapMin: CGFloat = 5
        static let gapMax: CGFloat = 11
        static let lastStart: CGFloat = 34
        /// A fidget chosen at random is never one of the last this many played, so that the order
        /// of the fidgets does not repeat itself and cannot be learnt.
        static let noRepeat = 3
        /// How often the active paw moves while washing / scratching, in strokes per second.
        static let washRate: CGFloat = 3
        static let scratchRate: CGFloat = 7

        private(set) var kind: FidgetKind = .none

        /// 0...1 strength of the running fidget.
        var weight: CGFloat = 0
        /// Scripted look target in the head yaw / pitch range.
        var gazeX: CGFloat = 0
        var gazeY: CGFloat = 0
        /// How much of the scripted target replaces the cursor look.
        var gazeBlend: CGFloat = 0
        /// Added to the head pitch.
        var nod: CGFloat = 0
        /// Added to the ear spring velocity this frame.
        var earImpulse: CGFloat = 0
        /// -1...1 slow tail curl.
        var tailCurl: CGFloat = 0
        /// Groom: the left paw goes up to the chin.
        var pawRaised = false
        /// Wash / ear scratch: one paw leaves the keyboard and travels to the head.
        /// 0...1 blend between the paw's resting spot and the head.
        var pawLift: CGFloat = 0
        /// Which paw: -1 = left, 1 = right (the wash alternates them).
        var pawSide: CGFloat = -1
        /// Where it rubs, in canvas pixels from the head centre.
        var pawX: CGFloat = 0
        var pawY: CGFloat = 0
        /// The paw is up at the head: draw the foreleg in front of the face.
        var pawOverFace = false
        /// 0...1 eyes shut while washing.
        var eyeClose: CGFloat = 0
        /// -1...1 added to the head tilt.
        var headRoll: CGFloat = 0
        /// 0...1 ears fold back a little while the cat is scratched.
        var earFold: CGFloat = 0

        /// The first fidget comes after 5-9 s without input, then the next one 5-11 s after the one
        /// before ended, so a pause holds a few fidgets and not a chain of them. Nothing new
        /// starts after 34 s, when the yawn takes over.
        ///
        /// - `allowed`: false while the cat is typing, being petted, dragged, hunting, angry, dizzy,
        ///   listening to music or already drowsy.
        /// - `allowGroom`: false for skins whose paws are drawn by a separate rig.
        ///
        /// Returns true while a fidget is running.
        @discardableResult
        mutating func step(dt: CGFloat, idleSec: CGFloat, allowed: Bool, allowGroom: Bool, rng: inout Rng) -> Bool {
            if kind != .none {
                if !allowed || idleSec < 3 {
                    // Interrupted: fade out at once and let a later idle period start fresh.
                    envelope = max(0, envelope - dt * 10)
                    if envelope <= 0 { reset() }
                } else {
                    time += dt
                    runPhase()
                    if time >= duration {
                        // Over: the next fidget of this idle period comes after a pause.
                        nextStart = idleSec + rng.range(Self.gapMin, Self.gapMax)
                        reset()
                    }
                }
            } else if idleSec < 3 {
                nextStart = rng.range(Self.firstMin, Self.firstMax)
            } else if allowed && idleSec >= nextStart && idleSec <= Self.lastStart {
                begin(rng: &rng, allowGroom: allowGroom)
            }
            return kind != .none
        }

        private static func smooth(_ t: CGFloat) -> CGFloat {
            let u = min(1, max(0, t))
            return u * u * (3 - 2 * u)
        }

        private static func fract(_ v: CGFloat) -> CGFloat { v - CGFloat(Int(v)) }

        private mutating func reset() {
            kind = .none
            weight = 0
            envelope = 0
            gazeX = 0
            gazeY = 0
            gazeBlend = 0
            nod = 0
            earImpulse = 0
            tailCurl = 0
            pawRaised = false
            pawLift = 0
            pawSide = -1
            pawX = 0
            pawY = 0
            pawOverFace = false
            eyeClose = 0
            headRoll = 0
            earFold = 0
        }

        private mutating func begin(rng: inout Rng, allowGroom: Bool) {
            let index = pickRandom(rng: &rng, allowGroom: allowGroom)
            for i in stride(from: Self.noRepeat - 1, through: 1, by: -1) { recent[i] = recent[i - 1] }
            recent[0] = index
            kind = FidgetKind(rawValue: UInt8(index + 1)) ?? .none
            time = 0
            stepsDone = 0
            side = rng.unit() < 0.5 ? -1 : 1
            switch kind {
            case .lookAround:
                duration = rng.range(2.2, 3.2)
                waypoints = 2 + rng.below(2)
                stepDuration = duration / CGFloat(waypoints)
            case .earFlicks:
                duration = 1.0
            case .sniff:
                duration = 0.9
            case .tailCurl:
                duration = rng.range(1.6, 2.2)
            case .groom:
                duration = rng.range(2.4, 3.2)
            case .wash:
                duration = rng.range(3.2, 4.4)
            case .earScratch:
                duration = rng.range(1.8, 2.6)
            case .none:
                duration = 1.0
            }
            runPhase()  // the outputs are valid from the very first frame
        }

        private mutating func runPhase() {
            let fadeIn = min(time / 0.30, 1)
            let fadeOut = min((duration - time) / 0.40, 1)
            envelope = Self.smooth(fadeIn) * Self.smooth(fadeOut)
            weight = envelope
            earImpulse = 0

            switch kind {
            case .lookAround:
                // A new point to inspect every step, alternating sides.
                let step = min(Int(time / stepDuration), waypoints - 1)
                if step != stepsDone {
                    stepsDone = step
                    let flip: CGFloat = step % 2 == 0 ? side : -side
                    pendingYaw = flip * (0.50 + 0.40 * Self.fract(CGFloat(step) * 0.618 + 0.21))
                    pendingPitch = -0.30 + 0.80 * Self.fract(CGFloat(step) * 0.382 + 0.57)
                }
                gazeX = pendingYaw
                gazeY = pendingPitch
                gazeBlend = envelope * 0.92
            case .earFlicks:
                // Three flicks, alternating ears.
                let at: [CGFloat] = [0, 0.22, 0.50]
                let due = (time >= at[0] ? 1 : 0) + (time >= at[1] ? 1 : 0) + (time >= at[2] ? 1 : 0)
                if due != stepsDone {
                    stepsDone = due
                    earImpulse = (due % 2 == 1 ? side : -side) * 8.0
                }
            case .sniff:
                nod = sin(time * 40.8) * 0.11 * envelope
            case .tailCurl:
                tailCurl = side * envelope
            case .groom:
                gazeX = -0.22
                gazeY = 0.88
                gazeBlend = envelope
                nod = sin(time * 25.1) * 0.13 * envelope
                pawRaised = envelope > 0.45
            case .wash:
                // One stroke sweeps from the cheek up past the shut eye; after two strokes
                // the other paw takes over, the way cats wash.
                let strokes = time * Self.washRate
                let stroke = Int(strokes)
                pawSide = ((stroke / 2) % 2 == 0) ? side : -side
                let up = 0.5 - 0.5 * cos(Self.fract(strokes) * 2 * CGFloat.pi)  // 0 at the cheek, 1 by the eye
                pawX = pawSide * (23 - 5 * up)
                pawY = 21 - 25 * up
                pawLift = weight
                pawOverFace = true
                eyeClose = weight
                gazeX = pawSide * 0.30
                gazeY = 0.55
                gazeBlend = weight
                nod = sin(strokes * 2 * CGFloat.pi) * 0.05 * weight
                headRoll = pawSide * 0.10 * weight
            case .earScratch:
                // Fast scratching beside the ear on one side; the ears flutter along.
                let cycles = time * Self.scratchRate
                let wave = sin(cycles * 2 * CGFloat.pi)
                pawSide = side
                pawX = side * (41 + 1.5 * wave)
                pawY = -14 + 4 * wave  // at the base of the ear, raking up and down
                pawLift = weight
                pawOverFace = true
                eyeClose = 0.25 * weight
                earFold = 0.35 * weight
                gazeX = side * 0.55
                gazeY = -0.30
                gazeBlend = weight * 0.8
                headRoll = side * 0.22 * weight
                let half = Int(cycles * 2)
                if half != stepsDone {
                    stepsDone = half
                    let sign: CGFloat = (half % 2 == 0) ? 1 : -1
                    earImpulse = sign * 16 * weight
                }
            case .none:
                break
            }
        }

        private var time: CGFloat = 0
        private var duration: CGFloat = 1
        private var envelope: CGFloat = 0
        private var nextStart: CGFloat = 6.5
        /// The fidgets of the last ones played, newest first (-1 = none yet).
        private var recent = [-1, -1, -1]

        /// Any of the skin's fidgets, drawn evenly, except the last `noRepeat` played.
        private mutating func pickRandom(rng: inout Rng, allowGroom: Bool) -> Int {
            let count = allowGroom ? 7 : 4
            let candidates = (0..<count).filter { !recent.contains($0) }
            if candidates.isEmpty { return rng.below(count) }
            return candidates[rng.below(candidates.count)]
        }
        private var side: CGFloat = 1
        private var pendingYaw: CGFloat = 0
        private var pendingPitch: CGFloat = 0
        private var stepDuration: CGFloat = 1
        private var stepsDone = -1
        private var waypoints = 2
    }

    // MARK: - Rest reminder

    /// The choices offered in the settings; 0 = off.
    static let restReminderChoices = [0, 30, 45, 60, 90]

    /// The offered choice closest to `minutes`.
    static func restReminderIndex(for minutes: Int) -> Int {
        var best = 0
        for index in 1..<restReminderChoices.count where abs(restReminderChoices[index] - minutes) < abs(restReminderChoices[best] - minutes) {
            best = index
        }
        return best
    }

    struct RestReminder {
        /// Again every 20 minutes until a break.
        static let repeatMinutes = 20
        /// A 5 minute pause counts as a break.
        static let breakSeconds: CGFloat = 300

        private var typed: Double = 0
        private var idle: CGFloat = 0
        private var fired = 0

        var typingMinutes: CGFloat { CGFloat(typed / 60.0) }

        /// `typing`: a key was pressed within the last 30 s. `reminderMinutes`: 0 = off.
        /// Returns true once when a reminder is due.
        mutating func step(dt: CGFloat, typing: Bool, reminderMinutes: Int) -> Bool {
            if reminderMinutes <= 0 {
                typed = 0
                idle = 0
                fired = 0
                return false
            }
            if typing {
                idle = 0
                typed += Double(dt)
                if typed >= Double(reminderMinutes + fired * Self.repeatMinutes) * 60.0 {
                    fired += 1
                    return true
                }
            } else if typed > 0 {
                idle += dt
                if idle >= Self.breakSeconds {
                    typed = 0
                    idle = 0
                    fired = 0
                }
            }
            return false
        }
    }

    // MARK: - Laser toy

    /// The red dot lives in the 360 x 320 logical canvas, in front of the cat.
    struct LaserToy {
        static let canvasWidth: CGFloat = 360
        static let canvasHeight: CGFloat = 320
        /// A session started from the menu ends by itself after this many seconds.
        static let duration: CGFloat = 24
        static let pounceAt: CGFloat = 0.35

        /// Canvas units.
        var x: CGFloat = 0
        var y: CGFloat = 0
        /// 0...1 dot brightness (fades in).
        var alpha: CGFloat = 0
        /// 0...1; rises during the 0.35 s before a pounce.
        var windup: CGFloat = 0
        private(set) var visible = false
        /// True only on the frame a session ends by itself.
        private(set) var finished = false

        var active: Bool { isRunning }

        mutating func start(rng: inout Rng) {
            isRunning = true
            finished = false
            visible = false
            alpha = 0
            windup = 0
            elapsed = 0
            phaseTime = 0
            darting = false
            moveDuration = 1
            pauseDuration = 1
            willPounce = true
            pounceDone = false
            toX = 0
            toY = 0
            pickPoint(rng: &rng, minDistance: 0)
            x = toX
            y = toY
            fromX = toX
            fromY = toY
        }

        mutating func stop() {
            isRunning = false
            visible = false
            alpha = 0
            windup = 0
        }

        /// Returns true for one frame, when the cat should commit a pounce on the dot.
        mutating func step(dt: CGFloat, rng: inout Rng) -> Bool {
            var pounce = false
            finished = false
            guard isRunning else { return false }
            elapsed += dt
            alpha = min(1, alpha + dt * 2.5)
            phaseTime += dt
            windup = 0
            if darting {
                let u = min(phaseTime / moveDuration, 1)
                let e = u * u * (3 - 2 * u)
                x = fromX + (toX - fromX) * e
                y = fromY + (toY - fromY) * e
                if u >= 1 {
                    darting = false
                    phaseTime = 0
                    pauseDuration = rng.range(0.75, 1.15)
                    willPounce = rng.unit() < 0.65
                    pounceDone = false
                }
            } else {
                // The cat gathers itself for 0.35 s, then strikes; the dot escapes right after.
                if !pounceDone {
                    let untilPounce = Self.pounceAt - phaseTime
                    if untilPounce > 0 {
                        windup = min(1, max(0, (0.35 - untilPounce) / 0.35))
                    } else {
                        pounceDone = true
                        pounce = willPounce
                    }
                }
                if phaseTime >= pauseDuration {
                    darting = true
                    phaseTime = 0
                    moveDuration = rng.range(0.26, 0.42)
                    fromX = toX
                    fromY = toY
                    pickPoint(rng: &rng, minDistance: 70)
                }
            }
            if elapsed >= Self.duration {
                stop()
                finished = true // the cat played itself tired and purrs
            } else {
                visible = true
            }
            return pounce
        }

        /// Low points sit on the desk around the keyboard; one in five is up in the air.
        private mutating func pickPoint(rng: inout Rng, minDistance: CGFloat) {
            let cx = toX
            let cy = toY
            for _ in 0..<12 {
                let px = rng.range(52, 318)
                let high = rng.unit() < 0.2
                let py = high ? rng.range(150, 196) : rng.range(198, 298)
                toX = px
                toY = py
                if minDistance <= 0 || hypot(px - cx, py - cy) >= minDistance { return }
            }
        }

        private var isRunning = false
        private var darting = false
        private var willPounce = true
        private var pounceDone = true
        private var elapsed: CGFloat = 0
        private var phaseTime: CGFloat = 0
        private var moveDuration: CGFloat = 1
        private var pauseDuration: CGFloat = 1
        private var fromX: CGFloat = 0
        private var fromY: CGFloat = 0
        private var toX: CGFloat = 0
        private var toY: CGFloat = 0
    }
}

// MARK: - UI Language

/// UI language. Raw values are persisted in UserDefaults ("KuroCat.Language"); the interface is always Russian.
enum AppLanguage: String, CaseIterable {
    case zh, en, ru
}

/// Returns the UI string. The interface is always Russian, so every call returns the Russian variant;
/// the Chinese and English variants stay only so existing call sites compile. Proper nouns (KuroCat, OBS) stay as-is.
func L(_ zh: String, _ en: String, _ ru: String) -> String {
    ru
}

// MARK: - Themes & Settings

extension KeyboardTheme {
    var localizedName: String {
        switch self {
        case .classicMilk: return L(rawValue, "Classic Milk White", "Классическая молочно-белая")
        case .midnightHacker: return L(rawValue, "Midnight Hacker Black", "Чёрная «Полночный хакер»")
        case .retroCream: return L(rawValue, "Retro Cream Gray", "Ретро кремово-серая")
        }
    }
}

extension CatCoatTheme {
    var localizedName: String {
        switch self {
        case .classicBlack: return L(rawValue, "Classic Black Cat", "Классический чёрный кот")
        case .siamese: return L(rawValue, "Siamese Cat", "Сиамский кот")
        case .shorthair: return L(rawValue, "Silver Tabby Shorthair", "Серебристый табби с белым")
        case .orangeWhite: return L(rawValue, "Orange & White Cat", "Рыже-белый кот")
        }
    }
}

extension EyeColorTheme {
    var localizedName: String {
        switch self {
        case .neonChartreuse: return L(rawValue, "Neon Chartreuse", "Неоновый шартрёз")
        case .siameseBlue: return L(rawValue, "Siamese Ice Blue", "Сиамский ледяной голубой")
        case .warmAmber: return L(rawValue, "Warm Amber", "Тёплый янтарь")
        case .iceCyan: return L(rawValue, "Ice Cyan", "Ледяной циан")
        case .softAmber: return L(rawValue, "Soft Amber", "Мягкий янтарь")
        case .referenceHazel: return L(rawValue, "Golden Hazel", "Золотисто-ореховый")
        }
    }
}

enum KeyboardTheme: String, CaseIterable {
    case classicMilk = "经典奶白暖黄 (原版)"
    case midnightHacker = "暗夜极客黑"
    case retroCream = "复古奶油灰"
}

/// How the keyboard RGB backlight travels across the deck.
enum KeyboardMarqueeMode: Int, CaseIterable {
    /// Cycle through every mode automatically (default).
    case all = 3
    /// Single band sweeping left → right, then restarting at the left edge (original behaviour).
    case sweep = 0
    /// Seamless circular wrap: the trail leaving the right edge re-enters from the left.
    case loop = 1
    /// A ring expanding outward from the deck centre towards both edges.
    case ripple = 2

    /// Modes used by the `.all` auto-rotation (order matters for the cycle).
    static let rotation: [KeyboardMarqueeMode] = [.sweep, .loop, .ripple]
}

enum CatCoatTheme: String, CaseIterable {
    case classicBlack = "经典小黑猫 (原版)"
    case siamese = "挖煤暹罗猫"
    case shorthair = "美短（银虎斑加白）"
    case orangeWhite = "橘白猫"
}

enum EyeColorTheme: String, CaseIterable {
    case neonChartreuse = "经典荧光黄绿 (原版)"
    case siameseBlue = "暹罗宝石蓝 (暹罗标配)"
    case warmAmber = "琥珀金瞳"
    case iceCyan = "冰晶浅蓝"
    case softAmber = "柔和琥珀"
    case referenceHazel = "淡金青绿"

    static func saved(_ raw: String) -> Self {
        raw == "淡金青绿（参考图）" ? .referenceHazel : (Self(rawValue: raw) ?? .neonChartreuse)
    }

    var primaryColor: NSColor {
        switch self {
        case .neonChartreuse: return NSColor(calibratedRed: 0.79, green: 0.95, blue: 0.25, alpha: 1.0) // #C9F240
        case .siameseBlue:    return NSColor(calibratedRed: 0.69, green: 0.855, blue: 0.95, alpha: 1.0) // #B0DAF2 通透浅淡冰蓝
        case .warmAmber:      return NSColor(calibratedRed: 0.98, green: 0.76, blue: 0.22, alpha: 1.0)
        case .iceCyan:        return NSColor(calibratedRed: 0.45, green: 0.92, blue: 0.96, alpha: 1.0)
        case .referenceHazel: return NSColor(calibratedRed: 218.0/255, green: 178.0/255, blue: 87.0/255, alpha: 1)
        case .softAmber: return NSColor(calibratedRed: 217.0/255, green: 173.0/255, blue: 85.0/255, alpha: 1)
        }
    }

    var glowColor: NSColor {
        switch self {
        case .neonChartreuse: return NSColor(calibratedRed: 0.77, green: 0.95, blue: 0.24, alpha: 0.85)
        case .siameseBlue:    return NSColor(calibratedRed: 0.68, green: 0.85, blue: 0.95, alpha: 0.80)
        case .warmAmber:      return NSColor(calibratedRed: 0.98, green: 0.74, blue: 0.20, alpha: 0.85)
        case .iceCyan:        return NSColor(calibratedRed: 0.42, green: 0.90, blue: 0.98, alpha: 0.85)
        case .referenceHazel: return NSColor(calibratedRed: 218.0/255, green: 178.0/255, blue: 87.0/255, alpha: 0.85)
        case .softAmber: return NSColor(calibratedRed: 217.0/255, green: 173.0/255, blue: 85.0/255, alpha: 0.85)
        }
    }
}

/// Shared outline color presets, strict #RRGGBB parsing, and safe fallback (#FFFFFF).
enum OutlineColor {
    struct Preset {
        let hex: String
        let zh: String
        let en: String
        let ru: String
        var localizedName: String { L(zh, en, ru) }
    }

    static let defaultHex = "#FFFFFF"

    static let presets: [Preset] = [
        Preset(hex: "#FFFFFF", zh: "纯白", en: "Pure White", ru: "Белый"),
        Preset(hex: "#1F2328", zh: "墨黑", en: "Ink Black", ru: "Чёрный"),
        Preset(hex: "#6B4F3B", zh: "暖棕", en: "Warm Brown", ru: "Тёплый коричневый"),
        Preset(hex: "#9CA3AF", zh: "浅灰", en: "Cool Gray", ru: "Светло-серый"),
        Preset(hex: "#E6A23C", zh: "奶油金", en: "Cream Gold", ru: "Золотистый"),
    ]

    private static func hexNibble(_ byte: UInt8) -> Int? {
        switch byte {
        case 48...57: return Int(byte - 48)       // '0'...'9'
        case 65...70: return Int(byte - 65 + 10)  // 'A'...'F'
        case 97...102: return Int(byte - 97 + 10) // 'a'...'f'
        default: return nil
        }
    }

    /// Strictly parses a 6-digit `#RRGGBB` hex string (ignoring surrounding ASCII whitespace).
    static func parseRGB(_ raw: String) -> (r: UInt8, g: UInt8, b: UInt8)? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        let bytes = Array(trimmed.utf8)
        guard bytes.count == 7, bytes[0] == 35 else { return nil } // '#'
        var nib = [Int](repeating: 0, count: 6)
        for i in 0..<6 {
            guard let v = hexNibble(bytes[i + 1]) else { return nil }
            nib[i] = v
        }
        return (
            UInt8((nib[0] << 4) | nib[1]),
            UInt8((nib[2] << 4) | nib[3]),
            UInt8((nib[4] << 4) | nib[5])
        )
    }

    static func formatHex(r: UInt8, g: UInt8, b: UInt8) -> String {
        String(format: "#%02X%02X%02X", r, g, b)
    }

    /// Normalizes a hex string to uppercase `#RRGGBB`, falling back to `#FFFFFF` if invalid.
    static func normalizeHex(_ raw: String?) -> String {
        guard let raw, let rgb = parseRGB(raw) else { return defaultHex }
        return formatHex(r: rgb.r, g: rgb.g, b: rgb.b)
    }

    static func nsColor(_ hex: String, alpha: CGFloat = 0.96) -> NSColor {
        let rgb = parseRGB(hex) ?? (255, 255, 255)
        return NSColor(
            srgbRed: CGFloat(rgb.r) / 255.0,
            green: CGFloat(rgb.g) / 255.0,
            blue: CGFloat(rgb.b) / 255.0,
            alpha: alpha
        )
    }

    static func hexString(from color: NSColor) -> String {
        guard let c = color.usingColorSpace(.sRGB) else { return defaultHex }
        let r = UInt8(max(0, min(255, Int((c.redComponent * 255.0).rounded()))))
        let g = UInt8(max(0, min(255, Int((c.greenComponent * 255.0).rounded()))))
        let b = UInt8(max(0, min(255, Int((c.blueComponent * 255.0).rounded()))))
        return formatHex(r: r, g: g, b: b)
    }
}

final class CatSettings {
    static let shared = CatSettings()

    var gamepadMode: Int {
        get { min(4,max(0,UserDefaults.standard.integer(forKey: "KuroCat.GamepadMode"))) }
        set { UserDefaults.standard.set(newValue,forKey: "KuroCat.GamepadMode") }
    }
    var gamepadDefault: Int {
        UserDefaults.standard.integer(forKey: "KuroCat.GamepadDefault")
    }
    var gamepadLayouts: [String: Int] {
        UserDefaults.standard.dictionary(forKey: "KuroCat.GamepadLayouts") as? [String: Int] ?? [:]
    }
    func confirmGamepad(_ id: String, layout: Int) {
        guard (1...3).contains(layout) else { return }
        var layouts = gamepadLayouts
        layouts[id] = layout
        UserDefaults.standard.set(layouts,forKey: "KuroCat.GamepadLayouts")
        UserDefaults.standard.set(layout,forKey: "KuroCat.GamepadDefault")
    }

    var showKeyBadges: Bool {
        didSet { UserDefaults.standard.set(showKeyBadges, forKey: "KuroCat.ShowKeyBadges") }
    }
    var showMouseBadges: Bool {
        didSet { UserDefaults.standard.set(showMouseBadges, forKey: "KuroCat.ShowMouseBadges") }
    }
    var showKeyLegends: Bool {
        didSet { UserDefaults.standard.set(showKeyLegends, forKey: "KuroCat.ShowKeyLegends") }
    }
    var footEasterEgg: Bool {
        didSet { UserDefaults.standard.set(footEasterEgg, forKey: "KuroCat.FootEasterEgg") }
    }
    var tailEasterEgg: Bool {
        didSet { UserDefaults.standard.set(tailEasterEgg, forKey: "KuroCat.TailEasterEgg") }
    }
    var keyboardMarquee: Bool {
        didSet { UserDefaults.standard.set(keyboardMarquee, forKey: "KuroCat.KeyboardMarquee") }
    }
    var marqueeMode: KeyboardMarqueeMode {
        didSet { UserDefaults.standard.set(marqueeMode.rawValue, forKey: "KuroCat.MarqueeMode") }
    }
    /// Optional mechanical keyboard sound: 0 = off, 1 = linear, 2 = tactile, 3 = clicky.
    var keySoundProfile: Int {
        didSet { UserDefaults.standard.set(keySoundProfile, forKey: "KuroCat.KeySoundProfile") }
    }
    /// Keyboard sound volume, 0...100.
    var keySoundVolume: Int {
        didSet { UserDefaults.standard.set(keySoundVolume, forKey: "KuroCat.KeySoundVolume") }
    }
    /// Cozy cat purring sound: 0 = off, 1 = pet/sleep (default), 2 = always ambient white noise (stops on anger/dizzy).
    var purrMode: Int {
        didSet { UserDefaults.standard.set(purrMode, forKey: "KuroCat.PurrMode") }
    }
    /// Cat purr volume, 0...100.
    var purrVolume: Int {
        didSet { UserDefaults.standard.set(purrVolume, forKey: "KuroCat.PurrVolume") }
    }
    /// Master mute for every cat sound (keys + purr); the audio device is then never opened.
    var muteAllSounds: Bool {
        didSet { UserDefaults.standard.set(muteAllSounds, forKey: "KuroCat.MuteAllSounds") }
    }
    /// 换肤时的动画：新猫从左侧滑入 → 两只猫顶头 → 旧猫从右侧滑出
    var skinSwapAnimation: Bool {
        didSet { UserDefaults.standard.set(skinSwapAnimation, forKey: "KuroCat.SkinSwapAnimation") }
    }
    var levelKeyboard: Bool {
        didSet {
            UserDefaults.standard.set(levelKeyboard, forKey: "KuroCat.LevelKeyboard")
            KeyboardLayout.levelKeyboard = levelKeyboard
        }
    }
    /// 0 = normal desktop overlay, 1 = OBS transparent window capture, 2 = OBS green screen (#00FF00)
    var obsCaptureMode: Int {
        didSet { UserDefaults.standard.set(obsCaptureMode, forKey: "KuroCat.OBSCaptureMode") }
    }
    /// When true in OBS mode, hide cat behind desktop/offscreen while OBS still captures live frames
    var obsHideDesktop: Bool {
        didSet { UserDefaults.standard.set(obsHideDesktop, forKey: "KuroCat.OBSHideDesktop") }
    }
    /// Automatically hide the pet when another app enters fullscreen
    var autoHideFullscreen: Bool {
        didSet { UserDefaults.standard.set(autoHideFullscreen, forKey: "KuroCat.AutoHideFullscreen") }
    }
    /// Automatically put on headphones with gentle rhythm & music notes when audio/video/music is playing
    var autoHeadphonesOnMusic: Bool {
        didSet { UserDefaults.standard.set(autoHeadphonesOnMusic, forKey: "KuroCat.AutoHeadphonesOnMusic") }
    }
    /// When true, automatic startup update checks stay silent (user clicked "暂不更新"); manual check still works
    var suppressAutoUpdatePrompt: Bool {
        didSet { UserDefaults.standard.set(suppressAutoUpdatePrompt, forKey: "KuroCat.SuppressAutoUpdatePrompt") }
    }
    /// Last app version whose What's New / changelog dialog has been shown to the user
    var lastSeenChangelogVersion: String {
        didSet { UserDefaults.standard.set(lastSeenChangelogVersion, forKey: "KuroCat.LastSeenChangelogVersion") }
    }
    /// 0 = Auto-detect graphics tablet/stylus, 1 = Always show tablet, 2 = Always show mouse
    var tabletMode: Int {
        didSet { UserDefaults.standard.set(tabletMode, forKey: "KuroCat.TabletMode") }
    }
    /// 0 = Auto (trackpad when a trackpad is present and no mouse is), 1 = Always show trackpad, 2 = Always show mouse
    var trackpadMode: Int {
        didSet { UserDefaults.standard.set(trackpadMode, forKey: "KuroCat.TrackpadMode") }
    }
    var flipHorizontal: Bool {
        didSet { UserDefaults.standard.set(flipHorizontal, forKey: "KuroCat.FlipHorizontal") }
    }
    /// Rotation angle in degrees [-180, 180], persisted across restarts
    var rotationDeg: CGFloat {
        didSet { UserDefaults.standard.set(Double(rotationDeg), forKey: "KuroCat.RotationDeg") }
    }
    /// Sticker-style outer outline toggle around the cat (optional in Settings)
    var whiteOutline: Bool {
        didSet { UserDefaults.standard.set(whiteOutline, forKey: "KuroCat.WhiteOutline") }
    }
    /// Outer outline color in canonical `#RRGGBB` format (defaults to `#FFFFFF`).
    var outlineColor: String {
        didSet {
            let norm = OutlineColor.normalizeHex(outlineColor)
            if outlineColor != norm { outlineColor = norm; return }
            UserDefaults.standard.set(norm, forKey: "KuroCat.OutlineColor")
        }
    }
    /// Fast-typing angry expression toggle (optional in Settings)
    var enableAnger: Bool {
        didSet { UserDefaults.standard.set(enableAnger, forKey: "KuroCat.EnableAnger") }
    }
    /// Scruff-lifted drag animation toggle (optional in Settings; when off, dragging keeps seated pose)
    var enableDragAnimation: Bool {
        didSet { UserDefaults.standard.set(enableDragAnimation, forKey: "KuroCat.EnableDragAnimation") }
    }
    /// "zh", "en" or "ru" (see AppLanguage). The stored value is kept for compatibility and is ignored: the interface is always Russian.
    var language: String {
        didSet { UserDefaults.standard.set(language, forKey: "KuroCat.Language") }
    }
    var appLanguage: AppLanguage { .ru }
    var isEnglish: Bool { appLanguage == .en }
    var alwaysHunt: Bool {
        didSet { UserDefaults.standard.set(alwaysHunt, forKey: "KuroCat.AlwaysHunt") }
    }
    /// Bedtime window, 0 = off (see Companion.clampNightMode). At night the cat gets sleepy much sooner.
    var nightMode: Int {
        didSet { UserDefaults.standard.set(nightMode, forKey: "KuroCat.NightMode") }
    }
    /// Minutes of uninterrupted typing before a break reminder; 0 = off.
    var restReminderMinutes: Int {
        didSet { UserDefaults.standard.set(restReminderMinutes, forKey: "KuroCat.RestReminderMinutes") }
    }
    /// The cat looks around, flicks its ears and curls its tail while waiting for input.
    var idleFidgets: Bool {
        didSet { UserDefaults.standard.set(idleFidgets, forKey: "KuroCat.IdleFidgets") }
    }
    var showsKeyboardMarquee: Bool { keyboardMarquee && obsCaptureMode != 2 }

    /// Runtime-only interactive resize & flip bounding box (toggled via double-click or menu)
    var isEditMode: Bool = false
    var petInteraction: Bool {
        didSet { UserDefaults.standard.set(petInteraction, forKey: "KuroCat.PetInteraction") }
    }
    var fullClickThrough: Bool {
        didSet { UserDefaults.standard.set(fullClickThrough, forKey: "KuroCat.FullClickThrough") }
    }
    var fullScreenOverlay: Bool {
        didSet { UserDefaults.standard.set(fullScreenOverlay, forKey: "KuroCat.FullScreenOverlay") }
    }
    /// Show a toast pill above the cat's head at every whole hour (HH:00)
    var hourlyAnnouncement: Bool {
        didSet { UserDefaults.standard.set(hourlyAnnouncement, forKey: "KuroCat.HourlyAnnouncement") }
    }
    var scale: CGFloat {
        didSet { UserDefaults.standard.set(Double(scale), forKey: "KuroCat.Scale") }
    }
    var coatTheme: CatCoatTheme {
        didSet { UserDefaults.standard.set(coatTheme.rawValue, forKey: "KuroCat.CoatTheme") }
    }
    var keyboardTheme: KeyboardTheme {
        didSet { UserDefaults.standard.set(keyboardTheme.rawValue, forKey: "KuroCat.KeyboardTheme") }
    }
    var eyeTheme: EyeColorTheme {
        didSet { UserDefaults.standard.set(eyeTheme.rawValue, forKey: "KuroCat.EyeTheme") }
    }
    /// True once the user explicitly picks an eye colour, allowing desktop settings to override a skin's built-in iris.
    var overrideSkinIris: Bool {
        didSet { UserDefaults.standard.set(overrideSkinIris, forKey: "KuroCat.OverrideSkinIris") }
    }
    /// Content id of the imported .kurocat skin in use; empty = the built-in coatTheme.
    var customSkin: String {
        didSet { UserDefaults.standard.set(customSkin, forKey: "KuroCat.CustomSkin") }
    }
    private var cachedSkinKey: String = ""
    private var cachedSkinRev: Int = -1
    private var cachedSkinValue: SkinSpec?
    private var cachedKBKey: String = ""
    private var cachedKBRev: Int = -1
    private var cachedKBValue: KeyboardSkinSpec?

    /// The skin the renderer draws: the imported one while its file still exists, else the built-in coat.
    var activeSkin: SkinSpec {
        let lib = SkinLibrary.shared
        let key = customSkin.isEmpty ? "coat:\(coatTheme.rawValue)" : "custom:\(customSkin)"
        if key == cachedSkinKey && lib.revision == cachedSkinRev, let cached = cachedSkinValue {
            return cached
        }
        let resolved = lib.skin(id: customSkin) ?? SkinSpec.builtIn(coatTheme)
        cachedSkinKey = key
        cachedSkinRev = lib.revision
        cachedSkinValue = resolved
        return resolved
    }
    /// Content id of the imported .kurokb / keyboard.json skin in use; empty = the built-in keyboardTheme.
    var customKeyboard: String {
        didSet { UserDefaults.standard.set(customKeyboard, forKey: "KuroCat.CustomKeyboard") }
    }
    /// User-chosen skins directory path; empty = default Application Support/KuroCat/skins.
    var customSkinsDirectory: String {
        didSet { UserDefaults.standard.set(customSkinsDirectory, forKey: SkinLibrary.customDirectoryKey) }
    }
    /// The keyboard/mouse skin the renderer draws: the imported one while its file still exists, else built-in.
    var activeKeyboardSkin: KeyboardSkinSpec {
        let lib = KeyboardSkinLibrary.shared
        let key = customKeyboard.isEmpty ? "kb:\(keyboardTheme.rawValue)" : "custom:\(customKeyboard)"
        if key == cachedKBKey && lib.revision == cachedKBRev, let cached = cachedKBValue {
            return cached
        }
        let resolved = lib.skin(id: customKeyboard) ?? KeyboardSkinSpec.builtIn(keyboardTheme)
        cachedKBKey = key
        cachedKBRev = lib.revision
        cachedKBValue = resolved
        return resolved
    }

    private init() {
        let d = UserDefaults.standard
        showKeyBadges = d.object(forKey: "KuroCat.ShowKeyBadges") as? Bool ?? true
        showMouseBadges = d.object(forKey: "KuroCat.ShowMouseBadges") as? Bool ?? true
        showKeyLegends = d.object(forKey: "KuroCat.ShowKeyLegends") as? Bool ?? true
        footEasterEgg = d.object(forKey: "KuroCat.FootEasterEgg") as? Bool ?? true
        tailEasterEgg = d.object(forKey: "KuroCat.TailEasterEgg") as? Bool ?? true
        keyboardMarquee = d.object(forKey: "KuroCat.KeyboardMarquee") as? Bool ?? true
        marqueeMode = KeyboardMarqueeMode(rawValue: d.object(forKey: "KuroCat.MarqueeMode") as? Int ?? 3) ?? .all
        keySoundProfile = max(0, min(4, d.object(forKey: "KuroCat.KeySoundProfile") as? Int ?? 0))
        keySoundVolume = max(0, min(100, d.object(forKey: "KuroCat.KeySoundVolume") as? Int ?? 60))
        purrMode = max(0, min(2, d.object(forKey: "KuroCat.PurrMode") as? Int ?? 0))
        purrVolume = max(0, min(100, d.object(forKey: "KuroCat.PurrVolume") as? Int ?? 55))
        muteAllSounds = d.object(forKey: "KuroCat.MuteAllSounds") as? Bool ?? false
        skinSwapAnimation = d.object(forKey: "KuroCat.SkinSwapAnimation") as? Bool ?? true
        levelKeyboard = d.object(forKey: "KuroCat.LevelKeyboard") as? Bool ?? true
        KeyboardLayout.levelKeyboard = levelKeyboard
        obsCaptureMode = d.object(forKey: "KuroCat.OBSCaptureMode") as? Int ?? 0
        obsHideDesktop = d.object(forKey: "KuroCat.OBSHideDesktop") as? Bool ?? false
        autoHideFullscreen = d.object(forKey: "KuroCat.AutoHideFullscreen") as? Bool ?? false
        autoHeadphonesOnMusic = d.object(forKey: "KuroCat.AutoHeadphonesOnMusic") as? Bool ?? true
        suppressAutoUpdatePrompt = d.object(forKey: "KuroCat.SuppressAutoUpdatePrompt") as? Bool ?? false
        lastSeenChangelogVersion = d.string(forKey: "KuroCat.LastSeenChangelogVersion") ?? ""
        tabletMode = d.object(forKey: "KuroCat.TabletMode") as? Int ?? 0
        trackpadMode = d.object(forKey: "KuroCat.TrackpadMode") as? Int ?? 0
        flipHorizontal = d.object(forKey: "KuroCat.FlipHorizontal") as? Bool ?? false
        rotationDeg = CGFloat(d.object(forKey: "KuroCat.RotationDeg") as? Double ?? 0.0)
        whiteOutline = d.object(forKey: "KuroCat.WhiteOutline") as? Bool ?? true
        outlineColor = OutlineColor.normalizeHex(d.string(forKey: "KuroCat.OutlineColor"))
        enableAnger = d.object(forKey: "KuroCat.EnableAnger") as? Bool ?? true
        enableDragAnimation = d.object(forKey: "KuroCat.EnableDragAnimation") as? Bool ?? true
        language = d.string(forKey: "KuroCat.Language") ?? "ru"
        petInteraction = d.object(forKey: "KuroCat.PetInteraction") as? Bool ?? true
        alwaysHunt = d.bool(forKey: "KuroCat.AlwaysHunt")
        nightMode = Companion.clampNightMode(d.integer(forKey: "KuroCat.NightMode"))
        restReminderMinutes = min(180, max(0, d.integer(forKey: "KuroCat.RestReminderMinutes")))
        idleFidgets = d.object(forKey: "KuroCat.IdleFidgets") as? Bool ?? true
        fullClickThrough = d.object(forKey: "KuroCat.FullClickThrough") as? Bool ?? false
        fullScreenOverlay = d.object(forKey: "KuroCat.FullScreenOverlay") as? Bool ?? true
        hourlyAnnouncement = d.object(forKey: "KuroCat.HourlyAnnouncement") as? Bool ?? true
        let savedScale = d.double(forKey: "KuroCat.Scale")
        scale = savedScale > 0.3 ? CGFloat(savedScale) : 1.0
        coatTheme = CatCoatTheme(rawValue: d.string(forKey: "KuroCat.CoatTheme") ?? "") ?? .classicBlack
        keyboardTheme = KeyboardTheme(rawValue: d.string(forKey: "KuroCat.KeyboardTheme") ?? "") ?? .classicMilk
        let savedEye = d.string(forKey: "KuroCat.EyeTheme") ?? ""
        eyeTheme = EyeColorTheme.saved(savedEye)
        overrideSkinIris = d.object(forKey: "KuroCat.OverrideSkinIris") as? Bool ?? false
        customSkin = d.string(forKey: "KuroCat.CustomSkin") ?? ""
        customKeyboard = d.string(forKey: "KuroCat.CustomKeyboard") ?? ""
        customSkinsDirectory = d.string(forKey: SkinLibrary.customDirectoryKey) ?? ""
    }
}

// MARK: - Spring Primitives

struct Spring1D {
    var value: CGFloat
    var velocity: CGFloat = 0
    var target: CGFloat

    init(_ initial: CGFloat) {
        self.value = initial
        self.target = initial
    }

    mutating func step(dt: CGFloat, stiffness: CGFloat = 260, damping: CGFloat = 22) {
        if value == target && velocity == 0 { return }
        let force = (target - value) * stiffness
        let damp = velocity * damping
        velocity += (force - damp) * dt
        value += velocity * dt
        if abs(target - value) < 1e-5 && abs(velocity) < 1e-4 {
            value = target
            velocity = 0
        }
    }
}

struct Spring2D {
    var x: Spring1D
    var y: Spring1D

    init(_ pt: CGPoint) {
        self.x = Spring1D(pt.x)
        self.y = Spring1D(pt.y)
    }

    var point: CGPoint { CGPoint(x: x.value, y: y.value) }
    var target: CGPoint {
        get { CGPoint(x: x.target, y: y.target) }
        set { x.target = newValue.x; y.target = newValue.y }
    }

    mutating func step(dt: CGFloat, stiffness: CGFloat = 340, damping: CGFloat = 25) {
        x.step(dt: dt, stiffness: stiffness, damping: damping)
        y.step(dt: dt, stiffness: stiffness, damping: damping)
    }
}

// MARK: - Particles

struct FloatingKeycap {
    let id: Int
    let label: String
    var position: CGPoint
    var velocity: CGPoint
    var age: CGFloat = 0
    let lifetime: CGFloat = 1.25
    var rotation: CGFloat
}

struct PurrSparkle {
    var position: CGPoint
    var velocity: CGPoint
    var age: CGFloat = 0
    let lifetime: CGFloat = 0.9
    let isSleepZ: Bool
}

struct ScriptedFrameInput {
    var now: CFTimeInterval
    var activeKeys: Set<PhysicalKey>
    var orderedKeys: [PhysicalKey]
    var mouseScreenPos: CGPoint
    var mouseVelocity: CGVector
    var leftMouseDown: Bool
    var rightMouseDown: Bool
    var otherMouseDown: Bool = false
    var lastMouseMoveTime: CFTimeInterval
    var lastMouseClickTime: CFTimeInterval
    var lastKeyActivityTime: CFTimeInterval
}

// MARK: - Cat Physics & Procedural Animation State

struct GamepadInput {
    var keys: UInt32 = 0
    var x: CGFloat = 0
    var y: CGFloat = 0
    var lt: CGFloat = 0
    var rt: CGFloat = 0
}

struct GamepadPose {
    static let labels = [
        ["A","B","X","Y","LB","RB","LT","RT","LS","RS","View","Menu","▲","▼","◄","►"],
        ["✕","○","□","△","L1","R1","L2","R2","L3","R3","Create","Options","▲","▼","◄","►"],
        ["B","A","Y","X","L","R","ZL","ZR","LS","RS","-","+","▲","▼","◄","►"]
    ]
    static let badgeColors = [
        [0x28724E,0xAA3F4B,0x3F68A2,0x9A6B17],
        [0x4E70AE,0xAD5269,0x8B5D91,0x428679],
        [0x4C4965,0x4C4965,0x4C4965,0x4C4965]
    ]
    static func left(_ key: Int) -> Bool { key == 4 || key == 6 || key == 8 || key == 10 || key >= 12 }
    static func bit(_ key: Int) -> UInt32 { 1 << key }
    var layout = 0
    private(set) var keys: UInt32 = 0
    private(set) var x: CGFloat = 0
    private(set) var y: CGFloat = 0
    private(set) var leftLift: CGFloat = 0
    private(set) var rightLift: CGFloat = 0
    private var recoil: CGFloat = 0
    private var recoilX: CGFloat = 0
    private(set) var badges = Array(repeating: CGFloat(0), count: 16)
    private var order = Array(repeating: 0, count: 16)
    private var nextOrder = 0

    mutating func update(_ input: GamepadInput, layout selected: Int, dt: CGFloat) {
        guard (1...3).contains(selected) else { self = GamepadPose(); return }
        layout = selected
        let dt = max(0, min(0.15, dt))
        func ease(_ from: CGFloat, _ to: CGFloat, _ rate: CGFloat) -> CGFloat {
            from + (to-from)*(1-exp(-dt*rate))
        }
        func deadzone(_ value: CGFloat) -> CGFloat {
            (value < 0 ? -1 : 1) * min(1,max(0,(abs(value)-0.16)/0.84))
        }
        x = ease(x,deadzone(input.x),13)
        y = ease(y,deadzone(input.y),13)
        var pressed = input.keys
        if input.lt >= (keys & Self.bit(6) != 0 ? 0.40 : 0.55) { pressed |= Self.bit(6) }
        if input.rt >= (keys & Self.bit(7) != 0 ? 0.40 : 0.55) { pressed |= Self.bit(7) }
        let edges = pressed & ~keys
        var leftCount = 0
        var count = (pressed & 0xFFF).nonzeroBitCount
        if pressed & 0xF000 != 0 { count += 1; leftCount += 1 }
        for key in 0..<16 {
            let pressedKey = pressed & Self.bit(key) != 0
            if key < 12 && pressedKey && Self.left(key) { leftCount += 1 }
            if edges & Self.bit(key) != 0 {
                nextOrder += 1
                order[key] = nextOrder
                recoil = 1
                recoilX = Self.left(key) ? -1 : 1
            }
            badges[key] = ease(badges[key],pressedKey ? 1 : 0,pressedKey ? 32 : 12)
        }
        keys = pressed
        if edges == 0 { recoil = ease(recoil,0,13) }
        leftLift = ease(leftLift,count >= 2 || leftCount > 0 ? 1 : 0,22)
        rightLift = ease(rightLift,count >= 2 || count > leftCount ? 1 : 0,22)
    }

    func newest(onLeft: Bool) -> [Int] {
        Array((0..<16).filter { Self.left($0) == onLeft && badges[$0] >= 0.035 }
            .sorted {
                let a = keys & Self.bit($0) != 0, b = keys & Self.bit($1) != 0
                return a != b ? a : order[$0] > order[$1]
            }.prefix(2))
    }

    func angle(_ time: CGFloat) -> CGFloat {
        sin(time*2.6)*0.016 + (rightLift-leftLift)*0.075 + x*0.034 + recoilX*recoil*0.043
    }

    func centerY(_ time: CGFloat) -> CGFloat {
        KuroRig.gamepadCenterY+sin(time*3.2)*1.8+y*1.2+recoil*2.1
    }

    var scale: CGFloat { 1+recoil*0.023 }

    func map(_ px: CGFloat, _ py: CGFloat, time: CGFloat, seatX: CGFloat) -> CGPoint {
        let turn = angle(time)
        return CGPoint(x: seatX + (px*cos(turn)-py*sin(turn))*scale,
                       y: centerY(time) + (px*sin(turn)+py*cos(turn))*scale)
    }

    func paw(onLeft: Bool, time: CGFloat, seatX: CGFloat, seatY: CGFloat) -> CGPoint {
        let sign: CGFloat = onLeft ? -1 : 1
        let amount = onLeft ? leftLift : rightLift
        var x = sign*KuroRig.gamepadPawX, y = KuroRig.gamepadPawY
        if let key = newest(onLeft:onLeft).first, keys & Self.bit(key) != 0 {
            if key == 1 || key == 14 { x += sign*KuroRig.gamepadPawStepX }
            if [2,15,10,11].contains(key) { x -= sign*KuroRig.gamepadPawStepX }
            if [0,13,8,9].contains(key) { y += KuroRig.gamepadPawStepY }
            if [3,12,6,7].contains(key) { y -= KuroRig.gamepadPawStepY }
        }
        let target = map(x,y,time:time,seatX:seatX)
        let restX = seatX+sign*KuroRig.gamepadPawRestX, restY = seatY+KuroRig.gamepadPawRestY
        return CGPoint(x: restX+(target.x-restX)*amount,y: restY+(target.y-restY)*amount)
    }
}

final class CatPhysics {
    // Logical canvas dimensions
    static let canvasSize = CGSize(width: 360, height: 320)

    // Rest positions
    static let seatAnchor = CGPoint(x: 184, y: 226)
    static let leftPawRest = CGPoint(x: 164, y: 235)
    static let rightPawRest = CGPoint(x: 204, y: 235)
    static let hindFootRest = CGPoint(x: 214, y: 234)
    static let mouseBaseCenter = CGPoint(x: 78, y: 258)

    // Springs
    var leftPaw = Spring2D(leftPawRest)
    var rightPaw = Spring2D(rightPawRest)
    var hindFoot = Spring2D(hindFootRest)
    var hindFootActive = Spring1D(0) // 0 = tucked, 1 = kicking 3rd key
    var tailTip = Spring2D(CGPoint(x: 275, y: 196))
    var tailTyping = Spring1D(0)
    var tailFlick = Spring2D(.zero)
    var tailCurl = Spring1D(0)
    var tailAgility = Spring1D(0)
    private var tailFlickHold: CGFloat = 0
    private var tailFlickCooldown: CGFloat = 0
    // Keyboard marquee: normalized position (0..1) of the light head, plus its speed boost.
    var marqueePhase: CGFloat = 0
    var marqueeBoost = Spring1D(0)
    /// Elapsed seconds inside the current mode while `.all` auto-rotation is active.
    private var marqueeRotationElapsed: Double = 0
    /// Seconds each marquee mode stays on screen before the next one takes over.
    private let marqueeRotationPeriod: Double = 10
    private(set) var marqueeRotationIndex: Int = 0

    /// The mode actually rendered this frame: the user's pick, or the rotating one when `.all`.
    var effectiveMarqueeMode: KeyboardMarqueeMode {
        let selected = CatSettings.shared.marqueeMode
        guard selected == .all else { return selected }
        let rotation = KeyboardMarqueeMode.rotation
        return rotation[marqueeRotationIndex % rotation.count]
    }

    // MARK: - 换肤过渡动画

    enum SkinSwapPhase { case incoming, bump, outgoing }

    /// 一次换肤过渡的进行状态；旧皮肤快照保存在结构里，方便同帧画两只猫。
    struct SkinSwapState {
        var phase: SkinSwapPhase = .incoming
        var elapsed: CGFloat = 0
        var fromSkin: SkinSpec
    }

    /// 三段时长：新猫滑入 / 顶头 / 旧猫滑出，合计约 2 秒。
    static let skinSwapIncomingDuration: CGFloat = 0.90
    static let skinSwapBumpDuration: CGFloat = 0.50
    static let skinSwapOutgoingDuration: CGFloat = 0.60
    static let skinSwapTotalDuration = skinSwapIncomingDuration + skinSwapBumpDuration + skinSwapOutgoingDuration

    private(set) var skinSwap: SkinSwapState?
    var isSkinSwapping: Bool { skinSwap != nil }
    /// 上一帧使用的皮肤，用来侦测换肤并保留旧外观。
    private var lastRenderSkin: SkinSpec?

    /// 推进或启动换肤过渡：皮肤 id 变化时记录旧皮肤，动画走完后自动回到 idle。
    private func updateSkinSwap(_ skin: SkinSpec, dt: CGFloat) {
        if var swap = skinSwap {
            swap.elapsed += dt
            if swap.elapsed >= Self.skinSwapTotalDuration {
                skinSwap = nil
            } else {
                let bumpEnd = Self.skinSwapIncomingDuration + Self.skinSwapBumpDuration
                swap.phase = swap.elapsed < Self.skinSwapIncomingDuration
                    ? .incoming
                    : (swap.elapsed < bumpEnd ? .bump : .outgoing)
                skinSwap = swap
            }
        }
        defer { lastRenderSkin = skin }
        guard CatSettings.shared.skinSwapAnimation,
              let previous = lastRenderSkin, previous.id != skin.id,
              previous.renderStyle.supportsSkinSwap, skin.renderStyle.supportsSkinSwap
        else { return }
        skinSwap = SkinSwapState(phase: .incoming, elapsed: 0, fromSkin: previous)
    }

    var bodyShiftX = Spring1D(0)
    var bodyTilt = Spring1D(0)       // radians
    var bodySquash = Spring1D(1.0)
    var headTilt = Spring1D(0)       // radians (roll)
    var headYaw = Spring1D(0)        // -1 (turn left) ... +1 (turn right)
    var headPitch = Spring1D(0)      // -1 (look up)   ... +1 (look down)
    var headOffsetY = Spring1D(0)
    var earFold = Spring1D(0)        // 0 = alert, 1 = relaxed petting ears
    var earTwitch = Spring1D(0)

    var eyeGaze = Spring2D(.zero)    // normalized [-1..1, -1..1]
    var pupilScale = Spring1D(1.0)
    var huntIntensity = Spring1D(0)  // 0 = normal slit pupils, 1 = full hunting crouch + big round boba pupils!
    var scruffDrag = Spring1D(0)      // 0 = seated, 1 = picked up by neck scruff
    var scruffSwing = Spring1D(0)     // horizontal pendulum sway while dragged (+ = trails left when dragged right)
    var scruffSwingY = Spring1D(0)    // vertical inertia while dragged (+ = stretches down when lifted up, - = floats up when dropped)
    var scruffTailSwing = Spring1D(0) // looser secondary tail whip/billow while dragged
    var lieIntensity = Spring1D(0)    // 0 = sitting, 1 = lying cozily on keyboard while idle
    var angerIntensity = Spring1D(0)  // 0 = calm, 1 = angry from very fast typing
    var dizzyIntensity = Spring1D(0)  // 0 = clear, 1 = dizzy spiral eyes + slumped beside keyboard
    /// True while the cat lies down or sits up; a cat lying still (asleep) is not changing.
    var isChangingLie: Bool {
        abs(lieIntensity.target - lieIntensity.value) > 0.02 || abs(lieIntensity.velocity) > 0.02
    }
    private(set) var dizzyPhase: CGFloat = 0
    private(set) var isScruffDragging = false
    private var scruffDragDx: CGFloat = 0
    private var scruffDragDy: CGFloat = 0
    private var scruffDragAccumX: CGFloat = 0
    private var scruffDragAccumY: CGFloat = 0
    // Pickup shaking changes only the face, never the existing collapse state.
    var scruffDizzyIntensity = Spring1D(0)
    private(set) var scruffShakeDuration: CGFloat = 0
    private var scruffShakeDirection = CGVector.zero
    private var scruffShakeLastReversal: CGFloat = -100
    private var scruffDizzyTimer: CGFloat = 0
    private var fastMouseDuration: CGFloat = 0
    private var dizzyTimer: CGFloat = 0
    private var fastTypeAccum: CGFloat = 0
    private var angerBurstTimer: CGFloat = 0
    private var angerCooldown: CGFloat = 0
    var mouseOffset = Spring2D(.zero)
    var mousePressLeft = Spring1D(0)
    var mousePressRight = Spring1D(0)
    var mousePressMiddle = Spring1D(0)

    // Graphics Tablet & Stylus state (auto-activates when a tablet/pen is connected or forced on!)
    static func tabletQuadPoint(u: CGFloat, v: CGFloat) -> CGPoint {
        let tl = CGPoint(x: 18, y: 235), tr = CGPoint(x: 94, y: 240)
        let bl = CGPoint(x: 13, y: 284), br = CGPoint(x: 91, y: 289)
        let topX = tl.x + (tr.x - tl.x) * u
        let topY = tl.y + (tr.y - tl.y) * u
        let botX = bl.x + (br.x - bl.x) * u
        let botY = bl.y + (br.y - bl.y) * u
        return CGPoint(x: topX + (botX - topX) * v, y: topY + (botY - topY) * v)
    }

    struct TabletStrokePoint {
        var point: CGPoint
        var age: CGFloat
    }

    private(set) var isTabletActive = false
    var tabletNib = Spring2D(CGPoint(x: 60, y: 261))
    var tabletPenPress = Spring1D(0)
    var tabletPenTilt = Spring1D(0)
    var tabletTrail: [TabletStrokePoint] = []

    // Trackpad (replaces the mouse while a trackpad is in use; the keyboard stays)
    /// u = 0…1 across the pad, v = 0…1 from its back edge to its front edge. The whole pad is
    /// tilted clockwise so it sits angled the way the mouse did.
    static func trackpadQuadPoint(u: CGFloat, v: CGFloat) -> CGPoint {
        let tl = CGPoint(x: 19, y: 236), tr = CGPoint(x: 96, y: 241)
        let bl = CGPoint(x: 13, y: 283), br = CGPoint(x: 92, y: 289)
        let topX = tl.x + (tr.x - tl.x) * u
        let topY = tl.y + (tr.y - tl.y) * u
        let botX = bl.x + (br.x - bl.x) * u
        let botY = bl.y + (br.y - bl.y) * u
        let p = CGPoint(x: topX + (botX - topX) * v, y: topY + (botY - topY) * v)
        let center = CGPoint(x: (tl.x + tr.x + bl.x + br.x) / 4, y: (tl.y + tr.y + bl.y + br.y) / 4)
        let dx = p.x - center.x, dy = p.y - center.y
        let tilt = 15 * CGFloat.pi / 180
        return CGPoint(x: center.x + dx * cos(tilt) - dy * sin(tilt),
                       y: center.y + dx * sin(tilt) + dy * cos(tilt))
    }
    /// Where a pointer position lands on the glass. Both inputs are 0…1 across the screen, y measured from
    /// the top. The pad is the cat's, seen from across the desk like the keyboard: screen right is the pad's
    /// left and the top of the screen is its near edge.
    static func trackpadTouch(screenX: CGFloat, fromTop: CGFloat) -> CGPoint {
        trackpadQuadPoint(u: 0.88 - screenX * 0.76, v: 0.86 - fromTop * 0.72)
    }
    private(set) var isTrackpadActive = false
    /// Where the pointer is on the glass: the touch point the paw follows.
    var trackpadNib = Spring2D(CGPoint(x: 55, y: 262))
    private(set) var scruffStartedHoldingPen = false
    private(set) var scruffPenStartNib = CGPoint(x: 60, y: 261)
    private(set) var scruffPenStartAngle: CGFloat = -2.45

    // Standard cats share one pen geometry in both the desk and carried poses so paw grips the barrel middle.
    static let stylusBarrelGripDistance: CGFloat = 22.0
    static let stylusGripOffsetX: CGFloat = -5.0
    static let stylusBaseAngle: CGFloat = -2.45
    var stylusAngle: CGFloat { Self.stylusBaseAngle + tabletPenTilt.value }
    var stylusPawGrip: CGPoint {
        let nib = tabletNib.point
        return CGPoint(
            x: nib.x + cos(stylusAngle) * Self.stylusBarrelGripDistance - Self.stylusGripOffsetX,
            y: nib.y + sin(stylusAngle) * Self.stylusBarrelGripDistance
        )
    }

    // Paw mode flags (for crisp outline & posture rendering)
    private(set) var leftPawOnMouse = false
    private(set) var leftPawTyping = false
    private(set) var rightPawTyping = false

    // Keycap glow & press depths
    var keyGlow: [PhysicalKey: CGFloat] = [:]
    var floatingKeycaps: [FloatingKeycap] = []
    var sparkles: [PurrSparkle] = []
    private var nextBadgeID = 1
    private var badgeCascadeIndex = 0
    private var lastBadgeTime: CFTimeInterval = 0

    // Time & blink
    private(set) var time: CGFloat = 0
    private(set) var tailPhase: CGFloat = 0
    private var nextBlinkTime: CGFloat = 3.2
    private(set) var blinkProgress: CGFloat = 0 // 0 = open, 1 = closed
    private(set) var isBlinking = false
    private var blinkTimer: CGFloat = 0

    // Petting state
    private(set) var petHeadIntensity: CGFloat = 0  // 0..1 -> happy closed lime lines
    private(set) var petBodyIntensity: CGFloat = 0  // 0..1 -> blissful half-squint
    private(set) var totalPetSessions: Int = UserDefaults.standard.integer(forKey: "KuroCat.PetCount")
    private var petStrokeAccumulator: CGFloat = 0
    private var lastPetTime: CFTimeInterval = 0
    private var isCurrentlyPetting = false
    private var petCursorCanvasPos: CGPoint = .zero
    private var petSparkleCooldown: CGFloat = 0

    // Sleepy idle state
    private(set) var sleepiness: CGFloat = 0 // 0 = awake, 1 = napping
    var isMusicPlaying: Bool = false

    // ---- Companion routine (CompanionRoutine.swift, the twin of shared/CompanionRoutine.hpp)
    /// A music workstation is in front: headphones on and paws tapping along.
    var isComposing = false
    /// Red-dot toy; x / y are in canvas units.
    var laser = Companion.LaserToy()
    /// A paw is striking at the dot right now.
    private(set) var laserPouncing = false
    /// 1 -> 0 over 0.75 s after new input wakes a dozing cat.
    private(set) var wakeStartle: CGFloat = 0
    /// Reminder after long uninterrupted typing.
    var rest = Companion.RestReminder()
    /// True for one frame when a reminder fires.
    private(set) var restReminderDue = false
    private var companionRng = Companion.Rng()
    private var companionRngSeeded = false
    private var wakeStartleState = Companion.WakeStartle()
    private var fidgets = Companion.IdleFidgets()
    private var lastActivityStamp: CFTimeInterval = 0
    private var hasActivityStamp = false
    private var restTiredTimer: CGFloat = 0
    private var laserPounceTimer: CGFloat = 0
    private var laserPounceLeft = true
    private var laserPounceTarget = CGPoint(x: 184, y: 240)
    private var composeBeat = -1
    private var nightCheckTime: CFTimeInterval = -1e9
    private var nightNow = false

    /// True while the companion routine animates on its own, so the app keeps drawing frames.
    var companionAnimating: Bool {
        laser.active || wakeStartle > 0.01 || fidgets.kind != .none || restTiredTimer > 0
    }

    var fidgetKind: Companion.FidgetKind { fidgets.kind }

    /// Starts the red-dot toy from the menu. Typing or dragging ends it by itself.
    func startLaserToy() {
        seedCompanionRng(now: ProcessInfo.processInfo.systemUptime)
        laser.start(rng: &companionRng)
    }

    private func seedCompanionRng(now: CFTimeInterval) {
        guard !companionRngSeeded else { return }
        companionRng = Companion.Rng(seed: UInt32(truncatingIfNeeded: Int64(now * 1000)) | 1)
        companionRngSeeded = true
    }

    /// The bedtime window is checked once a minute: the hour is all that matters.
    private func isNightNow(now: CFTimeInterval) -> Bool {
        if now - nightCheckTime >= 60 {
            nightCheckTime = now
            nightNow = Companion.isNightHour(CatSettings.shared.nightMode, Calendar.current.component(.hour, from: Date()))
        }
        return nightNow
    }
    var gamepad = GamepadPose()
    private var lastGamepadActivity: CFTimeInterval = 0
    private var hadGamepad = false
    var gamepadConnected: Bool { gamepad.layout != 0 }
    var holdsGamepad: Bool {
        gamepadConnected && scruffDrag.value <= 0.005 && lieIntensity.value <= 0.22 && sleepiness < 0.45 && dizzyIntensity.value <= 0.10
    }
    private(set) var musicIntensity: CGFloat = 0 // 0 = no headphones, 1 = wearing headphones & vibing
    private(set) var musicPhase: CGFloat = 0     // continuous beat phase (~112 BPM)
    private(set) var yawnAmount: CGFloat = 0 // 0 = closed, 1 = peak wide yawn before sleep
    private var yawnTimer: CGFloat = 0
    private(set) var isYawning = false
    private var hasYawnedThisIdle = false
    private var sleepZCooldown: CGFloat = 0

    // Recent key memory so fast single taps linger visibly (~140ms)
    private var recentLeftKey: (key: PhysicalKey, time: CFTimeInterval)?
    private var recentRightKey: (key: PhysicalKey, time: CFTimeInterval)?
    private var lastTypedPoint: CGPoint?

    // Video-2 Xiao Douni independent signed slap arm springs (-1 = slammed on key, 0 = ready, +1 = high windup)
    var douniSlapSide: Int = 0
    var douniSlapTimer: CGFloat = 0
    var douniLastLeftKeyTime: CFTimeInterval = -10
    var douniLastRightKeyTime: CFTimeInterval = -10
    var douniLeftRaise = Spring1D(0)
    var douniRightRaise = Spring1D(0)
    var douniLeftKeyTarget = Spring2D(CGPoint(x: 318, y: 422))
    var douniRightKeyTarget = Spring2D(CGPoint(x: 512, y: 462))
    var douniMouseBlend = Spring1D(0)
    var douniLoafBlend = Spring1D(0)
    var scruffHoldTime: CGFloat = 0
    var scruffDropTimer: CGFloat = 0
    // Disney 12-principles tactile keyboard impact recoil, tilt shudder & keycap spark burst
    var kbImpactY = Spring1D(0)
    var kbImpactTilt = Spring1D(0)
    var kbSparkTimer: CGFloat = 0
    var kbSparkKey: PhysicalKey? = nil

    // Controlled visual state overrides driven by installed `.kuroplugin` v1 plugins (all default to inactive/neutral).
    var pluginOpacityTarget: CGFloat = 1.0
    var pluginOpacityTransitionMs: CGFloat = 220.0
    var pluginOpacity: CGFloat = 1.0
    var pluginPrivacyCover = false
    /// 0 = none, 1 = paws (both paws cover eyes), 2 = peek (left paw covers left eye, right peeks), 3 = closedEyes
    var pluginPrivacyStyle: Int = 0
    var pluginFrontPawCoverProgress: CGFloat = 0.0
    /// Idle fidget (washing, scratching behind the ear) with a paw up at the head.
    /// > 0: that foreleg is drawn in front of the face.
    var fidgetPawOverlay: CGFloat = 0.0
    /// Which foreleg: -1 = left, 1 = right.
    var fidgetPawSide: CGFloat = -1.0
    /// 0...1 eyes shut while washing.
    var fidgetEyeClose: CGFloat = 0.0
    var pluginEarFold: CGFloat = 0.0
    /// 0 = normal, 1 = focused, 2 = happy, 3 = excited
    var pluginMood: Int = 0

    func triggerPluginBounce() {
        headOffsetY.velocity -= 130
        bodySquash.velocity += 2.0
    }

    var passwordFieldFocused = false {
        didSet {
            if passwordFieldFocused && !oldValue {
                floatingKeycaps.removeAll()
                keyGlow.removeAll()
                kbSparkTimer = 0
            }
        }
    }

    // Computed eye closure (0 = wide open, 0.55 = half squint, 1 = fully closed)
    var effectiveEyeClosure: CGFloat {
        let petClose = max(petHeadIntensity * 1.0, petBodyIntensity * 0.62)
        let sleepClose = max(sleepiness * 0.92, yawnAmount * 0.96)
        let privacyClose = (passwordFieldFocused && !(pluginPrivacyCover && pluginPrivacyStyle == 2))
            || (pluginPrivacyCover && pluginPrivacyStyle == 3)
        return privacyClose ? 1 : min(1.0, max(blinkProgress, max(petClose, max(sleepClose, fidgetEyeClose))))
    }

    /// Where the paw of the wash / ear-scratch fidget rubs: between its resting spot on the
    /// keyboard and the point beside the head that `IdleFidgets` asks for.
    func fidgetPawTarget(_ rest: CGPoint) -> CGPoint {
        let u = max(0, min(1, fidgets.pawLift))
        let t = u * u * (3 - 2 * u)
        let beside = CGPoint(x: CatPhysics.seatAnchor.x + bodyShiftX.value + fidgets.pawX,
                             y: 126 + headOffsetY.value + headPitch.value * 4.8 + fidgets.pawY)
        return CGPoint(x: rest.x + (beside.x - rest.x) * t, y: rest.y + (beside.y - rest.y) * t)
    }

    var breathingOffset: CGFloat { sin(time * 2.1) * 1.6 }

    /// True when eyes should draw the signature glowing lime horizontal closed-eye lines
    var isHappyClosedEyes: Bool {
        let pwClose = passwordFieldFocused && !(pluginPrivacyCover && pluginPrivacyStyle == 2)
        let happyMood = pluginMood == 2 && sleepiness < 0.45 && angerIntensity.value < 0.15 && dizzyIntensity.value < 0.15
        return pwClose || (pluginPrivacyCover && pluginPrivacyStyle == 3) || petHeadIntensity > 0.45 || happyMood
            || fidgetEyeClose > 0.5  // washing with the eyes shut: content
    }

    var isBlissfulSquint: Bool {
        petBodyIntensity > 0.35 && !isHappyClosedEyes
    }

    // MARK: - Input Hooks

    func triggerKeyDown(_ key: PhysicalKey, at timestamp: CFTimeInterval? = nil, badgeLabel: String? = nil) {
        let now = timestamp ?? CACurrentMediaTime()
        let vk = key.visualKey
        keyGlow[vk] = 1.0

        let pt = KeyboardLayout.canvasPoint(for: vk)
        lastTypedPoint = pt

        // Snap memory to the appropriate paw with lively bounce velocity
        let active = InputEngine.shared.activeKeys
        let leftHeld = active.contains { $0.prefersLeftPaw }
        let rightHeld = active.contains { !$0.prefersLeftPaw }

        if key.prefersLeftPaw {
            recentLeftKey = (vk, now)
            leftPaw.y.velocity -= 180
        } else if !rightHeld || !leftHeld {
            recentRightKey = (vk, now)
            rightPaw.y.velocity -= 180
        } else {
            recentRightKey = (vk, now)
            rightPaw.y.velocity -= 180
        }

        // Expressive micro-reactions
        if CatSettings.shared.activeSkin.typingStyle == .douni {
            let keyPt = KeyboardLayout.v2KeyCellCenter(for: vk)
            let useLeft = vk.prefersLeftPaw
            douniSlapSide = useLeft ? 0 : 1
            douniSlapTimer = 0.28
            douniMouseBlend.target = 0
            if douniMouseBlend.value > 0.05 {
                douniMouseBlend.velocity = min(douniMouseBlend.velocity, -14.0)
            }
            douniLoafBlend.target = 0
            let angerBoost: CGFloat = 1.0 + max(0, min(1, angerIntensity.value)) * 0.35
            if useLeft {
                let chordOther = (now - douniLastRightKeyTime) < 0.035
                douniLastLeftKeyTime = now
                douniLeftKeyTarget.target = keyPt
                // Independent signed spring (-1 = slam on keycap, +1 = flung high):
                // On rapid same-side repeat, visibly pop up (+0.50) then whip down so EVERY keystroke re-slaps cleanly!
                if douniLeftRaise.value < -0.15 {
                    douniLeftRaise.value = 0.50
                    douniLeftRaise.velocity = -15.5 * angerBoost
                } else {
                    douniLeftRaise.velocity = -22.0 * angerBoost
                }
                douniLeftRaise.target = -1.0
                if !chordOther {
                    douniRightRaise.target = 1.02
                    douniRightRaise.velocity = max(douniRightRaise.velocity + 6.0, 17.0 * angerBoost)
                }
                leftPaw.y.velocity += 220
            } else {
                let chordOther = (now - douniLastLeftKeyTime) < 0.035
                douniLastRightKeyTime = now
                douniRightKeyTarget.target = keyPt
                if douniRightRaise.value < -0.15 {
                    douniRightRaise.value = 0.50
                    douniRightRaise.velocity = -15.5 * angerBoost
                } else {
                    douniRightRaise.velocity = -22.0 * angerBoost
                }
                douniRightRaise.target = -1.0
                if !chordOther {
                    douniLeftRaise.target = 1.02
                    douniLeftRaise.velocity = max(douniLeftRaise.velocity + 6.0, 17.0 * angerBoost)
                }
                rightPaw.y.velocity += 220
            }
            // Disney Squash & Stretch + Impact Recoil + Secondary Action on keyboard, cord & ears!
            kbImpactY.velocity += 24.0 * angerBoost
            kbImpactTilt.velocity += (useLeft ? -10.5 : 10.5) * angerBoost
            kbSparkTimer = 0.14
            kbSparkKey = vk
            bodySquash.velocity -= 2.2
            headOffsetY.velocity += 44
            earTwitch.velocity += (useLeft ? -6.5 : 6.5)
            headTilt.velocity += (useLeft ? -2.8 : 2.8)
            pupilScale.target = 1.24
        } else {
            bodySquash.velocity -= 1.3
            earTwitch.velocity += (key.prefersLeftPaw ? -3.8 : 3.8)
            headTilt.velocity += (key.prefersLeftPaw ? -1.4 : 1.4)
            pupilScale.target = 1.16
        }

        // Wake up immediately
        sleepiness = 0

        // Spawn floating keycap badge
        if CatSettings.shared.showKeyBadges {
            spawnFloatingKeycap(label: badgeLabel ?? key.badgeLabel, near: pt, now: now)
        }
    }

    func triggerMouseClick(button: Int, isDown: Bool) {
        sleepiness = 0
        if isDown {
            let now = CACurrentMediaTime()
            if CatSettings.shared.activeSkin.renderStyle == .douni || CatSettings.shared.activeSkin.renderStyle == .beagle {
                douniSlapTimer = 0
                douniLeftRaise.target = 0
                douniRightRaise.target = 0
                douniLoafBlend.target = 0
                douniMouseBlend.target = 1.0
            }
            if button == 0 {
                mousePressLeft.target = 1.0
                mousePressLeft.value = max(mousePressLeft.value, 0.35)
                leftPaw.y.velocity += 130
            } else if button == 1 {
                mousePressRight.target = 1.0
                mousePressRight.value = max(mousePressRight.value, 0.35)
                leftPaw.y.velocity += 110
            } else {
                mousePressMiddle.target = 1.0
                mousePressMiddle.value = max(mousePressMiddle.value, 0.35)
                leftPaw.y.velocity += 120
            }
            pupilScale.target = 1.12
            earTwitch.velocity -= 2.2
            if CatSettings.shared.showMouseBadges {
                let label = button == 0 ? L("左键", "LMB", "ЛКМ") : (button == 1 ? L("右键", "RMB", "ПКМ") : L("中键", "MMB", "СКМ"))
                let pt = CGPoint(
                    x: CatPhysics.mouseBaseCenter.x + mouseOffset.point.x,
                    y: CatPhysics.mouseBaseCenter.y + mouseOffset.point.y - 6
                )
                spawnFloatingKeycap(label: label, near: pt, now: now)
            }
        } else {
            if button == 0 { mousePressLeft.target = 0 }
            else if button == 1 { mousePressRight.target = 0 }
            else { mousePressMiddle.target = 0 }
        }
    }

    /// Called by OverlayWindow when the user drags the cat window (triggers scruff-pickup posture when enabled!).
    func setDragging(_ dragging: Bool, dragDx: CGFloat = 0, dragDy: CGFloat = 0) {
        let effectiveDragging = dragging && CatSettings.shared.enableDragAnimation
        let wasDragging = isScruffDragging
        isScruffDragging = effectiveDragging
        if effectiveDragging {
            if !wasDragging {
                scruffStartedHoldingPen = isTabletActive && leftPawOnMouse
                scruffPenStartNib = tabletNib.point
                scruffPenStartAngle = stylusAngle
                scruffHoldTime = 0
                scruffShakeDuration = 0
                scruffShakeDirection = .zero
                scruffShakeLastReversal = -100
                scruffDropTimer = 0
                scruffDragAccumX = 0
                scruffDragAccumY = 0
            }
            scruffDragAccumX += dragDx
            scruffDragAccumY += dragDy
            sleepiness = 0
            dizzyTimer = 0
            fastMouseDuration = 0
        } else {
            scruffDragDx = 0
            scruffDragDy = 0
            scruffDragAccumX = 0
            scruffDragAccumY = 0
            if wasDragging {
                scruffDropTimer = 0.16
                // Cute soft squash bounce when set back down (Video 1 drop settle!)
                bodySquash.velocity -= 2.4
                headOffsetY.velocity += 78
            }
        }
    }

    /// Called by the overlay window when cursor hovers near the cat's tail: whips away flexibly!
    func updateTailHover(canvasPoint cp: CGPoint?) {
        guard let cp, tailTyping.value < 0.25 else { return }
        let seatX = CatPhysics.seatAnchor.x + bodyShiftX.value
        let seatY = CatPhysics.seatAnchor.y
        let hunt = max(0, min(1, huntIntensity.value))
        let agility = max(0, min(1, tailAgility.value))
        let wag1 = sin(tailPhase) * (8.0 + hunt * 5.5 + agility * 4.0)
        let wag2 = cos(tailPhase * 1.3) * (6.0 + hunt * 4.5 + agility * 3.5)
        let huntDrop = hunt * 14.0
        let fx = tailFlick.point.x
        let fy = tailFlick.point.y
        let curl = tailCurl.value

        let root = CGPoint(x: seatX + 34, y: seatY - 6)
        let c1 = CGPoint(x: seatX + 64 + fx * 0.25, y: seatY + 2 + wag1 * 0.35 + huntDrop * 0.4 + fy * 0.22 + curl * 0.35)
        let c2 = CGPoint(x: seatX + 66 + wag2 * 0.4 + fx * 0.65 - curl * 0.45, y: seatY - 26 + wag1 * 0.7 + huntDrop + fy * 0.60 - curl * 0.55)
        let tip = CGPoint(x: seatX + 91 + wag2 * 0.5 + fx, y: seatY - 30 + wag1 * 0.85 + huntDrop + fy)

        var bestDist: CGFloat = .greatestFiniteMagnitude
        var bestPt = tip
        for t: CGFloat in [0.35, 0.58, 0.80, 1.0] {
            let u = 1 - t
            let pt = CGPoint(
                x: u*u*u*root.x + 3*u*u*t*c1.x + 3*u*t*t*c2.x + t*t*t*tip.x,
                y: u*u*u*root.y + 3*u*u*t*c1.y + 3*u*t*t*c2.y + t*t*t*tip.y
            )
            let d = hypot(pt.x - cp.x, pt.y - cp.y)
            if d < bestDist {
                bestDist = d
                bestPt = pt
            }
        }

        if bestDist < 24.0 {
            var ax = bestPt.x - cp.x
            var ay = bestPt.y - cp.y
            let len = hypot(ax, ay)
            if len < 1.0 {
                ax = 0.35
                ay = -0.94
            } else {
                ax /= len
                ay /= len
            }
            let targetX = max(-24.0, min(36.0, ax * 32.0 + (ax >= 0 ? 6.0 : -4.0)))
            let targetY = max(-44.0, min(38.0, ay * 40.0 + (ay < 0 ? -8.0 : 6.0)))
            tailFlick.target = CGPoint(x: targetX, y: targetY)
            tailCurl.target = ay >= 0 ? -18.0 : 20.0
            if tailFlickCooldown <= 0 {
                tailFlick.x.velocity += ax * 240.0
                tailFlick.y.velocity += ay * 280.0
                tailCurl.velocity += (ay >= 0 ? -150.0 : 170.0)
                earTwitch.velocity += 1.4
                tailFlickCooldown = 0.16
            }
            tailFlickHold = 0.30
            tailAgility.target = 1.0
            sleepiness = max(0, sleepiness - 0.15)
        }
    }

    /// Called by the overlay window when cursor strokes across the cat's head or body.
    func registerPetStroke(canvasPoint: CGPoint, delta: CGFloat, isHead: Bool, at timestamp: CFTimeInterval? = nil) {
        guard CatSettings.shared.petInteraction else { return }
        let now = timestamp ?? CACurrentMediaTime()
        lastPetTime = now
        petCursorCanvasPos = canvasPoint
        sleepiness = 0

        let energy = min(delta / 26.0, 0.35)
        if isHead {
            petHeadIntensity = min(1.0, petHeadIntensity + energy + 0.08)
            petBodyIntensity = max(petBodyIntensity, petHeadIntensity * 0.6)
        } else {
            petBodyIntensity = min(1.0, petBodyIntensity + energy + 0.07)
        }

        petStrokeAccumulator += delta
        if !isCurrentlyPetting && petStrokeAccumulator > 45 {
            isCurrentlyPetting = true
            totalPetSessions += 1
            UserDefaults.standard.set(totalPetSessions, forKey: "KuroCat.PetCount")
            UserDefaults.standard.synchronize()
        }

        // Gentle nuzzle toward cursor
        let dx = (canvasPoint.x - CatPhysics.seatAnchor.x) / 60.0
        headTilt.target = max(-0.18, min(0.18, dx * 0.16))
        headOffsetY.velocity += 18
    }

    private func spawnFloatingKeycap(label: String, near pt: CGPoint, now: CFTimeInterval) {
        if now - lastBadgeTime < 0.38 {
            badgeCascadeIndex = (badgeCascadeIndex + 1) % 6
        } else {
            badgeCascadeIndex = 0
        }
        lastBadgeTime = now

        // Spread fast bursts gracefully so they stay readable like "F O J F E A"
        let spreadOffsets: [CGFloat] = [-10, 14, -22, 26, 2, 36]
        let dx = spreadOffsets[badgeCascadeIndex] + CGFloat.random(in: -3...3)
        let startX = max(55, min(315, pt.x + dx * 0.45))
        let startY = pt.y - 26 - CGFloat(badgeCascadeIndex % 2) * 8

        let badge = FloatingKeycap(
            id: nextBadgeID,
            label: label,
            position: CGPoint(x: startX, y: startY),
            velocity: CGPoint(x: dx * 0.65, y: -36 - CGFloat.random(in: 0...14)),
            rotation: CGFloat.random(in: -0.07...0.07)
        )
        nextBadgeID += 1
        floatingKeycaps.append(badge)
        if floatingKeycaps.count > 16 {
            floatingKeycaps.removeFirst(floatingKeycaps.count - 16)
        }
    }

    // MARK: - 60 FPS Simulation Step

    func step(dt rawDt: CGFloat, windowFrameInScreen: CGRect, scripted: ScriptedFrameInput? = nil) {
        let engine = InputEngine.shared
        let totalDt = max(0, min(rawDt, 0.15))
        let now = scripted?.now ?? CACurrentMediaTime()
        if scripted == nil {
            engine.pollMouse(dt: totalDt, now: now)
        }
        let subSteps = totalDt > (1.0 / 28.0) ? min(4, Int(ceil(totalDt / (1.0 / 30.0)))) : 1
        let dt = totalDt / CGFloat(subSteps)
        for _ in 0..<subSteps {
            stepSingle(dt: dt, now: now, windowFrameInScreen: windowFrameInScreen, scripted: scripted)
        }
    }

    private func stepSingle(dt: CGFloat, now: CFTimeInterval, windowFrameInScreen: CGRect, scripted: ScriptedFrameInput?) {
        time += dt

        let engine = InputEngine.shared
        let kpm = CGFloat(engine.currentKPM)
        let activeSkin = CatSettings.shared.activeSkin
        updateSkinSwap(activeSkin, dt: dt)
        let activeKeys = passwordFieldFocused ? [] : (scripted?.activeKeys ?? engine.activeKeys)
        let orderedKeys = passwordFieldFocused ? [] : (scripted?.orderedKeys ?? engine.pressedOrder)
        let curMouseVel = scripted?.mouseVelocity ?? engine.mouseVelocity
        let curMouseLoc = scripted?.mouseScreenPos ?? engine.lastMouseLocation
        let curLeftMouse = scripted?.leftMouseDown ?? engine.leftMouseDown
        let curRightMouse = scripted?.rightMouseDown ?? engine.rightMouseDown
        let curOtherMouse = scripted?.otherMouseDown ?? engine.otherMouseDown
        let curLastMouseMove = scripted?.lastMouseMoveTime ?? engine.lastMouseMoveTime
        let curLastMouseClick = scripted?.lastMouseClickTime ?? engine.lastMouseClickTime
        let curLastKeyTime = scripted?.lastKeyActivityTime ?? engine.lastKeyActivityTime

        // 1. Decay petting intensity gracefully when hand stops moving
        if now - lastPetTime > 0.28 {
            petHeadIntensity = max(0, petHeadIntensity - dt * 1.4)
            petBodyIntensity = max(0, petBodyIntensity - dt * 1.2)
            if petHeadIntensity < 0.05 && petBodyIntensity < 0.05 {
                isCurrentlyPetting = false
                petStrokeAccumulator = 0
            }
        } else if (petHeadIntensity > 0.55 || petBodyIntensity > 0.55) {
            petSparkleCooldown -= dt
            if petSparkleCooldown <= 0 {
                petSparkleCooldown = 0.42
                let sx = CatPhysics.seatAnchor.x + CGFloat.random(in: -44...44)
                let sy = 88 + CGFloat.random(in: -14...18)
                sparkles.append(PurrSparkle(
                    position: CGPoint(x: sx, y: sy),
                    velocity: CGPoint(x: CGFloat.random(in: -10...10), y: -24),
                    isSleepZ: false
                ))
            }
        }

        // 2. Sleepy idle detection (+ cute yawn right before drifting off to sleep!)
        if gamepadConnected && (!hadGamepad || gamepad.keys != 0 || abs(gamepad.x)+abs(gamepad.y) > 0.04) {
            lastGamepadActivity = now
        }
        hadGamepad = gamepadConnected
        let lastAnyActivity = max(max(curLastKeyTime, curLastMouseMove), max(lastPetTime,lastGamepadActivity))
        let alwaysHunt = CatSettings.shared.alwaysHunt
        let idleSeconds = !alwaysHunt && lastAnyActivity > 0 ? (now - lastAnyActivity) : 0
        let idle: CGFloat = CGFloat(idleSeconds)

        // Bedtime window: at night the cat gets sleepy much sooner.
        let sleepy = Companion.sleepThresholds(night: isNightNow(now: now))

        // New input that wakes a dozing cat gives a short startle instead of a slow drift awake.
        seedCompanionRng(now: now)
        if hasActivityStamp, lastAnyActivity > lastActivityStamp,
           wakeStartleState.onActivity(sleepiness: sleepiness) {
            earTwitch.velocity += 9
            headOffsetY.velocity += 26
            bodySquash.velocity -= 5.5
        }
        lastActivityStamp = lastAnyActivity
        hasActivityStamp = true
        wakeStartleState.step(dt: dt, sleepiness: sleepiness)
        wakeStartle = wakeStartleState.amount

        if activeKeys.isEmpty && idle > sleepy.yawnAfter && !isYawning && !hasYawnedThisIdle {
            isYawning = true
            hasYawnedThisIdle = true
            yawnTimer = 0
        }
        if !activeKeys.isEmpty || idleSeconds < 5 {
            isYawning = false
            hasYawnedThisIdle = false
            yawnAmount = max(0, yawnAmount - dt * 6.0)
        } else if isYawning {
            yawnTimer += dt
            if yawnTimer < 0.65 {
                let u = yawnTimer / 0.65
                yawnAmount = u * u * (3 - 2 * u)
            } else if yawnTimer < 1.55 {
                yawnAmount = 1.0
            } else if yawnTimer < 2.35 {
                let u = (2.35 - yawnTimer) / 0.80
                yawnAmount = u * u * (3 - 2 * u)
            } else {
                yawnAmount = 0
                isYawning = false
            }
        } else {
            yawnAmount = max(0, yawnAmount - dt * 4.0)
        }
        if restTiredTimer > 0 {
            // Rest reminder: the cat lies down for a moment to say there has been enough typing.
            restTiredTimer = max(0, restTiredTimer - dt)
            sleepiness += (0.75 - sleepiness) * min(1.0, dt * 4.0)
        } else if activeKeys.isEmpty && idle > sleepy.sleepAfter {
            let targetSleep = min(1.0, (idle - sleepy.sleepAfter) / sleepy.sleepRamp)
            sleepiness += (targetSleep - sleepiness) * dt * 1.5
            if sleepiness > 0.8 {
                sleepZCooldown -= dt
                if sleepZCooldown <= 0 {
                    sleepZCooldown = 2.6
                    sparkles.append(PurrSparkle(
                        position: CGPoint(x: CatPhysics.seatAnchor.x + 42, y: 100),
                        velocity: CGPoint(x: 12, y: -18),
                        isSleepZ: true
                    ))
                }
            }
        } else {
            sleepiness = max(0, sleepiness - dt * 5.0)
        }

        // 2b. Fast Mouse Movement -> Hunting / Stalking Mode (dilated round boba pupils + low crouch!)
        // Sustained > 10s of rapid mouse shaking -> Dizzy spiral eyes & slump beside keyboard!
        // Red-dot toy: the cat hunts the dot and strikes when it pauses. Real typing, dragging and
        // password fields always come first and end the game.
        if laser.active && (!activeKeys.isEmpty || isScruffDragging || passwordFieldFocused) { laser.stop() }
        if laser.active {
            let strike = laser.step(dt: dt, rng: &companionRng)
            if laser.finished {
                petBodyIntensity = max(petBodyIntensity, 0.9) // played itself tired: purrs
            } else if strike {
                laserPounceTimer = 0.42
                laserPounceLeft = laser.x <= CatPhysics.seatAnchor.x
                laserPounceTarget = CGPoint(x: laser.x, y: laser.y)
                earTwitch.velocity += 4
            }
        }
        laserPounceTimer = max(0, laserPounceTimer - dt)
        laserPouncing = laser.active && laserPounceTimer > 0

        let mouseSpeed = hypot(curMouseVel.dx, curMouseVel.dy)
        if alwaysHunt {
            huntIntensity.target = 1
            fastMouseDuration = 0
            dizzyTimer = 0
        } else if laser.active {
            huntIntensity.target = 1
            fastMouseDuration = 0
            dizzyTimer = 0
            sleepiness = 0
        } else if !isScruffDragging && dizzyTimer <= 0 && mouseSpeed > 1500 && petHeadIntensity < 0.25 && petBodyIntensity < 0.25 {
            // Only rapid mouse shaking/flicking triggers hunting dilation (ignore casual movement)
            let boost = min(1.0, (mouseSpeed - 1500) / 1800.0)
            huntIntensity.target = min(1.0, huntIntensity.target + (0.40 + boost * 1.25) * dt)
            sleepiness = 0
        } else {
            // Calm down quickly once cursor stops darting
            huntIntensity.target = max(0.0, huntIntensity.target - dt * 1.15)
        }
        huntIntensity.step(dt: dt, stiffness: 85, damping: 16)
        let hunt = max(0, min(1, huntIntensity.value))

        if !alwaysHunt && !laser.active && !isScruffDragging && dizzyTimer <= 0 && hunt > 0.42 {
            fastMouseDuration += dt
            if fastMouseDuration >= 10.0 {
                dizzyTimer = 6.0
                fastMouseDuration = 0
                huntIntensity.target = 0
                sleepiness = 0
            }
        } else if dizzyTimer <= 0 {
            fastMouseDuration = max(0, fastMouseDuration - dt * 1.5)
        }
        if dizzyTimer > 0 {
            dizzyTimer = max(0, dizzyTimer - dt)
            dizzyIntensity.target = 1.0
            dizzyPhase += dt * 7.5
        } else if fastMouseDuration > 6.8 {
            // Stage 2 (6.8s -> 10.0s): Pre-dizzy warning — stars appear first, then spiral eyes & upright wobble!
            let pre = min(1.0, (fastMouseDuration - 6.8) / 3.2)
            dizzyIntensity.target = pre * 0.48
            dizzyPhase += dt * 7.5
        } else {
            dizzyIntensity.target = 0.0
        }
        dizzyIntensity.step(dt: dt, stiffness: 75, damping: 14)
        let dizzy = max(0, min(1, dizzyIntensity.value))

        // Scruff shake dizzy (spiral eyes only; does not collapse onto keyboard)
        if isScruffDragging && dt > 0 {
            let speed = hypot(scruffDragDx, scruffDragDy) / max(dt, 1.0 / 120.0)
            if speed > 420 && hypot(scruffDragDx, scruffDragDy) > 3.5 {
                let len = hypot(scruffDragDx, scruffDragDy)
                let dir = CGVector(dx: scruffDragDx / len, dy: scruffDragDy / len)
                let dot = dir.dx * scruffShakeDirection.dx + dir.dy * scruffShakeDirection.dy
                if dot < -0.25 { scruffShakeLastReversal = time }
                scruffShakeDirection = dir
            }
            if speed > 650 && time - scruffShakeLastReversal < 0.65 {
                scruffShakeDuration = min(1.2, scruffShakeDuration + dt)
            } else {
                scruffShakeDuration = max(0, scruffShakeDuration - dt * 0.45)
            }
            if scruffShakeDuration >= 1.2 {
                scruffDizzyTimer = 2.5
                scruffShakeDuration = 0.96
            }
        } else {
            scruffShakeDuration = 0
        }
        scruffDizzyTimer = max(0, scruffDizzyTimer - dt)
        scruffDizzyIntensity.target = scruffDizzyTimer > 0 ? 1.0 : 0.0
        scruffDizzyIntensity.step(dt: dt, stiffness: 75, damping: 14)
        if scruffDizzyIntensity.value > 0.01 && dizzyTimer <= 0 && fastMouseDuration <= 6.8 {
            dizzyPhase += dt * 7.5
        }

        // 2c. Scruff-drag pickup, idle lie-on-keyboard, and episodic low-frequency fast-typing anger
        if !CatSettings.shared.enableDragAnimation && isScruffDragging {
            isScruffDragging = false
        }
        if isScruffDragging {
            scruffHoldTime += dt
            scruffDropTimer = 0
            let frameScale = (1.0 / 60.0) / max(dt, 1.0 / 120.0)
            let instDx = scruffDragAccumX * frameScale
            let instDy = scruffDragAccumY * frameScale
            scruffDragAccumX = 0
            scruffDragAccumY = 0
            scruffDragDx = scruffDragDx * 0.52 + instDx * 0.85
            scruffDragDy = scruffDragDy * 0.52 + instDy * 0.85
        } else {
            scruffDropTimer = max(0, scruffDropTimer - dt)
            if scruffDrag.value < 0.02 { scruffHoldTime = 0 }
            scruffDragDx *= 0.80
            scruffDragDy *= 0.80
        }
        scruffDrag.target = isScruffDragging ? 1.0 : 0.0
        // Positive scruffSwing when dragged right (+dx) rotates dangling tips left (trailing behind motion)
        scruffSwing.target = isScruffDragging ? 0.92 * tanh(scruffDragDx / 18.0) : 0.0
        // Positive scruffSwingY when dragged up (-dy) stretches limbs/tail down; negative when dragged down floats them up
        scruffSwingY.target = isScruffDragging ? 0.78 * tanh(-scruffDragDy / 18.0) : 0.0
        scruffTailSwing.target = isScruffDragging ? 1.22 * tanh(scruffDragDx / 16.0) : 0.0
        scruffDrag.step(dt: dt, stiffness: 190, damping: 17)
        if !isScruffDragging && scruffDrag.value < 0.005 { scruffStartedHoldingPen = false }
        scruffSwing.step(dt: dt, stiffness: 92, damping: 7.4)
        scruffSwingY.step(dt: dt, stiffness: 108, damping: 8.4)
        scruffTailSwing.step(dt: dt, stiffness: 58, damping: 5.2)
        let scruff = max(0, min(1, scruffDrag.value))

        lieIntensity.target = (!isScruffDragging && dizzyTimer <= 0 && sleepiness > 0.65)
            ? min(1.0, (sleepiness - 0.65) / 0.30) : 0.0
        lieIntensity.step(dt: dt, stiffness: 55, damping: 14)
        let lie = max(0, min(1, lieIntensity.value))

        // Low-frequency episodic anger: ~3.2s of brisk typing (>= 260 KPM) triggers a brief ~4.2s grumpy burst,
        // followed by a ~28s cooldown so fast typists get occasional cute anger without staying angry non-stop!
        if !CatSettings.shared.enableAnger || isScruffDragging || dizzyTimer > 0 || laser.active {
            fastTypeAccum = 0
            angerBurstTimer = 0
            angerCooldown = max(0, angerCooldown - dt)
            angerIntensity.target = 0.0
        } else if angerBurstTimer > 0 {
            let sootheMul: CGFloat = (petHeadIntensity > 0.25 || petBodyIntensity > 0.25 || kpm < 80) ? 2.6 : 1.0
            angerBurstTimer = max(0, angerBurstTimer - dt * sootheMul)
            angerIntensity.target = min(1.0, angerBurstTimer / 0.7)
        } else {
            if angerCooldown > 0 {
                angerCooldown = max(0, angerCooldown - dt)
                fastTypeAccum = max(0, fastTypeAccum - dt * 1.2)
            } else if kpm >= 260 {
                let speedFactor = min(1.8, 0.75 + (kpm - 260.0) / 220.0)
                fastTypeAccum += dt * speedFactor
                if fastTypeAccum >= 3.2 {
                    angerBurstTimer = 4.2
                    angerCooldown = 28.0 + CGFloat(Int(time * 13) % 9) - 4.0 // 24..32s cooldown
                    fastTypeAccum = 0
                }
            } else {
                fastTypeAccum = max(0, fastTypeAccum - dt * 0.9)
            }
            angerIntensity.target = 0.0
        }
        angerIntensity.step(dt: dt, stiffness: 70, damping: 14)
        let anger = max(0, min(1, angerIntensity.value))

        // Idle fidgets while waiting for the user.
        let companionSkin = CatSettings.shared.activeSkin
        let allowGroom = !(companionSkin.typingStyle == .douni || companionSkin.renderStyle == .douni || companionSkin.renderStyle == .beagle)
        let fidgetAllowed = CatSettings.shared.idleFidgets && !laser.active && activeKeys.isEmpty
            && !isScruffDragging && !passwordFieldFocused && dizzy <= 0.05 && hunt <= 0.2 && anger <= 0.05
            && sleepiness <= 0.05 && lie <= 0.1 && petHeadIntensity <= 0.1 && petBodyIntensity <= 0.1
            && musicIntensity <= 0.1 && !holdsGamepad
        fidgets.step(dt: dt, idleSec: idle, allowed: fidgetAllowed, allowGroom: allowGroom, rng: &companionRng)
        if fidgets.earImpulse != 0 { earTwitch.velocity += fidgets.earImpulse }
        fidgetEyeClose = fidgets.eyeClose
        fidgetPawOverlay = fidgets.pawOverFace ? fidgets.pawLift : 0
        fidgetPawSide = fidgets.pawSide

        // Rest reminder after long uninterrupted typing.
        let typingForRest = curLastKeyTime > 0 && (now - curLastKeyTime) < 30
        restReminderDue = rest.step(dt: dt, typing: typingForRest && !passwordFieldFocused,
                                    reminderMinutes: CatSettings.shared.restReminderMinutes)
        if restReminderDue { restTiredTimer = 2.8 }

        // 3. Determine limb targets (Left Paw, Right Paw, 3rd-Key Hind Foot!)
        let tapHoldWindow: CFTimeInterval = 0.14
        let mouseButtonHeld = curLeftMouse || curRightMouse || curOtherMouse
        let mouseRecent = (now - curLastMouseMove < 2.2) || mouseButtonHeld
        let mouseActivelyUsed = (now - curLastMouseMove < 0.75) || mouseButtonHeld

        // Partition active keys
        var leftCandidates: [PhysicalKey] = []
        var rightCandidates: [PhysicalKey] = []
        for k in orderedKeys {
            if k.prefersLeftPaw { leftCandidates.append(k) }
            else { rightCandidates.append(k) }
        }

        var leftKey: PhysicalKey? = leftCandidates.last
        var rightKey: PhysicalKey? = rightCandidates.last
        var footKey: PhysicalKey? = nil

        // If 2+ keys are pressed on the same side, let the free paw help —
        // UNLESS viewer-left paw (cat's right hand) is actively driving the mouse!
        if leftKey == nil && rightCandidates.count >= 2 && !mouseActivelyUsed {
            let sorted = rightCandidates.sorted {
                KeyboardLayout.canvasPoint(for: $0).x < KeyboardLayout.canvasPoint(for: $1).x
            }
            leftKey = sorted.first
            rightKey = sorted.last
        } else if rightKey == nil && leftCandidates.count >= 2 {
            let sorted = leftCandidates.sorted {
                KeyboardLayout.canvasPoint(for: $0).x < KeyboardLayout.canvasPoint(for: $1).x
            }
            leftKey = sorted.first
            rightKey = sorted.last
        }

        // 3+ simultaneous keys (or 2+ keys while other hand is busy on the mouse!) -> HIND FOOT EASTER EGG!!
        if CatSettings.shared.footEasterEgg {
            if orderedKeys.count >= 3 {
                footKey = orderedKeys.first { $0 != leftKey && $0 != rightKey }
            } else if mouseActivelyUsed && leftKey == nil && rightCandidates.count >= 2 {
                footKey = rightCandidates.first { $0 != rightKey }
            }
        }

        // Keep quick taps visible for a tiny snappy window, and clear stale recent state once expired
        if leftKey == nil, let rec = recentLeftKey {
            if now - rec.time < tapHoldWindow {
                leftKey = rec.key
            } else {
                recentLeftKey = nil
            }
        }
        if rightKey == nil, let rec = recentRightKey {
            if now - rec.time < tapHoldWindow {
                rightKey = rec.key
            } else {
                recentRightKey = nil
            }
        }

        // Subtle mini-mouse movement driven by global cursor velocity
        let flipped = CatSettings.shared.flipHorizontal
        let rotationDeg = CatSettings.shared.rotationDeg
        let hasRot = abs(rotationDeg) > 0.05
        let rotRad = hasRot ? (rotationDeg * .pi / 180.0) : 0.0
        let flipSign: CGFloat = flipped ? -1.0 : 1.0
        let velDownY = -curMouseVel.dy
        let rotVelDx = hasRot ? (curMouseVel.dx * cos(-rotRad) - velDownY * sin(-rotRad)) : curMouseVel.dx
        let rotVelDy = hasRot ? (curMouseVel.dx * sin(-rotRad) + velDownY * cos(-rotRad)) : velDownY
        let targetMouseDx = max(-5.5, min(5.5, rotVelDx * 0.0045 * flipSign))
        let targetMouseDy = max(-4.5, min(4.5, rotVelDy * 0.0045))
        mouseOffset.target = CGPoint(x: targetMouseDx, y: targetMouseDy)
        mouseOffset.step(dt: dt, stiffness: 120, damping: 16)
        mousePressLeft.step(dt: dt, stiffness: 400, damping: 24)
        mousePressRight.step(dt: dt, stiffness: 400, damping: 24)
        mousePressMiddle.step(dt: dt, stiffness: 400, damping: 24)

        let liveMouseCenter = CGPoint(
            x: CatPhysics.mouseBaseCenter.x + mouseOffset.point.x,
            y: CatPhysics.mouseBaseCenter.y + mouseOffset.point.y
        )

        // Graphics Tablet & Stylus mode (auto-switches when tablet/pen connected!)
        let tMode = CatSettings.shared.tabletMode
        isTabletActive = (tMode == 1) || (tMode == 0 && engine.isTabletConnected)
        if isTabletActive {
            let screenFrame = engine.screenFrame(containing: curMouseLoc)
            let nx = max(0, min(1, (curMouseLoc.x - screenFrame.minX) / max(1, screenFrame.width)))
            let mappedNx = flipped ? (1.0 - nx) : nx
            let ny = max(0, min(1, 1.0 - (curMouseLoc.y - screenFrame.minY) / max(1, screenFrame.height)))
            tabletNib.target = CatPhysics.tabletQuadPoint(u: 0.25 + mappedNx * 0.64, v: 0.16 + ny * 0.68)
            tabletNib.step(dt: dt, stiffness: 240, damping: 20)
            let penDown = curLeftMouse || engine.penPressure > 0.02
            tabletPenPress.target = penDown ? max(0.65, min(1.0, engine.penPressure > 0.02 ? engine.penPressure : 0.85)) : 0.0
            tabletPenPress.step(dt: dt, stiffness: 360, damping: 22)
            tabletPenTilt.target = max(-0.22, min(0.22, curMouseVel.dx * 0.00018 * flipSign))
            tabletPenTilt.step(dt: dt, stiffness: 120, damping: 14)
        } else {
            tabletPenPress.target = 0
            tabletPenPress.step(dt: dt, stiffness: 300, damping: 22)
        }
        for i in stride(from: tabletTrail.count - 1, through: 0, by: -1) {
            tabletTrail[i].age += dt
            if tabletTrail[i].age >= 0.72 { tabletTrail.remove(at: i) }
        }

        let isDouniTyping = activeSkin.typingStyle == .douni
        let isDouniSkin = activeSkin.renderStyle == .douni
        let usesDouniDesk = isDouniSkin || activeSkin.renderStyle == .beagle

        // Trackpad mode: the pointer device becomes a trackpad while the keyboard stays (a tablet wins over it)
        let pMode = CatSettings.shared.trackpadMode
        isTrackpadActive = !isTabletActive && !usesDouniDesk && ((pMode == 1) || (pMode == 0 && engine.isTrackpadConnected))
        if isTrackpadActive {
            // The touch point mirrors where the pointer is on screen, so the paw tracks the user's finger
            let screenFrame = engine.screenFrame(containing: curMouseLoc)
            let nx = max(0, min(1, (curMouseLoc.x - screenFrame.minX) / max(1, screenFrame.width)))
            let mappedNx = flipped ? (1.0 - nx) : nx
            let ny = max(0, min(1, 1.0 - (curMouseLoc.y - screenFrame.minY) / max(1, screenFrame.height)))
            trackpadNib.target = CatPhysics.trackpadTouch(screenX: mappedNx, fromTop: ny)
            trackpadNib.step(dt: dt, stiffness: 220, damping: 24)
        }
        if isDouniTyping {
            douniSlapTimer = max(0, douniSlapTimer - dt)
            let leftHeldNow = activeKeys.contains { $0.prefersLeftPaw }
            let rightHeldNow = activeKeys.contains { !$0.prefersLeftPaw }
            if douniSlapTimer <= 0.08 {
                if !leftHeldNow {
                    douniLeftRaise.target = 0
                } else if douniLeftRaise.target > 0.2 {
                    douniLeftRaise.target = -0.85
                }
                if !rightHeldNow {
                    douniRightRaise.target = 0
                } else if douniRightRaise.target > 0.2 {
                    douniRightRaise.target = -0.85
                }
            }
            douniLeftRaise.step(dt: dt, stiffness: 680, damping: 25)
            douniRightRaise.step(dt: dt, stiffness: 680, damping: 25)
            douniLeftKeyTarget.step(dt: dt, stiffness: 820, damping: 28)
            douniRightKeyTarget.step(dt: dt, stiffness: 820, damping: 28)
            kbImpactY.target = 0
            kbImpactTilt.target = 0
            kbImpactY.step(dt: dt, stiffness: 560, damping: 16)
            kbImpactTilt.step(dt: dt, stiffness: 500, damping: 14)
            kbSparkTimer = max(0, kbSparkTimer - dt)
        } else {
            douniSlapTimer = 0
            douniLeftRaise.target = 0
            douniRightRaise.target = 0
            kbImpactY.value = 0; kbImpactTilt.value = 0; kbSparkTimer = 0
        }
        if usesDouniDesk {
            // Deliberate petting threshold for Douni; Beagle stays at desk showing Pose 2 happy blush on pet and curls to Pose 4 on sleep
            let wantsLoaf = isDouniSkin
                ? (!isScruffDragging && scruff < 0.08 && dizzy < 0.15 && hunt < 0.22
                    && (petHeadIntensity > 0.30 || isCurrentlyPetting || petBodyIntensity > 0.35 || sleepiness > 0.48))
                : (!isScruffDragging && scruff < 0.08 && (lieIntensity.value > 0.45 || sleepiness > 0.48))
            douniLoafBlend.target = wantsLoaf ? 1.0 : 0.0
            douniLoafBlend.step(dt: dt, stiffness: 52, damping: 13.5)
            let typingNow = (douniSlapTimer > 0.04 || !activeKeys.isEmpty)
            let tabletUsed = isTabletActive && (engine.isPenInProximity || curLeftMouse || mouseActivelyUsed)
            let wantsMouse = !isScruffDragging && !wantsLoaf && !typingNow && (mouseActivelyUsed || tabletUsed)
            douniMouseBlend.target = wantsMouse ? 1.0 : 0.0
            douniMouseBlend.step(dt: dt, stiffness: wantsMouse ? 280 : 460, damping: wantsMouse ? 22 : 28)
            // Keep tablet ink trail alive for Xiao Douni when drawing on the hand-drawn comic tablet!
            if isTabletActive && wantsMouse && (curLeftMouse || engine.penPressure > 0.02) {
                let nib = tabletNib.point
                let last = tabletTrail.last?.point
                if last == nil || hypot(nib.x - last!.x, nib.y - last!.y) >= 1.8 {
                    tabletTrail.append(TabletStrokePoint(point: nib, age: 0))
                    if tabletTrail.count > 28 { tabletTrail.removeFirst() }
                }
            }
        } else {
            douniLoafBlend.value = 0; douniLoafBlend.target = 0
            douniMouseBlend.value = 0; douniMouseBlend.target = 0
        }
        let douniActive = isDouniTyping && (douniSlapTimer > 0.01 || !activeKeys.isEmpty) && scruff <= 0.25 && dizzy <= 0.35 && lie <= 0.45

        // Left paw target (Video 1 chubby mid-air dangling mittens during scruff / Video 2 Douni slap / normal typing)
        if scruff > 0.24 {
            let scruffS = scruff * scruff * (3.0 - 2.0 * scruff)
            let liftSeatY = CatPhysics.seatAnchor.y - scruffS * 44.0
            let sway = scruffSwing.value * 24.0 + sin(time * 7.6) * 3.0
            let bob = cos(time * 7.6) * 2.2
            leftPaw.target = CGPoint(x: CatPhysics.seatAnchor.x + bodyShiftX.value - 20 + sway, y: liftSeatY + 24 + bob)
            leftPawTyping = true
            leftPawOnMouse = false
        } else if dizzy > 0.35 {
            // Relaxed paws staying natural inside the toppled cat frame
            leftPaw.target = CatPhysics.leftPawRest
            leftPawTyping = false
            leftPawOnMouse = false
        } else if douniActive {
            let raise = max(0, min(1.18, douniLeftRaise.value))
            let sx = CatPhysics.seatAnchor.x + bodyShiftX.value
            let downPt = leftKey.map { KeyboardLayout.canvasPoint(for: $0) } ?? CGPoint(x: sx - 44, y: 246)
            let highPt = CGPoint(x: sx - 84, y: 156) // High windup beside left cheek (Video 2!)
            leftPaw.target = CGPoint(x: downPt.x + (highPt.x - downPt.x) * raise, y: downPt.y + (highPt.y - downPt.y) * raise)
            leftPawTyping = true
            leftPawOnMouse = false
        } else if laserPouncing && laserPounceLeft {
            // Striking at the laser dot.
            leftPaw.target = laserPounceTarget
            leftPawTyping = true
            leftPawOnMouse = false
        } else if fidgets.pawLift > 0.001 && fidgets.pawSide < 0 {
            // Washing or scratching behind the ear with the left paw.
            leftPaw.target = fidgetPawTarget(CatPhysics.leftPawRest)
            leftPawTyping = true
            leftPawOnMouse = false
        } else if fidgets.pawRaised {
            // Grooming: the left paw comes up to the chin.
            leftPaw.target = CGPoint(x: CatPhysics.seatAnchor.x + bodyShiftX.value - 30, y: 186)
            leftPawTyping = true
            leftPawOnMouse = false
        } else if let lk = leftKey {
            leftPaw.target = KeyboardLayout.canvasPoint(for: lk)
            leftPawTyping = true
            leftPawOnMouse = false
        } else if (mouseRecent || (isTabletActive && engine.isPenInProximity)) && sleepiness < 0.3 {
            if isTabletActive {
                let nib = tabletNib.point
                leftPaw.target = usesDouniDesk ? CGPoint(x: nib.x + 6, y: nib.y - 7) : stylusPawGrip
                if curLeftMouse || engine.penPressure > 0.02 {
                    let last = tabletTrail.last?.point
                    if last == nil || hypot(nib.x - last!.x, nib.y - last!.y) >= 1.8 {
                        tabletTrail.append(TabletStrokePoint(point: nib, age: 0))
                        if tabletTrail.count > 28 { tabletTrail.removeFirst() }
                    }
                }
            } else if isTrackpadActive {
                leftPaw.target = CGPoint(x: trackpadNib.point.x + 2, y: trackpadNib.point.y - 3)
            } else {
                leftPaw.target = CGPoint(x: liveMouseCenter.x + 2, y: liveMouseCenter.y - 3)
            }
            leftPawTyping = false
            leftPawOnMouse = true
        } else {
            // Keep paws tucked neatly in rest position when curling into a sleeping cat ball!
            leftPaw.target = CatPhysics.leftPawRest
            leftPawTyping = false
            leftPawOnMouse = false
        }

        // Right paw target
        if scruff > 0.24 {
            let scruffS = scruff * scruff * (3.0 - 2.0 * scruff)
            let liftSeatY = CatPhysics.seatAnchor.y - scruffS * 44.0
            let sway = scruffSwing.value * 24.0 + sin(time * 7.6 + 2.1) * 3.0
            let bob = cos(time * 7.6 + 2.1) * 2.2
            rightPaw.target = CGPoint(x: CatPhysics.seatAnchor.x + bodyShiftX.value + 16 + sway, y: liftSeatY + 24 + bob)
            rightPawTyping = true
        } else if dizzy > 0.35 {
            rightPaw.target = CatPhysics.rightPawRest
            rightPawTyping = false
        } else if douniActive {
            let raise = max(0, min(1.18, douniRightRaise.value))
            let sx = CatPhysics.seatAnchor.x + bodyShiftX.value
            let downPt = rightKey.map { KeyboardLayout.canvasPoint(for: $0) } ?? CGPoint(x: sx + 22, y: 246)
            let highPt = CGPoint(x: sx - 8, y: 158) // High windup curled right across the cheek/face (Video 2!)
            rightPaw.target = CGPoint(x: downPt.x + (highPt.x - downPt.x) * raise, y: downPt.y + (highPt.y - downPt.y) * raise)
            rightPawTyping = true
        } else if laserPouncing && !laserPounceLeft {
            // Striking at the laser dot.
            rightPaw.target = laserPounceTarget
            rightPawTyping = true
        } else if fidgets.pawLift > 0.001 && fidgets.pawSide > 0 {
            // Washing or scratching behind the ear with the right paw.
            rightPaw.target = fidgetPawTarget(CatPhysics.rightPawRest)
            rightPawTyping = true
        } else if let rk = rightKey {
            rightPaw.target = KeyboardLayout.canvasPoint(for: rk)
            rightPawTyping = true
        } else {
            rightPaw.target = CatPhysics.rightPawRest
            rightPawTyping = false
        }

        // Hind foot target (3rd simultaneous key!)
        if let fk = footKey {
            hindFoot.target = KeyboardLayout.canvasPoint(for: fk)
            hindFootActive.target = 1.0
        } else {
            hindFoot.target = CatPhysics.hindFootRest
            hindFootActive.target = 0.0
        }

        // Held physical keys determine the mode; repeats and mouse buttons do not count.
        // When both foot & tail are enabled: 3rd key -> hind foot, 4th key -> tail.
        // When tail-only mode is selected (!footEasterEgg && tailEasterEgg): 3+ keys (or 2+ keys while mouse is active) -> tail!
        let tailOnlyTrigger = !CatSettings.shared.footEasterEgg && (orderedKeys.count >= 3 || (mouseActivelyUsed && leftKey == nil && rightCandidates.count >= 2))
        let tailActiveNow = CatSettings.shared.tailEasterEgg && (activeKeys.count >= 4 || tailOnlyTrigger)
        tailTyping.target = tailActiveNow ? 1 : 0
        tailTyping.step(dt: dt, stiffness: 180, damping: 24)
        // Marquee chase across the keyboard deck: steady sweep, faster while many keys are held.
        if CatSettings.shared.showsKeyboardMarquee {
            marqueeBoost.target = max(0, min(1, (CGFloat(activeKeys.count) - 2) / 5))
            marqueeBoost.step(dt: dt, stiffness: 90, damping: 20)
            marqueePhase = (marqueePhase + dt * (0.42 + 0.40 * marqueeBoost.value)).truncatingRemainder(dividingBy: 1.0)
            // `.all` rotates sweep → loop → ripple so every mode gets its turn.
            if CatSettings.shared.marqueeMode == .all {
                marqueeRotationElapsed += dt
                if marqueeRotationElapsed >= marqueeRotationPeriod {
                    marqueeRotationElapsed -= marqueeRotationPeriod
                    marqueeRotationIndex = (marqueeRotationIndex + 1) % KeyboardMarqueeMode.rotation.count
                }
            }
        }
        let tailKey = orderedKeys.first { $0 != leftKey && $0 != rightKey && $0 != footKey }
        var tip = tailTyping.target > 0 ? tailKey.map { KeyboardLayout.canvasPoint(for: $0) } ?? CGPoint(x: 275, y: 196) : CGPoint(x: 275, y: 196)
        tip.y -= tailTyping.target * (1 + sin(time * 18)) * 3
        tailTip.target = tip
        tailTip.step(dt: dt, stiffness: 280, damping: 26)

        tailFlickHold = max(0, tailFlickHold - dt)
        tailFlickCooldown = max(0, tailFlickCooldown - dt)
        if tailFlickHold <= 0 {
            tailFlick.target = .zero
            tailCurl.target = fidgets.tailCurl * 9 // slow curl while idling
            tailAgility.target = 0
        }
        tailFlick.step(dt: dt, stiffness: 150, damping: 12)
        tailCurl.step(dt: dt, stiffness: 135, damping: 10.5)
        tailAgility.step(dt: dt, stiffness: 40, damping: 10)

        leftPaw.step(dt: dt, stiffness: 360, damping: 24)
        rightPaw.step(dt: dt, stiffness: 360, damping: 24)
        hindFoot.step(dt: dt, stiffness: 320, damping: 22)
        hindFootActive.step(dt: dt, stiffness: 260, damping: 22)

        // 4. Expressive body lean, squash, head & ears
        var targetShiftX: CGFloat = 0
        var targetBodyTilt: CGFloat = 0
        if leftPawOnMouse && !rightPawTyping {
            targetShiftX = -10
            targetBodyTilt = -0.075
        } else if leftPawOnMouse && rightPawTyping {
            targetShiftX = -3
            targetBodyTilt = (rightPaw.point.x - 196) * 0.0008
        } else if leftPawTyping || rightPawTyping {
            let avgX = ((leftPawTyping ? leftPaw.point.x : 184) + (rightPawTyping ? rightPaw.point.x : 184)) * 0.5
            targetShiftX = (avgX - 184) * 0.14
            targetBodyTilt = (avgX - 184) * 0.0011
        }
        // Right before striking at the laser dot the cat wiggles its hindquarters, like a real pounce.
        if laser.active { targetShiftX += sin(time * 34) * 1.6 * laser.windup }
        bodyShiftX.target = max(-16, min(16, targetShiftX))
        bodyTilt.target = max(-0.12, min(0.12, targetBodyTilt)) + scruffSwing.value * scruff
        // Keep body sleek & natural during lie/dizzy (zero fat distortion; renderer handles smooth rigid fall & forward sprawl!)
        bodySquash.target = 1.0 - hunt * 0.11 + scruff * 0.16

        let classicSleepBlend: CGFloat = ["builtin:0", "builtin:1", "builtin:2", "builtin:3"].contains(CatSettings.shared.activeSkin.id)
            ? lie * lie * (3.0 - 2.0 * lie) : 0
        headOffsetY.target = ((leftPawTyping || rightPawTyping) ? 3.5 : (sleepiness * 5.0 * (1.0 - classicSleepBlend) + hunt * 10.5))
            - scruff * 10.0
        earFold.target = max(max(petHeadIntensity * 0.7, petBodyIntensity * 0.45), pluginEarFold) + sleepiness * 0.25 * (1.0 - classicSleepBlend) - hunt * 0.18
            + scruff * 0.35 + anger * 0.45 + dizzy * 0.35 + fidgets.earFold
        earTwitch.target = 0

        // Smooth plugin controlled visual states (zero-cost when inactive)
        let wantCoverPaws = pluginPrivacyCover && (pluginPrivacyStyle == 1 || pluginPrivacyStyle == 2)
        let coverTarget: CGFloat = wantCoverPaws ? 1.0 : 0.0
        if pluginFrontPawCoverProgress != coverTarget {
            pluginFrontPawCoverProgress += (coverTarget - pluginFrontPawCoverProgress) * min(1.0, dt * 8.5)
            if abs(pluginFrontPawCoverProgress - coverTarget) < 0.004 {
                pluginFrontPawCoverProgress = coverTarget
            }
        }
        let opTarget = max(0.12, min(1.0, pluginOpacityTarget))
        if pluginOpacity != opTarget {
            let opTau = max(0.03, pluginOpacityTransitionMs / 1000.0)
            pluginOpacity += (opTarget - pluginOpacity) * min(1.0, dt / (opTau * 0.45))
            if abs(pluginOpacity - opTarget) < 0.004 {
                pluginOpacity = opTarget
            }
        }
        if pluginMood == 1 || pluginMood == 3 {
            let moodHunt: CGFloat = (pluginMood == 3) ? 0.68 : 0.28
            if huntIntensity.target < moodHunt && sleepiness < 0.45 && anger < 0.15 {
                huntIntensity.target = moodHunt
            }
        }

        bodyShiftX.step(dt: dt, stiffness: 140, damping: 18)
        bodyTilt.step(dt: dt, stiffness: 140, damping: 18)
        bodySquash.step(dt: dt, stiffness: 280, damping: 18)
        headOffsetY.step(dt: dt, stiffness: 180, damping: 19)
        earFold.step(dt: dt, stiffness: 120, damping: 16)
        earTwitch.step(dt: dt, stiffness: 320, damping: 16)

        // 5. 2.5D Head Turning (Yaw + Pitch) + Eye Tracking!
        // Head smoothly turns in pseudo-3D toward the mouse cursor (or subtly nods down toward keys while typing).
        let typingRecently = !activeKeys.isEmpty || (now - curLastKeyTime < 0.65)
        let mouseMovedRecently = (now - curLastMouseMove < 1.2)
        let eyeOriginCanvas = CGPoint(x: CatPhysics.seatAnchor.x + bodyShiftX.value, y: 124 + headOffsetY.value)

        // Compute normalized vector from cat head to real macOS screen cursor
        let scale = max(0.2, windowFrameInScreen.width / CatPhysics.canvasSize.width)
        var headCanvasX = flipped ? (CatPhysics.canvasSize.width - eyeOriginCanvas.x) : eyeOriginCanvas.x
        var headCanvasY = eyeOriginCanvas.y
        if hasRot {
            let fitScale = 1.0 - abs(sin(rotRad)) * 0.14
            let dx = headCanvasX - 180.0
            let dy = headCanvasY - 160.0
            headCanvasX = 180.0 + (dx * cos(rotRad) - dy * sin(rotRad)) * fitScale
            headCanvasY = 160.0 + (dx * sin(rotRad) + dy * cos(rotRad)) * fitScale
        }
        let headScreenX = windowFrameInScreen.minX + headCanvasX * scale
        let headScreenY = windowFrameInScreen.maxY - headCanvasY * scale
        let cursor = curMouseLoc
        let rawWorldDx = cursor.x - headScreenX
        let rawWorldDy = -(cursor.y - headScreenY)
        let localWorldDx = hasRot ? (rawWorldDx * cos(-rotRad) - rawWorldDy * sin(-rotRad)) : rawWorldDx
        let localWorldDy = hasRot ? (rawWorldDx * sin(-rotRad) + rawWorldDy * cos(-rotRad)) : rawWorldDy
        let curDx = (localWorldDx / 290.0) * flipSign
        let curDy = localWorldDy / 260.0
        let curMag = hypot(curDx, curDy)
        let clampedCur = min(1.0, curMag)
        let cursorNX = curMag > 0.001 ? (curDx / curMag) * clampedCur : 0
        let cursorNY = curMag > 0.001 ? (curDy / curMag) * clampedCur : 0

        var lookTargetX: CGFloat
        var lookTargetY: CGFloat
        if typingRecently && !mouseMovedRecently, let keyPt = lastTypedPoint {
            let kdx = max(-0.85, min(0.85, (keyPt.x - eyeOriginCanvas.x) / 95.0))
            let kdy = max(-0.3, min(0.92, (keyPt.y - eyeOriginCanvas.y) / 125.0))
            lookTargetX = kdx
            lookTargetY = kdy
        } else if typingRecently && mouseMovedRecently, let keyPt = lastTypedPoint {
            // Blend mouse & typing naturally when gaming with mouse + keyboard!
            let kdx = max(-0.85, min(0.85, (keyPt.x - eyeOriginCanvas.x) / 95.0))
            lookTargetX = cursorNX * 0.72 + kdx * 0.28
            lookTargetY = cursorNY * 0.72 + 0.25
        } else {
            lookTargetX = cursorNX
            lookTargetY = cursorNY
        }
        if laser.active {
            // Locked on the dot.
            lookTargetX = max(-1, min(1, (laser.x - eyeOriginCanvas.x) / 290))
            lookTargetY = max(-1, min(1, (laser.y - eyeOriginCanvas.y) / 260))
        }
        // Idle fidgets: look around instead of staring at the cursor; the groom looks at the raised paw.
        if fidgets.gazeBlend > 0 {
            let blend = fidgets.gazeBlend
            lookTargetX = lookTargetX * (1 - blend) + fidgets.gazeX * blend
            lookTargetY = lookTargetY * (1 - blend) + fidgets.gazeY * blend
        }

        // Head turns smoothly in 2.5D (yaw & pitch) — locks on faster during hunting mode!
        // Music listening blend & gentle rhythm sway/nod
        // Headphones go on for music and for composing at a music workstation.
        let wantMusic: CGFloat = ((isMusicPlaying || isComposing) && CatSettings.shared.autoHeadphonesOnMusic) ? 1.0 : 0.0
        let musicRate: CGFloat = wantMusic > musicIntensity ? 3.2 : 2.0
        musicIntensity += (wantMusic - musicIntensity) * min(1.0, dt * musicRate)
        if musicIntensity < 0.002 && wantMusic == 0 { musicIntensity = 0 }
        if musicIntensity > 0.005 {
            musicPhase += dt * (isComposing ? 7.20 : 5.86) // ~112 BPM half-cycle beat; a brisker nod while composing
            if musicPhase > 6283.18 { musicPhase -= 6283.18 }
        }
        let rAwake: CGFloat = 1.0 - min(1.0, sleepiness * 1.1)
        let rScruff: CGFloat = 1.0 - min(1.0, scruffDrag.value * 1.2)
        let rDizzy: CGFloat = 1.0 - min(1.0, dizzyIntensity.value * 1.4)
        let rAnger: CGFloat = 1.0 - min(1.0, angerIntensity.value * 0.8)
        let musicRhythm: CGFloat = musicIntensity * rAwake * rScruff * rDizzy * rAnger
        let musicNod = abs(sin(musicPhase)) * 0.14 * musicRhythm
        let musicSway = sin(musicPhase * 0.5) * 0.068 * musicRhythm

        // Composing at a music workstation: the paws tap along on the keyboard, one per nod.
        if isComposing && activeKeys.isEmpty && !isScruffDragging && !passwordFieldFocused
            && sleepiness < 0.3 && lie <= 0.2 && musicIntensity > 0.5 {
            let beat = Int(musicPhase / 3.14159265)
            if beat != composeBeat {
                composeBeat = beat
                if beat % 2 == 0 { leftPaw.y.velocity -= 90 } else { rightPaw.y.velocity -= 70 }
            }
        }

        if holdsGamepad {
            lookTargetX = gamepad.x * 0.34
            lookTargetY = 0.23 + gamepad.y * 0.21
            headYaw.target = lookTargetX
            headPitch.target = lookTargetY
        } else if sleepiness > 0.45 {
            headYaw.target = 0
            headPitch.target = 0.45 * sleepiness * (1.0 - classicSleepBlend)
        } else {
            headYaw.target = max(-1.0, min(1.0, lookTargetX))
            headPitch.target = max(-1.0, min(1.0, lookTargetY + musicNod + fidgets.nod))
        }
        let headStiff: CGFloat = 88 + hunt * 75
        let headDamp: CGFloat = 14.5 + hunt * 4.5
        headYaw.step(dt: dt, stiffness: headStiff, damping: headDamp)
        headPitch.step(dt: dt, stiffness: headStiff, damping: headDamp)

        // Subtle natural head roll coupled to head turning (curious tilt / locked-on hunt!)
        if now - lastPetTime > 0.28 {
            headTilt.target = (bodyTilt.target * 0.45 + headYaw.value * (0.11 + hunt * 0.05) - headYaw.value * headPitch.value * 0.04 + lie * 0.12 + musicSway) * (1.0 - classicSleepBlend)
                + fidgets.headRoll * 0.16  // leans into the paw that washes or scratches
        }
        headTilt.step(dt: dt, stiffness: 130, damping: 16)

        // Eyes lead slightly ahead of the 2.5D head turn
        eyeGaze.target = CGPoint(x: lookTargetX * 0.88, y: lookTargetY * 0.85)
        eyeGaze.step(dt: dt, stiffness: 210 + hunt * 80, damping: 21)

        // Pupil dilation
        if hindFootActive.value > 0.3 {
            pupilScale.target = 1.24
        } else if wakeStartle > 0.05 {
            pupilScale.target = 1.0 + 0.24 * wakeStartle // wide-eyed: woken up all of a sudden
        } else if now - curLastKeyTime > 0.45 && now - curLastMouseClick > 0.45 {
            pupilScale.target = 1.0
        }
        pupilScale.step(dt: dt, stiffness: 150, damping: 18)

        // 6. Blinking (cats lock eyes without blinking during hunting mode!)
        if isBlinking {
            blinkTimer += dt
            let blinkDuration: CGFloat = 0.14
            if blinkTimer >= blinkDuration {
                isBlinking = false
                blinkProgress = 0
                nextBlinkTime = time + CGFloat.random(in: 2.6...5.6)
            } else {
                let p = blinkTimer / blinkDuration
                blinkProgress = sin(p * .pi)
            }
        } else if time >= nextBlinkTime && sleepiness < 0.5 && petHeadIntensity < 0.3 && hunt < 0.35 {
            isBlinking = true
            blinkTimer = 0
        }

        // 7. Tail wag speed reacts organically to energy / petting / hunting tension!
        let kpmBoost = min(2.4, kpm / 160.0)
        let petBoost = max(petHeadIntensity, petBodyIntensity) * 1.4
        let huntBoost = hunt * 2.8
        let agilityBoost = max(0, min(1, tailAgility.value)) * 3.2
        let angerBoost = anger * 3.5
        let tailSpeed: CGFloat = 1.85 + kpmBoost + petBoost + huntBoost + agilityBoost + angerBoost - sleepiness * 1.1
        tailPhase += dt * tailSpeed

        // 8. Update per-keycap glows
        if !activeKeys.isEmpty || !keyGlow.isEmpty {
            let visualActive = Set(activeKeys.map { $0.visualKey })
            for (k, v) in keyGlow {
                if visualActive.contains(k) {
                    keyGlow[k] = 1.0
                } else {
                    let next = v - dt * 4.5
                    if next <= 0.01 { keyGlow.removeValue(forKey: k) }
                    else { keyGlow[k] = next }
                }
            }
            for vk in visualActive {
                keyGlow[vk] = 1.0
            }
        }

        // 9. Update floating keycaps
        for i in floatingKeycaps.indices.reversed() {
            floatingKeycaps[i].age += dt
            floatingKeycaps[i].position.x += floatingKeycaps[i].velocity.x * dt
            floatingKeycaps[i].position.y += floatingKeycaps[i].velocity.y * dt
            floatingKeycaps[i].velocity.x *= (1.0 - dt * 2.4)
            floatingKeycaps[i].velocity.y *= (1.0 - dt * 1.6)
            if floatingKeycaps[i].age >= floatingKeycaps[i].lifetime {
                floatingKeycaps.remove(at: i)
            }
        }

        // 10. Update purr / sleep particles
        for i in sparkles.indices.reversed() {
            sparkles[i].age += dt
            sparkles[i].position.x += sparkles[i].velocity.x * dt
            sparkles[i].position.y += sparkles[i].velocity.y * dt
            if sparkles[i].age >= sparkles[i].lifetime {
                sparkles.remove(at: i)
            }
        }
    }
}

// MARK: - Skins (.kurocat, formatVersion 1)
// Mirrors shared/SkinSpec.hpp (Windows/Linux); the format is documented in docs/skin-format.md.
// Kept in this file because build.sh compiles an explicit list of Swift sources.

struct SkinColor: Hashable {
    var r: CGFloat, g: CGFloat, b: CGFloat, a: CGFloat

    static func rgba(_ r: CGFloat, _ g: CGFloat, _ b: CGFloat, _ a: CGFloat = 1) -> SkinColor {
        SkinColor(r: r, g: g, b: b, a: a)
    }
    /// Same arithmetic as CatRenderer's old `rgb(_:_:)` helper, so built-ins keep identical components.
    static func hex(_ rgb: Int, _ a: CGFloat = 1) -> SkinColor {
        SkinColor(r: CGFloat((rgb >> 16) & 255)/255, g: CGFloat((rgb >> 8) & 255)/255, b: CGFloat(rgb & 255)/255, a: a)
    }
    var ns: NSColor { NSColor(calibratedRed: r, green: g, blue: b, alpha: a) }
    var srgbNS: NSColor { NSColor(srgbRed: r, green: g, blue: b, alpha: a) }
    func withAlpha(_ alpha: CGFloat, srgb: Bool = false) -> NSColor {
        srgb ? NSColor(srgbRed: r, green: g, blue: b, alpha: a * alpha)
             : NSColor(calibratedRed: r, green: g, blue: b, alpha: a * alpha)
    }
    var luminance: CGFloat { 0.2126 * r + 0.7152 * g + 0.0722 * b }
}

/// Part coordinate spaces (see docs/skin-format.md for the diagram).
enum SkinSpace: String { case head, skull, body, tail, leftEar, rightEar, leftArm, rightArm, hindLeg }
enum SkinBuild: String { case standard, sleek }
enum SkinHeadSurface: String { case dome, plane }
enum SkinAnchorPoint: String { case headTop, face, neck, tailTip }
enum SkinRenderStyle: String { case standard, douni, dazed, beagle }

extension SkinRenderStyle {
    /// 只有走通用绘制流程的皮肤才能同帧画两只猫（小豆泥 / 比格犬有各自独立场景）。
    var supportsSkinSwap: Bool { self != .douni && self != .beagle }
}
enum SkinTypingStyle: String { case standard, douni }

/// One pen-tool anchor; in/out are absolute handle positions in the same part space.
struct SkinBezierAnchor { var x, y, inX, inY, outX, outY: CGFloat }

struct SkinRegion {
    var space: SkinSpace
    var fill: SkinColor                  // alpha already multiplied in
    var anchors: [SkinBezierAnchor]      // closed path, >= 2 anchors
    var flat: [CGPoint]                  // 16 segments per cubic, in part space
}

enum SkinBrush: String {
    case round, soft, airbrush, smudge
}

struct SkinMark {
    var space: SkinSpace
    var stroke: Bool
    var width: CGFloat
    var color: SkinColor
    var points: [CGPoint]
    var clipToBib: Bool = false
    var brush: SkinBrush = .round
    var softness: CGFloat = 0.65
}

struct SkinShape: Hashable {
    var build: SkinBuild = .standard
    var bodyWidth: CGFloat = 1, headScale: CGFloat = 1, earSize: CGFloat = 1, earBaseWidth: CGFloat = 1, earPointiness: CGFloat = 1, earSpacing: CGFloat = 1
    var tailLength: CGFloat = 1, tailThickness: CGFloat = 1, tailRootY: CGFloat = 0
    var cheekFullness: CGFloat = 1, neckWidth: CGFloat = 1, pawStagger: CGFloat = 1
    var armSpacing: CGFloat = 1, armLength: CGFloat = 1, armRootY: CGFloat = 0
    var hindLegRootX: CGFloat = 0, hindLegRootY: CGFloat = 0, hindLegWidth: CGFloat = 1, hindLegReach: CGFloat = 1
}

struct SkinPartGradient: Hashable {
    var from: SkinColor
    var to: SkinColor
    var angle: CGFloat = 90
    var stop: CGFloat = 0.5
}

struct SkinDecoration {
    var image: CGImage
    var anchor: SkinAnchorPoint
    var offsetX: CGFloat = 0, offsetY: CGFloat = 0, scale: CGFloat = 1, rotation: CGFloat = 0 // degrees
}

struct SkinPartTexture {
    var image: CGImage
    var width: Int
    var height: Int
    /// Premultiplied RGBA8888 pixel buffer (`width * height * 4` bytes) for CPU 3D dome & curved-strip warping.
    var premulRGBA: [UInt8]
    var cacheTag: UInt64

    static func neutralJawY(_ absX: CGFloat) -> CGFloat {
        if absX >= 44.0 { return -92.0 }
        if absX <= 0.0 { return -66.0 }
        var prevX: CGFloat = 44.0, prevY: CGFloat = -92.0
        for i in 1...16 {
            let t = CGFloat(i) / 16.0
            let u = 1.0 - t
            let x = u * u * u * 44.0 + 3.0 * u * u * t * 44.0 + 3.0 * u * t * t * 24.0
            let y = u * u * u * (-92.0) + 3.0 * u * u * t * (-78.0) + 3.0 * u * t * t * (-66.0) + t * t * t * (-66.0)
            if absX >= x {
                let span = prevX - x
                let frac = span > 1e-4 ? ((prevX - absX) / span) : 0.0
                return prevY + (y - prevY) * frac
            }
            prevX = x
            prevY = y
        }
        return -66.0
    }

    @discardableResult
    static func bleedBodyNeckPixels(_ pixels: inout [UInt8], width w: Int, height h: Int,
                                    x0: CGFloat, y0: CGFloat, x1: CGFloat, y1: CGFloat,
                                    bgraOrder: Bool = false, bodyWidthScale: CGFloat = 1.0) -> Bool {
        guard w > 0, h > 0, pixels.count >= w * h * 4, x1 > x0, y1 > y0, bodyWidthScale > 0.01 else { return false }
        let spanX = x1 - x0
        let spanY = y1 - y0
        let pxPerBodyY = CGFloat(h) / spanY
        let sampleOffset = max(1, Int((1.0 * pxPerBodyY).rounded()))
        let coatDepthPx = max(2, Int((6.0 * pxPerBodyY).rounded()))
        let rIdx = bgraOrder ? 2 : 0
        let gIdx = 1
        let bIdx = bgraOrder ? 0 : 2
        let stride = w * 4
        var modified = false

        for px in 0..<w {
            let bodyX = (x0 + (CGFloat(px) + 0.5) / CGFloat(w) * spanX) / bodyWidthScale
            let absX = abs(bodyX)
            if absX > 54.0 { continue }

            var pyTop = -1
            for py in 0..<h {
                if pixels[py * stride + px * 4 + 3] >= 200 {
                    pyTop = py
                    break
                }
            }
            if pyTop <= 0 { continue }

            let bodyYTop = y0 + (CGFloat(pyTop) + 0.5) / CGFloat(h) * spanY
            let jawY = neutralJawY(absX)
            if bodyYTop < jawY - 10.0 || bodyYTop > jawY + 12.0 { continue }

            let pySample = min(h - 1, pyTop + sampleOffset)
            let pyCheck = pyTop + coatDepthPx
            if pyCheck >= h { continue }
            let sOff = pySample * stride + px * 4
            let cOff = pyCheck * stride + px * 4
            let sa = pixels[sOff + 3]
            if sa < 200 || pixels[cOff + 3] < 180 { continue }

            let norm = 255.0 / CGFloat(sa)
            let sr = min(255.0, max(0.0, CGFloat(pixels[sOff + rIdx]) * norm))
            let sg = min(255.0, max(0.0, CGFloat(pixels[sOff + gIdx]) * norm))
            let sb = min(255.0, max(0.0, CGFloat(pixels[sOff + bIdx]) * norm))

            let bleedTopY = bodyYTop - 48.0
            let pyStart = max(0, Int(floor((bleedTopY - y0) / spanY * CGFloat(h))))
            for py in pyStart..<pyTop {
                let dOff = py * stride + px * 4
                let da = pixels[dOff + 3]
                if da == 255 { continue }
                let invA = CGFloat(255 - Int(da)) / 255.0
                pixels[dOff + rIdx] = UInt8(min(255, max(0, Int((CGFloat(pixels[dOff + rIdx]) + sr * invA).rounded()))))
                pixels[dOff + gIdx] = UInt8(min(255, max(0, Int((CGFloat(pixels[dOff + gIdx]) + sg * invA).rounded()))))
                pixels[dOff + bIdx] = UInt8(min(255, max(0, Int((CGFloat(pixels[dOff + bIdx]) + sb * invA).rounded()))))
                pixels[dOff + 3] = 255
                modified = true
            }
        }
        return modified
    }

    @discardableResult
    static func bleedHeadRimPixels(_ pixels: inout [UInt8], width w: Int, height h: Int, bgraOrder: Bool = false) -> Bool {
        guard w > 0, h > 0, pixels.count >= w * h * 4 else { return false }
        let x0: CGFloat = -76.0, y0: CGFloat = -66.0, spanX: CGFloat = 152.0, spanY: CGFloat = 132.0
        let rIdx = bgraOrder ? 2 : 0
        let gIdx = 1
        let bIdx = bgraOrder ? 0 : 2
        let stride = w * 4

        var opaquePerimeter = 0
        let probeCount = 16
        for i in 0..<probeCount {
            let ang = CGFloat(i) * (2.0 * .pi / CGFloat(probeCount))
            let ca = cos(ang), sa = sin(ang)
            let hx = ca * 42.5 * 0.72
            let hy = 4.0 + sa * (sa < 0 ? 34.0 : 30.0) * 0.72
            let ipx = min(w - 1, max(0, Int(floor((hx - x0) / spanX * CGFloat(w)))))
            let ipy = min(h - 1, max(0, Int(floor((hy - y0) / spanY * CGFloat(h)))))
            if pixels[ipy * stride + ipx * 4 + 3] >= 200 { opaquePerimeter += 1 }
        }
        if opaquePerimeter < 10 { return false }

        let orig = pixels
        var modified = false
        for py in 0..<h {
            let hy = y0 + (CGFloat(py) + 0.5) / CGFloat(h) * spanY
            let dy = hy - 4.0
            let ry: CGFloat = dy < 0.0 ? 34.0 : 30.0
            for px in 0..<w {
                let dOff = py * stride + px * 4
                let da = orig[dOff + 3]
                if da == 255 { continue }
                let hx = x0 + (CGFloat(px) + 0.5) / CGFloat(w) * spanX
                let dx = hx
                let rNorm = hypot(dx / 42.5, dy / ry)
                if rNorm < 0.80 || rNorm > 1.55 { continue }

                let len = hypot(dx, dy)
                if len < 1e-4 { continue }
                let ux = -dx / len, uy = -dy / len
                var d: CGFloat = 0.75
                while d <= 22.0 {
                    let sx = hx + ux * d, sy = hy + uy * d
                    let ipx = Int(floor((sx - x0) / spanX * CGFloat(w)))
                    let ipy = Int(floor((sy - y0) / spanY * CGFloat(h)))
                    if ipx >= 0 && ipx < w && ipy >= 0 && ipy < h {
                        let hOff = ipy * stride + ipx * 4
                        if orig[hOff + 3] >= 200 {
                            var sOff = hOff
                            let ix = hx + ux * (d + 1.0), iy = hy + uy * (d + 1.0)
                            let spx = Int(floor((ix - x0) / spanX * CGFloat(w)))
                            let spy = Int(floor((iy - y0) / spanY * CGFloat(h)))
                            if spx >= 0 && spx < w && spy >= 0 && spy < h {
                                let iOff = spy * stride + spx * 4
                                if orig[iOff + 3] >= 200 { sOff = iOff }
                            }
                            let norm = 255.0 / CGFloat(orig[sOff + 3])
                            let sr = min(255.0, max(0.0, CGFloat(orig[sOff + rIdx]) * norm))
                            let sg = min(255.0, max(0.0, CGFloat(orig[sOff + gIdx]) * norm))
                            let sb = min(255.0, max(0.0, CGFloat(orig[sOff + bIdx]) * norm))
                            let invA = CGFloat(255 - Int(da)) / 255.0
                            pixels[dOff + rIdx] = UInt8(min(255, max(0, Int((CGFloat(orig[dOff + rIdx]) + sr * invA).rounded()))))
                            pixels[dOff + gIdx] = UInt8(min(255, max(0, Int((CGFloat(orig[dOff + gIdx]) + sg * invA).rounded()))))
                            pixels[dOff + bIdx] = UInt8(min(255, max(0, Int((CGFloat(orig[dOff + bIdx]) + sb * invA).rounded()))))
                            pixels[dOff + 3] = 255
                            modified = true
                            break
                        }
                    }
                    d += 0.75
                }
            }
        }
        return modified
    }
}

struct SkinPartTextureOptions: Hashable {
    var hideDefaultPupil: Bool = false
    var hideDefaultNose: Bool = false
    var hideDefaultMouth: Bool = false
}

struct SkinPalette: Hashable {
    var body = SkinColor.rgba(0, 0, 0)
    var headBody: SkinColor?
    var bodyShade: SkinColor?, belly: SkinColor?
    var legs = SkinColor.rgba(0, 0, 0), paws = SkinColor.rgba(0, 0, 0)
    var hindLeg: SkinColor?, hindPaw: SkinColor?
    var pawPads: SkinColor?
    var earOuter = SkinColor.rgba(0, 0, 0)
    var earInner: SkinColor?, nose: SkinColor?, mouth: SkinColor?
    var iris: SkinColor?, irisLeft: SkinColor?, irisRight: SkinColor?
    var pupil: SkinColor?, pupilLeft: SkinColor?, pupilRight: SkinColor?
    var tail = SkinColor.rgba(0, 0, 0)
    var tailTip: SkinColor?, stripes: SkinColor?
    var whiskers = SkinColor.rgba(0, 0, 0), crease = SkinColor.rgba(0, 0, 0)
    var outline: SkinColor?, points: SkinColor?, pointsMid: SkinColor?
}

extension SkinSpec {
    /// Name shown in the UI. Built-in coats are translated; imported skins keep their author-given name.
    var localizedName: String {
        guard builtIn else { return name }
        switch id {
        case "builtin:0": return L(name, "Classic Black Cat", "Классический чёрный кот")
        case "builtin:1": return L(name, "Siamese Cat", "Сиамский кот")
        case "builtin:2": return L(name, "Silver Tabby Shorthair", "Серебристый табби с белым")
        case "builtin:3": return L(name, "Orange & White Cat", "Рыже-белый кот")
        default: return name
        }
    }
}

struct SkinError: LocalizedError {
    let message: String
    var errorDescription: String? { message }
}

struct SkinSpec {
    var id = ""            // "builtin:<n>" or the content hash of an imported file
    var name = ""
    var author = ""
    var builtIn = false
    var palette = SkinPalette()
    var partGradients: [String: SkinPartGradient] = [:]
    var regions: [SkinRegion] = []
    var marks: [SkinMark] = []
    var shape = SkinShape()
    var headSurface: SkinHeadSurface = .dome
    var renderStyle: SkinRenderStyle = .standard
    var typingStyle: SkinTypingStyle = .standard
    /// "idleLegs": "legs" (default) tints the sitting front legs with palette.legs; "chest" keeps them
    /// chest-coloured like the built-in coats.
    var idleLegsTinted = true
    var decorations: [SkinDecoration] = []
    var partTextures: [String: SkinPartTexture] = [:]
    var partTextureOptions = SkinPartTextureOptions()
    var preview: Data?

    static let maxFileBytes = 2 * 1024 * 1024
    // formatVersion 2 = written by the workshop when the skin needs an app newer than 1.5.2; `minAppVersion` says which one.
    static let formatVersion = 2
    static let maxMarks = 1024 // 256 up to 1.5.2

    /// -1 / 0 / 1 for dotted numeric versions ("1.4.10" > "1.4.9"); missing parts count as 0.
    static func compareVersions(_ a: String, _ b: String) -> Int {
        let x = a.split(separator: ".").map { Int($0) ?? 0 }, y = b.split(separator: ".").map { Int($0) ?? 0 }
        for i in 0..<max(x.count, y.count) {
            let l = i < x.count ? x[i] : 0, r = i < y.count ? y[i] : 0
            if l != r { return l < r ? -1 : 1 }
        }
        return 0
    }

    var supportsGamepad: Bool { renderStyle != .douni && renderStyle != .beagle }
    var colorpoint: Bool { palette.points != nil }
    func partTexture(_ key: String) -> SkinPartTexture? { partTextures[key] }
    static func partSpaceTextureKey(_ space: SkinSpace) -> String? {
        switch space {
        case .head: return "head"
        case .body: return "body"
        case .tail: return "tail"
        case .leftEar: return "leftEar"
        case .rightEar: return "rightEar"
        case .leftArm: return "leftArm"
        case .rightArm: return "rightArm"
        case .hindLeg: return "hindLeg"
        case .skull: return nil
        }
    }
    func hasPartArt(_ space: SkinSpace) -> Bool {
        if let tk = SkinSpec.partSpaceTextureKey(space), partTextures[tk] != nil { return true }
        return regions.contains { $0.space == space } || marks.contains { $0.space == space }
    }

    // MARK: Built-in coats (exact colours of the pre-SkinSpec CoreGraphics renderer)

    static func builtIn(_ coat: CatCoatTheme) -> SkinSpec { builtIns[coat] ?? builtIns[.classicBlack]! }

    private static let builtIns: [CatCoatTheme: SkinSpec] = {
        let black = SkinColor.rgba(0.085, 0.085, 0.095)
        let milk = SkinColor.hex(0xF2EEE4)
        func tailRings(_ rgb: Int) -> [SkinMark] {
            [50, 78].map { x in SkinMark(space: .tail, stroke: true, width: 3.5, color: .hex(rgb, 0.50),
                                         points: [CGPoint(x: x, y: 8), CGPoint(x: x, y: -8)]) }
        }
        var k = SkinSpec(id: "builtin:0", name: "经典小黑猫", builtIn: true)
        k.palette.body = black; k.palette.legs = black; k.palette.paws = black; k.palette.earOuter = black; k.palette.tail = black
        k.palette.whiskers = .rgba(0.88, 0.90, 0.92, 0.68); k.palette.crease = .rgba(0.82, 0.92, 0.89, 0.76)

        var s = SkinSpec(id: "builtin:1", name: "挖煤暹罗猫", builtIn: true)
        s.shape.build = .sleek
        let point = SkinColor.rgba(0.208, 0.149, 0.122)
        s.palette.body = .rgba(0.965, 0.937, 0.894)
        s.palette.bodyShade = .rgba(0.918, 0.859, 0.784)
        s.palette.points = point; s.palette.paws = point; s.palette.earOuter = point; s.palette.tail = point; s.palette.legs = point
        s.palette.pointsMid = .rgba(0.416, 0.314, 0.255)
        s.palette.earInner = .rgba(0.365, 0.275, 0.228)
        s.palette.outline = .rgba(0.68, 0.59, 0.50, 0.42)
        s.palette.crease = .rgba(0.553, 0.471, 0.404, 0.54)
        s.palette.whiskers = .rgba(0.478, 0.388, 0.325, 0.62)
        s.palette.nose = .rgba(0.14, 0.09, 0.08, 0.95)
        s.palette.mouth = .rgba(0.78, 0.66, 0.56, 0.55)

        var h = SkinSpec(id: "builtin:2", name: "美短（银虎斑加白）", builtIn: true)
        let silver = SkinColor.hex(0xC2C5C1)
        h.palette.body = silver; h.palette.legs = milk; h.palette.earOuter = silver; h.palette.tail = silver
        h.palette.belly = milk; h.palette.paws = milk; h.palette.stripes = .hex(0x55595A)
        h.palette.whiskers = .hex(0x8D8170, 0.68); h.palette.crease = .hex(0x8B8171, 0.60)
        h.headSurface = .plane; h.shape.pawStagger = 0
        h.marks = CoatPatterns.shorthair.map(SkinSpec.skinMark) + tailRings(0x55595A)

        var o = SkinSpec(id: "builtin:3", name: "橘白猫", builtIn: true)
        let ginger = SkinColor.hex(0xD8AA73)
        o.palette.body = milk; o.palette.legs = milk; o.palette.earOuter = ginger; o.palette.tail = ginger
        o.palette.belly = milk; o.palette.paws = milk; o.palette.stripes = .hex(0xA57543)
        o.palette.whiskers = .hex(0x8D8170, 0.68); o.palette.crease = .hex(0x8B8171, 0.60)
        o.headSurface = .dome; o.shape.pawStagger = 0
        o.marks = CoatPatterns.orangeWhite.map(SkinSpec.skinMark) + tailRings(0xA57543)
        k.idleLegsTinted = false; s.idleLegsTinted = false; h.idleLegsTinted = false; o.idleLegsTinted = false
        return [.classicBlack: k, .siamese: s, .shorthair: h, .orangeWhite: o]
    }()

    private static func skinMark(_ m: CoatMark) -> SkinMark {
        SkinMark(space: m.skull ? .skull : (m.head ? .head : .body), stroke: m.width != 0, width: m.width,
                 color: .hex(m.rgb, m.alpha), points: m.points, clipToBib: m.clipToBib)
    }

    // MARK: Jaw line used to split head and body regions (docs/skin-format.md §2.3)

    static func jawSide(head headSide: Bool, cheekFullness c: CGFloat) -> [CGPoint] {
        let edgeY: CGFloat = headSide ? -400 : 400
        var pts = [CGPoint(x: -400, y: edgeY), CGPoint(x: 400, y: edgeY), CGPoint(x: 400, y: 8)]
        func cubicTo(_ p0: CGPoint, _ p1: CGPoint, _ p2: CGPoint, _ p3: CGPoint) {
            for i in 1...16 {
                let t = CGFloat(i) / 16, u = 1 - t
                pts.append(CGPoint(x: u*u*u*p0.x + 3*u*u*t*p1.x + 3*u*t*t*p2.x + t*t*t*p3.x,
                                   y: u*u*u*p0.y + 3*u*u*t*p1.y + 3*u*t*t*p2.y + t*t*t*p3.y))
            }
        }
        pts.append(CGPoint(x: 44 * c, y: 8))
        cubicTo(CGPoint(x: 44 * c, y: 8), CGPoint(x: 44 * c, y: 22), CGPoint(x: 24 * c, y: 34), CGPoint(x: 0, y: 34))
        cubicTo(CGPoint(x: 0, y: 34), CGPoint(x: -24 * c, y: 34), CGPoint(x: -44 * c, y: 22), CGPoint(x: -44 * c, y: 8))
        pts.append(CGPoint(x: -400, y: 8))
        return pts
    }

    // MARK: Parsing

    /// FNV-1a 64 of the file bytes; also the file name inside the skins folder.
    static func contentId(_ data: Data) -> String {
        var h: UInt64 = 1469598103934665603
        for byte in data { h ^= UInt64(byte); h = h &* 1099511628211 }
        return String(format: "%016llx", h)
    }

    static func load(contentsOf url: URL) throws -> SkinSpec {
        let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
        if let size = attrs?[.size] as? NSNumber, size.intValue > maxFileBytes { throw SkinError(message: L("皮肤文件超过 2 MB 上限", "The skin file is larger than the 2 MB limit", "Файл скина больше допустимых 2 МБ")) }
        guard let data = try? Data(contentsOf: url) else { throw SkinError(message: L("无法打开这个文件", "Couldn't open this file", "Не удалось открыть файл")) }
        return try parse(data)
    }

    static func parse(_ data: Data) throws -> SkinSpec {
        func fail(_ message: String) -> SkinError { SkinError(message: message) }
        if data.count > maxFileBytes { throw fail(L("皮肤文件超过 2 MB 上限", "The skin file is larger than the 2 MB limit", "Файл скина больше допустимых 2 МБ")) }
        if data.isEmpty { throw fail(L("皮肤文件是空的", "The skin file is empty", "Файл скина пустой")) }
        let rootAny: Any
        do { rootAny = try JSONSerialization.jsonObject(with: data, options: []) }
        catch { throw fail(L("不是有效的 JSON（请检查逗号、引号和括号）", "Not valid JSON (check commas, quotes and brackets)", "Некорректный JSON (проверьте запятые, кавычки и скобки)")) }
        guard let root = rootAny as? [String: Any] else { throw fail(L("皮肤文件最外层必须是 JSON 对象 { … }", "The top level of a skin file must be a JSON object { … }", "Верхний уровень файла скина должен быть JSON-объектом { … }")) }

        func isBool(_ v: Any) -> Bool { (v as? NSNumber).map { CFGetTypeID($0) == CFBooleanGetTypeID() } ?? false }
        func numberValue(_ v: Any) -> Double? { isBool(v) ? nil : (v as? NSNumber)?.doubleValue }
        func isNull(_ v: Any?) -> Bool { v == nil || v is NSNull }
        func number(_ v: Any?, _ field: String, _ lo: Double, _ hi: Double, _ def: CGFloat) throws -> CGFloat {
            if isNull(v) { return def }
            guard let n = numberValue(v!), n.isFinite else { throw fail(L("\(field) 必须是数字", "\(field) must be a number", "\(field) должно быть числом")) }
            return CGFloat(min(hi, max(lo, n)))
        }
        func color(_ v: Any?, _ field: String) throws -> SkinColor? {
            if isNull(v) { return nil }
            guard let s = v as? String else { throw fail(L("\(field) 必须是 \"#RRGGBB\" 或 \"#RRGGBBAA\" 颜色字符串", "\(field) must be a \"#RRGGBB\" or \"#RRGGBBAA\" color string", "\(field) должно быть строкой цвета \"#RRGGBB\" или \"#RRGGBBAA\"")) }
            let chars = Array(s.utf8)
            guard (chars.count == 7 || chars.count == 9), chars[0] == UInt8(ascii: "#") else {
                throw fail(L("\(field) 颜色格式应为 #RRGGBB 或 #RRGGBBAA，现在是 \"\(String(s.prefix(16)))\"", "\(field) color must be #RRGGBB or #RRGGBBAA, got \"\(String(s.prefix(16)))\"", "Цвет \(field) должен быть в формате #RRGGBB или #RRGGBBAA, а сейчас \"\(String(s.prefix(16)))\""))
            }
            var vals: [Int] = [0, 0, 0, 255]
            for i in 1..<chars.count {
                let c = chars[i]
                let d: Int
                switch c {
                case UInt8(ascii: "0")...UInt8(ascii: "9"): d = Int(c) - 48
                case UInt8(ascii: "a")...UInt8(ascii: "f"): d = Int(c) - 87
                case UInt8(ascii: "A")...UInt8(ascii: "F"): d = Int(c) - 55
                default: throw fail(L("\(field) 颜色里有非十六进制字符：\"\(s)\"", "\(field) color has non-hex characters: \"\(s)\"", "В цвете \(field) есть не шестнадцатеричные символы: \"\(s)\""))
                }
                let k = (i - 1) / 2
                if (i - 1) % 2 == 0 { vals[k] = 0 }
                vals[k] = vals[k] * 16 + d
            }
            return .rgba(CGFloat(vals[0]) / 255, CGFloat(vals[1]) / 255, CGFloat(vals[2]) / 255, CGFloat(vals[3]) / 255)
        }
        /// Returns nil for unrecognized future space names so newer Workshop skins remain forward-compatible.
        func space(_ v: Any?, _ field: String) throws -> SkinSpace? {
            guard let s = v as? String, !s.isEmpty else {
                throw fail(L("\(field) 缺失：必须是 head / skull / body / tail / leftEar / rightEar / leftArm / rightArm / hindLeg 之一", "\(field) is missing: must be one of head / skull / body / tail / leftEar / rightEar / leftArm / rightArm / hindLeg", "\(field) не указано: должно быть одним из head / skull / body / tail / leftEar / rightEar / leftArm / rightArm / hindLeg"))
            }
            return SkinSpace(rawValue: s)
        }
        func trimmed(_ s: String, _ maxChars: Int) -> String {
            let t = s.trimmingCharacters(in: .whitespacesAndNewlines).unicodeScalars.filter { $0.value >= 0x20 }
            return String(String.UnicodeScalarView(t.prefix(maxChars)))
        }

        guard let ver = root["formatVersion"] else { throw fail(L("缺少 formatVersion，这不是 KuroCat 皮肤文件", "formatVersion is missing; this is not a KuroCat skin file", "Нет formatVersion — это не файл скина KuroCat")) }
        guard let vn = numberValue(ver), vn == vn.rounded() else { throw fail(L("formatVersion 必须是整数", "formatVersion must be an integer", "formatVersion должно быть целым числом")) }
        if vn > Double(formatVersion) { throw fail(L("这个皮肤使用了更新的格式（formatVersion \(Int(vn))），请先升级 KuroCat", "This skin uses a newer format (formatVersion \(Int(vn))). Please update KuroCat first", "Скин использует более новый формат (formatVersion \(Int(vn))). Сначала обновите KuroCat")) }
        if vn < 1 { throw fail(L("formatVersion 无效", "formatVersion is invalid", "Недопустимое значение formatVersion")) }
        if let minApp = root["minAppVersion"] {
            guard let v = minApp as? String, v.count <= 16,
                  v.range(of: #"^[0-9]+(\.[0-9]+)*$"#, options: .regularExpression) != nil
            else { throw fail(L("minAppVersion 必须是形如 \"1.5.3\" 的版本号", "minAppVersion must be a version number like \"1.5.3\"", "minAppVersion должно быть номером версии вида \"1.5.3\"")) }
            // Unset in tests and other bundles without a version: skip the check there.
            if let app = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String, compareVersions(v, app) > 0 {
                throw fail(L("这个皮肤需要 KuroCat \(v) 或更新版本（当前 \(app)），请先升级 KuroCat", "This skin needs KuroCat \(v) or newer (you have \(app)). Please update KuroCat first", "Для этого скина нужен KuroCat \(v) или новее (у вас \(app)). Сначала обновите KuroCat"))
            }
        }

        var spec = SkinSpec()
        guard let name = root["name"] as? String else { throw fail(L("缺少皮肤名称 name", "The skin name (name) is missing", "Не указано название скина (name)")) }
        spec.name = trimmed(name, 40)
        if spec.name.isEmpty { throw fail(L("皮肤名称 name 不能为空", "The skin name (name) can't be empty", "Название скина (name) не может быть пустым")) }
        if let author = root["author"], !isNull(author) {
            guard let a = author as? String else { throw fail(L("author 必须是字符串", "author must be a string", "author должно быть строкой")) }
            spec.author = trimmed(a, 40)
        }

        // Palette
        guard let pal = root["palette"] as? [String: Any] else { throw fail(L("缺少调色板 palette", "The palette is missing", "Нет палитры (palette)")) }
        func pc(_ key: String) throws -> SkinColor? { try color(pal[key], "palette.\(key)") }
        let body = try pc("body"), headBody = try pc("headBody"), bodyShade = try pc("bodyShade"), belly = try pc("belly"), legs = try pc("legs")
        let paws = try pc("paws"), pawPads = try pc("pawPads"), earOuter = try pc("earOuter"), earInner = try pc("earInner")
        let hindLeg = try pc("hindLeg"), hindPaw = try pc("hindPaw")
        let nose = try pc("nose"), mouth = try pc("mouth")
        let iris = try pc("iris"), irisLeft = try pc("irisLeft"), irisRight = try pc("irisRight")
        let pupil = try pc("pupil"), pupilLeft = try pc("pupilLeft"), pupilRight = try pc("pupilRight")
        let tail = try pc("tail")
        let tailTip = try pc("tailTip"), stripes = try pc("stripes"), whiskers = try pc("whiskers"), crease = try pc("crease")
        let outline = try pc("outline"), points = try pc("points"), pointsMid = try pc("pointsMid")
        guard let bodyColor = body else { throw fail(L("调色板缺少主体颜色 palette.body", "The palette is missing the main color palette.body", "В палитре нет основного цвета palette.body")) }
        var p = SkinPalette()
        p.body = bodyColor; p.headBody = headBody; p.bodyShade = bodyShade; p.belly = belly
        p.legs = legs ?? bodyColor
        p.paws = paws ?? points ?? p.legs
        p.hindLeg = hindLeg
        p.hindPaw = hindPaw
        p.pawPads = pawPads
        p.earOuter = earOuter ?? points ?? p.legs
        p.earInner = earInner; p.nose = nose; p.mouth = mouth
        p.iris = iris; p.irisLeft = irisLeft; p.irisRight = irisRight
        p.pupil = pupil; p.pupilLeft = pupilLeft; p.pupilRight = pupilRight
        p.tail = tail ?? p.earOuter
        p.tailTip = tailTip; p.stripes = stripes; p.outline = outline; p.points = points
        if let pt = points { p.pointsMid = pointsMid ?? .rgba((pt.r + bodyColor.r) * 0.5, (pt.g + bodyColor.g) * 0.5, (pt.b + bodyColor.b) * 0.5) }
        let darkBody = bodyColor.luminance < 0.45
        p.whiskers = whiskers ?? (darkBody ? .rgba(0.88, 0.90, 0.92, 0.68) : .hex(0x8D8170, 0.68))
        p.crease = crease ?? (darkBody ? .rgba(0.82, 0.92, 0.89, 0.76) : .hex(0x8B8171, 0.60))
        spec.palette = p

        // Shape
        if let shAny = root["shape"], !isNull(shAny) {
            guard let sh = shAny as? [String: Any] else { throw fail(L("shape 必须是对象", "shape must be an object", "shape должно быть объектом")) }
            if let b = sh["build"], !isNull(b) {
                guard let bs = b as? String, let build = SkinBuild(rawValue: bs) else { throw fail(L("shape.build 必须是 \"standard\" 或 \"sleek\"", "shape.build must be \"standard\" or \"sleek\"", "shape.build должно быть \"standard\" или \"sleek\"")) }
                spec.shape.build = build
            }
            spec.shape.bodyWidth = try number(sh["bodyWidth"], "shape.bodyWidth", 0.85, 1.35, 1)
            spec.shape.headScale = try number(sh["headScale"], "shape.headScale", 0.90, 1.15, 1)
            spec.shape.earSize = try number(sh["earSize"], "shape.earSize", 0.80, 1.25, 1)
            spec.shape.earBaseWidth = try number(sh["earBaseWidth"], "shape.earBaseWidth", 0.65, 1.40, 1)
            spec.shape.earPointiness = try number(sh["earPointiness"], "shape.earPointiness", 0.50, 1.50, 1)
            spec.shape.earSpacing = try number(sh["earSpacing"], "shape.earSpacing", 0.60, 1.50, 1)
            spec.shape.tailLength = try number(sh["tailLength"], "shape.tailLength", 0.70, 1.30, 1)
            spec.shape.tailThickness = try number(sh["tailThickness"], "shape.tailThickness", 0.70, 1.50, 1)
            spec.shape.tailRootY = try number(sh["tailRootY"], "shape.tailRootY", -30, 30, 0)
            spec.shape.cheekFullness = try number(sh["cheekFullness"], "shape.cheekFullness", 0.85, 1.25, 1)
            spec.shape.neckWidth = try number(sh["neckWidth"], "shape.neckWidth", 0.65, 1.40, 1)
            spec.shape.pawStagger = try number(sh["pawStagger"], "shape.pawStagger", 0, 1, 1)
            spec.shape.armSpacing = try number(sh["armSpacing"], "shape.armSpacing", 0.50, 1.60, 1)
            spec.shape.armLength = try number(sh["armLength"], "shape.armLength", 0.60, 1.50, 1)
            spec.shape.armRootY = try number(sh["armRootY"], "shape.armRootY", -30, 30, 0)
            spec.shape.hindLegRootX = try number(sh["hindLegRootX"], "shape.hindLegRootX", -24, 24, 0)
            spec.shape.hindLegRootY = try number(sh["hindLegRootY"], "shape.hindLegRootY", -24, 24, 0)
            spec.shape.hindLegWidth = try number(sh["hindLegWidth"], "shape.hindLegWidth", 0.60, 1.60, 1)
            spec.shape.hindLegReach = try number(sh["hindLegReach"], "shape.hindLegReach", 0.65, 1.50, 1)
        }
        if let pg = root["partGradients"] as? [String: Any] {
            for (k, vAny) in pg {
                guard let g = vAny as? [String: Any] else { continue }
                let fromAny = g["from"] ?? g["start"]
                let toAny = g["to"] ?? g["end"]
                if let fromCol = try? color(fromAny, "partGradients.\(k).from"),
                   let toCol = try? color(toAny, "partGradients.\(k).to") {
                    let angle = (try? number(g["angle"], "partGradients.\(k).angle", -360, 360, 90)) ?? 90
                    let stop = (try? number(g["stop"], "partGradients.\(k).stop", 0.1, 0.9, 0.5)) ?? 0.5
                    spec.partGradients[k] = SkinPartGradient(from: fromCol, to: toCol, angle: angle, stop: stop)
                }
            }
        }
        if let hs = root["headSurface"], !isNull(hs) {
            guard let hss = hs as? String, let surface = SkinHeadSurface(rawValue: hss) else { throw fail(L("headSurface 必须是 \"dome\" 或 \"plane\"", "headSurface must be \"dome\" or \"plane\"", "headSurface должно быть \"dome\" или \"plane\"")) }
            spec.headSurface = surface
        }

        if let il = root["idleLegs"], !isNull(il) {
            guard let ils = il as? String, ils == "legs" || ils == "chest" else { throw fail(L("idleLegs 必须是 \"legs\" 或 \"chest\"", "idleLegs must be \"legs\" or \"chest\"", "idleLegs должно быть \"legs\" или \"chest\"")) }
            spec.idleLegsTinted = ils == "legs"
        }
        if let rs = root["renderStyle"] as? String, let style = SkinRenderStyle(rawValue: rs) {
            spec.renderStyle = style
        }
        if let ts = root["typingStyle"] as? String, let style = SkinTypingStyle(rawValue: ts) {
            spec.typingStyle = style
        }

        // Regions (pen-tool curve areas)
        if let regsAny = root["regions"], !isNull(regsAny) {
            guard let regs = regsAny as? [Any] else { throw fail(L("regions 必须是数组", "regions must be an array", "regions должно быть массивом")) }
            if regs.count > 64 { throw fail(L("regions 最多 64 个分区", "regions can have at most 64 entries", "В regions не больше 64 областей")) }
            for (i, rAny) in regs.enumerated() {
                let f = "regions[\(i)]"
                guard let r = rAny as? [String: Any] else { throw fail(L("\(f) 必须是对象", "\(f) must be an object", "\(f) должно быть объектом")) }
                guard let sp = try space(r["space"], "\(f).space") else { continue }
                guard let parsedFill = try color(r["fill"], "\(f).fill") else { throw fail(L("\(f).fill 缺失", "\(f).fill is missing", "Не указано \(f).fill")) }
                var fill = parsedFill
                fill.a *= try number(r["alpha"], "\(f).alpha", 0, 1, 1)
                guard let anchorsAny = r["anchors"] as? [Any] else { throw fail(L("\(f).anchors 必须是锚点数组", "\(f).anchors must be an array of anchor points", "\(f).anchors должно быть массивом опорных точек")) }
                if anchorsAny.count < 2 || anchorsAny.count > 128 { throw fail(L("\(f).anchors 需要 2–128 个锚点", "\(f).anchors needs 2–128 anchor points", "В \(f).anchors нужно от 2 до 128 опорных точек")) }
                var anchors: [SkinBezierAnchor] = []
                for (k, aAny) in anchorsAny.enumerated() {
                    let af = "\(f).anchors[\(k)]"
                    guard let a = aAny as? [String: Any] else { throw fail(L("\(af) 必须是 {x, y, inX, inY, outX, outY} 对象", "\(af) must be an {x, y, inX, inY, outX, outY} object", "\(af) должно быть объектом {x, y, inX, inY, outX, outY}")) }
                    if isNull(a["x"]) || isNull(a["y"]) { throw fail(L("\(af) 缺少 x / y", "\(af) is missing x / y", "В \(af) нет x / y")) }
                    let x = try number(a["x"], "\(af).x", -400, 400, 0)
                    let y = try number(a["y"], "\(af).y", -400, 400, 0)
                    let inX = try number(a["inX"], "\(af).inX", -400, 400, x)
                    let inY = try number(a["inY"], "\(af).inY", -400, 400, y)
                    let outX = try number(a["outX"], "\(af).outX", -400, 400, x)
                    let outY = try number(a["outY"], "\(af).outY", -400, 400, y)
                    anchors.append(SkinBezierAnchor(x: x, y: y, inX: inX, inY: inY, outX: outX, outY: outY))
                }
                var flat: [CGPoint] = []
                for k in 0..<anchors.count {
                    let a = anchors[k], b = anchors[(k + 1) % anchors.count]
                    for step in 0..<16 {
                        let t = CGFloat(step) / 16, u = 1 - t
                        flat.append(CGPoint(x: u*u*u*a.x + 3*u*u*t*a.outX + 3*u*t*t*b.inX + t*t*t*b.x,
                                            y: u*u*u*a.y + 3*u*u*t*a.outY + 3*u*t*t*b.inY + t*t*t*b.y))
                    }
                }
                spec.regions.append(SkinRegion(space: sp, fill: fill, anchors: anchors, flat: flat))
            }
        }

        // Marks (polygons / strokes, same model as the built-in CoatMark artwork)
        if let marksAny = root["marks"], !isNull(marksAny) {
            guard let marks = marksAny as? [Any] else { throw fail(L("marks 必须是数组", "marks must be an array", "marks должно быть массивом")) }
            if marks.count > maxMarks { throw fail(L("marks 最多 \(maxMarks) 条", "marks can have at most \(maxMarks) entries", "В marks не больше \(maxMarks) элементов")) }
            for (i, mAny) in marks.enumerated() {
                let f = "marks[\(i)]"
                guard let m = mAny as? [String: Any] else { throw fail(L("\(f) 必须是对象", "\(f) must be an object", "\(f) должно быть объектом")) }
                guard let sp = try space(m["space"], "\(f).space") else { continue }
                guard let kind = m["kind"] as? String, kind == "polygon" || kind == "stroke" else { throw fail(L("\(f).kind 必须是 \"polygon\" 或 \"stroke\"", "\(f).kind must be \"polygon\" or \"stroke\"", "\(f).kind должно быть \"polygon\" или \"stroke\"")) }
                let stroke = kind == "stroke"
                let parsedColor = try color(m["color"], "\(f).color")
                guard var c = parsedColor ?? p.stripes else { throw fail(L("\(f).color 缺失，且调色板没有 stripes 可作默认色", "\(f).color is missing and the palette has no stripes color to use as a default", "Не указано \(f).color, а в палитре нет stripes для цвета по умолчанию")) }
                c.a *= try number(m["alpha"], "\(f).alpha", 0, 1, 1)
                var width: CGFloat = 0
                if stroke { width = try number(m["width"], "\(f).width", 0.2, 24, 2) }
                guard let ptsAny = m["points"] as? [Any] else { throw fail(L("\(f).points 必须是 [[x, y], …] 数组", "\(f).points must be an [[x, y], …] array", "\(f).points должно быть массивом [[x, y], …]")) }
                let minPts = stroke ? 2 : 3
                if ptsAny.count < minPts || ptsAny.count > 512 { throw fail(L("\(f).points 需要 \(minPts)–512 个点", "\(f).points needs \(minPts)–512 points", "В \(f).points нужно от \(minPts) до 512 точек")) }
                var pts: [CGPoint] = []
                for (k, ptAny) in ptsAny.enumerated() {
                    guard let pair = ptAny as? [Any], pair.count == 2, let x = numberValue(pair[0]), let y = numberValue(pair[1]), x.isFinite, y.isFinite else {
                        throw fail(L("\(f).points[\(k)] 必须是 [x, y]", "\(f).points[\(k)] must be [x, y]", "\(f).points[\(k)] должно быть [x, y]"))
                    }
                    pts.append(CGPoint(x: min(400, max(-400, x)), y: min(400, max(-400, y))))
                }
                let clipToBib = (m["clipToBib"] as? Bool) == true
                let brush = (m["brush"] as? String).flatMap(SkinBrush.init(rawValue:)) ?? .round
                let softness = try number(m["softness"], "\(f).softness", 0, 1, 0.65)
                spec.marks.append(SkinMark(space: sp, stroke: stroke, width: width, color: c, points: pts, clipToBib: clipToBib, brush: brush, softness: softness))
            }
        }

        // Decorations (anchored PNG stickers)
        if let decosAny = root["decorations"], !isNull(decosAny) {
            guard let decos = decosAny as? [Any] else { throw fail(L("decorations 必须是数组", "decorations must be an array", "decorations должно быть массивом")) }
            if decos.count > 8 { throw fail(L("decorations 最多 8 个贴纸", "decorations can have at most 8 stickers", "В decorations не больше 8 стикеров")) }
            for (i, dAny) in decos.enumerated() {
                let f = "decorations[\(i)]"
                guard let d = dAny as? [String: Any] else { throw fail(L("\(f) 必须是对象", "\(f) must be an object", "\(f) должно быть объектом")) }
                guard let b64 = d["png"] as? String, let png = decodeBase64PNG(b64) else { throw fail(L("\(f).png 必须是 base64 编码的 PNG", "\(f).png must be a base64-encoded PNG", "\(f).png должно быть PNG в кодировке base64")) }
                if png.count > 1024 * 1024 { throw fail(L("\(f).png 超过 1 MB", "\(f).png is larger than 1 MB", "\(f).png больше 1 МБ")) }
                guard let size = pngSize(png), size.0 <= 1024, size.1 <= 1024,
                      let provider = CGDataProvider(data: png as CFData),
                      let rawImage = CGImage(pngDataProviderSource: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent) else {
                    throw fail(L("\(f).png 不是有效的 PNG（或尺寸超过 1024×1024）", "\(f).png is not a valid PNG (or is larger than 1024×1024)", "\(f).png — некорректный PNG (или больше 1024×1024)"))
                }
                let image = predecodeCGImage(rawImage)
                guard let anchorName = d["anchor"] as? String, !anchorName.isEmpty else {
                    throw fail(L("\(f).anchor 必须是 headTop / face / neck / tailTip 之一", "\(f).anchor must be one of headTop / face / neck / tailTip", "\(f).anchor должно быть одним из headTop / face / neck / tailTip"))
                }
                guard let anchor = SkinAnchorPoint(rawValue: anchorName) else { continue }
                let offsetX = try number(d["offsetX"], "\(f).offsetX", -120, 120, 0)
                let offsetY = try number(d["offsetY"], "\(f).offsetY", -120, 120, 0)
                let scale = try number(d["scale"], "\(f).scale", 0.05, 4, 1)
                let rotation = try number(d["rotation"], "\(f).rotation", -180, 180, 0)
                spec.decorations.append(SkinDecoration(image: image, anchor: anchor, offsetX: offsetX, offsetY: offsetY,
                                                       scale: scale, rotation: rotation))
            }
        }

        // Per-part transparent pixel textures (1.6.0+)
        if let ptAny = root["partTextures"], !isNull(ptAny) {
            guard let ptDict = ptAny as? [String: Any] else { throw fail(L("partTextures 必须是对象", "partTextures must be an object", "partTextures должно быть объектом")) }
            let validKeys = [
                "head", "body", "leftEar", "rightEar", "leftArm", "rightArm", "hindLeg", "tail",
                "leftIris", "rightIris", "leftHindPaw", "rightHindPaw"
            ]
            for k in validKeys {
                guard let val = ptDict[k], !isNull(val) else { continue }
                let f = "partTextures.\(k)"
                guard let b64 = val as? String else { throw fail(L("\(f) 必须是 base64 编码的 PNG", "\(f) must be a base64-encoded PNG", "\(f) должно быть PNG в кодировке base64")) }
                if b64.isEmpty { continue }
                guard let png = decodeBase64PNG(b64) else { throw fail(L("\(f) 必须是 base64 编码的 PNG", "\(f) must be a base64-encoded PNG", "\(f) должно быть PNG в кодировке base64")) }
                if png.count > 512 * 1024 { throw fail(L("\(f) 超过 512 KB", "\(f) is larger than 512 KB", "\(f) больше 512 КБ")) }
                guard let size = pngSize(png), size.0 >= 1, size.1 >= 1, size.0 <= 512, size.1 <= 512,
                      let provider = CGDataProvider(data: png as CFData),
                      let rawImage = CGImage(pngDataProviderSource: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent),
                      let decoded = predecodePartTexture(rawImage, pngBytes: png, key: k) else {
                    throw fail(L("\(f) 不是有效的 PNG（或尺寸超过 512×512）", "\(f) is not a valid PNG (or is larger than 512×512)", "\(f) — некорректный PNG (или больше 512×512)"))
                }
                spec.partTextures[k] = decoded
            }
        }
        if let ptoAny = root["partTextureOptions"], !isNull(ptoAny) {
            guard let pto = ptoAny as? [String: Any] else { throw fail(L("partTextureOptions 必须是对象", "partTextureOptions must be an object", "partTextureOptions должно быть объектом")) }
            func optBool(_ key: String) throws -> Bool {
                guard let v = pto[key], !isNull(v) else { return false }
                guard isBool(v), let b = v as? Bool else { throw fail(L("partTextureOptions.\(key) 必须是布尔值", "partTextureOptions.\(key) must be a boolean", "partTextureOptions.\(key) должно быть логическим значением")) }
                return b
            }
            spec.partTextureOptions.hideDefaultPupil = try optBool("hideDefaultPupil")
            spec.partTextureOptions.hideDefaultNose = try optBool("hideDefaultNose")
            spec.partTextureOptions.hideDefaultMouth = try optBool("hideDefaultMouth")
        }

        if let prev = root["preview"], !isNull(prev) {
            guard let s = prev as? String, let png = decodeBase64PNG(s), pngSize(png) != nil, png.count <= 512 * 1024 else {
                throw fail(L("preview 必须是不超过 512 KB 的 base64 PNG", "preview must be a base64 PNG no larger than 512 KB", "preview должно быть PNG в base64 не больше 512 КБ"))
            }
            spec.preview = png
        }

        spec.id = contentId(data)
        return spec
    }

    private static func predecodeCGImage(_ image: CGImage) -> CGImage {
        let w = image.width, h = image.height
        guard w > 0, h > 0,
              let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else {
            return image
        }
        ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
        return ctx.makeImage() ?? image
    }

    private static func predecodePartTexture(_ image: CGImage, pngBytes: Data, key: String) -> SkinPartTexture? {
        let w = image.width, h = image.height
        guard w > 0, h > 0 else { return nil }
        let bpr = w * 4
        var rgba = [UInt8](repeating: 0, count: h * bpr)
        let ok: Bool = rgba.withUnsafeMutableBytes { buf in
            guard let ptr = buf.baseAddress,
                  let ctx = CGContext(data: ptr, width: w, height: h, bitsPerComponent: 8, bytesPerRow: bpr,
                                      space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue | CGBitmapInfo.byteOrder32Big.rawValue) else {
                return false
            }
            ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
            return true
        }
        guard ok else { return nil }
        var bled = false
        if key == "body" {
            bled = SkinPartTexture.bleedBodyNeckPixels(&rgba, width: w, height: h, x0: -72.0, y0: -132.0, x1: 72.0, y1: 24.0)
        } else if key == "head" {
            bled = SkinPartTexture.bleedHeadRimPixels(&rgba, width: w, height: h)
        }
        let decodedImg: CGImage
        if bled, let provider = CGDataProvider(data: Data(rgba) as CFData),
           let cs = CGColorSpace(name: CGColorSpace.sRGB) ?? Optional(CGColorSpaceCreateDeviceRGB()),
           let rebuilt = CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32,
                                 bytesPerRow: bpr, space: cs,
                                 bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue | CGBitmapInfo.byteOrder32Big.rawValue),
                                 provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent) {
            decodedImg = rebuilt
        } else {
            decodedImg = predecodeCGImage(image)
        }
        var tag: UInt64 = 1469598103934665603
        for b in pngBytes { tag ^= UInt64(b); tag = tag &* 1099511628211 }
        return SkinPartTexture(image: decodedImg, width: w, height: h, premulRGBA: rgba, cacheTag: tag)
    }

    private static func decodeBase64PNG(_ s: String) -> Data? {
        let prefix = "data:image/png;base64,"
        let body = s.hasPrefix(prefix) ? String(s.dropFirst(prefix.count)) : s
        return Data(base64Encoded: body, options: .ignoreUnknownCharacters)
    }

    private static func pngSize(_ png: Data) -> (Int, Int)? {
        let bytes = [UInt8](png.prefix(24))
        let sig: [UInt8] = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]
        guard bytes.count >= 24, Array(bytes[0..<8]) == sig, Array(bytes[12..<16]) == Array("IHDR".utf8) else { return nil }
        func be32(_ o: Int) -> Int { Int(bytes[o]) << 24 | Int(bytes[o + 1]) << 16 | Int(bytes[o + 2]) << 8 | Int(bytes[o + 3]) }
        let w = be32(16), h = be32(20)
        return (w > 0 && h > 0 && w <= 4096 && h <= 4096) ? (w, h) : nil
    }
}

// MARK: - Imported skins (~/Library/Application Support/KuroCat/skins/<content-hash>.kurocat)

final class SkinLibrary {
    static let shared = SkinLibrary()
    private(set) var skins: [SkinSpec] = []   // sorted by name
    private(set) var revision: Int = 0

    private init() { reload() }

    static let customDirectoryKey = "KuroCat.CustomSkinsDirectory"

    static var defaultDirectory: URL {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support")
        return base.appendingPathComponent("KuroCat/skins", isDirectory: true)
    }

    static var directory: URL {
        let raw = (UserDefaults.standard.string(forKey: customDirectoryKey) ?? "")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        if !raw.isEmpty {
            let expanded = (raw as NSString).expandingTildeInPath
            return URL(fileURLWithPath: expanded, isDirectory: true)
        }
        return defaultDirectory
    }

    static var isUsingCustomDirectory: Bool {
        let raw = (UserDefaults.standard.string(forKey: customDirectoryKey) ?? "")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return !raw.isEmpty && directory.standardizedFileURL.path != defaultDirectory.standardizedFileURL.path
    }

    func reload() {
        let fm = FileManager.default
        let files = (try? fm.contentsOfDirectory(at: Self.directory, includingPropertiesForKeys: nil)) ?? []
        skins = files.filter { $0.pathExtension == "kurocat" }
            .compactMap { try? SkinSpec.load(contentsOf: $0) }
            .sorted { $0.name < $1.name }
        revision += 1
    }

    func skin(id: String) -> SkinSpec? {
        id.isEmpty ? nil : skins.first { $0.id == id }
    }

    /// Validates `url`, copies it into the skins folder and returns the new skin's id.
    func importFile(_ url: URL) throws -> String {
        let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
        if let size = attrs?[.size] as? NSNumber, size.intValue > SkinSpec.maxFileBytes { throw SkinError(message: L("皮肤文件超过 2 MB 上限", "The skin file is larger than the 2 MB limit", "Файл скина больше допустимых 2 МБ")) }
        guard let data = try? Data(contentsOf: url) else { throw SkinError(message: L("无法打开这个文件", "Couldn't open this file", "Не удалось открыть файл")) }
        let spec = try SkinSpec.parse(data)
        do {
            try FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
            try data.write(to: Self.directory.appendingPathComponent("\(spec.id).kurocat"), options: .atomic)
        } catch {
            throw SkinError(message: L("保存皮肤失败：无法写入 \(Self.directory.path)", "Couldn't save the skin: can't write to \(Self.directory.path)", "Не удалось сохранить скин: нет записи в \(Self.directory.path)"))
        }
        reload()
        return spec.id
    }

    @discardableResult
    func remove(id: String) -> Bool {
        guard id.count == 16, id.allSatisfy({ "0123456789abcdef".contains($0) }) else { return false }
        let ok = (try? FileManager.default.removeItem(at: Self.directory.appendingPathComponent("\(id).kurocat"))) != nil
        reload()
        return ok
    }

    @discardableResult
    func removeMany(ids: [String]) -> (removed: [String], failed: [String]) {
        var removed: [String] = []
        var failed: [String] = []
        let fm = FileManager.default
        for id in ids {
            guard id.count == 16, id.allSatisfy({ "0123456789abcdef".contains($0) }) else {
                failed.append(id)
                continue
            }
            let url = Self.directory.appendingPathComponent("\(id).kurocat")
            if (try? fm.removeItem(at: url)) != nil {
                removed.append(id)
            } else {
                failed.append(id)
            }
        }
        reload()
        return (removed, failed)
    }

    /// Display name with short ID suffix when multiple imported skins share the same name.
    func displayName(for skin: SkinSpec) -> String {
        let dupCount = skins.filter { $0.name == skin.name }.count
        if dupCount > 1 {
            return "\(skin.name) (#\(skin.id.prefix(4)))"
        }
        return skin.name
    }

    /// Renames an imported skin by updating the JSON `"name"` field, writing the new content-hashed file,
    /// removing the old file, and returning the new skin id.
    func rename(id: String, newName: String) throws -> String {
        guard id.count == 16, id.allSatisfy({ "0123456789abcdef".contains($0) }) else {
            throw SkinError(message: L("无效的皮肤 ID", "Invalid skin ID", "Недопустимый ID скина"))
        }
        let cleanedScalars = newName.trimmingCharacters(in: .whitespacesAndNewlines).unicodeScalars.filter { $0.value >= 0x20 }
        let cleaned = String(String.UnicodeScalarView(cleanedScalars.prefix(40)))
        if cleaned.isEmpty { throw SkinError(message: L("皮肤名称不能为空", "The skin name can't be empty", "Название скина не может быть пустым")) }

        let oldURL = Self.directory.appendingPathComponent("\(id).kurocat")
        guard let data = try? Data(contentsOf: oldURL) else {
            throw SkinError(message: L("找不到原始皮肤文件", "Couldn't find the original skin file", "Не найден исходный файл скина"))
        }
        guard var obj = (try? JSONSerialization.jsonObject(with: data, options: [])) as? [String: Any] else {
            throw SkinError(message: L("皮肤 JSON 解析失败", "Couldn't parse the skin JSON", "Не удалось разобрать JSON скина"))
        }
        obj["name"] = cleaned
        guard let newData = try? JSONSerialization.data(withJSONObject: obj, options: [.prettyPrinted]) else {
            throw SkinError(message: L("写入皮肤 JSON 失败", "Couldn't write the skin JSON", "Не удалось записать JSON скина"))
        }
        let newSpec = try SkinSpec.parse(newData)
        let newURL = Self.directory.appendingPathComponent("\(newSpec.id).kurocat")
        do {
            try FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
            try newData.write(to: newURL, options: .atomic)
            if newSpec.id != id {
                try? FileManager.default.removeItem(at: oldURL)
            }
        } catch {
            throw SkinError(message: L("保存重命名后的皮肤失败", "Couldn't save the renamed skin", "Не удалось сохранить переименованный скин"))
        }
        reload()
        return newSpec.id
    }
}

// MARK: - Custom Keyboard & Mouse Skins (.kurokb / keyboard.json)

struct KeyboardSkinSpec: Equatable {
    var id = ""
    var name = ""
    var author = ""
    var builtIn = false
    var mouseBody = SkinColor.rgba(0.955, 0.950, 0.925)
    var mouseBorder = SkinColor.rgba(0.14, 0.14, 0.16)
    var wheel = SkinColor.rgba(0.96, 0.69, 0.16)
    var base = SkinColor.rgba(0.10, 0.10, 0.12)
    var deck = SkinColor.rgba(0.14, 0.14, 0.16)
    var key = SkinColor.rgba(0.968, 0.964, 0.942)
    var keyBorder = SkinColor.rgba(0.78, 0.77, 0.74, 0.75)
    var accent = SkinColor.rgba(0.97, 0.70, 0.16)
    var darkText = true

    static let maxFileBytes = 256 * 1024
    static let formatVersion = 1

    static func builtIn(_ theme: KeyboardTheme) -> KeyboardSkinSpec {
        switch theme {
        case .classicMilk:
            return KeyboardSkinSpec(
                id: "builtin:0", name: theme.rawValue, author: "KuroCat", builtIn: true,
                mouseBody: .rgba(0.955, 0.950, 0.925),
                mouseBorder: .rgba(0.14, 0.14, 0.16),
                wheel: .rgba(0.96, 0.69, 0.16),
                base: .rgba(0.10, 0.10, 0.12),
                deck: .rgba(0.14, 0.14, 0.16),
                key: .rgba(0.968, 0.964, 0.942),
                keyBorder: .rgba(0.78, 0.77, 0.74, 0.75),
                accent: .rgba(0.97, 0.70, 0.16),
                darkText: true
            )
        case .midnightHacker:
            return KeyboardSkinSpec(
                id: "builtin:1", name: theme.rawValue, author: "KuroCat", builtIn: true,
                mouseBody: .rgba(0.20, 0.21, 0.24),
                mouseBorder: .rgba(0.08, 0.08, 0.10),
                wheel: .rgba(0.77, 0.94, 0.25),
                base: .rgba(0.06, 0.06, 0.08),
                deck: .rgba(0.10, 0.11, 0.13),
                key: .rgba(0.21, 0.22, 0.25),
                keyBorder: .rgba(0.11, 0.11, 0.13, 0.95),
                accent: .rgba(0.77, 0.94, 0.25),
                darkText: false
            )
        case .retroCream:
            return KeyboardSkinSpec(
                id: "builtin:2", name: theme.rawValue, author: "KuroCat", builtIn: true,
                mouseBody: .rgba(0.90, 0.88, 0.82),
                mouseBorder: .rgba(0.28, 0.26, 0.24),
                wheel: .rgba(0.88, 0.42, 0.24),
                base: .rgba(0.25, 0.24, 0.22),
                deck: .rgba(0.38, 0.36, 0.33),
                key: .rgba(0.90, 0.88, 0.82),
                keyBorder: .rgba(0.68, 0.65, 0.60, 0.85),
                accent: .rgba(0.88, 0.42, 0.24),
                darkText: true
            )
        }
    }

    static func load(contentsOf url: URL) throws -> KeyboardSkinSpec {
        let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
        if let size = attrs?[.size] as? NSNumber, size.intValue > maxFileBytes {
            throw SkinError(message: L("键盘皮肤文件超过 256 KB 上限", "The keyboard skin file is larger than the 256 KB limit", "Файл скина клавиатуры больше допустимых 256 КБ"))
        }
        guard let data = try? Data(contentsOf: url) else { throw SkinError(message: L("无法打开这个键盘皮肤文件", "Couldn't open this keyboard skin file", "Не удалось открыть файл скина клавиатуры")) }
        return try parse(data)
    }

    static func parse(_ data: Data) throws -> KeyboardSkinSpec {
        func fail(_ message: String) -> SkinError { SkinError(message: message) }
        if data.count > maxFileBytes { throw fail(L("键盘皮肤文件超过 256 KB 上限", "The keyboard skin file is larger than the 256 KB limit", "Файл скина клавиатуры больше допустимых 256 КБ")) }
        if data.isEmpty { throw fail(L("键盘皮肤文件是空的", "The keyboard skin file is empty", "Файл скина клавиатуры пустой")) }
        let rootAny: Any
        do { rootAny = try JSONSerialization.jsonObject(with: data, options: []) }
        catch { throw fail(L("不是有效的 JSON（请检查逗号、引号和括号）", "Not valid JSON (check commas, quotes and brackets)", "Некорректный JSON (проверьте запятые, кавычки и скобки)")) }
        guard let root = rootAny as? [String: Any] else { throw fail(L("键盘皮肤最外层必须是 JSON 对象 { … }", "The top level of a keyboard skin must be a JSON object { … }", "Верхний уровень скина клавиатуры должен быть JSON-объектом { … }")) }

        func isNull(_ v: Any?) -> Bool { v == nil || v is NSNull }
        func color(_ v: Any?, _ field: String) throws -> SkinColor? {
            if isNull(v) { return nil }
            guard let s = v as? String else { throw fail(L("\(field) 必须是 \"#RRGGBB\" 或 \"#RRGGBBAA\" 颜色字符串", "\(field) must be a \"#RRGGBB\" or \"#RRGGBBAA\" color string", "\(field) должно быть строкой цвета \"#RRGGBB\" или \"#RRGGBBAA\"")) }
            let chars = Array(s.utf8)
            guard (chars.count == 7 || chars.count == 9), chars[0] == UInt8(ascii: "#") else {
                throw fail(L("\(field) 颜色格式应为 #RRGGBB 或 #RRGGBBAA", "\(field) color must be #RRGGBB or #RRGGBBAA", "Цвет \(field) должен быть в формате #RRGGBB или #RRGGBBAA"))
            }
            var vals = [0, 0, 0, 255]
            for i in 1..<chars.count {
                let c = chars[i]
                let d: Int
                switch c {
                case UInt8(ascii: "0")...UInt8(ascii: "9"): d = Int(c) - 48
                case UInt8(ascii: "a")...UInt8(ascii: "f"): d = Int(c) - 87
                case UInt8(ascii: "A")...UInt8(ascii: "F"): d = Int(c) - 55
                default: throw fail(L("\(field) 颜色里有非十六进制字符", "\(field) color has non-hex characters", "В цвете \(field) есть не шестнадцатеричные символы"))
                }
                let k = (i - 1) / 2
                if (i - 1) % 2 == 0 { vals[k] = 0 }
                vals[k] = vals[k] * 16 + d
            }
            return .rgba(CGFloat(vals[0]) / 255, CGFloat(vals[1]) / 255, CGFloat(vals[2]) / 255, CGFloat(vals[3]) / 255)
        }
        func trimmed(_ s: String, _ maxChars: Int) -> String {
            let t = s.trimmingCharacters(in: .whitespacesAndNewlines).unicodeScalars.filter { $0.value >= 0x20 }
            return String(String.UnicodeScalarView(t.prefix(maxChars)))
        }

        if let ver = root["formatVersion"], !isNull(ver) {
            guard let vn = (ver as? NSNumber)?.doubleValue, vn == vn.rounded() else { throw fail(L("formatVersion 必须是整数", "formatVersion must be an integer", "formatVersion должно быть целым числом")) }
            if vn > Double(formatVersion) { throw fail(L("这个键盘皮肤使用了更新的格式，请先升级 KuroCat", "This keyboard skin uses a newer format. Please update KuroCat first", "Скин клавиатуры использует более новый формат. Сначала обновите KuroCat")) }
            if vn < 1 { throw fail(L("formatVersion 无效", "formatVersion is invalid", "Недопустимое значение formatVersion")) }
        }
        guard let nameRaw = root["name"] as? String else { throw fail(L("缺少键盘皮肤名称 name", "The keyboard skin name (name) is missing", "Не указано название скина клавиатуры (name)")) }
        let name = trimmed(nameRaw, 40)
        if name.isEmpty { throw fail(L("键盘皮肤名称 name 不能为空", "The keyboard skin name (name) can't be empty", "Название скина клавиатуры (name) не может быть пустым")) }
        var author = ""
        if let aRaw = root["author"] as? String { author = trimmed(aRaw, 40) }

        guard let cols = root["colors"] as? [String: Any] else { throw fail(L("缺少键盘配色对象 colors", "The colors object is missing", "Нет объекта цветов (colors)")) }
        guard let key = try color(cols["key"], "colors.key") else { throw fail(L("缺少键帽颜色 colors.key", "The keycap color colors.key is missing", "Не указан цвет клавиш colors.key")) }
        let deck = try color(cols["deck"], "colors.deck") ?? .rgba(0.14, 0.14, 0.16)
        let base = try color(cols["base"], "colors.base") ?? .rgba(deck.r * 0.72, deck.g * 0.72, deck.b * 0.72)
        let keyBorder = try color(cols["keyBorder"], "colors.keyBorder") ?? .rgba(deck.r, deck.g, deck.b, 0.78)
        let accent = try color(cols["accent"], "colors.accent") ?? .rgba(0.97, 0.70, 0.16)
        let mouseBody = try color(cols["mouseBody"], "colors.mouseBody") ?? key
        let mouseBorder = try color(cols["mouseBorder"], "colors.mouseBorder") ?? base
        let wheel = try color(cols["wheel"], "colors.wheel") ?? accent
        let darkText = (cols["darkText"] as? Bool) ?? (key.luminance >= 0.45)

        return KeyboardSkinSpec(
            id: SkinSpec.contentId(data), name: name, author: author, builtIn: false,
            mouseBody: mouseBody, mouseBorder: mouseBorder, wheel: wheel,
            base: base, deck: deck, key: key, keyBorder: keyBorder, accent: accent,
            darkText: darkText
        )
    }

    /// Quick sniffer to distinguish a keyboard JSON from a cat `.kurocat` JSON when dropping `.json` files.
    static func looksLikeKeyboardJSON(_ url: URL) -> Bool {
        let ext = url.pathExtension.lowercased()
        if ext == "kurokb" { return true }
        guard ext == "json",
              let data = try? Data(contentsOf: url),
              data.count <= maxFileBytes,
              let obj = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any],
              obj["colors"] is [String: Any] else { return false }
        return true
    }
}

final class KeyboardSkinLibrary {
    static let shared = KeyboardSkinLibrary()
    private(set) var skins: [KeyboardSkinSpec] = []
    private(set) var revision: Int = 0

    private init() { reload() }

    static var directory: URL {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support")
        return base.appendingPathComponent("KuroCat/keyboards", isDirectory: true)
    }

    func reload() {
        let fm = FileManager.default
        let files = (try? fm.contentsOfDirectory(at: Self.directory, includingPropertiesForKeys: nil)) ?? []
        skins = files.filter { ["kurokb", "json"].contains($0.pathExtension.lowercased()) }
            .compactMap { try? KeyboardSkinSpec.load(contentsOf: $0) }
            .sorted { $0.name < $1.name }
        revision += 1
    }

    func skin(id: String) -> KeyboardSkinSpec? {
        id.isEmpty ? nil : skins.first { $0.id == id }
    }

    func importFile(_ url: URL) throws -> String {
        let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
        if let size = attrs?[.size] as? NSNumber, size.intValue > KeyboardSkinSpec.maxFileBytes {
            throw SkinError(message: L("键盘皮肤文件超过 256 KB 上限", "The keyboard skin file is larger than the 256 KB limit", "Файл скина клавиатуры больше допустимых 256 КБ"))
        }
        guard let data = try? Data(contentsOf: url) else { throw SkinError(message: L("无法打开这个文件", "Couldn't open this file", "Не удалось открыть файл")) }
        let spec = try KeyboardSkinSpec.parse(data)
        do {
            try FileManager.default.createDirectory(at: Self.directory, withIntermediateDirectories: true)
            try data.write(to: Self.directory.appendingPathComponent("\(spec.id).kurokb"), options: .atomic)
        } catch {
            throw SkinError(message: L("保存键盘皮肤失败：无法写入 \(Self.directory.path)", "Couldn't save the keyboard skin: can't write to \(Self.directory.path)", "Не удалось сохранить скин клавиатуры: нет записи в \(Self.directory.path)"))
        }
        reload()
        return spec.id
    }

    @discardableResult
    func remove(id: String) -> Bool {
        guard id.count == 16, id.allSatisfy({ "0123456789abcdef".contains($0) }) else { return false }
        let ok = (try? FileManager.default.removeItem(at: Self.directory.appendingPathComponent("\(id).kurokb"))) != nil
        reload()
        return ok
    }
}

// <rig:generated> generated by scripts/gen-rig.py from shared/rig.json; edit that file, not this block
enum KuroRig {
    static let canvasWidth: CGFloat = 360.0
    static let canvasHeight: CGFloat = 320.0
    static let seatX: CGFloat = 184.0
    static let seatY: CGFloat = 226.0
    static let yawPerUnit: CGFloat = 0.5
    static let pitchPerUnit: CGFloat = 0.36
    static let maxHeadYaw: CGFloat = 1.0
    static let headShiftPerYaw: CGFloat = 7.5
    static let domeRadiusX: CGFloat = 46.0
    static let domeRadiusY: CGFloat = 40.0
    static let domeDepth: CGFloat = 29.6
    static let planeDepth: CGFloat = 27.5
    static let lieSquash: CGFloat = 0.42
    static let squashWiden: CGFloat = 0.55
    static let lieWiden: CGFloat = 0.03

    static let gamepadHitHalfWidth: CGFloat = 62.0
    static let gamepadHitTop: CGFloat = -28.0
    static let gamepadHitBottom: CGFloat = 30.0
    static let gamepadCenterY: CGFloat = 174.0
    static let gamepadTailWidth: CGFloat = 8.6
    static let gamepadTailRadiusX: CGFloat = 1.5
    static let gamepadTailRadiusY: CGFloat = 18.0
    static let gamepadTailHalfSpan: CGFloat = 19.0
    static let gamepadTailRootX: CGFloat = 30.0
    static let gamepadTailRootY: CGFloat = -5.0
    static let gamepadTailBendX: CGFloat = 66.0
    static let gamepadTailBendY: CGFloat = -23.0
    static let gamepadPawX: CGFloat = 51.0
    static let gamepadPawY: CGFloat = -21.0
    static let gamepadBadgeX: CGFloat = 67.0
    static let gamepadBadgeY: CGFloat = -49.0
    static let gamepadTailFirstX: CGFloat = 75.0
    static let gamepadTailFirstY: CGFloat = 7.0
    static let gamepadTailSecondX: CGFloat = 91.0
    static let gamepadTailSecondY: CGFloat = 16.0
    static let gamepadTailReturnX: CGFloat = -13.0
    static let gamepadTailReturnY: CGFloat = -17.0
    static let gamepadTailBridgeX: CGFloat = 30.0
    static let gamepadTailBridgeY: CGFloat = -20.0
    static let gamepadTailTipC1X: CGFloat = -23.0
    static let gamepadTailTipC1Y: CGFloat = -21.0
    static let gamepadTailTipC2X: CGFloat = -27.0
    static let gamepadTailTipC2Y: CGFloat = -12.0
    static let gamepadTailTipX: CGFloat = -22.0
    static let gamepadTailTipY: CGFloat = -11.0
    static let gamepadPawStepX: CGFloat = 3.4
    static let gamepadPawStepY: CGFloat = 2.2
    static let gamepadPawRestX: CGFloat = 16.0
    static let gamepadPawRestY: CGFloat = 12.0
    static let gamepadShapes: [(color: UInt32, outline: Bool, layouts: Int, path: [[CGFloat]])] = [
        (0x535866, false, 7, [[-29.0, -19.6, 11.0, 5.0]]),
        (0x535866, false, 7, [[18.0, -19.6, 11.0, 5.0]]),
        (0x272A32, false, 4, [[-39.0, -18.0], [39.0, -18.0], [42.0, -18.0, 42.0, -18.0, 42.0, -15.0], [42.0, -13.0], [42.0, -10.0, 42.0, -10.0, 39.0, -10.0], [-39.0, -10.0], [-42.0, -10.0, -42.0, -10.0, -42.0, -13.0], [-42.0, -15.0], [-42.0, -18.0, -42.0, -18.0, -39.0, -18.0]]),
        (0x7F8595, false, 4, [[-36.6, -16.9], [36.6, -16.9], [37.0, -16.9, 37.0, -16.9, 37.0, -16.5], [37.0, -16.499999999999996], [37.0, -16.099999999999998, 37.0, -16.099999999999998, 36.6, -16.099999999999998], [-36.6, -16.099999999999998], [-37.0, -16.099999999999998, -37.0, -16.099999999999998, -37.0, -16.499999999999996], [-37.0, -16.5], [-37.0, -16.9, -37.0, -16.9, -36.6, -16.9]]),
        (0x414552, true, 5, [[-44.0, -25.0], [-32.0, -25.0], [-29.0, -25.0, -29.0, -25.0, -29.0, -22.0], [-29.0, -15.0], [-29.0, -12.0, -29.0, -12.0, -32.0, -12.0], [-44.0, -12.0], [-47.0, -12.0, -47.0, -12.0, -47.0, -15.0], [-47.0, -22.0], [-47.0, -25.0, -47.0, -25.0, -44.0, -25.0]]),
        (0x414552, true, 5, [[44.0, -25.0], [32.0, -25.0], [29.0, -25.0, 29.0, -25.0, 29.0, -22.0], [29.0, -15.0], [29.0, -12.0, 29.0, -12.0, 32.0, -12.0], [44.0, -12.0], [47.0, -12.0, 47.0, -12.0, 47.0, -15.0], [47.0, -22.0], [47.0, -25.0, 47.0, -25.0, 44.0, -25.0]]),
        (0x393D46, true, 2, [[-44.0, -25.0], [-34.0, -25.0], [-29.0, -25.0, -29.0, -25.0, -29.0, -20.0], [-29.0, -17.0], [-29.0, -12.0, -29.0, -12.0, -34.0, -12.0], [-44.0, -12.0], [-49.0, -12.0, -49.0, -12.0, -49.0, -17.0], [-49.0, -20.0], [-49.0, -25.0, -49.0, -25.0, -44.0, -25.0]]),
        (0x393D46, true, 2, [[44.0, -25.0], [34.0, -25.0], [29.0, -25.0, 29.0, -25.0, 29.0, -20.0], [29.0, -17.0], [29.0, -12.0, 29.0, -12.0, 34.0, -12.0], [44.0, -12.0], [49.0, -12.0, 49.0, -12.0, 49.0, -17.0], [49.0, -20.0], [49.0, -25.0, 49.0, -25.0, 44.0, -25.0]]),
        (0x656C7D, false, 3, [[-46.0, -20.4], [-30.0, -20.4], [-27.0, -20.4, -27.0, -20.4, -27.0, -17.4], [-27.0, -13.399999999999999], [-27.0, -10.399999999999999, -27.0, -10.399999999999999, -30.0, -10.399999999999999], [-46.0, -10.399999999999999], [-49.0, -10.399999999999999, -49.0, -10.399999999999999, -49.0, -13.399999999999999], [-49.0, -17.4], [-49.0, -20.4, -49.0, -20.4, -46.0, -20.4]]),
        (0x656C7D, false, 3, [[46.0, -20.4], [30.0, -20.4], [27.0, -20.4, 27.0, -20.4, 27.0, -17.4], [27.0, -13.399999999999999], [27.0, -10.399999999999999, 27.0, -10.399999999999999, 30.0, -10.399999999999999], [46.0, -10.399999999999999], [49.0, -10.399999999999999, 49.0, -10.399999999999999, 49.0, -13.399999999999999], [49.0, -17.4], [49.0, -20.4, 49.0, -20.4, 46.0, -20.4]]),
        (0x454B57, false, 4, [[-46.0, -20.4], [-30.0, -20.4], [-27.0, -20.4, -27.0, -20.4, -27.0, -17.4], [-27.0, -13.399999999999999], [-27.0, -10.399999999999999, -27.0, -10.399999999999999, -30.0, -10.399999999999999], [-46.0, -10.399999999999999], [-49.0, -10.399999999999999, -49.0, -10.399999999999999, -49.0, -13.399999999999999], [-49.0, -17.4], [-49.0, -20.4, -49.0, -20.4, -46.0, -20.4]]),
        (0x454B57, false, 4, [[46.0, -20.4], [30.0, -20.4], [27.0, -20.4, 27.0, -20.4, 27.0, -17.4], [27.0, -13.399999999999999], [27.0, -10.399999999999999, 27.0, -10.399999999999999, 30.0, -10.399999999999999], [46.0, -10.399999999999999], [49.0, -10.399999999999999, 49.0, -10.399999999999999, 49.0, -13.399999999999999], [49.0, -17.4], [49.0, -20.4, 49.0, -20.4, 46.0, -20.4]]),
        (0x8F96A5, false, 7, [[-43.7, -23.5], [-33.3, -23.5], [-33.0, -23.5, -33.0, -23.5, -33.0, -23.2], [-33.0, -23.1], [-33.0, -22.8, -33.0, -22.8, -33.3, -22.8], [-43.7, -22.8], [-44.0, -22.8, -44.0, -22.8, -44.0, -23.1], [-44.0, -23.2], [-44.0, -23.5, -44.0, -23.5, -43.7, -23.5]]),
        (0x8F96A5, false, 7, [[43.7, -23.5], [33.3, -23.5], [33.0, -23.5, 33.0, -23.5, 33.0, -23.2], [33.0, -23.1], [33.0, -22.8, 33.0, -22.8, 33.3, -22.8], [43.7, -22.8], [44.0, -22.8, 44.0, -22.8, 44.0, -23.1], [44.0, -23.2], [44.0, -23.5, 44.0, -23.5, 43.7, -23.5]]),
        (0xA0A7B9, true, 3, [[-31.0, -14.0], [-13.0, -17.0, 13.0, -17.0, 31.0, -14.0], [47.0, -17.0, 52.0, -7.0, 57.0, 13.0], [63.0, 32.0, 52.0, 33.0, 43.0, 25.0], [37.0, 21.0, 34.0, 16.0, 28.0, 12.0], [12.0, 14.0, -12.0, 14.0, -28.0, 12.0], [-34.0, 16.0, -37.0, 21.0, -43.0, 25.0], [-52.0, 33.0, -63.0, 32.0, -57.0, 13.0], [-52.0, -7.0, -47.0, -17.0, -31.0, -14.0]]),
        (0xE3E5EE, false, 3, [[-30.0, -13.0], [-12.0, -16.0, 12.0, -16.0, 30.0, -13.0], [46.0, -16.0, 51.0, -6.0, 56.0, 13.0], [61.0, 30.0, 52.0, 31.0, 44.0, 24.0], [38.0, 20.0, 34.0, 15.0, 28.0, 11.0], [12.0, 13.0, -12.0, 13.0, -28.0, 11.0], [-34.0, 15.0, -38.0, 20.0, -44.0, 24.0], [-52.0, 31.0, -61.0, 30.0, -56.0, 13.0], [-51.0, -6.0, -46.0, -16.0, -30.0, -13.0]]),
        (0x4A4C59, true, 4, [[-31.0, -14.0], [-13.0, -17.0, 13.0, -17.0, 31.0, -14.0], [47.0, -17.0, 52.0, -7.0, 57.0, 13.0], [63.0, 32.0, 52.0, 33.0, 43.0, 25.0], [37.0, 21.0, 34.0, 16.0, 28.0, 12.0], [12.0, 14.0, -12.0, 14.0, -28.0, 12.0], [-34.0, 16.0, -37.0, 21.0, -43.0, 25.0], [-52.0, 33.0, -63.0, 32.0, -57.0, 13.0], [-52.0, -7.0, -47.0, -17.0, -31.0, -14.0]]),
        (0x606473, false, 4, [[-30.0, -13.0], [-12.0, -16.0, 12.0, -16.0, 30.0, -13.0], [46.0, -16.0, 51.0, -6.0, 56.0, 13.0], [61.0, 30.0, 52.0, 31.0, 44.0, 24.0], [38.0, 20.0, 34.0, 15.0, 28.0, 11.0], [12.0, 13.0, -12.0, 13.0, -28.0, 11.0], [-34.0, 15.0, -38.0, 20.0, -44.0, 24.0], [-52.0, 31.0, -61.0, 30.0, -56.0, 13.0], [-51.0, -6.0, -46.0, -16.0, -30.0, -13.0]]),
        (0x353946, false, 2, [[-40.0, -13.0], [40.0, -13.0], [38.0, -10.0, 36.0, -8.0, 34.0, -5.0], [29.0, 1.0, 26.0, 9.0, 24.0, 12.0], [-24.0, 12.0], [-26.0, 9.0, -29.0, 1.0, -34.0, -5.0], [-36.0, -8.0, -38.0, -10.0, -40.0, -13.0]]),
        (0x3D404E, false, 4, [[-40.0, -13.0], [40.0, -13.0], [38.0, -10.0, 36.0, -8.0, 34.0, -5.0], [29.0, 1.0, 26.0, 9.0, 24.0, 12.0], [-24.0, 12.0], [-26.0, 9.0, -29.0, 1.0, -34.0, -5.0], [-36.0, -8.0, -38.0, -10.0, -40.0, -13.0]]),
        (0x629DD3, false, 2, [[-35.0, -11.0], [-24.0, -14.0, 24.0, -14.0, 35.0, -11.0], [31.0, -9.0], [-22.0, -12.0, -29.0, -9.0, -31.0, -9.0], [-35.0, -11.0]]),
        (0xACDFF8, false, 2, [[-33.0, -11.0], [-18.0, -14.0, 18.0, -14.0, 33.0, -11.0], [31.0, -10.0], [-19.0, -12.8, -22.0, -12.8, -31.0, -10.0]]),
        (0xA6ADBF, false, 1, [[-24.5, -10.6], [24.5, -10.6], [27.5, -10.6, 27.5, -10.6, 27.5, -7.6], [27.5, 7.4], [27.5, 10.4, 27.5, 10.4, 24.5, 10.4], [-24.5, 10.4], [-27.5, 10.4, -27.5, 10.4, -27.5, 7.4], [-27.5, -7.6], [-27.5, -10.6, -27.5, -10.6, -24.5, -10.6]]),
        (0xD5D9E6, false, 1, [[-24.400000000000002, -9.8], [24.400000000000002, -9.8], [26.6, -9.8, 26.6, -9.8, 26.6, -7.6000000000000005], [26.6, 7.399999999999998], [26.6, 9.599999999999998, 26.6, 9.599999999999998, 24.400000000000002, 9.599999999999998], [-24.400000000000002, 9.599999999999998], [-26.6, 9.599999999999998, -26.6, 9.599999999999998, -26.6, 7.399999999999998], [-26.6, -7.6000000000000005], [-26.6, -9.8, -26.6, -9.8, -24.400000000000002, -9.8]]),
        (0xE9EBF3, false, 1, [[-22.6, 7.4], [22.6, 7.4], [23.0, 7.4, 23.0, 7.4, 23.0, 7.800000000000001], [23.0, 7.9], [23.0, 8.3, 23.0, 8.3, 22.6, 8.3], [-22.6, 8.3], [-23.0, 8.3, -23.0, 8.3, -23.0, 7.9], [-23.0, 7.800000000000001], [-23.0, 7.4, -23.0, 7.4, -22.6, 7.4]]),
        (0x9EA5B6, false, 1, [[-3.15, -7.4], [3.15, -7.4], [4.0, -7.4, 4.0, -7.4, 4.0, -6.550000000000001], [4.0, -6.45], [4.0, -5.6000000000000005, 4.0, -5.6000000000000005, 3.15, -5.6000000000000005], [-3.15, -5.6000000000000005], [-4.0, -5.6000000000000005, -4.0, -5.6000000000000005, -4.0, -6.45], [-4.0, -6.550000000000001], [-4.0, -7.4, -4.0, -7.4, -3.15, -7.4]]),
        (0xF4F4FA, false, 3, [[-45.0, -8.0], [-50.0, -2.0, -55.0, 14.0, -53.0, 21.0], [-51.0, 21.0], [-52.0, 14.0, -48.0, 0.0, -44.0, -7.0]]),
        (0xF4F4FA, false, 3, [[45.0, -8.0], [50.0, -2.0, 55.0, 14.0, 53.0, 21.0], [51.0, 21.0], [52.0, 14.0, 48.0, 0.0, 44.0, -7.0]]),
        (0x858C9F, false, 4, [[-45.0, -8.0], [-50.0, -2.0, -55.0, 14.0, -53.0, 21.0], [-51.0, 21.0], [-52.0, 14.0, -48.0, 0.0, -44.0, -7.0]]),
        (0x858C9F, false, 4, [[45.0, -8.0], [50.0, -2.0, 55.0, 14.0, 53.0, 21.0], [51.0, 21.0], [52.0, 14.0, 48.0, 0.0, 44.0, -7.0]]),
        (0xA3AABD, false, 3, [[-47.0, 6.4, 1.7, 1.7]]),
        (0xA3AABD, false, 3, [[45.3, 6.4, 1.7, 1.7]]),
        (0xA0A7BD, false, 4, [[-47.0, 6.4, 1.7, 1.7]]),
        (0xA0A7BD, false, 4, [[45.3, 6.4, 1.7, 1.7]]),
    ]
}
// </rig:generated>
