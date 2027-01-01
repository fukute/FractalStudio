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
            ZStack(alignment: .leading) {
                // 本体は、広いときも狭いときも必ずここに 1 つだけ置く。
                // 場合分けの中に別々に置くと、起動直後や端末を回したときに描画ビューが作り直され、
                // 古いほうの大きさで計算した絵が出てしまう
                content(wide)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .padding(.leading, wide && isOpen ? panelWidth + 1 : 0)
                if isOpen && !wide {
                    // 絵を暗くして、どこを触っても閉じられるようにする
                    Color.black.opacity(0.45)
                        .ignoresSafeArea()
                        .onTapGesture { withAnimation(.easeOut(duration: 0.2)) { isOpen = false } }
                }
                // パネルは、閉じている間も画面の外に置いておく。
                // 消してしまうと、開き直すたびにいちばん上まで戻ってしまう
                let width = wide ? panelWidth : min(panelWidth, max(240, geo.size.width - 52))
                HStack(spacing: 0) {
                    panel(wide).frame(width: width)
                    if wide { Divider() }
                }
                .background(PanelBackground().opacity(wide ? 0 : 1))
                .offset(x: isOpen ? 0 : -(width + 60))
                .allowsHitTesting(isOpen)
                .accessibilityHidden(!isOpen)
            }
            // 広い⇔狭いが変わったら、それらしい初期状態に戻す
            .onAppear { isOpen = wide }
#if !os(macOS)
            .onChange(of: isOpen) { open in
                // 見えなくなった欄に、キーボードが出たままにならないように
                if !open { UIApplication.shared.sendAction(#selector(UIResponder.resignFirstResponder), to: nil, from: nil, for: nil) }
            }
#endif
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

/// 情報（座標・計算方式・進み具合など）を出し入れする小さな三角。絵の右上に置く
struct InfoToggleButton: View {
    @Binding var isOpen: Bool

    var body: some View {
        Button {
            withAnimation(.easeOut(duration: 0.15)) { isOpen.toggle() }
        } label: {
            Image(systemName: isOpen ? "arrowtriangle.up.fill" : "arrowtriangle.down.fill")
                .font(.system(size: 11))
                .frame(width: 30, height: 30)
                .background(Color.black.opacity(0.55))
                .clipShape(RoundedRectangle(cornerRadius: 7))
                .foregroundColor(.white)
        }
        .buttonStyle(.borderless)
        .keyboardShortcut("i", modifiers: .command)
        .help(T("情報の表示・非表示（⌘I）"))
    }
}

/// 絵の上に重ねる情報。いちばん上に進み具合、その下に座標などを並べる
struct CanvasInfoOverlay: View {
    let lines: [InfoLine]
    /// 状態の文（標本の数、かかった時間、保存の結果など）
    let status: String
    let isBusy: Bool
    /// 進み具合（0〜1）。分からないときは nil
    let progress: Double?
    /// 窓が狭いかどうか（狭いときは幅を抑える）
    let compact: Bool

    struct InfoLine: Identifiable {
        let id = UUID()
        let text: String
        var color: Color = .white
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            if let p = progress {
                HStack(spacing: 8) {
                    ProgressBar(value: p, color: .yellow)
                    Text(percentText(p))
                }
            } else if isBusy, status != T("計算中…") {
                Text(T("計算中…"))
            }
            if !status.isEmpty {
                Text(status).foregroundColor(.yellow)
            }
            ForEach(lines) { l in
                Text(l.text).foregroundColor(l.color)
            }
        }
        .font(.system(size: compact ? 10 : 11, design: .monospaced))
        .foregroundColor(.white)
        .fixedSize(horizontal: false, vertical: true)
        .frame(maxWidth: compact ? 300 : 480, alignment: .leading)
        .padding(.horizontal, 7)
        .padding(.vertical, 5)
        .background(Color.black.opacity(0.55))
        .cornerRadius(6)
        // 情報の上からでも絵を動かせるように、触っても素通しにする
        .allowsHitTesting(false)
    }
}

/// 進み具合の棒。
/// OS の ProgressView は、macOS では色を付けるのに GPU の画像処理を使うことがあり、
/// Intel Mac で動かない疑いがあるので、四角を 2 つ重ねるだけの簡単なものを使う
struct ProgressBar: View {
    let value: Double
    var color: Color = .accentColor

    var body: some View {
        GeometryReader { geo in
            ZStack(alignment: .leading) {
                Capsule().fill(Color.gray.opacity(0.4))
                Capsule().fill(color)
                    .frame(width: max(4, geo.size.width * min(1, max(0, value))))
            }
        }
        .frame(height: 4)
    }
}

func percentText(_ p: Double) -> String { String(format: "%d%%", Int(min(1, max(0, p)) * 100)) }
