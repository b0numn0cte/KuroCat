import Foundation
import Darwin

/// System "Now Playing" state (what the play/pause key controls), read through the bundled
/// `third_party/mediaremote-adapter` (`/usr/bin/perl` loads its framework; works on 15.4+, no prompt).
/// Music players and browsers register while they play; idle DAWs, calls and KuroCat do not.
///
/// `start()` runs the adapter's self-test, then keeps one `stream` process alive for low-latency
/// updates. While `isPlaying` is true, a single controlled `get` snapshot runs periodically (4 s)
/// to reconcile stale state if the stream misses a stop event (e.g. closing a browser tab).
/// `isPlaying` is false whenever the stream isn't running or its pipe ends/errors. Every failure
/// is retried with backoff, and monotonic generations isolate callbacks from superseded processes.
final class NowPlayingMonitor {
    struct Config {
        var ownBundleID: String
        var snapshotInterval: TimeInterval
        var snapshotTimeout: TimeInterval
        var selfTestTimeout: TimeInterval
        var initialRetryDelay: TimeInterval
        var terminateGracePeriod: TimeInterval
        var makeSelfTestProcess: () -> Process?
        var makeStreamProcess: () -> Process?
        var makeSnapshotProcess: () -> Process?

        static var production: Config {
            Config(
                ownBundleID: (Bundle.main.bundleIdentifier ?? "").lowercased(),
                snapshotInterval: 4.0,
                snapshotTimeout: 4.0,
                selfTestTimeout: 8.0,
                initialRetryDelay: 2.0,
                terminateGracePeriod: 1.0,
                makeSelfTestProcess: {
                    guard let p = NowPlayingMonitor.paths else { return nil }
                    return NowPlayingMonitor.adapterProcess([p.script, p.framework, p.testClient, "test"])
                },
                makeStreamProcess: {
                    guard let p = NowPlayingMonitor.paths else { return nil }
                    // --allow-missing-title: untagged local files have no title but still count as playing.
                    return NowPlayingMonitor.adapterProcess([
                        p.script, p.framework, "stream",
                        "--no-diff", "--no-artwork", "--allow-missing-title", "--debounce=200",
                    ])
                },
                makeSnapshotProcess: {
                    guard let p = NowPlayingMonitor.paths else { return nil }
                    return NowPlayingMonitor.adapterProcess([
                        p.script, p.framework, "get",
                        "--no-artwork", "--allow-missing-title",
                    ])
                }
            )
        }
    }

    private static let maxSnapshotOutputBytes = 262_144

    private static let paths: (script: String, framework: String, testClient: String)? = {
        let b = Bundle.main
        guard let script = b.url(forResource: "mediaremote-adapter", withExtension: "pl"),
              let fw = b.privateFrameworksURL?.appendingPathComponent("MediaRemoteAdapter.framework"),
              let client = b.url(forAuxiliaryExecutable: "MediaRemoteAdapterTestClient"),
              FileManager.default.fileExists(atPath: fw.path) else { return nil }
        return (script.path, fw.path, client.path)
    }()

    private let config: Config
    private let ownBundleID: String
    private let queue = DispatchQueue(label: "com.kurocat.nowplaying", qos: .utility)

    // Shared with the caller's thread: guarded by `lock`.
    private let lock = NSLock()
    private var wanted = false
    private var generation: UInt64 = 0
    private var nextTimerID: UInt64 = 0
    private var testProcess: Process?
    private var stream: Process?
    private var streamOutputHandle: FileHandle?
    private var snapshotProcess: Process?
    private var retryTimer: (id: UInt64, item: DispatchWorkItem)?
    private var snapshotTimer: (id: UInt64, item: DispatchWorkItem)?
    private var snapshotTimeoutTimer: (id: UInt64, item: DispatchWorkItem)?
    private var playing = false

    // Only touched on `queue`.
    private var verified = false             // self-test passed and the stream has not proven broken since
    private var retryDelay: TimeInterval
    private var silentExits = 0              // consecutive stream exits/EOFs before any output
    private var streamProducedOutput = false
    private var streamEventSeq: UInt64 = 0
    private var lineBuffer = Data()

    init(config: Config = .production) {
        self.config = config
        self.ownBundleID = config.ownBundleID.lowercased()
        self.retryDelay = config.initialRetryDelay
    }

