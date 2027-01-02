import CoreGraphics
import ImageIO
import CoreText
import Foundation

#if canImport(UIKit)
  import UIKit
#endif

private let optionChoices = [
  ["Slow", "Mid", "Fast"], ["On", "Off"], ["Shift", "Set"], ["Mono", "Stereo"],
  ["Normal", "LR", "L=A"], ["Previous", "Next"],
]
private let optionItems = optionChoices.enumerated().flatMap { row, labels in
  labels.indices.map { (row: row, value: $0) }
}

extension OpeningState {
  // Use the cartridge's animation, typography and portraits as one
  // continuous film. This is an explicit list of pre-game screens, never
  // a default for an unknown screen or an in-game naming task.
  fileprivate var originalArt: Bool {
    switch mode {
    case OpeningCredits, OpeningStudio, OpeningLogo, OpeningMovie, OpeningTitle, OpeningMenu,
      OpeningBirch, OpeningTrainer, OpeningConfirm:
      return true
    case OpeningName: return species == 0 && limit == 7
    case OpeningTransition:
      return transition == ToBirch || transition == ToKeyboard || transition == FromKeyboard
        || transition == ToMovingVan
    default: return false
    }
  }

  fileprivate var menuLabels: [String] {
    let extra = decoded(gift)
    if !extra.isEmpty { return ["Continue", "New Game", extra, "Option"] }
    return saved ? ["Continue", "New Game", "Option"] : ["New Game", "Option"]
  }
  fileprivate func value(_ row: Int) -> Int {
    withUnsafeBytes(of: options) { Int($0[row]) }
  }
  fileprivate var heightText: String {
    String(format: "HT  %d′%02d″", inches / 12, inches % 12)
  }
  fileprivate var weightText: String {
    String(format: "WT  %d.%d lbs.", tenthsLb / 10, tenthsLb % 10)
  }
  fileprivate var numberText: String { String(format: "№%03d", number) }
}

private func decoded<T>(_ bytes: T) -> String {
  withUnsafeBytes(of: bytes) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
}

extension OpeningMode {
  fileprivate var speech: Bool { self == OpeningBirch || self == OpeningTransfer }
  fileprivate var keyboard: Bool { self == OpeningName || self == OpeningTransfer }
}

// Only the current boot page retains the painted canopy. Never keep a
// context or generated image across a reset, cartridge change or movie.
private final class GroveBackdrop {
  var layer: CGLayer?
  var safe = CGRect.zero
  var pixels = CGSize.zero
}

// Sample once with the opening on the display thread. Only decoded strings
// travel to the painter and accessibility controls, never the borrowed port.
private struct OpeningNotices {
  let rows: [(year: String, name: String)]
  let footer: String
  let registration: String
  let suffix: String
  let heading, title, subtitle, studio: String
  let playerPrompt, boxPrompt, nicknameSuffix: String
  let optionHeading: String
  let optionNames: [String]

  init?() {
    guard let g = gameReadFrame()?.pointee, g.advanced, g.crc32 == Profiles.emeraldCRC32EN0,
      let tiles = Self.inflate(g, 0x08dc_3d74, end: 0x08dc_3fd4, size: 39 * 32),
      let map = Self.inflate(g, 0x08dc_3fd4, end: 0x08dc_4120, size: 32 * 32 * 2)
    else { return nil }
    playerPrompt = cartridgeText(0x085e_eabe)
    boxPrompt = cartridgeText(0x085e_eac9)
    nicknameSuffix = cartridgeText(0x085e_ead5)
    optionHeading = cartridgeText(0x085e_e589)
    // Match OpeningState.options order, including Button Mode before Frame.
    let labels: [UInt32] = [
      0x085e_e590, 0x085e_e59b, 0x085e_e5a8, 0x085e_e5b5, 0x085e_e5c8, 0x085e_e5bb,
    ]
    optionNames = labels.map { cartridgeText($0).capitalized }
    registration = cartridgeText(0x085e_8735)
    suffix = cartridgeText(0x085e_86f3)
    // Read the title and credit from the same English revision as the
    // notice tiles. Artwork, including old packs, never supplies game names.
    let edition = cartridgeText(0x085e_5c00).split(separator: " ", maxSplits: 1)
    let credit = cartridgeText(0x085e_e8d1).filter { !$0.isWhitespace }
    guard !registration.isEmpty, !suffix.isEmpty, edition.count == 2,
      (2...10).contains(credit.count), !playerPrompt.isEmpty, !boxPrompt.isEmpty,
      !nicknameSuffix.isEmpty, !optionHeading.isEmpty, optionNames.allSatisfy({ !$0.isEmpty })
    else { return nil }
    heading = suffix.uppercased()
    title = String(edition[0])
    subtitle = String(edition[1])
    studio = credit

    // BPEE stores the notices as a 4bpp background. Read the foreground
    // (palette index 15) into vertical bit columns, in tilemap order.
    var lines = [(year: String, name: String)]()
    for row in stride(from: 6, through: 12, by: 2) {
      var columns = [Int]()
      for x in 7..<23 {
        let tile = Int(map[(row * 32 + x) * 2])
        guard tile < 39 else { return nil }
        for u in 0..<8 {
          var bits = 0
          for v in 0..<8 {
            let pair = tiles[tile * 32 + v * 4 + u / 2]
            if (pair >> (4 * (u % 2))) & 15 == 15 { bits |= 1 << v }
          }
          columns.append(bits)
        }
      }
      // The first holder ends before the small trademark decoration.
      guard let year = Self.read(columns[..<56], years: true),
        let name = Self.read(columns[56..<(row == 6 ? 108 : 128)], years: false)
      else { return nil }
      lines.append((year, name))
    }
    rows = lines
    footer = lines[0].year + " " + lines[3].name
  }

  // In these two typefaces the sum of the column masks distinguishes
  // every glyph. The circled mark spans eight columns with an internal gap.
  private static let glyphs: [Int: Character] = [
    534: "©", 48: "-", 128: ".", 508: "0", 258: "1", 644: "2", 548: "5", 556: "9",
    562: "A", 712: "C", 692: "E", 308: "F", 774: "G", 254: "I", 516: "K",
    532: "M", 1100: "N", 666: "P", 544: "R", 648: "a", 464: "c", 1140: "d",
    928: "e", 496: "e", 937: "é", 492: "i", 250: "i", 1004: "k", 1504: "m",
    1008: "n", 512: "n", 992: "o", 280: "r", 552: "s", 520: "t", 268: "t", 624: "u",
  ]

  private static func read(_ columns: ArraySlice<Int>, years: Bool) -> String? {
    var text = ""
    var rest = columns
    while let start = rest.firstIndex(where: { $0 != 0 }) {
      if !years && start - rest.startIndex > 1 && !text.isEmpty { text.append(" ") }
      let end =
        years && text.isEmpty ? start + 8 : (rest[start...].firstIndex(of: 0) ?? rest.endIndex)
      guard end <= rest.endIndex, let glyph = glyphs[rest[start..<end].reduce(0, +)] else {
        return nil
      }
      text.append(glyph)
      rest = rest[end...]
    }
    return text.isEmpty ? nil : text
  }

  // Bounded GBA LZ77 streams for the tiles and map only.
  private static func inflate(_ g: GameReadPort, _ address: UInt32, end: UInt32, size: Int)
    -> [UInt8]?
  {
    guard g.word(address) == UInt32(size << 8 | 0x10) else { return nil }
    var p = address + 4
    var bytes = [UInt8]()
    bytes.reserveCapacity(size)
    while bytes.count < size {
      guard p < end else { return nil }
      let flags = g.byte(p)
      p += 1
      for bit in (0..<8).reversed() {
        if bytes.count == size { break }
        guard p < end else { return nil }
        let first = Int(g.byte(p))
        p += 1
        if flags & (1 << bit) == 0 {
          bytes.append(UInt8(first))
        } else {
          guard p < end else { return nil }
          let distance = (first & 15) * 256 + Int(g.byte(p)) + 1
          p += 1
          let count = (first >> 4) + 3
          guard distance <= bytes.count, count <= size - bytes.count else { return nil }
          for _ in 0..<count { bytes.append(bytes[bytes.count - distance]) }
        }
      }
    }
    return bytes
  }
}

private struct OpeningPage {
  let notices: OpeningNotices
  var categoryText: String { decoded(state.category) + " " + notices.suffix }
  let state: OpeningState
  let text: String
  let letters: [String]
  let frame: CGImage?
  let backdrop: GroveBackdrop?
  var loadTicks = 0
  var leavingSave: Bool {
    state.mode == OpeningMenu && state.saved && state.cursor == 0 && !state.ready
      && state.opacity < 1
  }

  var keyboardTitle: String {
    if state.species != 0 { return decoded(state.subject) + notices.nicknameSuffix }
    if state.limit == 15 { return decoded(state.subject) }
    return state.limit == 8 ? notices.boxPrompt : notices.playerPrompt
  }

  var records: String {
    let time = String(format: "%d:%02d", state.hours, state.minutes)
    let count = state.owned < 0 ? "" : "     Pokédex  \(state.owned)"
    return "Time  \(time)\(count)     Badges  \(state.badges)"
  }

  func sameControls(_ other: OpeningPage) -> Bool {
    let a = state
    let b = other.state
    return a.mode == b.mode && a.cursor == b.cursor && a.page == b.page && a.dialogue == b.dialogue
      && a.ready == b.ready && a.saved == b.saved && text == other.text
      && a.limit == b.limit && a.species == b.species
      && (a.mode != OpeningOptions || (0..<6).allSatisfy { a.value($0) == b.value($0) })
  }

  func sameArt(_ other: OpeningPage) -> Bool {
    let a = state
    let b = other.state
    return loadTicks == other.loadTicks && a.bootFrame == b.bootFrame
      && a.actor == b.actor && a.girl == b.girl
      && a.ball == b.ball && a.lotad == b.lotad
      && a.light == b.light && a.opacity == b.opacity && a.flash == b.flash && a.shift == b.shift
      && a.turn == b.turn && a.shrink == b.shrink && a.waiting == b.waiting && a.scroll == b.scroll
      && (frame == nil) == (other.frame == nil) && a.exitProgress == b.exitProgress
  }
}

// One sample per cartridge step. Nothing here advances the emulation clock.
// Keyboard taps are positions on this particular page, never text to inject.
final class OpeningSession {
  fileprivate private(set) var page: OpeningPage?
  var visible: Bool { page != nil }
  var originalArt: Bool { page?.state.originalArt == true }
  private var line = [CChar](repeating: 0, count: 256)
  private var keyboard = [CChar](repeating: 0, count: 128)
  private var pending = [Int]()
  private var held = false, tap = false, release = false
  private var budget = 0
  private let portraitRoot: () -> URL?

  init(portraitRoot: @escaping () -> URL? = { nil }) {
    self.portraitRoot = portraitRoot
  }

  func reset() {
    page = nil
    cancel()
  }

