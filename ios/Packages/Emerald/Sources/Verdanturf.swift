import CoreGraphics
import Foundation

#if canImport(UIKit)
  import UIKit
#endif

// The three rooms have no authored RegionStream entries. Use the same
// interpolated object positions as the field, including the script's stand-in
// for the hidden player on court. No challenge state survives a restore.
final class Verdanturf {
  let dialogue = DialogueSession()
  let save = SavePrompt()
  private(set) var room: TentRoom?
  var visible: Bool { room != nil }
  private(set) var topics: [String] = []
  private(set) var cursor = -1
  private var labels = [CChar](repeating: 0, count: 7 * 32)
  private var target: Int?
  private var release = false
  private var budget = 0
  private var panStart: UInt32?
  private var actors = [FieldActor](repeating: FieldActor(), count: 24)

  func reset() {
    room = nil
    topics = []
    cursor = -1
    target = nil
    panStart = nil
    dialogue.reset()
    save.reset()
  }

  func sample() {
    guard let c = gameReadFrame()?.pointee, c.advanced, c.crc32 == Profiles.emeraldCRC32EN0,
      c.word(0x0300_22c4) == 0x0808_5e5d || c.word(0x0300_22c4) == 0x0808_5e51
    else { return resetIfNeeded() }
    let pan = c.word(0x0300_22c4) == 0x0808_5e51
    let map = Int(pan ? regionPlace() : regionMap())
    switch map {
    case VerdanturfLobby, VerdanturfCorridor, VerdanturfCourt: break
    default: return resetIfNeeded()
    }
    if pan {
      guard map == VerdanturfCourt, regionPhase() == RegionBattlePan else { return resetIfNeeded() }
    } else if c.half(0x0400_0000) & 0x180 != 0x100 || c.half(0x0400_0008) != 0x1f08 {
      return resetIfNeeded()
    }
    if room?.map != map { reset() }
    panStart = pan ? (panStart ?? c.frame) : nil
    cursor = map == VerdanturfLobby ? Int(verdanturfRules(&labels)) : -1
    if cursor >= 0 {
      topics = labels.withUnsafeBufferPointer { bytes in
        (0..<7).map { String(cString: bytes.baseAddress! + 32 * $0) }
      }
    } else {
      topics = []
      target = nil
    }
    if map == VerdanturfLobby && gameLocked() { save.sample() } else { save.reset() }
    if !pan && cursor < 0 && !save.visible && gameLocked() {
      dialogue.sample()
    } else {
      dialogue.reset()
    }

    // A blank message plane is normal during the escort. Never cover another
    // window (including a menu we don't understand) with a walking scene.
    if !pan && cursor < 0 && !save.visible && dialogue.page == nil {
      for y in 0..<20 {
        for x in stride(from: 0, to: 30, by: 2) {
          if c.word(0x0600_f800 + UInt32(64 * y + 2 * x)) & 0x03ff_03ff != 0 {
            return reset()
          }
        }
      }
    }
    let count = Int(townActors(&actors))
    let people = actors.prefix(count).filter { !$0.distant }
    guard people.contains(where: { $0.id == (map == VerdanturfCourt ? 1 : 255) })
    else { return reset() }
    var wins = 0
    if map == VerdanturfCourt {
      let block = c.word(0x0300_5d90)
      guard block & 3 == 0, (0x0200_0000...0x0203_f34c).contains(block) else { return reset() }
      wins = Int(c.half(block + 0xcb2))
      guard wins <= 3 else { return reset() }
    }
    room = TentRoom(
      map: map, people: people.sorted { $0.z < $1.z },
      wins: wins, frame: c.frame,
      pan: panStart.map { min(1, CGFloat(c.frame &- $0) / 84) } ?? 0)
  }

  private func resetIfNeeded() {
    if visible { reset() }
  }

  func select(_ index: Int) {
    guard topics.indices.contains(index) else { return }
    target = index
    release = true
    budget = 24
  }

  func input(_ pad: Pad) -> Pad {
    if let goal = target {
      guard pad.keys | pad.taps | pad.digital == 0, budget > 0, cursor >= 0 else {
        target = nil
        return pad
      }
      budget -= 1
      if release {
        release = false
        return pad
      }
      release = true
      if cursor == goal {
        target = nil
        return Pad(taps: 1)
      }
      return Pad(taps: cursor < goal ? 128 : 64)
    }
    if save.visible { return save.input(pad) }
    return dialogue.page == nil ? pad : dialogue.input(pad)
  }
}

struct TentRoom {
  let map: Int
  let people: [FieldActor]
  let wins: Int
  let frame: UInt32
  let pan: CGFloat

