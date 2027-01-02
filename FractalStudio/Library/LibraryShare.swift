import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif
import ImageIO
import UniformTypeIdentifiers

// =====================================================================
//  お気に入りの共有
//
//  Google ドライブ・iCloud Drive・OneDrive などのフォルダに置いた 1 つのファイルに、
//  どの端末のアプリも合わせる。通信は各クラウドのアプリに任せるので、サーバーも
//  ログインも要らない。
//
//  手元の一覧はそのまま持っておき、共有ファイルとは「id ごとに新しい方」で合わせる。
//  消したものは時刻と一緒に残す。どの端末も全部の中身を持っているので、2 台が同時に
//  書いて片方が消えても、次に合わせたときに元へ戻る。
//
//  ファイルの形と合わせ方は shared/fsx_library.cpp（Library::merge）と同じ：
//    { "kind": "FractalStudioLibrary", "version": 1,
//      "items": [ { …index.json の 1 件…, "thumb": "<JPEG の base64>" } ],
//      "deleted": [ { "id": …, "at": … } ] }
// =====================================================================

/// 手元のライブラリと共有ファイルを合わせた結果
struct LibraryMerge {
    enum Failure: Error { case broken, notShareFile }

    /// 共有ファイルに入れる小さな絵（JPEG を base64 にしたもの）の出し入れ
    struct ThumbIO {
        var load: (UUID) -> String?
        var save: (UUID, String) -> Void
        var exists: (UUID) -> Bool
    }

    private(set) var items: [LibraryItem] = []
    private(set) var deleted: [UUID: Date] = [:]
    private(set) var removed: [UUID] = []
    private(set) var received = 0
    private(set) var localChanged = false
    /// 共有ファイルを書き換える必要があるとき、その中身
    private(set) var fileData: Data?

    private static let kind = "FractalStudioLibrary"
    private static let iso = ISO8601DateFormatter()

    /// 手元には触らずに合わせる（別スレッドで動かしてよい）
    init(items mine: [LibraryItem], deleted mineDeleted: [UUID: Date], file: Data, thumbs: ThumbIO) throws {
        let blank = file.allSatisfy { $0 == 0x20 || $0 == 0x0A || $0 == 0x0D || $0 == 0x09 }
        var root: [String: Any] = [:]
        if !blank {
            guard let any = try? JSONSerialization.jsonObject(with: file) else { throw Failure.broken }
            guard let dict = any as? [String: Any], dict["kind"] as? String == Self.kind, dict["items"] is [Any]
            else { throw Failure.notShareFile }
            root = dict
        }

        // 消した記録は、新しい方の時刻で 1 つにまとめる
        let fileDeleted = Self.deletions(from: root["deleted"])
        deleted = fileDeleted.merging(mineDeleted) { max($0, $1) }
        var fileChanged = blank || deleted != fileDeleted
        localChanged = deleted != mineDeleted
        let allDeleted = deleted
        func isDeleted(_ id: UUID, _ stamp: Date) -> Bool { allDeleted[id].map { $0 >= stamp } ?? false }

        let byID = Dictionary(mine.map { ($0.id, $0) }, uniquingKeysWith: { a, _ in a })
        var list: [Any] = []
        var done = Set<UUID>()
        for any in root["items"] as? [Any] ?? [] {
            // 知らない形のものは、触らずに残す
            guard var j = any as? [String: Any], let text = j["id"] as? String, let id = UUID(uuidString: text) else {
                list.append(any)
                continue
            }
            guard done.insert(id).inserted else { fileChanged = true; continue }
            let local = byID[id]
            let stamp = [j["created"], j["modified"]].compactMap { ($0 as? String).flatMap { Self.iso.date(from: $0) } }.max() ?? .distantPast
            if isDeleted(id, max(stamp, local?.stamp ?? .distantPast)) {
                fileChanged = true
                if local != nil { removed.append(id); localChanged = true }
                continue
            }
            if let local, local.stamp > stamp {
                // 手元の方が新しい
                list.append(try Self.json(of: local, thumb: thumbs.load(id)))
                items.append(local)
                fileChanged = true
                continue
            }
            let thumb = j["thumb"] as? String ?? ""
            var take = false
            if let local, stamp == local.stamp {
                items.append(local)
            } else if let item = Self.item(from: j) {
                items.append(item)
                received += 1
                localChanged = true
                take = true
            } else if let local {
                items.append(local)   // 新しい版のアプリが書いたもので、まだ読めない
            }
            if !thumb.isEmpty, take || !thumbs.exists(id) { thumbs.save(id, thumb) }
            // 共有ファイルの中身はそのまま残す（新しい版のアプリが書いた、知らない項目を消さないため）
            if thumb.isEmpty, thumbs.exists(id), let mine = thumbs.load(id) {
                j["thumb"] = mine
                fileChanged = true
            }
            list.append(j)
        }
        for item in mine where !done.contains(item.id) {
            if isDeleted(item.id, item.stamp) {
                removed.append(item.id)
                localChanged = true
                continue
            }
            list.append(try Self.json(of: item, thumb: thumbs.load(item.id)))
            items.append(item)
            fileChanged = true
        }
        items.sort { $0.created > $1.created }

        if fileChanged {
            root["kind"] = Self.kind
            if root["version"] == nil { root["version"] = 1 }
            root["items"] = list
            root["deleted"] = Self.json(of: deleted)
            fileData = try JSONSerialization.data(withJSONObject: root, options: [.sortedKeys, .withoutEscapingSlashes])
        }
    }

