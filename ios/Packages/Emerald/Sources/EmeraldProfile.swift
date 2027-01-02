import simd

// All movement remains in cartridge tile units. Static meshes keep the entire footprint.
private enum FieldScale {
  static let person: Float = 0.84
  static let radius: Float = 0.23 * person
  static let separation: Float = 0.68 * person
}

struct Pose {
  var position: V2
  var graphic: Int32?
  var cycling = Cycling()
  var lift: Float = 0
  var scale: Float = 1
  var tilt: Float = 0
  var flash: Float = 0
  var flightTime: Float?
  var eyes = V2.zero
  var action = SIMD4<Float>.zero  // compression, extension, bank, reserved
  var yaw: Float
  var phase: Float = 0
  var weight: Float = 0
  var leap = SIMD3<Float>(0, 0, -1)  // the way and progress of a jump over a ledge
  mutating func update(_ p: V2, _ face: Int32) {
    let d = p - position
    let r = simd_length(d)
    let moving = r > 0.0001 && r < 0.8
    let angle: Float = moving ? atan2(d.x, d.y) : Self.angle(face)
    yaw += atan2(sin(angle - yaw), cos(angle - yaw)) * 0.48
    if moving { phase += r * 4.38 / FieldScale.person }
    weight += ((moving ? 1 : 0) - weight) * 0.36
    position = p
  }
  static func angle(_ face: Int32) -> Float {
    switch face {
    case 2: return .pi
    case 3: return -.pi / 2
    case 4: return .pi / 2
    default: return 0
    }
  }
}