    deinit {
        stop()
    }

    /// True while some app other than KuroCat reports active playback.
    var isPlaying: Bool {
        lock.lock(); defer { lock.unlock() }
        return playing
    }

    /// Idempotent. Safe to call every poll.
    func start() {
        let genToStart: UInt64? = withLock {
            if wanted { return nil }
            wanted = true
            return generation
        }
        if let gen = genToStart {
            queue.async { [weak self] in self?.attempt(forGeneration: gen) }
        }
    }

    /// Sends SIGTERM to all child processes before returning (the adapter exits on it); doesn't wait.
    func stop() {
        let cleanup: (stream: Process?, handle: FileHandle?, test: Process?, snapshot: Process?) = withLock {
            wanted = false
            generation &+= 1
            playing = false

            retryTimer?.item.cancel()
            retryTimer = nil
            snapshotTimer?.item.cancel()
            snapshotTimer = nil
            snapshotTimeoutTimer?.item.cancel()
            snapshotTimeoutTimer = nil

            let proc = stream
            let handle = streamOutputHandle
            let test = testProcess
            let snap = snapshotProcess
            stream = nil
            streamOutputHandle = nil
            testProcess = nil
            snapshotProcess = nil
            return (proc, handle, test, snap)
        }

        cleanup.handle?.readabilityHandler = nil
        if let proc = cleanup.stream { terminate(proc) }
        if let test = cleanup.test { terminate(test) }
        if let snap = cleanup.snapshot { terminate(snap) }
    }