    static func deletions(from any: Any?) -> [UUID: Date] {
        var out: [UUID: Date] = [:]
        for d in any as? [[String: Any]] ?? [] {
            guard let id = (d["id"] as? String).flatMap(UUID.init(uuidString:)),
                  let at = (d["at"] as? String).flatMap({ iso.date(from: $0) }) else { continue }
            out[id] = max(at, out[id] ?? at)
        }
        return out
    }

    static func json(of deleted: [UUID: Date]) -> [[String: Any]] {
        deleted.sorted { $0.key.uuidString < $1.key.uuidString }
            .map { ["id": $0.key.uuidString, "at": iso.string(from: $0.value)] }
    }

    private static func item(from j: [String: Any]) -> LibraryItem? {
        var j = j
        j["thumb"] = nil
        guard let data = try? JSONSerialization.data(withJSONObject: j) else { return nil }
        let dec = JSONDecoder()
        dec.dateDecodingStrategy = .iso8601
        do {
            return try dec.decode(LibraryItem.self, from: data)
        } catch {
#if DEBUG
            print("SHARE 読めない 1 件:", error)
#endif
            return nil
        }
    }

    private static func json(of item: LibraryItem, thumb: String?) throws -> [String: Any] {
        let enc = JSONEncoder()
        enc.dateEncodingStrategy = .iso8601
        var j = try JSONSerialization.jsonObject(with: enc.encode(item)) as? [String: Any] ?? [:]
        if let thumb { j["thumb"] = thumb }
        return j
    }
}

final class LibraryShare: ObservableObject {
    static let shared = LibraryShare()
    static let fileName = "FractalStudio Favorites.json"

    @Published private(set) var isOn = false
    @Published private(set) var isBusy = false
    @Published private(set) var lastSync: Date?
    /// いま起きている問題（無ければ nil）。日本語のまま持ち、出すときに T() で訳す
    @Published private(set) var problem: String?
    /// 画面に出す場所の名前
    @Published private(set) var place = ""

    private let store = LibraryStore.shared
    private let queue = DispatchQueue(label: "library.share", qos: .utility)
    private var file: URL?
    private var trying: (url: URL, create: Bool, then: (String?) -> Void)?
    private var running = false
    private var again = false
    private var soon: DispatchWorkItem?
    private var watch: Timer?
    /// 最後に合わせたときの、共有ファイルの大きさと時刻
    private var stamp: String?
    private var brokenSince: Date?

    private static let key = "library.shareFile"

    private init() {}

    /// 起動したときに 1 回呼ぶ
    func start() {
        guard !isOn, file == nil, let saved = UserDefaults.standard.data(forKey: Self.key) else { return }
        guard let url = Self.resolve(saved) else {
            // 相手が見つからない。共有はやめずに、知らせるだけにする
            turnOn(nil)
            problem = "共有ファイルが見つかりません"
            return
        }
        turnOn(url)
        sync()
    }

