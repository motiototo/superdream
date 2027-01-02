import Foundation
import Metal
import simd

// Native Emerald adapter. No writes to the pack, the core, or RegionStream.
// One immutable world-space mesh serves all six origins, including U-turns.
final class LiveTerrain {
  typealias Site = TerrainCartridge.Site

  // The save stores group in the low byte. The private reader uses group first.
  static func site(_ id: Int32) -> Site? {
    guard let value = UInt16(exactly: id), let site = Site(rawValue: Int(value.byteSwapped)),
      Site.safari.contains(site) || Site.cottages.contains(site) else { return nil }
    return site
  }

  struct Sample {
    let site: Site
    let layout, events: UInt32
    let layoutID: Int
    let camera, player: Point
    let tiles: [UInt16]

    // Same frame and RAM format as WorldReader. Keep actor decoding, scripts,
    // handoffs and controller ownership in the original title.
    static func read(_ site: Site, startMenu: Bool = false, entering: Bool = false) -> Sample? {
      guard let port = gameReadFrame()?.pointee, port.advanced, port.crc32 == Profiles.emeraldCRC32EN0,
        port.word(0x0300_22c4) == 0x0808_5e5d,
        // Field entry and Start restore the map and objects before the final
        // palette fade. Keep the normal header, player and grid checks below.
        port.byte(0x0203_7fdb) & 128 == 0 || entering || startMenu,
        port.byte(0x02037590) & 31 == 1 else { return nil }
      let save = port.word(0x03005d8c), layout = port.word(0x02037318)
      let index = port.byte(0x02037594)
      guard save & 3 == 0, (0x02000000...0x0203e000).contains(save),
        port.half(save+4) == site.nativeID, layout & 3 == 0,
        (0x08000000...0x08ffffe8).contains(layout), index < 16 else { return nil }
      let object = 0x02037350 + index * 36
      guard port.byte(object) & 1 != 0, port.byte(object+8) == 255, port.byte(object+2) & 1 != 0
      else { return nil }
      let width = Int(port.word(layout)), height = Int(port.word(layout+4))
      guard (1...1024).contains(width), (1...1024).contains(height) else { return nil }
      let count = (width+15) * (height+14)
      guard count <= 10240 else { return nil }
      var tiles = [UInt16](repeating: 0, count: count)
      guard tiles.withUnsafeMutableBytes({ gameReadCopy(GameWorkRAM, 0x32318, $0.baseAddress, $0.count) })
      else { return nil }
      func point(_ a: UInt32) -> Point {
        Point(Int(Int16(truncatingIfNeeded: port.half(a))), Int(Int16(truncatingIfNeeded: port.half(a+2))))
      }
      return Sample(site: site, layout: layout, events: port.word(0x0203731c),
                    layoutID: Int(port.half(save+0x32)), camera: point(save),
                    player: point(object+16) - Point(7,7), tiles: tiles)
    }

    func update(_ window: MapWindow) throws -> Bool {
      guard let map = window.maps[site], map.layoutAddress == layout, map.eventsAddress == events,
        map.layout == layoutID, tiles.count == (map.width+15) * (map.height+14),
        window.actorOrigin(site, camera: camera, player: player) == window.field.origins[map.id]
      else { throw TerrainError("unsettled terrain sample") }
      return try window.apply(tiles, site: site, border: 7)
    }
  }

  private let url: URL
  private let device: MTLDevice
  private let textures: Int
  private let worker = DispatchQueue(label: "emerald.terrain", qos: .userInitiated)
  private let group = DispatchGroup()
  private var pending = false
  private(set) var active = false
  private var failed = Set<Site>()
  private var window: MapWindow?
  private var views: [Site: Horizon.Part] = [:]
  private(set) var part: Horizon.Part?

  init(url: URL, device: MTLDevice, textures: Int) {
    self.url = url
    self.device = device
    self.textures = textures
  }

  // Begin connected terrain and interiors during the cartridge's door transition. No scene
  // is published until its first live sample agrees with the same header.
  func expect(_ id: Int32) {
    guard !active, !pending, let site = Self.site(id),
      RegionStream.catalog[id] == nil, !failed.contains(site), window?.maps[site] == nil
    else { return }
    build(site)
  }

  // Transfer exclusive ownership of the window to the worker. The display
  // thread polls completion, then revalidates the *current* sample before use.
  private func build(_ site: Site) {
    let room = Site.cottages.contains(site)
    let sites = room ? [site] : Site.safari
    let source = room ? nil : RegionStream.catalog[Region.route]
    let assets = content.appendingPathComponent("props")
    if !room {
      guard source != nil, ["item", "smash"].allSatisfy({ name in
        ["scene.json", "scene.bin"].allSatisfy {
          FileManager.default.isReadableFile(atPath: assets.appendingPathComponent(name + "/" + $0).path)
        }
      }) else {
        failed.formUnion(sites)
        NSLog("Live terrain unavailable, missing tree or field props")
        return
      }
    }
    pending = true
    views.removeAll()
    worker.async(group: group) { [self] in
      do {
        if window?.maps[site] == nil {
          window = try MapWindow(TerrainCartridge(Data(contentsOf: url)), sites: sites)
        }
        guard let window else { throw TerrainError("missing terrain window") }
        let result: TerrainMesh
        if let source {
          result = try TerrainMesh(window, trees: TerrainMesh.Trees(source, textures: textures))
        } else {
          result = try TerrainMesh(room: window, site: site)
        }
        guard let buffer = result.data.withUnsafeBytes({
          device.makeBuffer(bytes: $0.baseAddress!, length: $0.count, options: .storageModeShared)
        }) else { throw TerrainError("terrain buffer unavailable") }
        for site in sites {
          let origin = window.field.origins[site.id]!
          let region = try Self.region(site, window, bytes: buffer.length, chunks: result.chunks)
          views[site] = Horizon.Part(map: region, vertices: buffer,
                                     offset: SIMD2(-Float(origin.x), -Float(origin.z)))
        }
      } catch {
        failed.formUnion(sites)
        NSLog("Live terrain unavailable: %@", String(describing: error))
      }
    }
  }