  private func cancel() {
    pending.removeAll(keepingCapacity: true)
    held = false
    tap = false
    release = false
    budget = 0
  }

  private func image(_ side: Int, read: (UnsafeMutablePointer<UInt32>) -> Bool) -> CGImage? {
    var pixels = [UInt32](repeating: 0, count: side * side)
    guard read(&pixels) else { return nil }
    let data = pixels.withUnsafeBytes { Data($0) }
    guard let provider = CGDataProvider(data: data as CFData) else { return nil }
    return CGImage(
      width: side, height: side, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: side * 4,
      space: CGColorSpaceCreateDeviceRGB(),
      bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
      provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
  }

  private func portrait(_ species: Int32, registration: Bool) -> CGImage? {
    // The capture keyboard starts before the cartridge has uploaded its
    // icon. Use the active pack in the app and in host replays alike.
    if let content = portraitRoot() {
      for path in ["dex/\(species)/face.png", "rescue/face\(species).png"] {
        let url = content.appendingPathComponent(path)
        if let source = CGImageSourceCreateWithURL(url as CFURL, nil),
          let art = CGImageSourceCreateImageAtIndex(source, 0, nil)
        {
          return art
        }
      }
    }
    if registration { return image(64) { openingFront(species, $0) } }
    return image(32) { openingIcon(species, $0) }
  }

  func sample() {
    var s = OpeningState()
    var previous = page?.state ?? OpeningState()
    guard openingRead(&s, &line, &keyboard) || openingTransition(&s, &previous) else {
      // The cartridge tears down its menu well before the map exists.
      // Only follow an actual Continue fade into the matching loaders.
      // A new session, an unrelated warp or a stalled loader falls through.
      if var last = page, last.leavingSave, last.state.opacity == 0, last.loadTicks < 56,
        openingContinueLoad()
      {
        cancel()
        last.loadTicks += 1
        page = last
        return
      }
      reset()
      return
    }
    if page?.state.mode != s.mode || page?.state.page != s.page || page?.state.saved != s.saved
      || (s.mode == OpeningOptions && !s.ready)
      || page?.state.limit != s.limit || page?.state.species != s.species
      || (s.mode.speech && !s.ready) || (s.mode == OpeningName && s.turn > 0)
    {
      cancel()
    }
    // Walda's keyboard can re-enable its task on a frame that has yet
    // to sample the pad after a page turn. Queue a touch through that edge.
    if s.mode == OpeningName && s.limit == 15 && s.ready && page?.state.ready == false {
      release = true
    }
    let letters: [String]
    if s.mode.keyboard {
      if let page, page.state.mode.keyboard, page.state.page == s.page {
        letters = page.letters
      } else {
        letters = String(cString: keyboard).map(String.init)
      }
    } else {
      letters = []
    }
    // The palette and border tiles are uploaded one frame apart.
    var frame: CGImage?
    if s.mode == OpeningOptions, page?.state.mode == s.mode, page?.state.value(5) == s.value(5) {
      frame = page?.frame ?? image(24) { openingFrame($0) }
    } else if s.species != 0 {
      if page?.state.species == s.species, page?.state.mode.keyboard == s.mode.keyboard {
        frame = page?.frame
      }
      if frame == nil { frame = portrait(s.species, registration: s.mode == OpeningRegistration) }
      if frame == nil {
        reset()
        return
      }
    }
    #if canImport(UIKit)
      let grove = false
    #else
      let grove =
        s.mode == OpeningCredits || s.mode == OpeningStudio
        || (s.mode == OpeningLogo && s.flash == 1)
        || (s.mode == OpeningMovie && (s.shot == FilmPool || s.shot == FilmAscent))
    #endif
    guard let notices = page?.notices ?? OpeningNotices() else {
      reset()
      return
    }
    page = OpeningPage(
      notices: notices,
      state: s, text: String(cString: line), letters: letters, frame: frame,
      backdrop: grove ? page?.backdrop ?? GroveBackdrop() : nil)
  }

  fileprivate func press(_ down: Bool) {
    held = down && page?.state.mode.speech == true && page?.state.ready == true
    if held { tap = true }
  }

  fileprivate func select(_ item: Int) {
    guard let s = page?.state, s.ready else { return }
    if s.mode == OpeningName {
      guard (0...34).contains(item), item >= 32 || item % 8 < Int(s.columns),
        pending.count < Int(s.limit), !pending.contains(32), !pending.contains(34)
      else { return }
    } else if s.mode == OpeningRegistration {
      guard pending.isEmpty, item == 0 else { return }
    } else if s.mode == OpeningMenu {
      guard s.menuLabels.indices.contains(item), pending.isEmpty else { return }
    } else if s.mode == OpeningOptions {
      guard (0...optionItems.count).contains(item), pending.count < 8,
        !pending.contains(optionItems.count)
      else { return }
    } else {
      guard pending.isEmpty, item == 0 || (item == 1 && s.mode != OpeningTitle) else { return }
    }
    pending.append(item)
    if pending.count == 1 { budget = 72 }
  }

  // 32 = SELECT (next page), 33 = B (erase), 34 = START then A on OK.
  // Re-read both coordinates after every pulse. Leaving the command column
  // can change the row too, and the last letter sends the cursor to OK.
  private func move(_ s: OpeningState, _ target: Int) -> Int32 {
    let from = Int(s.cursor)
    if s.mode == OpeningTitle { return 8 }
    if s.mode == OpeningOptions {
      if target == optionItems.count { return 2 }
      let item = optionItems[target]
      if from != item.row { return from < item.row ? 128 : 64 }
      if item.row == 5 { return item.value == 0 ? 32 : 16 }
      let current = s.value(item.row)
      if current == item.value { return 0 }
      return (current + 1) % optionChoices[item.row].count == item.value ? 16 : 32
    }
    if s.mode != OpeningName { return from == target ? 1 : (from < target ? 128 : 64) }
    if target == 32 { return 4 }
    if target == 33 { return 2 }
    if target == 34 { return from == 34 ? 1 : 8 }
    if from == target { return 1 }
    let x = target % 8
    if from >= 32 { return x < Int(s.columns) / 2 ? 16 : 32 }
    if from % 8 != x { return from % 8 < x ? 16 : 32 }
    let delta = target / 8 - from / 8
    return delta == 1 || delta == -3 || delta == 2 ? 128 : 64
  }

  fileprivate func buttons(manual: Int32) -> Int32 {
    guard manual == 0, let s = page?.state else {
      cancel()
      return manual
    }
    if s.mode.speech {
      defer { tap = false }
      return s.ready && (held || tap) ? 1 : 0
    }
    guard let target = pending.first else { return 0 }
    guard budget > 0 else {
      cancel()
      return 0
    }
    budget -= 1
    if release || !s.ready {
      release = false
      return 0
    }
    let pulse = move(s, target)
    guard s.held & pulse == 0 else { return 0 }
    release = true
    if pulse == 1 || pulse == 2 || pulse == 4 || s.mode == OpeningTitle
      || (s.mode == OpeningOptions && (pulse == 0 || pulse == 16 || pulse == 32))
    {
      pending.removeFirst()
      budget = 72
    }
    return pulse
  }

  #if canImport(UIKit)
    func input(_ pad: Pad) -> Pad {
      let manual = pad.keys | pad.taps | pad.digital
      let keys = buttons(manual: manual)
      var result = pad
      if manual == 0 { result.taps = keys }
      return result
    }
  #endif
}

// Drawing and hit testing share this layout. The sky extends underneath the
// hardware controls. Only the safe, hinge-free centre contains touch targets.
private struct OpeningLayout {
  let safe: CGRect
  let start: CGRect
  var boxes = [CGRect]()
  var band = CGRect.zero, grid = CGRect.zero
  /// Transparent touch targets follow the same 240 × 160 projection as
  /// the Metal pass. All selections still go through the game's own cursor.
  init(picture: CGRect, page: OpeningPage) {
    safe = picture
    start = picture
    let s = page.state
    let k = min(picture.width / 240, picture.height / 160)
    func box(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> CGRect {
      CGRect(
        x: picture.midX + (x - 120) * k, y: picture.midY + (y - 80) * k,
        width: w * k, height: h * k)
    }
    switch s.mode {
    case OpeningTitle:
      boxes = [picture]
    case OpeningMenu where s.cursor >= 0:
      var y: CGFloat = 0
      for i in s.menuLabels.indices {
        let height: CGFloat = i == 0 && s.saved ? 64 : 32
        boxes.append(box(8, y, 224, height))
        y += height
      }
    case OpeningBirch:
      if s.dialogue { boxes = [picture] }
    case OpeningTrainer, OpeningConfirm:
      let y: CGFloat = s.mode == OpeningConfirm ? 8 : 32
      boxes = [box(8, y, 78, 24), box(8, y + 24, 78, 24)]
    case OpeningName:
      // The alphabet is grouped in threes, with larger gaps after C and F.
      let edges: [CGFloat] =
        s.columns == 6
        ? [20, 54, 78, 102, 126, 150, 182]
        : [20, 44, 56, 78, 100, 112, 134, 156, 182]
      for i in 0..<32 {
        let column = i % 8
        boxes.append(
          column < Int(s.columns)
            ? box(edges[column], 80 + CGFloat(i / 8) * 16, edges[column + 1] - edges[column], 16)
            : .zero)
      }
      boxes += [box(183, 74, 49, 28), box(183, 102, 49, 24), box(183, 126, 49, 29)]
    default: break
    }
  }

  init(_ area: CGRect, _ page: OpeningPage) {
    let w = min(640, area.width - 8)
    let h = min(700, area.height - 6)
    safe = CGRect(x: area.midX - w / 2, y: area.midY - h / 2, width: w, height: h)
    let x = safe.minX
    let y = safe.maxY
    let mid = safe.midX
    var row = max(42, min(62, h * 0.155))
    if page.state.gift.0 != 0 { row = min(row, (h - 30) / 4, (h - 7) / 4.53) }
    let width = min(270, w * 0.75)
    start = CGRect(x: mid - width / 2, y: y - row - 21, width: width, height: row)
    let s = page.state
    switch s.mode {
    case OpeningTitle:
      boxes = [start]
    case OpeningRegistration:
      boxes = [safe]
    case OpeningMenu where s.cursor >= 0:
      let count = s.menuLabels.count
      boxes = (0..<count).map { i in
        let extra = s.saved && i == 0 ? max(23, row * 0.53) : 0
        let span = extra == 0 ? width : min(380, w)
        return CGRect(
          x: mid - span / 2, y: y - row * CGFloat(count - i) - 7 - extra,
          width: span, height: row + extra)
      }
    case OpeningOptions:
      let height = min(66, h / (h > 345 ? 8.2 : 7))
      grid = CGRect(x: x, y: y - height * 7, width: w, height: height * 7)
      let labels = min(w * 0.38, 178)
      for (index, choices) in optionChoices.enumerated() {
        let oy = grid.minY + CGFloat(index) * height
        let step = (w - labels) / CGFloat(choices.count)
        for j in choices.indices {
          let bx = x + labels + CGFloat(j) * step
          let side = min(54, step * 0.55)
          boxes.append(
            index == 5
              ? CGRect(x: j == 0 ? bx : bx + step - side, y: oy, width: side, height: height)
              : CGRect(x: bx, y: oy, width: step, height: height))
        }
      }
      boxes.append(CGRect(x: mid - width / 2, y: y - height, width: width, height: height))
    case OpeningBirch, OpeningTrainer, OpeningConfirm:
      let bh = max(64, min(h * 0.24, w * 0.255, 107))
      band = CGRect(x: x, y: y - bh, width: w, height: bh)
      if s.mode == OpeningBirch {
        if s.dialogue { boxes = [band] }
      } else {
        let bw = min(154, w * 0.39)
        let by = band.minY - 2 * row - max(2, (h - bh - 2 * row) * 0.36)
        boxes = (0..<2).map { i in
          CGRect(x: x + 3, y: by + row * CGFloat(i), width: bw, height: row)
        }
      }
    case OpeningName, OpeningTransfer:
      let gh = min(286, h * 0.67)
      grid = CGRect(x: x, y: y - gh - 4, width: w, height: gh)
      let cols = CGFloat(s.columns)
      let cw = w / cols
      let rh = gh / 5
      if s.mode == OpeningTransfer {
        band = CGRect(x: x, y: grid.midY - rh, width: w, height: 2 * rh)
        boxes = [band]
        break
      }
      for i in 0..<32 {
        boxes.append(
          i % 8 >= Int(cols)
            ? .zero
            : CGRect(
              x: x + CGFloat(i % 8) * cw, y: grid.minY + CGFloat(i / 8) * rh, width: cw, height: rh)
        )
      }
      for i in 0..<3 {
        boxes.append(CGRect(x: x + CGFloat(i) * w / 3, y: grid.maxY - rh, width: w / 3, height: rh))
      }
    default: break
    }
  }
}

private let ink = 0x101c31
private let paper = 0xfffae6
private let gold = 0xffd459
private let mint = 0x86ffe2
private func pigment(_ rgb: Int, _ a: CGFloat = 1) -> CGColor {
  CGColor(
    red: CGFloat(rgb >> 16) / 255, green: CGFloat(rgb >> 8 & 255) / 255,
    blue: CGFloat(rgb & 255) / 255, alpha: a)
}

private struct OpeningInk: OpeningFilm {
  let art: OpeningArt
  let c: CGContext
  let bounds: CGRect
  let layout: OpeningLayout
  let page: OpeningPage
  let time: CGFloat
  let pressed: Int?
  var s: OpeningState { page.state }
  var r: CGRect { layout.safe }