// Disc motion is presentation only. Only controller input ever crosses into mGBA.
struct Follow {
  var road = RoadDeck()
  var position = V2.zero, face: Int32 = 1, pending: Int32 = 0
  var doors = [V2](), portal: V2?
  var cells = [UInt16](repeating: 0, count: 400)
  var width = 20, height = 20
  var indoor = false, walking: Int32 = 0
  // Only the connected edge is open during a handoff. The other three
  // boundaries, the neighboring people and all in-map collisions still apply.
  var entryFace: Int32?
  var others = [FieldActor]()
  var touch = TouchSteering()
  mutating func reset(_ player: FieldActor, map: Region?) {
    width = map?.width ?? 20
    height = map?.height ?? 20
    indoor = map?.indoor ?? false
    walking = 0
    cells = [UInt16](repeating: 0xc00, count: width * height)
    regionCells(&cells, Int32(cells.count))
    if !player.surfing { shoreFootGrid(&cells, Int32(cells.count)) }
    position = V2(player.x, player.z)
    face = player.face
    pending = 0
    portal = nil
    touch.rest = nil
    entryFace = nil
    var xy = [Int32](repeating: 0, count: 32)
    let count = Int(townDoors(&xy))
    // Walkable floor triggers (stairs, south-facing exits) are entered
    // directly. Only blocked door tiles need a one-step approach target.
    doors = (0..<count).map { V2(Float(xy[2 * $0]), Float(xy[2 * $0 + 1])) }
      .filter { solid(Int($0.x), Int($0.y)) }
  }
  func solid(_ x: Int, _ z: Int) -> Bool {
    x < 0 || x >= width || z < 0 || z >= height || cells[x + width * z] & 0xc00 != 0
      || road.blocks(cells[x + width * z])
  }
  func project(_ v: V2) -> V2 {
    var p = v
    func box(_ c: V2, _ half: V2, _ radius: Float) {
      let d = p - simd_clamp(p, c - half, c + half)
      let r = simd_length(d)
      if r > 0 && r < radius { p += d * (radius / r - 1) }
    }
    let u = Int(v.x.rounded())
    let w = Int(v.y.rounded())
    for z in w - 1...w + 1 {
      for x in u - 1...u + 1 where solid(x, z) {
        if let face = entryFace {
          if (face == 1 && z < 0 || face == 2 && z >= height) && (0..<width).contains(x) { continue }
          if (face == 4 && x < 0 || face == 3 && x >= width) && (0..<height).contains(z) { continue }
        }
        let c = V2(Float(x), Float(z))
        let tile =
          x < 0 || z < 0 || x >= width || z >= height || indoor ? 0 : cells[x + z * width] & 1023
        switch tile {
        case 3: box(c, V2(0.39, 0.09), 0.25 * FieldScale.person)
        case 0x1ce...0x1e7: box(c, V2(repeating: 0.31), FieldScale.radius)
        default: box(c, V2(repeating: 0.5), FieldScale.radius)
        }
      }
    }
    for a in others { box(V2(a.x, a.z), .zero, FieldScale.separation) }
    return p
  }
  mutating func advance(_ pad: Pad, from hero: FieldActor, running: Bool) {
    if touch.enabled { return steer(pad, from: hero, running: running) }
    walking = 0
    let r = simd_length(pad.stick)
    // While steering, B is a held modifier. The cartridge alone decides
    // whether the player owns the shoes and whether this map allows them.
    let taps = r > 0.13 && pad.keys & 2 != 0 ? pad.taps & ~2 : pad.taps
    if taps != 0 { pending = taps }
    guard r > 0.13, pending == 0 else { return }
    let d = pad.stick / r
    face = abs(d.x) > abs(d.y) ? (d.x > 0 ? 4 : 3) : (d.y > 0 ? 1 : 2)
    stride(d, r, from: hero, sprint: running && pad.keys & 2 != 0)
  }
  mutating func stride(_ d: V2, _ r: Float, from hero: FieldActor, sprint: Bool) {
    walking = directions[Int(face - 1)].1
    // The cartridge spends 16 frames per tile on foot and eight with shoes.
    // It walks the two axes in turn. Budget both, but draw a smooth diagonal.
    // Ease off only the component that would pull farther ahead during a turn
    // or a blocked step. A reversal or a slide along a wall responds at once.
    let tiles: Float = sprint ? 1 / 8 : 1 / 16
    let pressure = min(1, max(0, (r - 0.13) / 0.87))
    var delta = d * (tiles * pressure / (abs(d.x) + abs(d.y)))
    let offset = position - V2(hero.x, hero.z)
    let gap = simd_length(offset)
    // A step in progress cannot reverse in the ROM. Spend the remaining
    // room over that step instead of running into a limit, then standing
    // still while the cartridge walks the rest of the way.
    let remaining = V2(Float(hero.tx) - hero.x, Float(hero.tz) - hero.z)
    if simd_dot(d, remaining) < 0 {
      let frames = max(1, simd_length(remaining) * (hero.running ? 8 : 16))
      let room = 1.12 - simd_dot(offset - remaining, d)
      delta = d * min(simd_length(delta), max(0, room / frames))
    }
    if gap > 0.64 {
      let axis = offset / gap
      let brake = min(1, (gap - 0.64) / 0.8)
      delta -= axis * (max(0, simd_dot(delta, axis)) * brake)
    }
    let step = delta * 0.5
    position = project(project(position + step) + step)
    if let face = entryFace,
      face == 1 && position.y >= 0 || face == 2 && position.y <= Float(height - 1)
      || face == 4 && position.x >= 0 || face == 3 && position.x <= Float(width - 1)
    { entryFace = nil }
    portal = nil
    for door in doors
    where abs(position.x - door.x) < 0.47 && d.y < -0.75 && abs(position.y - door.y) < 0.82 {
      portal = door + V2(0, 1)
      position.y = door.y + 0.73
    }
  }
  func route(_ a: FieldActor, toward destination: V2? = nil) -> Int32 {
    let goal = portal ?? destination ?? position
    let root = SIMD2(a.tx, a.tz)
    func score(_ v: SIMD2<Int32>) -> Float { simd_length_squared(V2(v) - goal) }
    var best = score(root)
    let nearest = SIMD2<Int32>(goal.rounded(.toNearestOrEven))
    var lowerBound = score(nearest)
    if best <= lowerBound { return 0 }
    let row = Int32(width)
    var seen = Set(others.map { $0.tx + row * $0.tz })
    for d in doors { seen.insert(Int32(d.x) + row * Int32(d.y)) }
    // Stop as soon as no unvisited tile could be closer. At diagonal half-tiles
    // even the best score can exceed 0.25, which used to flood the entire map.
    // If the nearest center is blocked, bound using its eight neighbors. All
    // other centers are at least 1.5 tiles away along one axis. This keeps the
    // same tie order and still permits long detours around obstacles.
    func available(_ v: SIMD2<Int32>) -> Bool {
      !solid(Int(v.x), Int(v.y)) && !seen.contains(v.x + v.y * row)
    }
    if !available(nearest) {
      lowerBound = 2.25
      for z: Int32 in -1...1 {
        for x: Int32 in -1...1 {
          let candidate = nearest &+ SIMD2(x, z)
          if available(candidate) { lowerBound = min(lowerBound, score(candidate)) }
        }
      }
      if best <= lowerBound { return 0 }
    }
    var queue: [(SIMD2<Int32>, Int32)] = [(root, 0)]
    seen.insert(a.tx + row * a.tz)
    var result: Int32 = 0
    var i = 0
    while i < queue.count && best > lowerBound {
      let (p, first) = queue[i]
      i += 1
      for (dir, key) in directions.sorted(by: { score(p &+ $0.0) < score(p &+ $1.0) }) {
        let v = p &+ dir
        guard !solid(Int(v.x), Int(v.y)), seen.insert(v.x + v.y * row).inserted else { continue }
        let k = first == 0 ? key : first
        queue.append((v, k))
        if score(v) < best {
          best = score(v)
          result = k
        }
      }
    }
    return result
  }
  mutating func command(_ a: FieldActor) -> Int32 {
    recover(a)
    if let forced = passage(a) { return forced }
    let key = route(a, toward: touch.destination(from: position))
    if key != 0 || a.phase < 1 { return key }
    if portal != nil { return 64 }
    // A map border is never a synthetic warp. Let the core decide if
    // the held direction crosses to a connected map, or hits its border.
    if walking != 0 {
      let x = Int(a.tx)
      let z = Int(a.tz)
      if (walking == 64 && z == 0 && position.y < 0.15)
        || (walking == 128 && z == height - 1 && position.y > Float(z) - 0.15)
        || (walking == 32 && x == 0 && position.x < 0.15)
        || (walking == 16 && x == width - 1 && position.x > Float(x) - 0.15)
      {
        return walking
      }
      // The cave mouth acts on South from the warp tile itself. A stick
      // without touch steering also needs to pass that press to the game.
      if !touch.enabled, indoor, walking == 128, position.y > Float(z) + 0.15,
        regionMap() == ShoalEntrance, touchPassage(1)
      {
        return 128
      }
      if !indoor, walking == 128, z + 1 < height, x >= 0, x < width, z >= 0,
        position.y > Float(z) + 0.15
      {
        switch cells[x + (z + 1) * width] & 1023 {
        case 0x87, 0xd5, 0xd6: return 128
        default: break
        }
      }
    }
    if pending != 0 {
      if pending & 1 != 0 && a.face != face && (1...4).contains(face) {
        return (8...11).contains(a.action) ? 0 : directions[Int(face - 1)].1
      }
      if (33...36).contains(a.action) { return 0 }
      defer { pending = 0 }
      return pending
    }
    return turn(a)
  }
}

