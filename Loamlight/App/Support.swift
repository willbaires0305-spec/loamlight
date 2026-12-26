import AVFoundation
import RealityKit
import UIKit

enum PlayMode: String, CaseIterable, Identifiable {
    case room, land, island
    var id: String { rawValue }
    var kind: Int32 {
        switch self { case .room: return Int32(LL_KIND_ROOM); case .island: return Int32(LL_KIND_ISLAND); case .land: return Int32(LL_KIND_LAND) }
    }
    /// Size of one block in metres.
    var blockSize: Float {
        switch self { case .room: return 0.25; case .island: return 0.035; case .land: return 1 }
    }
    var title: String {
        switch self { case .room: return "Your Room"; case .island: return "Tabletop Isle"; case .land: return "Wild Land" }
    }
    var symbol: String {
        switch self { case .room: return "sofa.fill"; case .island: return "table.furniture.fill"; case .land: return "mountain.2.fill" }
    }
    var blurb: String {
        switch self {
        case .room: return "Stack blocks on your real floor and furniture."
        case .island: return "A small living island floating in front of you."
        case .land: return "Step inside a full-size world and explore."
        }
    }
}

enum BlockArt {
    /// The whole block texture sheet, painted by the engine.
    static let sheet: CGImage? = {
        let side = Int(LL_ATLAS)
        var bytes = [UInt8](repeating: 0, count: side * side * 4)
        ll_paint_atlas(&bytes)
        return image(bytes, side, side)
    }()
    static func image(_ bytes: [UInt8], _ width: Int, _ height: Int) -> CGImage? {
        guard let data = CGDataProvider(data: Data(bytes) as CFData), let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4, space: space,
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.last.rawValue), provider: data,
                       decode: nil, shouldInterpolate: true, intent: .defaultIntent)
    }
    /// A small picture of one block's side, for buttons.
    static func icon(_ block: Int) -> CGImage? {
        var x: Int32 = 0, y: Int32 = 0
        ll_tile_origin(Int32(block), 4, 7, &x, &y)
        return sheet?.cropping(to: CGRect(x: Int(x), y: Int(y), width: Int(LL_TILE), height: Int(LL_TILE)))
    }
    /// A vertical gradient for the sky.
    static func sky() -> CGImage? {
        let height = 256
        var bytes = [UInt8]()
        for y in 0..<height {
            let t = min(1, Float(y) / Float(height) * 1.9)
            let color = SIMD3<Float>(0.38, 0.36, 0.82) * (1 - t) + SIMD3<Float>(0.98, 0.76, 0.84) * t
            for _ in 0..<4 { bytes += [UInt8(color.x * 255), UInt8(color.y * 255), UInt8(color.z * 255), 255] }
        }
        return image(bytes, 4, height)
    }
}

/// Short sounds made from scratch in code, so the app needs no audio files.
@MainActor
final class Sounds {
    enum Name: CaseIterable { case place, dig, craft, hurt, pop }
    private var players: [Name: [AVAudioPlayer]] = [:]
    private var next = 0

    init() {
        try? AVAudioSession.sharedInstance().setCategory(.ambient)
        for name in Name.allCases {
            let data = Self.wav(name)
            players[name] = (0..<3).compactMap { _ in try? AVAudioPlayer(data: data) }
            players[name]?.forEach { $0.prepareToPlay() }
        }
    }
    func play(_ name: Name) {
        guard let pool = players[name], !pool.isEmpty else { return }
        next += 1
        let player = pool[next % pool.count]
        player.currentTime = 0
        player.play()
    }
    private static func wav(_ name: Name) -> Data {
        let rate = 22050.0
        let length = name == .craft ? 0.5 : 0.2
        var noise: UInt32 = 12345
        var samples = [Int16]()
        for i in 0..<Int(rate * length) {
            let t = Double(i) / rate
            noise = noise &* 1664525 &+ 1013904223
            let hiss = Double(noise >> 16) / 32768 - 1
            var v = 0.0
            switch name {
            case .place: v = sin(2 * .pi * (170 - 250 * t) * t) * exp(-t * 28) + hiss * exp(-t * 120) * 0.3
            case .dig: v = hiss * exp(-t * 26) * 0.5 + sin(2 * .pi * 95 * t) * exp(-t * 22) * 0.6
            case .craft:
                for (k, f) in [523.0, 698.0, 880.0].enumerated() {
                    let s = t - Double(k) * 0.09
                    if s > 0 { v += sin(2 * .pi * f * s) * exp(-s * 11) * 0.4 }
                }
            case .hurt: v = sin(2 * .pi * (240 - 600 * t) * t) * exp(-t * 14) * 0.8
            case .pop: v = sin(2 * .pi * (380 + 1500 * t) * t) * exp(-t * 24) * 0.7
            }
            samples.append(Int16(max(-1, min(1, v * 0.6)) * 32000))
        }
        var data = Data()
        func put<T: FixedWidthInteger>(_ value: T) { withUnsafeBytes(of: value.littleEndian) { data.append(contentsOf: $0) } }
        let bytes = UInt32(samples.count * 2)
        data.append(contentsOf: Array("RIFF".utf8)); put(36 + bytes); data.append(contentsOf: Array("WAVEfmt ".utf8))
        put(UInt32(16)); put(UInt16(1)); put(UInt16(1)); put(UInt32(rate)); put(UInt32(rate) * 2); put(UInt16(2)); put(UInt16(16))
        data.append(contentsOf: Array("data".utf8)); put(bytes)
        samples.forEach { put($0) }
        return data
    }
}