  func place(
    _ x: CGFloat, _ y: CGFloat, _ scale: CGFloat = 1, mirror: Bool = false,
    angle: CGFloat = 0, _ body: () -> Void
  ) {
    c.saveGState()
    c.translateBy(x: x, y: y)
    c.rotate(by: angle)
    c.scaleBy(x: mirror ? -scale : scale, y: scale)
    body()
    c.restoreGState()
  }

  func wash(_ color: Int, _ opacity: CGFloat = 1) {
    c.setFillColor(pigment(color, opacity))
    c.fill(bounds)
  }

  func blend(_ rect: CGRect, _ colors: [Int]) {
    let stops = colors.map { pigment($0) } as CFArray
    let g = CGGradient(colorsSpace: nil, colors: stops, locations: nil)!
    c.drawLinearGradient(
      g, start: CGPoint(x: rect.midX, y: rect.minY),
      end: CGPoint(x: rect.midX, y: rect.maxY),
      options: [.drawsAfterEndLocation, .drawsBeforeStartLocation])
  }

  func finish(_ color: Int, _ edge: CGFloat = 0, alpha: CGFloat = 1) {
    c.closePath()
    c.setFillColor(pigment(color, alpha))
    if edge > 0 {
      c.setLineWidth(edge)
      c.setStrokeColor(pigment(ink))
      c.drawPath(using: .fillStroke)
    } else {
      c.fillPath()
    }
  }

  func poly(_ color: Int, _ p: [CGFloat], _ edge: CGFloat = 0, alpha: CGFloat = 1) {
    c.move(to: CGPoint(x: p[0], y: p[1]))
    for i in stride(from: 2, to: p.count, by: 2) {
      c.addLine(to: CGPoint(x: p[i], y: p[i + 1]))
    }
    finish(color, edge, alpha: alpha)
  }

  // Quadratic pen strokes use alternating control points and endpoints.
  func curve(_ color: Int, _ p: [CGFloat], _ edge: CGFloat = 0, alpha: CGFloat = 1) {
    c.move(to: CGPoint(x: p[0], y: p[1]))
    for i in stride(from: 2, to: p.count, by: 4) {
      c.addQuadCurve(to: CGPoint(x: p[i + 2], y: p[i + 3]), control: CGPoint(x: p[i], y: p[i + 1]))
    }
    finish(color, edge, alpha: alpha)
  }

  func oval(
    _ color: Int, _ x: CGFloat, _ y: CGFloat, _ rx: CGFloat, _ ry: CGFloat,
    _ edge: CGFloat = 0, alpha: CGFloat = 1
  ) {
    c.addEllipse(in: CGRect(x: x - rx, y: y - ry, width: 2 * rx, height: 2 * ry))
    finish(color, edge, alpha: alpha)
  }

  func glint(_ x: CGFloat, _ y: CGFloat, _ d: CGFloat, _ color: Int = paper) {
    place(x, y, d) {
      poly(
        color, [0, -1, 0.14, -0.17, 0.72, 0, 0.14, 0.12, 0, 1, -0.12, 0.12, -0.72, 0, -0.12, -0.17])
    }
  }

  func lettering(
    _ value: String, _ box: CGRect, _ size: CGFloat, _ color: Int = paper,
    font: String = "AvenirNextCondensed-HeavyItalic", alignLeft: Bool = false,
    outline: CGFloat = 0, tracking: CGFloat = 0
  ) {
    guard !value.isEmpty, box.width > 0 else { return }
    let face = CTFontCreateWithName(font as CFString, size, nil)
    let attrs: [NSAttributedString.Key: Any] = [
      .init(kCTFontAttributeName as String): face,
      .init(kCTForegroundColorAttributeName as String): pigment(color),
      .init(kCTKernAttributeName as String): tracking,
    ]
    let line = CTLineCreateWithAttributedString(
      NSAttributedString(string: value, attributes: attrs))
    let width = CGFloat(CTLineGetTypographicBounds(line, nil, nil, nil))
    let fit = min(1, box.width / max(1, width))
    let x = alignLeft ? box.minX : box.midX - width * fit / 2
    place(x, box.midY + CTFontGetCapHeight(face) * 0.48) {
      c.scaleBy(x: fit, y: -1)
      c.textMatrix = .identity
      if outline > 0 {
        c.setTextDrawingMode(.stroke)
        c.setStrokeColor(pigment(ink))
        c.setLineWidth(outline)
        c.textPosition = CGPoint(x: 0, y: -outline * 0.3)
        CTLineDraw(line, c)
      }
      c.setTextDrawingMode(.fill)
      c.textPosition = .zero
      CTLineDraw(line, c)
    }
  }

  // Layered cloud banks, lit ridgelines and loose flecks of pollen.
  func sky(_ high: Bool) {
    let w = bounds.width
    let h = bounds.height
    let sun = CGPoint(x: r.midX - r.width * (high ? 0.18 : -0.15), y: r.minY + r.height * 0.33)
    blend(
      bounds,
      high
        ? [0x0b1938, 0x124472, 0x12a6a7, 0xffdd9b, 0x126e77]
        : [0x122646, 0x198a9b, 0x9bedcf, 0xffedaf, 0x358b7c])
    let radius = min(r.height * 0.32, r.width * 0.33)
    for i in [1.4, 1.18, 1.045, 1.0] as [CGFloat] {
      oval(0xfff8c8, sun.x, sun.y, radius * i, radius * i, alpha: i == 1 ? 0.86 : 0.13)
    }
    for i in 0..<16 {
      let a = CGFloat(i)
      let drift = (time * (i % 2 == 0 ? 4 : -6) + 8000 + 157 * a).truncatingRemainder(
        dividingBy: w + 500)
      let y = h * (0.045 + CGFloat((i * 7) % 16) * 0.034)
      place(drift - 250, y, 0.68 + 0.32 * cos(a), mirror: i % 2 == 0) {
        curve(
          0xf3fff4,
          [
            -196, 0, -132, -5, -71, -6, -45, -21, 7, -12, 21, -12, 38, -7,
            118, -7, 172, -4, 57, -2, 26, 0, 87, 0, 113, 3, -109, 3, -196, 0,
          ], alpha: 0.3)
        poly(paper, [-169, 7, -4, 4, 90, 5, -31, 7], alpha: 0.58)
      }
    }
    for i in 0..<3 {
      let colors = [0x6eb8b9, 0x257f88, 0x104658]
      let y = h * (0.57 + CGFloat(i) * 0.11)
      let dx = w / 28
      var ridge: [CGFloat] = [0, h]
      for j in 0...28 {
        let a = CGFloat(j + 7 * i)
        let v = sin(a * 0.59) * 0.052 + cos(a * 2.4) * 0.019
        ridge += [CGFloat(j) * dx, y + h * v]
      }
      ridge += [w, h]
      poly(colors[i], ridge)
      for j in 1...27 where ridge[2 * j + 1] > ridge[2 * j + 3] {
        let x = CGFloat(j) * dx
        let z = ridge[2 * j + 3]
        poly(
          mint,
          [
            x - dx, ridge[2 * j + 1], x, z, x - dx * 0.25, z + 6, x - 1, z + 4, x - dx * 0.7,
            z + 13,
          ], alpha: 0.34)
      }
      poly(0xb5efda, [0, y + 27, w * 0.74, y + 32, 0, y + 38], alpha: 0.52)
    }
    for i in 0..<70 {
      let a = CGFloat(i)
      let x = w * a / 69
      let y = h * (0.84 + 0.044 * sin(a * 0.3) + 0.042 * cos(a * 1.7))
      place(x, y, h / 450) {
        poly(
          0x0a3543,
          [
            0, -18, 9, 1, 5, 0, 14, 16, 8, 14, 21, 32, 16, 30, 25, 140,
            -21, 140, -16, 27, -21, 31, -8, 12, -14, 15, -5, 0, -8, 1,
          ])
      }
    }
    for i in 0..<42 {
      let k = CGFloat(i)
      let x = w * (0.5 + 0.49 * sin(k * 45.32)) + sin(time + k) * 6
      let y = h * (0.45 + 0.42 * cos(k * 5.5)) + 8 * cos(time * 0.7 + k)
      let d = (1.1 + sin(k * 1.6 + time * 1.9))
      if i % 5 == 0 { glint(x, y, d * 3) } else { oval(paper, x, y, d, d * 0.7, alpha: 0.8) }
    }
  }

