// SPDX-License-Identifier: Apache-2.0
// Bedhold, by Alexander Szeremeta (Vespertine)
import CBedhold

/// One serial 48 kHz timeline. Use a new instance for a new track.
public final class Bedhold {
    public static let maxBlockFrames = Int(BH_MAX_BLOCK)
    public static let maxOutputFrames = Int(BH_MAX_OUTPUT)
    public static let cooldownFrames = Int(BH_COOLDOWN)
    public let channels: Int
    private let handle: OpaquePointer

    public enum Event {
        case audio, wait, fault, fresh, sync, end

        fileprivate var value: bh_event {
            switch self {
            case .audio: return BH_AUDIO
            case .wait: return BH_WAIT
            case .fault: return BH_FAULT
            case .fresh: return BH_FRESH
            case .sync: return BH_SYNC
            case .end: return BH_END
            }
        }
    }

    public enum Failure: Error {
        case argument, range, memory, state, alignment, capacity, sample

        fileprivate static func check(_ error: bh_error) throws {
            switch error {
            case BH_OK: return
            case BH_RANGE: throw Failure.range
            case BH_MEMORY: throw Failure.memory
            case BH_STATE: throw Failure.state
            case BH_ALIGNMENT: throw Failure.alignment
            case BH_CAPACITY: throw Failure.capacity
            case BH_SAMPLE: throw Failure.sample
            default: throw Failure.argument
            }
        }
    }

    public enum Mode { case objects, channels, verifying, finished }

    public struct Options: OptionSet, Sendable {
        public let rawValue: UInt32
        public init(rawValue: UInt32) { self.rawValue = rawValue }
        public static let retry = Options(rawValue: UInt32(BH_RETRY))
    }

    public struct Status {
        public let mode: Mode
        public let received, released: UInt64
        public let bedStart, objectStart, finalBed: UInt64?
        public let gain: Float
        public let attempts: Int
    }

    public var status: Status {
        var s = bh_status()
        bh_get_status(handle, &s)
        let mode: Mode
        switch s.mode {
        case BH_OBJECTS: mode = .objects
        case BH_CHANNELS: mode = .channels
        case BH_VERIFYING: mode = .verifying
        default: mode = .finished
        }
        return Status(mode: mode, received: s.received, released: s.released,
                      bedStart: s.bed_start == .max ? nil : s.bed_start,
                      objectStart: s.object_start == .max ? nil : s.object_start,
                      finalBed: s.final_bed == .max ? nil : s.final_bed,
                      gain: s.gain, attempts: Int(s.attempts))
    }

    /// LFE is a zero-based index. Omit it for a layout without LFE.
    public convenience init(channels: Int, lfe: Int? = nil) throws {
        try self.init(channels: channels, lfe: lfe, options: [])
    }

    /// Use .retry to allow more than one checked return per timeline.
    public init(channels: Int, lfe: Int? = nil, options: Options) throws {
        guard (1...Int(BH_MAX_CHANNELS)).contains(channels),
              lfe.map({ (0..<channels).contains($0) }) ?? true else { throw Failure.range }
        var p: OpaquePointer?
        try Failure.check(bh_create_with_options(&p, Int32(channels), Int32(lfe ?? -1),
                                                 options.rawValue))
        guard let p else { throw Failure.memory }
        handle = p
        self.channels = channels
    }

    /// Bit i marks a discrete LFE feed at interleaved column i.
    public convenience init(channels: Int, lfeMask: UInt32) throws {
        try self.init(channels: channels)
        try setLFEMask(lfeMask)
    }

    /// Replace the initial LFE selection before submitting audio, a fault or an end event.
    public func setLFEMask(_ mask: UInt32) throws {
        try Failure.check(bh_set_lfe_mask(handle, mask))
    }

    deinit { bh_destroy(handle) }

    /// Buffers contain interleaved samples. Returns the number of complete frames
    /// written. Use a separate output buffer of maxOutputFrames * channels floats.
    /// Input and output storage are borrowed only for the duration of this call.
    @discardableResult
    public func process(_ event: Event, bed: UnsafeBufferPointer<Float> = .init(start: nil, count: 0),
                        scene: UnsafeBufferPointer<Float> = .init(start: nil, count: 0),
                        into output: UnsafeMutableBufferPointer<Float>) throws -> Int {
        guard bed.count % channels == 0, scene.count % channels == 0,
              output.count % channels == 0 else { throw Failure.alignment }
        var written = 0
        try Failure.check(bh_process(handle, event.value, bed.baseAddress, bed.count / channels,
                                     scene.baseAddress, scene.count / channels, output.baseAddress,
                                     output.count / channels, &written))
        return written
    }
}