  #if targetEnvironment(macCatalyst)
    /// Wait for the outstanding load without blocking the display thread.
    /// Only sample() may validate and publish its result.
    @MainActor func waitForRestoredScene() async -> Bool {
      guard active && pending else { return false }
      await withCheckedContinuation { continuation in
        group.notify(queue: .main) { continuation.resume() }
      }
      return true
    }
  #endif

  func leave() {
    part = nil
    if pending {
      guard group.wait(timeout: .now()) == .success else { return }
      pending = false
    }
    active = false
    views.removeAll()
    window = nil
  }

  // Menus temporarily retire the field callback. Keep the validated mesh for
  // the same saved place, but unpublish the draw buffer until the field,
  // actors and tiles have all been read back again. A checkpoint opened
  // inside a menu can prepare that room while the player makes a choice.
  func suspend(in place: Int32) {
    guard Self.site(place) != nil,
      RegionStream.catalog[place] == nil
    else {
      if active { leave() }
      return
    }
    part = nil
    if !active { expect(place) }
  }

  func sample(_ id: Int32, startMenu: Bool = false, entering: Bool = false) -> Region? {
    active = true
    part = nil
    if pending {
      guard group.wait(timeout: .now()) == .success else { return nil }
      pending = false
    }
    guard let site = Self.site(id), !failed.contains(site),
      let current = Sample.read(site, startMenu: startMenu, entering: entering)
    else { return nil }
    guard let window, window.maps[site] != nil else { build(site); return nil }
    guard let changed = try? current.update(window) else { return nil }
    if changed { build(site); return nil }
    part = views[site]
    return part?.map
  }

  static func region(
    _ site: Site, _ window: MapWindow, bytes: Int, chunks: [RegionChunk]
  ) throws -> Region {
    let map = window.maps[site]!, origins = window.field.origins
    let links = map.links.compactMap { link -> Region.Link? in
      guard let target = window.maps.first(where: { $0.value.id == link.target })?.key else { return nil }
      let delta = origins[link.target]! - origins[map.id]!
      return Region.Link(id: target.nativeID, x: Float(delta.x), z: Float(delta.z))
    }
    // Live outfits win. Alias missing outfits to the same town actors used
    // for these graphics in the original region packs.
    let models: [Int: Int32] = [
      5: 3, 7: 3, 12: 1, 13: 3, 14: 1, 15: 3, 16: 4, 17: 2,
      19: 2, 20: 4, 31: 3, 35: 3, 50: 2, 65: 2,
    ]
    var actors = [String: Int32](), props = [Int32]()
    for (id, style) in zip(map.localIDs, map.styles) {
      if style == 59 || style == 86 { props.append(Int32(id)) }
      else { actors[String(id)] = models[style] }
    }
    guard actors.count + props.count == map.actors.count, links.count == map.links.count
    else { throw TerrainError("unsupported event or connection") }
    let base = origins[map.id]!
    let doors = map.exits.filter { window.field.cells[base + $0.point]?.kind == .door }
    let name: String
    switch site {
    case .glassWorkshop: name = "Glass Workshop"
    case .fossilHouse: name = "Fossil Maniac’s House"
    default: name = "Safari Zone"
    }
    guard
      let region = Region.live(
        id: site.nativeID, name: name, width: map.width, height: map.height, bytes: bytes,
        indoor: Site.cottages.contains(site), actors: actors, propIDs: props, chunks: chunks,
        links: links, buildings: doors.map { [Float($0.point.x), Float($0.point.z)] })
    else { throw TerrainError("invalid live region") }
    return region
  }
}

extension TerrainCartridge.Site {
  var nativeID: Int32 { Int32(UInt16(rawValue).byteSwapped) }
}

// The same interleaved twenty-byte layout and local UInt32 triangles as
// region.mjs. Positions are relative to a small batch, never to the player.
struct TerrainMesh {
  typealias V = SIMD3<Float>
  private(set) var data = Data()
  private(set) var chunks = [RegionChunk]()

  struct Trees {
    fileprivate let data: Data
    fileprivate let parts: [RegionChunk]

