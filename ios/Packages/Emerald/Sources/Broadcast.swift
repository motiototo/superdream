import simd

// The ROM lights the set before the player interacts and switches it off
// independently of the dialogue printer. Never take ownership of input.
struct Broadcast {
  private var glass: SIMD3<Float>?
  private var tick: UInt32 = 0
  private var lastLayout: UInt32 = 0
  private var screens = [(tile: UInt32, position: SIMD3<Float>)]()

  mutating func sample() {
    glass = nil
    guard let g = gameReadFrame()?.pointee, g.advanced,
      g.crc32 == Profiles.emeraldCRC32EN0, regionMap() >= 0
    else { return }
    let layout = g.word(0x0203_7318)
    // Building's 002/003 and the house tileset's 21e all have behaviour
    // 86. On loading a show the game replaces either resting tile with 003.
    guard g.word(layout + 16) == 0x083d_f884 else { return }
    let resting: UInt32
    switch g.word(layout + 20) {
    case 0x083d_faf4, 0x083d_fde4: resting = 2  // Littleroot and Mystery Events
    case 0x083d_fb6c: resting = 0x21e
    default: return
    }
    // The layout is immutable. Only poll cells that could be a TV rather
    // than allocating and rereading an entire interior every game tick.
    if layout != lastLayout {
      let width = Int(g.word(layout))
      let height = Int(g.word(layout + 4))
      let source = g.word(layout + 12)
      guard (1...32).contains(width), (1...32).contains(height),
        (0x0800_0000...0x08ff_f800).contains(source)
      else { return }
      lastLayout = layout
      screens.removeAll(keepingCapacity: true)
      for i in 0..<(width * height) where g.half(source + UInt32(i * 2)) & 1023 == resting {
        let x = i % width
        let z = i / width
        let offset = (z + 7) * (width + 15) + x + 7
        let position = SIMD3(Float(x) - 0.05, 1.12, Float(z) + 0.52)
        screens.append((0x0203_2318 + UInt32(offset * 2), position))
      }
    }
    glass = screens.first { g.half($0.tile) & 1023 == 3 }?.position
    tick = g.frame
  }

  func draw(_ ink: inout BattleInk, quiet: Bool) {
    guard let glass else { return }
    typealias V = SIMD3<Float>
    typealias C = SIMD4<Float>
    let beat = quiet ? 0.5 : Float(tick % 90) / 90
    // A soft reflection across the glass and two tapered signal strokes
    // above the cabinet. The existing relief stays visible underneath.
    let light = C(0.33, 0.96, 1, 0.26 + 0.08 * cos(beat * 2 * .pi))
    let x = V(0.33, 0, 0)
    let y = V(0, 0.23, 0)
    ink.strip([glass - x, glass, glass + x], [y * 0.6, y, y * 0.6], light, 1)
    let up = V(0, 0.8, -0.6)
    for i in 0...1 {
      let t = (beat + Float(i)) * 0.5
      let radius = 0.16 + 0.39 * t
      let color = C(1, 0.81, 0.29, quiet ? 0.95 : sin(.pi * t))
      var points = [V]()
      var widths = [V]()
      for j in 0...10 {
        let a = Float(j - 5) * 0.18
        let ray = up * cos(a) + V(sin(a), 0, 0)
        points.append(glass + V(0.05, 0.51, -0.15) + ray * radius)
        widths.append(ray * (0.045 - 0.05 * abs(a)))
      }
      ink.strip(points, widths, color, 1)
    }
  }
}