  // The coils follow one arc. Each plate is painted in depth order, with
  // a moving highlight at the break between scales.
  func paint(_ cel: OpeningArt.Cel) {
    for stroke in art[cel] {
      let p = stroke.points
      let alpha = stroke.alpha ?? 1
      if stroke.mirror == true {
        c.saveGState()
        c.scaleBy(x: -1, y: 1)
      }
      switch stroke.kind {
      case .poly: poly(stroke.color, p, stroke.edge, alpha: alpha)
      case .curve: curve(stroke.color, p, stroke.edge, alpha: alpha)
      case .oval: oval(stroke.color, p[0], p[1], p[2], p[3], stroke.edge, alpha: alpha)
      }
      if stroke.mirror == true { c.restoreGState() }
    }
  }

  func titleCreature() {
    paint(.titleBody)
    for i in 0...15 {
      let u = CGFloat(i) / 15
      let a = 2.72 - 3.92 * u + 0.024 * sin(time * 0.9 + u * 5)
      let x = 26 + 124 * cos(a)
      let y = 119 + 86 * sin(a)
      let scale = 0.53 + 0.59 * u
      place(x, y, scale, angle: atan2(-86 * cos(a), 124 * sin(a))) {
        if i == 7 || i == 11 || i == 14 { paint(.titleFin) }
        paint(.titleScale)
      }
    }
    place(0, 0, 1, angle: 0.021 * sin(time)) {
      paint(.titleFace)
      glint(27, 59, 7 + 3 * sin(time * 2))
    }
  }

  func title() {
    sky(true)
    let logo = s.mode == OpeningTitle || s.mode == OpeningLogo
    let bottom =
      logo ? layout.start.minY : layout.boxes.first?.minY ?? r.maxY - min(124, r.height * 0.31)
    let space = bottom - r.minY
    let width = min(r.width * 0.92, space * 1.43)
    let scale = min(r.width / 369, space / 241)
    let reveal = CGFloat(s.light)
    let wide = bounds.width > bounds.height * 1.45
    let offset = wide && logo ? r.width * 0.32 : -r.width * 0.045
    if reveal > 0 {
      place(
        r.midX + offset + (1 - reveal) * r.width, r.minY + space * 0.094 + 3 * cos(time),
        scale, angle: -0.09
      ) { titleCreature() }
    }
    if logo || s.cursor < 0 {
      let size = width / 360
      let x = r.midX - (wide && logo ? r.width * 0.29 * reveal : 0)
      let y = bottom - 62 * size - 3
      place(x, y + (r.midY - y) * (1 - reveal), size, angle: -0.064) {
        if reveal > 0 {
          poly(
            ink, [-178, -16, 165, -24, 151, -17, 181, -19, 135, 28, -163, 35, -137, 26, -187, 30])
          poly(0x097569, [-174, 31, 147, 18, 122, 31, -156, 38])
        }
        lettering(
          page.notices.heading, CGRect(x: -132, y: -62, width: 264, height: 45), 53, gold,
          font: "AvenirNext-HeavyItalic", outline: 8, tracking: -2)
        if reveal > 0 {
          lettering(
            page.notices.title, CGRect(x: -148, y: -28, width: 296, height: 65), 61, paper,
            font: "AvenirNext-HeavyItalic", outline: 6, tracking: -1)
          lettering(
            page.notices.subtitle, CGRect(x: -80, y: 30, width: 160, height: 23), 18, mint,
            font: "AvenirNext-Bold", outline: 4, tracking: 5)
          glint(-145, -12, 12)
        }
      }
    }
    if logo {
      if s.mode == OpeningTitle && (s.ready || s.flash > 0) {
        ribbon(0, "PRESS START", selected: true)
        lettering(
          page.notices.footer, CGRect(x: r.minX, y: r.maxY - 20, width: r.width, height: 18),
          11, paper, font: "AvenirNext-DemiBold", outline: 2)
      }
    } else if s.cursor >= 0 {
      for (i, name) in s.menuLabels.enumerated() {
        if i == 0 && s.saved {
          let box = layout.boxes[0]
          let selected = s.cursor == 0
          let down = pressed == 0
          place(box.midX, box.midY + (down ? 2 : 0), down ? 0.97 : 1) {
            let card = box.offsetBy(dx: -box.midX, dy: -box.midY)
            brush(card, selected || down)
            let top = card.insetBy(dx: 26, dy: 0)
            let left = CGRect(
              x: top.minX, y: top.minY + 5, width: top.width * 0.58, height: top.height * 0.5)
            lettering(name.uppercased(), left, min(28, box.height * 0.36), paper, alignLeft: true)
            lettering(
              page.text,
              CGRect(x: left.maxX, y: left.minY, width: top.width * 0.42, height: left.height),
              min(19, box.height * 0.27), gold, font: "AvenirNext-Bold")
            lettering(
              page.records,
              CGRect(x: top.minX, y: left.maxY - 3, width: top.width, height: box.height * 0.3),
              min(15, box.height * 0.21), paper, font: "AvenirNext-DemiBold", alignLeft: true)
            if selected { glint(card.minX + 16, 0, 6, gold) }
          }
        } else {
          ribbon(i, name.uppercased(), selected: s.cursor == i)
        }
      }
    }
  }

  func ball(_ x: CGFloat, _ y: CGFloat, _ size: CGFloat) {
    place(x, y, size, angle: -0.24) {
      paint(.token)
    }
  }

  func companion() {
    place(0, 3 * sin(time * 2.2), 1, angle: 0.035 * cos(time * 1.9)) {
      paint(.companion)
      glint(36, -24, 6)
    }
  }

  // Portrait cels. All share a neck pivot, so a breath or a blink never
  // moves the contact between hair, face and hat.
  func guide(_ blink: Bool) {
    paint(.hostBody)
    place(0, 1.4 * sin(time * 1.8), angle: -0.04) {
      paint(blink ? .hostBlink : .hostFace)
    }
    place(-96, 182, angle: -0.08 + 0.032 * sin(time * 2.1)) {
      paint(.hostHand)
      if s.ball { ball(-22, -24, 1) }
      if s.lotad > 0 {
        place(-19, -43, CGFloat(s.lotad) * 0.90) { companion() }
      }
    }
  }

  func trainer(_ girl: Bool, _ blink: Bool) {
    paint(girl ? .explorerBBody : .explorerABody)
    place(0, 1.5 * sin(time * 1.9), angle: girl ? 0.046 : -0.034) {
      if girl {
        paint(blink ? .explorerBBlink : .explorerBFace)
      } else {
        paint(blink ? .explorerABlink : .explorerAFace)
      }
    }
  }

  func brush(_ rect: CGRect, _ active: Bool) {
    place(rect.minX, rect.minY) {
      let w = rect.width
      let h = rect.height
      let dark = active ? 0xa30f3d : 0x08172a
      let edge = min(16, w * 0.085)
      let path = CGMutablePath()
      path.move(to: CGPoint(x: edge, y: 6))
      path.addQuadCurve(to: CGPoint(x: w - 2, y: 2), control: CGPoint(x: w * 0.48, y: 4))
      path.addLine(to: CGPoint(x: w - edge, y: h * 0.45))
      path.addLine(to: CGPoint(x: w - 6, y: h * 0.37))
      path.addLine(to: CGPoint(x: w - edge * 1.3, y: h - 6))
      path.addQuadCurve(to: CGPoint(x: 1, y: h - 2), control: CGPoint(x: w * 0.33, y: h - 1))
      path.addLine(to: CGPoint(x: edge, y: h * 0.6))
      path.addLine(to: CGPoint(x: 5, y: h * 0.65))
      path.closeSubpath()
      place(0, 3) {
        c.addPath(path)
        finish(ink, alpha: 0.48)
      }
      c.saveGState()
      c.addPath(path)
      c.clip()
      blend(
        CGRect(x: 0, y: 0, width: w, height: h),
        active ? [0xff6740, 0xf02343, dark] : [0x164253, 0x0a2233, dark])
      c.restoreGState()
      poly(active ? gold : mint, [edge, 6, w * 0.82, 3, edge, 8], alpha: 0.72)
      for i in 0..<6 {
        let x = CGFloat(i % 3) * w * 0.13
        let y = h - CGFloat(i) * 0.9
        poly(i == 0 || i == 2 ? gold : dark, [x, y, w * 0.93, y - 6, x + 12, y - 1.8])
      }
    }
  }

  func ribbon(_ index: Int, _ title: String, selected: Bool) {
    let box = layout.boxes[index]
    let down = pressed == index
    place(box.midX, box.midY + (down ? 2 : 0), down ? 0.94 : 1) {
      let card = box.offsetBy(dx: -box.midX, dy: -box.midY)
      brush(card, selected || down)
      lettering(title, card.insetBy(dx: 22, dy: 0), min(28, box.height * 0.46))
      if selected {
        place(card.minX + 17 + 2 * sin(time * 4), 0) {
          poly(gold, [-7, -10, 6, 0, -8, 10, -3, 0], 1.2)
        }
        glint(card.maxX - 14, card.minY + 6, 6)
      }
    }
  }

  func dialogue() {
    let box = layout.band.offsetBy(dx: 0, dy: pressed == 0 && s.mode.speech ? 2 : 0)
    brush(box, false)
    let lh = (box.height - 16) / 2
    let font = min(22, max(15, box.width / 21), lh * 0.73)
    let lines = page.text.components(separatedBy: "\n")
    c.saveGState()
    c.clip(to: box.insetBy(dx: 16, dy: 7))
    for (i, line) in lines.enumerated() {
      let y = box.minY + 8 + lh * (CGFloat(i) - CGFloat(s.scroll))
      lettering(
        line, CGRect(x: box.minX + 24, y: y, width: box.width - 49, height: lh),
        font, paper, font: "AvenirNext-DemiBold", alignLeft: true)
    }
    c.restoreGState()
    if s.waiting {
      place(box.maxX - 27, box.maxY - 21 + 2 * cos(time * 5)) {
        poly(gold, [-7, -4, 0, -1, 7, -4, 0, 5])
      }
    }
    if s.mode == OpeningTrainer || s.mode == OpeningConfirm {
      let trainer = s.mode == OpeningTrainer
      ribbon(0, trainer ? "BOY" : "YES", selected: s.cursor == 0)
      ribbon(1, trainer ? "GIRL" : "NO", selected: s.cursor == 1)
    }
  }