final class EmeraldProfile: GameProfile {
  /// English rev 0 runs everything below. Japanese rev 0 runs only
  /// sampleJapanese(): the free field on a packaged map (stage 6).
  enum Version { case en0, jp }
  let version: Version
  var fieldOnly: Bool { version == .jp }
  init(version: Version = .en0) { self.version = version }
  let encounter = Encounter()
  private var handoff = FieldHandoff()
  private(set) var footing = FieldFooting()
  private var settle = V2.zero
  private(set) var truck = MovingTruck()
  private(set) var ferry = Ferry()
  private var liner = LinerRide()
  private(set) var dojo = DojoLight()
  private(set) var circuit = Circuit()
  private(set) var obstacle = FieldBreak()
  private(set) var cable = CableRide()
  private(set) var waterfall = Waterfall()
  private var fishingRoute = FishingRoute()
  var fishing: Fishing? { fishingRoute.cast }
  private(set) var surf = SurfRide()
  private(set) var awakening = Awakening()
  private(set) var caldera = Caldera()
  private(set) var spring = SpringJet()
  private(set) var gates = AirGate()
  private(set) var orbit = OrbitGym()
  private(set) var mirage = MirageTower()
  private(set) var deposits = [ShoalDeposit](repeating: ShoalDeposit(), count: 6)
  private(set) var depositCount = 0
  private(set) var trick = TrickFloor()
  private var trickTiles: Bool { trick.map != 0 && trick.map == mapID }
  private(set) var ice = IceGym()
  private(set) var ash = AshField()
  private(set) var pike = BattlePike()
  private(set) var broadcast = Broadcast()
  private(set) var bloom = FieldBloom()
  private(set) var decorations = DecorationScene()
  private(set) var tunnel = TunnelExit()
  private var takingCall: Bool { matchCallVisible() }
  #if EMERALD_PACKAGE
    private var nextLead: UInt32 = 0
  #endif
  var approachingBattle: Bool { handoff.pan > 0 && !encounter.inBattle }
  var poisonWalk: PoisonWalkFrame { handoff.poison }
  var surfTransition: Int? { player?.surfing == true ? handoff.surfTransition : nil }
  var sceneOpacity: Float {
    bloom.opacity * tunnel.opacity * handoff.opacity * truck.opacity * cable.opacity * orbit.opacity
      * ice.opacity
  }
  private(set) var mapID: Int32 = -1
  private(set) var region: Region?
  #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
    var terrain: LiveTerrain?
    let pyramid = PyramidFloor()
    let hill = TrainerHillFloor()
  #endif
  /// A game resumed inside a battle has no field yet, but the cartridge knows the map.
  var areaName: String? {
    if let region { return region.name }
    let id = mapID < 0 ? regionPlace() : mapID
    return id == Region.route ? "Route 101" : RegionStream.catalog[regionPresentationID(id)]?.name
  }
  var route: Bool { mapID == Region.route }
  var missing = Set<Int32>()
  private var locked = false
  private var awaitingRebase = false
  private var extraRebase = false
  private var crossing = false
  private var stride: Int32 = 1
  private(set) var flyArrival = FlightArrival()
  private var strolling: Bool {
    guard let hero = player else { return false }
    return walksFreely && !locked && !hero.vaulting && follow.portal == nil && pace != .zero
  }
  private var approachFrames = 0
  private var ran = 0
  private var pace = V2.zero  // the free walk's last step
  var bagAvailable: Bool {
    route && !locked && encounter.mode == 0 && player != nil && poses[400] != nil
      && approachFrames == 0
  }
  func approachBag() {
    guard bagAvailable else { return }
    approachFrames = 210
  }
  // Debug comparison only: one cartridge step at a time, as in the gyms.
  var tiled = false
  private var hillSlide: Bool {
    #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
      guard hill.part != nil, let port = gameReadFrame()?.pointee else { return false }
      // Slide arrows turn the avatar without locking the field script.
      return port.byte(0x0203_7590) & 0x40 != 0
    #else
      return false
    #endif
  }
  // True while the free walk owns the hero. Everywhere else the cartridge
  // takes plain directions: bikes, water, turntables, ice and gates.
  var walksFreely: Bool {
    guard !tiled, !trickTiles, !hillSlide, let hero = player else { return false }
    return !hero.cycling && !hero.surfing && !(gates.active && mapID == AirGate.map)
      && !(orbit.active && mapID == OrbitGym.map) && !ice.upstairs
  }
  var follow = Follow(), poses = [Int32: Pose]()
  private var actors = [FieldActor](repeating: FieldActor(), count: 24)
  private var player: FieldActor?