  // A cutaway under striped canvas. All coordinates below are in tile space.
  func paint(_ c: CGContext, in box: CGRect) {
    let court = map == VerdanturfCourt
    let hall = map == VerdanturfCorridor
    let ink = 0x071121
    let paper = 0xfff9e7
    let mint = 0x70f7c0
    let gold = 0xffcc48
    func color(_ rgb: Int, _ a: CGFloat = 1) -> CGColor {
      CGColor(
        red: CGFloat(rgb >> 16 & 255) / 255, green: CGFloat(rgb >> 8 & 255) / 255,
        blue: CGFloat(rgb & 255) / 255, alpha: a)
    }
    func oval(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ rgb: Int) {
      c.setFillColor(color(rgb))
      c.fillEllipse(in: CGRect(x: x - w / 2, y: y - h / 2, width: w, height: h))
    }
    func slab(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ rgb: Int) {
      c.setFillColor(color(rgb))
      c.fill(CGRect(x: x, y: y, width: w, height: h))
    }
    c.saveGState()
    defer { c.restoreGState() }
    guard box.width > 0, box.height > 0 else { return }
    let zoom = 1 + 0.22 * pan * pan * (3 - 2 * pan)
    let unit = min(box.width / (hall ? 8 : 14), box.height / 11) * zoom
    let mid: CGFloat = hall ? 2 : 6
    c.translateBy(x: box.midX - unit * mid, y: box.midY - 4.6 * unit)
    c.scaleBy(x: unit, y: unit)
    let width = 2 * mid + 1
    slab(-0.6, 0, width + 0.2, 9.8, ink)
    let floor = CGRect(x: -0.5, y: 0, width: width, height: 9.5)
    c.saveGState()
    c.clip(to: floor)
    let light = CGGradient(
      colorsSpace: CGColorSpaceCreateDeviceRGB(),
      colors: [color(0x388e82), color(0x1e5966), color(0x0b3042)] as CFArray, locations: nil)!
    c.drawRadialGradient(
      light, startCenter: CGPoint(x: mid, y: 5), startRadius: 0,
      endCenter: CGPoint(x: mid, y: 5), endRadius: mid + 2, options: .drawsAfterEndLocation)
    c.restoreGState()
    for i in 0..<10 {
      slab(-0.5, CGFloat(i) - 0.5, width, 0.04, 0x36787a)
    }
    slab(mid - 0.93, 0, 1.86, 9.5, gold)
    slab(mid - 0.83, 0, 1.66, 9.5, 0xa94242)
    for i in 1...9 {
      let y = CGFloat(i)
      for side: CGFloat in [-1, 1] {
        oval(mid + side * 0.7, y, 0.08, 0.08, gold)
      }
      if !court {
        c.saveGState()
        c.translateBy(x: mid, y: y)
        c.rotate(by: .pi / 4)
        slab(-0.14, -0.14, 0.28, 0.28, 0xd9764c)
        c.restoreGState()
      }
    }
    if court {
      oval(6, 5, 10, 7.2, ink)
      oval(6, 5, 9.8, 7, gold)
      oval(6, 5, 9.6, 6.8, 0x247b79)
      slab(5.96, 1.6, 0.08, 6.8, paper)
      oval(6, 5, 2.9, 2.1, paper)
      oval(6, 5, 2.7, 1.9, 0x196068)
      for i in 0..<3 {
        oval(5 + CGFloat(i), 5, 0.68, 0.68, ink)
        oval(5 + CGFloat(i), 5, 0.48, 0.48, i < wins ? gold : 0x387880)
      }
    } else if !hall {
      for x: CGFloat in [1.5, 6.5] {
        slab(x, 3.65, 4, 1.92, ink)
        slab(x + 0.1, 3.78, 3.8, 1.63, 0xb15b3e)
        slab(x, 4.1, 4, 0.49, gold)
        slab(x, 4.1, 4, 0.11, paper)
      }
      slab(3.55, 4.33, 0.9, 0.87, ink)
      for i in 0..<3 { slab(3.7, 4.5 + CGFloat(i) * 0.2, 0.6, 0.07, paper) }
      slab(5.5, 9.2, 2, 0.3, mint)
    }
    let time = CGFloat(frame % 240) * .pi / 120
    for i in 0..<Int(width) {
      let x = CGFloat(i)
      let dye = i % 2 == 0 ? 0xcc503d : paper
      let hem = 0.35 + sin(time + x * 0.7) * 0.09
      slab(x - 0.5, -0.85, 1, 0.85 + hem, dye)
      oval(x, hem, 1, 0.8, dye)
      oval(x, hem + 0.33, 0.12, 0.12, gold)
    }
    // The brass lamps swing from the two front poles on the game clock.
    for side: CGFloat in [-1, 1] {
      c.saveGState()
      c.translateBy(x: mid + side * (mid - 0.25), y: 0.5)
      c.rotate(by: 0.09 * sin(time + side))
      slab(-0.035, 0, 0.07, 1.15, ink)
      oval(0, 1.5, 1.8, 1.8, 0x275b60)
      oval(0, 1.5, 1.28, 1.28, 0x488378)
      oval(0, 1.5, 0.85, 1.16, ink)
      oval(0, 1.5, 0.71, 1.02, gold)
      oval(0, 1.5, 0.38, 0.95, paper)
      for y: CGFloat in [0.97, 1.96] { slab(-0.27, y, 0.54, 0.12, ink) }
      slab(-0.05, 2.08, 0.1, 0.28, gold)
      c.restoreGState()
    }
    for person in people {
      let hero = person.id == (court ? 1 : 255)
      let clerk = person.id == (court ? 3 : 1)
      let coat = hero ? mint : clerk ? paper : [0xff8665, gold, 0x86b9ff][Int(person.graphic) % 3]
      let step = sin(CGFloat(person.phase) * .pi)
      c.saveGState()
      c.translateBy(x: CGFloat(person.x), y: CGFloat(person.z) + 0.34)
      oval(0, 0, 1, 0.35, ink)
      for side: CGFloat in [-1, 1] {
        oval(side * 0.19, -0.1 + side * step * 0.15, 0.28, 0.23, coat)
      }
      c.translateBy(x: 0, y: -0.11 * step)
      oval(0, -0.48, 0.88, 0.86, ink)
      oval(0, -0.5, 0.69, 0.64, coat)
      oval(0, -1, 1, 0.96, ink)
      let look: CGFloat = person.face == 3 ? -0.16 : person.face == 4 ? 0.16 : 0
      if person.face != 2 {
        oval(look, -0.91, 0.7, 0.61, 0xffcb90)
        for side: CGFloat in [-1, 1] {
          oval(look * 1.4 + side * 0.14, -0.92, 0.09, 0.16, ink)
        }
      }
      oval(0, -1.27, 0.98, 0.5, hero ? 0xef5446 : coat)
      if hero { oval(look, -1.14, 1.04, 0.15, paper) }
      if clerk && person.face != 2 { oval(0, -0.72, 0.64, 0.21, paper) }
      c.restoreGState()
    }
  }
}

