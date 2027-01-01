// SPDX-License-Identifier: Apache-2.0
import Bedhold
import XCTest

final class BedholdTests: XCTestCase {
    private var output = [Float](repeating: 0, count: Bedhold.maxOutputFrames * 2)

    private func run(_ b: Bedhold, _ event: Bedhold.Event,
                     _ bed: [Float] = [], _ scene: [Float] = []) throws -> Int {
        try bed.withUnsafeBufferPointer { mix in
            try scene.withUnsafeBufferPointer { objects in
                try output.withUnsafeMutableBufferPointer { out in
                    try b.process(event, bed: mix, scene: objects, into: out)
                }
            }
        }
    }

    func testHeldFadeAndFrameCounts() throws {
        let b = try Bedhold(channels: 2)
        XCTAssertNil(b.status.bedStart)
        XCTAssertEqual(try run(b, .audio, [0, 1, 1, 0], [1, 0, 0, 1]), 0)
        XCTAssertEqual(try run(b, .wait, [0.2, 0.3]), 0)
        XCTAssertEqual(try run(b, .fault), 3)
        XCTAssertEqual(Array(output.prefix(6)), [0.5, 0.5, 1, 0, 0.2, 0.3])
        XCTAssertEqual(b.status.bedStart, 2)
        XCTAssertEqual(b.status.mode, .channels)
        XCTAssertEqual(try run(b, .end), 0)
        XCTAssertEqual(b.status.received, b.status.released)
        XCTAssertEqual(b.status.mode, .finished)
        XCTAssertThrowsError(try run(b, .end))
    }

    func testFreshRenderer() throws {
        let b = try Bedhold(channels: 2, lfe: 1)
        let bed = [Float](repeating: 0.25, count: 1536 * 2)
        let scene = bed.map { -$0 }
        XCTAssertEqual(try run(b, .fault, bed), 1536)
        for i in 0..<9 {
            let event: Bedhold.Event = i == 0 ? .fresh : (i == 4 ? .sync : .audio)
            _ = try run(b, event, bed, scene)
        }
        XCTAssertEqual(b.status.objectStart, 7680)
        XCTAssertEqual(b.status.mode, .objects)
        XCTAssertEqual(b.status.attempts, 1)
        XCTAssertEqual(try run(b, .end), 240)
        XCTAssertEqual(output[0], -0.25)
    }

    func testInvalidInputsDoNotAdvance() throws {
        XCTAssertThrowsError(try Bedhold(channels: Int.max))
        XCTAssertThrowsError(try Bedhold(channels: 1, lfe: -1))
        let b = try Bedhold(channels: 2)
        XCTAssertThrowsError(try run(b, .audio, [0], [1, 1])) {
            XCTAssertEqual($0 as? Bedhold.Failure, .alignment)
        }
        XCTAssertThrowsError(try run(b, .audio, [0, 0], [Float.nan, 1])) {
            XCTAssertEqual($0 as? Bedhold.Failure, .sample)
        }
        output = []
        XCTAssertThrowsError(try run(b, .audio, [0, 0], [1, 1])) {
            XCTAssertEqual($0 as? Bedhold.Failure, .capacity)
        }
        XCTAssertEqual(b.status.received, 0)
    }

    func testOptions() throws {
        for bits: UInt32 in [2, 3, .max] {
            XCTAssertThrowsError(try Bedhold(channels: 1, options: .init(rawValue: bits))) {
                XCTAssertEqual($0 as? Bedhold.Failure, .range)
            }
        }
        let b = try Bedhold(channels: 1, options: .retry)
        let mix = [Float](repeating: 0.25, count: 1536)
        for wait in [6144, Bedhold.cooldownFrames] {
            _ = try run(b, .fault)
            let at = b.status.received
            _ = try run(b, .fresh)
            for pos in stride(from: 0, to: wait, by: mix.count) {
                let span = Array(mix.prefix(wait - pos))
                _ = try run(b, .audio, span, span)
            }
            _ = try run(b, .sync)
            for _ in 0..<5 { _ = try run(b, .audio, mix, mix) }
            XCTAssertEqual(b.status.mode, .objects)
            XCTAssertEqual(b.status.objectStart, at + UInt64(wait))
        }
        XCTAssertEqual(b.status.attempts, 2)
        XCTAssertEqual(b.status.finalBed, 6144 + 5 * 1536)
        _ = try run(b, .end)
    }
}