    // Only borrow the reusable trunk and branch spans. No terrain, placements,
    // instance transforms, lighting or map geometry come from the donor.
    init(_ source: Region, textures: Int) throws {
      let file = try Packs.data(source.file)
      guard file.count == source.bytes,
        let stem = source.chunks.first(where: { $0.material == 5 && $0.tex == 0 && $0.scale > 0 }),
        let crown = source.chunks.first(where: {
          $0.material == 2 && $0.tex > 0 && $0.tex < textures && $0.x == stem.x &&
          $0.z == stem.z && $0.scale == stem.scale && $0.yaw == stem.yaw
        }) else { throw TerrainError("missing branch pair") }
      var bytes = Data(), pieces = [RegionChunk]()
      for part in [stem, crown] {
        guard part.valid(file.count), part.scale >= 0.1, part.scale < 2,
          (0.1...12).contains(part.top), (0.1...12).contains(part.radius)
        else { throw TerrainError("invalid tree bounds") }
        let base = bytes.count, start = base + part.start - part.vertex
        let end = part.start + 4 * part.count
        let valid = file.withUnsafeBytes { raw in
          stride(from: part.start, to: end, by: 4).allSatisfy {
            raw.loadUnaligned(fromByteOffset: $0, as: UInt32.self) < (part.start - part.vertex) / 20
          }
        }
        guard valid, base + end - part.vertex <= 8 << 20 else { throw TerrainError("invalid tree span") }
        bytes.append(file[part.vertex..<end])
        pieces.append(RegionChunk(start: start, count: part.count, vertex: base, material: part.material,
          tex: part.tex, x: 0, z: 0, top: part.top / part.scale, radius: part.radius / part.scale,
          yaw: 0, scale: 1, y: nil))
      }
      data = bytes
      parts = pieces
    }
  }

  fileprivate struct Vertex {
    var x, y, z, u, v: Int16
    var nx, ny, nz, wind, r, g, b, tree: UInt8
    var foot: UInt16 = 0
  }

  struct Batch {
    let center: V
    fileprivate var vertices = [Vertex]()
    var indices = [UInt32]()
    var top: Float = 0, radius: Float = 0
    init(_ center: V) { self.center = center }

    @discardableResult
    mutating func point(_ p: V, _ color: V, _ n: V = V(0,1,0), wind: UInt8 = 0,
                        u: Float = 0, v: Float = 0) -> UInt32 {
      func byte(_ x: Float) -> UInt8 { UInt8(clamping: Int(x.rounded())) }
      func coord(_ x: Float) -> Int16 { Int16((x * 768).rounded()) }
      let q = p - center
      top = max(top, p.y)
      radius = max(radius, abs(q.x), abs(q.z))
      let c = simd_max(color, .zero).squareRoot() * 160
      let normal = n * 127 + 128
      vertices.append(Vertex(x: coord(q.x), y: coord(q.y), z: coord(q.z),
        u: Int16(u * 1024), v: Int16(v * 1024), nx: byte(normal.x), ny: byte(normal.y),
        nz: byte(normal.z), wind: wind, r: byte(c.x), g: byte(c.y), b: byte(c.z), tree: 0))
      return UInt32(vertices.count - 1)
    }

    mutating func triangle(_ a: V, _ b: V, _ c: V, _ color: V) {
      let n = normalize(cross(b-a, c-a))
      let i = point(a, color, n)
      point(b, color, n)
      point(c, color, n)
      indices += [i,i+1,i+2]
    }

    mutating func quad(_ a: V, _ b: V, _ c: V, _ d: V, _ color: V) {
      let n = normalize(cross(b-a, c-a))
      let i = point(a, color, n)
      point(b, color, n)
      point(c, color, n)
      point(d, color, n)
      indices += [i,i+1,i+2, i,i+2,i+3]
    }
  }

  private mutating func append(_ batch: Batch, _ material: UInt32) {
    guard !batch.indices.isEmpty else { return }
    let vertex = data.count
    batch.vertices.withUnsafeBytes { data.append(contentsOf: $0) }
    let start = data.count
    batch.indices.withUnsafeBytes { data.append(contentsOf: $0) }
    chunks.append(RegionChunk(start: start, count: batch.indices.count, vertex: vertex, material: material,
      tex: 0, x: batch.center.x, z: batch.center.z, top: batch.top, radius: batch.radius + 0.12,
      yaw: 0, scale: 1, y: nil))
  }

  private static func fade(_ value: Float) -> Float {
    let t = min(1, max(0, value))
    return t * t * (3 - 2 * t)
  }

  // Blend the understory across tile and chunk boundaries. Keep the path's
  // signed distance separate so a one-tile trail retains its full center.
  private static func paint(_ field: Field, _ x: Float, _ z: Float) -> (V, Float) {
    let i = Int(floor(x))
    let j = Int(floor(z))
    let u = fade(x - Float(i))
    let v = fade(z - Float(j))
    var shade: Float = 0
    var sand: Float = 0
    var trail: Float = 0
    for b in 0...1 {
      for a in 0...1 {
        let w = (a == 0 ? 1 - u : u) * (b == 0 ? 1 - v : v)
        switch field.cells[Point(i + a, j + b)]?.kind {
        case .forest, .water: shade += w
        case .tallGrass, .ledge, .rock, .structure: shade += 0.72 * w
        case .sand: sand += w
        case .path: trail += w
        default: break
        }
      }
    }
    let wash = 0.5 + 0.29 * cos(x * 0.91 + z * 0.58) + 0.17 * sin(z * 1.75 - x * 1.15)
    var noise = Dice(Point(Int((x * 4).rounded()), Int((z * 4).rounded())))
    let grain = noise.next() * 2 - 1
    let fleck = 0.065 * grain + 0.054 * cos(x * 4.1 - z * 5.6)
    let grass = mix(V(0.167, 0.398, 0.067), V(0.408, 0.648, 0.103), t: wash + fleck)
    let lawn = mix(grass, V(0.068, 0.26, 0.085), t: shade)
    let ripple = 0.13 * sin(z * 2.9 + x * 2.1) + 0.082 * cos(z * 2 - x * 6.7) + 0.6 * fleck
    let edge = field.roadDistance(x, z) * 0.44 + (0.5 - trail) * 0.56
    let lane = fade((edge + ripple + 0.21) / 0.44)
    let trailBed = mix(
      V(0.852, 0.567, 0.222), V(0.536, 0.321, 0.119),
      t: fade((edge + ripple + 0.42) / 0.39))
    let dry = mix(trailBed, lawn, t: lane)
    let dune = fade((sand + ripple - 0.18) / 0.64)
    let base = mix(dry, V(0.84, 0.63, 0.32), t: dune)
    return (base * (0.91 + 0.18 * wash + fleck), lane * (1 - dune))
  }