    private func turnOn(_ url: URL?) {
        file = url
        isOn = true
        place = url.map(Self.describe) ?? ""
        if !store.isSharing { store.setSharing(true) }
        store.onEdit = { [weak self] in self?.poke() }
#if os(macOS)
        // ほかの端末が書き換えたかを、ときどき見る（大きさと時刻だけなので軽い）
        watch?.invalidate()
        watch = Timer.scheduledTimer(withTimeInterval: 10, repeats: true) { [weak self] _ in self?.sync(onlyIfFileChanged: true) }
#endif
    }

    /// 共有を始める。create はこれから作るファイル、そうでなければ既にある共有ファイル。
    /// 1 回目がうまくいったときだけ有効になる。then には、だめだったときの理由を渡す
    func begin(_ url: URL, create: Bool = false, then: @escaping (String?) -> Void) {
        // 合わせる前の一覧を、念のため手元に残しておく
        store.exportAll(to: store.folder.appendingPathComponent("before-share.json"))
        store.setSharing(true)
        trying = (url, create, then)
        sync()
    }

    func end() {
        file = nil
        trying = nil
        again = false
        soon?.cancel()
        soon = nil
        watch?.invalidate()
        watch = nil
        stamp = nil
        brokenSince = nil
        problem = nil
        lastSync = nil
        isOn = false
        store.onEdit = nil
        store.setSharing(false)
        UserDefaults.standard.removeObject(forKey: Self.key)
    }

    /// 手元が変わったので、少し待ってから合わせる
    private func poke() {
        guard isOn else { return }
        soon?.cancel()
        let w = DispatchWorkItem { [weak self] in
            self?.soon = nil
            self?.sync()
        }
        soon = w
        DispatchQueue.main.asyncAfter(deadline: .now() + 1, execute: w)
    }

    /// 変えた直後に別のアプリへ移るときは、待たずに合わせる
    func flush() {
        guard soon != nil else { return }
        soon?.cancel()
        soon = nil
        sync()
    }

    func sync(onlyIfFileChanged: Bool = false) {
        if file == nil, isOn, let u = UserDefaults.standard.data(forKey: Self.key).flatMap({ Self.resolve($0) }) { turnOn(u) }
        guard let url = trying?.url ?? file else { return }
        guard !running else {
            if !onlyIfFileChanged { again = true }
            return
        }
        running = true
        if !onlyIfFileChanged { isBusy = true }
        var job = Job(url: url, items: store.items, deleted: store.deleted, folder: store.folder)
        // 壊れた中身がそのまま 1 分続くなら、書きかけで終わったもの。手元の中身で作り直す
        job.create = trying?.create ?? (brokenSince.map { $0.timeIntervalSinceNow < -60 } ?? false)
#if os(macOS)
        // iOS では、ほかの端末の変更は読みに行って初めて届くので、印が同じでも読む
        if onlyIfFileChanged, problem == nil { job.skipIf = stamp }
#endif
        let revision = store.revision
#if !os(macOS)
        // 変えてすぐホーム画面に戻っても、書き終わるまで動けるようにする
        let task = UIApplication.shared.beginBackgroundTask(withName: "library.share")
#endif
        queue.async {
            let r = job.run()
            DispatchQueue.main.async {
                self.running = false
                if self.isBusy { self.isBusy = false }
                // 待っている間に、共有をやめた・相手を変えたときは捨てる
                if url == (self.trying?.url ?? self.file) { self.finish(r, revision: revision) }
                if self.again {
                    self.again = false
                    self.sync()
                }
#if !os(macOS)
                UIApplication.shared.endBackgroundTask(task)
#endif
            }
        }
    }

