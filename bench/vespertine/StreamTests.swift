// SPDX-License-Identifier: Apache-2.0
// Test template. stage.py inserts the local player's GPL-3.0-or-later decoder loops.
import AVFAudio
import CBedholdTrial
import CVespertineDTS
import CryptoKit
import Darwin
import Foundation
import SFBAudioEngine
import Testing
@testable import VespertineAudio

private typealias Input = SceneLongTests.Input
private enum Mode: String, CaseIterable {
    case player, off, retry, follow, both

    var flags: UInt32 {
        switch self {
        case .player, .off: 0
        case .retry: UInt32(BH_RETRY)
        case .follow: UInt32(BH_FOLLOW)
        case .both: UInt32(BH_RETRY | BH_FOLLOW)
        }
    }
}

private struct Cost: Encodable {
    var calls = 0
    var cpu = 0.0
    var maxCPU = 0.0
    var maxWall = 0.0

    mutating func add(_ begin: Double, _ wall: UInt64) {
        let elapsed = Double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - wall) / 1e9
        let used = SceneLongTests.threadCPU() - begin
        calls += 1
        cpu += used
        maxCPU = max(maxCPU, used)
        maxWall = max(maxWall, elapsed)
    }
}

private struct Trace: Encodable {
    var bed: [Int] = []
    var back: [Int] = []
    var fresh: [Int] = []
    var audio: [Int] = []
    var windows: [Int] = []
    var quiet: [Double] = []
    var failed = 0
    var checked = 0
    var candidateMismatch: [Int] = []
    var interruptedPairs: [Int] = []
    var bedRender = Cost()
    var core = Cost()
    var refill = Cost()
}

// Use the real SceneRecovery for packet decoding and routing in every run.
// In the player control it also owns the recovery policy. Otherwise release
// each unscaled bed packet to Bedhold and let Bedhold pair the delayed scene.
private final class Probe {
    let mode: Mode
    let channels: Int
    let native: SceneRecovery
    private let track: OpaquePointer?
    private var state = bh_status()
    private var mix: [Float] = []
    private var out: [Float]
    private var fresh = false
    private var received = 0
    private var produced = 0
    private var candidate: [Float] = []
    private var pending = 0
    private let clean: [Float]
    var trace = Trace()

    init(_ input: Input, mode: Mode, clean: [Float]) throws {
        self.mode = mode
        self.clean = clean
        native = try SceneRecovery(trueHD: input.unit == nil, layout: input.layout)
        channels = input.layout.roles.count
        out = Array(repeating: 0, count: Int(BH_MAX_OUTPUT) * channels)
        var p: OpaquePointer?
        if mode != .player {
            let lfe = try #require(input.layout.roles.firstIndex(of: .lfe))
            guard bh_create_with_options(&p, Int32(channels), Int32(lfe), mode.flags) == BH_OK,
                  bh_get_status(p, &state) == BH_OK else { throw DTSError.decoding }
        }
        track = p
    }

    deinit { bh_destroy(track) }

    var onBed: Bool { track == nil ? native.onBed : state.mode != BH_OBJECTS }
    var verifying: Bool { track == nil ? native.verifying : fresh || state.mode == BH_VERIFYING }
    var waitingForAudio: Bool { track == nil ? native.waitingForAudio : fresh }
    var canTry: Bool {
        if track == nil { return native.canTry }
        guard state.mode == BH_CHANNELS, !fresh, state.attempts < 3 else { return false }
        if mode.flags & UInt32(BH_RETRY) == 0 { return state.object_start == .max }
        let loss = state.final_bed == .max ? state.bed_start : state.final_bed
        return state.attempts == 0 || state.released - loss >= UInt64(BH_COOLDOWN - BH_DWELL)
    }

    // The staged loops wrap only the object codec calls. Include opening
    // the candidate and retiring the previous handle while on channels.
    func render<T>(_ operation: @autoclosure () -> T) -> T {
        guard onBed else { return operation() }
        let start = SceneLongTests.threadCPU()
        let wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        defer { trace.bedRender.add(start, wall) }
        return operation()
    }