  // Fresh water covers uv.x > -0.30. Leave a scalloped strip of damp
  // earth inside the water cells without moving the playable shoreline.
  private static func pond(_ batch: inout Batch, _ field: Field, _ p: V) -> UInt32 {
    let i = Int(floor(p.x + 0.5))
    let j = Int(floor(p.z + 0.5))
    var d: Float = 1
    for z in j - 1...j + 1 {
      for x in i - 1...i + 1 where field.cells[Point(x, z)]?.kind != .water {
        let a = max(0, abs(p.x - Float(x)) - 0.5)
        let b = max(0, abs(p.z - Float(z)) - 0.5)
        let r = hypot(a, b)
        d = min(d, r) - 0.075 * fade(1 - abs(d - r) / 0.3)
      }
    }
    let wave = 0.064 * sin(p.x * 2.2 + p.z * 3.1) + 0.043 * cos(p.x * 4.1 - p.z * 1.3)
    let shore = d - 0.18 + wave
    let clay = V(0.46, 0.318, 0.128)
    let bank = d < 0.25 ? mix(paint(field, p.x, p.z).0, clay, t: fade(d * 4)) : clay
    return batch.point(p, bank, u: shore - 0.30, v: 0.045 + 0.83 * max(0, shore))
  }

  // One indexed quarter-tile lattice per material per six-tile batch.
  private static func ground(
    _ batch: inout Batch, _ grid: inout [UInt32],
    _ field: Field, _ tile: Point, wet: Bool
  ) {
    let left = 4 * (tile.x - Int(batch.center.x - 2.5))
    let top = 4 * (tile.z - Int(batch.center.z - 2.5))
    for j in 0...4 {
      for i in 0...4 {
        let k = (top + j) * 25 + left + i
        if grid[k] == .max {
          let x = Float(tile.x) + Float(i) * 0.25 - 0.5
          let z = Float(tile.z) + Float(j) * 0.25 - 0.5
          let p = V(x, 0, z)
          grid[k] = wet ? pond(&batch, field, p) : batch.point(p, paint(field, x, z).0)
        }
        if i > 0 && j > 0 {
          batch.indices += [
            grid[k], grid[k - 26], grid[k - 1], grid[k], grid[k - 25], grid[k - 26],
          ]
        }
      }
    }
  }

  private struct Dice {
    var seed: UInt32
    init(_ p: Point) {
      seed = UInt32(truncatingIfNeeded: p.x &* 73_856_093 ^ p.z &* 19_349_663)
    }
    mutating func next() -> Float {
      seed = seed &* 1664525 &+ 1013904223
      return Float(seed >> 8) / 16777216
    }
  }

  // Curved fans share a root. Broad low fronds close the gaps between
  // trunks, narrow reeds punctuate the bank, lighter tips catch the wind.
  private static func fan(
    _ batch: inout Batch, _ rng: inout Dice, _ root: V,
    _ base: V, height: Float, width: Float, spread: Float, count: Int
  ) {
    let phase = rng.next() * 6.28
    let shade = base * 0.48
    for k in 0..<count {
      let a = phase + Float(k) * 2.4 + rng.next() * 0.56
      let w = V(-sin(a), 0, cos(a)) * width
      let h = height * (0.68 + 0.46 * rng.next())
      let reach = V(cos(a), 0, sin(a)) * (spread * (0.6 + 0.54 * rng.next()))
      let mid = root + reach * 0.32 + V(0, h * 0.65, 0)
      let tip = base * (1.18 + 0.68 * rng.next()) + V(0.056, 0.036, 0)
      let i = batch.point(root - w * 0.5, shade)
      batch.point(root + w * 0.5, shade)
      batch.point(mid - w, base, wind: 82)
      batch.point(mid + w, base, wind: 82)
      batch.point(root + reach + V(0, h, 0), tip, wind: 255)
      batch.indices += [i, i + 1, i + 2, i + 2, i + 1, i + 3, i + 2, i + 3, i + 4]
    }
  }

  private static func gravel(_ batch: inout Batch, _ rng: inout Dice, _ patch: V) {
    let ochre = mix(V(0.42, 0.277, 0.146), V(1, 0.78, 0.42), t: rng.next())
    for j in 0...2 {
      let c = patch + V(rng.next() - 0.5, 0, rng.next() - 0.5) * 0.32
      let r: Float = (j == 0 ? 0.084 : 0.044) * (0.6 + rng.next() * 0.6)
      let apex = batch.point(c + V(0, r * 0.55, 0), ochre * 1.19)
      for k in 0..<5 {
        let a = Float(k) * (2 * Float.pi / 5)
        batch.point(c + V(cos(a), 0, sin(a) * 0.76) * r, ochre * 0.73)
        batch.indices += [apex, apex + 1 + UInt32((k + 1) % 5), apex + 1 + UInt32(k)]
      }
    }
  }

