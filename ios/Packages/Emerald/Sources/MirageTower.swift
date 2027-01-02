import simd

// BPEE. The summit and Route 111 run separate scripts. No state has to
// survive the warp, and a restore can enter either effect part way through.
struct MirageTower {
  typealias V = SIMD3<Float>
  typealias C = SIMD4<Float>
  static let relic: Int32 = 9744
  private(set) var anchor: FieldActor?
  private(set) var scripted = false
  private(set) var height: Float = 0
  private(set) var fossil: Pose?
  private var descent: Float?
  private var rubble = [V]()
  private var shaking: Float = 0
  private var erosion: Float = 0
  private var tick: Float = 0

  mutating func sample(_ map: Int32, _ phase: RegionPhase) -> RegionPhase {
    self = Self()
    guard map == 0x6118 || map == 0x1a00, let g = gameReadFrame()?.pointee,
      g.crc32 == Profiles.emeraldCRC32EN0
    else { return phase }
    let pc = g.word(0x0300_0e48)
    tick = Float(g.word(0x0300_22e0) % 4096)
    func task(_ callback: UInt32) -> UInt32? {
      for i in 0..<16 {
        let p = 0x0300_5e00 + UInt32(40 * i)
        if g.byte(p + 4) == 1 && g.word(p) == callback { return p + 8 }
      }
      return nil
    }
    if map == 0x6118 {
      guard gameLocked() else { return phase }
      switch pc {
      case 0x0823_ade2:
        scripted = true
        if let shake = task(0x0813_95bd) {
          shaking = min(1, Float(g.half(shake + 4)) / 6)
        }
      case 0x0823_ade6:
        scripted = true
        if task(0x081b_e9c1) != nil { sprites(g, interior: true) }
      default: break
      }
    } else {
      let save = g.word(0x0300_5d8c)
      guard (0x0200_0000...0x0203_e000).contains(save), save & 3 == 0 else { return phase }
      let x = g.half(save)
      let z = g.half(save + 2)
      // The normal entrance is an actual door on the tower layout. The
      // collapse instead loads the empty desert and builds a temporary BG.
      if g.word(0x0203_7318) == 0x083f_8324 {
        let door = 0x0203_2318 + 2 * ((58 + 7) * 55 + 19 + 7)
        if g.half(UInt32(door)) & 0x3ff == 0x3e4 && abs(Int(x) - 19) < 13 && abs(Int(z) - 58) < 15 {
          height = 1
        }
      } else if x == 19 && z == 59 && g.word(0x0203_7318) == 0x0847_0bd8 {
        // VAR 40CB is set immediately before the summit warp. The load
        // script hides the trainer before the frame script takes the lock.
        let step = g.half(save + 0x139c + 2 * 0xcb)
        if step == 1 {
          switch pc {
          case 0, 0x081f_0e61, 0x081f_0e65, 0x081f_0e68, 0x081f_0e72, 0x081f_0e7d, 0x081f_0e84:
            anchor = hiddenTrainer(g, x, z)
            guard anchor != nil || (pc != 0 && gameLocked()) else { return phase }
            scripted = true
            height = 1
            if pc == 0x081f_0e72, anchor != nil {
              // Object 45 is the substitute trainer. Its map tile never
              // moves. It outlives the offset task by one grounded frame.
              for i in 0..<16 {
                let o = 0x0203_7350 + UInt32(i * 36)
                guard g.byte(o) & 1 == 1, g.byte(o + 8) == 45, g.byte(o + 4) < 64,
                  g.byte(o + 9) == 26, g.byte(o + 10) == 0,
                  g.half(o + 16) == x + 7, g.half(o + 18) == z + 1
                else { continue }
                let s = 0x0202_0630 + 68 * g.byte(o + 4)
                guard g.byte(s + 62) & 5 == 1, g.half(s + 46) == i else { continue }
                descent = min(1, Float(g.half(s + 38)) / 96)
              }
            }
          case 0x081f_0e88 where gameLocked():
            scripted = true
            // Completed and newly shedding rows of the 96-row tower.
            if let p = task(0x081b_ed51) {
              let bottom = min(96, g.half(p + 4))
              let front = min(96, g.half(p + 6))
              height = 1 - Float(bottom) / 96
              erosion = min(1, max(0, Float(front) - Float(bottom)) / 24)
              shaking = erosion * 0.55
            }
          case 0x081f_0e8c where gameLocked():
            scripted = true
            if task(0x081b_f029) != nil { sprites(g, interior: false) }
          default: break
          }
        } else if step == 2 && gameLocked() && pc == 0x0827_1330 && g.byte(0x0300_0e40) == 1 {
          let caller = g.word(0x0300_0e4c)
          scripted = caller == 0x081f_0ea5 || caller == 0x081f_0eaf
        }
      }
    }
    return scripted && phase == RegionIdle ? RegionScript : phase
  }