  func stage() {
    sky(false)
    let h = layout.band.minY - r.minY
    let adult = s.actor == 1
    let scale = min((h + 19) / 219, r.width / (adult ? 312 : 267))
    let delta = adult ? 0.043 : 0.188 * CGFloat(s.shift)
    let x = r.midX + r.width * delta
    let y = r.minY + max(3, (h - 212 * scale) * 0.68)
    let blink = time > 0 && time.truncatingRemainder(dividingBy: 4.35) < 0.12
    if s.actor != 0 {
      c.saveGState()
      c.setAlpha(CGFloat(s.light))
      c.beginTransparencyLayer(auxiliaryInfo: nil)
      let collapse = CGFloat(s.shrink)
      place(x, y + h * collapse * 0.58, scale * (1 - 0.66 * collapse)) {
        if adult { guide(blink) } else { trainer(s.actor == 3, blink) }
      }
      c.endTransparencyLayer()
      c.restoreGState()
      // The foreground boughs crop the portrait even while the text frame
      // is absent. Keep the painted edges clear of the two lines of type.
      let base = min(y + 237 * scale, layout.band.minY + 10)
      let w = bounds.width
      curve(
        0x0a3543,
        [
          0, base - 12, w * 0.29, base + 4, w * 0.62, base - 3,
          w * 0.84, base - 5, w, base - 26, w, bounds.height, w, bounds.height,
          0, bounds.height, 0, bounds.height,
        ])
      for side in [-1, 1] {
        place(x + CGFloat(side) * scale * 108, base, scale * 0.69, mirror: side < 0) {
          curve(
            0x0a3543,
            [
              21, 9, -26, -1, -39, -22, -13, -19, 4, -7,
              -18, -30, -7, -46, 8, -34, 11, -12,
              21, -42, 44, -41, 44, -21, 23, -12, 37, -20, 60, -13, 50, 1, 21, 9,
            ])
          poly(0x297169, [5, 2, -28, -17, -1, -7])
          poly(0x297169, [17, -4, 39, -36, 31, -16])
        }
      }
    } else {
      // The cartridge opens on an empty, slowly brightening spotlight.
      let u = CGFloat(0.5 + 0.5 * sin(time * 1.5))
      for i in 0..<3 {
        let a = CGFloat(i)
        oval(
          paper, r.midX, r.midY + h * 0.24, (0.33 - a * 0.04) * r.width, 9 - 2 * a,
          alpha: 0.14 + u * 0.12)
      }
    }
    if s.flash > 0 {
      let d = CGFloat(s.flash)
      for i in 0..<13 {
        place(x - 115 * scale, y + 150 * scale, scale * d, angle: CGFloat(i) * 0.483 + time * 1.8) {
          poly(gold, [3, 0, 40, -3, 115 + 23 * sin(CGFloat(i)), 0, 53, 4], alpha: 0.94)
        }
      }
      wash(paper, d * 0.68)
    }
    if s.dialogue { dialogue() }
  }

  func pc(_ x: CGFloat, _ y: CGFloat, _ side: CGFloat) {
    place(x, y, side / 64, angle: -0.07) {
      poly(paper, [-22, 11, 19, 11, 23, 20, 22, 23, -21, 23, -24, 20], 2)
      poly(0xed494c, [-21, -15, -19, -20, 18, -20, 21, -16, 21, 11, -21, 11], 2)
      poly(paper, [-21, -15, -19, -20, 17, -20, 17, 8, -21, 8], 1.6)
      poly(ink, [-18, -16, 14, -16, 14, 5, -18, 5])
      poly(0x177f84, [-16, -14, 12, -14, 12, 3, -16, 3])
      poly(mint, [-16, -14, 5, -14, -16, -4], alpha: 0.36)
      poly(mint, [-11, -11, -3, -6, -11, -1, -11, -4, -7, -6, -11, -8])
      poly(mint, [0, -3, 6, -3, 6, -1, 0, -1])
      poly(ink, [-17, 15, 7, 15, 7, 18, -17, 18])
      oval(0xef3949, 15, 16, 2, 2, 1)
    }
  }

  func portrait(_ x: CGFloat, _ y: CGFloat, _ side: CGFloat) {
    guard let image = page.frame else { return }
    place(x, y) {
      c.scaleBy(x: 1, y: -1)
      c.interpolationQuality = image.width <= 64 ? .none : .high
      c.draw(image, in: CGRect(x: -side / 2, y: -side / 2, width: side, height: side))
    }
  }

  private func keyboardPortrait(_ mx: CGFloat, _ my: CGFloat, _ d: CGFloat) {
    oval(gold, mx, my, d * 0.52, d * 0.52, 2.5)
    oval(mint, mx, my, d * 0.48, d * 0.48, 1.8)
    c.saveGState()
    c.addEllipse(in: CGRect(x: mx - d * 0.47, y: my - d * 0.47, width: d * 0.94, height: d * 0.94))
    c.clip()
    if s.species != 0 {
      portrait(mx, my + d * 0.02, d * 0.95)
    } else if s.limit == 8 || s.limit == 15 {
      pc(mx, my, d)
    } else {
      place(mx, my - d * 0.45, d / 143) {
        trainer(s.girl, time > 0 && time.truncatingRemainder(dividingBy: 4.35) < 0.12)
      }
    }
    c.restoreGState()
    glint(mx - d * 0.39, my - d * 0.31, 7)
  }

  func keyboard() {
    sky(false)
    let grid = layout.grid
    let gap = grid.minY - r.minY
    let bh = min(112, gap * 0.77)
    let band = CGRect(x: r.minX, y: grid.minY - bh - 4, width: r.width, height: bh)
    let size = min(1.1, gap / 112, r.width / 310)
    brush(band, false)
    let d = min(bh * 0.84, r.width * 0.19)
    let mx = band.minX + d * 0.62
    let my = band.midY
    keyboardPortrait(mx, my, d)
    let x = mx + d * 0.56
    let dx = (band.maxX - x - 22) / CGFloat(s.limit)
    let label = CGRect(
      x: x + 9, y: band.minY - 11 * size,
      width: min((s.limit == 7 ? 145 : 250) * size, band.maxX - x - 23), height: 32 * size)
    poly(
      gold,
      [
        label.minX, label.minY, label.maxX, label.minY - 2, label.maxX - 10, label.maxY - 3,
        label.minX - 8, label.maxY,
      ])
    let title = (s.limit == 8 ? decoded(s.subject) + "    /    " : "") + page.keyboardTitle
    lettering(title, label.insetBy(dx: 10, dy: 0), 19 * size, ink)
    if s.species != 0 && s.gender != 255 && ![29, 32].contains(s.species) {
      let gender = s.gender == 0 ? "♂" : "♀"
      let size = min(22, d * 0.32)
      let p = CGRect(x: mx + d * 0.21, y: my + d * 0.15, width: size, height: size)
      oval(paper, p.midX, p.midY, size * 0.58, size * 0.58, 1.5)
      lettering(gender, p, size * 0.9, s.gender == 0 ? 0x1b5989 : 0xc01752, font: "AppleSymbols")
    }
    let transfer = s.mode == OpeningTransfer
    let letters = Array(transfer ? decoded(s.nickname) : page.text)
    for i in 0..<Int(s.limit) {
      let b = CGRect(
        x: x + dx * CGFloat(i), y: band.minY + band.height * 0.26, width: dx,
        height: band.height * 0.48)
      let y = b.maxY
      let focused = i == letters.count && !transfer
      poly(
        focused ? gold : mint,
        [b.minX + 3, y, b.maxX - 2, y - 1, b.maxX - 5, y + 2, b.minX + 2, y + 2],
        alpha: focused ? 1 : 0.55)
      if i < letters.count {
        lettering(
          letters[i] == " " ? "␣" : String(letters[i]), b, min(31, band.height * 0.44, dx * 0.98),
          paper, font: "AvenirNext-Bold")
      } else if focused {
        let h = b.height * 0.32
        poly(
          gold,
          [
            b.midX - 1, b.midY - h, b.midX + 2, b.midY - h, b.midX + 1, b.midY + h, b.midX - 2,
            b.midY + h,
          ],
          alpha: 0.72 + 0.26 * cos(time * 5))
      }
    }
    if transfer {
      let side = grid.height * 0.34
      let x = grid.midX
      let y = grid.minY + side * 0.49
      oval(gold, x, y, side * 0.44, side * 0.44, 2)
      pc(x, y, side)
      for sign: CGFloat in [-1, 1] {
        for i in 0..<3 {
          let d = CGFloat(i)
          place(x + sign * (side * 0.6 + d * 17), y, mirror: sign > 0) {
            poly(
              mint, [-6, -8, 2, -8, 9, 0, 2, 8, -6, 8, 0, 0], 1.2,
              alpha: 0.72 + 0.27 * sin(time * 5 + d))
          }
        }
      }
      dialogue()
      return
    }
    let labels = ["lower", "123", "UPPER"]
    for (i, box) in layout.boxes.enumerated() where !box.isEmpty {
      let selected = s.cursor == i
      let down = pressed == i
      let text = i < 32 ? page.letters[i] : [labels[Int(s.page)], "BACK", "OK"][i - 32]
      let w = box.width
      let h = box.height
      let turn = i < 32 ? CGFloat(s.turn) : 0
      place(box.midX, box.midY + (down ? 2 : 0) + 5 * turn, down ? 0.91 : 1) {
        c.scaleBy(x: 1, y: 1 - 0.87 * turn)
        let face = CGRect(x: -w / 2 + 1, y: -h / 2 + 1, width: w - 2, height: h - 4)
        let key = CGPath(roundedRect: face, cornerWidth: 7, cornerHeight: 7, transform: nil)
        place(0, 2.4) {
          c.addPath(key)
          finish(0x072638)
        }
        let hot = down || selected
        c.addPath(key)
        finish(hot ? 0xf33545 : (i < 32 ? paper : (i == 34 ? 0x087666 : 0x14334a)), 1.5)
        let color = hot || i >= 32 ? paper : ink
        if text == " " {
          poly(color, [-8, -2, -6, -2, -6, 2, 6, 2, 6, -2, 8, -2, 8, 4, -8, 4], alpha: 0.61)
        } else {
          lettering(
            text, face.insetBy(dx: 3, dy: 0), min(i < 32 ? 24 : 20, h * 0.56), color,
            font: i >= 32
              ? "AvenirNextCondensed-HeavyItalic"
              : (s.page == 2 && i >= 24 ? "Georgia-Bold" : "AvenirNext-Bold"))
        }
        if hot { glint(face.maxX - 5, face.minY + 6, 5, gold) }
      }
    }
  }

