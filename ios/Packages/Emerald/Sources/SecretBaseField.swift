import simd

// Placements survive leaving the base. The footprint under the player, including
// a burst balloon or a broken door, belongs to the current map load only.
enum SecretBaseField {
  case pressed, bursting, spent, openDoor, tent

  // The field uploads changes at the following VBlank. Hold only transitions
  // seen on consecutive frames. First samples, skips and restores use the grid.
  struct Display {
    private var frame: UInt32?
    private var map: Int32 = -1
    private var grid = [Int: SecretBaseField]()
    private(set) var visible = [Int: SecretBaseField]()

    mutating func sample(_ room: DecorRoom, _ pieces: [DecorPiece]) {
      guard let next = SecretBaseField.read(room, pieces) else {
        self = Display()
        return
      }
      if map == room.map, frame == next.frame, grid == next.states { return }
      visible = next.states
      if map == room.map, frame == next.frame &- 1 {
        for (key, state) in next.states where state != .tent && state != grid[key] {
          visible[key] = grid[key]
        }
      }
      map = room.map
      frame = next.frame
      grid = next.states
    }

    subscript(_ piece: DecorPiece) -> SecretBaseField? { visible[key(piece)] }
  }

  private static func key(_ p: DecorPiece) -> Int {
    Int(p.id) * 256 + Int(p.x) * 16 + Int(p.z)
  }

  private static func read(_ room: DecorRoom, _ pieces: [DecorPiece])
    -> (frame: UInt32, states: [Int: Self])?
  {
    guard room.map & 255 == 25, room.map >> 8 < 24, !room.editing,
      let g = gameReadFrame()?.pointee, g.advanced, g.crc32 == Profiles.emeraldCRC32EN0,
      g.word(0x0300_22c4) == 0x0808_5e5d
    else { return nil }
    // decorRoomRead already checked the save pointer and map. Only record zero
    // is the player's base. Match the loaded header and padded MapView too.
    let save = g.word(0x0300_5d8c)
    let header = g.word(g.word(0x0848_6578 + 25 * 4) + UInt32(room.map >> 8) * 4)
    let layout = g.word(header)
    let width = g.word(layout)
    let height = g.word(layout + 4)
    guard g.half(save + 0x139c + 2 * 0x54) == 0,
      layout == g.word(0x0203_7318), g.word(header + 4) == g.word(0x0203_731c),
      (1...64).contains(width), (1...64).contains(height),
      g.word(0x0300_5dc0) == width + 15, g.word(0x0300_5dc4) == height + 14,
      g.word(0x0300_5dc8) == 0x0203_2318
    else { return nil }

    var states = [Int: Self]()
    for p in pieces.prefix(Int(room.count)) where p.group == 3 {
      let x = UInt32(p.x)
      let z = UInt32(p.z)
      guard x + UInt32(p.width) <= width, z < height, z + 1 >= UInt32(p.depth) else { continue }
      let stride = 2 * (width + 15)
      let anchor = 0x0203_2318 + stride * (z + 7) + 2 * (x + 7)
      let tiles = g.word(0x085a_5c08 + 32 * UInt32(p.id) + 28)
      guard (0x0800_0000...0x08ff_ffee).contains(tiles) else { continue }
      func original(_ index: UInt32) -> UInt32 { 0x200 + g.half(tiles + index * 2) }
      switch p.id {
      case 28...30, 39:
        // Each trap has four consecutive metatiles starting at its catalog tile.
        let current = g.half(anchor) & 0x3ff
        switch Int(current) - Int(original(0)) {
        case 1: states[key(p)] = .pressed
        case 2: states[key(p)] = .bursting
        case 3: states[key(p)] = .spent
        default: break
        }
      case 40:
        if g.half(anchor) & 0x3ff == 0x276, g.half(anchor - stride) & 0x3ff == 0x26e {
          states[key(p)] = .openDoor
        }
      case 31, 32:
        // Only the front two rows have solid sides. The rear is overhead art.
        if (0..<9).allSatisfy({ (n: UInt32) in
          let cell = g.half(anchor - (2 - n / 3) * stride + 2 * (n % 3))
          let solid = n >= 3 && n % 3 != 1
          return cell & 0x3ff == original(n) && (cell & 0xc00 != 0) == solid
        }) {
          states[key(p)] = .tent
        }
      default: break
      }
    }
    return (g.frame, states)
  }
}

extension Joinery {
  func field(_ ink: inout BattleInk, _ p: DecorPiece, _ state: SecretBaseField) {
    let mud = p.id == 39
    switch state {
    case .tent:
      let canvas = palette[Int(p.id - 31)]
      for side: Float in [-1, 1] {
        form(
          &ink, V(side, 0.74, 0.5), V(0.96, 1.48, 1.96), canvas, taper: 0.42,
          bend: -side * 0.79)
        form(&ink, V(side, 0.74, 1.48), V(0.12, 1.48, 0.09), cream, bend: -side * 0.79)
        form(&ink, V(side, 0.09, 0.5), V(0.96, 0.12, 1.97), shade(canvas, 0.6))
      }
      form(&ink, V(0, 1.5, 0.5), V(0.45, 0.10, 2.03), cream)
    case .openDoor:
      for side: Float in [-1, 1] {
        let x = side * 0.44
        form(&ink, V(x, 0.48, 0), V(0.12, 0.96, 0.14), wood)
        form(&ink, V(x, 0.6, -0.23), V(0.08, 0.69, 0.46), cream)
        form(&ink, V(x, 0.96, 0), V(0.16, 0.07, 0.17), gold)
      }
    case .pressed:
      let color = mud ? wood : palette[Int(p.id - 28)]
      form(&ink, V(0, 0.13, 0), V(0.62, 0.24, 0.61), shade(color, 0.65), sides: 9, taper: 1.47)
      form(&ink, V(0, 0.31, 0), V(0.91, 0.13, 0.9), color, sides: 9, taper: 0.44)
    case .bursting, .spent:
      let flying = state == .bursting
      let color = mud ? wood : palette[Int(p.id - 28)]
      for i in 0..<8 {
        let a = Float(i) * .pi / 4
        let r: Float = i.isMultiple(of: 2) ? 0.39 : 0.27
        let y: Float = flying ? 0.32 + 0.22 * sin(3 * a) : 0.023
        let shard = mud ? wood : (flying && i.isMultiple(of: 2) ? cream : color)
        form(
          &ink, V(r * cos(a), y, r * sin(a)),
          V(0.18, flying ? 0.19 : 0.04, mud ? 0.21 : 0.10), shard,
          sides: mud ? 7 : 4, taper: 0.32, bend: 0.08 * cos(a))
      }
      if mud { form(&ink, V(0, 0.015, 0), V(0.63, 0.03, 0.53), wood, sides: 9) }
    }
  }
}