  private static func flower(_ batch: inout Batch, _ tip: V, _ petal: V, phase: Float) {
    let heart = batch.point(tip, V(1.1, 0.43, 0.046), wind: 182)
    for l in 0..<5 {
      let a = Float(l) * (2 * Float.pi / 5) + phase
      let dir = V(cos(a), 0, sin(a))
      let side = V(dir.z, 0, -dir.x) * 0.028
      let end = tip + dir * 0.061 + V(0, 0.026, 0)
      let left = batch.point(end - side, petal, wind: 182)
      batch.point(end + side, petal, wind: 182)
      batch.indices += [heart, left, left + 1]
    }
  }

  private static func blades(_ batch: inout Batch, _ field: Field, _ p: Point, tall: Bool) {
    var rng = Dice(p)
    let o = V(Float(p.x), -0.004, Float(p.z))
    if tall {
      for i in 0..<16 {
        let x = o.x + (Float(i % 4) + rng.next()) * 0.25 - 0.5
        let z = o.z + (Float(i / 4) + rng.next()) * 0.25 - 0.5
        let h = 0.36 + 0.15 * rng.next()
        fan(
          &batch, &rng, V(x, o.y, z), paint(field, x, z).0 * 0.87,
          height: h, width: 0.062, spread: h * 0.61, count: 3)
      }
      return
    }

    for step in Point.steps {
      let edge = field.cells[p + step]?.kind
      guard edge == .water || edge == .forest || edge == .ledge else { continue }
      let n = V(Float(step.x), 0, Float(step.z))
      let along = V(n.z, 0, -n.x)
      let wet = edge == .water
      if rng.next() < (wet ? 0.72 : 0.48) {
        let center = o + n * (wet ? 0.52 : 0.41) + along * (rng.next() - 0.5) * 0.45
        for j in -1...1 {
          let h = (wet ? Float(0.62) : 0.31) * (j == 0 ? 1 : 0.62)
          let drift = 0.13 + 0.11 * rng.next()
          let root = center + along * (Float(j) * drift) - n * (0.12 * rng.next())
          fan(
            &batch, &rng, root, wet ? V(0.24, 0.45, 0.076) : V(0.09, 0.31, 0.076),
            height: h, width: wet ? 0.036 : 0.068, spread: 0.21, count: 5)
        }
      }
    }

    // A few broad strokes read better than isolated hairline blades.
    // Let grass and gravel interleave along the same painted contour.
    for _ in 0..<2 {
      let patch = o + V(rng.next() - 0.5, 0, rng.next() - 0.5)
      let (base, lane) = paint(field, patch.x, patch.z)
      let verge = lane > 0.08 && lane < 0.92
      if lane < 0.42 {
        guard verge || rng.next() < 0.21 else { continue }
        gravel(&batch, &rng, patch)
        continue
      }
      let bloom = rng.next() < (verge ? 0.18 : 0.031)
      let count = verge ? 5 : 2 + Int(4 * rng.next())
      let green = mix(base, V(0.188, 0.426, 0.062), t: 0.47)
      for j in 0..<count {
        let root = patch + V(rng.next() - 0.5, 0, rng.next() - 0.5) * 0.52
        let h = (0.11 + 0.13 * rng.next()) * (j == 0 ? 1.25 : 0.84)
        let light = green * (1.2 + 0.65 * rng.next()) + V(0.1, 0.05, 0)
        for k in -1...1 {
          let d = Float(k)
          let w = V(0.037, 0, d * 0.021)
          let tip = root + V(0.29 + d * 0.58, 1 - abs(d) * 0.31, rng.next() - 0.5) * h
          let i = batch.point(root - w, green * 0.56)
          batch.point(root + w, green * 0.72)
          batch.point(tip, light, wind: 182)
          batch.indices += [i, i + 1, i + 2]
          if bloom && j < 3 && k == 0 {
            let petal = j == 0 ? V(1.52, 1.31, 0.81) : V(1.48, 0.78, 0.18)
            flower(&batch, tip, petal, phase: h * 8)
          }
        }
      }
    }
  }

  // A narrow strip can be too small for a full trunk. Fill exposed gaps
  // with overlapping rounded leaves without adding another tree instance.
  private static func thicket(_ batch: inout Batch, _ p: Point) {
    var rng = Dice(p)
    let phase = rng.next() * 6.28
    for j in 0..<3 {
      let a = phase + Float(j) * 2.1
      let center = V(Float(p.x) + 0.24 * cos(a), 0, Float(p.z) + 0.24 * sin(a))
      let h = 0.44 + 0.48 * rng.next()
      let green = mix(V(0.049, 0.229, 0.078), V(0.21, 0.45, 0.066), t: rng.next())
      let apex = batch.point(center + V(0, h, 0), green * 1.35)
      for i in 0..<7 {
        let angle = a + Float(i) * (2 * Float.pi / 7)
        let n = V(cos(angle), 0, sin(angle))
        batch.point(center + n * 0.31, green * 0.39, n)
        batch.point(center + n * 0.39 + V(0, h * 0.54, 0), green * 0.77, n)
        let leaf = rng.next()
        let shoulder = center + n * (0.21 + 0.12 * leaf) + V(0, h * (0.78 + 0.17 * leaf), 0)
        batch.point(shoulder, green * (0.87 + 0.4 * leaf), normalize(n + V(0, 1, 0)))
      }
      for i in 0..<7 {
        let l = apex + 1 + UInt32(i * 3)
        let r = apex + 1 + UInt32((i + 1) % 7 * 3)
        batch.indices += [
          l, l + 1, r, r, l + 1, r + 1, l + 1, l + 2, r + 1, r + 1, l + 2, r + 2, l + 2, apex,
          r + 2,
        ]
      }
    }
  }