  // During single-player judging the ROM hides the walking avatar in the
  // middle of the hall. Event 14 plays the trainer, including the walk to
  // the judge. Follow the stationary camera object without drawing a twin.
  private func contestCamera(_ cast: ArraySlice<FieldActor>) -> FieldActor? {
    guard HumanCatalog.contestHall(mapID), let g = gameReadFrame()?.pointee,
      g.byte(0x0203_9f25) == 3, g.byte(0x0203_9f2a) == 0,
      let entrant = cast.first(where: { $0.id == 14 && !$0.distant })
    else { return nil }
    let index = g.byte(0x0203_7594)
    let object = 0x0203_7350 + 36 * index
    let save = g.word(0x0300_5d8c)
    guard index < 16, g.byte(object) & 1 != 0, g.byte(object + 8) == 255,
      g.byte(object + 2) & 1 != 0, g.byte(object + 1) & 32 != 0,
      (0x0200_0000...0x0203_e000).contains(save), save & 3 == 0,
      g.half(save + 0x139c + 2 * 0x86) == 1,
      g.word(object + 16) == g.word(object + 20)
    else { return nil }
    let x = Int32(g.half(save))
    let z = Int32(g.half(save + 2))
    let graphic = g.byte(object + 5)
    guard (graphic == 0 && entrant.graphic == 100) || (graphic == 89 && entrant.graphic == 105),
      let region, x < region.width, z < region.height,
      g.half(object + 16) == x + 7, g.half(object + 18) == z + 7
    else { return nil }
    return FieldActor(
      id: 255, tx: x, tz: z, face: Int32(g.byte(object + 24) & 15), action: 255,
      x: Float(x), z: Float(z), phase: 1, distant: false, graphic: UInt8(graphic))
  }