    private func finish(_ r: Job.Outcome, revision: Int) {
        let first = trying
        switch r {
        case .same:
            return
        case .failed(let why, let broken):
            brokenSince = broken ? (brokenSince ?? Date()) : nil
            if let first {
                trying = nil
                if !isOn { store.setSharing(false) }
                first.then(why)
            } else {
                problem = why
            }
        case .done(let merge, let newStamp):
            brokenSince = nil
            if let first {
                trying = nil
                guard let saved = Self.remember(first.url) else {
                    if !isOn { store.setSharing(false) }
                    first.then("この場所は覚えておけませんでした。「共有ファイルを開く」で選び直してください")
                    return
                }
                UserDefaults.standard.set(saved, forKey: Self.key)
                turnOn(first.url)
            }
            if problem != nil { problem = nil }
            stamp = newStamp
            lastSync = Date()
            if merge.localChanged {
                if revision == store.revision {
                    store.apply(merge)
                } else {
                    again = true   // 合わせている間に手元が変わった。新しい手元でもう一度
                }
            }
            first?.then(nil)
        }
    }

    // MARK: - 場所を覚える

    /// iOS では、選んだファイルをもう一度開くための「しおり」を残す。macOS では場所の名前で足りる
    /// （しおりはファイルそのものを追うので、クラウドのアプリが置き換えると古い方を指すことがある）
    private static func remember(_ url: URL) -> Data? {
#if os(macOS)
        return Data(url.path.utf8)
#else
        let ok = url.startAccessingSecurityScopedResource()
        defer { if ok { url.stopAccessingSecurityScopedResource() } }
        return try? url.bookmarkData()
#endif
    }

    private static func resolve(_ data: Data) -> URL? {
#if os(macOS)
        return URL(fileURLWithPath: String(decoding: data, as: UTF8.self))
#else
        var stale = false
        guard let url = try? URL(resolvingBookmarkData: data, bookmarkDataIsStale: &stale) else { return nil }
        if stale, let new = remember(url) { UserDefaults.standard.set(new, forKey: key) }
        return url
#endif
    }

    private static func describe(_ url: URL) -> String {
#if os(macOS)
        return (url.path as NSString).abbreviatingWithTildeInPath
#else
        return url.lastPathComponent
#endif
    }

    // MARK: - ファイルを選ぶ

    /// 共有ファイルを作る場所、または既にある共有ファイルを選んで、共有を始める
    func choose(create: Bool, then: @escaping (String?) -> Void) {
#if os(macOS)
        let url: URL?
        if create {
            let p = NSSavePanel()
            p.allowedContentTypes = [.json]
            p.nameFieldStringValue = Self.fileName
            p.directoryURL = Self.cloudFolder
            p.message = T("共有ファイルを作る場所")
            url = p.runModal() == .OK ? p.url : nil
        } else {
            let p = NSOpenPanel()
            p.allowedContentTypes = [.json]
            p.directoryURL = Self.cloudFolder
            url = p.runModal() == .OK ? p.url : nil
        }
        if let url { begin(url, create: create, then: then) }
#else
        let picker: UIDocumentPickerViewController
        if create {
            // 空のファイルを作っておき、選んだ場所へ移す（移した先は、このアプリから読み書きできる）
            let tmp = FileManager.default.temporaryDirectory.appendingPathComponent(Self.fileName)
            guard (try? Data("\n".utf8).write(to: tmp)) != nil else { then("保存に失敗しました"); return }
            picker = UIDocumentPickerViewController(forExporting: [tmp], asCopy: false)
        } else {
            picker = UIDocumentPickerViewController(forOpeningContentTypes: [.json, .data])
        }
        let d = PickerDelegate { [weak self] url in
            self?.pickerDelegate = nil
            if let url { self?.begin(url, create: create, then: then) }
        }
        pickerDelegate = d
        picker.delegate = d
        SaveCenter.topController?.present(picker, animated: true)
#endif
    }

#if os(macOS)
    /// 見つかったクラウドのフォルダ（選ぶ画面を最初に開く場所）
    private static var cloudFolder: URL? {
        let fm = FileManager.default
        let home = fm.homeDirectoryForCurrentUser
        let root = home.appendingPathComponent("Library/CloudStorage")
        let all = (try? fm.contentsOfDirectory(at: root, includingPropertiesForKeys: nil)) ?? []
        for name in ["GoogleDrive", "OneDrive", "Dropbox"] {
            guard let hit = all.first(where: { $0.lastPathComponent.hasPrefix(name) }) else { continue }
            for sub in ["マイドライブ", "My Drive"] {
                let u = hit.appendingPathComponent(sub)
                if fm.fileExists(atPath: u.path) { return u }
            }
            return hit
        }
        let icloud = home.appendingPathComponent("Library/Mobile Documents/com~apple~CloudDocs")
        return fm.fileExists(atPath: icloud.path) ? icloud : nil
    }
#else
    private var pickerDelegate: PickerDelegate?