    func enqueue(_ bytes: [UInt8], frames: Int, gap: Int) throws {
        try native.enqueue(bytes, frames: frames, gap: gap)
        guard gap == 0, native.concealedFrames == 0 else { throw DTSError.decoding }
        if track != nil {
            mix = native.waiting()
            guard mix.count == frames * channels else { throw DTSError.decoding }
        }
        pending = frames
        received += frames
    }

    func beginVerification(frames: Int) {
        trace.fresh.append(received - frames)
        trace.checked = 0
        produced = 0
        candidate.removeAll(keepingCapacity: true)
        if track == nil { native.beginVerification(frames: frames) }
        else { fresh = true }
    }

    // TrueHD can consume program data before yielding any renderable audio.
    // These units are never owed by the renderer. Start BH_FRESH at its
    // actual PCM origin, keeping the packet-side two-second limit below.
    func waiting() throws -> [Float] {
        if track == nil { return native.waiting() }
        guard fresh, received - trace.fresh.last! <= 96_000 else { throw DTSError.decoding }
        return try call(BH_AUDIO, [], 0)
    }

    private func call(_ event: bh_event, _ samples: [Float], _ n: Int) throws -> [Float] {
        var count = 0
        let begin = SceneLongTests.threadCPU()
        let wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        let error = bh_process(track, event, mix, pending, samples, n, &out, Int(BH_MAX_OUTPUT), &count)
        trace.core.add(begin, wall)
        guard error == BH_OK, bh_get_status(track, &state) == BH_OK else { throw DTSError.decoding }
        pending = 0
        return Array(out.prefix(count * channels))
    }

    func output(_ samples: [Float], frames: Int?, end: Bool = false, restart: Bool = true) throws -> [Float] {
        let wasVerifying = verifying
        let wasBed = onBed
        let n = frames ?? 0
        if wasVerifying {
            guard received - trace.fresh.last! <= 96_000 else { throw DTSError.decoding }
            if !end && trace.audio.count < trace.fresh.count {
                trace.audio.append(received - pending)
            }
            if frames == nil {
                // Pairs already held before an integrity failure, excluding renderer lag.
                let held = track == nil ? trace.checked :
                    Int(state.received - state.released) - (received - pending - trace.audio.last! - produced)
                trace.interruptedPairs.append(held)
            }
            // Observe the player's actual whole-packet check for the failure census.
            if track == nil && produced >= 6144 && (trace.checked > 0 || restart) && n > 0 {
                if trace.checked == 0 { trace.windows.append(trace.audio.last! + produced) }
                trace.checked += n
            }
            candidate.append(contentsOf: samples.prefix(n * channels))
            produced += n
        }
        var block: [Float]
        if track == nil {
            block = try native.output(samples, frames: frames, end: end, restart: restart)
            pending = 0
            if wasVerifying && native.onBed {
                if native.verifying && trace.checked >= 6624 {
                    var power = 0.0
                    for i in block.indices where i % channels != 3 { power += Double(block[i]) * Double(block[i]) }
                    trace.quiet.append(10 * log10(max(1e-30, power / Double(block.count))))
                    trace.checked = 0
                } else if !native.verifying && trace.checked >= 6624 {
                    trace.failed += 1
                }
            }
        } else {
            let event: bh_event
            if fresh {
                guard frames != nil else { throw DTSError.decoding }
                event = BH_FRESH
                fresh = false
            } else if frames == nil && (!wasBed || wasVerifying) {
                event = BH_FAULT
            } else if wasVerifying && restart && n > 0 {
                event = BH_SYNC
            } else {
                event = BH_AUDIO
            }
            block = try call(event, samples, n)
        }
        if !wasBed && onBed {
            let at = track == nil ? Int(native.handoffs.finalBed ?? native.bedStart!)
                : Int(state.final_bed == .max ? state.bed_start : state.final_bed)
            trace.bed.append(at)
        }
        if wasBed && !onBed {
            let at = track == nil ? Int(native.objectStart!) : Int(state.object_start)
            trace.back.append(at)
            let start = (at - trace.audio.last!) * channels
            guard start >= 0, candidate.count - start >= 6624 * channels else { throw DTSError.decoding }
            // Also check the raw candidate under the fade, which the output alone cannot reveal.
            var bad = 0
            for i in start..<candidate.count where candidate[i].bitPattern != clean[at * channels + i - start].bitPattern {
                bad += 1
            }
            trace.candidateMismatch.append(bad)
        }
        if end, track != nil {
            block += try call(BH_END, [], 0)
            guard state.released == received, state.received == received else { throw DTSError.decoding }
        }
        return block
    }
}