#if canImport(UIKit)
  final class VerdanturfHUD: UIView {
    private let buttons = (0..<7).map { _ in StartRow() }
    private weak var model: Verdanturf?
    private let speech = DialogueHUD()
    private let record = SavePromptHUD()
    private var room: TentRoom?
    private var space = CGRect.zero

    override init(frame: CGRect) {
      super.init(frame: frame)
      backgroundColor = UIColor(red: 0.03, green: 0.07, blue: 0.13, alpha: 1)
      isHidden = true
      for (index, button) in buttons.enumerated() {
        button.isHidden = true
        button.addAction(
          UIAction { [weak self] _ in self?.model?.select(index) }, for: .touchUpInside)
        addSubview(button)
      }
      addSubview(speech)
      addSubview(record)
    }
    required init?(coder: NSCoder) { fatalError() }

    func arrange(_ layout: Layout, available: CGRect) {
      frame = layout.screen
      space = available.intersection(frame).offsetBy(dx: -frame.minX, dy: -frame.minY)
      let wide = space.width >= 310 && space.height < 308
      let rows = wide ? 4 : 7
      let height = min(55, space.height / CGFloat(rows))
      let width = min(310, space.width / (wide ? 2 : 1))
      for (index, button) in buttons.enumerated() {
        let x = space.midX + width * (wide ? CGFloat(index / rows) - 1 : -0.5)
        let y = space.midY + height * (CGFloat(index % rows) - CGFloat(rows) / 2)
        button.frame = CGRect(x: x, y: y, width: width, height: height)
      }
      speech.arrange(layout, safe: .zero)
      record.arrange(layout, available: available)
      for view in [speech, record] as [UIView] {
        view.frame = view.frame.offsetBy(dx: -frame.minX, dy: -frame.minY)
      }
      setNeedsDisplay()
    }

    func update(_ model: Verdanturf?) {
      guard model != nil || !isHidden else { return }
      self.model = model
      for (i, button) in buttons.enumerated() {
        guard let model, model.topics.indices.contains(i) else {
          button.isHidden = true
          continue
        }
        button.isHidden = false
        button.configure(
          title: model.topics[i], symbol: i == 6 ? "arrow.uturn.backward" : "book",
          selected: i == model.cursor)
      }
      room = model?.room
      isHidden = room == nil
      speech.update(model?.dialogue)
      record.update(model?.save)
      setNeedsDisplay()
    }

    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool {
      subviews.contains { !$0.isHidden && $0.point(inside: convert(point, to: $0), with: event) }
    }

    override func draw(_ rect: CGRect) {
      guard let c = UIGraphicsGetCurrentContext(), !space.isEmpty else { return }
      var box = space
      if !speech.isHidden { box.size.height = max(0, min(box.maxY, speech.frame.minY) - box.minY) }
      if box.height > 0 { room?.paint(c, in: box) }
    }
  }
#endif
