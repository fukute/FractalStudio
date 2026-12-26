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
            // Slider の step: は使わない。macOS では刻みの数だけ目盛りが作られ、
            // 乱数シード（0〜99999）では 10 万本になって画面ごと固まる（AppKit で描く古い macOS で特に重い）。
            // 刻みは clampedBinding の側で丸める
            Slider(value: clampedBinding, in: range)
        }
    }

    /// 手入力で範囲外の値を入れてもスライダーは範囲内で表示
    private var clampedBinding: Binding<Double> {
        Binding(get: { min(max(value, range.lowerBound), range.upperBound) },
                set: { let v = Self.snap($0, range, step); if v != value { value = v } })
    }

    /// 下限から数えて step の倍数に丸める（範囲からははみ出さない）
    static func snap(_ v: Double, _ range: ClosedRange<Double>, _ step: Double?) -> Double {
        guard let step, step > 0 else { return v }
        let n = ((v - range.lowerBound) / step).rounded()
        return min(range.upperBound, max(range.lowerBound, range.lowerBound + n * step))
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
