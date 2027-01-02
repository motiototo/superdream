import CartridgeUI
import UIKit

/// The only public interface of the title. All HUD, input and scene types stay internal.
public enum EmeraldPackage: GamePackage {
  public static var revision: String { Profiles.emerald }
  public static var label: String { Profiles.registry[revision]!.label }

  public static var canImportModels: Bool { true }

  public static var artworkAssembly: ArtworkAssembly? {
    { try PersonalLayers.prepare($0, into: $1) }
  }

  public nonisolated static func personalArtwork(rom: URL, root: URL) throws
    -> (any PersonalArtwork)?
  {
    try EmeraldPersonal(rom: rom, root: root)
  }

  public static func projectionURL(in content: URL) -> URL? {
    let url = content.appendingPathComponent("shelf/island.bin")
    guard FileManager.default.isReadableFile(atPath: url.path) else { return nil }
    return url
  }

  nonisolated static var root: URL { EmeraldGeneration.root }

  public nonisolated static func validate(_ directory: URL) throws {
    guard ["scene.json", "sun.bin", "rescue/scene.json", "dex/manifest.json"].allSatisfy({
        FileManager.default.fileExists(atPath: directory.appendingPathComponent($0).path)
      }) else { throw CocoaError(.fileReadCorruptFile) }
    try ArtworkCheck.validate(directory)
    try Materials.validate(directory)
  }

  public static func makeController(for game: Cartridge, content: URL, openShelf: @escaping () -> Void)
    -> UIViewController & GameSession
  {
    precondition(game.digest == revision)
    EmeraldGeneration.beginSession(in: content)
    let controller = GameController()
    controller.launchItem = game
    controller.openShelf = openShelf
    return controller
  }
}

extension GameController: GameSession {}

/// Japanese Emerald (BPEJ rev 0): field 3D only (stage 6). A separate type so
/// the English registration, its revision and its precondition stay as they
/// were. Same content format as English: the pack is installed under the
/// Japanese revision. No model import or personal artwork, whose readers
/// check the English cartridge.
public enum EmeraldJPPackage: GamePackage {
  public static var revision: String { Profiles.emeraldJP }
  public static var label: String { Profiles.registry[revision]!.label }

  public static func projectionURL(in content: URL) -> URL? {
    EmeraldPackage.projectionURL(in: content)
  }

  public nonisolated static func validate(_ directory: URL) throws {
    try EmeraldPackage.validate(directory)
  }

  public static func makeController(for game: Cartridge, content: URL, openShelf: @escaping () -> Void)
    -> UIViewController & GameSession
  {
    precondition(game.digest == revision)
    EmeraldGeneration.beginSession(in: content)
    let controller = GameController()
    controller.launchItem = game
    controller.openShelf = openShelf
    return controller
  }
}
