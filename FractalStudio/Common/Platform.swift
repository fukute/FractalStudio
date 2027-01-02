//  macOS と iOS / iPadOS の差を埋める
//
//  画面も計算も同じコードを使い、OS ごとに違うのはここに集める。
//  macOS 側の書き方は変えていないので、これまでどおりに動く。
//
import SwiftUI

#if os(macOS)
import AppKit
typealias PlatformImage = NSImage
typealias PlatformColor = NSColor
#else
import UIKit
typealias PlatformImage = UIImage
typealias PlatformColor = UIColor
#endif

// ======================================================================
//  画面用の計算に使う量の上限
//
//  iPhone / iPad は画素が細かいわりに計算が遅く、メモリも少ない。画面の画素を
//  そのまま計算すると、切り替えのたびに待たされ、古い iPad ではメモリが足りずに
//  落ちる。書き出しはそれより多く使うが、メモリに収まる量で止める。
//  macOS は従来どおり。
// ======================================================================
enum RenderBudget {
#if os(macOS)
    /// 画面に出す絵の画素数
    static let displayPixels = Int.max
    /// なめらか仕上げの標本数
    static let aaSamples = 40_000_000
    /// 高低差の地形の点数
    static let reliefCells = 24_000_000
    /// 高低差のまわりの地形 1 枚の点の数の上限
    static let outerCells = 3_000_000
    /// すぐに出す下絵の画素数
    static let quickPixels = 500_000
    /// 静止画の書き出しの、地形の点数と、平面の標本数
    static let exportCells = 24_000_000
    static let exportSamples = 40_000_000
    /// 動画の書き出しの、地形の点数
    static let movieCells = 24_000_000
#else
    private static let small = ProcessInfo.processInfo.physicalMemory < 3_500_000_000
        || ProcessInfo.processInfo.activeProcessorCount < 4
    static let displayPixels = small ? 1_000_000 : 1_600_000
    static let aaSamples = small ? 4_000_000 : 7_000_000
    static let reliefCells = small ? 1_000_000 : 2_500_000
    static let outerCells = small ? 700_000 : 1_500_000
    static let quickPixels = small ? 100_000 : 200_000
    private static let roomy = ProcessInfo.processInfo.physicalMemory > 5_000_000_000
    static let exportCells = small ? 2_500_000 : (roomy ? 12_000_000 : 6_000_000)
    static let exportSamples = small ? 9_000_000 : (roomy ? 34_000_000 : 17_000_000)
    static let movieCells = small ? 1_500_000 : 4_000_000
#endif

    /// 縦横比を保って、画素数が limit に収まる大きさにする
    static func fit(_ w: Int, _ h: Int, limit: Int) -> (Int, Int) {
        let n = Double(w) * Double(h)
        guard n > Double(limit) else { return (w, h) }
        let k = (Double(limit) / n).squareRoot()
        return (max(16, Int(Double(w) * k)), max(16, Int(Double(h) * k)))
    }
}

// ======================================================================
//  クリックに添える修飾キー
//
//  AppKit の NSEvent.ModifierFlags をそのまま持ち回ると iOS で使えないので、
//  必要な 4 つだけを自前で持つ。
// ======================================================================
struct ClickModifiers: OptionSet {
    let rawValue: Int

    static let shift   = ClickModifiers(rawValue: 1 << 0)
    static let option  = ClickModifiers(rawValue: 1 << 1)   // iPad では長押しに割り当てる
    static let command = ClickModifiers(rawValue: 1 << 2)
    static let control = ClickModifiers(rawValue: 1 << 3)

    init(rawValue: Int) { self.rawValue = rawValue }

#if os(macOS)
    init(_ f: NSEvent.ModifierFlags) {
        var v = 0
        if f.contains(.shift)   { v |= ClickModifiers.shift.rawValue }
        if f.contains(.option)  { v |= ClickModifiers.option.rawValue }
        if f.contains(.command) { v |= ClickModifiers.command.rawValue }
        if f.contains(.control) { v |= ClickModifiers.control.rawValue }
        self.init(rawValue: v)
    }
#else
    init(_ f: UIKeyModifierFlags) {
        var v = 0
        if f.contains(.shift)    { v |= ClickModifiers.shift.rawValue }
        if f.contains(.alternate){ v |= ClickModifiers.option.rawValue }
        if f.contains(.command)  { v |= ClickModifiers.command.rawValue }
        if f.contains(.control)  { v |= ClickModifiers.control.rawValue }
        self.init(rawValue: v)
    }
#endif
}