  // Trace only exposed faces. At a shared end both tiles evaluate the same
  // profile, even across map boundaries. Keep low jump lips independent.
  private static func outcrop(
    _ batch: inout Batch, _ p: Point, _ field: Field, _ codes: [Point: Int]
  ) {
    func lip(_ q: Point) -> Bool {
      switch codes[q] {
      case 0x85, 0x86, 0x87, 0x8d, 0x8f, 0x95, 0x96, 0xd5, 0xd6: return true
      default: return false
      }
    }
    let wall = field.cells[p]?.kind == .ledge
    let low = lip(p)
    func joins(_ q: Point) -> Bool {
      wall && field.cells[q]?.kind == .ledge && lip(q) == low
    }
    var rng = Dice(p)
    let o = V(Float(p.x), 0, Float(p.z))
    let height: Float = low ? 0.22 : wall ? 0.78 : 0.38 + rng.next() * 0.32
    let stone = wall ? V(0.39, 0.226, 0.126) : V(0.34, 0.312, 0.252)
    let turf = V(0.29, 0.49, 0.095)
    let top = low ? V(0.69, 0.432, 0.206) : wall ? turf : stone * 1.38
    let peak = o + V(0, height * (0.97 + 0.12 * rng.next()), 0)
    let center = batch.point(peak, top * (0.86 + 0.32 * rng.next()))
    struct Rim {
      let foot, shoulder, cap: V
      let index: UInt32
    }
    // All offsets at a join depend only on the world coordinate. At an
    // inside corner the three adjoining caps meet at the uncut grid point.
    func profile(_ corner: V, _ bevel: V) -> Rim {
      let wave = sin(corner.x * 3.7 + corner.z * 2.3)
      let split = cos(corner.z * 5.2 - corner.x * 2.9)
      let h = height * (0.878 + 0.086 * wave + 0.06 * split)
      let foot = corner - bevel * (0.042 + 0.037 * split)
      let shoulder = corner - bevel * (0.088 + 0.056 * wave) + V(0, h * (0.61 + 0.15 * split), 0)
      let inset: Float = wall ? 0.165 : 0.205
      let cap = corner - bevel * (inset + 0.068 * split) + V(0, h, 0)
      let tint = top * (0.86 + 0.16 * wave + 0.09 * split)
      let normal = normalize(V(0, 1, 0) + bevel * 0.36)
      return Rim(foot: foot, shoulder: shoulder, cap: cap, index: batch.point(cap, tint, normal))
    }
    func end(_ side: Point, _ next: Point) -> Rim {
      let n = V(Float(side.x), 0, Float(side.z))
      let t = V(Float(next.x), 0, Float(next.z))
      let corner = o + (n + t) * 0.5
      if !joins(p + next) {
        return profile(corner - t * 0.235, n + t * 0.36)
      }
      return profile(corner, joins(p + side) || joins(p + side + next) ? .zero : n)
    }
    var rim = [(point: Rim, exposed: Bool)]()
    if wall {
      for i in 0..<4 {
        let previous = Point.steps[(i + 3) % 4]
        let side = Point.steps[i]
        let before = !joins(p + previous)
        let after = !joins(p + side)
        if before && after { rim.append((end(previous, side), true)) }
        rim.append((after ? end(side, previous) : end(previous, side), after))
        if after {
          let n = V(Float(side.x), 0, Float(side.z))
          let t = V(-n.z, 0, n.x)
          rim.append((profile(o + n * 0.5 + t * (rng.next() - 0.5) * 0.21, n), true))
        }
      }
    } else {
      let phase = rng.next() * 6.28
      for i in 0..<7 {
        let a = phase + Float(i) * (2 * Float.pi / 7)
        let n = V(cos(a), 0, sin(a))
        rim.append((profile(o + n * (0.406 + 0.09 * rng.next()), n), true))
      }
    }
    for i in rim.indices {
      let a = rim[i].point
      let b = rim[(i + 1) % rim.count].point
      batch.indices += [center, b.index, a.index]
      guard rim[i].exposed else { continue }
      let tint = stone * (0.78 + 0.43 * rng.next())
      func band(_ left: V, _ upperLeft: V, _ upperRight: V, _ right: V, from: V, to: V) {
        let n = normalize(cross(upperLeft - left, right - left))
        let i = batch.point(left, from, n)
        batch.point(upperLeft, to, n)
        batch.point(upperRight, to * 1.06, n)
        batch.point(right, from * 1.06, n)
        batch.indices += [i, i + 1, i + 2, i, i + 2, i + 3]
      }
      let lip = wall && !low ? mix(tint, turf, t: 0.56) : top
      band(a.foot, a.shoulder, b.shoulder, b.foot, from: tint * 0.52, to: tint)
      band(a.shoulder, a.cap, b.cap, b.shoulder, from: tint * 1.12, to: lip)
    }
  }

