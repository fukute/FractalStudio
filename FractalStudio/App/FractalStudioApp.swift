import SwiftUI

/// タブをまたいで共有する画面の状態。ライブラリはどちらのタブからも同じものを開く
final class AppUI: ObservableObject {
    static let shared = AppUI()

    enum Tab: Hashable { case fractal, nature }

    /// いま開いているタブ。ライブラリに保存するとき、どちらの状態を保存するかはこれで決める
    @Published var tab: Tab = .fractal
    @Published var showLibrary = false
    private init() {}
}

@main
struct FractalStudioApp: App {
    @ObservedObject private var ui = AppUI.shared
    @ObservedObject private var l10n = L10n.shared

    var body: some Scene {
        WindowGroup("Fractal Studio") {
#if os(macOS)
            ContentView()
                .frame(minWidth: 1150, minHeight: 720)
#else
            // iPhone / iPad では画面の大きさに合わせる
            ContentView()
#endif
        }
        .commands {
            CommandGroup(after: .sidebar) {
                Button(T("ライブラリ…")) { ui.showLibrary = true }
                    .keyboardShortcut("l", modifiers: .command)
                Divider()
                // 表示言語の切り替え
                Picker(T("言語"), selection: Binding(
                    get: { l10n.lang },
                    set: { l10n.lang = $0 })) {
                    ForEach(AppLanguage.allCases) { Text($0.nativeName).tag($0) }
                }
            }
        }
    }
}

struct ContentView: View {
#if DEBUG
    /// 保存の動きを確かめる（.github/workflows の ios.yml と check.yml が使う）
    private func saveTest() async {
        guard let what = ProcessInfo.processInfo.environment["FSX_SAVETEST"] else { return }
        try? await Task.sleep(nanoseconds: 6_000_000_000)
        if what == "nature" {
            ui.tab = .nature
            try? await Task.sleep(nanoseconds: 5_000_000_000)
            nature.save()
        } else if what == "large" {
            // いちばん大きい絵（4096×4096）を、深い所の高低差で書き出す
            fractal.mode = .relief
            fractal.region = Region2D(cx: "-0.743643887037158704752", cy: "0.131825904205311970493", scale: 1e-8)
            fractal.reliefCamera = Camera3D(tx: 0, ty: 0, tz: 0.05, distance: 0.9, yaw: 0.4, pitch: 0.8, fov: 45)
            fractal.stillSize = .square4k
            try? await Task.sleep(nanoseconds: 9_000_000_000)
            fractal.saveStillImage()
        } else if what == "relief" {
            // 高低差に近づいて、ほぼ真上から見る（細かい地形の計算と、真下のざらつきの確認）
            fractal.mode = .relief
            fractal.region = Region2D(-0.7436, 0.1318, 0.02)
            fractal.reliefCamera = Camera3D(tx: 0, ty: 0, tz: 0.05, distance: 1.1, yaw: 0.5, pitch: 1.3, fov: 45)
            try? await Task.sleep(nanoseconds: 9_000_000_000)
            fractal.saveStillImage()
        } else if what == "buddha" {
            // 3 層のブッダブロで、グラデーションを選ぶとそのまま色が変わるか
            fractal.mode = .buddha
            try? await Task.sleep(nanoseconds: 6_000_000_000)
            fractal.pickGradient(GradientPalette.named("炎"))
            print("BUDDHA", fractal.buddha.gradientOn)
            fflush(stdout)
        } else if what == "share" {
            // Windows / Linux 版が書いた共有ファイルを開き、こちらの 1 件を足して書き戻す
            let env = ProcessInfo.processInfo.environment
            let store = LibraryStore.shared
            store.add(name: "Mac から", snapshot: fractal.snapshot(), thumbnail: fractal.image)
            LibraryShare.shared.begin(URL(fileURLWithPath: env["FSX_SHAREFILE"] ?? "")) { why in
                print("SHARE 結果", why ?? "ok", store.items.count, "件")
                for item in store.items {
                    print("SHARE", item.name, item.snapshot.kindName, String(format: "%.6g", item.snapshot.magnitude),
                          "絵", store.thumbnail(item.id)?.cg?.width ?? 0)
                }
                fflush(stdout)
            }
            try? await Task.sleep(nanoseconds: 3_000_000_000)
            ui.showLibrary = true
        } else if what == "movie" {
            fractal.anim.width = 320
            fractal.anim.height = 240
            fractal.anim.duration = 1
            var deep = fractal.region
            deep.scale /= 4
            fractal.keyframes2D = [fractal.region, deep]
            fractal.exportAnimation()
        } else {
            fractal.saveStillImage()
        }
    }
#endif

    @Environment(\.scenePhase) private var scenePhase
    @StateObject private var fractal = FractalModel()
    @StateObject private var nature = NatureModel()
    @ObservedObject private var ui = AppUI.shared
    @ObservedObject private var l10n = L10n.shared

    var body: some View {
        TabView(selection: $ui.tab) {
            FractalView(model: fractal)
                .tabItem { Label(T("マンデルブロ・ジュリア (2D/3D)"), systemImage: "circle.hexagongrid") }
                .tag(AppUI.Tab.fractal)
            NatureView(model: nature)
                .tabItem { Label(String(format: T("自然物フラクタル（%d種）"), NatureCatalog.all.count), systemImage: "leaf") }
                .tag(AppUI.Tab.nature)
        }
        .padding(.top, 4)
        // シートはタブの外側に1つだけ置く（タブごとに置くと表示が競合する）
        .sheet(isPresented: $ui.showLibrary) {
            LibraryView(model: fractal, nature: nature)
        }
        .overlay(alignment: .top) { SaveBanner() }
        // お気に入りの共有。別のアプリから戻ってきたときは、ほかの端末で変わっているかもしれない
        .onAppear { LibraryShare.shared.start() }
        .onChange(of: scenePhase) { phase in
            if phase == .active { LibraryShare.shared.sync(onlyIfFileChanged: true) } else { LibraryShare.shared.flush() }
        }
#if DEBUG
        .task { await saveTest() }
#endif
    }
}
