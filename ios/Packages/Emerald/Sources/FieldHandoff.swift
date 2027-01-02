import Foundation
import simd

// Render-time state only. The emulator still consumes every button and
// owns the duration of the warp, battle setup and actor visibility.
struct FieldHandoff {
  private var phase = RegionIdle
  private var age = 0
  private var reveal = 0
  private(set) var poison = PoisonWalkFrame()
  private var battleBridge = false
  private(set) var safariExit = false
  var surfTransition: Int? {
    guard battleBridge else { return nil }
    // The two pulses end transparent at tick 64. Leave the outgoing water
    // visible for the rest of the pan, then wipe during battle setup.
    if phase == RegionBattlePan { return min(age, 64) }
    if phase == RegionBattleLoad { return 64 + min(age, 32) }
    return nil
  }
  private var doorstep = 0
  private(set) var opacity: Float = 1
  private(set) var covered = false
  private(set) var pan: Float = 0

  private(set) var doorAnchor: FieldActor?

  // Sky Pillar and Jagged Pass have timed pulses. Match the cartridge cadence, easing
  // between offsets and tapering both ends instead of snapping a pixel grid.
  var tremor: SIMD2<Float> {
    if phase == RegionLift {
      // Ease between the sixteen motor pulses. The cable takes up the
      // load in the first beats and slows before the attendant turns.
      let weight = ease(age, 6) * ease(54 - age, 8)
      let sway = Float(age) * .pi * (16 / 53)
      return V2(0, 0.028 * sin(sway)) * weight
    }
    let strong = phase == RegionQuake || phase == RegionReveal
    let interval: Int
    let duration: Int
    switch phase {
    case RegionTremor: (interval, duration) = (3, 24)
    case RegionQuake: (interval, duration) = (5, 100)
    case RegionRockfall: (interval, duration) = (5, 40)
    case RegionReveal: (interval, duration) = (3, 48)
    default: return .zero
    }
    let angle = Float(age) * .pi / Float(interval)
    var weight = ease(age, interval) * ease(duration - age, 2 * interval)
    if phase == RegionRockfall || phase == RegionReveal {
      // Let the vibration dissipate as the stone settles instead of
      // oscillating between the same six positions for the whole shake.
      weight *= 1 - 0.31 * ease(age, duration)
    }
    return SIMD2(sin(angle) * (strong ? 0.052 : 0.024), cos(angle) * 0.017) * weight
  }
  var allowsField: Bool {
    poison.fainting || doorAnchor != nil || phase == RegionScript
      || ((phase == RegionDoor || phase == RegionEnter) && age <= 96)
      || (phase == RegionPad && age <= 57) || (phase == RegionLift && age <= 53)
      || (phase == RegionRockfall && age <= 40) || (phase == RegionReveal && age <= 48)
      || (phase == RegionTremor && age <= 24) || (phase == RegionQuake && age <= 100)
  }
  var door: Bool { phase == RegionDoor || (phase == RegionEnter && age <= 40) }
  private func ease(_ frame: Int, _ length: Int) -> Float {
    let t = min(1, max(0, Float(frame) / Float(length)))
    return t * t * (3 - 2 * t)
  }

  private var noSafariBalls: Bool {
    guard let c = gameReadFrame()?.pointee else { return false }
    return c.advanced && c.crc32 == Profiles.emeraldCRC32EN0 && c.word(0x0202_2fec) == BattleSafari
      && c.byte(0x0202_433a) == BattleNoBalls && c.byte(0x0203_a04c) == 0
      && c.word(0x0202_4068) == 0
  }

  // A failed final throw loads the gate directly, without the ordinary
  // field return or the script used after a successful final throw.
  // Keep the last actual battle composition until the gate has actors.
  mutating func holdSafariExit() -> Bool {
    guard battleBridge, phase == RegionBattleEnd || (safariExit && phase == RegionLoad && age < 16),
      noSafariBalls, let c = gameReadFrame()?.pointee,
      c.word(0x0300_5d04) == 0x0803_df71,
      c.word(0x0203_22e4) == 0x00ff_0017, c.word(0x0203_22e8) == 0x0005_0002,
      c.byte(0x0300_26f8) <= 9
    else { return false }
    switch c.word(0x0300_22c4) {
    case 0x0808_5fcd:
      guard phase == RegionBattleEnd, c.word(0x0300_22c8) == 0x080f_c191 else { return false }
    case 0x0813_7201, 0x0808_5ffd:
      guard safariExit, c.word(0x0300_22c8) == 0x0808_5ffd else { return false }
    default: return false
    }
    age = safariExit ? age + 1 : 1
    phase = RegionLoad
    safariExit = true
    opacity = max(0.12, opacity - 0.03)
    return true
  }