    private final class PickerDelegate: NSObject, UIDocumentPickerDelegate {
        let done: (URL?) -> Void
        init(_ done: @escaping (URL?) -> Void) { self.done = done }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) { done(urls.first) }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) { done(nil) }
    }
#endif

    // MARK: - 別スレッドでする仕事

    private struct Job {
        enum Outcome {
            case same
            case failed(String, broken: Bool)
            case done(LibraryMerge, stamp: String?)
        }

        let url: URL
        let items: [LibraryItem]
        let deleted: [UUID: Date]
        let folder: URL
        /// 中身が共有ファイルでなくても、作り直してよい
        var create = false
        /// ファイルがこの大きさと時刻のままなら、何もしない
        var skipIf: String?

        private func thumbURL(_ id: UUID) -> URL { folder.appendingPathComponent("\(id.uuidString).png") }

        private func fileStamp() -> String? {
            guard let a = try? FileManager.default.attributesOfItem(atPath: url.path),
                  let size = a[.size] as? NSNumber, let date = a[.modificationDate] as? Date else { return nil }
            return "\(size)/\(date.timeIntervalSince1970)"
        }

        func run() -> Outcome {
            let ok = url.startAccessingSecurityScopedResource()
            defer { if ok { url.stopAccessingSecurityScopedResource() } }
            let io = LibraryMerge.ThumbIO(
                load: { id in Self.encode(thumbURL(id)) },
                save: { id, text in Self.decode(text, to: thumbURL(id)) },
                exists: { id in FileManager.default.fileExists(atPath: thumbURL(id).path) })

            for _ in 0..<3 {
                let before = fileStamp()
                if let skipIf, before == skipIf { return .same }
                var data = Data()
                do {
                    data = try read()
                } catch {
                    // クラウドにつながっていない・消された場所に、勝手に新しく作らない（作るのは共有を始めるときだけ）
                    if !create {
                        let missing = (error as NSError).code == NSFileReadNoSuchFileError || (error as NSError).code == NSFileNoSuchFileError
                        return .failed(missing ? "共有ファイルが見つかりません" : "共有ファイルを読めません", broken: false)
                    }
                }
                var merge: LibraryMerge
                do {
                    merge = try LibraryMerge(items: items, deleted: deleted, file: data, thumbs: io)
                } catch {
                    let broken = error as? LibraryMerge.Failure == .broken
                    guard create, let new = try? LibraryMerge(items: items, deleted: deleted, file: Data(), thumbs: io) else {
                        return .failed(broken ? "共有ファイルの中身が壊れています" : "お気に入りの共有ファイルではありません", broken: broken)
                    }
                    merge = new
                }
                guard let out = merge.fileData else { return .done(merge, stamp: before) }
                // 読んでから書くまでの間に、ほかの端末の変更が届いていたらやり直す
                if fileStamp() != before { continue }
                do {
                    try write(out)
                } catch {
                    return .failed("共有ファイルに書き込めません", broken: false)
                }
                return .done(merge, stamp: fileStamp())
            }
            return .same   // 届き続けているときは、次の機会に合わせる
        }

        /// クラウドのアプリと順番を譲り合いながら読む（まだ届いていない中身は、ここで届くのを待つ）
        private func read() throws -> Data {
            var result: Result<Data, Error> = .failure(CocoaError(.fileReadUnknown))
            var error: NSError?
            NSFileCoordinator().coordinate(readingItemAt: url, options: [], error: &error) { u in
                result = Result { try Data(contentsOf: u) }
            }
            if let error { throw error }
            return try result.get()
        }

        /// 別のファイルを作って置き換えると、クラウドの側では「違うファイル」になり、ほかの端末が
        /// 見失うことがある。同じファイルに上書きする（途中で失敗しても、中身はどの端末にもある）
        private func write(_ data: Data) throws {
            var result: Result<Void, Error> = .failure(CocoaError(.fileWriteUnknown))
            var error: NSError?
            NSFileCoordinator().coordinate(writingItemAt: url, options: [], error: &error) { u in
                result = Result { try data.write(to: u, options: []) }
            }
            if let error { throw error }
            try result.get()
        }

        private static func encode(_ png: URL) -> String? {
            guard let src = CGImageSourceCreateWithURL(png as CFURL, nil),
                  let img = CGImageSourceCreateImageAtIndex(src, 0, nil),
                  let small = LibraryStore.scaled(img, maxWidth: 360) else { return nil }
            let data = NSMutableData()
            guard let dest = CGImageDestinationCreateWithData(data, "public.jpeg" as CFString, 1, nil) else { return nil }
            CGImageDestinationAddImage(dest, small, [kCGImageDestinationLossyCompressionQuality: 0.82] as CFDictionary)
            return CGImageDestinationFinalize(dest) ? (data as Data).base64EncodedString() : nil
        }

        private static func decode(_ text: String, to png: URL) {
            guard text.utf8.count < 4 << 20, let data = Data(base64Encoded: text),
                  let src = CGImageSourceCreateWithData(data as CFData, nil),
                  let img = CGImageSourceCreateImageAtIndex(src, 0, nil),
                  let dest = CGImageDestinationCreateWithURL(png as CFURL, "public.png" as CFString, 1, nil) else { return }
            CGImageDestinationAddImage(dest, img, nil)
            CGImageDestinationFinalize(dest)
        }
    }
}

