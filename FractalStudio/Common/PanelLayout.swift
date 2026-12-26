//  設定パネルの出し方（全プラットフォーム共通）
//
//  窓が広いときは、これまでどおり左に並べて置く。
//  窓が狭いとき（iPhone、縦向きの iPad、小さくした窓）は絵の上に重ね、
//  左上のアイコンから引き出す。
//
//  どちらの場合も、出し入れは同じアイコン 1 つで行う。
//
import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif

/// 左の設定パネルと本体を並べる。狭いときは引き出し式になる
struct PanelLayout<Panel: View, Content: View>: View {
    /// パネルの幅（広いときの固定幅）
    let panelWidth: CGFloat
    /// 本体に最低限ほしい幅。これを下回ると引き出し式に切り替える
    var contentMinWidth: CGFloat = 420
    @Binding var isOpen: Bool

    /// パネルの中身。引数は「窓が広いかどうか」。
    /// 狭いときは、広いときに右側へ出していた物もここへまとめる
    @ViewBuilder var panel: (Bool) -> Panel
    /// 本体。引数は「窓が広いかどうか」。重ねる表示の出し方を変えるのに使う
    @ViewBuilder var content: (Bool) -> Content

    var body: some View {
        GeometryReader { geo in
            let wide = geo.size.width >= panelWidth + contentMinWidth
            Group {
                if wide {
                    HStack(spacing: 0) {
                        if isOpen {
                            panel(true)
                                .frame(width: panelWidth)
                                .transition(.move(edge: .leading))
                            Divider()
                        }
                        content(true)
                    }
                } else {
                    ZStack(alignment: .leading) {
                        content(false)
                        if isOpen {
                            // 絵を暗くして、どこを触っても閉じられるようにする
                            Color.black.opacity(0.45)
                                .ignoresSafeArea()
                                .onTapGesture { withAnimation(.easeOut(duration: 0.2)) { isOpen = false } }
                            panel(false)
                                .frame(width: min(panelWidth, max(240, geo.size.width - 52)))
                                .background(PanelBackground())
                                .transition(.move(edge: .leading))
                        }
                    }
                }
            }
            // 広い⇔狭いが変わったら、それらしい初期状態に戻す
            .onAppear { isOpen = wide }
            .onChange(of: wide) { nowWide in
                withAnimation(.easeOut(duration: 0.2)) { isOpen = nowWide }
            }
        }
    }
}

/// 引き出したときのパネルの下地（絵が透けないように）
private struct PanelBackground: View {
    var body: some View {
#if os(macOS)
        Color(white: 0.13)
#else
        Color(UIColor.systemBackground)
#endif
    }
}

/// パネルを出し入れするアイコン。絵の左上に重ねて置く
struct PanelToggleButton: View {
    @Binding var isOpen: Bool

    var body: some View {
        Button {
            withAnimation(.easeOut(duration: 0.2)) { isOpen.toggle() }
        } label: {
            Image(systemName: isOpen ? "sidebar.left" : "slider.horizontal.3")
                .font(.system(size: 15, weight: .medium))
                .frame(width: 30, height: 30)
                .background(Color.black.opacity(0.55))
                .clipShape(RoundedRectangle(cornerRadius: 7))
                .foregroundColor(.white)
        }
        .buttonStyle(.borderless)
        .keyboardShortcut("\\", modifiers: .command)
        .help(T("設定パネルの表示・非表示（⌘\\）"))
    }
}

/// 絵の上に重ねる情報。狭いときは 1 行にたたみ、触ると開く
struct CanvasInfoOverlay: View {
    let lines: [InfoLine]
    let compactSummary: String
    @Binding var expanded: Bool
    /// 窓が狭いかどうか（狭いときだけたたむ）
    let compact: Bool

    struct InfoLine: Identifiable {
        let id = UUID()
        let text: String
        var color: Color = .white
    }

    var body: some View {
        Group {
            if compact && !expanded {
                Text(compactSummary)
                    .lineLimit(1)
            } else {
                VStack(alignment: .leading, spacing: 3) {
                    ForEach(lines) { l in
                        Text(l.text).foregroundColor(l.color)
                    }
                }
            }
        }
        .font(.system(size: compact ? 10 : 11, design: .monospaced))
        .foregroundColor(.white)
        .lineLimit(compact ? nil : 3)
        .frame(maxWidth: compact ? (expanded ? 260 : nil) : 560, alignment: .leading)
        .padding(.horizontal, 7)
        .padding(.vertical, 5)
        .background(Color.black.opacity(0.55))
        .cornerRadius(6)
        .contentShape(Rectangle())
        .onTapGesture {
            if compact { withAnimation(.easeOut(duration: 0.15)) { expanded.toggle() } }
        }
        // たたんでいるときは触って開けるようにし、開いているときは絵の操作を邪魔しない
        .allowsHitTesting(compact)
    }
}