private protocol Packets: AnyObject {
    func nextBlock() throws -> [Float]?
}

private final class Lossless: Packets {
    let source: FFmpegTrueHDSource
    private static let channels = 12
    private var recovery: Probe?
    private var handle: OpaquePointer?
    private var clock = TrueHDClock()
    private var lastExtraBytes = 0
    private var objects = [Float](repeating: 0, count: 480)
    private var samples: [Float] = []
    private var count = 0, cursor = 0
    private var needsRestart = false
    private var measuredLength: Int64?

    init(_ url: URL, _ probe: Probe) throws {
        source = try FFmpegTrueHDSource(url: url)
        guard try source.seek(toSample: 0) == 0 else { throw DTSError.decoding }
        recovery = probe
        handle = vthd_open()
    }

    deinit { if let handle { vthd_close(handle) } }

    func nextBlock() throws -> [Float]? {
        guard measuredLength == nil, try refill() else { return nil }
        return samples
    }

// INSERT TRUEHD
}

// INSERT CLOCK

private final class Enhanced: Packets {
    private let source: DolbyFrameSource
    private let sceneLayout: ImmersiveLayout
    private let channels: Int
    private var recovery: Probe?
    private var handle: OpaquePointer?
    private var pending: DolbyFrames.Frame?
    private var drained = false
    private var lostAtEnd = 0
    private var objects: [Float]
    private var output: [Float] = []
    private var cursor = 0, count = 0

    init(_ url: URL, _ probe: Probe, _ input: Input) throws {
        source = try ElementaryDolbySource(url: url)
        sceneLayout = input.layout
        channels = probe.channels
        objects = Array(repeating: 0, count: channels * 4096)
        recovery = probe
        handle = vjoc_open_scene(sceneLayout.wide)
    }

    deinit { if let handle { vjoc_close(handle) } }

    func nextBlock() throws -> [Float]? {
        try refill() ? output : nil
    }

// INSERT JOC
}

private struct Damage: Encodable {
    let packet: Int
    let fromEnd: Int
    let bit: Int
}

private struct Result: Encodable {
    let source: String
    let name: String
    let mode: String
    let damage: [Damage]
    let frames: Int
    let trace: Trace
    let fullObjectFrames: Int
    let recoveredFrames: [Int]
    let mismatches: [Int]
    let controlDifferences: Int
    let errorsLU: [Double]
    let pcmSHA256: String
}

@Suite(.serialized)
struct BedholdStreamTests {
    // Same zero-based packet choices, byte offsets, bits and UInt32 overflow
    // as SceneRecoveryTests.trueHD and .joc. Keep repeated packet numbers.
    private func faults(_ input: Input) -> [Damage] {
        var seed: UInt32 = input.unit == nil ? 142 : 701
        func advance() -> Int {
            seed = seed &* 1664525 &+ 1013904223
            return Int(seed)
        }
        if input.unit == nil {
            let fixed = [125, 513, 1000, 1709, 2380, 38, 230, 537, 729]
            let packets = fixed + (0..<8).map { _ in 100 + advance() % 2200 }
            return packets.enumerated().map { i, p in
                Damage(packet: p, fromEnd: (5...8).contains(i) ? i * 6 : 1, bit: i % 8)
            }
        }
        return (0..<10).map { i in
            let x = advance()
            return Damage(packet: i == 0 ? 7 : 3 + x % 21, fromEnd: 1 + x % 64, bit: i % 8)
        }
    }

