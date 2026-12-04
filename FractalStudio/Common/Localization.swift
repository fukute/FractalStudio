import Foundation
import SwiftUI

/// 表示言語。
/// 日本語の文字列をそのまま辞書のキーにしているので、
/// enum の raw 値や配色名（保存データの識別子）を変えずに表示だけ訳せる。
enum AppLanguage: String, CaseIterable, Identifiable {
    case ja
    case en
    var id: String { rawValue }
    /// 言語選択メニューに出す名前（その言語自身の表記）
    var nativeName: String {
        switch self {
        case .ja: return "日本語"
        case .en: return "English"
        }
    }
}

/// 表示言語の保持。変更するとこれを監視している画面が描き直される
final class L10n: ObservableObject {
    static let shared = L10n()
    private static let key = "appLanguage"

    @Published var lang: AppLanguage {
        didSet { UserDefaults.standard.set(lang.rawValue, forKey: L10n.key) }
    }

    private init() {
        if let s = UserDefaults.standard.string(forKey: L10n.key),
           let l = AppLanguage(rawValue: s) {
            lang = l
        } else {
            // 初回は OS の言語に合わせる。日本語以外は英語にする
            let pref = Locale.preferredLanguages.first ?? "en"
            lang = pref.hasPrefix("ja") ? .ja : .en
        }
    }
}

/// 日本語の文字列を現在の表示言語に訳す。
/// 訳が無いときは元の文字列をそのまま返すので、未翻訳でも画面は壊れない。
func T(_ ja: String) -> String {
    if L10n.shared.lang == .ja { return ja }
    return LocalizationTable.en[ja] ?? ja
}

/// 書式文字列用。`T(format:)` した結果に値を当てはめる
func TF(_ ja: String, _ args: CVarArg...) -> String {
    String(format: T(ja), arguments: args)
}