    private func terminate(_ proc: Process) {
        guard proc.isRunning else { return }
        proc.terminate()
        let grace = config.terminateGracePeriod
        DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + grace) {
            let pid = proc.processIdentifier
            if proc.isRunning && pid > 0 { kill(pid, SIGKILL) }
        }
    }

    // MARK: - Private (all on `queue` unless noted)

    private func withLock<T>(_ body: () -> T) -> T {
        lock.lock(); defer { lock.unlock() }
        return body()
    }

    /// Self-test if needed, then launch the stream. Any failure schedules another attempt.
    private func attempt(forGeneration gen: UInt64) {
        guard withLock({ wanted && generation == gen && stream == nil }) else { return }
        if !verified {
            let passed = runSelfTest(forGeneration: gen)
            guard withLock({ wanted && generation == gen && stream == nil }) else { return }
            verified = passed
            guard verified else {
                scheduleAttempt(forGeneration: gen, maxDelay: 600)
                return
            }
            retryDelay = config.initialRetryDelay
        }
        launchStream(forGeneration: gen)
    }

    private func scheduleAttempt(forGeneration gen: UInt64, maxDelay: TimeInterval) {
        let scheduled: (delay: TimeInterval, work: DispatchWorkItem)? = withLock {
            guard wanted && generation == gen && stream == nil && retryTimer == nil else { return nil }
            let delay = min(retryDelay, maxDelay)
            retryDelay = min(delay * 2, maxDelay)
            nextTimerID &+= 1
            let id = nextTimerID
            let work = DispatchWorkItem { [weak self] in
                guard let self else { return }
                let shouldRun = self.withLock { () -> Bool in
                    guard self.retryTimer?.id == id else { return false }
                    self.retryTimer = nil
                    return self.wanted && self.generation == gen && self.stream == nil
                }
                if shouldRun {
                    self.attempt(forGeneration: gen)
                }
            }
            retryTimer = (id, work)
            return (delay, work)
        }
        if let scheduled {
            queue.asyncAfter(deadline: .now() + scheduled.delay, execute: scheduled.work)
        }
    }

    /// `/usr/bin/perl` is what still gets MediaRemote access on 15.4+, so the adapter runs under it.
    private static func adapterProcess(_ args: [String]) -> Process {
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: "/usr/bin/perl")
        proc.arguments = args
        proc.standardError = FileHandle.nullDevice
        return proc
    }

    private func runSelfTest(forGeneration gen: UInt64) -> Bool {
        guard let proc = config.makeSelfTestProcess() else { return false }
        proc.standardOutput = FileHandle.nullDevice
        let done = DispatchSemaphore(value: 0)
        proc.terminationHandler = { _ in done.signal() }
        let started: Bool = withLock {
            guard wanted && generation == gen && stream == nil else { return false }
            do {
                try proc.run()
                testProcess = proc
                return true
            } catch {
                proc.terminationHandler = nil
                return false
            }
        }
        guard started else { return false }
        defer { withLock { if testProcess === proc { testProcess = nil } } }
        if done.wait(timeout: .now() + config.selfTestTimeout) == .timedOut {
            terminate(proc)
            return false
        }
        return proc.terminationStatus == 0
    }

    private enum StreamLaunchResult {
        case launched
        case aborted
        case failed(UInt64)
    }

    private func launchStream(forGeneration gen: UInt64) {
        guard let proc = config.makeStreamProcess() else { return }
        let out = Pipe()
        let readHandle = out.fileHandleForReading
        proc.standardOutput = out

        let result: StreamLaunchResult = withLock {
            guard wanted && generation == gen && stream == nil else { return .aborted }
            generation &+= 1
            let newGen = generation

            proc.terminationHandler = { [weak self] finished in
                readHandle.readabilityHandler = nil
                guard let self else { return }
                self.queue.async { self.streamExited(finished, generation: newGen) }
            }

            do {
                try proc.run()
            } catch {
                proc.terminationHandler = nil
                return .failed(newGen)
            }

            stream = proc
            streamOutputHandle = readHandle
            let fd = readHandle.fileDescriptor
            let flags = fcntl(fd, F_GETFL)
            if flags >= 0 { _ = fcntl(fd, F_SETFL, flags | O_NONBLOCK) }
            readHandle.readabilityHandler = { [weak self, weak proc] h in
                // Perform a single POSIX read: FileHandle.read(upToCount:) loops until the buffer
                // fills or EOF, which would stall short JSON lines; availableData can throw ObjC
                // exceptions on closed handles.
                var buf = [UInt8](repeating: 0, count: 8192)
                var n: Int
                repeat {
                    n = Darwin.read(fd, &buf, buf.count)
                } while n < 0 && errno == EINTR

                if n > 0 {
                    guard let self, let proc else {
                        h.readabilityHandler = nil
                        return
                    }
                    let chunk = Data(buf[0..<n])
                    self.queue.async { self.consume(chunk, from: proc, generation: newGen) }
                } else if n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return
                } else {
                    // n == 0 (EOF) or unrecoverable read error.
                    h.readabilityHandler = nil
                    guard let self, let proc else { return }
                    self.queue.async { self.streamPipeEnded(proc, generation: newGen) }
                }
            }
            return .launched
        }

        switch result {
        case .aborted:
            return
        case .failed(let newGen):
            verified = false
            scheduleAttempt(forGeneration: newGen, maxDelay: 600)
        case .launched:
            lineBuffer.removeAll()
            streamProducedOutput = false
            streamEventSeq = 0
        }
    }

    private func streamPipeEnded(_ proc: Process, generation gen: UInt64) {
        handleStreamFailure(proc, generation: gen, terminateProcess: true)
    }

    private func streamExited(_ finished: Process, generation gen: UInt64) {
        handleStreamFailure(finished, generation: gen, terminateProcess: false)
    }

    private func handleStreamFailure(_ proc: Process, generation gen: UInt64, terminateProcess: Bool) {
        let detached: (restart: Bool, nextGen: UInt64, handle: FileHandle?, snapshot: Process?)? = withLock {
            guard stream === proc && generation == gen else { return nil }
            generation &+= 1
            let nextGen = generation
            stream = nil
            let handle = streamOutputHandle
            streamOutputHandle = nil
            playing = false

            snapshotTimer?.item.cancel()
            snapshotTimer = nil
            snapshotTimeoutTimer?.item.cancel()
            snapshotTimeoutTimer = nil
            let snap = snapshotProcess
            snapshotProcess = nil

            return (wanted, nextGen, handle, snap)
        }
        guard let detached else { return }

        detached.handle?.readabilityHandler = nil
        if let snap = detached.snapshot { terminate(snap) }
        if terminateProcess { terminate(proc) }

        lineBuffer.removeAll()
        silentExits = streamProducedOutput ? 0 : silentExits + 1
        if silentExits >= 3 {  // e.g. a macOS update closed the route: self-test again before relaunching
            silentExits = 0
            verified = false
        }
        if detached.restart {
            scheduleAttempt(forGeneration: detached.nextGen, maxDelay: 60)
        }
    }

    /// Ignores output from a stream that has since been stopped or replaced.
    private func consume(_ chunk: Data, from proc: Process, generation gen: UInt64) {
        guard withLock({ wanted && generation == gen && stream === proc }) else { return }
        lineBuffer.append(chunk)
        while let nl = lineBuffer.firstIndex(of: 0x0A) {
            let line = lineBuffer.subdata(in: lineBuffer.startIndex..<nl)
            lineBuffer.removeSubrange(lineBuffer.startIndex...nl)
            handle(line, from: proc, generation: gen)
        }
    }

    private func handle(_ line: Data, from proc: Process, generation gen: UInt64) {
        guard let now = Self.parseStreamLine(line, ownBundleID: ownBundleID) else { return }
        let accepted: Bool = withLock {
            guard wanted && generation == gen && stream === proc else { return false }
            playing = now
            return true
        }
        guard accepted else { return }

        retryDelay = config.initialRetryDelay  // stream is healthy
        streamProducedOutput = true
        streamEventSeq &+= 1
        if now {
            scheduleSnapshotIfNeeded(forGeneration: gen)
        } else {
            cancelSnapshots()
        }
    }

    private func cancelSnapshots() {
        let snap: Process? = withLock {
            snapshotTimer?.item.cancel()
            snapshotTimer = nil
            snapshotTimeoutTimer?.item.cancel()
            snapshotTimeoutTimer = nil
            let current = snapshotProcess
            snapshotProcess = nil
            return current
        }
        if let snap { terminate(snap) }
    }

    private func scheduleSnapshotIfNeeded(forGeneration gen: UInt64) {
        let work: DispatchWorkItem? = withLock {
            guard wanted,
                  generation == gen,
                  stream != nil,
                  playing,
                  snapshotProcess == nil,
                  snapshotTimer == nil else { return nil }
            nextTimerID &+= 1
            let id = nextTimerID
            let item = DispatchWorkItem { [weak self] in
                guard let self else { return }
                let shouldRun = self.withLock { () -> Bool in
                    guard self.snapshotTimer?.id == id else { return false }
                    self.snapshotTimer = nil
                    return self.wanted
                        && self.generation == gen
                        && self.stream != nil
                        && self.playing
                        && self.snapshotProcess == nil
                }
                if shouldRun {
                    self.launchSnapshot(forGeneration: gen)
                }
            }
            snapshotTimer = (id, item)
            return item
        }
        if let work {
            queue.asyncAfter(deadline: .now() + config.snapshotInterval, execute: work)
        }
    }

    private func launchSnapshot(forGeneration gen: UInt64) {
        guard let proc = config.makeSnapshotProcess() else { return }
        let out = Pipe()
        let readHandle = out.fileHandleForReading
        proc.standardOutput = out
        let capturedSeq = streamEventSeq
        // Use terminationHandler + semaphore rather than Process.waitUntilExit(), which can stall
        // on macOS Foundation when called on a GCD worker thread right as the child exits.
        let exited = DispatchSemaphore(value: 0)

        let timeoutItem: DispatchWorkItem? = withLock {
            guard wanted,
                  generation == gen,
                  stream != nil,
                  playing,
                  snapshotProcess == nil else { return nil }
            let prevTerminationHandler = proc.terminationHandler
            proc.terminationHandler = { finished in
                prevTerminationHandler?(finished)
                exited.signal()
            }
            do {
                try proc.run()
            } catch {
                proc.terminationHandler = prevTerminationHandler
                return nil
            }
            snapshotProcess = proc

            nextTimerID &+= 1
            let id = nextTimerID
            let timeout = DispatchWorkItem { [weak self, weak proc] in
                guard let self, let proc else { return }
                let timedOut = self.withLock { () -> Bool in
                    guard self.snapshotTimeoutTimer?.id == id,
                          self.snapshotProcess === proc else { return false }
                    self.snapshotTimeoutTimer = nil
                    self.snapshotProcess = nil
                    return true
                }
                if timedOut {
                    self.terminate(proc)
                    self.scheduleSnapshotIfNeeded(forGeneration: gen)
                }
            }
            snapshotTimeoutTimer = (id, timeout)
            return timeout
        }

        guard let timeoutItem else {
            scheduleSnapshotIfNeeded(forGeneration: gen)
            return
        }

        queue.asyncAfter(deadline: .now() + config.snapshotTimeout, execute: timeoutItem)

        DispatchQueue.global(qos: .utility).async { [weak self] in
            var data = Data()
            while data.count < Self.maxSnapshotOutputBytes {
                guard let chunk = try? readHandle.read(upToCount: 65536), !chunk.isEmpty else { break }
                data.append(chunk)
            }
            try? readHandle.close()
            exited.wait()
            let status = proc.terminationStatus
            guard let self else { return }
            self.queue.async {
                self.snapshotCompleted(proc: proc,
                                       generation: gen,
                                       capturedStreamSeq: capturedSeq,
                                       status: status,
                                       output: data)
            }
        }
    }

    private func snapshotCompleted(proc: Process,
                                   generation gen: UInt64,
                                   capturedStreamSeq: UInt64,
                                   status: Int32,
                                   output: Data) {
        let accepted: Bool = withLock {
            guard snapshotProcess === proc else { return false }
            snapshotTimeoutTimer?.item.cancel()
            snapshotTimeoutTimer = nil
            snapshotProcess = nil
            return wanted && generation == gen && stream != nil
        }
        guard accepted else { return }

        // A newer stream frame arrived while the snapshot was running: keep the fresher stream state.
        guard streamEventSeq == capturedStreamSeq else {
            scheduleSnapshotIfNeeded(forGeneration: gen)
            return
        }

        if status == 0, let snapshotPlaying = Self.parseSnapshotOutput(output, ownBundleID: ownBundleID) {
            withLock {
                if wanted && generation == gen && stream != nil {
                    playing = snapshotPlaying
                }
            }
            if snapshotPlaying {
                scheduleSnapshotIfNeeded(forGeneration: gen)
            }
        } else {
            scheduleSnapshotIfNeeded(forGeneration: gen)
        }
    }

    // MARK: - Parsing

    /// Parses one JSON line emitted by `stream --no-diff`: `{"type":"data","diff":false,"payload":{...}}`.
    /// Returns `nil` when the line is empty or not a JSON object.
    static func parseStreamLine(_ line: Data, ownBundleID: String) -> Bool? {
        guard !line.isEmpty,
              let obj = try? JSONSerialization.jsonObject(with: line) as? [String: Any] else {
            return nil
        }
        // `--no-diff`: every update is the full current state; a missing/null/empty payload = nothing playing.
        return isActivePlayback(obj["payload"] as? [String: Any], ownBundleID: ownBundleID)
    }

    /// Parses the stdout of `get --no-artwork --allow-missing-title`: either a direct JSON payload
    /// object (`{...}`) or literal `null` when nothing is playing. Returns `nil` for empty/malformed output.
    static func parseSnapshotOutput(_ data: Data, ownBundleID: String) -> Bool? {
        guard let raw = String(data: data, encoding: .utf8)?
            .trimmingCharacters(in: .whitespacesAndNewlines),
              !raw.isEmpty,
              let trimmed = raw.data(using: .utf8),
              let json = try? JSONSerialization.jsonObject(with: trimmed, options: [.fragmentsAllowed]) else {
            return nil
        }
        if json is NSNull { return false }
        if let dict = json as? [String: Any] {
            return isActivePlayback(dict, ownBundleID: ownBundleID)
        }
        return nil
    }

    /// Playing only when `playing == true` and the rate (if reported) is above zero. Safari was seen
    /// sending `playing: true, playbackRate: 0` right after pausing. Muted media still counts.
    static func isActivePlayback(_ payload: [String: Any]?, ownBundleID: String) -> Bool {
        guard let p = payload, (p["playing"] as? Bool) == true else { return false }
        if let rate = p["playbackRate"] as? Double, rate <= 0 { return false }
        let normalizedOwn = ownBundleID.lowercased()
        let ids = [p["bundleIdentifier"], p["parentApplicationBundleIdentifier"]]
            .compactMap { ($0 as? String)?.lowercased() }
        if !normalizedOwn.isEmpty && ids.contains(normalizedOwn) { return false }
        return true
    }
}