// ======================================================================
//  画面部品の見た目
//
//  SwiftUI には OS 片方にしか無い指定がある。ここで振り分ける。
// ======================================================================

/// 絵の上に重ねるズーム操作のボタンに使う絵記号。
/// 指で押す iPhone / iPad では、押しやすいように当たり判定を広げる
struct ZoomBarIcon: View {
    let name: String
#if os(macOS)
    private let side: CGFloat = 18
#else
    private let side: CGFloat = 30
#endif

    var body: some View {
        Image(systemName: name)
            .frame(width: side, height: side)
            .contentShape(Rectangle())
    }
}

extension View {
    /// チェックボックス。macOS は本物のチェックボックス、
    /// iOS / iPadOS にはその見た目が無いので、押して切り替わるボタンにする
    /// （スイッチは横に長く、1 行に並べる道具としては大きすぎるため）
    @ViewBuilder
    func checkboxStyle() -> some View {
#if os(macOS)
        self.toggleStyle(.checkbox)
#else
        self.toggleStyle(.button)
#endif
    }
}

// ======================================================================
//  画像
// ======================================================================
extension PlatformImage {
    /// CGImage から作る
    static func from(cgImage: CGImage) -> PlatformImage {
#if os(macOS)
        return NSImage(cgImage: cgImage, size: CGSize(width: cgImage.width, height: cgImage.height))
#else
        return UIImage(cgImage: cgImage)
#endif
    }

    /// ファイルから読む
    static func load(contentsOf url: URL) -> PlatformImage? {
#if os(macOS)
        return NSImage(contentsOf: url)
#else
        guard let d = try? Data(contentsOf: url) else { return nil }
        return UIImage(data: d)
#endif
    }

    /// 中の CGImage を取り出す
    var cg: CGImage? {
#if os(macOS)
        return cgImage(forProposedRect: nil, context: nil, hints: nil)
#else
        return cgImage
#endif
    }
}

extension Image {
    /// SwiftUI の Image にする
    init(platformImage img: PlatformImage) {
#if os(macOS)
        self.init(nsImage: img)
#else
        self.init(uiImage: img)
#endif
    }
}

// ======================================================================
//  色
// ======================================================================
extension RGB {
    /// SwiftUI の Color から 0〜1 の sRGB を取り出す
    init(platformColor c: Color) {
#if os(macOS)
        let ns = NSColor(c).usingColorSpace(.sRGB) ?? NSColor.black
        self.init(Float(ns.redComponent), Float(ns.greenComponent), Float(ns.blueComponent))
#else
        var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0, a: CGFloat = 0
        UIColor(c).getRed(&r, green: &g, blue: &b, alpha: &a)
        self.init(Float(r), Float(g), Float(b))
#endif
    }
}

// ======================================================================
//  書き出し先
//
//  macOS は保存ダイアログを出す。iOS / iPadOS にはその仕組みが無いので、
//  アプリの「書類」フォルダに書く。Info.plist で
//  UIFileSharingEnabled と LSSupportsOpeningDocumentsInPlace を立ててあるので、
//  「ファイル」アプリから取り出せる。
// ======================================================================
enum PlatformPaths {
    /// 書き出したものを置く場所
    static var documents: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSTemporaryDirectory())
    }

    /// 同じ名前があったら 2, 3… を付ける
    static func uniqueURL(name: String) -> URL {
        let base = documents
        let ext = (name as NSString).pathExtension
        let stem = (name as NSString).deletingPathExtension
        var url = base.appendingPathComponent(name)
        var n = 2
        while FileManager.default.fileExists(atPath: url.path) {
            url = base.appendingPathComponent("\(stem) \(n).\(ext)")
            n += 1
        }
        return url
    }
}