    private func levels(_ pcm: [Float], _ input: Input) throws -> [Double] {
        let weights = SceneLongTests.weights(input.layout)
        let channels = weights.count
        let n = pcm.count / channels
        var state = [Double](repeating: 0, count: channels * 6)
        var partial = 0.0, count = 0
        var segments: [Double] = []
// INSERT METER
        try #require(segments.count == 1800)
        let windows = stride(from: 0, to: 1800, by: 100).map {
            SceneLongTests.loudness(segments[$0..<($0 + 100)])
        }
        try #require(windows.allSatisfy { $0.isFinite })
        return windows
    }

    // Independent read through the installed player classes, including the
    // public decoder's buffering, length and end behavior.
    private func reference(_ url: URL, _ input: Input, _ frames: Int) throws -> ([Float], SceneHandoffs) {
        let decoder = try SceneLongTests.open(url, input)
        let view = try #require(decoder as? SceneRecoveryReporting)
        let buf = try #require(AVAudioPCMBuffer(pcmFormat: decoder.processingFormat, frameCapacity: 4096))
        let channels = input.layout.roles.count
        try #require(decoder.length == frames && buf.format.channelCount == channels)
        var all = [Float]()
        all.reserveCapacity(frames * channels)
        while true {
            try decoder.decode(into: buf)
            if buf.frameLength == 0 { break }
            for i in 0..<Int(buf.frameLength) {
                for c in 0..<channels { all.append(buf.floatChannelData![c][i]) }
            }
        }
        try #require(all.count == frames * channels)
        return (all, view.handoffs)
    }

    private func run(_ url: URL, _ input: Input, _ mode: Mode, _ clean: [Float]) throws -> ([Float], Trace) {
        let probe = try Probe(input, mode: mode, clean: clean)
        let reader: any Packets
        if input.unit == nil { reader = try Lossless(url, probe) }
        else { reader = try Enhanced(url, probe, input) }
        var pcm = [Float]()
        pcm.reserveCapacity(clean.count)
        while true {
            let begin = SceneLongTests.threadCPU()
            let wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
            let block = try reader.nextBlock()
            probe.trace.refill.add(begin, wall)
            guard let block else { break }
            pcm += block
        }
        try #require(pcm.count == clean.count && pcm.allSatisfy(\.isFinite))
        return (pcm, probe.trace)
    }

