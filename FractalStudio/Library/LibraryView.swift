import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif
import UniformTypeIdentifiers

/// お気に入りの一覧。サムネイルを選んで、そのときの状態をまるごと呼び戻す
struct LibraryView: View {
    @ObservedObject private var l10n = L10n.shared
    @ObservedObject var model: FractalModel
    @ObservedObject var nature: NatureModel
    @ObservedObject var store = LibraryStore.shared
    @ObservedObject private var share = LibraryShare.shared
    @Environment(\.dismiss) private var dismiss

    @State private var search = ""
    @State private var kindFilter = "すべて"
    @State private var selection: UUID?
    @State private var newName = ""
    @State private var sortNewest = true
    @State private var showShare = false
    /// 消してよいか聞いている 1 件（共有しているときだけ聞く）
    @State private var removing: LibraryItem?

    /// 絞り込みの値。保存データの kindName と突き合わせるので日本語のまま持つ
    private let kinds = ["すべて", "平面", "高低差", "3D", "ブッダブロ", "自然物"]
    private let columns = [GridItem(.adaptive(minimum: 190), spacing: 12)]

    private var shown: [LibraryItem] {
        var a = store.items
        if kindFilter != "すべて" { a = a.filter { $0.snapshot.kindName == kindFilter } }
        let q = search.trimmingCharacters(in: .whitespaces).lowercased()
        if !q.isEmpty {
            a = a.filter {
                $0.name.lowercased().contains(q) || $0.note.lowercased().contains(q)
                || $0.snapshot.settings2D.formula.lowercased().contains(q)
                || ($0.snapshot.natureID ?? "").lowercased().contains(q)
            }
        }
        return a.sorted { sortNewest ? $0.created > $1.created : $0.name < $1.name }
    }