// ======================================================================
//  保存の進み具合と、保存したものの渡し先
//
//  macOS は保存ダイアログで場所を選ぶので、ここでは何もしない。
//  iOS / iPadOS は「書類」フォルダに書くだけだと、保存できたことも置き場所も分からない。
//  作っている間は画面の上に知らせを出し、できたら共有の画面を出して、
//  「画像を保存」（写真）・「"ファイル"に保存」・AirDrop などを選べるようにする。
// ======================================================================
final class SaveCenter: ObservableObject {
    static let shared = SaveCenter()

    /// いま画面の上に出している知らせ
    @Published private(set) var message: String?
    /// 画像を作っている最中（保存ボタンを続けて押せないようにする）
    @Published private(set) var busy = false
    /// 0〜1 の進み具合（分からないうちは nil）
    @Published private(set) var progress: Double?
    private var ticket = 0
    private var title = ""
    private var token: CancelToken?
    private init() {}

    /// token を渡すと、途中でやめられて、進み具合も出る
    func begin(_ text: String, token: CancelToken? = nil) {
        ticket += 1
        busy = true
        title = text
        message = text
        progress = nil
        self.token = token
        let mine = ticket
        token?.report = { p in
            DispatchQueue.main.async { [weak self] in
                guard let self, self.ticket == mine, self.busy else { return }
                self.progress = p
                self.message = self.title + String(format: " %d%%", Int(p * 100))
            }
        }
#if !os(macOS)
        // 作っている間に画面が消えると、アプリごと止められて終わらない
        UIApplication.shared.isIdleTimerDisabled = true
#endif
    }

    var canCancel: Bool { busy && token != nil }
    func cancel() { token?.cancel() }

    /// 保存が終わった。urls が空なら失敗
    func finish(_ urls: [URL], failure: String) {
        ticket += 1
        busy = false
        progress = nil
        let stopped = token?.isCancelled ?? false
        token = nil
#if !os(macOS)
        UIApplication.shared.isIdleTimerDisabled = false
#endif
        if stopped { message = nil; return }
        guard urls.isEmpty else {
            message = nil
            SaveCenter.share(urls)
            return
        }
        message = failure
#if os(macOS)
        // 下の小さな文字だけでは気づきにくいので、失敗したときは窓で知らせる
        let a = NSAlert()
        a.alertStyle = .warning
        a.messageText = failure
        a.runModal()
#endif
        let mine = ticket
        DispatchQueue.main.asyncAfter(deadline: .now() + 5) { [weak self] in
            if self?.ticket == mine { self?.message = nil }
        }
    }

#if !os(macOS)
    /// いちばん手前に出ている画面。シートが出ているときは、その上に出せるようにする
    static var topController: UIViewController? {
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        guard let scene = scenes.first(where: { $0.activationState == .foregroundActive }) ?? scenes.first,
              var top = (scene.windows.first(where: { $0.isKeyWindow }) ?? scene.windows.first)?.rootViewController else { return nil }
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        return top
    }
#endif

    /// 共有の画面を出す（iOS / iPadOS だけ）
    static func share(_ urls: [URL]) {
#if !os(macOS)
        guard !urls.isEmpty, let top = topController else { return }
        let vc = UIActivityViewController(activityItems: urls, applicationActivities: nil)
        // iPad は吹き出しになるので、出どころを決めておく（決めないと落ちる）
        if let pop = vc.popoverPresentationController, let v = top.view {
            pop.sourceView = v
            pop.sourceRect = CGRect(x: v.bounds.midX, y: v.bounds.midY, width: 1, height: 1)
            pop.permittedArrowDirections = []
        }
        top.present(vc, animated: true)
#endif
    }
}

/// 画面の上に出す「作っています」の知らせ
struct SaveBanner: View {
    @ObservedObject private var center = SaveCenter.shared

    var body: some View {
        if let text = center.message {
            HStack(spacing: 10) {
                if center.busy { ProgressView().controlSize(.small) }
                Text(text).font(.callout.monospacedDigit())
                if center.canCancel {
                    Button(T("中断")) { center.cancel() }.font(.callout.bold())
                }
            }
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .background(.regularMaterial, in: Capsule())
            .shadow(radius: 6)
            .padding(.top, 10)
            .allowsHitTesting(center.canCancel)
        }
    }
}