  var presentation: Presentation {
    if encounter.mode > 0 || encounter.departing { return .town(V2(10, 15), encounter.poses) }
    if bloom.loading { return .town(follow.position, [:]) }
    if tunnel.active { return .town(tunnel.anchor, poses) }
    if caldera.cinematic { return .town(V2(31, 44), poses) }
    if handoff.covered { return .town(follow.position, [:]) }
    if mapID == CableRide.skyway, cable.shot != nil, !missing.contains(mapID),
       let car = poses[CableRide.cabin] { return .town(car.position, poses) }
    guard player != nil, !missing.contains(mapID) else { return .original }
    if let cursor = decorations.focus { return .town(cursor, poses) }
    if handoff.pan > 0 {
      let angle = Pose.angle(follow.face)
      return .town(follow.position + V2(sin(angle), cos(angle)) * handoff.pan, poses)
    }
    let subject = liner.camera ?? ferry.camera ?? follow.position
    return .town(spring.camera(subject) + handoff.tremor, poses)
  }
  func sample() { sample(analog: false) }
  private func sample(analog: Bool) {
    if version == .jp { return sampleJapanese() }
    if encounter.mode == 3, encounter.duel.active, encounter.duel.safari?.balls == 0,
      handoff.holdSafariExit()
    {
      #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
        terrain?.expect(regionDestination())
      #endif
      encounter.intent = nil
      locked = true
      return
    }
    encounter.sample()
    broadcast.sample()
    var landing = WarpPad()
    let rawPhase =
      fishingRoute.sample() ?? (wallyIntroPan() ? RegionBattlePan : regionReadPhase(&landing))
    // The PC reloads the same field through the battle-return callback.
    if rawPhase == RegionBattleReturn, decorations.active, regionPlace() == mapID {
      locked = true
      return
    }
    #if EMERALD_PACKAGE
      // The setup callback has a few ticks with valid party indices
      // before the first command. Measure at most one lead per tick.
      if rawPhase != RegionBattleLoad {
        nextLead = 0
      } else if approachingBattle, nextLead < 2 {
        var mon = BattleMon()
        if battleLeadHint(nextLead, &mon) {
          Duel.prepareLead(mon)
          nextLead += 1
        }
      }
    #endif
    #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
      if rawPhase == RegionDoor || rawPhase == RegionFade || rawPhase == RegionLoad {
        terrain?.expect(regionDestination())
      }
    #endif
    if (mapID == CableRide.skyway || CableRide.station(mapID) || mapID < 0),
      let view = RegionStream.catalog[CableRide.skyway], !missing.contains(view.id),
      cable.sample(rawPhase, current: mapID, poses: &poses)
    {
      locked = true
      approachFrames = 0
      if cable.shot != nil, mapID != view.id {
        player = nil
        handoff = FieldHandoff()
        footing = FieldFooting()
        mapID = view.id
        region = view
      }
      return
    }
    if spring.hold(rawPhase) {
      locked = true
      approachFrames = 0
      return
    }
    bloom.sample()
    if bloom.loading {
      locked = true
      approachFrames = 0
      player = nil
      return
    }
    if let view = tunnel.sample(missing: missing, poses: &poses) {
      player = nil
      locked = true
      approachFrames = 0
      handoff = FieldHandoff()
      footing = FieldFooting()
      mapID = view.id
      region = view
      return
    }
    let id = regionMap()
    if let city = caldera.sample(id, missing: missing) {
      locked = true
      player = nil
      approachFrames = 0
      handoff = FieldHandoff()
      footing = FieldFooting()
      mapID = city.id
      region = city
      poses.removeAll(keepingCapacity: true)
      caldera.stage(&poses, near: V2(31, 44))
      return
    }
    trick = trickFloorRead(id)
    let towerPhase = mirage.sample(id, rawPhase)
    guard let orbital = orbit.sample(map: id, phase: towerPhase),
      let phase = ice.sample(map: id, phase: orbital) else {
      locked = true
      approachFrames = 0
      return
    }
    if handoff.hold(
      phase, field: player != nil && !missing.contains(mapID),
      battle: encounter.inBattle, route: route, tower: mapID == BattleTowerRoom)
    {
      // A stair trigger locks the field on the last walking pose. Let
      // the stride settle on that tile while the floor fades away.
      if phase == RegionFade, mapID & 255 == 24, regionDestination() & 255 == 24,
        let hero = player, !hero.cycling, !hero.surfing, (8...11).contains(hero.action)
      {
        poses[255]?.stride(hero, toward: follow.position, facing: follow.face)
      }
      if surf.hold(phase, hero: player, field: follow, poses: &poses) {
        footing.surf = surf.wake
      }
      footing.hold(phase == RegionBattlePan, hero: poses[255])
      locked = true
      approachFrames = 0
      return
    }
    truck.frame = id == MovingTruck.map ? truckFrame() : -1
    // Island, cavern, reef, house and tower layouts can change in place
    // without changing the map ID used by warps, actors and saves.
    let sceneID = regionPresentationID(id)
    var carried: V2?, stance: Pose?
    if id != mapID || (region != nil && region?.id != sceneID) {
      // On a connection the cartridge publishes the destination header
      // one or two frames before rebasing its object coordinates. Hold the
      // last clean pose instead of aiming at the far edge of the next map.
      let link = region?.links.first { $0.id == id }
      let connected =
        link != nil
        || (mapID == Region.town && id == Region.route)
      if awaitingRebase, !extraRebase, let link,
        ferry.waitingForTransfer(link) || surf.waitingForTransfer(link)
      {
        extraRebase = true
        return
      }
      if !awaitingRebase && connected && player != nil {
        awaitingRebase = true
        if strolling { poses[255]?.position = follow.position }
        return
      }
      crossing = awaitingRebase && connected
      // On foot the walk goes on over the border: same place, pace and pose, counted from the next map.
      if crossing, analog, strolling, let origin = link ?? RegionStream.links(mapID).first(where: { $0.id == id }) {
        let shift = V2(origin.x, origin.z)
        carried = follow.position + pace - shift
        stance = poses[255]
        stance?.position -= shift
      }
      player = nil
      approachFrames = 0
      poses.removeAll()
      mapID = id
      region = RegionStream.catalog[sceneID]
      if sceneID != id, sceneID == shoalScene(id), let source = RegionStream.catalog[id] {
        region = region?.withEvents(from: source)
      }
    }
    depositCount = Int(shoalRead(id, &deposits))
    #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
      // Re-check the connected grid even when the map ID did not change.
      // A nil result takes the existing original-video path below.
      if sceneID != PyramidFloor.map, pyramid.part != nil { pyramid.leave() }
      let onHill = battleHillFloor(sceneID)
      if !onHill { hill.leave() }
      if onHill {
        let previous = hill.part?.vertices
        region = hill.sample(sceneID)
        if previous !== hill.part?.vertices {
          player = nil
          poses.removeAll()
        }
      } else if sceneID == PyramidFloor.map {
        let previous = pyramid.part?.vertices
        region = pyramid.sample()
        if previous !== pyramid.part?.vertices {
          player = nil
          poses.removeAll()
        }
      } else if LiveTerrain.site(sceneID) != nil,
        RegionStream.catalog[sceneID] == nil
      {
        let menu = startMenuVisible()
        region = terrain?.sample(sceneID, startMenu: menu, entering: phase == RegionEnter)
        if menu, region != nil { handoff.roomMenuFade() }
      } else if sceneID < 0 {
        terrain?.suspend(in: regionPlace())
      } else if terrain?.active == true {
        terrain?.leave()
      }
    #endif
    awaitingRebase = false
    extraRebase = false
    if fishingRoute.returning || moveDeleterField() { handoff.roomMenuFade() }
    gates.sample(map: id)
    follow.road.sample(map: id)
    ash.sample(map: id)
    pike.sample(id)
    decorations.sample(id)
    dojo.sample(map: id)
    if id != Circuit.map && circuit.active { circuit = Circuit() }
    let wasLocked = locked
    locked = gameLocked()
    spring.sample(id, locked: locked, missing: missing)
    var fieldMove = FieldObstacle()
    let clearing = locked && fieldObstacleRead(&fieldMove) != 0
    var flight = FlightState()
    let arriving = locked && flyRead(&flight) && flight.phase == FlyLand
    let water = fishing?.water ?? SurfRide.read()
    waterfall.sample(water, map: id)
    awakening.sample(id, locked: locked)
    if !clearing && obstacle.active { obstacle = FieldBreak() }
    guard id == Region.town || region != nil || (encounter.available && routeActive()),
      !missing.contains(mapID),
      id != AirGate.map || gates.active,
      id != OrbitGym.map || orbit.active,
      id != IceGym.map || ice.active,
      awakening.available,
      dojo.available(on: id),
      id != Circuit.map || region?.circuit != nil,
      !locked || bloom.active || caldera.active || awakening.active || clearing || arriving
        || spring.active || water.transfer || waterfall.transfer || dojo.revealing
        || fishingRoute.returning || handoff.allowsField || fieldDialogueVisible()
        || decorations.active
        || moveDeleterField() || trendTalkField() || museumDeskVisible()
        || startMenuVisible()
        || marketMenuVisible() || healingVisible() || savePromptVisible() || takingCall
    else {
      if encounter.mode == 0 && !encounter.departing { handoff.fallback() }
      approachFrames = 0
      player = nil
      poses.removeAll()
      return
    }
    var n = Int(townActors(&actors))
    if let fishing, let i = actors.prefix(n).firstIndex(where: { $0.id == 255 }) {
      actors[i] = fishing.rider(actors[i])
    }
    // One OBJ-cull frame in the rod return fade follows the first live field pose.
    if fishingRoute.returning, let player, n < actors.count,
      !actors.prefix(n).contains(where: { $0.id == 255 })
    {
      actors[n] = player
      n += 1
    }
    if phase == RegionPad && n < actors.count && !actors.prefix(n).contains(where: { $0.id == 255 })
    {
      actors[n] = landing.hero
      n += 1
    }
    let boat = Ferry.serves(id)
      ? actors.prefix(n).first(where: { $0.graphic == 88 && !$0.distant }) : nil
    var avatar = actors.prefix(n).first(where: { $0.id == 255 }).map(waterfall.tracked)
    var anchor = FieldActor()
    if avatar == nil, facilityCamera(id, &anchor) {
      avatar = anchor
      locked = true
    }
    #if EMERALD_PACKAGE || targetEnvironment(macCatalyst)
      if avatar == nil, FallarborInterior.contains(id),
        let camera = FallarborInterior.camera(actors.prefix(n))
      {
        avatar = camera
        locked = true
      }
    #endif
    if avatar == nil, let camera = contestCamera(actors.prefix(n)) {
      avatar = camera
      locked = true  // Pass input straight through, even between the fade and the script.
    }
    let passenger = liner.board(avatar == nil && locked ? region : nil, actors: actors.prefix(n))
    guard
      let hero = spring.avatar ?? avatar ?? handoff.doorAnchor ?? passenger
        ?? bloom.avatar ?? ice.concealed ?? mirage.anchor
        ?? Ferry.passenger(boat)
    else {
      if handoff.door && player != nil { return }
      if handoff.waitForMother(player, map: id, locked: locked) { return }
      if !handoff.waitAtDoor() { handoff.fallback() }
      approachFrames = 0
      player = nil
      poses.removeAll()
      return
    }
    // Fly reuses the surfing costume in the air. Its carrier isn't a
    // water mount, and the destination can be a completely dry town.
    guard arriving || surf.supported(water, hero: hero) else {
      handoff.fallback()
      player = nil
      poses.removeAll()
      return
    }
    handoff.foundPlayer()
    if player == nil || (wasLocked && !locked) { follow.reset(hero, map: region) }
    if let point = carried {
      let far = simd_distance(point, V2(hero.x, hero.z))
      if analog, !locked, !hero.surfing, !hero.cycling, !hero.vaulting, far < 1.3 {
        (follow.position, follow.face) = (point, stride)
        follow.entryFace = stride
        poses[255] = stance
        crossing = false
      }
    }
    if id == AshField.map { ash.sync(&follow) }
    if id == Circuit.map { circuit.sample(region?.circuit, follow: &follow) }
    if hero.phase >= 1 { crossing = false }
    let real = V2(hero.x, hero.z)
    // Only retain a small visual offset at takeover. Once the ROM starts
    // a jump or script, stop projecting against the obstacle it traverses.
    if player == nil || !analog || crossing || phase == RegionPad || (!locked && !hero.vaulting) {
      settle = .zero
    } else if (locked && !wasLocked) || (hero.vaulting && player?.vaulting != true) {
      let offset = follow.position - real
      settle = length(offset) < 1.95 ? offset : .zero
    }
    if crossing || !analog || locked || hillSlide || hero.cycling || player?.cycling == true
      || hero.surfing || player?.surfing == true || hero.vaulting || player?.vaulting == true
      || simd_distance(follow.position, real) > 1.95
    {
      settle *= 0.75
      (ran, pace, follow.entryFace) = (0, .zero, nil)
      follow.position = real + settle
      follow.face = hero.face
      follow.portal = nil
      follow.pending = 0
      approachFrames = 0
    }
    player = hero
    follow.others = actors.prefix(n).filter { $0.id != 255 && !$0.distant && !follow.road.separates($0) }
    var next = [Int32: Pose]()
    for a in actors.prefix(n) {
      if decorations.furnishing(a.id) { continue }
      var p = a.id == 255 ? follow.position : V2(a.x, a.z)
      let face = a.id == 255 ? follow.face : a.face
      var id = a.id
      if route {
        switch id {
        case 1: id = region == nil ? 1 : 1001
        case 2, 5: id = 8
        case 3: id = 400
        case 4: id = 288
        case 6: id = 3
        default: break
        }
      }
      // Keep multiple actors with the same model independently animated.
      if !route && region != nil && a.id != 255 { id = 1000 + a.id }
      var pose = poses[id] ?? Pose(position: p, yaw: Pose.angle(face))
      // A variable can change while its actor is outside the native viewport.
      // An unavailable costume must not leave an invisible interaction.
      let dynamicOutfit = a.id != 255 && region?.requiresLiveOutfit(a.id) == true
      let live = Int32(a.graphic)
      let usesModel = HumanCatalog.usesFieldModel(id, graphic: live)
      let model = usesModel ? HumanCatalog.fieldModel(live) : nil
      let prop = PropCatalog.liveProp(id, graphic: live)
      if PropCatalog.missingProp(prop, actor: id, in: region) || (usesModel && model == nil)
        || (dynamicOutfit && prop == nil
            && (live >= 239 || HumanCatalog.url(for: id, map: sceneID, live: live) == nil)) {
        handoff.fallback()
        player = nil
        poses.removeAll()
        return
      }
      let previousGraphic = pose.graphic
      if prop != nil || usesModel || dynamicOutfit || !a.distant || pose.graphic == nil {
        pose.graphic = live
      }
      if a.distant { p = pose.position }
      // Trucks and the bag keep their original interaction footprint.
      if live == 94 && mapID == Region.town {
        pose.scale = 1
      } else if id == 255 || id >= 1000 || (1...8).contains(id) && id != 5 && id != 6 {
        pose.scale = FieldScale.person * (model?.scale ?? 1)
      } else if id == 288 {
        pose.scale = 0.79
      }
      if mapID == Awakening.summitMap,
        (id == 1001 && pose.graphic == 207 || id == 1002 && pose.graphic == 41)
      {
        // The cartridge uses facing as a pose index on the first visit.
        // Its later challenge is a separate, stationary event one tile back.
        pose.position = p
        pose.yaw = 0
        pose.scale = 0.87
        pose.weight = id == 1001 ? 0 : 1
        pose.phase = id == 1001 ? 0 : pose.phase + 2 * .pi / 202
      } else if pose.graphic == 206 || pose.graphic == 205 {
        // The dormant giant is planted in the basin. Its rib cage, lids
        // and lava ripples share the twelve authored breathing poses.
        pose.position = p
        pose.yaw = Pose.angle(face)
        pose.weight = 1
        pose.phase += 2 * .pi / 216
      } else if (trick.phase == OrbitSlide && a.id != 255 && !a.distant
        && (8...11).contains(a.action))
        || (trick.sliding && a.id == 255 && (21...24).contains(a.action))
      {
        // Keep the cartridge facing through a translation. A walking
        // stride would turn the trainer toward the track and pump the legs.
        pose.position = p
        pose.yaw = Pose.angle(face)
        pose.weight = 0
        pose.action = .zero
        pose.lift = 0
        pose.tilt = a.id == 255 ? 0.10 : -0.045 * sin(.pi * a.phase)
      } else if !pose.ride(a, toward: p, facing: face, from: previousGraphic) {
        let yaw = pose.yaw
        pose.stride(a, toward: p, facing: face)
        if id == 255 && follow.touch.settling { pose.settle(from: yaw, facing: face) }
        if id == 255 && gates.active { pose.tilt += gates.lean }
      }
      let way = Pose.angle(face)
      pose.leap = a.vaulting ? SIMD3(sin(way), cos(way), a.phase) : SIMD3(0, 0, -1)
      next[id] = pose
    }
    if avatar == nil && handoff.doorAnchor == nil {
      next[255] = Pose(position: real, graphic: Int32(hero.graphic), yaw: Pose.angle(hero.face))
    }
    if id == 0x104 || id == 0x204 { spring.stage(&next, position: follow.position) }
    if arriving {
      let height = min(1, max(0, Float(flight.descent) / 35))
      if hero.surfing { next[255]?.graphic = hero.graphic == 92 ? 93 : 3 }
      next[255]?.lift = height * height * 3.6
      next[255]?.tilt = -0.24 * sin(.pi * height)
    }
    if circuit.active { circuit.buttons(&next) }
    if CableRide.station(id) { cable.platform(&next) }
    if phase == RegionScript, (29...32).contains(hero.action),
      let rock = actors.prefix(n).first(where: {
        $0.graphic == 87 && !$0.distant && $0.action == hero.action - 25
      })
    {
      // Plant the trainer's feet and put their shoulder into the push.
      // Let the moving sprite drive the weight shift, including restores.
      let drive = sin(.pi * rock.phase)
      let toward = V2(Float(rock.tx - hero.tx), Float(rock.tz - hero.tz)) * 0.5
      next[255]?.position += toward * (0.12 * drive)
      next[255]?.tilt = 0.26 * drive
      next[255]?.weight = drive
      next[255]?.phase = .pi * (0.25 + 0.25 * rock.phase)
    }
    if bloom.active { bloom.stage(&next) }
    if clearing { obstacle.sample(fieldMove, poses: &next) }
    if arriving {
      flyArrival.sample(flight, poses: &next)
    } else {
      flyArrival = FlightArrival()
      surf.sample(water, hero: hero, map: id, field: follow, poses: &next)
    }
    fishing?.stage(&next)
    if !arriving, let point = surf.current.center { follow.position = point }
    ferry.sample(boat, aboard: avatar == nil, field: region, poses: &next)
    if passenger != nil {
      next[255]?.scale = FieldScale.person
      liner.stage(poses: &next)
    }
    if caldera.visible { caldera.stage(&next, near: follow.position) }
    if awakening.active { awakening.stage(&next) }
    if id == OrbitGym.map { orbit.stage(&next, previous: poses, follow: &follow) }
    if ice.active { ice.stage(&next) }
    if ferry.riding || passenger != nil {
      footing = FieldFooting()
    } else {
      footing.sample(next, previous: poses, field: follow)
    }
    footing.land(phase == RegionPad ? landing : nil, poses: &next)
    footing.wake = passenger != nil ? liner.wake : ferry.wake
    footing.surf = surf.wake
    if mirage.scripted { mirage.stage(&next) }
    poses = next
  }

