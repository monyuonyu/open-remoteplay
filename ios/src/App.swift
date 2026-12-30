import SwiftUI

@main
struct OpenRemoteplay: App {
    var body: some Scene { WindowGroup { Home().preferredColorScheme(.dark) } }
}

struct Home: View {
    @State private var saved = Saved.load()
    @State private var message = ""
    @State private var busy = false
    @State private var playing = CommandLine.arguments.contains("-play")
    @State private var consoles: [RPConsole] = []
    @State private var choosing = false
    @State private var signingIn = false
    @State private var typingPin = false
    @State private var chosen: RPConsole?
    @State private var typed = ""
    @Environment(\.openURL) private var openURL

    private let rates = [2000: "最小（2 Mbps まで・30コマ）", 8000: "通信量を抑える（8 Mbps まで）", 15000: "標準（15 Mbps まで）", 30000: "高画質・低遅延（30 Mbps まで）"]

    var body: some View {
        VStack(spacing: 18) {
            Text("PS5 リモートプレイ").font(.largeTitle.bold())
            Text(message).foregroundStyle(.secondary).multilineTextAlignment(.center)
            if busy { ProgressView() }
            if saved.registered {
                Button("\(saved.name.isEmpty ? "PS5" : saved.name) で遊ぶ") { playing = true }.buttonStyle(.borderedProminent)
                Picker("画質", selection: $saved.kbps) {
                    ForEach(rates.keys.sorted(), id: \.self) { Text(rates[$0]!).tag($0) }
                }.onChange(of: saved.kbps) { _ in saved.store() }
            }
            Button("PS5 を登録する") {
                if saved.account == nil { signingIn = true } else { findConsoles() }
            }.buttonStyle(.bordered)
        }
        .controlSize(.large).disabled(busy).padding()
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .fullScreenCover(isPresented: $playing) {
            Game(saved: saved) { text in
                message = text
                saved = Saved.load()
                playing = false
            }
        }
        .sheet(isPresented: $signingIn) { signIn }
        .confirmationDialog("登録する PS5", isPresented: $choosing, titleVisibility: .visible) {
            ForEach(consoles, id: \.identifier) { c in
                Button(c.name) {
                    chosen = c
                    typed = ""
                    typingPin = true
                }
            }
        }
        .alert("PS5 に出ている8桁の番号", isPresented: $typingPin) {
            TextField("12345678", text: $typed).keyboardType(.numberPad)
            Button("登録する") { register() }
            Button("やめる", role: .cancel) {}
        } message: {
            Text("PS5 の 設定 → システム → リモートプレイ → 機器をペアリング")
        }
    }

    private var signIn: some View {
        NavigationStack {
            Form {
                Section("1. ソニーのページでサインイン") {
                    Text("PS5 に登録するには、PSN のアカウントの番号が要ります。パスワードはこのアプリには渡りません。")
                    Button("サインインのページを開く") { openURL(Account.signInPage) }
                }
                Section("2. 「redirect」とだけ出たら、その URL を全部コピーして貼る") {
                    TextField("https://…", text: $typed).textInputAutocapitalization(.never).autocorrectionDisabled()
                    Button("番号を調べる") {
                        let address = typed
                        typed = ""
                        signingIn = false
                        work("確かめています…") {
                            saved.account = try await Account.find(address)
                            saved.store()
                            findConsoles()
                        }
                    }.disabled(typed.isEmpty)
                }
            }.navigationTitle("PSN のアカウント")
                .toolbar { Button("やめる") { signingIn = false } }
        }
    }

    private func work(_ text: String, _ job: @escaping @MainActor () async throws -> Void) {
        message = text
        busy = true
        Task { @MainActor in
            defer { busy = false }
            do { try await job() } catch { message = error.localizedDescription }
        }
    }

    private func findConsoles() {
        work("PS5 を探しています…") {
            consoles = await Task.detached { RPRemote.search(at: "", seconds: 3) }.value
            message = consoles.isEmpty ? "PS5 が見つかりません。電源と、ローカルネットワークの許可を確かめてください" : ""
            choosing = !consoles.isEmpty
        }
    }

    private func register() {
        guard let console = chosen, let account = saved.account else { return }
        let pin = typed
        work("登録しています…") {
            let keys = try await Task.detached { try RPRemote.register(at: console.address, account: account, pin: pin) }.value
            saved.name = console.name
            saved.address = console.address
            saved.identifier = console.identifier
            saved.registKey = keys.registKey
            saved.sessionKey = keys.sessionKey
            saved.store()
            message = "\(console.name) を登録しました"
        }
    }
}
