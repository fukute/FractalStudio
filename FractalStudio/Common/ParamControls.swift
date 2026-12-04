import SwiftUI

/// スライダー＋手入力のパラメータ行
struct ParamRow: View {
    let label: String
    @Binding var value: Double
    let range: ClosedRange<Double>
    var step: Double? = nil
    var digits: Int = 3

    var body: some View {
        VStack(alignment: .leading, spacing: 1) {
            HStack(alignment: .top) {
                Text(label).font(.caption)
                    .lineLimit(2)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .leading)
                TextField("", value: $value, format: .number.precision(.fractionLength(0...digits)).grouping(.never))
                    .textFieldStyle(.roundedBorder)
                    .multilineTextAlignment(.trailing)
                    .font(.caption.monospacedDigit())
                    .frame(width: 86)
            }
            if let step {
                Slider(value: clampedBinding, in: range, step: step)
            } else {
                Slider(value: clampedBinding, in: range)
            }
        }
    }

    /// 手入力で範囲外の値を入れてもスライダーは範囲内で表示
    private var clampedBinding: Binding<Double> {
        Binding(get: { min(max(value, range.lowerBound), range.upperBound) },
                set: { value = $0 })
    }
}

func intBinding(_ b: Binding<Int>) -> Binding<Double> {
    Binding(get: { Double(b.wrappedValue) }, set: { b.wrappedValue = Int($0.rounded()) })
}

/// 高精度の数値入力欄（座標用）
struct NumberField: View {
    let label: String
    @Binding var value: Double
    var body: some View {
        HStack {
            Text(label).font(.caption).frame(width: 44, alignment: .leading)
            TextField("", value: $value, format: .number.precision(.significantDigits(1...17)).grouping(.never))
                .textFieldStyle(.roundedBorder)
                .font(.caption.monospacedDigit())
        }
    }
}