  func registration() {
    sky(true)
    wash(ink, 0.51)
    let w = r.width
    let h = r.height
    let head = min(72, h * 0.15)
    let foot = min(188, h * 0.39)
    let body = min(h - head - foot, w * 0.49)
    let top = r.midY - (head + foot + body) * 0.5
    let mid = top + head + body * 0.5
    let diameter = min(body * 0.96, w * 0.4)
    let x = r.minX + 0.22 * w
    // Progress comes from the returning OBJ. Only the shimmer uses wall time.
    let t = CGFloat(s.exitProgress)
    let lift = time == 0 ? 0 : t * t * (3 - 2 * t)
    let slide = min(1, 1.5 * lift)
    let fade = min(1, 1.67 * t)
    let alpha = 1 - fade * fade * (3 - 2 * fade)
    c.saveGState()
    c.setAlpha(alpha)
    let mast = CGRect(x: r.minX, y: top, width: w, height: head)
    place(-slide * w * 0.14, 0) {
      brush(mast, true)
      lettering(page.notices.registration, mast.insetBy(dx: 28, dy: 0), min(30, head * 0.43), paper)
      glint(mast.maxX - 20, mast.minY + 5, 8)
    }

    let left = r.minX + w * 0.44
    let right = r.maxX - 13
    let span = right - left
    place(slide * w * 0.17, 0) {
      let label = CGRect(
        x: left, y: mid - body * 0.43, width: min(124, span * 0.48),
        height: body * 0.18)
      poly(
        gold,
        [
          left, label.minY, label.maxX + 3, label.minY - 2,
          label.maxX - 4, label.maxY, left - 4, label.maxY + 1,
        ])
      lettering(s.numberText, label, min(26, label.height * 0.78), ink, tracking: 1)
      let title = CGRect(x: left, y: mid - body * 0.24, width: span, height: body * 0.32)
      lettering(
        decoded(s.subject), title, min(64, title.height * 0.88), paper,
        alignLeft: true, outline: 3)
      let sub = CGRect(x: left, y: mid + body * 0.08, width: span, height: body * 0.16)
      lettering(page.categoryText, sub, min(26, sub.height * 0.88), mint, alignLeft: true)
      let row = CGRect(x: left, y: mid + body * 0.25, width: span, height: body * 0.18)
      lettering(
        s.heightText + "    " + s.weightText, row, min(21, row.height * 0.8),
        paper, font: "AvenirNext-DemiBold", alignLeft: true)
    }

    let entry = CGRect(x: r.minX, y: mid + body * 0.5, width: w, height: foot)
    place(0, slide * foot * 0.18 + (pressed == 0 ? 2 : 0)) {
      brush(entry, false)
      let lineHeight = (foot - 22) * 0.25
      let size = min(23, w * 0.047, lineHeight * 0.76)
      for (i, line) in page.text.components(separatedBy: "\n").enumerated() {
        let row = CGRect(
          x: entry.minX + 23, y: entry.minY + 9 + lineHeight * CGFloat(i),
          width: w - 55, height: lineHeight)
        lettering(line, row, size, paper, font: "AvenirNext-DemiBold", alignLeft: true)
      }
      if s.ready {
        place(entry.maxX - 25, entry.maxY - 22 + 2 * cos(time * 5)) {
          poly(gold, [-7, -4, 0, -1, 7, -4, 0, 5])
        }
      }
    }
    c.restoreGState()
    let cx = x + lift * (r.midX - x)
    let cy = mid + lift * (r.midY - mid)
    let radius = diameter * (0.48 - 0.1 * lift)
    oval(ink, cx, cy + 3, radius, radius)
    oval(mint, cx, cy, radius, radius, 2)
    oval(paper, cx, cy, radius * 0.91, radius * 0.91, 1)
    place(cx, cy, radius, angle: -0.28) {
      poly(0xddd6b5, [-0.9, -0.05, 0.9, -0.05, 0.9, 0.05, -0.9, 0.05])
      oval(0xddd6b5, 0, 0, 0.31, 0.31)
      oval(paper, 0, 0, 0.22, 0.22)
    }
    portrait(cx, cy, 2.1 * radius)
    glint(cx + radius * 0.74, cy - radius * 0.61, 7 + 2 * sin(time * 4))
    glint(cx - radius * 0.78, cy + radius * 0.57, 5, gold)
  }

  func options() {
    sky(true)
    wash(ink, 0.7)
    let grid = layout.grid
    let height = grid.height / 7
    let left = layout.boxes[0].minX - grid.minX
    let header = CGRect(x: grid.minX, y: r.minY, width: r.width, height: grid.minY - r.minY)
    if header.height > 28 {
      lettering(
        page.notices.optionHeading, header, min(38, header.height * 0.57), paper, outline: 3,
        tracking: 1)
    }
    let size = min(height * 0.41, 20)
    for (i, name) in page.notices.optionNames.enumerated() {
      let oy = grid.minY + CGFloat(i) * height
      let area = CGRect(x: grid.minX, y: oy, width: left, height: height)
      if s.cursor == i {
        brush(area, false)
        glint(area.minX + 12, area.midY, 4, gold)
      }
      lettering(
        name.uppercased(), area.insetBy(dx: 17, dy: 0), size, s.cursor == i ? gold : paper,
        alignLeft: true)
    }
    for (i, item) in optionItems.enumerated() {
      let box = layout.boxes[i]
      let hot = s.value(item.row) == item.value && item.row != 5
      let down = pressed == i
      let label = optionChoices[item.row][item.value].uppercased()
      let text = item.row == 5 ? (item.value == 0 ? "‹" : "›") : label
      if hot || down { brush(box, s.cursor == item.row || down) }
      lettering(
        text, box.insetBy(dx: 8, dy: 0), item.row == 5 ? size * 1.5 : size,
        hot || down ? paper : mint)
    }
    let before = layout.boxes[12]
    let after = layout.boxes[13]
    let width = after.minX - before.maxX
    let side = min(44, width * 0.39, height - 5)
    if let image = page.frame {
      place(before.maxX + side / 2, before.midY) {
        c.interpolationQuality = .none
        c.scaleBy(x: 1, y: -1)
        c.draw(image, in: CGRect(x: -side / 2, y: -side / 2, width: side, height: side))
      }
    }
    lettering(
      "TYPE \(s.value(5)+1)",
      CGRect(x: before.maxX + side + 2, y: before.minY, width: width - side - 2, height: height),
      size, gold)
    ribbon(optionItems.count, "CANCEL", selected: s.cursor == 6)
  }

  // Carry a single detail through the dark between scenes. The cartridge
  // controls the fade and scale. Only the reflected highlight drifts freely.
  private func transition() {
    blend(bounds, [0x010712, 0x0b2031, 0x010712])
    let angle = time == 0 ? 0 : CGFloat(s.bootFrame % 120) * .pi / 60
    let scale = min(r.width, r.height) / 390
    let exit = CGFloat(s.exitProgress)
    place(r.midX, r.midY, scale) {
      switch s.transition {
      case ToBirch:
        place(0, 2 * sin(angle), CGFloat(s.light), angle: 0.12 * sin(angle)) {
          ball(0, 0, 1.25)
          glint(-9 + 5 * cos(angle), -10, 4)
        }
      case NameRaterTag:
        place(0, 3 * sin(angle), angle: 0.04 * cos(angle)) {
          poly(gold, [-109, -25, 88, -27, 112, 0, 89, 27, -111, 24])
          oval(ink, 92, 0, 5, 5)
          lettering(decoded(s.nickname), CGRect(x: -102, y: -21, width: 183, height: 42), 28, ink)
          glint(92 + 5 * cos(angle), -6, 4)
        }
      case ToKeyboard, FromKeyboard:
        place(0, 0, CGFloat(s.light), angle: 0.04 * sin(angle)) {
          keyboardPortrait(0, 0, 62)
        }
      case ToMovingVan:
        let shrink = CGFloat(s.shrink)
        place(0, 16 * shrink + 6 * exit, 1 - 0.5 * shrink - 0.3 * exit) {
          keyboardPortrait(0, 0, 70)
          glint(33 * cos(angle), 33 * sin(angle), 5)
        }
      case FromClock:
        place(0, 0, 1 - 0.65 * exit) {
          oval(gold, 0, 0, 30, 30)
          oval(ink, 0, 0, 28, 28)
          for i in 0..<12 {
            place(0, 0, angle: CGFloat(i) * .pi / 6) { oval(mint, 0, -24, 1, 1) }
          }
          let minutes = CGFloat(s.hours * 60 + s.minutes)
          place(0, 0, angle: minutes * .pi / 360) { poly(gold, [-2, 1, 0, -15, 2, 1]) }
          place(0, 0, angle: minutes * .pi / 30) { poly(paper, [-1.6, 1, 0, -22, 1.6, 1]) }
          oval(paper, 0, 0, 2, 2)
          glint(29 * cos(angle), 29 * sin(angle), 5)
        }
      default: break
      }
    }
  }

  func draw() {
    c.saveGState()
    c.setLineJoin(.round)
    switch s.mode {
    case OpeningTransition: transition()
    case OpeningMovie:
      OpeningInk(
        art: art, c: c, bounds: bounds, layout: layout, page: page,
        time: time == 0 ? 0 : CGFloat(s.bootFrame) / 60, pressed: nil
      ).film()
    case OpeningCredits, OpeningStudio: grove()
    case OpeningLogo where s.flash == 1: grove()
    case OpeningLogo, OpeningTitle, OpeningMenu:
      title()
      if s.flash > 0 {
        // Keep the title ink visible under the paper between tasks.
        let maximum: CGFloat = s.mode == OpeningLogo ? 1 : 0.86
        wash(paper, min(maximum, CGFloat(s.flash)))
      }
    case OpeningName, OpeningTransfer: keyboard()
    case OpeningRegistration: registration()
    case OpeningOptions: options()
    default: stage()
    }
    if page.leavingSave, let card = layout.boxes.first {
      // Finish the selected card's brushstroke while the world loads.
      // Follow the cartridge fade first, then leave just the moving glint.
      let fade = 1 - CGFloat(s.opacity)
      let settle = min(1, CGFloat(page.loadTicks) / 40)
      wash(0x010712, fade * (0.6 + 0.3 * settle * settle))
      let sweep = time == 0 ? 0 : 0.32 * fade + 0.68 * settle
      let x = card.minX + 16 + (card.width - 32) * sweep
      let y = card.midY + (card.height * 0.42 - 5 * sweep) * min(1, 6 * sweep)
      let size = 5 + 5 * sin(.pi * sweep)
      glint(x, y, size, gold)
      glint(x, y, size * 0.54)
    } else if s.opacity < 1 {
      wash(0x010712, 1 - CGFloat(s.opacity))
    }
    c.restoreGState()
  }
}

// A single pool from the first sheet of paper to the studio ripple. Local
// coordinates keep the leaf tip, the falling drop and its reflection together
// when the sky and water extend beyond the safe area.
private extension OpeningInk {
  func grove() {
    let frame = CGFloat(s.bootFrame)
    let t = time == 0 ? 0 : frame / 60  // freeze decorative movement with Reduce Motion
    let credits = s.mode == OpeningCredits
    let unit = min(r.width / 360, r.height / 324)
    guard unit > 0 else { return }
    let dawn = min(1, max(0, (frame - 192) / 34))
    let width = max(r.midX, bounds.maxX - r.midX) / unit
    if let backdrop = page.backdrop {
      let pixels = c.convertToDeviceSpace(bounds).size
      if backdrop.layer?.size != bounds.size || backdrop.safe != r || backdrop.pixels != pixels {
        backdrop.safe = r
        backdrop.pixels = pixels
        backdrop.layer = nil
        if let drawing = CGLayer(c, size: bounds.size, auxiliaryInfo: nil),
          let layer = drawing.context
        {
          layer.setLineJoin(.round)
          OpeningInk(
            art: art, c: layer, bounds: bounds, layout: layout, page: page, time: 0, pressed: nil
          )
            .canopy(width, unit)
          backdrop.layer = drawing
        }
      }
    }
    if let layer = page.backdrop?.layer {
      c.draw(layer, in: bounds)
    } else {
      canopy(width, unit)
    }
    place(r.midX, r.midY, unit) {
      reflections(t, dawn)
      place(-203, -124, 0.97, angle: 0.20 + 0.035 * sin(t)) {
        frond(0x07303b, 0x128166)
      }
      dew(-107, -112, 4.6, t)
      dew(107, -127, 3, t)
      dew(116, -131, 1.6, t)
      for i in 0..<42 {
        let k = CGFloat(i)
        let x = width * sin(k * 32.1) + 5 * sin(t + k)
        let y = 157 * cos(k * 7.14) + 5 * sin(t * 0.63 + k)
        if abs(x) < 136 && abs(y) < 68 { continue }
        let d = 1.1 + sin(k + t * 2.2)
        if i % 7 == 0 { glint(x, y, d * 3, gold) } else { oval(0xffeb9a, x, y, d, d, alpha: 0.73) }
      }
      if s.mode == OpeningStudio { studioMark(t) }
    }
    if s.mode == OpeningLogo {
      wash(paper, 0.90)
    } else if credits && frame < 32 {
      // Start on warm stock, with the canopy just visible.
      wash(paper, 0.92 * (1 - CGFloat(s.light)))
    } else if frame > 154 && dawn < 1 {
      wash(0x071825, (1 - CGFloat(s.light)) * (1 - dawn) * 0.85)
    }
    if credits && s.light > 0 {
      place(r.midX, r.midY, unit) { copyright(t) }
    }
    if s.mode == OpeningStudio && s.flash > 0 { wash(paper, CGFloat(s.flash)) }
  }

