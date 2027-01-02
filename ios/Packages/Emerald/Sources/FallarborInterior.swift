#if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
  enum FallarborInterior {
    static func contains(_ id: Int32) -> Bool {
      id == FallarborLobby || id == FallarborCorridor || id == FallarborRing
    }

    // At the north doors both walkers disappear before the fade. In the
    // ring event 1 walks for the player. Follow the cartridge's stationary
    // camera object without drawing an extra person.
    static func camera(_ cast: ArraySlice<FieldActor>) -> FieldActor? {
      let map = regionMap()
      guard contains(map), let g = gameReadFrame()?.pointee, g.crc32 == Profiles.emeraldCRC32EN0,
        !cast.contains(where: { $0.id == 255 })
      else { return nil }
      let slot = g.byte(0x0203_7594)
      let object = 0x0203_7350 + slot * 36
      let save = g.word(0x0300_5d8c)
      guard slot < 16, g.byte(object) & 1 != 0, g.byte(object + 1) & 32 != 0,
        g.byte(object + 2) & 1 != 0,
        g.word(object + 8) & 0xffffff == (0x0500ff | UInt32(map & 0xff00)),
        g.word(object + 16) == g.word(object + 20),
        save & 3 == 0, (0x0200_0000...0x0203_e000).contains(save)
      else { return nil }
      let x = g.half(save)
      let z = g.half(save + 2)
      guard g.half(object + 16) == x + 7, g.half(object + 18) == z + 7,
        g.half(save + 0x1538) == 0, g.half(save + 0x153a) == 3
      else { return nil }
      let pc = g.word(0x0300_0e48)
      if map == FallarborRing {
        // The script starts one field tick after the entry fade.
        guard x == 4, z == 4, gameLocked() || pc == 0,
          cast.contains(where: { $0.id == 2 && $0.graphic == 44 })
        else { return nil }
      } else {
        guard gameLocked(), z == 1 else { return nil }
        if map == FallarborLobby {
          guard x == 6, pc == 0x0820_01f7 || pc == 0x0820_01fd else { return nil }
        } else {
          guard x == 2, pc == 0x0820_06e5 || pc == 0x0820_06eb else { return nil }
        }
      }
      return FieldActor(
        id: 255, tx: Int32(x), tz: Int32(z), face: Int32(g.byte(object + 24) & 15),
        action: 255, x: Float(x), z: Float(z), phase: 1, distant: false,
        graphic: UInt8(g.byte(object + 5)))
    }
  }
#endif