    private func score(_ input: Input, _ name: String, _ damage: [Damage], _ mode: Mode,
                       _ clean: [Float], _ refLU: [Double], _ control: [Float], _ marks: SceneHandoffs,
                       _ pcm: [Float], _ trace: Trace) throws {
        let channels = input.layout.roles.count
        let frames = clean.count / channels
        let falls = trace.bed, returns = trace.back
        try #require(falls.count == returns.count || falls.count == returns.count + 1)
        try #require(falls.isEmpty == damage.isEmpty && returns.count <= 3)
        var differences = 0
        for i in pcm.indices where pcm[i].bitPattern != control[i].bitPattern { differences += 1 }
        if damage.isEmpty || mode == .player { #expect(differences == 0) }
        if mode == .player || name.hasPrefix("short") && mode == .off {
            #expect(falls.first == marks.bedStart.map(Int.init))
            #expect(returns.last == marks.objectStart.map(Int.init))
            #expect(falls.dropFirst().last == marks.finalBed.map(Int.init))
        }
        let initial = falls.first.map { $0 - 240 } ?? frames
        var recovered: [Int] = [], mismatches: [Int] = []
        for i in returns.indices {
            let lo = returns[i] + 240
            let hi = i + 1 < falls.count ? falls[i + 1] - 240 : frames
            try #require(hi >= lo + 6144)
            if i > 0 { #expect(returns[i] - falls[i] >= 48_000) }
            var bad = 0
            for j in (lo * channels)..<(hi * channels) where pcm[j].bitPattern != clean[j].bitPattern { bad += 1 }
            recovered.append(hi - lo)
            mismatches.append(bad)
        }
        var errors: [Double] = []
        if !refLU.isEmpty { errors = zip(try levels(pcm, input), refLU).map { abs($0 - $1) } }
        if name == "long3" {
            let held = try #require(trace.interruptedPairs.first)
            #expect(held > 0 && held < 6624)
        }
        let digest = pcm.withUnsafeBytes { SHA256.hash(data: $0) }
        let row = Result(source: input.name, name: name, mode: mode.rawValue, damage: damage,
                         frames: frames, trace: trace, fullObjectFrames: initial + recovered.reduce(0, +),
                         recoveredFrames: recovered, mismatches: mismatches, controlDifferences: differences,
                         errorsLU: errors, pcmSHA256: digest.map { String(format: "%02x", $0) }.joined())
        let encoder = JSONEncoder()
        encoder.outputFormatting = .sortedKeys
        print("STREAM " + String(decoding: try encoder.encode(row), as: UTF8.self))
        #expect(mismatches.allSatisfy { $0 == 0 })
        #expect(trace.candidateMismatch.allSatisfy { $0 == 0 })
    }

    private func exercise(_ input: Input, long: Bool) throws {
        let bytes = try SceneLongTests.source(input)
        let frames = (input.unit == nil ? 96_000 : 38_400)
        var ends = [Int]()
        if let width = input.unit {
            ends = Array(stride(from: width, through: bytes.count, by: width))
        } else {
            var total = 0
            for packet in TrueHDUnits.split(Array(bytes)).units {
                total += packet.count
                ends.append(total)
            }
        }
        try #require(ends.last == bytes.count && ends.count == (input.unit == nil ? 2400 : 25))
        let track = long ? try SceneLongTests.long(input) : (data: bytes, copies: 1)
        let size = frames * track.copies
        let cleanFile = try SceneLongTests.write(track.data, ext: input.ext)
        defer { try? FileManager.default.removeItem(at: cleanFile) }
        let (clean, cleanMarks) = try reference(cleanFile, input, size)
        try #require(cleanMarks.bedStart == nil)
        let refLU = long ? try levels(clean, input) : []
        let five = [0.08, 0.30, 0.52, 0.74, 0.93].map {
            Damage(packet: Int(Double(ends.count * track.copies) * $0), fromEnd: 1, bit: 0)
        }
        // Another hit during cooldown, then over a minute of clean packets.
        func hit(_ packet: Int) -> Damage { Damage(packet: packet, fromEnd: 1, bit: 0) }
        let step = input.unit == nil ? 300 : 8
        let close = [five[0], five[1], hit(five[1].packet + step), five[3], five[4]]
        // Corrupt a packet inside the opening check, before any fade can escape.
        let interrupted = [five[0], hit(input.unit == nil ? 17_762 : 459), five[1], five[2], five[3]]
        let plans: [[Damage]] = long ? [[], five, close, interrupted] : [[]] + faults(input).map { [$0] }
        for (index, plan) in plans.enumerated() {
            let name = (long ? "long" : "short") + String(index)
            var data = track.data
            for hit in plan {
                let end = hit.packet / ends.count * bytes.count + ends[hit.packet % ends.count]
                data[end - hit.fromEnd] ^= 1 << hit.bit
            }
            let url = try SceneLongTests.write(data, ext: input.ext)
            defer { try? FileManager.default.removeItem(at: url) }
            let (control, marks) = plan.isEmpty ? (clean, cleanMarks) : try reference(url, input, size)
            for mode in Mode.allCases {
                let (pcm, trace) = try run(url, input, mode, clean)
                try score(input, name, plan, mode, clean, refLU, control, marks, pcm, trace)
            }
        }
    }

    @Test func short() throws {
        try #require(TrueHDScene.available && SceneLongTests.inputs.count == 3)
        for input in SceneLongTests.inputs { try exercise(input, long: false) }
    }

    @Test func long() throws {
        try #require(TrueHDScene.available && SceneLongTests.inputs.count == 3)
        for input in SceneLongTests.inputs { try exercise(input, long: true) }
    }
}