  func canopy(_ width: CGFloat, _ unit: CGFloat) {
    place(r.midX, r.midY, unit) {
      let sky = CGRect(x: -width, y: -205, width: width * 2, height: 292)
      blend(sky, [0x184658, 0x28766e, 0x0d2b3a, 0x102636, 0x1d685e])
      // Backlight through a gap in the canopy.
      let sun = CGPoint(x: -41, y: -141)
      let colors =
        [pigment(0xffec94, 0.96), pigment(0xffc666, 0.52), pigment(0xffdf87, 0)] as CFArray
      c.drawRadialGradient(
        CGGradient(colorsSpace: nil, colors: colors, locations: nil)!, startCenter: sun,
        startRadius: 2, endCenter: sun, endRadius: 137, options: .drawsBeforeStartLocation)
      oval(0xfff4b2, sun.x, sun.y, 34, 34, alpha: 0.75)
      for i in 0..<3 {
        let side = CGFloat(i)
        let x = -75 + side * 38
        poly(paper, [x, -154, x + 12, -154, x + 160, 88, x + 110, 88], alpha: 0.064)
      }
      // Receding banks leave a dark, quiet band behind the lettering.
      for i in 0..<3 {
        let level = CGFloat(i)
        let y = 38 + 20 * level
        let color = [0x18494d, 0x123d47, 0x0a313c][i]
        let count = Int(ceil(width / 42)) + 1
        for j in -count...count {
          let x = CGFloat(j) * 42 + 12 * level
          let h = min(130, abs(x) * 0.39) + 16 * sin(CGFloat(j) * 3.3 + level)
          let rise = 16 + abs(h) * (1 - 0.28 * level)
          oval(color, x, y, 51, rise)
          for n in 0..<5 {
            let k = CGFloat(n)
            let top = y - rise + 6 * cos(k * 5.2 + x) + abs(k - 2) * 3
            let tip = x + (k - 2) * 14
            poly(
              color,
              [
                tip - 10, top + 18, tip - 3, top + 3, tip - 6, top + 4, tip, top - 13, tip + 9,
                top + 9, tip + 6, top + 8, tip + 12, top + 19,
              ])
          }
        }
      }
      c.saveGState()
      c.clip(to: CGRect(x: -width, y: 77, width: 2 * width, height: bounds.height / unit))
      blend(
        CGRect(x: -width, y: 77, width: 2 * width, height: 124),
        [0x176764, 0x0c424b, 0x08253a, ink])
      c.restoreGState()
      for side in [-1, 1] as [CGFloat] {
        place(0, 0, mirror: side < 0) {
          banks(width, side)
        }
      }
      // The leading edge follows the path of the droplet above the seal.
      curve(0x06343f, [-2, -61, 61, -188, 226, -175, 211, -65, 76, -68, 23, -79, -2, -61], 2)
      curve(0x0e8265, [-2, -61, 67, -186, 222, -174, 139, -127, 99, -109, 36, -84, -2, -61])
      curve(0x7bcb66, [-2, -61, 70, -186, 220, -174, 76, -172, -2, -61])
      curve(0x195950, [4, -61, 86, -110, 215, -159, 189, -92, 109, -76, 64, -85, 4, -61])
      for i in 0..<5 {
        let j = CGFloat(i)
        let x = 32 + 28 * j
        let y = -81 - 13 * j
        curve(0x59c17a, [x, y, x + 10, y - 17, x + 34, y - 22, x + 12, y - 13, x, y], alpha: 0.6)
        curve(0x108065, [x, y + 7, x + 42, y + 11, x + 53, y + 1, x + 36, y + 16, x, y + 7])
      }
      curve(0xc9e879, [0, -63, 74, -112, 220, -162, 65, -102, 0, -63])
    }
  }

  func banks(_ width: CGFloat, _ side: CGFloat) {
    // Root the fronds outside the centre, even when the viewport is wide.
    let edge = width + 300
    let near = 240 + 18 * side
    let drift = 0.035 * side
    curve(
      0x092c37,
      [
        near, 86, near + 54, 16, near - 12, -156, near + 53, -181, near + 83, -330,
        edge, -420, edge, 148, near + 96, 92, near, 86,
      ])
    curve(
      0x081f2e,
      [
        near + 30, 64, near + 76, -5, near + 16, -128,
        near + 94, -81, near + 60, 36, near + 45, 53, near + 30, 64,
      ])
    curve(0x1c5b50, [near, -78, near + 42, -7, near + 8, 61, near + 27, -2, near, -78])
    curve(
      0x0b2e38,
      [
        85, -200, 198, -166, near + 76, -318, near + 94, -236, near + 52, -87,
        198, -156, 85, -200,
      ])
    place(151, -180, 0.96, angle: 2.88 + drift) { frond(0x123b3e, 0x297454) }
    place(near + 37, -156, 1.43, angle: 2.06 + drift) { frond(0x082e38, 0x105649) }
    place(near + 101, -66, 1.14, angle: 2.44 - drift) { frond(0x0a3236, 0x146353) }
    place(near + 182, -149, 1.55, angle: 2.90 + drift) { frond(0x102738, 0x154944) }
    // Deep shadows anchor the bottom corners and catch the gold waterline.
    curve(
      0x071f30,
      [
        59, 210, near, 185, near + 59, 19, edge, -310, edge, 84,
        edge, 400, -10, 480, 50, 280, 59, 210,
      ])
    curve(
      0x092838,
      [
        near + 60, 45, near + 180, 16, edge, -101, edge, 10, edge, 30,
        near + 147, 24, near + 60, 45,
      ])
    place(near + 118, 77, 1.33, angle: -2.41 - drift) { frond(0x071f30, 0x115049) }
    place(near + 41, 93, 0.89, angle: -2.69 + drift) { frond(0x092a39, 0x247762) }
    place(near + 37, 198, 1.32, angle: -2.3 + drift) { frond(0x082236, 0x0a5551) }
    place(207, 209, 1.1, angle: -2.48 + drift + 0.17 * side) { frond(0x071f30, 0x0f594e) }
    place(161, 186, 0.85, angle: -2.89 - drift - 0.13 * side) { frond(0x0a3640, 0x218066) }
  }

  func frond(_ shade: Int, _ face: Int) {
    guard c.boundingBoxOfClipPath.intersects(CGRect(x: -10, y: -74, width: 196, height: 150)) else {
      return
    }
    curve(shade, [0, 0, 60, -11, 133, 12, 58, -5, 0, 4])
    for i in 0..<9 {
      let a = CGFloat(i / 2)
      let x = 18 + 23 * a + CGFloat(i % 2) * 8
      let angle = (i % 2 == 0 ? -1 : 1) * (1.15 - a * 0.22)
      place(x, x * x * 0.0014 - 0.1 * x, 1.08 - 0.086 * a, angle: angle) {
        curve(shade, [-3, 0, 13, -24, 59, -8, 37, 17, -3, 0], 1.4)
        curve(face, [0, 0, 13, -23, 59, -8, 30, -9, 0, 0])
        curve(0x96e491, [4, -2, 23, -14, 53, -9, 27, -11, 4, -2], alpha: 0.48)
        poly(mint, [12, -1, 47, -7, 18, -1], alpha: 0.37)
      }
    }
  }

  func reflections(_ t: CGFloat, _ dawn: CGFloat) {
    c.saveGState()
    // Keep the reflected streaks in the opening between the near fronds.
    c.addLines(between: [
      CGPoint(x: -137, y: 77), CGPoint(x: 112, y: 77),
      CGPoint(x: 80, y: 121), CGPoint(x: 22, y: 196),
      CGPoint(x: -32, y: 196), CGPoint(x: -71, y: 126),
    ])
    c.clip()
    for i in 0..<44 {
      let k = CGFloat(i)
      let y = 77 + k * 2.6
      let x = -49 + sin(k * 13.2 + t * 0.8) * (12 + k)
      let w = 13 + 11 * cos(k * 2.4 + t) + k * 0.37
      poly(
        0xffdc85, [x - w, y, x + w, y - 1, x + w * 0.6, y + 0.8, x - w * 0.7, y + 1.2],
        alpha: (1 - k / 44) * (0.26 + dawn * 0.36))
      let ox = 135 * cos(k * 16.9) + 5 * sin(t + k)
      poly(mint, [ox - 50, y - 3, ox + 24, y - 4, ox + 42, y - 3, ox - 12, y - 2], alpha: 0.21)
    }
    let rings = s.rippleScale
    for (i, scale) in [rings.0, rings.1, rings.2].enumerated() where scale > 0 {
      let radius = CGFloat(scale) * 66
      c.setStrokeColor(pigment(i == 0 ? gold : mint, 1 - radius / 90))
      c.setLineWidth(1.8 - radius / 80)
      c.strokeEllipse(
        in: CGRect(x: -radius, y: 106 - radius * 0.22, width: radius * 2, height: radius * 0.44))
    }
    c.restoreGState()
  }