  // Props that belong to tiles, not object events. Keep every solid base
  // within its tile. The park's rails and jump lips remain low and readable.
  private static func detail(
    _ batch: inout Batch, _ p: Point, _ cell: TerrainSurface, _ field: Field
  ) {
    let o = V(Float(p.x),0,Float(p.z))
    let bark = V(0.27,0.115,0.048), timber = V(0.59,0.32,0.12), cream = V(0.94,0.77,0.43)
    func box(_ center: V, _ size: V, _ color: V) {
      let c = center + o
      let x = V(size.x/2,0,0), y = V(0,size.y/2,0), z = V(0,0,size.z/2)
      for (a,b,d) in [(x,y,z),(z,y,-x),(x,-z,y)] {
        batch.quad(c+d-a-b,c+d+a-b,c+d+a+b,c+d-a+b,color)
        batch.quad(c-d-a+b,c-d+a+b,c-d+a-b,c-d-a-b,color)
      }
    }
    switch cell.kind {
    case .sign:
      box(V(0,0.35,0), V(0.13,0.7,0.13),bark)
      box(V(0,0.77,0), V(0.86,0.50,0.14),timber)
      box(V(0,0.78,0.08), V(0.72,0.36,0.025),cream)
      for j in 0...2 { box(V(0,0.69+Float(j)*0.09,0.10),V(j == 0 ? 0.34 : 0.51,0.025,0.02),bark) }
    case .bridge:
      let vertical = !Point.steps.contains {
        $0.x != 0 && field.cells[p + $0]?.kind == .bridge
      }
      for j in -2...2 {
        let u = Float(j) * 0.2
        box(
          vertical ? V(0, 0, u) : V(u, 0, 0), vertical ? V(1, 0.065, 0.19) : V(0.19, 0.065, 1),
          timber * (j.isMultiple(of: 2) ? 1.1 : 0.93))
      }
      for side: Float in [-0.41, 0.41] {
        box(
          vertical ? V(side, 0.05, 0) : V(0, 0.05, side),
          vertical ? V(0.072, 0.05, 1) : V(1, 0.05, 0.072), bark)
      }
    case .fence:
      box(V(0,0.45,0),V(0.18,0.9,0.2),bark)
      box(V(0, 0.9, 0), V(0.24, 0.08, 0.24), cream)
      for step in Point.steps where field.cells[p + step]?.kind == .fence {
        let d = V(Float(step.x), 0, Float(step.z))
        for y: Float in [0.28, 0.64] {
          box(d * 0.25 + V(0, y, 0), step.x == 0 ? V(0.12, 0.12, 0.5) : V(0.5, 0.12, 0.12), timber)
        }
      }
    case .structure, .door:
      let door = cell.kind == .door
      func building(_ step: Point) -> Bool {
        let kind = field.cells[p + step]?.kind
        return kind == .door || kind == .structure
      }
      let front = !building(Point(0, 1))
      let jade = V(0.048, 0.254, 0.145)
      if front {
        batch.quad(
          o + V(-0.5, 0, 0.5), o + V(0.5, 0, 0.5), o + V(0.5, 1.76, 0.5), o + V(-0.5, 1.76, 0.5),
          door ? bark * 0.22 : cream)
        for side: Float in [-0.45, 0.45] { box(V(side, 0.88, 0.5), V(0.10, 1.76, 0.08), bark) }
        if door {
          // A pitched porch and a pair of amber lamps mark the actual warp.
          for s: Float in [-1, 1] {
            let a = o + V(0, 2.38, 0.34)
            let b = o + V(s * 0.87, 1.74, 0.34)
            let d = V(0, 0, 0.61)
            if s > 0 {
              batch.quad(a + d, b + d, b, a, jade * 1.32)
              batch.triangle(a + d, o + V(0, 1.74, 0.95), b + d, timber)
            } else {
              batch.quad(a, b, b + d, a + d, jade * 1.14)
              batch.triangle(a + d, b + d, o + V(0, 1.74, 0.95), timber)
            }
            box(V(s * 0.46, 1.27, 0.61), V(0.16, 0.28, 0.16), V(1.65, 0.79, 0.15))
            box(V(s * 0.46, 1.44, 0.61), V(0.22, 0.06, 0.20), bark)
          }
          box(V(0, 1.76, 0.93), V(1.74, 0.09, 0.08), bark)
        } else {
          box(V(0, 0.25, 0.51), V(1, 0.5, 0.04), timber)
          box(V(0, 1.04, 0.52), V(0.70, 0.59, 0.04), V(0.086, 0.29, 0.31))
          box(V(0, 1.04, 0.55), V(0.05, 0.6, 0.02), cream)
          box(V(0, 0.74, 0.55), V(0.8, 0.08, 0.09), bark)
        }
      }
      for step in Point.steps where !building(step) && step.z != 1 {
        let n = V(Float(step.x), 0, Float(step.z))
        let t = V(n.z, 0, -n.x)
        let a = o + (n - t) * 0.5
        let b = o + (n + t) * 0.5
        let h = V(0, 2.16, 0)
        let fall = front && step.x != 0 ? V(0, 0.347, 0) : V.zero
        batch.quad(
          a, b, b + h - (step.x < 0 ? fall : .zero), a + h - (step.x > 0 ? fall : .zero), timber)
      }
      let a = o + V(-0.5, 2.16, -0.5)
      let b = a + V(1, 0, 0)
      let slope = front ? V(0, -0.41, 1.18) : V(0, 0, 1)
      batch.quad(a, a + slope, b + slope, b, jade * (front ? 1.28 : 1))
      if front {
        box(V(0, 1.74, 0.65), V(1, 0.14, 0.12), bark)
        for side in [Point(-1, 0), Point(1, 0)] where building(side) && building(side + Point(0, 1))
        {
          let edge = a + V(side.x > 0 ? 1 : 0, 0, 0)
          let back = edge + V(0, 0, 1)
          let eave = back - V(0, 0.347, 0)
          if side.x > 0 {
            batch.triangle(edge, eave, back, bark)
          } else {
            batch.triangle(edge, back, eave, bark)
          }
        }
      }
    default: break
    }
  }