  private func hiddenTrainer(_ g: GameReadPort, _ x: UInt32, _ z: UInt32) -> FieldActor? {
    for i in 0..<16 {
      let o = 0x0203_7350 + UInt32(36 * i)
      guard g.byte(o) & 1 != 0, g.byte(o + 1) & 32 != 0, g.byte(o + 2) & 1 != 0,
        g.byte(o + 8) == 255, g.byte(o + 9) == 26, g.byte(o + 10) == 0,
        g.half(o + 16) == x + 7, g.half(o + 18) == z + 7, g.byte(o + 4) < 64
      else { continue }
      let sprite = 0x0202_0630 + 68 * g.byte(o + 4)
      guard g.byte(sprite + 62) & 1 != 0, g.half(sprite + 46) == i else { continue }
      return FieldActor(
        id: 255, tx: Int32(x), tz: Int32(z), face: Int32(g.byte(o + 24) & 15),
        action: 255, x: Float(x), z: Float(z), phase: 1, distant: false,
        graphic: UInt8(g.byte(o + 5)))
    }
    return nil
  }

  private mutating func sprites(_ g: GameReadPort, interior: Bool) {
    func signed(_ address: UInt32) -> Float { Float(Int16(truncatingIfNeeded: g.half(address))) }
    for i in 0..<64 {
      let s = 0x0202_0630 + UInt32(68 * i)
      guard g.byte(s + 62) & 5 == 1, g.word(s + 28) == (interior ? 0x081b_ead9 : 0x081b_f249) else {
        continue
      }
      let dx = (signed(s + 32) + signed(s + 36) - 120) / 16
      let y = signed(s + 34) + signed(s + 38)
      if interior {
        rubble.append(V(dx, (112 - y) / 16, Float(i % 5) * 0.28 - 0.6))
      } else {
        // The sprite stops moving while its working image is erased.
        // Count surviving opaque pixels only. No color or shape leaves the reader.
        let image = g.word(s + 12)
        guard (0x0200_0000...0x0203_fff8).contains(image), g.half(image + 4) == 128 else {
          continue
        }
        let data = g.word(image)
        guard (0x0200_0000...0x0203_ff80).contains(data) else { continue }
        var left = 0
        for j in 0..<128 {
          let pair = g.byte(data + UInt32(j))
          if pair & 15 != 0 { left += 1 }
          if pair > 15 { left += 1 }
        }
        guard left > 0 else { continue }
        // The intact 16 by 16 working image has 193 opaque samples.
        let lift = max(0, (96 - y) / 16)
        fossil = Pose(
          position: V2(19 + dx, 58), graphic: 199, lift: lift,
          scale: sqrt(min(1, Float(left) / 193)), tilt: 0.32 * sin(lift), yaw: lift * 1.8)
      }
    }
  }