  // Japanese rev 0 (stage 6): field 3D only. The map, the lock and the live
  // objects come from the C readers that select the JP address table
  // (regionMap, regionGridSize, gameLocked, townActors, and regionCells,
  // townDoors and shoreFootGrid through follow.reset). Nothing else is read.
  // Every script, menu, battle, warp, vehicle and unknown state leaves the
  // field empty, so presentation is .original and the cartridge screen shows.
  private func sampleJapanese() {
    func leave() {
      player = nil
      poses.removeAll()
    }
    let id = regionMap()
    guard id >= 0 else { return leave() }
    if id != mapID {
      leave()
      mapID = id
      region = RegionStream.catalog[id]
    }
    locked = gameLocked()
    var width: Int32 = 0, height: Int32 = 0
    // Route 101 carries the English rescue scene and its own actor IDs.
    // A map number is trusted only if the live grid has the packaged size.
    guard id != Region.route, regionPresentationID(id) == id, !missing.contains(id),
      id == Region.town || region != nil, regionGridSize(&width, &height),
      id == Region.town ? (width == 20 && height == 20)
        : (Int(width) == region?.width && Int(height) == region?.height),
      !locked
    else { return leave() }
    let n = Int(townActors(&actors))
    guard let hero = actors.prefix(n).first(where: { $0.id == 255 && !$0.distant }),
      !hero.surfing, !hero.cycling
    else { return leave() }
    if player == nil { follow.reset(hero, map: region) }
    follow.position = V2(hero.x, hero.z)
    follow.face = hero.face
    follow.portal = nil
    follow.pending = 0
    player = hero
    follow.others = actors.prefix(n).filter { $0.id != 255 && !$0.distant }
    var next = [Int32: Pose]()
    for a in actors.prefix(n) where !a.distant {
      let p = V2(a.x, a.z)
      let id = !route && region != nil && a.id != 255 ? 1000 + a.id : a.id
      var pose = poses[id] ?? Pose(position: p, yaw: Pose.angle(a.face))
      let dynamicOutfit = a.id != 255 && region?.requiresLiveOutfit(a.id) == true
      let live = Int32(a.graphic)
      let usesModel = HumanCatalog.usesFieldModel(id, graphic: live)
      let model = usesModel ? HumanCatalog.fieldModel(live) : nil
      let prop = PropCatalog.liveProp(id, graphic: live)
      if PropCatalog.missingProp(prop, actor: id, in: region) || (usesModel && model == nil)
        || (dynamicOutfit && prop == nil
            && (live >= 239 || HumanCatalog.url(for: id, map: mapID, live: live) == nil)) {
        return leave()
      }
      let previousGraphic = pose.graphic
      pose.graphic = live
      if live == 94 && mapID == Region.town {
        pose.scale = 1
      } else if id == 255 || id >= 1000 || (1...8).contains(id) && id != 5 && id != 6 {
        pose.scale = FieldScale.person * (model?.scale ?? 1)
      }
      if !pose.ride(a, toward: p, facing: a.face, from: previousGraphic) {
        pose.stride(a, toward: p, facing: a.face)
      }
      let way = Pose.angle(a.face)
      pose.leap = a.vaulting ? SIMD3(sin(way), cos(way), a.phase) : SIMD3(0, 0, -1)
      next[id] = pose
    }
    poses = next
  }
  func tick(_ pad: Pad, original: Bool) {
    if version == .jp {
      // No synthetic input: the player's keys reach the cartridge unchanged.
      gameStep(pad.keys | pad.taps | pad.digital)
      if original { player = nil }
      sample(analog: false)
      return
    }
    if encounter.mode > 0 && !original {
      // A tap to advance the outgoing message cannot escape into the
      // gate. Physical input and the emulation clock are unchanged.
      let keys = handoff.safariExit ? (pad.keys | pad.taps | pad.digital) : encounter.input(pad)
      gameStep(keys)
      player = nil
    } else if gates.active && mapID == AirGate.map && !original && !locked && player != nil {
      gameStep(gates.command(pad))
      sample(analog: false)
      return
    } else if orbit.active && mapID == OrbitGym.map && !original && !locked && player != nil {
      gameStep(orbit.command(pad))
      sample(analog: false)
      return
    } else if ice.upstairs && !original && !locked && player != nil {
      gameStep(ice.command(pad))
      sample(analog: false)
      return
    } else if tiled || trickTiles || hillSlide, !original, !locked, player != nil {
      gameStep(pad.keys | pad.taps | pad.digital)
      sample(analog: false)
      return
    } else if let hero = player, !original, !locked, !awaitingRebase, !crossing, !hero.vaulting, !hero.cycling, !hero.surfing {
      if pad.digital != 0 || pad.keys != 0 || pad.taps != 0 || !route || poses[400] == nil {
        approachFrames = 0
      }
      var command: Int32 = 0
      if approachFrames > 0 {
        approachFrames -= 1
        var path = follow
        path.position = V2(7, 15)
        path.portal = nil
        if hero.tx != 7 || hero.tz != 15 {
          command = path.route(hero)
        } else if hero.phase >= 1 {
          if hero.face != 2 {
            command = 64
          } else if !(8...11).contains(hero.action) {
            command = 1
            approachFrames = 0
          }
        }
        follow.position = V2(hero.x, hero.z)
        follow.face = hero.face
        follow.pending = 0
        follow.portal = nil
      } else {
        // The cartridge pauses for a few frames between two tiles. That is no reason to fall into a walk.
        ran = hero.running ? 14 : max(0, ran - 1)
        let start = follow.position
        follow.advance(pad, from: hero, running: ran > 0)
        (pace, stride) = (follow.position - start, follow.face)
        command = follow.command(hero)
        if command & 0xf0 != 0 && follow.walking != 0 { command |= pad.keys & 2 }
      }
      gameStep(command)
    } else {
      gameStep(pad.keys | pad.taps | pad.digital)
      if original { player = nil }
    }
    sample(analog: !original)
  }
}