  init(room window: MapWindow, site: LiveTerrain.Site) throws {
    guard MemoryLayout<Vertex>.stride == 20 else { throw TerrainError("terrain vertex layout") }
    let room = try RoomMesh(window, site: site)
    append(room.ground, 6)
    append(room.props, 0)
  }

  init(_ window: MapWindow, trees: Trees) throws {
    guard MemoryLayout<Vertex>.stride == 20, let first = window.maps[.entrance],
      Set(window.maps.keys) == Set(LiveTerrain.Site.safari),
      window.maps.values.allSatisfy({ $0.border.map(\.key) == first.border.map(\.key) })
    else { throw TerrainError("unsupported terrain window") }
    let field = try window.field.surrounded(by: first.border.map(\.surface), depth: 8)
    let forest = Forest(field)
    var shaded = Set<Point>()
    for trunk in forest.trunks {
      let x = Int(trunk.x.rounded())
      let z = Int(trunk.z.rounded())
      for j in z - 1...z + 1 {
        for i in x - 1...x + 1
        where hypot(Double(i) - trunk.x, Double(j) - trunk.z) < trunk.crownRadius {
          shaded.insert(Point(i, j))
        }
      }
    }
    data = trees.data
    var codes = [Point: Int]()
    for (site,map) in window.maps {
      let base = field.origins[map.id]!
      for i in map.words.indices {
        let p = Point(i % map.width, i / map.width)
        codes[base+p] = window.code(site, point: p)
      }
    }
    let left = field.cells.keys.map(\.x).min()!, right = field.cells.keys.map(\.x).max()!
    let top = field.cells.keys.map(\.z).min()!, bottom = field.cells.keys.map(\.z).max()!
    for z in stride(from: top, through: bottom, by: 6) {
      for x in stride(from: left, through: right, by: 6) {
        let center = V(Float(x)+2.5,0,Float(z)+2.5)
        var land = Batch(center), grass = Batch(center), solid = Batch(center), water = Batch(center)
        var dryGrid = [UInt32](repeating: .max, count: 25 * 25)
        var wetGrid = dryGrid
        for v in z...min(z+5,bottom) {
          for u in x...min(x+5,right) {
            let p = Point(u,v), cell = field.cells[p]!
            if cell.kind == .water {
              Self.ground(&water, &wetGrid, field, p, wet: true)
              continue
            }
            Self.ground(&land, &dryGrid, field, p, wet: false)
            switch cell.kind {
            case .sand: break
            case .grass, .path, .canopy, .tallGrass:
              Self.blades(&grass, field, p, tall: cell.kind == .tallGrass)
            case .forest:
              if !shaded.contains(p)
                && Point.steps.contains(where: { field.cells[p + $0]?.wooded == false })
              {
                Self.thicket(&solid, p)
              }
            case .rock, .ledge: Self.outcrop(&solid, p, field, codes)
            case .bridge, .sign, .fence, .structure, .door:
              Self.detail(&solid, p, cell, field)
            default: throw TerrainError("unsupported outdoor surface")
            }
          }
        }
        append(land,1)
        append(solid,0)
        append(grass,6)
        append(water,49)
        guard data.count <= 64 << 20 else { throw TerrainError("terrain exceeds buffer budget") }
      }
    }
    // Behind the last full crowns the portrait lens can still see 50 tiles
    // north. Carry the closed forest beyond the apron with a low-detail canopy
    // surface. It never enters the collision or playable cell dictionaries.
    for z in stride(from: top-48, through: bottom+16, by: 8) {
      for x in stride(from: left-24, through: right+24, by: 8) {
        if x >= left && x <= right && z >= top && z <= bottom { continue }
        var mass = Batch(V(Float(x+4),0,Float(z+4)))
        for j in 0...8 {
          for i in 0...8 {
            let u = x+i, v = z+j
            let distance = max(0, left-u, u-right-1, top-v, v-bottom-1)
            var rng = Dice(Point(u,v))
            let shade = rng.next()
            let y = min(1, Float(distance) * 0.33) * (2.4 + 1.4 * shade)
            let tint = mix(V(0.023,0.125,0.053), V(0.156,0.38,0.072), t: shade)
            let m = mass.point(V(Float(u)-0.5,y,Float(v)-0.5),tint)
            if i > 0 && j > 0 { mass.indices += [m,m-10,m-1,m,m-9,m-10] }
          }
        }
        append(mass,1)
      }
    }
    for part in trees.parts {
      for trunk in forest.trunks {
        let scale = Float(0.40 * trunk.crownRadius)
        chunks.append(RegionChunk(start: part.start, count: part.count, vertex: part.vertex,
          material: part.material, tex: part.tex, x: Float(trunk.x), z: Float(trunk.z),
          top: part.top * scale, radius: part.radius * scale, yaw: Float(trunk.hue * 2 * .pi),
          scale: scale, y: nil))
      }
    }
  }
}
