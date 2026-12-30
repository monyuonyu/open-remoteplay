import SwiftUI

/// Signing in, if that's still to be done, and then the console and its number.
struct SetUp: View {
    @Binding var saved: Saved
    let onlyAccount: Bool
    let done: (String) -> Void

    @State private var signsIn = false
    @State private var address = ""
    @State private var pin = ""
    @State private var consoles: [RPConsole] = []
    @State private var chosen = ""
    @State private var busy = ""
    @State private var trouble = ""
    @Environment(\.openURL) private var openURL

    var body: some View {
        NavigationStack {
            Form {
                if signsIn { account } else { console }
                if !trouble.isEmpty { Section { Text(trouble).foregroundColor(Look.bad) } }
            }
            .textCase(nil).disabled(!busy.isEmpty)
            .navigationTitle(signsIn ? say("PSN account") : say("Set up a PS5")).navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button(say("Cancel")) { done("") } } }
        }
        .tint(Look.busy).preferredColorScheme(.dark).interactiveDismissDisabled(!busy.isEmpty)
        .onAppear {
            signsIn = onlyAccount || saved.account == nil
            if !signsIn { find() }
        }
    }

    @ViewBuilder private var account: some View {
        Section {
            Text(say("The PS5 has to know your PSN account. Sign in on Sony's own page: this app never sees your password. It keeps the account's number, and a key to call the PS5 from away, on this device only."))
            Button(say("Open the sign-in page")) {
                if saved.device == nil {
                    saved.device = Account.newDevice()
                    saved.store()
                }
                openURL(Account.signInPage(saved.device ?? ""))
            }
        } header: { Text(say("1. Sign in")) }
        Section {
            TextField("https://…", text: $address).keyboardType(.URL).textInputAutocapitalization(.never).autocorrectionDisabled()
            waiting { Button(say("Continue"), action: signIn).disabled(address.isEmpty) }
        } header: { Text(say("2. Paste the address")) } footer: {
            Text(say("In the end the page only says “redirect”. Copy its whole address, come back and paste it here."))
        }
    }

    @ViewBuilder private var console: some View {
        Section {
            ForEach(consoles, id: \.identifier) { c in
                Button { chosen = c.identifier } label: {
                    HStack {
                        Text(c.name).foregroundColor(.primary)
                        Spacer()
                        if chosen == c.identifier { Image(systemName: "checkmark") }
                    }
                }.accessibilityAddTraits(chosen == c.identifier ? .isSelected : [])
            }
            if consoles.isEmpty { waiting { Button(say("Look again"), action: find) } }
        } header: { Text(say("PS5s at home")) } footer: {
            if consoles.isEmpty, busy.isEmpty {
                Text(say("None found. See that the PS5 is on, that this device is on the same network, and that this app may use the local network (Settings → Privacy & Security)."))
            }
        }
        Section {
            TextField("12345678", text: $pin).keyboardType(.numberPad).font(.title2.monospacedDigit())
            if !consoles.isEmpty { waiting { Button(say("Set up"), action: register).disabled(pin.isEmpty || chosen.isEmpty) } }
        } header: { Text(say("The 8-digit number on your PS5")) } footer: {
            Text(say("On the PS5: Settings → System → Remote Play → Link Device"))
        }
        Section {
            Button(say("Use another PSN account")) {
                trouble = ""
                signsIn = true
            }
        }
    }

    @ViewBuilder private func waiting<B: View>(@ViewBuilder _ button: () -> B) -> some View {
        if busy.isEmpty { button() } else {
            HStack(spacing: 10) {
                ProgressView()
                Text(busy).foregroundColor(.secondary)
            }
        }
    }

    private func work(_ text: String, _ job: @escaping @MainActor () async throws -> Void) {
        busy = text
        trouble = ""
        Task { @MainActor in
            do { try await job() } catch { trouble = error.localizedDescription }
            busy = ""
        }
    }

    private func signIn() {
        let text = address
        address = ""  // it's good for once only
        work(say("Checking…")) {
            let (who, far) = try await apart { () -> (Account.Signed, [Saved.Far]) in
                let who = try Account.find(text)
                return (who, (try? Psn.consoles(who.token)) ?? [])
            }
            saved.account = who.id
            saved.refresh = who.refresh
            saved.consoles = far
            guard saved.store() else { throw Problem(say("This device won't let the app keep the keys")) }
            if onlyAccount { return done(say("You can play away from home now, too")) }
            signsIn = false
            try await search()
        }
    }

    private func find() { work(say("Looking for PS5s…")) { try await search() } }

    @MainActor private func search() async throws {
        busy = say("Looking for PS5s…")
        consoles = try await apart { RPRemote.search(at: "", seconds: 3) }
        if !consoles.contains(where: { $0.identifier == chosen }) { chosen = consoles.first?.identifier ?? "" }
    }

    private func register() {
        guard let console = consoles.first(where: { $0.identifier == chosen }), let account = saved.account else { return }
        let number = pin
        work(say("Setting up…")) {
            let keys = try await apart { try RPRemote.register(at: console.address, account: account, pin: number) }
            saved.name = console.name
            saved.address = console.address
            saved.identifier = console.identifier
            saved.registKey = keys.registKey
            saved.sessionKey = keys.sessionKey
            guard saved.store() else { throw Problem(say("This device won't let the app keep the keys")) }
            done(say("%@ is set up", saved.title))
        }
    }
}