    var body: some View {
        VStack(spacing: 0) {
            header
            Divider()
            if store.items.isEmpty {
                VStack(spacing: 8) {
                    Image(systemName: "star").font(.largeTitle).foregroundColor(.secondary)
                    Text(T("まだ保存がありません。気に入った絵が出たら「現在の状態を保存」で追加してください。"))
                        .foregroundColor(.secondary)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                ScrollView {
                    LazyVGrid(columns: columns, spacing: 12) {
                        ForEach(shown) { item in card(item) }
                    }
                    .padding(12)
                }
            }
            Divider()
            footer
        }
#if os(macOS)
        .frame(minWidth: 760, minHeight: 520)
#endif
        .onAppear { share.sync() }
        .sheet(isPresented: $showShare) { LibraryShareView() }
        .alert(T("削除しますか"), isPresented: Binding(get: { removing != nil }, set: { if !$0 { removing = nil } }),
               presenting: removing) { item in
            Button(T("削除"), role: .destructive) { remove(item, asked: true) }
            Button(T("キャンセル"), role: .cancel) {}
        } message: { item in
            Text(item.name + "\n" + T("共有しているほかの端末からも消えます。"))
        }
    }

    // MARK: - 上段

    private var searchField: some View {
        TextField(T("名前・覚え書き・式で検索"), text: $search).textFieldStyle(.roundedBorder)
    }

    private var kindPicker: some View {
        Picker("", selection: $kindFilter) {
            ForEach(kinds, id: \.self) { Text(T($0)).tag($0) }
        }
        .labelsHidden()
    }

    private var countText: some View {
        Text(String(format: T("%d / %d 件"), shown.count, store.items.count)).foregroundColor(.secondary).font(.caption)
    }

    private var header: some View {
        Group {
#if os(macOS)
            HStack {
                searchField.frame(width: 240)
                kindPicker.pickerStyle(.segmented).frame(width: 380)
                Toggle(T("新しい順"), isOn: $sortNewest).checkboxStyle()
                Spacer()
                countText
            }
#else
            // iPhone の幅に収まるように 2 段にする
            VStack(spacing: 8) {
                searchField
                HStack {
                    kindPicker.pickerStyle(.menu)
                    Toggle(T("新しい順"), isOn: $sortNewest).checkboxStyle()
                    Spacer()
                    countText
                }
            }
#endif
        }
        .padding(10)
    }

    // MARK: - 1件ぶんのカード

    private func card(_ item: LibraryItem) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            ZStack {
                Rectangle().fill(Color.black)
                if let t = store.thumbnail(item.id) {
                    Image(platformImage: t).resizable().aspectRatio(contentMode: .fill)
                } else {
                    Image(systemName: "photo").foregroundColor(.secondary)
                }
            }
            .frame(height: 110)
            .clipped()
            .cornerRadius(6)
            .overlay(RoundedRectangle(cornerRadius: 6)
                .stroke(selection == item.id ? Color.accentColor : Color.gray.opacity(0.3),
                        lineWidth: selection == item.id ? 3 : 1))

            Text(item.name).font(.callout).lineLimit(1)
            HStack(spacing: 6) {
                Text(T(item.snapshot.kindName))
                    .font(.caption2).padding(.horizontal, 5).padding(.vertical, 1)
                    .background(Color.accentColor.opacity(0.18)).cornerRadius(4)
                if item.snapshot.magnitude > 1.5 {
                    Text(String(format: "×%.3g", item.snapshot.magnitude))
                        .font(.caption2.monospacedDigit()).foregroundColor(.secondary)
                }
                Spacer()
            }
            if !item.note.isEmpty {
                Text(item.note).font(.caption2).foregroundColor(.secondary).lineLimit(2)
            }
        }
        .padding(6)
        .background(selection == item.id ? Color.accentColor.opacity(0.1) : Color.clear)
        .cornerRadius(8)
        .contentShape(Rectangle())
        .onTapGesture(count: 2) { apply(item) }
        .onTapGesture { selection = item.id }
        .contextMenu {
            Button(T("読み込む")) { apply(item) }
            Button(T("いまの状態で上書き")) {
                store.update(item.id, snapshot: snapshot(), thumbnail: thumbnail())
            }
            Button(T("複製")) { store.duplicate(item.id) }
            Divider()
            Button(T("名前を変える…")) { selection = item.id; newName = item.name }
            Button(T("削除"), role: .destructive) { remove(item) }
        }
    }

    // MARK: - 下段

    private var nameField: some View {
        TextField(T("保存する名前"), text: $newName).textFieldStyle(.roundedBorder)
    }

    private var saveButton: some View {
        Button(T("現在の状態を保存")) {
            let name = newName.trimmingCharacters(in: .whitespaces)
            let s = snapshot()
            let auto = s.natureID.flatMap { NatureCatalog.byID[$0].map { T($0.name) } }
                ?? String(format: "%@ ×%.3g", T(s.kindName), s.magnitude)
            let item = store.add(name: name.isEmpty ? auto : name, snapshot: s, thumbnail: thumbnail())
            selection = item.id
            newName = ""
        }
        .buttonStyle(.borderedProminent)
    }

    /// 選んでいる 1 件への操作
    @ViewBuilder private var selectionButtons: some View {
        if let id = selection, let item = store.items.first(where: { $0.id == id }) {
            Button(T("読み込む")) { apply(item) }
            Button(T("名前を変える")) {
                let n = newName.trimmingCharacters(in: .whitespaces)
                if !n.isEmpty { store.rename(id, to: n); newName = "" }
            }
            Button(T("削除"), role: .destructive) { remove(item) }
        }
    }

    private func remove(_ item: LibraryItem, asked: Bool = false) {
        if share.isOn, !asked { removing = item; return }
        store.remove(item.id)
        if selection == item.id { selection = nil }
    }

    /// クラウドでの共有。いまの状態もここに出す
    private var shareButton: some View {
        Button { showShare = true } label: {
            if !share.isOn {
                Label(T("クラウドで共有…"), systemImage: "icloud")
            } else if share.problem != nil {
                Label(T("共有できていません"), systemImage: "exclamationmark.icloud").foregroundColor(.orange)
            } else {
                Label(T("共有中"), systemImage: "checkmark.icloud")
            }
        }
        .help(T("お気に入りを、ほかの端末と同じ内容に保ちます"))
    }

    private var footer: some View {
        VStack(spacing: 8) {
#if os(macOS)
            HStack {
                nameField.frame(width: 220)
                saveButton
                selectionButtons
                Spacer()
                shareButton
                Button(T("閉じる")) { dismiss() }
            }
#else
            HStack { shareButton; Spacer() }
            HStack { nameField; saveButton }
            HStack {
                selectionButtons
                Spacer()
                Button(T("閉じる")) { dismiss() }
            }
#endif
            HStack {
                Button(T("書き出す（JSON）")) {
                    if let url = ImageSaver.chooseURL(defaultName: "fractal_library.json", type: .json) {
                        if store.exportAll(to: url) { SaveCenter.share([url]) }
                    }
                }
#if os(macOS)
                // ファイルを選ぶ仕組みと、フォルダを開く操作は macOS だけ。
                // iOS / iPadOS では「ファイル」アプリから出し入れする
                Button(T("取り込む（JSON）")) {
                    let p = NSOpenPanel()
                    p.allowedContentTypes = [.json]
                    if p.runModal() == .OK, let url = p.url { store.importFile(url) }
                }
                Button(T("保存先のフォルダを開く")) { NSWorkspace.shared.open(store.folder) }
#endif
                if let e = store.lastError {
                    Text(e).font(.caption).foregroundColor(.orange)
                }
                Spacer()
                Text(T("カードをダブルクリックでも読み込めます")).font(.caption).foregroundColor(.secondary)
            }
        }
        .padding(10)
    }

    // MARK: - 取り出し・あてはめ

    private func snapshot() -> FractalSnapshot {
        var s = model.snapshot()
        if natureIsFront {
            s.natureID = nature.selectedID
            s.natureValues = nature.values
            s.naturePalette = nature.palette
        }
        return s
    }

    private func thumbnail() -> CGImage? {
        natureIsFront ? nature.image : model.image
    }

    /// 自然物タブ側を保存するかどうか。ライブラリを開いたときのタブで決める
    private var natureIsFront: Bool { AppUI.shared.tab == .nature }

    private func apply(_ item: LibraryItem) {
        if let id = item.snapshot.natureID {
            nature.selectedID = id
            if let v = item.snapshot.natureValues { nature.values = v }
            if let p = item.snapshot.naturePalette { nature.palette = p }
            AppUI.shared.tab = .nature
        } else {
            model.apply(item.snapshot)
            AppUI.shared.tab = .fractal
        }
        dismiss()
    }
}