  func stage(_ poses: inout [Int32: Pose]) {
    if anchor != nil { poses.removeValue(forKey: 255) }
    if let descent, var actor = poses.removeValue(forKey: 1045), let anchor {
      actor.position = V2(anchor.x, anchor.z - 0.45 * (1 - descent))
      actor.lift = 4.7 * (1 - descent)
      actor.tilt = -0.24 * sin(.pi * descent)
      actor.yaw = Pose.angle(anchor.face)
      poses[255] = actor
    }
    if let fossil { poses[Self.relic] = fossil }
  }

  func camera(_ point: V2, quiet: Bool) -> V2 {
    let pan = scripted ? height * 1.48 : 0
    let shake = quiet ? 0 : shaking
    return point + V2(0.065 * sin(tick * 1.7) * shake, 0.044 * cos(tick * 1.1) * shake - pan)
  }
}

extension MirageTower {
  private static let base = V(19, 0.065, 56.94)
  private static let umber = C(0.16, 0.065, 0.046, 1)
  private static let honey = C(0.94, 0.59, 0.23, 1)

  func draw(_ ink: inout BattleInk, hero: V2?, quiet: Bool) {
    if height > 0 {
      // Cut away the near wall when the trainer walks behind the spire.
      let behind =
        scripted
        ? 0 : hero.map { min(1, max(0, 57.6 - $0.y)) * min(1, max(0, 2.6 - abs($0.x - 19))) } ?? 0
      masonry(&ink, alpha: 1 - 0.86 * behind)
      if erosion > 0 && !quiet {
        sand(&ink, at: Self.base, radius: 1.46, rise: 1.36, strength: erosion)
      }
    }
    if let hero, !quiet {
      for (i, d) in rubble.enumerated() where d.y > -0.5 {
        let p = V(hero.x, 0.08, hero.y) + V(d.x, max(0, d.y), d.z)
        shard(&ink, p, 0.075 + 0.026 * Float(i % 4), tick * 0.18 + Float(i))
      }
    }
    if let fossil, fossil.lift == 0 && !quiet {
      sand(
        &ink, at: V(fossil.position.x, 0.06, fossil.position.y), radius: 0.36,
        rise: 0.46, strength: min(1, fossil.scale * 3))
    }
  }

