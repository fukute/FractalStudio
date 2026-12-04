import SwiftUI

/// タブをまたいで共有する画面の状態。ライブラリはどちらのタブからも同じものを開く
final class AppUI: ObservableObject {
    static let shared = AppUI()
    @Published var showLibrary = false
    private init() {}
}

@main
struct FractalStudioApp: App {
    @ObservedObject private var ui = AppUI.shared

    var body: some Scene {
        WindowGroup("Fractal Studio") {
            ContentView()
                .frame(minWidth: 1150, minHeight: 720)
        }
        .commands {
            CommandGroup(after: .sidebar) {
                Button("ライブラリ…") { ui.showLibrary = true }
                    .keyboardShortcut("l", modifiers: .command)
            }
        }
    }
}

struct ContentView: View {
    @StateObject private var fractal = FractalModel()
    @StateObject private var nature = NatureModel()
    @ObservedObject private var ui = AppUI.shared

    var body: some View {
        TabView {
            FractalView(model: fractal)
                .tabItem { Label("マンデルブロ・ジュリア (2D/3D)", systemImage: "circle.hexagongrid") }
            NatureView(model: nature)
                .tabItem { Label("自然物フラクタル（\(NatureCatalog.all.count)種）", systemImage: "leaf") }
        }
        .padding(.top, 4)
        // シートはタブの外側に1つだけ置く（タブごとに置くと表示が競合する）
        .sheet(isPresented: $ui.showLibrary) {
            LibraryView(model: fractal, nature: nature)
        }
    }
}
