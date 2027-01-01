import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif
import ImageIO
import UniformTypeIdentifiers

// =====================================================================
//  お気に入りライブラリ
//
//  いまの状態（種類・座標・式・配色・各種パラメータ）をまるごと1件として保存し、
//  サムネイル付きの一覧から選んで呼び戻せるようにする。
//  保存先： ~/Library/Application Support/FractalStudio/Library/
//      index.json      … 全件のパラメータ
//      <UUID>.png      … サムネイル
// =====================================================================

/// 保存される中身（画面の状態すべて）
struct FractalSnapshot: Codable, Equatable {
    var mode: FractalDimensionMode = .plane
    var region = Region2D(-0.6, 0, 3.6)
    var baseRegion = Region2D(-0.6, 0, 3.6)
    var settings2D = Settings2D()
    var colors = ColorSettings()
    var gradient = GradientPalette(name: "", hexes: [0x000000, 0xFFFFFF])
    var relief = ReliefSettings()
    var reliefCamera = ReliefRenderer.defaultCamera
    var settings3D = Settings3D()
    var camera = Fractal3DType.mandelbulb.defaultCamera
    var buddha = BuddhaSettings()
    var anim: AnimationSettings?
    var keyframes2D: [Region2D] = []
    // 自然物フラクタル
    var natureID: String?
    var natureValues: [String: Double]?
    var naturePalette: [RGB]?

    /// 一覧に出す種類の名前。絞り込みの突き合わせにも使うので日本語のまま返し、
    /// 表示するときに T() で訳す
    var kindName: String {
        if natureID != nil { return "自然物" }
        switch mode {
        case .plane: return "平面"
        case .relief: return "高低差"
        case .space: return "3D"
        case .buddha: return "ブッダブロ"
        }
    }

    /// 一覧に出す倍率
    var magnitude: Double {
        guard natureID == nil, mode != .space else { return 1 }
        return baseRegion.scale / max(1e-300, region.scale)
    }
}

struct LibraryItem: Codable, Identifiable, Equatable {
    var id = UUID()
    var name: String
    var created = Date()
    var note: String = ""
    var tags: [String] = []
    var snapshot: FractalSnapshot
}

final class LibraryStore: ObservableObject {
    static let shared = LibraryStore()

    @Published private(set) var items: [LibraryItem] = []
    @Published var lastError: String?

    private var thumbCache: [UUID: PlatformImage] = [:]

    let folder: URL

    init() {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory())
        folder = base.appendingPathComponent("FractalStudio/Library", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        load()
    }

    private var indexURL: URL { folder.appendingPathComponent("index.json") }
    func thumbnailURL(_ id: UUID) -> URL { folder.appendingPathComponent("\(id.uuidString).png") }

    // MARK: - 読み書き

    private func load() {
        guard let data = try? Data(contentsOf: indexURL) else { return }
        let dec = JSONDecoder()
        dec.dateDecodingStrategy = .iso8601
        items = (try? dec.decode([LibraryItem].self, from: data)) ?? []
    }

    private func save() {
        let enc = JSONEncoder()
        enc.outputFormatting = [.prettyPrinted, .sortedKeys]
        enc.dateEncodingStrategy = .iso8601
        do {
            let data = try enc.encode(items)
            try data.write(to: indexURL, options: .atomic)
            lastError = nil
        } catch {
            lastError = String(format: T("ライブラリを保存できませんでした: %@"), error.localizedDescription)
        }
    }

    // MARK: - 操作

    @discardableResult
    func add(name: String, snapshot: FractalSnapshot, thumbnail: CGImage?) -> LibraryItem {
        let item = LibraryItem(name: name, snapshot: snapshot)
        if let t = thumbnail { writeThumbnail(t, for: item.id) }
        items.insert(item, at: 0)
        save()
        return item
    }

    func remove(_ id: UUID) {
        items.removeAll { $0.id == id }
        thumbCache[id] = nil
        try? FileManager.default.removeItem(at: thumbnailURL(id))
        save()
    }

    func rename(_ id: UUID, to name: String) {
        guard let i = items.firstIndex(where: { $0.id == id }) else { return }
        items[i].name = name
        save()
    }

    func setNote(_ id: UUID, _ note: String) {
        guard let i = items.firstIndex(where: { $0.id == id }) else { return }
        items[i].note = note
        save()
    }

    /// 同じ内容をもう1件作る（少しだけ変えて試したいとき）
    func duplicate(_ id: UUID) {
        guard let item = items.first(where: { $0.id == id }) else { return }
        var copy = item
        copy.id = UUID()
        copy.created = Date()
        copy.name = item.name + T(" のコピー")
        if let img = thumbnail(id)?.cg {
            writeThumbnail(img, for: copy.id)
        }
        items.insert(copy, at: 0)
        save()
    }

    /// 既存の1件を、いまの状態で上書きする
    func update(_ id: UUID, snapshot: FractalSnapshot, thumbnail: CGImage?) {
        guard let i = items.firstIndex(where: { $0.id == id }) else { return }
        items[i].snapshot = snapshot
        if let t = thumbnail {
            writeThumbnail(t, for: id)
            thumbCache[id] = nil
        }
        save()
    }

    // MARK: - サムネイル

    private func writeThumbnail(_ img: CGImage, for id: UUID) {
        guard let small = Self.scaled(img, maxWidth: 480),
              let dest = CGImageDestinationCreateWithURL(thumbnailURL(id) as CFURL, "public.png" as CFString, 1, nil)
        else { return }
        CGImageDestinationAddImage(dest, small, nil)
        CGImageDestinationFinalize(dest)
    }

    func thumbnail(_ id: UUID) -> PlatformImage? {
        if let c = thumbCache[id] { return c }
        guard let img = PlatformImage.load(contentsOf: thumbnailURL(id)) else { return nil }
        thumbCache[id] = img
        return img
    }

    static func scaled(_ img: CGImage, maxWidth: Int) -> CGImage? {
        let w = img.width, h = img.height
        guard w > 0, h > 0 else { return nil }
        if w <= maxWidth { return img }
        let nw = maxWidth, nh = max(1, h * maxWidth / w)
        guard let ctx = CGContext(data: nil, width: nw, height: nh, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: sRGBSpace,
                                  bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return nil }
        ctx.interpolationQuality = .high
        ctx.draw(img, in: CGRect(x: 0, y: 0, width: nw, height: nh))
        return ctx.makeImage()
    }

    // MARK: - 書き出し・取り込み（他の Mac と受け渡しする用）

    @discardableResult
    func exportAll(to url: URL) -> Bool {
        let enc = JSONEncoder()
        enc.outputFormatting = [.prettyPrinted, .sortedKeys]
        enc.dateEncodingStrategy = .iso8601
        do {
            try enc.encode(items).write(to: url, options: .atomic)
            lastError = nil
            return true
        } catch {
            lastError = T("保存に失敗しました")
            return false
        }
    }

    func importFile(_ url: URL) {
        guard let data = try? Data(contentsOf: url) else { return }
        let dec = JSONDecoder()
        dec.dateDecodingStrategy = .iso8601
        guard let add = try? dec.decode([LibraryItem].self, from: data) else {
            lastError = T("取り込めませんでした（形式が違います）")
            return
        }
        let have = Set(items.map(\.id))
        items.insert(contentsOf: add.filter { !have.contains($0.id) }, at: 0)
        save()
    }
}