  // A hold uses only the previous map and poses. No navigation is performed
  // against a stale collision grid. Bound each callback sequence separately.
  mutating func hold(
    _ next: RegionPhase, field: Bool, battle: Bool, route: Bool, tower: Bool = false
  ) -> Bool {
    safariExit = false
    let poisonedOut = poison.dim == 16
    poison = poisonWalkRead()
    let previous = phase
    let previousOpacity = opacity
    let bridged = battleBridge
    battleBridge = false
    age = next == previous ? min(321, age + 1) : 1
    phase = next
    covered = false
    opacity = 1
    doorAnchor = nil
    if poison.dim > 0 && field {
      opacity = 1 - Float(poison.dim) / 16
      return true
    }
    if next == RegionScript || next == RegionFade || next == RegionEnter {
      var anchor = FieldActor()
      let dim = fieldDoorExit(next, &anchor)
      if (0...16).contains(dim) {
        doorAnchor = anchor
        if next != RegionEnter {
          opacity = 1 - Float(dim) / 16
          pan = 0
          reveal = 0
          return false
        }
      }
    }
    switch next {
    case RegionFade where field && age <= 96:
      // The music can take 34 or 66 frames to drain. Avoid an extended
      // black hold on the longer variant, then finish under the loader.
      opacity = max(0, 1 - 0.8 * ease(age, 34) - 0.2 * ease(age - 34, 32))
      return true
    case RegionFactorySetup where field && age <= 72:
      // Wait for all six rental records (67 ticks) or both live teams
      // (17 ticks). Keep the corridor visible, without a premature board.
      opacity = 1 - 0.4 * ease(age, 16)
      return true
    case RegionRest where field && age <= 200:
      // Keep the existing scene under the cartridge's scripted blackout.
      // The room resumes on the first tick after the fanfare finishes.
      opacity = 1 - ease(age, 17)
      return true
    // A cave exit can spend 38 ticks in its effect and 11 in the map loader.
    case RegionLoad where (previous == RegionFade || previous == RegionLoad) && field && age <= 56:
      opacity = max(0, previousOpacity - 0.045)
      return true
    // The summit spends 301 frames in the pan. Two-trainer loads
    // include both rosters and can take more than 72 frames.
    case RegionBattlePan where field && age <= 320:
      // Keep the trainer in view as the cartridge winds up the challenge.
      // Do not spend the entire battle-loading sequence behind black.
      pan = ease(age, 135) * 0.59
      opacity = 1 - 0.24 * ease(age, 128)
      battleBridge = true
      return true
    case RegionBattleLoad
    where (previous == RegionBattlePan || previous == RegionBattleLoad)
      && bridged && field && age <= 96:
      // Tower entrants take 37 cartridge frames to load. Keep the two
      // trainers in view all the way to the cut into the league arena.
      opacity = tower ? 0.76 - 0.64 * ease(age, 37) : 0.76 * (1 - ease(age, 27))
      battleBridge = true
      return true
    case RegionStarterLoad where route && field && age <= 8:
      return true
    case RegionBattleEnd where battle && age <= 56:
      opacity = 1 - (noSafariBalls ? 0.55 : 1) * ease(age, 34)
      battleBridge = true
    case RegionBattleReturn, RegionWhiteOut:
      // BPEE keeps the screen covered for 120 frames plus the map load.
      // The heal can occur before valid destination actors are available.
      let fromField = next == RegionWhiteOut && poisonedOut && field
      guard fromField || (bridged && (previous == RegionBattleEnd || previous == next)),
        age <= (next == RegionWhiteOut ? 144 : 20)
      else { break }
      covered = true
      battleBridge = true
      opacity = 0
      return true
    case RegionPad where age <= 57:
      // Reopen on the destination pad as soon as its warp event and
      // trainer agree, even if the preceding room used the same map.
      reveal = 0
      opacity = 0.13 + 0.87 * ease(age, 16)
    case RegionEnter where age <= 96:
      // The destination's first actor list can precede its hidden-door
      // frames. Retain that pose until the cartridge resumes movement.
      if previous != RegionEnter { reveal = 1 }
    case RegionIdle where previous == RegionRest && field:
      reveal = 1
    case RegionIdle where bridged && battle && previous == RegionBattleLoad:
      reveal = tower ? 5 : 1
    default:
      break
    }
    pan = 0
    if reveal > 0 {
      opacity = ease(reveal - 2, 15)
      reveal = reveal < 17 ? reveal + 1 : 0
    }
    return false
  }

  // At either player's house the script hides the hero before closing
  // the door. Keep the front step and camera until the warp fade begins.
  mutating func waitForMother(_ hero: FieldActor?, map: Int32, locked: Bool) -> Bool {
    guard let hero, locked, map == Region.town, hero.tz == 8, hero.tx == 5 || hero.tx == 14,
      phase == RegionScript || phase == RegionIdle, doorstep < 24
    else { return false }
    doorstep += 1
    return true
  }
  mutating func foundPlayer() { doorstep = 0 }

  mutating func waitAtDoor() -> Bool {
    guard phase == RegionEnter, age <= 40 else { return false }
    covered = true
    opacity = 0
    reveal = 1
    return true
  }

  // The palette is already running when Start regains the field. A
  // synthetic reveal would start late and obscure the first input.
  mutating func roomMenuFade() {
    guard phase == RegionIdle, let port = gameReadFrame()?.pointee,
      port.byte(0x0203_7fdb) & 128 != 0
    else { return }
    let dim = (port.half(0x0203_7fd8) >> 6) & 31
    if dim <= 16 { opacity = 1 - Float(dim) / 16 }
  }

  mutating func fallback() {
    poison = PoisonWalkFrame()
    safariExit = false
    battleBridge = false
    covered = false
    reveal = 0
    opacity = 1
    pan = 0
  }
}