  func dew(_ x: CGFloat, _ y: CGFloat, _ radius: CGFloat, _ t: CGFloat) {
    place(x, y, radius / 9) {
      oval(0x032d3b, 0, 1, 10, 9, alpha: 0.6)
      oval(mint, 0, 0, 9, 8)
      oval(0x13615b, 0, -1, 8, 6.8)
      curve(0x62c690, [-7, 2, 1, -2, 7, 2, 1, 10, -7, 2])
      oval(paper, -3, -4, 2.7, 1.5)
      oval(gold, 3, 4, 2.5, 1)
      glint(-6, -5, 4.5 + 2 * sin(t * 6))
    }
  }

  func copyright(_ t: CGFloat) {
    c.setAlpha(CGFloat(s.light))
    c.beginTransparencyLayer(
      in: CGRect(x: -142, y: -86, width: 284, height: 172), auxiliaryInfo: nil)
    // Set the four original notices on a common year / rights-holder grid.
    for (i, notice) in page.notices.rows.enumerated() {
      let y = CGFloat(i) * 30 - 57
      lettering(
        notice.year,
        CGRect(x: -125, y: y, width: 93, height: 26), 15, 0xffdc8a,
        font: "AvenirNext-DemiBold", alignLeft: true, tracking: 0.35)
      lettering(
        notice.name, CGRect(x: -19, y: y, width: 147, height: 26), 18, paper,
        font: "AvenirNext-Bold", alignLeft: true)
    }
    for sign in [-1, 1] as [CGFloat] {
      place(0, 72 * sign) {
        poly(gold, [-119, 0, -13, -0.9, -9, 0, -13, 0.9], alpha: 0.75)
        poly(gold, [119, 0, 13, -0.9, 9, 0, 13, 0.9], alpha: 0.75)
        glint(0, 0, 7 + sin(t * 2 + sign), gold)
      }
    }
    c.endTransparencyLayer()
  }

  func studioMark(_ t: CGFloat) {
    if s.emblem > 0 {
      place(0, 0, 1 + 0.2 * max(0, CGFloat(s.letterScale.0) - 1)) {
        c.setAlpha(CGFloat(s.emblem))
        c.beginTransparencyLayer(
          in: CGRect(x: -22, y: -53, width: 44, height: 106), auxiliaryInfo: nil)
        paint(.emblem)
        glint(-7, -28, 5)
        c.endTransparencyLayer()
      }
    }
    if s.light > 0 {
      let scales = withUnsafeBytes(of: s.letterScale) { Array($0.bindMemory(to: Float.self)) }
      let spread = 1 + 0.10 * max(0, CGFloat(scales[0]) - 1)
      let color = paper - Int(s.tint * 177) * 0x10000 - Int(s.tint * 51) * 0x100 + Int(s.tint * 25)
      let credit = page.notices.studio
      let count = credit.count
      let split = count / 2
      for (i, ch) in credit.enumerated() {
        let sample = i * (scales.count - 1) / (count - 1)
        guard scales[sample] > 0 else { continue }
        let x = i < split ? -42 - (split - 1 - i) * 31 : 33 + (i - split) * 26
        let zoom = 1 + (CGFloat(scales[sample]) - 1) * (s.emblem > 0 ? 0.20 : 0.42)
        place(CGFloat(x) * spread, 0, zoom) {
          c.setAlpha(CGFloat(s.light))
          lettering(
            String(ch), CGRect(x: -12, y: -18, width: 24, height: 36), 27, color,
            font: "Georgia-Bold", outline: 3)
        }
      }
    }
    if s.dropX > 0 && s.dropY > -12 {
      let x = CGFloat(s.dropX - 120) * 1.5
      let y = CGFloat(s.dropY - 76) * 2
      dew(x, y, 8.6, t)
    }
  }
}

#if canImport(UIKit)
  private final class OpeningCanvas: UIView {
    var paint: ((CGContext) -> Void)?
    override func draw(_ rect: CGRect) {
      if let c = UIGraphicsGetCurrentContext() { paint?(c) }
    }
  }

  private final class OpeningButton: UIButton {
    var activate: (() -> Void)?
    override func accessibilityActivate() -> Bool {
      guard isEnabled, let activate else { return false }
      activate()
      return true
    }
  }

  final class OpeningHUD: UIView {
    // This view belongs to one immutable, validated session. Reopening a
    // cartridge after changing overlays creates a new view and a fresh read.
    private let art = try? OpeningArt.load(from: content)
    private let canvas = OpeningCanvas()
    private var targets = [OpeningButton]()
    private weak var session: OpeningSession?
    private var layout: OpeningLayout?
    private var area = CGRect.zero
    private var picture = CGRect.zero
    private var pressed: Int?
    private var mode = OpeningNone
    private var lastTime = 0.0
    private var previous: OpeningPage?
    private let feedback = UIImpactFeedbackGenerator(style: .soft)

    func install(in parent: UIView, controls: Controls) {
      isHidden = true
      canvas.isHidden = true
      canvas.isUserInteractionEnabled = false
      canvas.contentMode = .redraw
      canvas.paint = { [weak self] c in
        guard let self, let layout, let page = session?.page, !page.state.originalArt, let art
        else { return }
        let time = UIAccessibility.isReduceMotionEnabled ? 0 : self.lastTime
        OpeningInk(
          art: art, c: c, bounds: self.canvas.bounds, layout: layout, page: page,
          time: CGFloat(time), pressed: self.pressed
        ).draw()
      }
      parent.insertSubview(canvas, belowSubview: controls)
      parent.addSubview(self)
    }

    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool {
      targets.contains { !$0.isHidden && $0.isEnabled && $0.frame.contains(point) }
    }

    func arrange(_ layout: Layout, available: CGRect, picture: CGRect) {
      canvas.frame = layout.screen
      let pixels = max(1, layout.screen.width * layout.screen.height)
      canvas.contentScaleFactor = min(window?.screen.scale ?? 2, sqrt(1_500_000 / pixels))
      frame = layout.screen
      area = available.offsetBy(dx: -frame.minX, dy: -frame.minY)
      self.picture = picture.offsetBy(dx: -frame.minX, dy: -frame.minY)
      self.layout = nil
      update(session)
    }

    private func button(_ i: Int) -> OpeningButton {
      if i < targets.count { return targets[i] }
      let b = OpeningButton(type: .custom)
      targets.append(b)
      addSubview(b)
      b.isAccessibilityElement = true
      b.addAction(
        UIAction { [weak self] _ in
          guard let self else { return }
          pressed = i
          feedback.impactOccurred(intensity: 0.58)
          if mode.speech { session?.press(true) }
          canvas.setNeedsDisplay()
        }, for: .touchDown)
      b.addAction(
        UIAction { [weak self] _ in
          guard let self else { return }
          if pressed == i && !mode.speech { session?.select(i) }
          lift()
        }, for: .touchUpInside)
      b.addAction(
        UIAction { [weak self] _ in self?.lift() },
        for: [.touchCancel, .touchDragExit, .touchUpOutside])
      b.activate = { [weak self] in
        guard let self else { return }
        if mode.speech {
          session?.press(true)
          session?.press(false)
        } else {
          session?.select(i)
        }
      }
      return b
    }

    private func lift() {
      session?.press(false)
      pressed = nil
      canvas.setNeedsDisplay()
    }

    func update(_ input: OpeningSession?) {
      guard let page = input?.page, area.width > 0, area.height > 0 else {
        if !isHidden { lift() }
        isHidden = true
        canvas.isHidden = true
        session = nil
        mode = OpeningNone
        layout = nil
        previous = nil
        return
      }
      let state = page.state
      let now = CACurrentMediaTime()
      // Sample all emulated frames. Repaint changes immediately, but don't
      // rebuild a keyboard or draw at display rate just for the moving sky.
      if session === input, layout != nil, let previous, page.sameControls(previous) {
        if state.originalArt { return }
        if !page.sameArt(previous)
          || (!UIAccessibility.isReduceMotionEnabled && now - lastTime >= 1.0 / 24)
        {
          self.previous = page
          lastTime = now
          canvas.setNeedsDisplay()
        }
        return
      }
      previous = page
      if session !== input || mode != state.mode || !state.ready && pressed != nil { lift() }
      session = input
      mode = state.mode
      isHidden = false
      canvas.isHidden = state.originalArt
      let next =
        state.originalArt
        ? OpeningLayout(picture: picture, page: page)
        : OpeningLayout(area, page)
      if layout?.boxes != next.boxes {
        for b in targets { b.isHidden = true }
        for (i, box) in next.boxes.enumerated() {
          let b = button(i)
          b.frame = box
          b.isHidden = box.isEmpty
        }
      }
      layout = next
      for i in next.boxes.indices {
        let b = targets[i]
        let label: String
        switch mode {
        case OpeningTitle: label = "Press Start"
        case OpeningRegistration: label = page.notices.registration + " " + decoded(state.subject)
        case OpeningMenu: label = state.menuLabels[i]
        case OpeningOptions:
          if i == optionItems.count {
            label = "Cancel"
          } else {
            let item = optionItems[i]
            label = page.notices.optionNames[item.row] + " " + optionChoices[item.row][item.value]
          }
        case OpeningTrainer: label = i == 0 ? "Boy" : "Girl"
        case OpeningConfirm: label = i == 0 ? "Yes" : "No"
        case OpeningName:
          let command = ["Lowercase", "Numbers and symbols", "Uppercase"][Int(state.page)]
          let key = i < 32 ? page.letters[i] : [command, "Backspace", "OK"][i - 32]
          label = key == " " ? "Space" : key
        default: label = page.text
        }
        b.accessibilityIdentifier = mode.speech ? "Opening dialogue" : "Opening \(label)"
        b.accessibilityLabel = label
        var selected = i == state.cursor && !mode.speech && mode != OpeningTitle
        b.accessibilityValue = nil
        if mode == OpeningRegistration {
          selected = false
          b.accessibilityValue = [
            state.numberText, page.categoryText, state.heightText,
            state.weightText, page.text,
          ].joined(separator: ", ")
        } else if mode == OpeningName && state.limit > 7 {
          b.accessibilityValue = page.keyboardTitle + " " + page.text
        } else if mode == OpeningName || mode == OpeningConfirm || mode == OpeningTrainer {
          b.accessibilityValue = page.text
        } else if mode == OpeningMenu && state.saved && i == 0 {
          b.accessibilityValue = page.text + ", " + page.records
        } else if mode == OpeningOptions {
          selected = false
          if i < optionItems.count {
            let item = optionItems[i]
            selected = item.row < 5 && state.value(item.row) == item.value
            if item.row == 5 { b.accessibilityValue = "Type \(state.value(5)+1)" }
          }
        }
        b.accessibilityTraits = selected ? [.button, .selected] : .button
        b.isEnabled = state.ready
      }
      lastTime = now
      canvas.setNeedsDisplay()
    }
  }
#endif