/// 共有の設定画面
struct LibraryShareView: View {
    @ObservedObject private var l10n = L10n.shared
    @ObservedObject private var share = LibraryShare.shared
    @Environment(\.dismiss) private var dismiss
    @State private var failure: String?

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                Label(T("クラウドで共有"), systemImage: "icloud").font(.headline)
                if share.isOn { onPart } else { offPart }
                if let failure {
                    Text(T(failure)).foregroundColor(.orange)
                }
                HStack {
                    if share.isBusy { ProgressView().controlSize(.small) }
                    Spacer()
                    Button(T("閉じる")) { dismiss() }
                }
            }
            .fixedSize(horizontal: false, vertical: true)
            .padding(20)
        }
#if os(macOS)
        .frame(width: 480, height: 330)
#else
        .presentationDetents([.medium, .large])
#endif
    }

    @ViewBuilder private var offPart: some View {
        Text(T("お気に入りを、ほかのパソコンやスマートフォンと同じ内容に保ちます。クラウドのフォルダに共有ファイルを 1 つ置き、どの端末のアプリもそれに合わせます。"))
        Text(T("1 台目では「共有を始める」で、クラウドのフォルダにファイルを作ります。2 台目からは「共有ファイルを開く」で、同じファイルを選びます。"))
        Text(T("Windows・Mac・iPhone・Android のどれからも使うなら、Google ドライブが向いています。"))
            .foregroundColor(.secondary)
        Button(T("共有を始める（1 台目）…")) { choose(create: true) }.disabled(share.isBusy)
        Button(T("共有ファイルを開く（2 台目から）…")) { choose(create: false) }.disabled(share.isBusy)
    }

    @ViewBuilder private var onPart: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(T("共有ファイル")).font(.caption).foregroundColor(.secondary)
            Text(share.place).textSelection(.enabled)
        }
        if let p = share.problem {
            Text(T(p)).foregroundColor(.orange)
        } else if let t = share.lastSync {
            Text(T("最後に合わせた時刻") + ": " + t.formatted(date: .omitted, time: .standard)).monospacedDigit()
        } else {
            Text(T("合わせています…"))
        }
        Button(T("いますぐ合わせる")) { share.sync() }.disabled(share.isBusy)
        Button(T("この端末での共有をやめる"), role: .destructive) { share.end() }
    }

    private func choose(create: Bool) {
        failure = nil
        share.choose(create: create) { failure = $0 }
    }
}