  // Stack courses from the foot upwards. Rows disappear into the ground
  // as the intact crown descends. Keep the doorway centred on warp 3.
  private func masonry(_ ink: inout BattleInk, alpha: Float) {
    let sink = 4.66 * (1 - height)
    let base = Self.base
    let shade = Self.umber
    func color(_ c: C) -> C { C(c.x, c.y, c.z, alpha) }
    func rim(_ i: Int, _ radius: Float, _ y: Float) -> V {
      let a = Float(i) * (.pi / 8)
      return base + V(sin(a) * radius, y, cos(a) * radius)
    }
    for i in 0..<16 {
      let a = rim(i, 1.62, 0)
      let b = rim(i + 1, 1.62, 0)
      ink.quad(
        a, b, b + V(0.65, 0, -0.6), a + V(0.65, 0, -0.6), C(0.16, 0.07, 0.05, 0.32 * alpha), C.zero)
    }
    for row in 0..<12 {
      let lip = row % 3 == 2
      let low = max(0, Float(row) * 0.37 - sink)
      let high = Float(row + 1) * 0.37 - sink
      guard high > low else { continue }
      let radius = 1.48 - Float(row) * 0.033 + (lip ? 0.105 : 0)
      for i in -4..<4 {
        let light = 0.72 + 0.22 * cos(Float(i + 2) * 0.53) + 0.04 * Float((i + row + 4) % 3)
        let rock = C(0.77 * light, 0.405 * light, 0.151 * light, alpha)
        let a = rim(i, radius, low)
        let b = rim(i + 1, radius, low)
        let c = rim(i + 1, radius - 0.024, high)
        let d = rim(i, radius - 0.024, high)
        ink.quad(a, b, c, d, color(shade), rock)
        let u = (b - a) * 0.037
        let v = (d - a) * 0.09
        ink.quad(a + u + v, b - u + v, c - u, d + u, rock, lip ? color(Self.honey) : rock)
        if lip {
          ink.quad(
            d, c, rim(i + 1, radius - 0.18, high), rim(i, radius - 0.18, high),
            color(Self.honey), color(shade))
        } else if row % 3 == 1 && i % 2 == 0 && row > 2 {
          let slit = (b - a) * 0.115
          let mid = (a + b) * 0.5
          ink.quad(mid - slit, mid + slit, mid + v * 9, mid + v * 9, color(shade), color(shade))
        }
      }
    }
    if sink < 1.34 {
      for layer in 0...1 {
        let w: Float = layer == 0 ? 0.56 : 0.43
        let tint = color(layer == 0 ? Self.honey : C(0.072, 0.033, 0.052, 1))
        let foot = base + V(0, 0, 1.51)
        let side = V(w, 0, 0)
        let head = foot + V(0, max(0, 0.84 - sink), 0)
        ink.quad(foot - side, foot + side, head + side, head - side, tint, tint)
        let peak = foot + V(0, max(0, 0.84 + w - sink), 0)
        ink.quad(head - side, head + side, peak, peak, tint, tint)
      }
    }
    let top = max(0, 4.44 - sink)
    for i in 0..<16 {
      let a = rim(i, 1.19, top)
      let b = rim(i + 1, 1.19, top)
      let mid = base + V(0, top, 0)
      ink.quad(a, b, mid, mid, color(shade), color(shade))
      ink.quad(a, b, rim(i + 1, 0.87, top), rim(i, 0.87, top), color(Self.honey), color(Self.honey))
    }
    for i in stride(from: 4, to: -12, by: -2) {
      let a = rim(i, 1.16, top)
      let b = rim(i + 1, 1.16, top)
      let v = V(0, 4.66 * height - top, 0)
      ink.quad(a, b, b + v, a + v, color(shade), color(Self.honey))
      ink.quad(
        a + v, b + v, rim(i + 1, 0.92, top) + v, rim(i, 0.92, top) + v, color(Self.honey),
        color(Self.honey))
    }
  }

  private func shard(_ ink: inout BattleInk, _ p: V, _ r: Float, _ angle: Float) {
    let u = V(cos(angle), sin(angle), 0) * r
    let v = V(-sin(angle), cos(angle), -0.65) * r
    ink.quad(p - u, p + u, p + v, p + v, Self.umber, Self.honey)
    ink.quad(p - u, p + u, p - v, p - v, Self.honey, Self.umber)
  }

  private func sand(_ ink: inout BattleInk, at p: V, radius: Float, rise: Float, strength: Float) {
    // Low, wind-swept fans under the ballistic chips. Offset the crests
    // so the front breaks into separate curling tongues of sand.
    for i in 0..<14 {
      let phase = Float(i) * 2.39996
      let time = tick * Float(51 + i % 7) / 4096 + phase
      let t = time - floor(time)
      let side = V(cos(phase), 0, abs(sin(phase)))
      let root = p + side * (radius * 0.8)
      let crest = root + side * (radius * t) + V(radius * t * t, rise * t * (1 - t) * 1.7, 0)
      let edge = V(radius * 0.24, 0, 0)
      let veil = C(1, 0.69, 0.32, 0.34 * strength * sin(t * .pi))
      ink.quad(root - edge, root + edge, crest + edge * 1.6, crest - edge * 1.6, veil, C.zero)
    }
    for i in 0..<72 {
      let angle = Float(i) * 2.39996
      let cycle = tick * Float(95 + i % 31) / 4096 + Float(i) * 0.617
      let t = cycle - floor(cycle)
      let arc = 4 * t * (1 - t)
      let wind = V(cos(angle), 0, abs(sin(angle))) * (radius * (0.82 + t))
      let point = p + wind + V(t * t * radius, arc * rise * (0.45 + 0.12 * Float(i % 5)), 0)
      let r = arc * strength * radius * (0.025 + 0.012 * Float(i % 4))
      shard(&ink, point, r, angle + t * 5)
    }
  }
}
